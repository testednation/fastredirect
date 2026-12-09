#include "fastredirect/console_renderer.h"
#include "fastredirect/dpi_mapper.h"
#include "fastredirect/render_backend.h"
#include "fastredirect/theme_engine.h"
#include <algorithm>
#include <deque>
#include <memory>

namespace fr {

namespace {

struct ConsoleLine {
    std::wstring text;
    COLORREF color = RGB(230, 232, 236);
};

struct ConsoleSession {
    AppProfile profile;
    std::unique_ptr<IRenderBackend> backend;
    HWND hwnd = nullptr;
    HANDLE h_child_proc = nullptr;
    HANDLE h_stdin_write = nullptr;
    HANDLE h_stdout_read = nullptr;
    HANDLE h_reader_thread = nullptr;
    volatile LONG running = 1;
    int auto_exit_ms = 0;

    Mutex lines_mutex;
    std::deque<ConsoleLine> lines;
    std::wstring current_line;
    COLORREF current_color = RGB(230, 232, 236);

    void append_bytes(const char* data, size_t len) {
        LockGuard lk(lines_mutex);
        for (size_t i = 0; i < len; ++i) {
            char c = data[i];
            // Basic ANSI SGR color escape sequence parsing: ESC [ ... m
            if (c == '\x1B' && i + 1 < len && data[i + 1] == '[') {
                size_t j = i + 2;
                int code = 0;
                while (j < len && data[j] != 'm' && data[j] != 'J' && data[j] != 'H') {
                    if (data[j] >= '0' && data[j] <= '9') code = code * 10 + (data[j] - '0');
                    ++j;
                }
                if (j < len && data[j] == 'm') {
                    switch (code) {
                        case 0: current_color = RGB(230, 232, 236); break;
                        case 31: case 91: current_color = RGB(242, 108, 108); break;
                        case 32: case 92: current_color = RGB(110, 224, 140); break;
                        case 33: case 93: current_color = RGB(245, 212, 102); break;
                        case 34: case 94: current_color = RGB(100, 175, 250); break;
                        case 35: case 95: current_color = RGB(212, 130, 245); break;
                        case 36: case 96: current_color = RGB(95, 220, 230); break;
                        default: break;
                    }
                    i = j;
                    continue;
                }
            }
            if (c == '\r') continue;
            if (c == '\n') {
                lines.push_back({current_line, current_color});
                current_line.clear();
                while (lines.size() > 500) lines.pop_front();
            } else if (static_cast<unsigned char>(c) >= 0x20 || c == '\t') {
                current_line.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
            }
        }
    }

    void render() {
        if (!hwnd || !backend) return;
        RECT rc = {};
        if (!GetClientRect(hwnd, &rc)) return;
        uint32_t pw = static_cast<uint32_t>(std::max<LONG>(1, rc.right - rc.left));
        uint32_t ph = static_cast<uint32_t>(std::max<LONG>(1, rc.bottom - rc.top));
        auto dpi = DpiMapper::instance().get_window_dpi(hwnd, profile);
        float scale = dpi.scale > 0.1f ? dpi.scale : 1.0f;

        backend->resize(pw, ph, scale);
        if (!backend->begin_frame()) return;

        backend->clear(RGB(22, 24, 28), profile.mica_client_bleed ? 0.85f : 1.0f);

        // Header bar
        int lw = static_cast<int>(pw / scale);
        int lh = static_cast<int>(ph / scale);
        RECT hdr = {0, 0, lw, 28};
        backend->fill_rect(hdr, RGB(32, 35, 42), 1.0f);

        LOGFONTW hdr_lf = {};
        hdr_lf.lfHeight = -12;
        hdr_lf.lfWeight = FW_SEMIBOLD;
        wcscpy(hdr_lf.lfFaceName, L"Segoe UI");
        std::wstring hdr_txt = L"FastRedirect GPU Console  |  Backend: " + utf8_to_wide(backend->name());
        RECT hdr_trc = {12, 0, lw - 12, 28};
        backend->draw_text(hdr_txt.c_str(), hdr_txt.size(), hdr_trc, RGB(150, 195, 250),
                           hdr_lf, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // Terminal lines
        LOGFONTW lf = {};
        lf.lfHeight = -(profile.console_font_size > 8 ? profile.console_font_size : 14);
        lf.lfWeight = FW_NORMAL;
        std::wstring font_w = utf8_to_wide(profile.console_font);
        if (font_w.empty()) font_w = L"Consolas";
        wcsncpy(lf.lfFaceName, font_w.c_str(), LF_FACESIZE - 1);

        int line_h = (profile.console_font_size > 8 ? profile.console_font_size : 14) + 5;
        int max_visible = std::max(1, (lh - 40) / line_h);

        LockGuard lk(lines_mutex);
        size_t total = lines.size() + (current_line.empty() ? 0 : 1);
        size_t start = (total > static_cast<size_t>(max_visible)) ? (total - max_visible) : 0;

        int y = 36;
        for (size_t i = start; i < lines.size(); ++i) {
            RECT lrc = {14, y, lw - 14, y + line_h};
            backend->draw_text(lines[i].text.c_str(), lines[i].text.size(), lrc,
                               lines[i].color, lf, DT_LEFT | DT_TOP | DT_SINGLELINE);
            y += line_h;
        }
        if (!current_line.empty()) {
            RECT lrc = {14, y, lw - 14, y + line_h};
            backend->draw_text(current_line.c_str(), current_line.size(), lrc,
                               current_color, lf, DT_LEFT | DT_TOP | DT_SINGLELINE);
        }

        // Optional subtle CRT scanline overlay
        if (profile.console_crt_shader) {
            for (int sy = 28; sy < lh; sy += 4) {
                backend->draw_line(0, sy, lw, sy, RGB(10, 12, 16), 1.0f);
            }
        }

        backend->end_frame(profile.vsync);
    }
};

DWORD WINAPI reader_thread_proc(LPVOID param) {
    auto* sess = reinterpret_cast<ConsoleSession*>(param);
    char buf[4096];
    DWORD got = 0;
    while (InterlockedCompareExchange(&sess->running, 1, 1) &&
           ReadFile(sess->h_stdout_read, buf, sizeof(buf), &got, nullptr) && got > 0) {
        sess->append_bytes(buf, got);
        if (sess->hwnd) PostMessageW(sess->hwnd, WM_APP + 1, 0, 0);
    }
    if (sess->hwnd) PostMessageW(sess->hwnd, WM_APP + 2, 0, 0);
    return 0;
}

LRESULT CALLBACK console_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* sess = reinterpret_cast<ConsoleSession*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (sess) {
        LRESULT nc_out = 0;
        if (ThemeEngine::instance().handle_xp_nc_message(hwnd, msg, wp, lp, sess->profile, nc_out)) {
            return nc_out;
        }
    }

    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            sess = reinterpret_cast<ConsoleSession*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(sess));
            sess->hwnd = hwnd;

            ThemeEngine::instance().apply_to_window(hwnd, sess->profile);
            RECT cr = {};
            GetClientRect(hwnd, &cr);
            auto dpi = DpiMapper::instance().get_window_dpi(hwnd, sess->profile);
            sess->backend = create_render_backend(sess->profile);
            if (sess->backend) {
                sess->backend->initialize(hwnd,
                                          static_cast<uint32_t>(std::max<LONG>(1, cr.right - cr.left)),
                                          static_cast<uint32_t>(std::max<LONG>(1, cr.bottom - cr.top)),
                                          dpi.scale, sess->profile);
            }
            if (sess->auto_exit_ms > 0) {
                SetTimer(hwnd, 99, static_cast<UINT>(sess->auto_exit_ms), nullptr);
            }
            return 0;
        }
        case WM_TIMER:
            if (wp == 99) DestroyWindow(hwnd);
            return 0;
        case WM_APP + 1:
            if (sess) sess->render();
            return 0;
        case WM_APP + 2:
            if (sess) {
                sess->append_bytes("\n[Process exited]\n", 18);
                sess->render();
            }
            return 0;
        case WM_CHAR:
            if (sess && sess->h_stdin_write) {
                char c = static_cast<char>(wp);
                DWORD written = 0;
                WriteFile(sess->h_stdin_write, &c, 1, &written, nullptr);
                if (c == '\r') {
                    char nl = '\n';
                    WriteFile(sess->h_stdin_write, &nl, 1, &written, nullptr);
                }
            }
            return 0;
        case WM_SIZE:
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            if (msg == WM_PAINT) BeginPaint(hwnd, &ps);
            if (sess) sess->render();
            if (msg == WM_PAINT) EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int run_gpu_console(const ConsoleRunOptions& opts) {
    DpiMapper::instance().init_process(opts.profile);
    ThemeEngine::instance().init_process(opts.profile);

    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    HANDLE h_out_r = nullptr, h_out_w = nullptr;
    HANDLE h_in_r = nullptr, h_in_w = nullptr;
    if (!CreatePipe(&h_out_r, &h_out_w, &sa, 0) || !CreatePipe(&h_in_r, &h_in_w, &sa, 0)) {
        return 1;
    }
    SetHandleInformation(h_out_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(h_in_w, HANDLE_FLAG_INHERIT, 0);

    std::wstring cmd = L"\"" + opts.exe_path + L"\"";
    if (!opts.arguments.empty()) cmd += L" " + opts.arguments;
    std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
    cmd_buf.push_back(L'\0');

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = h_out_w;
    si.hStdError = h_out_w;
    si.hStdInput = h_in_r;

    PROCESS_INFORMATION pi = {};
    BOOL ok = CreateProcessW(opts.exe_path.c_str(), cmd_buf.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, get_directory_w(opts.exe_path).c_str(),
                             &si, &pi);
    CloseHandle(h_out_w);
    CloseHandle(h_in_r);
    if (!ok) {
        CloseHandle(h_out_r);
        CloseHandle(h_in_w);
        return 2;
    }

    ConsoleSession sess;
    sess.profile = opts.profile;
    sess.h_child_proc = pi.hProcess;
    sess.h_stdin_write = h_in_w;
    sess.h_stdout_read = h_out_r;
    sess.auto_exit_ms = opts.auto_exit_ms;

    WNDCLASSW wc = {};
    wc.lpfnWndProc = console_wnd_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"FR_GpuConsoleWindow";
    RegisterClassW(&wc);

    std::wstring title = L"FastRedirect Console — " + get_filename_w(opts.exe_path);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, 820, 500,
                                nullptr, nullptr, wc.hInstance, &sess);
    if (!hwnd) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        CloseHandle(h_out_r);
        CloseHandle(h_in_w);
        return 3;
    }

    sess.h_reader_thread = CreateThread(nullptr, 0, reader_thread_proc, &sess, 0, nullptr);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    InterlockedExchange(&sess.running, 0);
    TerminateProcess(pi.hProcess, 0);
    CloseHandle(h_in_w);
    CloseHandle(h_out_r);
    if (sess.h_reader_thread) {
        WaitForSingleObject(sess.h_reader_thread, 1500);
        CloseHandle(sess.h_reader_thread);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}

} // namespace fr
