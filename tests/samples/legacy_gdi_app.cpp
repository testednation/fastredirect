// Synthetic Legacy Win32 GDI App (96-DPI, WinXP-era classic GDI + child controls + double-buffered BitBlt)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int g_auto_exit_ms = 0;
int g_frame = 0;

void parse_args() {
    const wchar_t* cmd = GetCommandLineW();
    if (!cmd) return;
    const wchar_t* p = wcsstr(cmd, L"--auto-exit-ms=");
    if (p) {
        g_auto_exit_ms = _wtoi(p + 15);
    }
}

void paint_client(HWND hwnd, HDC hdc, const RECT& rc) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    // Classic double-buffered memory DC pattern (CreateCompatibleDC + BitBlt)
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old_bmp = SelectObject(mem, bmp);

    // Fill background with standard system window brush
    FillRect(mem, &rc, GetSysColorBrush(COLOR_WINDOW));

    // Header banner
    RECT hdr = {16, 16, w - 16, 68};
    HBRUSH accent = CreateSolidBrush(RGB(34, 96, 184));
    FillRect(mem, &hdr, accent);
    DeleteObject(accent);

    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, RGB(255, 255, 255));
    HFONT title_font = CreateFontW(22, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Tahoma");
    HGDIOBJ old_font = SelectObject(mem, title_font);
    const wchar_t* title = L"Legacy Win32 GDI Application (XP Era)";
    DrawTextW(mem, title, -1, &hdr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Vector shapes card
    HPEN pen = CreatePen(PS_SOLID, 2, RGB(50, 140, 220));
    HBRUSH card_bg = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
    HGDIOBJ old_pen = SelectObject(mem, pen);
    HGDIOBJ old_br = SelectObject(mem, card_bg);
    RoundRect(mem, 16, 84, w - 16, 230, 12, 12);

    // Animated ellipse & polyline
    HBRUSH orb = CreateSolidBrush(RGB(230, 95, 60));
    SelectObject(mem, orb);
    int cx = 70 + (g_frame * 3) % (w > 220 ? (w - 180) : 60);
    Ellipse(mem, cx - 22, 110, cx + 22, 154);
    DeleteObject(orb);

    MoveToEx(mem, 32, 195, nullptr);
    for (int x = 32; x < w - 32; x += 12) {
        int y = 195 + static_cast<int>(std::sin((x + g_frame * 4) * 0.05) * 18.0);
        LineTo(mem, x, y);
    }

    // Crisp text test
    HFONT body_font = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  DEFAULT_QUALITY, DEFAULT_PITCH | FF_SWISS, L"MS Shell Dlg 2");
    SelectObject(mem, body_font);
    SetTextColor(mem, GetSysColor(COLOR_WINDOWTEXT));
    wchar_t info[160];
    swprintf(info, 160, L"Frame #%d | Client: %dx%d | Rendered via GDI Memory DC -> BitBlt",
             g_frame, w, h);
    ExtTextOutW(mem, 28, 92, 0, nullptr, info, static_cast<UINT>(wcslen(info)), nullptr);

    SelectObject(mem, old_font);
    SelectObject(mem, old_pen);
    SelectObject(mem, old_br);
    DeleteObject(title_font);
    DeleteObject(body_font);
    DeleteObject(pen);
    DeleteObject(card_bg);

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);

    SelectObject(mem, old_bmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            CreateWindowW(L"BUTTON", L"Test Action", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                          16, 246, 120, 30, hwnd, reinterpret_cast<HMENU>(101), nullptr, nullptr);
            CreateWindowW(L"EDIT", L"Classic Win32 Edit Control", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                          148, 246, 260, 30, hwnd, reinterpret_cast<HMENU>(102), nullptr, nullptr);
            SetTimer(hwnd, 1, 33, nullptr);
            if (g_auto_exit_ms > 0) {
                SetTimer(hwnd, 2, static_cast<UINT>(g_auto_exit_ms), nullptr);
            }
            return 0;
        }
        case WM_TIMER:
            if (wp == 1) {
                ++g_frame;
                RECT rc = {};
                GetClientRect(hwnd, &rc);
                rc.bottom = 236;
                InvalidateRect(hwnd, &rc, FALSE);
            } else if (wp == 2) {
                DestroyWindow(hwnd);
            }
            return 0;
        case WM_COMMAND:
            if (LOWORD(wp) == 101) {
                g_frame += 25;
                InvalidateRect(hwnd, nullptr, TRUE);
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            paint_client(hwnd, hdc, rc);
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
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = L"FR_LegacyGdiSample";
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Legacy GDI Sample (FastRedirect Test)",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 520, 340,
        nullptr, nullptr, hinst, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
