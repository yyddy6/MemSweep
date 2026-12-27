// 图形界面：环形占用仪表 + 信息卡片 + 一个“立即清理”按钮，没有任何设置项。
// 除按钮外的内容都在 Paint() 里自绘：形状用 GDI+（抗锯齿），文字用 GDI（清晰）。
#include "cleaner.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>

#include <cmath>
#include <memory>
#include <thread>

using namespace memsweep;

namespace {

constexpr wchar_t kClassName[] = L"MemSweepMainWindow";
constexpr UINT WM_APP_CLEANED = WM_APP + 1;
constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
constexpr int kCleanButton = 100;
constexpr UINT_PTR kRefreshTimer = 1, kAnimationTimer = 2;
constexpr ULONGLONG kDoneMessageMs = 6000;  // “清理完成”提示停留时间

// 整个界面（含文字）的缩放百分比，想调窗口大小只改这里。
constexpr int kZoom = 100;

// 布局尺寸，均为 96 DPI、100% 缩放下的像素。
constexpr int kWidth = 340, kMargin = 20;
constexpr int kInner = kWidth - 2 * kMargin;
constexpr int kRingTop = 14, kRingSize = 128, kRingStroke = 12;
constexpr int kHeroTextLeft = kMargin + kRingSize + 24;
constexpr int kCardTop = kRingTop + kRingSize + 20, kCardHeight = 68;
constexpr int kButtonTop = kCardTop + kCardHeight + 18, kButtonHeight = 46;
constexpr int kHeight = kButtonTop + kButtonHeight + kMargin;

constexpr COLORREF kBackground = RGB(246, 248, 250);
constexpr COLORREF kCard = RGB(255, 255, 255);
constexpr COLORREF kLine = RGB(233, 237, 241);
constexpr COLORREF kTrack = RGB(228, 233, 238);
constexpr COLORREF kText = RGB(24, 34, 45);
constexpr COLORREF kMuted = RGB(104, 116, 130);
constexpr COLORREF kDanger = RGB(214, 57, 57);

// 一组渐变色及其浅色底，随占用高低切换。
struct Tone { COLORREF light, dark, tint; };
constexpr Tone kGood{RGB(92, 160, 255), RGB(37, 99, 235), RGB(232, 240, 254)};
constexpr Tone kHigh{RGB(251, 183, 62), RGB(222, 120, 8), RGB(254, 243, 224)};
constexpr Tone kCritical{RGB(250, 118, 106), RGB(210, 48, 52), RGB(253, 234, 233)};

// Segoe Fluent Icons / Segoe MDL2 Assets 里的图标编码。
constexpr wchar_t kIconMemory[] = L"\xE950";
constexpr wchar_t kIconBroom[] = L"\xEA99";

enum FontId { kSmall, kValue, kTitle, kButtonText, kNumber, kPercentSign, kIcon, kFontCount };

struct Info {
    unsigned percent = 0;
    std::wstring used, total, available;
    bool operator==(const Info& o) const {
        return percent == o.percent && used == o.used && total == o.total && available == o.available;
    }
};

HWND g_wnd = nullptr;
HWND g_button = nullptr;
HFONT g_fonts[kFontCount] = {};
UINT g_dpi = 96;
bool g_cleaning = false;
bool g_hover = false;
bool g_showDone = false;
ULONGLONG g_doneAt = 0;
double g_shownPercent = 0;       // 仪表当前显示的数值，逐帧靠近真实值
ULONGLONG g_cleanStarted = 0;
Info g_info;
std::unique_ptr<CleanResult> g_result;

int Scale(int v) { return MulDiv(v, g_dpi * kZoom, 96 * 100); }
float ScaleF(double v) { return static_cast<float>(v * g_dpi * kZoom / 9600.0); }

const Tone& ToneFor(double percent) { return percent >= 90 ? kCritical : percent >= 80 ? kHigh : kGood; }

Info ReadInfo() {
    const MemoryStatus m = QueryMemory();
    Info i;
    i.percent = m.percent;
    i.used = FormatBytes(m.used());
    i.total = FormatBytes(m.total);
    i.available = FormatBytes(m.available);
    return i;
}

bool ResultHasFailure() {
    if (!g_result) return false;
    for (const auto& s : g_result->steps) {
        if (s.error) return true;
    }
    return false;
}

// ---------- 动画 ----------

void StartAnimation() { SetTimer(g_wnd, kAnimationTimer, 15, nullptr); }

void OnAnimationFrame() {
    const double gap = g_info.percent - g_shownPercent;
    if (std::fabs(gap) < 0.4) {
        g_shownPercent = g_info.percent;
        if (!g_cleaning) KillTimer(g_wnd, kAnimationTimer);  // 静止时不占用 CPU
    } else {
        g_shownPercent += gap * 0.12;
    }
    const RECT ring{Scale(kMargin), Scale(kRingTop), Scale(kMargin + kRingSize), Scale(kRingTop + kRingSize)};
    InvalidateRect(g_wnd, &ring, FALSE);
}

void UpdateInfo() {
    bool changed = false;
    if (g_showDone && GetTickCount64() - g_doneAt >= kDoneMessageMs) {
        g_showDone = false;
        changed = true;
    }
    Info now = ReadInfo();
    if (!(now == g_info)) {
        g_info = std::move(now);
        changed = true;
        StartAnimation();
    }
    if (changed) InvalidateRect(g_wnd, nullptr, FALSE);
}

// ---------- 绘制 ----------

Gdiplus::Color ToColor(COLORREF c, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

// 圆角矩形路径，坐标为物理像素。
void RoundPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float radius) {
    const float d = 2 * radius;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

void FillRound(Gdiplus::Graphics& g, const Gdiplus::Brush& brush, float x, float y, float w, float h, float radius) {
    Gdiplus::GraphicsPath path;
    RoundPath(path, x, y, w, h, radius);
    g.FillPath(&brush, &path);
}

// 带柔和投影的白色卡片。
void DrawCard(Gdiplus::Graphics& g, int x, int y, int w, int h, int radius) {
    for (int i = 7; i >= 1; --i) {
        Gdiplus::SolidBrush shadow(Gdiplus::Color(3, 70, 90, 115));
        FillRound(g, shadow, ScaleF(x - i), ScaleF(y - i + 3), ScaleF(w + 2 * i), ScaleF(h + 2 * i), ScaleF(radius + i));
    }
    Gdiplus::SolidBrush fill(ToColor(kCard));
    FillRound(g, fill, ScaleF(x), ScaleF(y), ScaleF(w), ScaleF(h), ScaleF(radius));
}

void Text(HDC dc, const std::wstring& text, int x, int y, int w, int h, FontId font, COLORREF color,
          UINT align = DT_LEFT) {
    RECT rc{Scale(x), Scale(y), Scale(x + w), Scale(y + h)};
    SelectObject(dc, g_fonts[font]);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), -1, &rc, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
}

void DrawRing(Gdiplus::Graphics& g) {
    const float inset = ScaleF(kRingStroke / 2.0 + 1);
    const Gdiplus::RectF box(ScaleF(kMargin) + inset, ScaleF(kRingTop) + inset, ScaleF(kRingSize) - 2 * inset,
                             ScaleF(kRingSize) - 2 * inset);
    Gdiplus::Pen track(ToColor(kTrack), ScaleF(kRingStroke));
    g.DrawEllipse(&track, box);

    const Tone& tone = ToneFor(g_shownPercent);
    Gdiplus::RectF area = box;
    area.Inflate(ScaleF(kRingStroke), ScaleF(kRingStroke));
    Gdiplus::LinearGradientBrush brush(area, ToColor(tone.light), ToColor(tone.dark), 60.0f);
    Gdiplus::Pen arc(&brush, ScaleF(kRingStroke));
    arc.SetStartCap(Gdiplus::LineCapRound);
    arc.SetEndCap(Gdiplus::LineCapRound);
    if (g_cleaning) {
        // 清理没有可靠的进度可报，用旋转的弧线表示正在进行。
        const double turns = (GetTickCount64() - g_cleanStarted) / 1100.0;
        g.DrawArc(&arc, box, static_cast<float>(-90 + 360 * (turns - std::floor(turns))), 100);
    } else if (g_shownPercent >= 0.5) {
        g.DrawArc(&arc, box, -90, static_cast<float>(g_shownPercent * 3.6));
    }
}

// 大号数字和小号百分号共用基线，整体居中。
void DrawRingText(HDC dc) {
    const std::wstring number = std::to_wstring(static_cast<int>(std::lround(g_shownPercent)));
    SIZE numberSize, signSize;
    TEXTMETRICW numberMetrics, signMetrics;
    SelectObject(dc, g_fonts[kPercentSign]);
    GetTextExtentPoint32W(dc, L"%", 1, &signSize);
    GetTextMetricsW(dc, &signMetrics);
    SelectObject(dc, g_fonts[kNumber]);
    GetTextExtentPoint32W(dc, number.c_str(), static_cast<int>(number.size()), &numberSize);
    GetTextMetricsW(dc, &numberMetrics);

    const int gap = Scale(2);
    const int x = Scale(kMargin) + (Scale(kRingSize) - numberSize.cx - gap - signSize.cx) / 2;
    const int baseline = Scale(kRingTop + 72);
    SetTextColor(dc, kText);
    TextOutW(dc, x, baseline - numberMetrics.tmAscent, number.c_str(), static_cast<int>(number.size()));
    SelectObject(dc, g_fonts[kPercentSign]);
    SetTextColor(dc, kMuted);
    TextOutW(dc, x + numberSize.cx + gap, baseline - signMetrics.tmAscent, L"%", 1);
    Text(dc, L"内存占用", kMargin, kRingTop + 78, kRingSize, 18, kSmall, kMuted, DT_CENTER);
}

void DrawHeadline(HDC dc) {
    const wchar_t* title = L"内存充足";
    const wchar_t* hint = L"电脑运行空间宽裕";
    if (g_cleaning) {
        title = L"正在清理";
        hint = L"请稍候，马上就好";
    } else if (g_showDone && !ResultHasFailure()) {
        title = L"清理完成";
        hint = L"内存已经腾出来了";
    } else if (g_info.percent >= 90) {
        title = L"内存紧张";
        hint = L"请立即清理";
    } else if (g_info.percent >= 80) {
        title = L"占用偏高";
        hint = L"建议清理一下";
    } else if (g_info.percent >= 60) {
        title = L"内存正常";
        hint = L"目前不需要担心";
    }
    const int width = kWidth - kMargin - kHeroTextLeft;
    Text(dc, title, kHeroTextLeft, kRingTop + 20, width, 32, kTitle, kText);
    Text(dc, hint, kHeroTextLeft, kRingTop + 54, width, 18, kSmall, kMuted);
    Text(dc, L"已用 " + g_info.used + L" / " + g_info.total, kHeroTextLeft, kRingTop + 88, width, 18, kSmall, kMuted);
}

void DrawStat(HDC dc, Gdiplus::Graphics& g, int column, const wchar_t* icon, const Tone& tone, const wchar_t* name,
              COLORREF nameColor, const std::wstring& value, COLORREF valueColor) {
    const int x = kMargin + column * (kInner / 2) + 14, chip = 36;
    const int chipTop = kCardTop + (kCardHeight - chip) / 2;
    Gdiplus::SolidBrush tint(ToColor(tone.tint));
    FillRound(g, tint, ScaleF(x), ScaleF(chipTop), ScaleF(chip), ScaleF(chip), ScaleF(10));
    g.Flush(Gdiplus::FlushIntentionSync);
    Text(dc, icon, x, chipTop, chip, chip, kIcon, tone.dark, DT_CENTER);
    Text(dc, name, x + chip + 10, kCardTop + 14, 84, 18, kSmall, nameColor);
    Text(dc, value, x + chip + 10, kCardTop + 32, 84, 24, kValue, valueColor);
}

void DrawStats(HDC dc, Gdiplus::Graphics& g) {
    DrawCard(g, kMargin, kCardTop, kInner, kCardHeight, 12);
    Gdiplus::SolidBrush line(ToColor(kLine));
    g.FillRectangle(&line, ScaleF(kMargin + kInner / 2), ScaleF(kCardTop + 18), ScaleF(1), ScaleF(kCardHeight - 36));

    DrawStat(dc, g, 0, kIconMemory, kGood, L"可用内存", kMuted, g_info.available, kText);
    if (g_cleaning || !g_result) {
        DrawStat(dc, g, 1, kIconBroom, kGood, L"本次释放", kMuted, L"--", kMuted);
        return;
    }
    // 不列出具体步骤，但有步骤失败时要让用户看得出来；明细可用命令行版查看。
    const bool failed = ResultHasFailure();
    DrawStat(dc, g, 1, kIconBroom, failed ? kCritical : kGood, failed ? L"部分未完成" : L"本次释放",
             failed ? kDanger : kMuted, FormatBytes(g_result->freed()), failed ? kDanger : kGood.dark);
}

void Paint(HDC target) {
    RECT rc;
    GetClientRect(g_wnd, &rc);
    // 先画到内存位图再一次性拷贝，避免闪烁。
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, rc.right, rc.bottom);
    HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
    HGDIOBJ oldFont = SelectObject(dc, g_fonts[kSmall]);
    SetBkMode(dc, TRANSPARENT);
    SetDCBrushColor(dc, kBackground);
    FillRect(dc, &rc, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        DrawRing(g);
        DrawStats(dc, g);
    }
    DrawRingText(dc);
    DrawHeadline(dc);
    BitBlt(target, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

void DrawButton(const DRAWITEMSTRUCT& d) {
    const float w = static_cast<float>(d.rcItem.right), h = static_cast<float>(d.rcItem.bottom);
    COLORREF top = RGB(66, 133, 250), bottom = RGB(37, 99, 235);
    if (g_cleaning) {
        top = bottom = RGB(168, 196, 247);
    } else if (d.itemState & ODS_SELECTED) {
        top = bottom = RGB(29, 80, 200);
    } else if (g_hover) {
        top = RGB(84, 148, 255);
        bottom = RGB(48, 112, 246);
    }
    // 同样先画到内存位图，否则重绘到一半会被看见，表现为闪烁。
    HDC dc = CreateCompatibleDC(d.hDC);
    HBITMAP bitmap = CreateCompatibleBitmap(d.hDC, d.rcItem.right, d.rcItem.bottom);
    HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
    SetDCBrushColor(dc, kBackground);
    FillRect(dc, &d.rcItem, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        Gdiplus::LinearGradientBrush brush(Gdiplus::RectF(0, -1, w, h + 2), ToColor(top), ToColor(bottom), 90.0f);
        FillRound(g, brush, 0, 0, w, h, ScaleF(12));
        // 只在用户用键盘操作时显示焦点框。
        if ((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT)) {
            const float inset = ScaleF(3.5);
            Gdiplus::GraphicsPath path;
            RoundPath(path, inset, inset, w - 2 * inset, h - 2 * inset, ScaleF(9));
            Gdiplus::Pen pen(Gdiplus::Color(210, 255, 255, 255), ScaleF(1.5));
            g.DrawPath(&pen, &path);
        }
    }
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(dc, g_fonts[kButtonText]);
    Text(dc, g_cleaning ? L"正在清理…" : L"立即清理", 0, 0, kInner, kButtonHeight, kButtonText,
         RGB(255, 255, 255), DT_CENTER);
    BitBlt(d.hDC, 0, 0, d.rcItem.right, d.rcItem.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

// 自绘按钮没有悬停状态，这里自己跟踪鼠标进出。
LRESULT CALLBACK ButtonProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_MOUSEMOVE && !g_hover) {
        g_hover = true;
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, wnd, 0};
        TrackMouseEvent(&t);
        InvalidateRect(wnd, nullptr, FALSE);
    } else if (msg == WM_MOUSELEAVE) {
        g_hover = false;
        InvalidateRect(wnd, nullptr, FALSE);
    } else if (msg == WM_ERASEBKGND) {
        return 1;
    }
    return DefSubclassProc(wnd, msg, wp, lp);
}

// ---------- 清理 ----------

void StartClean() {
    if (g_cleaning) return;
    g_cleaning = true;
    g_showDone = false;
    g_cleanStarted = GetTickCount64();
    StartAnimation();
    InvalidateRect(g_button, nullptr, FALSE);
    InvalidateRect(g_wnd, nullptr, FALSE);
    std::thread([wnd = g_wnd] {
        auto result = std::make_unique<CleanResult>(Clean(DefaultSteps()));
        if (PostMessageW(wnd, WM_APP_CLEANED, 0, reinterpret_cast<LPARAM>(result.get()))) {
            result.release();  // 所有权交给窗口过程
        }
    }).detach();
}

void OnCleaned(CleanResult* result) {
    g_result.reset(result);
    g_cleaning = false;
    g_showDone = true;
    g_doneAt = GetTickCount64();
    g_info = ReadInfo();
    StartAnimation();
    InvalidateRect(g_button, nullptr, FALSE);
    InvalidateRect(g_wnd, nullptr, FALSE);
}

// ---------- 窗口 ----------

bool FontInstalled(const wchar_t* face) {
    HDC dc = GetDC(nullptr);
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    lstrcpynW(lf.lfFaceName, face, LF_FACESIZE);
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
        *reinterpret_cast<bool*>(p) = true;
        return 0;
    }, reinterpret_cast<LPARAM>(&found), 0);
    ReleaseDC(nullptr, dc);
    return found;
}

void ApplyDpi() {
    // Windows 11 自带 Fluent 图标字体，Windows 10 用编码兼容的 MDL2。
    static const wchar_t* iconFace = FontInstalled(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    static const wchar_t kChinese[] = L"Microsoft YaHei UI";
    const struct { int px, weight; const wchar_t* face; } specs[kFontCount] = {
        {12, FW_NORMAL, kChinese},          // kSmall
        {16, FW_SEMIBOLD, L"Segoe UI"},     // kValue
        {21, FW_BOLD, kChinese},            // kTitle
        {15, FW_BOLD, kChinese},            // kButtonText
        {42, FW_SEMIBOLD, L"Segoe UI"},     // kNumber
        {18, FW_SEMIBOLD, L"Segoe UI"},     // kPercentSign
        {18, FW_NORMAL, iconFace},          // kIcon
    };
    for (int i = 0; i < kFontCount; ++i) {
        if (g_fonts[i]) DeleteObject(g_fonts[i]);
        g_fonts[i] = CreateFontW(-Scale(specs[i].px), 0, 0, 0, specs[i].weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                 CLEARTYPE_QUALITY, 0, specs[i].face);
    }
    MoveWindow(g_button, Scale(kMargin), Scale(kButtonTop), Scale(kInner), Scale(kButtonHeight), TRUE);
    InvalidateRect(g_wnd, nullptr, FALSE);
}

// 让标题栏和窗口同色。仅 Windows 11 支持，旧系统会忽略并保持默认样式。
void BlendTitleBar(HWND wnd) {
    constexpr DWORD kCaptionColor = 35, kTextColor = 36;  // DWMWA_CAPTION_COLOR / DWMWA_TEXT_COLOR
    const COLORREF caption = kBackground, text = kText;
    DwmSetWindowAttribute(wnd, kCaptionColor, &caption, sizeof(caption));
    DwmSetWindowAttribute(wnd, kTextColor, &text, sizeof(text));
}

LRESULT CALLBACK WndProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            g_wnd = wnd;
            g_dpi = GetDpiForWindow(wnd);
            g_button = CreateWindowExW(0, L"BUTTON", L"立即清理", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                       0, 0, 0, 0, wnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCleanButton)),
                                       GetModuleHandleW(nullptr), nullptr);
            SetWindowSubclass(g_button, ButtonProc, 1, 0);
            BlendTitleBar(wnd);
            ApplyDpi();
            UpdateInfo();
            SetTimer(wnd, kRefreshTimer, 1000, nullptr);
            return 0;
        case WM_DPICHANGED: {
            g_dpi = HIWORD(wp);
            const RECT* r = reinterpret_cast<RECT*>(lp);
            SetWindowPos(wnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            ApplyDpi();
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            Paint(BeginPaint(wnd, &ps));
            EndPaint(wnd, &ps);
            return 0;
        }
        case WM_DRAWITEM: DrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_SETFOCUS: SetFocus(g_button); return 0;
        case WM_TIMER:
            if (wp == kAnimationTimer) OnAnimationFrame();
            else UpdateInfo();
            return 0;
        case WM_COMMAND:
            // 回车键由 IsDialogMessage 转成 IDOK。
            if (LOWORD(wp) == kCleanButton || LOWORD(wp) == IDOK) StartClean();
            return 0;
        case WM_APP_CLEANED: OnCleaned(reinterpret_cast<CleanResult*>(lp)); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    // 只允许一个实例；重复启动时唤出已有窗口。
    CreateMutexW(nullptr, FALSE, L"MemSweep.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(kClassName, nullptr)) {
            if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        return 0;
    }

    ULONG_PTR gdiplus = 0;
    Gdiplus::GdiplusStartupInput startup;
    if (Gdiplus::GdiplusStartup(&gdiplus, &startup, nullptr) != Gdiplus::Ok) return 1;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    HWND wnd = CreateWindowExW(0, kClassName, L"内存清理", kStyle, CW_USEDEFAULT, CW_USEDEFAULT,
                               100, 100, nullptr, nullptr, inst, nullptr);
    if (!wnd) return 1;
    RECT rc{0, 0, Scale(kWidth), Scale(kHeight)};
    AdjustWindowRectExForDpi(&rc, kStyle, FALSE, 0, g_dpi);
    SetWindowPos(wnd, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER);
    ShowWindow(wnd, show);
    // 启动时先隐藏键盘焦点框，用户按 Tab 或方向键后系统会自动恢复显示。
    SendMessageW(wnd, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(wnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Gdiplus::GdiplusShutdown(gdiplus);
    return 0;
}
