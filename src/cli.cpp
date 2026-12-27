// 命令行版：memsweep-cli status | list | clean [步骤,步骤,...]
#include "cleaner.h"

#include <cstdio>

using namespace memsweep;

namespace {

void Print(const std::wstring& text) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                      nullptr, 0, nullptr, nullptr);
    std::string utf8(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        utf8.data(), n, nullptr, nullptr);
    fwrite(utf8.data(), 1, utf8.size(), stdout);
}

void PrintStatus(const wchar_t* label, const MemoryStatus& m) {
    Print(std::wstring(label) + std::to_wstring(m.percent) + L"%  已用 " + FormatBytes(m.used()) +
          L" / 总计 " + FormatBytes(m.total) + L"  可用 " + FormatBytes(m.available) + L"\n");
}

int Usage() {
    Print(L"用法:\n"
          L"  memsweep-cli status               查看内存占用\n"
          L"  memsweep-cli list                 列出清理步骤（* 为默认启用）\n"
          L"  memsweep-cli clean                执行默认步骤（需要管理员权限）\n"
          L"  memsweep-cli clean 步骤,步骤...   只执行指定步骤\n");
    return 2;
}

// 解析逗号分隔的步骤名，遇到未知名称返回 false。
bool ParseSteps(const std::wstring& list, unsigned& mask) {
    mask = 0;
    size_t pos = 0;
    while (pos <= list.size()) {
        size_t end = list.find(L',', pos);
        if (end == std::wstring::npos) end = list.size();
        const std::wstring key = list.substr(pos, end - pos);
        bool found = false;
        for (const auto& s : Steps()) {
            if (key == s.key) { mask |= s.id; found = true; }
        }
        if (!found) {
            Print(L"未知步骤: " + key + L"\n");
            return false;
        }
        pos = end + 1;
    }
    return true;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    const std::wstring cmd = argc > 1 ? argv[1] : L"";

    if (cmd == L"status" && argc == 2) {
        PrintStatus(L"内存占用 ", QueryMemory());
        return 0;
    }
    if (cmd == L"list" && argc == 2) {
        for (const auto& s : Steps()) {
            std::wstring key = s.key;
            key.resize(18, L' ');
            Print(std::wstring(s.enabledByDefault ? L"* " : L"  ") + key + s.name + L"\n");
        }
        return 0;
    }
    if (cmd == L"clean" && argc <= 3) {
        unsigned mask = DefaultSteps();
        if (argc == 3 && !ParseSteps(argv[2], mask)) return 2;
        const CleanResult r = Clean(mask);
        int failed = 0;
        for (const auto& s : r.steps) {
            if (s.error) ++failed;
            Print(std::wstring(s.error ? L"[失败] " : L"[完成] ") + s.step->name +
                  (s.error ? L"，错误码 " + std::to_wstring(s.error) : L"") + L"\n");
        }
        PrintStatus(L"清理前 ", r.before);
        PrintStatus(L"清理后 ", r.after);
        Print(L"释放 " + FormatBytes(r.freed()) + L"\n");
        if (failed) Print(L"有步骤失败，请确认以管理员身份运行。\n");
        return failed ? 1 : 0;
    }
    return Usage();
}
