// Synthetic Hardcoded-White Win32 App: ignores GetSysColor and paints literal RGB(255,255,255)
// Used to verify FastRedirect's Smart-Dark Luminance Shader!
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdlib>
#include <cstring>

namespace {

int g_auto_exit_ms = 0;

void parse_args() {
    const wchar_t* cmd = GetCommandLineW();
    if (!cmd) return;
    const wchar_t* p = wcsstr(cmd, L"--auto-exit-ms=");
    if (p) g_auto_exit_ms = _wtoi(p + 15);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            if (g_auto_exit_ms > 0) SetTimer(hwnd, 2, static_cast<UINT>(g_auto_exit_ms), nullptr);
            return 0;
        case WM_TIMER:
            if (wp == 2) DestroyWindow(hwnd);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc = {};
            GetClientRect(hwnd, &rc);

            // Literal hardcoded white background!
            HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
            FillRect(hdc, &rc, white);
            DeleteObject(white);

            // Saturated color bars (should preserve hue under Smart-Dark shader!)
            RECT r1 = {24, 90, 140, 140};
            RECT r2 = {160, 90, 276, 140};
            RECT r3 = {296, 90, 412, 140};
            HBRUSH b1 = CreateSolidBrush(RGB(220, 50, 50));
            HBRUSH b2 = CreateSolidBrush(RGB(40, 175, 85));
            HBRUSH b3 = CreateSolidBrush(RGB(45, 115, 235));
            FillRect(hdc, &r1, b1);
            FillRect(hdc, &r2, b2);
            FillRect(hdc, &r3, b3);
            DeleteObject(b1);
            DeleteObject(b2);
            DeleteObject(b3);

            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(15, 15, 15));
            const wchar_t* txt = L"Hardcoded RGB(255,255,255) Canvas — Smart-Dark Shader Target";
            ExtTextOutW(hdc, 24, 32, 0, nullptr, txt, static_cast<UINT>(wcslen(txt)), nullptr);

            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE, LPSTR, int show) {
    parse_args();
    WNDCLASSW wc = {};
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
    wc.lpszClassName = L"FR_HardcodedWhiteSample";
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Hardcoded White App (Smart-Dark Test)",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 460, 220,
        nullptr, nullptr, hinst, nullptr);
    if (!hwnd) return 1;
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
