#include "cleaner.h"

#include <cwchar>

namespace memsweep {
namespace {

// 以下编号和结构没有出现在官方 SDK 头文件里，属于未公开接口，
// 数值来自社区对 ntdll / 内核的公开研究资料。
constexpr int kSystemMemoryListInformation = 0x50;
constexpr int kSystemFileCacheInformationEx = 0x51;
constexpr int kSystemCombinePhysicalMemoryInformation = 0x82;
constexpr int kSystemRegistryReconciliationInformation = 0x9B;

enum MemoryListCommand : int {
    kEmptyWorkingSets = 2,
    kFlushModifiedList = 3,
    kPurgeStandbyList = 4,
    kPurgeLowPriorityStandbyList = 5,
};

struct FileCacheInfo {
    SIZE_T currentSize;
    SIZE_T peakSize;
    ULONG pageFaultCount;
    SIZE_T minimumWorkingSet;
    SIZE_T maximumWorkingSet;
    SIZE_T currentSizeWithTransitionPages;
    SIZE_T peakSizeWithTransitionPages;
    ULONG transitionRepurposeCount;
    ULONG flags;
};

struct CombineInfo {
    HANDLE handle;
    ULONG_PTR pagesCombined;
    ULONG flags;
};

static_assert(sizeof(void*) == 8, "MemSweep 只支持 64 位编译");
static_assert(sizeof(FileCacheInfo) == 64);
static_assert(sizeof(CombineInfo) == 24);

using NtSetSystemInformationFn = LONG(NTAPI*)(int, void*, ULONG);
using RtlNtStatusToDosErrorFn = ULONG(NTAPI*)(LONG);

template <typename Fn>
Fn NtdllProc(const char* name) {
    return reinterpret_cast<Fn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), name)));
}

DWORD SetSystemInfo(int infoClass, void* data, ULONG size) {
    static const auto set = NtdllProc<NtSetSystemInformationFn>("NtSetSystemInformation");
    static const auto toDos = NtdllProc<RtlNtStatusToDosErrorFn>("RtlNtStatusToDosError");
    if (!set || !toDos) return ERROR_PROC_NOT_FOUND;
    const LONG status = set(infoClass, data, size);
    return status >= 0 ? ERROR_SUCCESS : toDos(status);
}

DWORD MemoryListCommandCall(MemoryListCommand command) {
    int value = command;
    return SetSystemInfo(kSystemMemoryListInformation, &value, sizeof(value));
}

// 管理员令牌里有这些特权，但默认处于禁用状态，需要手动启用。
// 启用失败不在这里处理：对应的步骤会自己返回“特权不足”。
void EnablePrivilege(const wchar_t* name) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return;
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (LookupPrivilegeValueW(nullptr, name, &tp.Privileges[0].Luid)) {
        AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
    }
    CloseHandle(token);
}

DWORD TrimFileCache() {
    FileCacheInfo info{};
    // 最小值和最大值都设为 -1，表示立刻收缩缓存，不改变长期上限。
    info.minimumWorkingSet = static_cast<SIZE_T>(-1);
    info.maximumWorkingSet = static_cast<SIZE_T>(-1);
    return SetSystemInfo(kSystemFileCacheInformationEx, &info, sizeof(info));
}

// 把本地固定磁盘上还没落盘的数据写入硬盘。只刷新，不修改任何文件。
DWORD FlushVolumes() {
    DWORD firstError = ERROR_SUCCESS;
    const DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(drives & (1u << i))) continue;
        const wchar_t letter = static_cast<wchar_t>(L'A' + i);
        const wchar_t root[] = {letter, L':', L'\\', 0};
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;

        const wchar_t volume[] = {L'\\', L'\\', L'.', L'\\', letter, L':', 0};
        DWORD error = ERROR_SUCCESS;
        HANDLE h = CreateFileW(volume, GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            error = GetLastError();
        } else {
            if (!FlushFileBuffers(h)) error = GetLastError();
            CloseHandle(h);
        }
        // 只读卷本来就没有待写数据，不算失败。
        if (error == ERROR_WRITE_PROTECT) error = ERROR_SUCCESS;
        if (firstError == ERROR_SUCCESS) firstError = error;
    }
    return firstError;
}

DWORD CombinePages() {
    CombineInfo info{};
    return SetSystemInfo(kSystemCombinePhysicalMemoryInformation, &info, sizeof(info));
}

DWORD RunStep(Step step) {
    switch (step) {
        case kWorkingSets:    return MemoryListCommandCall(kEmptyWorkingSets);
        case kFileCache:      return TrimFileCache();
        case kFlushVolumes:   return FlushVolumes();
        case kModifiedPages:  return MemoryListCommandCall(kFlushModifiedList);
        case kStandbyAll:     return MemoryListCommandCall(kPurgeStandbyList);
        case kStandbyLowPrio: return MemoryListCommandCall(kPurgeLowPriorityStandbyList);
        case kRegistryCache:  return SetSystemInfo(kSystemRegistryReconciliationInformation, nullptr, 0);
        case kCombinePages:   return CombinePages();
    }
    return ERROR_INVALID_PARAMETER;
}

}  // namespace

const std::vector<StepInfo>& Steps() {
    static const std::vector<StepInfo> steps = {
        {kWorkingSets,    L"working-sets",     L"清空进程工作集",       true},
        {kFileCache,      L"file-cache",       L"收缩系统文件缓存",     true},
        {kFlushVolumes,   L"flush-volumes",    L"刷新磁盘写入缓冲",     true},
        {kModifiedPages,  L"modified-pages",   L"写出已修改页（较慢）", false},
        {kStandbyAll,     L"standby",          L"清空全部备用列表（激进）", false},
        {kStandbyLowPrio, L"standby-low",      L"清除低优先级备用列表", true},
        {kRegistryCache,  L"registry-cache",   L"整理注册表缓存",       true},
        {kCombinePages,   L"combine-pages",    L"合并相同内存页",       true},
    };
    return steps;
}

unsigned DefaultSteps() {
    unsigned mask = 0;
    for (const auto& s : Steps()) {
        if (s.enabledByDefault) mask |= s.id;
    }
    return mask;
}

MemoryStatus QueryMemory() {
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    MemoryStatus out;
    if (GlobalMemoryStatusEx(&ms)) {
        out.total = ms.ullTotalPhys;
        out.available = ms.ullAvailPhys;
        out.percent = ms.dwMemoryLoad;
    }
    return out;
}

CleanResult Clean(unsigned steps) {
    CleanResult result;
    EnablePrivilege(L"SeProfileSingleProcessPrivilege");  // 内存列表、合并内存页
    EnablePrivilege(L"SeIncreaseQuotaPrivilege");         // 文件缓存
    result.before = QueryMemory();
    for (const auto& s : Steps()) {
        if (steps & s.id) result.steps.push_back({&s, RunStep(s.id)});
    }
    result.after = QueryMemory();
    return result;
}

std::wstring FormatBytes(unsigned long long bytes) {
    wchar_t buf[32];
    const double mb = bytes / 1048576.0;
    if (mb >= 1024) swprintf(buf, 32, L"%.1f GB", mb / 1024);
    else swprintf(buf, 32, L"%.0f MB", mb);
    return buf;
}

}  // namespace memsweep
