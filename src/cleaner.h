// MemSweep 清理核心：不依赖界面，图形版和命令行版共用。
#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace memsweep {

// 每个清理步骤对应一个二进制位，可自由组合。
enum Step : unsigned {
    kWorkingSets     = 1u << 0,
    kFileCache       = 1u << 1,
    kFlushVolumes    = 1u << 2,
    kModifiedPages   = 1u << 3,
    kStandbyAll      = 1u << 4,
    kStandbyLowPrio  = 1u << 5,
    kRegistryCache   = 1u << 6,
    kCombinePages    = 1u << 7,
};

struct StepInfo {
    Step id;
    const wchar_t* key;    // 命令行和配置文件使用的英文名
    const wchar_t* name;   // 界面显示名
    bool enabledByDefault;
};

// 按执行顺序排列。
const std::vector<StepInfo>& Steps();
unsigned DefaultSteps();

struct MemoryStatus {
    unsigned long long total = 0;
    unsigned long long available = 0;
    unsigned percent = 0;
    unsigned long long used() const { return total - available; }
};
MemoryStatus QueryMemory();

struct StepResult {
    const StepInfo* step;
    DWORD error;           // Win32 错误码，0 表示成功
};

struct CleanResult {
    MemoryStatus before;
    MemoryStatus after;
    std::vector<StepResult> steps;
    unsigned long long freed() const {
        return after.available > before.available ? after.available - before.available : 0;
    }
};

// 同步执行，可能耗时数秒，界面程序应放在工作线程里调用。
CleanResult Clean(unsigned steps);

std::wstring FormatBytes(unsigned long long bytes);

}  // namespace memsweep
