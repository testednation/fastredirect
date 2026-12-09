// FastRedirect Native Win32 GUI Manager (XP SP3 through Win11)
// Dogfoods our own ThemeEngine (Win11 Mica / Dark Titlebar / Rounded Corners / XP Custom Dark NC Chrome)
// and DpiMapper without external UI frameworks.

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/console_renderer.h"
#include "fastredirect/dpi_mapper.h"
#include "fastredirect/injector.h"
#include "fastredirect/os_loader.h"
#include "fastredirect/pe_inspector.h"
#include "fastredirect/pe_patcher.h"
#include "fastredirect/theme_engine.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <cstdio>
#include <string>
#include <vector>

namespace {

enum ControlIds : int {
    IDC_BTN_SCAN_DIR = 1001,
    IDC_BTN_SCAN_INSTALLED,
    IDC_BTN_ADD_EXE,
    IDC_CMB_BACKEND,
    IDC_CMB_BACKDROP,
    IDC_CMB_SMARTDARK,
    IDC_CHK_XPCHROME,
    IDC_LISTVIEW,
    IDC_BTN_LAUNCH,
    IDC_BTN_WRAP,
    IDC_BTN_UNWRAP,
    IDC_BTN_PATCH,
    IDC_BTN_UNPATCH,
    IDC_BTN_CONSOLE,
    IDC_STATUS
};

struct GuiApp {
    HWND hwnd = nullptr;
    HWND list = nullptr;
    HWND status = nullptr;
    HWND cmb_backend = nullptr;
    HWND cmb_backdrop = nullptr;
    HWND cmb_smartdark = nullptr;
    HWND chk_xpchrome = nullptr;
    HFONT ui_font = nullptr;
    fr::AppProfile self_profile;
    fr::GlobalConfig config;
    std::vector<fr::PeInspectionResult> items;

    void set_status(const std::wstring& s) {
        if (status) SetWindowTextW(status, s.c_str());
    }

    int selected_index() const {
        if (!list) return -1;
        return ListView_GetNextItem(list, -1, LVNI_SELECTED);
    }

    std::string selected_backend() const {
        int idx = static_cast<int>(SendMessageW(cmb_backend, CB_GETCURSEL, 0, 0));
        switch (idx) {
            case 1: return "dcomp";
            case 2: return "d2d7";
            case 3: return "d3d9";
            case 4: return "gdi_only";
            default: return "auto";
        }
    }

    std::string selected_backdrop() const {
        int idx = static_cast<int>(SendMessageW(cmb_backdrop, CB_GETCURSEL, 0, 0));
        switch (idx) {
            case 1: return "mica_alt";
            case 2: return "acrylic";
            case 3: return "dark_solid";
            case 4: return "none";
            default: return "mica";
        }
    }

    std::string selected_smart_dark() const {
        int idx = static_cast<int>(SendMessageW(cmb_smartdark, CB_GETCURSEL, 0, 0));
        switch (idx) {
            case 1: return "syscolor_only";
            case 2: return "chrome_only";
            case 3: return "off";
            default: return "syscolor_and_shader";
        }
    }

    bool xp_chrome_checked() const {
        return SendMessageW(chk_xpchrome, BM_GETCHECK, 0, 0) == BST_CHECKED;
    }

    void populate_list() {
        ListView_DeleteAllItems(list);
        for (size_t i = 0; i < items.size(); ++i) {
            const auto& r = items[i];
            std::wstring name = fr::get_filename_w(r.path);
            LVITEMW lvi = {};
            lvi.mask = LVIF_TEXT;
            lvi.iItem = static_cast<int>(i);
            lvi.pszText = const_cast<wchar_t*>(name.c_str());
            int row = ListView_InsertItem(list, &lvi);

            std::wstring kind = fr::utf8_to_wide(fr::to_string(r.kind));
            std::wstring bits = std::to_wstring(r.bits);
            std::wstring score = std::to_wstring(r.legacy_score);
            std::wstring st = r.is_already_patched ? L"Patched"
                            : r.has_proxy_deployed ? L"Wrapped"
                            : r.is_signed ? L"Signed" : L"Clean";

            ListView_SetItemText(list, row, 1, const_cast<wchar_t*>(kind.c_str()));
            ListView_SetItemText(list, row, 2, const_cast<wchar_t*>(bits.c_str()));
            ListView_SetItemText(list, row, 3, const_cast<wchar_t*>(score.c_str()));
            ListView_SetItemText(list, row, 4, const_cast<wchar_t*>(st.c_str()));
            ListView_SetItemText(list, row, 5, const_cast<wchar_t*>(r.path.c_str()));
        }
    }

    void refresh_selected() {
        int idx = selected_index();
        if (idx >= 0 && static_cast<size_t>(idx) < items.size()) {
            items[idx] = fr::inspect_binary(items[idx].path);
            populate_list();
            ListView_SetItemState(list, idx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        }
    }

    void add_single_exe(const std::wstring& path) {
        auto r = fr::inspect_binary(path);
        if (!r.valid) {
            set_status(L"Invalid executable: " + path);
            return;
        }
        items.insert(items.begin(), r);
        populate_list();
        ListView_SetItemState(list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        set_status(L"Added " + fr::get_filename_w(path) + L" (score " + std::to_wstring(r.legacy_score) + L")");
    }

    void layout(int w, int h) {
        if (!list) return;
        MoveWindow(list, 12, 78, w - 24, h - 148, TRUE);
        MoveWindow(status, 12, h - 26, w - 24, 20, TRUE);
        int by = h - 62;
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_LAUNCH),  12,  by, 140, 30, TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_WRAP),    160, by, 130, 30, TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_UNWRAP),  298, by, 110, 30, TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_PATCH),   416, by, 130, 30, TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_UNPATCH), 554, by, 115, 30, TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_CONSOLE), 677, by, 130, 30, TRUE);
    }
};

GuiApp g_app;

void browse_folder_and_scan(HWND owner) {
    BROWSEINFOW bi = {};
    bi.hwndOwner = owner;
    bi.lpszTitle = L"Select a folder to scan for legacy Win32/DOS applications";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    wchar_t path[MAX_PATH] = {};
    if (SHGetPathFromIDListW(pidl, path)) {
        g_app.set_status(L"Scanning " + std::wstring(path) + L"...");
        g_app.items = fr::scan_directory(path, true, 5, 1);
        g_app.populate_list();
        g_app.set_status(L"Found " + std::to_wstring(g_app.items.size()) + L" legacy app(s) in " + path);
    }
    CoTaskMemFree(pidl);
}

void browse_single_exe(HWND owner) {
    wchar_t file[MAX_PATH * 2] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Executables (*.exe;*.com)\0*.exe;*.com\0All Files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = static_cast<DWORD>(sizeof(file) / sizeof(wchar_t));
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        g_app.add_single_exe(file);
    }
}

void create_controls(HWND hwnd) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    g_app.ui_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    auto make = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int x, int y, int w, int h, int id) {
        HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                 x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.ui_font), TRUE);
        fr::ThemeEngine::instance().apply_to_child_control(c, g_app.self_profile);
        return c;
    };

    // Row 1: Discovery
    make(L"BUTTON", L"Scan Folder...", BS_PUSHBUTTON, 12, 10, 120, 28, IDC_BTN_SCAN_DIR);
    make(L"BUTTON", L"Scan Installed", BS_PUSHBUTTON, 140, 10, 120, 28, IDC_BTN_SCAN_INSTALLED);
    make(L"BUTTON", L"Add EXE...",     BS_PUSHBUTTON, 268, 10, 100, 28, IDC_BTN_ADD_EXE);

    // Row 2: Live Modernization Preset
    make(L"STATIC", L"Backend:", 0, 12, 47, 58, 20, 0);
    g_app.cmb_backend = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 72, 43, 125, 160, IDC_CMB_BACKEND);
    SendMessageW(g_app.cmb_backend, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Auto (Best)"));
    SendMessageW(g_app.cmb_backend, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"DComp + D2D1.1"));
    SendMessageW(g_app.cmb_backend, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"D2D 1.0 (Win7)"));
    SendMessageW(g_app.cmb_backend, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Direct3D 9 (XP)"));
    SendMessageW(g_app.cmb_backend, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"GDI Styling Only"));
    SendMessageW(g_app.cmb_backend, CB_SETCURSEL, 0, 0);

    make(L"STATIC", L"Backdrop:", 0, 208, 47, 62, 20, 0);
    g_app.cmb_backdrop = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 272, 43, 110, 160, IDC_CMB_BACKDROP);
    SendMessageW(g_app.cmb_backdrop, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Mica"));
    SendMessageW(g_app.cmb_backdrop, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Mica Alt"));
    SendMessageW(g_app.cmb_backdrop, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Acrylic"));
    SendMessageW(g_app.cmb_backdrop, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Dark Solid"));
    SendMessageW(g_app.cmb_backdrop, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"None"));
    SendMessageW(g_app.cmb_backdrop, CB_SETCURSEL, 0, 0);

    make(L"STATIC", L"Dark Mode:", 0, 392, 47, 72, 20, 0);
    g_app.cmb_smartdark = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 466, 43, 140, 160, IDC_CMB_SMARTDARK);
    SendMessageW(g_app.cmb_smartdark, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Full Smart-Dark Shader"));
    SendMessageW(g_app.cmb_smartdark, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"SysColor Remap Only"));
    SendMessageW(g_app.cmb_smartdark, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Chrome Only"));
    SendMessageW(g_app.cmb_smartdark, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Off"));
    SendMessageW(g_app.cmb_smartdark, CB_SETCURSEL, 0, 0);

    g_app.chk_xpchrome = make(L"BUTTON", L"Force XP Chrome", BS_AUTOCHECKBOX, 618, 45, 140, 22, IDC_CHK_XPCHROME);

    // Main ListView
    g_app.list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                 WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                                 12, 78, 860, 360, hwnd, reinterpret_cast<HMENU>(IDC_LISTVIEW), inst, nullptr);
    ListView_SetExtendedListViewStyle(g_app.list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    SendMessageW(g_app.list, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.ui_font), TRUE);
    ListView_SetBkColor(g_app.list, RGB(30, 30, 30));
    ListView_SetTextBkColor(g_app.list, RGB(30, 30, 30));
    ListView_SetTextColor(g_app.list, RGB(240, 240, 240));
    fr::ThemeEngine::instance().apply_to_child_control(g_app.list, g_app.self_profile);

    auto add_col = [&](int idx, const wchar_t* title, int width) {
        LVCOLUMNW col = {};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = const_cast<wchar_t*>(title);
        col.cx = width;
        ListView_InsertColumn(g_app.list, idx, &col);
    };
    add_col(0, L"Application", 160);
    add_col(1, L"Type", 130);
    add_col(2, L"Bits", 48);
    add_col(3, L"Score", 56);
    add_col(4, L"Status", 78);
    add_col(5, L"Path", 360);

    // Bottom Actions
    make(L"BUTTON", L"Launch Modernized", BS_PUSHBUTTON, 12,  450, 140, 30, IDC_BTN_LAUNCH);
    make(L"BUTTON", L"Deploy Proxy",      BS_PUSHBUTTON, 160, 450, 130, 30, IDC_BTN_WRAP);
    make(L"BUTTON", L"Remove Proxy",      BS_PUSHBUTTON, 298, 450, 110, 30, IDC_BTN_UNWRAP);
    make(L"BUTTON", L"Static PE Patch",   BS_PUSHBUTTON, 416, 450, 130, 30, IDC_BTN_PATCH);
    make(L"BUTTON", L"Unpatch (.bak)",    BS_PUSHBUTTON, 554, 450, 115, 30, IDC_BTN_UNPATCH);
    make(L"BUTTON", L"GPU Console",       BS_PUSHBUTTON, 677, 450, 130, 30, IDC_BTN_CONSOLE);

    auto& os = fr::OsLoader::instance();
    os.ensure_graphics_loaded();
    std::wstring init_status = L"Ready  |  Host: " + fr::utf8_to_wide(os.tier_name()) +
                               L"  |  Drag & drop any legacy .exe onto this window or click Scan Folder.";
    g_app.status = make(L"STATIC", init_status.c_str(), 0, 12, 488, 860, 20, IDC_STATUS);
}

LRESULT CALLBACK gui_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    LRESULT out = 0;
    if (fr::ThemeEngine::instance().handle_xp_nc_message(hwnd, msg, wp, lp, g_app.self_profile, out)) {
        return out;
    }
    if (msg >= WM_CTLCOLORMSGBOX && msg <= WM_CTLCOLORSTATIC) {
        if (fr::ThemeEngine::instance().handle_ctlcolor(msg, reinterpret_cast<HDC>(wp),
                                                        reinterpret_cast<HWND>(lp),
                                                        g_app.self_profile, out)) {
            return out;
        }
    }

    switch (msg) {
        case WM_CREATE:
            g_app.hwnd = hwnd;
            fr::ThemeEngine::instance().apply_to_window(hwnd, g_app.self_profile);
            create_controls(hwnd);
            DragAcceptFiles(hwnd, TRUE);
            return 0;
        case WM_SIZE:
            g_app.layout(LOWORD(lp), HIWORD(lp));
            return 0;
        case WM_ERASEBKGND: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, fr::ThemeEngine::instance().get_dark_sys_brush(COLOR_WINDOW));
            return 1;
        }
        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(wp);
            UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < count; ++i) {
                wchar_t path[MAX_PATH * 2] = {};
                if (DragQueryFileW(drop, i, path, static_cast<UINT>(sizeof(path) / sizeof(wchar_t)))) {
                    g_app.add_single_exe(path);
                }
            }
            DragFinish(drop);
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            std::wstring rt_dir = fr::get_module_dir_w();
            if (id == IDC_BTN_SCAN_DIR) {
                browse_folder_and_scan(hwnd);
                return 0;
            }
            if (id == IDC_BTN_SCAN_INSTALLED) {
                g_app.set_status(L"Scanning installed applications...");
                g_app.items = fr::scan_installed_apps(15);
                g_app.populate_list();
                g_app.set_status(L"Found " + std::to_wstring(g_app.items.size()) + L" legacy installed app(s).");
                return 0;
            }
            if (id == IDC_BTN_ADD_EXE) {
                browse_single_exe(hwnd);
                return 0;
            }

            int idx = g_app.selected_index();
            if (idx < 0 || static_cast<size_t>(idx) >= g_app.items.size()) {
                if (id >= IDC_BTN_LAUNCH && id <= IDC_BTN_CONSOLE) {
                    g_app.set_status(L"Select an application from the list first.");
                }
                return 0;
            }
            const auto& item = g_app.items[idx];

            if (id == IDC_BTN_LAUNCH) {
                if (item.kind == fr::BinaryKind::Dos16 || item.kind == fr::BinaryKind::Win16) {
                    auto dr = fr::launch_legacy_16bit(item.path, L"", g_app.config, rt_dir);
                    g_app.set_status(fr::utf8_to_wide(dr.message));
                } else {
                    fr::LaunchOptions opts;
                    opts.exe_path = item.path;
                    opts.runtime_dir = rt_dir;
                    opts.env_backend = g_app.selected_backend();
                    opts.env_backdrop = g_app.selected_backdrop();
                    opts.env_smart_dark = g_app.selected_smart_dark();
                    opts.env_force_xp_chrome = g_app.xp_chrome_checked();
                    auto lr = fr::launch_and_inject(opts);
                    g_app.set_status(fr::utf8_to_wide(lr.message));
                }
                return 0;
            }
            if (id == IDC_BTN_WRAP) {
                std::string msg;
                fr::deploy_proxy_wrapper(item.path, rt_dir, msg);
                g_app.set_status(fr::utf8_to_wide(msg));
                g_app.refresh_selected();
                return 0;
            }
            if (id == IDC_BTN_UNWRAP) {
                std::string msg;
                fr::remove_proxy_wrapper(item.path, msg);
                g_app.set_status(fr::utf8_to_wide(msg));
                g_app.refresh_selected();
                return 0;
            }
            if (id == IDC_BTN_PATCH) {
                fr::PatchOptions popts;
                popts.runtime_dir = rt_dir;
                auto pr = fr::patch_executable(item.path, popts);
                g_app.set_status(fr::utf8_to_wide(pr.message));
                g_app.refresh_selected();
                return 0;
            }
            if (id == IDC_BTN_UNPATCH) {
                auto pr = fr::unpatch_executable(item.path);
                g_app.set_status(fr::utf8_to_wide(pr.message));
                g_app.refresh_selected();
                return 0;
            }
            if (id == IDC_BTN_CONSOLE) {
                fr::ConsoleRunOptions copts;
                copts.exe_path = item.path;
                copts.profile = g_app.self_profile;
                copts.profile.backend = fr::parse_backend(g_app.selected_backend());
                copts.profile.backdrop = fr::parse_backdrop(g_app.selected_backdrop());
                copts.profile.force_xp_chrome = g_app.xp_chrome_checked();
                fr::run_gpu_console(copts);
                return 0;
            }
            return 0;
        }
        case WM_DESTROY:
            if (g_app.ui_font) DeleteObject(g_app.ui_font);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE, LPSTR, int show) {
    CoInitialize(nullptr);
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    g_app.config = fr::GlobalConfig::load_for_current_process(fr::get_module_dir_w());
    g_app.self_profile = g_app.config.defaults;
    g_app.self_profile.backdrop = fr::BackdropStyle::Mica;
    g_app.self_profile.smart_dark = fr::SmartDarkMode::SysColorOnly;

    fr::DpiMapper::instance().init_process(g_app.self_profile);
    fr::ThemeEngine::instance().init_process(g_app.self_profile);

    WNDCLASSW wc = {};
    wc.lpfnWndProc = gui_wnd_proc;
    wc.hInstance = hinst;
    wc.hIcon = LoadIconW(hinst, MAKEINTRESOURCEW(101));
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = fr::ThemeEngine::instance().get_dark_sys_brush(COLOR_WINDOW);
    wc.lpszClassName = L"FastRedirectManagerWnd";
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"FastRedirect — Legacy Win32 / DOS GPU Modernizer",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 920, 560,
        nullptr, nullptr, hinst, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CoUninitialize();
    return static_cast<int>(msg.wParam);
}
