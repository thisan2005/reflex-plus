// raw_input.cpp - standalone raw Xbox controller TRIGGER viewer (LT + RT only), GameInput only.
//
// Shows the left and right trigger exactly as GameInput reports them, plus report rate and
// gaps. It opens a small Win32 window because newer GameInput runtimes only deliver input to
// the process that owns the FOREGROUND window (a console app does not). The window shows
// whether it currently has focus. Click it if it does not.
//
// No dependency on the rest of Reflex+. One file, MSVC:
//
//   cl /nologo /std:c++20 /EHsc /O2 tools\raw_input.cpp /Fe:build\raw_input.exe
//
// Usage:
//   raw_input                  window with live view
//   raw_input --log raw.csv    also write every new trigger report to CSV
//   q / Esc / close window     quit
//
// Notes:
// * Triggers are 0..1 (10-bit = 0..1023 on Xbox pads). Timestamp = when the PC received the
//   report (us).
// * Only trigger changes count as reports; buttons and sticks are ignored.

#include <windows.h>
#include <GameInput.h>
#include <timeapi.h>

#pragma comment(lib, "gameinput.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <string>

// ----------------------------------------------------------------------------- helpers
static int64_t qpcMicros() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart / f.QuadPart * 1000000 + (c.QuadPart % f.QuadPart) * 1000000 / f.QuadPart;
}

// One trigger report.
struct Triggers {
    int64_t t = 0;                 // us (GameInput timebase)
    float   lt = 0, rt = 0;        // 0..1
    int     rawLt = 0, rawRt = 0;  // 0..1023
};

// Report-rate statistics.
struct RateStats {
    int64_t lastT = 0, windowStart = 0;
    double  lastGapMs = 0, minGapMs = 1e9, maxGapMs = 0, hz = 0;
    int     count = 0, windowCount = 0;

    void add(int64_t t) {
        ++count;
        if (lastT) {
            lastGapMs = (t - lastT) / 1000.0;
            if (lastGapMs < 100) {  // ignore idle gaps (reports only arrive on change)
                if (lastGapMs < minGapMs) minGapMs = lastGapMs;
                if (lastGapMs > maxGapMs) maxGapMs = lastGapMs;
            }
        }
        lastT = t;
        if (!windowStart) windowStart = t;
        ++windowCount;
        if (t - windowStart >= 1000000) {
            hz = windowCount * 1e6 / double(t - windowStart);
            windowCount = 0;
            windowStart = t;
        }
    }
};

// ----------------------------------------------------------------------------- GameInput
class GameInputReader {
public:
    ~GameInputReader() { drop(); if (gi_) gi_->Release(); }
    bool init() { return SUCCEEDED(GameInputCreate(&gi_)); }
    bool available() const { return gi_ != nullptr; }
    bool connected() const { return device_ != nullptr; }
    bool historyWorks() const { return !historyBroken_; }
    HRESULT lastError() const { return lastHr_; }

    // Calls fn(Triggers) for each new trigger report. Uses the reading history (every report)
    // when the runtime supports it, otherwise polls the newest reading.
    template <class Fn>
    void poll(Fn&& fn) {
        if (!gi_) return;
        if (!device_) {
            IGameInputReading* r = nullptr;
            lastHr_ = gi_->GetCurrentReading(GameInputKindGamepad, nullptr, &r);
            if (FAILED(lastHr_) || !r) return;
            r->GetDevice(&device_);
            last_ = r;
            emit(r, fn);
            return;
        }
        if (!historyBroken_) {
            for (;;) {
                IGameInputReading* next = nullptr;
                const HRESULT hr = gi_->GetNextReading(last_, GameInputKindGamepad, device_, &next);
                if (SUCCEEDED(hr) && next) {
                    emit(next, fn);
                    last_->Release();
                    last_ = next;
                    continue;
                }
                if (hr != GAMEINPUT_E_READING_NOT_FOUND) { historyBroken_ = true; lastHr_ = hr; }
                break;
            }
        }
        if (historyBroken_) {
            IGameInputReading* cur = nullptr;
            if (SUCCEEDED(gi_->GetCurrentReading(GameInputKindGamepad, device_, &cur)) && cur) {
                emit(cur, fn);
                last_->Release();
                last_ = cur;
            }
        }
        if (!(device_->GetDeviceStatus() & GameInputDeviceConnected)) drop();
    }

private:
    template <class Fn>
    void emit(IGameInputReading* r, Fn& fn) {
        const int64_t t = static_cast<int64_t>(r->GetTimestamp());
        if (t <= lastTs_) return;
        lastTs_ = t;
        GameInputGamepadState s{};
        if (!r->GetGamepadState(&s)) return;
        if (s.leftTrigger == lastLt_ && s.rightTrigger == lastRt_) return;  // not a trigger change
        lastLt_ = s.leftTrigger;
        lastRt_ = s.rightTrigger;
        fn(Triggers{t, s.leftTrigger, s.rightTrigger,
                    static_cast<int>(s.leftTrigger * 1023.0f + 0.5f),
                    static_cast<int>(s.rightTrigger * 1023.0f + 0.5f)});
    }
    void drop() {
        if (last_) { last_->Release(); last_ = nullptr; }
        if (device_) { device_->Release(); device_ = nullptr; }
        lastLt_ = lastRt_ = -1;
    }

    IGameInput* gi_ = nullptr;
    IGameInputDevice* device_ = nullptr;
    IGameInputReading* last_ = nullptr;
    int64_t lastTs_ = 0;
    float lastLt_ = -1, lastRt_ = -1;
    bool historyBroken_ = false;
    HRESULT lastHr_ = S_OK;
};

// ----------------------------------------------------------------------------- window / drawing
struct View {
    GameInputReader gi;
    Triggers rep;
    RateStats stats;
    bool hasFocus = false;
    HWND hwnd = nullptr;
    HFONT font = nullptr, fontBold = nullptr;
};
static View g_v;

static const COLORREF kBg = RGB(24, 24, 28), kText = RGB(225, 225, 230), kDim = RGB(130, 130, 140),
                      kCyan = RGB(90, 200, 230), kGreen = RGB(80, 200, 120), kYellow = RGB(235, 190, 60),
                      kRed = RGB(235, 90, 90), kTrack = RGB(52, 52, 60);

static void text(HDC dc, int x, int y, COLORREF c, const wchar_t* s, bool bold = false) {
    SelectObject(dc, bold ? g_v.fontBold : g_v.font);
    SetTextColor(dc, c);
    TextOutW(dc, x, y, s, static_cast<int>(std::wcslen(s)));
}

static void fillRect(HDC dc, int x, int y, int w, int h, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    RECT r{x, y, x + w, y + h};
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void drawBar(HDC dc, int x, int y, const wchar_t* label, float v, int raw) {
    const int w = 360, h = 24;
    wchar_t buf[96];
    text(dc, x, y + 2, kText, label, true);
    fillRect(dc, x + 36, y, w, h, kTrack);
    fillRect(dc, x + 36, y, static_cast<int>(w * v), h, v >= 0.98f ? kGreen : kCyan);
    std::swprintf(buf, 96, L"%.3f  (%d / 1023)", v, raw);
    text(dc, x + 36 + w + 12, y + 2, kText, buf);
}

static void paint(HDC target, const RECT& rc) {
    const int W = rc.right - rc.left, H = rc.bottom - rc.top;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, W, H);
    HGDIOBJ old = SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);
    fillRect(dc, 0, 0, W, H, kBg);

    text(dc, 16, 12, kText, L"GameInput triggers  LT / RT", true);
    if (g_v.hasFocus)
        text(dc, 16, 40, kGreen, L"window has focus: GameInput can deliver input");
    else
        text(dc, 16, 40, kRed, L"NO FOCUS - click this window (GameInput is blocked)");

    wchar_t buf[200];
    const wchar_t* status = !g_v.gi.available()   ? L"GameInput unavailable"
                          : !g_v.gi.connected()   ? L"no controller yet (press the Xbox button)"
                          : g_v.gi.historyWorks() ? L"controller connected - reading history (every report)"
                                                  : L"controller connected - polling newest reading";
    text(dc, 16, 68, g_v.gi.connected() ? kGreen : kYellow, status);

    drawBar(dc, 16, 108, L"LT", g_v.rep.lt, g_v.rep.rawLt);
    drawBar(dc, 16, 146, L"RT", g_v.rep.rt, g_v.rep.rawRt);

    const RateStats& st = g_v.stats;
    std::swprintf(buf, 200, L"reports %d    rate %.0f Hz", st.count, st.hz);
    text(dc, 16, 196, kText, buf);
    std::swprintf(buf, 200, L"gap  last %.2f ms   min %.2f ms   max %.2f ms", st.lastGapMs,
                  st.minGapMs > 1e8 ? 0.0 : st.minGapMs, st.maxGapMs);
    text(dc, 16, 220, kText, buf);
    if (g_v.gi.historyWorks() == false) {
        std::swprintf(buf, 200, L"history call failed (HRESULT 0x%08X) - using polling", static_cast<unsigned>(g_v.gi.lastError()));
        text(dc, 16, 250, kYellow, buf);
    }

    text(dc, 16, 290, kDim, L"If the bars stay at 0 with the green focus line, the runtime is not");
    text(dc, 16, 310, kDim, L"delivering input to this process. q / Esc to quit.");

    BitBlt(target, rc.left, rc.top, W, H, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            paint(dc, rc);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_KEYDOWN:
            if (w == VK_ESCAPE || w == 'Q') DestroyWindow(h);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(h, m, w, l);
    }
}

// ----------------------------------------------------------------------------- main
int main(int argc, char** argv) {
    std::string logPath;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--log") && i + 1 < argc) logPath = argv[++i];
        else { std::printf("usage: raw_input [--log file.csv]\n"); return 1; }
    }

    SetProcessDPIAware();
    timeBeginPeriod(1);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512) /* IDC_ARROW */);
    wc.lpszClassName = L"ReflexRawInput";
    if (!RegisterClassExW(&wc)) return 1;

    const DWORD style = WS_OVERLAPPEDWINDOW & ~WS_THICKFRAME & ~WS_MAXIMIZEBOX;
    RECT want{0, 0, 640, 350};
    AdjustWindowRect(&want, style, FALSE);
    g_v.hwnd = CreateWindowExW(0, wc.lpszClassName, L"Reflex+ raw trigger input (GameInput)", style,
                               CW_USEDEFAULT, CW_USEDEFAULT, want.right - want.left, want.bottom - want.top,
                               nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_v.hwnd) return 1;
    g_v.font = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                           FIXED_PITCH | FF_MODERN, L"Consolas");
    g_v.fontBold = CreateFontW(-16, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                               FIXED_PITCH | FF_MODERN, L"Consolas");
    ShowWindow(g_v.hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(g_v.hwnd);
    SetFocus(g_v.hwnd);

    if (!g_v.gi.init()) std::printf("GameInputCreate failed\n");

    std::ofstream csv;
    if (!logPath.empty()) {
        csv.open(logPath);
        csv << "t_us,lt,rt,raw_lt,raw_rt\n";
    }

    int64_t nextDraw = 0;
    bool running = true;
    while (running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) running = false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running) break;

        // Poll fast (~1 kHz) so no report is missed; redraw at ~30 Hz.
        g_v.gi.poll([&](const Triggers& r) {
            g_v.rep = r;
            g_v.stats.add(r.t);
            if (csv.is_open())
                csv << r.t << ',' << r.lt << ',' << r.rt << ',' << r.rawLt << ',' << r.rawRt << '\n';
        });

        const int64_t now = qpcMicros();
        if (now >= nextDraw) {
            nextDraw = now + 33000;
            g_v.hasFocus = GetForegroundWindow() == g_v.hwnd;
            InvalidateRect(g_v.hwnd, nullptr, FALSE);
        }
        Sleep(1);
    }

    DeleteObject(g_v.font);
    DeleteObject(g_v.fontBold);
    timeEndPeriod(1);
    return 0;
}
