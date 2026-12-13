#include "controllerInput.h"
#include "window.h"

namespace
{
    constexpr UINT_PTR kPollTimerId = 1;
    constexpr UINT kPollMs = 16; // Approx. 60 Hz; for UI refresh, not a timing guarantee.
    std::string displayText = "Status: Waiting for controller";
    HFONT textFont = nullptr;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_CREATE:
        textFont = CreateFontW(24, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        if (!InitializeControllerInput())
            displayText = "Status: GameInput initialization failed";
        SetTimer(hwnd, kPollTimerId, kPollMs, nullptr);
        return 0;

    case WM_TIMER:
        if (wParam == kPollTimerId)
        {
            float left = 0.0f, right = 0.0f;
            long long timestampUs = 0;
            if (ReadControllerTriggers(left, right, timestampUs))
            {
                std::ostringstream text;
                text << std::fixed << std::setprecision(5)
                    << "Status: Connected\r\nLT: " << left << "\r\nRT: " << right
                    << "\r\nSample time: " << timestampUs << " us (monotonic)";
                displayText = text.str();
            }
            else
                displayText = "Status: Controller not connected";
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        return 0;

    case WM_PAINT:
    {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        if (textFont) SelectObject(hdc, textFont);
        SetTextColor(hdc, RGB(20, 20, 20));
        SetBkMode(hdc, TRANSPARENT);
        rc.left += 20;
        rc.top += 16;
        DrawTextA(hdc, displayText.c_str(), -1, &rc, DT_LEFT | DT_TOP | DT_NOPREFIX);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_DESTROY:
        KillTimer(hwnd, kPollTimerId);
        ShutdownControllerInput();
        if (textFont) DeleteObject(textFont);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int RunWindow(HINSTANCE instance, int showCommand)
{
    constexpr wchar_t className[] = L"GameInputLtRtWindowClass";
    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.lpszClassName = className;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&wc)) return 1;

    HWND hwnd = CreateWindowExW(0, className, L"Input Check", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 480, 200, nullptr, nullptr, instance, nullptr);
    if (!hwnd) return 1;
    ShowWindow(hwnd, showCommand);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
