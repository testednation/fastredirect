// FastRedirect Studio — Modern Native Win32 GUI Manager (Windows XP SP3 through Windows 11)
// Features:
//  - Fluent dark theme with Win11 Mica / Dark Titlebar / Rounded Corners (and XP custom dark NC frame)
//  - Owner-drawn Fluent buttons with hover/press states + flicker-free double-buffered cards
//  - 4 views: Applications (Scanner + Live PE Inspector), Profiles & Config, IFEO Auto-Hook, System Diagnostics
//  - Non-blocking background thread scanning + drag-and-drop EXE support + live search filter
//  - Zero static Vista+ imports (strictly XP SP3 MSVCRT ABI)

#include "fluent_ui.h"
#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/console_renderer.h"
#include "fastredirect/downloader.h"
#include "fastredirect/dpi_mapper.h"
#include "fastredirect/injector.h"
#include "fastredirect/integrations.h"
#include "fastredirect/os_loader.h"
#include "fastredirect/pe_inspector.h"
#include "fastredirect/pe_patcher.h"
#include "fastredirect/shell_integration.h"
#include "fastredirect/theme_engine.h"
#include "fastredirect/ultrafind.h"
#include "fastredirect/ultrasearch.h"
#include "fastredirect/watchdog.h"
#include "fastredirect/watcher.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using namespace fr::ui;

static constexpr UINT WM_APP_SCAN_DONE = WM_APP + 10;
static constexpr UINT WM_APP_UFIND_DONE = WM_APP + 11;
static constexpr UINT WM_APP_TRAY_ICON = WM_APP + 12;
static constexpr UINT WM_APP_COMPANION_DONE = WM_APP + 13;
static constexpr UINT WM_APP_WATCH_EVENT = WM_APP + 14;
static constexpr UINT WM_APP_UPDATE_DONE = WM_APP + 15;
static constexpr int  FR_HOTKEY_USEARCH = 1;
static constexpr int  FR_HOTKEY_FLYOUT = 2;
static constexpr int  FR_HOTKEY_TRYACTIVE = 3;
static constexpr UINT FR_TRAY_UID = 9001;

enum ControlIds : int {
    // Sidebar navigation (5 views)
    IDC_NAV_APPS = 1001,
    IDC_NAV_USEARCH,
    IDC_NAV_CONFIG,
    IDC_NAV_IFEO,
    IDC_NAV_DIAG,
    IDC_NAV_TRAY,

    // Applications tab controls
    IDC_BTN_SCAN_DIR = 1101,
    IDC_BTN_SCAN_INSTALLED,
    IDC_BTN_ADD_EXE,
    IDC_BTN_LOAD_SAMPLES,
    IDC_EDIT_FILTER,
    IDC_CMB_BACKEND,
    IDC_CMB_BACKDROP,
    IDC_CMB_SMARTDARK,
    IDC_CHK_XPCHROME,
    IDC_LISTVIEW,
    IDC_BTN_LAUNCH,
    IDC_BTN_CONSOLE,
    IDC_BTN_WRAP,
    IDC_BTN_UNWRAP,
    IDC_BTN_PATCH,
    IDC_BTN_UNPATCH,
    IDC_BTN_ADD_IFEO,
    IDC_BTN_SAVE_APP_PROFILE,

    // UltraSearch & UltraFind tab controls
    IDC_US_BTN_MFT_C = 1151,
    IDC_US_BTN_FOLDER,
    IDC_US_BTN_RUNNING,
    IDC_US_BTN_SHORTCUTS,
    IDC_US_BTN_SYNC_USN,
    IDC_US_BTN_DUPLICATES,
    IDC_US_CMB_PRESET,
    IDC_US_EDIT_QUERY,
    IDC_US_LISTVIEW,
    IDC_US_BTN_LAUNCH,
    IDC_US_BTN_LAUNCH_HUD,
    IDC_US_BTN_ATTACH,
    IDC_US_BTN_SHORTCUT,
    IDC_US_BTN_ULTRAV,
    IDC_US_BTN_WRAP,
    IDC_US_BTN_PATCH,
    IDC_US_BTN_UNPATCH,

    // Context menu & tray menu command IDs
    IDM_CTX_LAUNCH = 2001,
    IDM_CTX_LAUNCH_HUD,
    IDM_CTX_ATTACH,
    IDM_CTX_OPEN_DIR,
    IDM_CTX_COPY_PATH,
    IDM_CTX_SHORTCUT,
    IDM_CTX_ULTRAV,
    IDM_CTX_DGVOODOO,
    IDM_CTX_WRAP,
    IDM_CTX_PATCH,
    IDM_CTX_UNPATCH,
    IDM_CTX_IFEO,
    IDM_TRAY_USEARCH = 2101,
    IDM_TRAY_FLYOUT,
    IDM_TRAY_TRYACTIVE,
    IDM_TRAY_OPEN,
    IDM_TRAY_RUNNING,
    IDM_TRAY_WATCHER,
    IDM_TRAY_EXIT,

    // Taskbar Watcher Flyout controls
    IDC_FLY_LIST = 2201,
    IDC_FLY_CMB_SCALE,
    IDC_FLY_CHK_FONTS,
    IDC_FLY_CHK_RESIZE,
    IDC_FLY_BTN_TRY,
    IDC_FLY_BTN_PERM_PROXY,
    IDC_FLY_BTN_PERM_PATCH,
    IDC_FLY_BTN_PERM_WATCH,
    IDC_FLY_BTN_REVERT,
    IDC_FLY_BTN_REFRESH,
    IDC_FLY_BTN_WATCHER,
    IDC_FLY_BTN_STUDIO,
    IDC_FLY_STATUS,

    // Config tab controls
    IDC_CFG_BACKEND = 1201,
    IDC_CFG_THEMEPACK,
    IDC_CFG_BACKDROP,
    IDC_CFG_SMARTDARK,
    IDC_CFG_DPI,
    IDC_CFG_STRENGTH,
    IDC_CFG_THRESHOLD,
    IDC_CFG_FPSLIMIT,
    IDC_CFG_DOSBOX,
    IDC_CFG_DOSBOX_BROWSE,
    IDC_CFG_OTVDM,
    IDC_CFG_OTVDM_BROWSE,
    IDC_CFG_CHK_DARKTITLE,
    IDC_CFG_CHK_ROUNDED,
    IDC_CFG_CHK_DWRITE,
    IDC_CFG_CHK_VSYNC,
    IDC_CFG_CHK_SHIFT,
    IDC_CFG_CHK_MICA_BLEED,
    IDC_CFG_CHK_MEMDC,
    IDC_CFG_CHK_WATCHDOG,
    IDC_CFG_CHK_MYTERMS,
    IDC_CFG_CHK_MODFONTS,
    IDC_CFG_CHK_RESIZEDLG,
    IDC_CFG_CHK_WATCH,
    IDC_CFG_AVX_REDIRECT,
    IDC_CFG_BTN_SAVE,
    IDC_CFG_BTN_RELOAD,
    IDC_CFG_BTN_EXPORT_PROF,
    IDC_CFG_BTN_IMPORT_PROF,
    IDC_CFG_BTN_RESET_WD,

    // IFEO tab controls
    IDC_IFEO_LIST = 1301,
    IDC_IFEO_EDIT_NAME,
    IDC_IFEO_BTN_ADD,
    IDC_IFEO_BTN_REMOVE,
    IDC_IFEO_BTN_REFRESH,

    // Diagnostics tab controls
    IDC_DIAG_BTN_TEST_DCOMP = 1401,
    IDC_DIAG_BTN_TEST_XP,
    IDC_DIAG_BTN_TEST_CONSOLE,
    IDC_DIAG_BTN_SHELL_MENU,
    IDC_DIAG_BTN_SHELL_URI,
    IDC_DIAG_BTN_EXPORT_CAT,
    IDC_DIAG_BTN_INST_OTVDM,
    IDC_DIAG_BTN_INST_DOSBOX,
    IDC_DIAG_BTN_INST_DGVOODOO,
    IDC_DIAG_BTN_INST_MYTERMS,
    IDC_DIAG_BTN_WATCHER,
    IDC_DIAG_BTN_UPDATE,

    // Status bar label
    IDC_STATUS = 1500
};

struct ScanPayload {
    std::vector<fr::PeInspectionResult> results;
    std::wstring summary;
};

struct ScanRequest {
    HWND target = nullptr;
    bool installed = false;
    std::wstring folder;
};

struct UltraFindPayload {
    std::vector<fr::UltraFindEntry> entries;
    fr::UltraFindStats stats;
    bool saved_index = false;
};

struct UltraFindRequest {
    HWND target = nullptr;
    int mode = 0; // 0=MFT drive C:\, 1=folder parallel, 2=running processes
    std::wstring path;
};

struct StudioApp {
    HWND hwnd = nullptr;
    int dpi = 96;
    int active_tab = 0; // 0=Apps, 1=UltraSearch, 2=Config, 3=IFEO, 4=Diagnostics
    int initial_tab = 0;
    bool scanning = false;

    UiResources res;
    fr::AppProfile self_profile;
    fr::GlobalConfig config;
    std::wstring config_path;

    // App data (Tab 0)
    std::vector<fr::PeInspectionResult> all_items;
    std::vector<size_t> filtered_indices;

    // UltraFind / UltraSearch data (Tab 1)
    std::vector<fr::UltraFindEntry> uf_entries;
    std::vector<size_t> us_matched;
    std::wstring us_stats_line = L"Index ready — type any UltraSearch query or click UltraFind C:\\ (MFT)";
    std::string uf_source = "Samples";

    // Hover state & button kinds
    std::unordered_map<int, bool> btn_hover;
    std::unordered_map<int, ButtonKind> btn_kind;

    // Controls grouped by tab (5 views)
    std::vector<HWND> tab_ctrls[5];

    // Key control handles
    HWND nav_btns[5] = {};
    HWND list = nullptr;
    HWND edit_filter = nullptr;
    HWND cmb_backend = nullptr;
    HWND cmb_backdrop = nullptr;
    HWND cmb_smartdark = nullptr;
    HWND chk_xpchrome = nullptr;

    HWND us_preset = nullptr;
    HWND us_query = nullptr;
    HWND us_list = nullptr;

    HWND cfg_backend = nullptr;
    HWND cfg_themepack = nullptr;
    HWND cfg_backdrop = nullptr;
    HWND cfg_smartdark = nullptr;
    HWND cfg_dpi = nullptr;
    HWND cfg_strength = nullptr;
    HWND cfg_threshold = nullptr;
    HWND cfg_fpslimit = nullptr;
    HWND cfg_dosbox = nullptr;
    HWND cfg_otvdm = nullptr;
    HWND cfg_darktitle = nullptr;
    HWND cfg_rounded = nullptr;
    HWND cfg_dwrite = nullptr;
    HWND cfg_vsync = nullptr;
    HWND cfg_shift = nullptr;
    HWND cfg_mica_bleed = nullptr;
    HWND cfg_memdc = nullptr;
    HWND cfg_watchdog = nullptr;
    HWND cfg_myterms = nullptr;
    HWND cfg_modfonts = nullptr;
    HWND cfg_resizedlg = nullptr;
    HWND cfg_watch = nullptr;
    HWND cfg_avx_redirect = nullptr;

    std::vector<fr::CompanionInfo> companions;
    fr::ProgramWatcher watcher;
    bool busy_download = false;

    // Taskbar Watcher Flyout state
    HWND flyout_hwnd = nullptr;
    HWND fly_list = nullptr;
    HWND fly_scale = nullptr;
    HWND fly_fonts = nullptr;
    HWND fly_resize = nullptr;
    HWND fly_status = nullptr;
    std::vector<fr::ActiveWindowTarget> fly_windows;
    std::vector<int> fly_scores;
    bool start_in_flyout = false;
    bool flyout_hotkey_reg = false;
    bool tryactive_hotkey_reg = false;

    HWND ifeo_list = nullptr;
    HWND ifeo_edit = nullptr;
    HWND status = nullptr;

    // Optional visual-verification & tray CLI flags
    std::wstring screenshot_path;
    int auto_exit_ms = 0;
    bool start_in_tray = false;
    bool tray_active = false;
    bool hotkey_registered = false;
    bool force_quit = false;
    HWND btn_tray = nullptr;

    int S(int px) const { return MulDiv(px, dpi, 96); }

    void set_status(const std::wstring& s) {
        if (status) SetWindowTextW(status, s.c_str());
    }

    int selected_row() const {
        if (!list) return -1;
        return ListView_GetNextItem(list, -1, LVNI_SELECTED);
    }

    const fr::PeInspectionResult* selected_item() const {
        int r = selected_row();
        if (r < 0 || static_cast<size_t>(r) >= filtered_indices.size()) return nullptr;
        size_t idx = filtered_indices[static_cast<size_t>(r)];
        return (idx < all_items.size()) ? &all_items[idx] : nullptr;
    }

    std::string combo_backend(HWND cmb) const {
        int i = static_cast<int>(SendMessageW(cmb, CB_GETCURSEL, 0, 0));
        switch (i) {
            case 1: return "dcomp";
            case 2: return "d2d7";
            case 3: return "d3d9";
            case 4: return "gdi_only";
            default: return "auto";
        }
    }

    std::string combo_backdrop(HWND cmb) const {
        int i = static_cast<int>(SendMessageW(cmb, CB_GETCURSEL, 0, 0));
        switch (i) {
            case 1: return "mica_alt";
            case 2: return "acrylic";
            case 3: return "dark_solid";
            case 4: return "none";
            default: return "mica";
        }
    }

    std::string combo_smartdark(HWND cmb) const {
        int i = static_cast<int>(SendMessageW(cmb, CB_GETCURSEL, 0, 0));
        switch (i) {
            case 1: return "syscolor_only";
            case 2: return "chrome_only";
            case 3: return "off";
            default: return "syscolor_and_shader";
        }
    }

    std::string combo_dpi(HWND cmb) const {
        int i = static_cast<int>(SendMessageW(cmb, CB_GETCURSEL, 0, 0));
        switch (i) {
            case 1: return "per_monitor_v2";
            case 2: return "system";
            case 3: return "unaware";
            default: return "virtual_dpi_gpu";
        }
    }

    std::string combo_themepack(HWND cmb) const {
        int i = static_cast<int>(SendMessageW(cmb, CB_GETCURSEL, 0, 0));
        switch (i) {
            case 1: return "mica_light";
            case 2: return "midnight_oled";
            case 3: return "solarized_dark";
            case 4: return "retro_aero";
            case 5: return "xp_luna_dark";
            default: return "win11_dark";
        }
    }

    void populate_filtered_list() {
        if (!list) return;
        wchar_t filter_buf[256] = {};
        if (edit_filter) GetWindowTextW(edit_filter, filter_buf, 256);
        std::string q8 = fr::wide_to_utf8(filter_buf);

        filtered_indices.clear();
        for (size_t i = 0; i < all_items.size(); ++i) {
            if (!q8.empty() && !fr::UltraSearchEngine::matches_single(all_items[i], 0, q8)) {
                continue;
            }
            filtered_indices.push_back(i);
        }

        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(list);
        for (size_t row = 0; row < filtered_indices.size(); ++row) {
            const auto& r = all_items[filtered_indices[row]];
            std::wstring name = fr::get_filename_w(r.path);
            LVITEMW lvi = {};
            lvi.mask = LVIF_TEXT | LVIF_PARAM;
            lvi.iItem = static_cast<int>(row);
            lvi.pszText = const_cast<wchar_t*>(name.c_str());
            lvi.lParam = static_cast<LPARAM>(filtered_indices[row]);
            int idx = ListView_InsertItem(list, &lvi);

            std::wstring kind = fr::utf8_to_wide(fr::to_string(r.kind));
            std::wstring bits = std::to_wstring(r.bits) + L"-bit";
            std::wstring score = std::to_wstring(r.legacy_score);
            std::wstring st = r.is_already_patched ? L"PATCHED"
                            : r.has_proxy_deployed ? L"WRAPPED"
                            : r.is_signed ? L"SIGNED" : L"CLEAN";

            ListView_SetItemText(list, idx, 1, const_cast<wchar_t*>(kind.c_str()));
            ListView_SetItemText(list, idx, 2, const_cast<wchar_t*>(bits.c_str()));
            ListView_SetItemText(list, idx, 3, const_cast<wchar_t*>(score.c_str()));
            ListView_SetItemText(list, idx, 4, const_cast<wchar_t*>(st.c_str()));
            ListView_SetItemText(list, idx, 5, const_cast<wchar_t*>(r.path.c_str()));
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        if (!filtered_indices.empty() && selected_row() < 0) {
            ListView_SetItemState(list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void refresh_selected_item() {
        int r = selected_row();
        if (r < 0 || static_cast<size_t>(r) >= filtered_indices.size()) return;
        size_t idx = filtered_indices[static_cast<size_t>(r)];
        all_items[idx] = fr::inspect_binary(all_items[idx].path);
        populate_filtered_list();
        ListView_SetItemState(list, r, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }

    void add_single_exe(const std::wstring& path) {
        auto r = fr::inspect_binary(path);
        if (!r.valid) {
            set_status(L"Not a valid DOS/Win16/PE executable: " + path);
            return;
        }
        all_items.insert(all_items.begin(), r);
        populate_filtered_list();
        ListView_SetItemState(list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        set_status(L"Inspected " + fr::get_filename_w(path) + L" — score " +
                   std::to_wstring(r.legacy_score) + L"/100 (" +
                   fr::utf8_to_wide(fr::to_string(r.kind)) + L")");
    }

    static std::wstring format_size_w(uint64_t bytes) {
        wchar_t buf[32];
        if (bytes >= 1024ULL * 1024ULL) {
            swprintf(buf, 32, L"%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        } else if (bytes >= 1024ULL) {
            swprintf(buf, 32, L"%llu KB", static_cast<unsigned long long>(bytes / 1024ULL));
        } else {
            swprintf(buf, 32, L"%llu B", static_cast<unsigned long long>(bytes));
        }
        return buf;
    }

    std::vector<const fr::UltraFindEntry*> selected_us_items() const {
        std::vector<const fr::UltraFindEntry*> out;
        if (!us_list) return out;
        int r = -1;
        while ((r = ListView_GetNextItem(us_list, r, LVNI_SELECTED)) != -1) {
            if (static_cast<size_t>(r) < us_matched.size()) {
                size_t idx = us_matched[static_cast<size_t>(r)];
                if (idx < uf_entries.size()) out.push_back(&uf_entries[idx]);
            }
        }
        return out;
    }

    const fr::UltraFindEntry* selected_us_item() const {
        auto items = selected_us_items();
        return items.empty() ? nullptr : items.front();
    }

    void run_ultrasearch_query() {
        if (!us_list) return;
        wchar_t qbuf[512] = {};
        if (us_query) GetWindowTextW(us_query, qbuf, 512);
        auto res = fr::UltraSearchEngine::query(uf_entries, fr::wide_to_utf8(qbuf), 500);
        us_matched = std::move(res.matched_indices);

        wchar_t st[256];
        swprintf(st, 256, L"%zu / %zu matches in %.2f ms  •  Source: %hs",
                 us_matched.size(), res.total_scanned, res.elapsed_ms, uf_source.c_str());
        us_stats_line = st;

        SendMessageW(us_list, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(us_list);
        for (size_t row = 0; row < us_matched.size(); ++row) {
            const auto& e = uf_entries[us_matched[row]];
            const auto& r = e.info;
            std::wstring name = fr::get_filename_w(r.path);
            LVITEMW lvi = {};
            lvi.mask = LVIF_TEXT;
            lvi.iItem = static_cast<int>(row);
            lvi.pszText = const_cast<wchar_t*>(name.c_str());
            int idx = ListView_InsertItem(us_list, &lvi);

            std::wstring kind = fr::utf8_to_wide(fr::to_string(r.kind));
            std::wstring bits = std::to_wstring(r.bits) + L"-bit";
            std::wstring score = std::to_wstring(r.legacy_score);
            std::wstring sz = format_size_w(e.file_size);
            std::wstring status_w = r.is_already_patched ? L"PATCHED"
                                  : r.has_proxy_deployed ? L"WRAPPED"
                                  : r.is_signed ? L"SIGNED" : L"CLEAN";

            ListView_SetItemText(us_list, idx, 1, const_cast<wchar_t*>(kind.c_str()));
            ListView_SetItemText(us_list, idx, 2, const_cast<wchar_t*>(bits.c_str()));
            ListView_SetItemText(us_list, idx, 3, const_cast<wchar_t*>(score.c_str()));
            ListView_SetItemText(us_list, idx, 4, const_cast<wchar_t*>(sz.c_str()));
            ListView_SetItemText(us_list, idx, 5, const_cast<wchar_t*>(status_w.c_str()));
            ListView_SetItemText(us_list, idx, 6, const_cast<wchar_t*>(r.path.c_str()));
        }
        SendMessageW(us_list, WM_SETREDRAW, TRUE, 0);
        if (!us_matched.empty()) {
            ListView_SetItemState(us_list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void load_ultrafind_cache_or_samples() {
        fr::UltraFindStats st;
        std::wstring idx_p = fr::UltraFindEngine::default_index_path();
        if (fr::UltraFindEngine::load_index(idx_p, uf_entries, &st) && !uf_entries.empty()) {
            uf_source = "Index Cache (" + std::to_string(uf_entries.size()) + " apps)";
            run_ultrasearch_query();
            return;
        }
        std::wstring sdir = fr::get_module_dir_w() + L"\\samples";
        if (fr::dir_exists_w(sdir)) {
            fr::UltraFindOptions ufo;
            uf_entries = fr::UltraFindEngine::scan_directory_parallel(sdir, ufo, &st);
            uf_source = "Samples (run UltraFind C:\\ for whole-drive MFT)";
            run_ultrasearch_query();
        }
    }

    void load_samples() {
        std::wstring sdir = fr::get_module_dir_w() + L"\\samples";
        if (!fr::dir_exists_w(sdir)) {
            set_status(L"Samples directory not found beside executable (" + sdir + L").");
            return;
        }
        all_items = fr::scan_directory(sdir, false, 1, 0);
        populate_filtered_list();
        set_status(L"Loaded " + std::to_wstring(all_items.size()) + L" sample legacy app(s) from samples/.");
    }

    void load_config_to_controls() {
        const auto& d = config.defaults;
        int bi = 0;
        if (d.backend == fr::BackendPreference::DCompD2D) bi = 1;
        else if (d.backend == fr::BackendPreference::D2DWin7) bi = 2;
        else if (d.backend == fr::BackendPreference::D3D9XP) bi = 3;
        else if (d.backend == fr::BackendPreference::GdiOnly) bi = 4;
        SendMessageW(cfg_backend, CB_SETCURSEL, bi, 0);

        SendMessageW(cfg_themepack, CB_SETCURSEL, static_cast<int>(d.theme_pack), 0);

        int bdi = 0;
        if (d.backdrop == fr::BackdropStyle::MicaAlt) bdi = 1;
        else if (d.backdrop == fr::BackdropStyle::Acrylic) bdi = 2;
        else if (d.backdrop == fr::BackdropStyle::DarkSolid) bdi = 3;
        else if (d.backdrop == fr::BackdropStyle::None) bdi = 4;
        SendMessageW(cfg_backdrop, CB_SETCURSEL, bdi, 0);

        int sdi = 0;
        if (d.smart_dark == fr::SmartDarkMode::SysColorOnly) sdi = 1;
        else if (d.smart_dark == fr::SmartDarkMode::ChromeOnly) sdi = 2;
        else if (d.smart_dark == fr::SmartDarkMode::Off) sdi = 3;
        SendMessageW(cfg_smartdark, CB_SETCURSEL, sdi, 0);

        int dpi_i = 0;
        if (d.dpi_mode == fr::DpiMode::PerMonitorV2Raw) dpi_i = 1;
        else if (d.dpi_mode == fr::DpiMode::SystemDpi) dpi_i = 2;
        else if (d.dpi_mode == fr::DpiMode::Unaware) dpi_i = 3;
        SendMessageW(cfg_dpi, CB_SETCURSEL, dpi_i, 0);

        wchar_t num[32];
        swprintf(num, 32, L"%.2f", static_cast<double>(d.smart_dark_strength));
        SetWindowTextW(cfg_strength, num);
        swprintf(num, 32, L"%.2f", static_cast<double>(d.smart_dark_threshold));
        SetWindowTextW(cfg_threshold, num);
        swprintf(num, 32, L"%d", d.fps_limit);
        SetWindowTextW(cfg_fpslimit, num);

        SetWindowTextW(cfg_dosbox, fr::utf8_to_wide(config.dosbox_path).c_str());
        SetWindowTextW(cfg_otvdm, fr::utf8_to_wide(config.otvdm_path).c_str());

        SendMessageW(cfg_darktitle,  BM_SETCHECK, d.dark_titlebar ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(cfg_rounded,    BM_SETCHECK, d.rounded_corners ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(cfg_dwrite,     BM_SETCHECK, d.directwrite_text ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(cfg_vsync,      BM_SETCHECK, d.vsync ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(cfg_shift,      BM_SETCHECK, config.allow_shift_bypass ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(cfg_mica_bleed, BM_SETCHECK, d.mica_client_bleed ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(cfg_memdc,      BM_SETCHECK, d.memdc_vector_replay ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(cfg_watchdog,   BM_SETCHECK, d.safe_mode_watchdog ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(cfg_myterms,    BM_SETCHECK, d.use_myterms_console ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(cfg_modfonts,   BM_SETCHECK, d.modernize_fonts ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(cfg_resizedlg,  BM_SETCHECK, d.resizable_dialogs ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(cfg_watch,      BM_SETCHECK, config.watch_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        int avx_i = 0;
        if (d.cpu_isa_redirect == fr::CpuIsaRedirectMode::Off) avx_i = 1;
        else if (d.cpu_isa_redirect == fr::CpuIsaRedirectMode::Emulate) avx_i = 2;
        else if (d.cpu_isa_redirect == fr::CpuIsaRedirectMode::EmulateAndSpoof) avx_i = 3;
        SendMessageW(cfg_avx_redirect, CB_SETCURSEL, avx_i, 0);
    }

    void save_controls_to_config() {
        auto& d = config.defaults;
        d.backend = fr::parse_backend(combo_backend(cfg_backend));
        d.theme_pack = fr::parse_theme_pack(combo_themepack(cfg_themepack));
        d.backdrop = fr::parse_backdrop(combo_backdrop(cfg_backdrop));
        d.smart_dark = fr::parse_smart_dark(combo_smartdark(cfg_smartdark));
        d.dpi_mode = fr::parse_dpi_mode(combo_dpi(cfg_dpi));

        wchar_t buf[512] = {};
        GetWindowTextW(cfg_strength, buf, 64);
        d.smart_dark_strength = std::clamp(static_cast<float>(_wtof(buf)), 0.0f, 1.0f);
        GetWindowTextW(cfg_threshold, buf, 64);
        d.smart_dark_threshold = std::clamp(static_cast<float>(_wtof(buf)), 0.0f, 1.0f);
        GetWindowTextW(cfg_fpslimit, buf, 64);
        d.fps_limit = std::clamp(_wtoi(buf), 0, 500);

        GetWindowTextW(cfg_dosbox, buf, 512);
        config.dosbox_path = fr::wide_to_utf8(buf);
        GetWindowTextW(cfg_otvdm, buf, 512);
        config.otvdm_path = fr::wide_to_utf8(buf);

        d.dark_titlebar = SendMessageW(cfg_darktitle, BM_GETCHECK, 0, 0) == BST_CHECKED;
        d.rounded_corners = SendMessageW(cfg_rounded, BM_GETCHECK, 0, 0) == BST_CHECKED;
        d.directwrite_text = SendMessageW(cfg_dwrite, BM_GETCHECK, 0, 0) == BST_CHECKED;
        d.vsync = SendMessageW(cfg_vsync, BM_GETCHECK, 0, 0) == BST_CHECKED;
        config.allow_shift_bypass = SendMessageW(cfg_shift, BM_GETCHECK, 0, 0) == BST_CHECKED;
        d.mica_client_bleed = SendMessageW(cfg_mica_bleed, BM_GETCHECK, 0, 0) == BST_CHECKED;
        d.memdc_vector_replay = SendMessageW(cfg_memdc, BM_GETCHECK, 0, 0) == BST_CHECKED;
        d.safe_mode_watchdog = SendMessageW(cfg_watchdog, BM_GETCHECK, 0, 0) == BST_CHECKED;
        d.use_myterms_console = SendMessageW(cfg_myterms, BM_GETCHECK, 0, 0) == BST_CHECKED;
        d.modernize_fonts = SendMessageW(cfg_modfonts, BM_GETCHECK, 0, 0) == BST_CHECKED;
        d.resizable_dialogs = SendMessageW(cfg_resizedlg, BM_GETCHECK, 0, 0) == BST_CHECKED;
        config.watch_enabled = SendMessageW(cfg_watch, BM_GETCHECK, 0, 0) == BST_CHECKED;
        int avx_sel = static_cast<int>(SendMessageW(cfg_avx_redirect, CB_GETCURSEL, 0, 0));
        if (avx_sel == 1) d.cpu_isa_redirect = fr::CpuIsaRedirectMode::Off;
        else if (avx_sel == 2) d.cpu_isa_redirect = fr::CpuIsaRedirectMode::Emulate;
        else if (avx_sel == 3) d.cpu_isa_redirect = fr::CpuIsaRedirectMode::EmulateAndSpoof;
        else d.cpu_isa_redirect = fr::CpuIsaRedirectMode::Auto;

        if (config.save_to_file(config_path)) {
            set_status(L"Saved configuration to " + config_path);
        } else {
            std::wstring user_cfg = fr::GlobalConfig::default_user_config_path();
            if (config.save_to_file(user_cfg)) {
                config_path = user_cfg;
                set_status(L"Saved configuration to " + config_path);
            } else {
                set_status(L"Failed to save configuration to " + config_path);
            }
        }
    }

    void refresh_ifeo_list() {
        if (!ifeo_list) return;
        SendMessageW(ifeo_list, LB_RESETCONTENT, 0, 0);
        auto entries = fr::ifeo_list_registered();
        for (const auto& s : entries) {
            SendMessageW(ifeo_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
        }
    }

    void switch_tab(int tab) {
        active_tab = tab;
        for (int t = 0; t < 5; ++t) {
            btn_kind[IDC_NAV_APPS + t] = (t == tab) ? ButtonKind::NavItemActive : ButtonKind::NavItem;
            if (nav_btns[t]) InvalidateRect(nav_btns[t], nullptr, FALSE);
            int cmd = (t == tab) ? SW_SHOW : SW_HIDE;
            for (HWND c : tab_ctrls[t]) ShowWindow(c, cmd);
        }
        if (tab == 1 && uf_entries.empty()) load_ultrafind_cache_or_samples();
        if (tab == 2) load_config_to_controls();
        if (tab == 3) refresh_ifeo_list();
        if (tab == 4) companions = fr::Integrations::detect_companions(config, fr::get_module_dir_w());
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void layout(int w, int h) {
        if (!hwnd || w < 200 || h < 200) return;
        int sb_w = S(205);
        int cx = sb_w + S(18);
        int cw = w - cx - S(18);

        // Sidebar nav buttons (5 views + Minimize to Tray)
        for (int i = 0; i < 5; ++i) {
            MoveWindow(nav_btns[i], S(12), S(86) + i * S(42), sb_w - S(24), S(36), TRUE);
        }
        if (btn_tray) {
            MoveWindow(btn_tray, S(12), h - S(92), sb_w - S(24), S(32), TRUE);
        }

        // Status bar at bottom of main area
        MoveWindow(status, cx, h - S(26), cw, S(20), TRUE);

        // Tab 0: Applications
        int top_y = S(64);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_SCAN_DIR),       cx,          top_y, S(116), S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_SCAN_INSTALLED), cx + S(124), top_y, S(116), S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_ADD_EXE),        cx + S(248), top_y, S(96),  S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_LOAD_SAMPLES),   cx + S(352), top_y, S(112), S(32), TRUE);
        int filt_x = cx + S(476);
        int filt_w = std::max(S(130), (cx + cw) - filt_x);
        MoveWindow(edit_filter, filt_x, top_y + S(3), filt_w, S(26), TRUE);

        // Preset bar
        int py = top_y + S(42);
        MoveWindow(cmb_backend,   cx + S(62),  py, S(138), S(180), TRUE);
        MoveWindow(cmb_backdrop,  cx + S(268), py, S(116), S(180), TRUE);
        MoveWindow(cmb_smartdark, cx + S(464), py, S(156), S(180), TRUE);
        MoveWindow(chk_xpchrome,  cx + S(632), py + S(2), S(142), S(22), TRUE);

        // Split view: ListView (left) + Inspector Card (right)
        int insp_w = std::min(S(315), std::max(S(240), cw / 3));
        int list_y = py + S(36);
        int list_h = h - list_y - S(82);
        int list_w = cw - insp_w - S(14);
        MoveWindow(list, cx, list_y, std::max(S(260), list_w), std::max(S(120), list_h), TRUE);

        // Inspector Save Profile button inside right card
        int insp_x = cx + list_w + S(14);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_SAVE_APP_PROFILE),
                   insp_x + S(14), list_y + list_h - S(42), insp_w - S(28), S(30), TRUE);

        // Action footer row
        int ay = h - S(68);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_LAUNCH),   cx,          ay, S(148), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_CONSOLE),  cx + S(156), ay, S(114), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_WRAP),     cx + S(278), ay, S(110), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_UNWRAP),   cx + S(396), ay, S(104), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_PATCH),    cx + S(508), ay, S(118), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_UNPATCH),  cx + S(634), ay, S(104), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_BTN_ADD_IFEO), cx + S(746), ay, S(84),  S(34), TRUE);

        // Tab 1: UltraSearch & UltraFind
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_MFT_C),      cx,          top_y, S(136), S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_FOLDER),     cx + S(142), top_y, S(94),  S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_RUNNING),    cx + S(242), top_y, S(84),  S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_SHORTCUTS),  cx + S(332), top_y, S(86),  S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_SYNC_USN),   cx + S(424), top_y, S(84),  S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_DUPLICATES), cx + S(514), top_y, S(88),  S(32), TRUE);
        int pr_x = cx + S(608);
        MoveWindow(us_preset, pr_x, top_y + S(3), std::max(S(130), (cx + cw) - pr_x), S(220), TRUE);

        int qy = top_y + S(42);
        MoveWindow(us_query, cx, qy, cw, S(28), TRUE);
        int us_ly = qy + S(52);
        MoveWindow(us_list, cx, us_ly, cw, std::max(S(140), h - us_ly - S(82)), TRUE);

        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_LAUNCH),     cx,          ay, S(124), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_LAUNCH_HUD), cx + S(130), ay, S(98),  S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_ATTACH),     cx + S(234), ay, S(96),  S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_SHORTCUT),   cx + S(336), ay, S(100), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_ULTRAV),     cx + S(442), ay, S(106), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_WRAP),       cx + S(554), ay, S(94),  S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_PATCH),      cx + S(654), ay, S(96),  S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_US_BTN_UNPATCH),    cx + S(756), ay, S(94),  S(34), TRUE);

        // Tab 2: Profiles & Config
        int cy = S(106);
        int lx = cx + S(18);
        int fx = cx + S(170);
        int fw = S(220);
        MoveWindow(cfg_backend,   fx, cy,          fw, S(180), TRUE);
        MoveWindow(cfg_themepack, fx, cy + S(34),  fw, S(180), TRUE);
        MoveWindow(cfg_backdrop,  fx, cy + S(68),  fw, S(180), TRUE);
        MoveWindow(cfg_smartdark, fx, cy + S(102), fw, S(180), TRUE);
        MoveWindow(cfg_dpi,       fx, cy + S(136), fw, S(180), TRUE);
        MoveWindow(cfg_strength,  fx, cy + S(170), S(66), S(24), TRUE);
        MoveWindow(cfg_threshold, fx + S(74),  cy + S(170), S(66), S(24), TRUE);
        MoveWindow(cfg_fpslimit,  fx + S(150), cy + S(170), S(70), S(24), TRUE);

        int rx = cx + S(424);
        MoveWindow(cfg_darktitle,  rx, cy,          S(230), S(22), TRUE);
        MoveWindow(cfg_rounded,    rx, cy + S(24),  S(230), S(22), TRUE);
        MoveWindow(cfg_dwrite,     rx, cy + S(48),  S(230), S(22), TRUE);
        MoveWindow(cfg_vsync,      rx, cy + S(72),  S(230), S(22), TRUE);
        MoveWindow(cfg_shift,      rx, cy + S(96),  S(230), S(22), TRUE);
        MoveWindow(cfg_mica_bleed, rx, cy + S(120), S(230), S(22), TRUE);
        MoveWindow(cfg_memdc,      rx, cy + S(144), S(230), S(22), TRUE);
        MoveWindow(cfg_watchdog,   rx, cy + S(168), S(230), S(22), TRUE);
        MoveWindow(cfg_myterms,    rx, cy + S(192), S(230), S(22), TRUE);
        MoveWindow(cfg_modfonts,   rx + S(240), cy,         S(210), S(22), TRUE);
        MoveWindow(cfg_resizedlg,  rx + S(240), cy + S(24), S(210), S(22), TRUE);
        MoveWindow(cfg_watch,      rx + S(240), cy + S(48), S(210), S(22), TRUE);
        MoveWindow(cfg_avx_redirect, rx + S(240), cy + S(102), S(210), S(160), TRUE);

        int emu_y = S(380);
        int path_w = std::max(S(240), cw - S(300));
        MoveWindow(cfg_dosbox, fx, emu_y, path_w, S(25), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_CFG_DOSBOX_BROWSE), fx + path_w + S(10), emu_y - S(2), S(86), S(28), TRUE);
        MoveWindow(cfg_otvdm,  fx, emu_y + S(36), path_w, S(25), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_CFG_OTVDM_BROWSE),  fx + path_w + S(10), emu_y + S(34), S(86), S(28), TRUE);

        int cfg_by = emu_y + S(86);
        MoveWindow(GetDlgItem(hwnd, IDC_CFG_BTN_SAVE),        lx,          cfg_by, S(162), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_CFG_BTN_RELOAD),      lx + S(170), cfg_by, S(108), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_CFG_BTN_EXPORT_PROF), lx + S(286), cfg_by, S(132), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_CFG_BTN_IMPORT_PROF), lx + S(426), cfg_by, S(132), S(34), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_CFG_BTN_RESET_WD),    lx + S(566), cfg_by, S(136), S(34), TRUE);

        // Tab 3: IFEO
        MoveWindow(ifeo_edit, cx + S(16), S(116), S(260), S(28), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_IFEO_BTN_ADD),     cx + S(286), S(114), S(150), S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_IFEO_BTN_REMOVE),  cx + S(446), S(114), S(140), S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_IFEO_BTN_REFRESH), cx + S(596), S(114), S(100), S(32), TRUE);
        MoveWindow(ifeo_list, cx + S(16), S(162), cw - S(32), h - S(220), TRUE);

        // Tab 4: Diagnostics inline companion installers, shell & quick launch buttons
        int inst_y = S(408);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_INST_OTVDM),    cx + S(16),  inst_y, S(136), S(28), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_INST_DOSBOX),   cx + S(160), inst_y, S(146), S(28), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_INST_DGVOODOO), cx + S(314), inst_y, S(152), S(28), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_INST_MYTERMS),  cx + S(474), inst_y, S(140), S(28), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_UPDATE),        cx + S(622), inst_y, S(132), S(28), TRUE);

        int sy_btn = S(472);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_SHELL_MENU),   cx + S(16),  sy_btn, S(186), S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_SHELL_URI),    cx + S(210), sy_btn, S(178), S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_EXPORT_CAT),   cx + S(396), sy_btn, S(180), S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_WATCHER),      cx + S(584), sy_btn, S(170), S(32), TRUE);

        int dy = S(514);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_TEST_DCOMP),   cx + S(16),  dy, S(200), S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_TEST_XP),      cx + S(226), dy, S(200), S(32), TRUE);
        MoveWindow(GetDlgItem(hwnd, IDC_DIAG_BTN_TEST_CONSOLE), cx + S(436), dy, S(210), S(32), TRUE);
    }
};

StudioApp g_app;

DWORD WINAPI scan_worker_thread(LPVOID param) {
    auto* req = reinterpret_cast<ScanRequest*>(param);
    auto* payload = new ScanPayload();
    if (req->installed) {
        payload->results = fr::scan_installed_apps(15);
        payload->summary = L"Scan complete: found " + std::to_wstring(payload->results.size()) +
                           L" legacy installed application(s).";
    } else {
        payload->results = fr::scan_directory(req->folder, true, 5, 1);
        payload->summary = L"Scan complete: found " + std::to_wstring(payload->results.size()) +
                           L" legacy executable(s) in " + req->folder;
    }
    HWND target = req->target;
    delete req;
    PostMessageW(target, WM_APP_SCAN_DONE, 0, reinterpret_cast<LPARAM>(payload));
    return 0;
}

void start_async_scan(bool installed, const std::wstring& folder = L"") {
    if (g_app.scanning) return;
    g_app.scanning = true;
    g_app.set_status(installed ? L"Scanning installed applications..." : (L"Scanning " + folder + L"..."));
    auto* req = new ScanRequest{g_app.hwnd, installed, folder};
    HANDLE h = CreateThread(nullptr, 0, scan_worker_thread, req, 0, nullptr);
    if (h) CloseHandle(h);
}

DWORD WINAPI ultrafind_worker_thread(LPVOID param) {
    auto* req = reinterpret_cast<UltraFindRequest*>(param);
    auto* payload = new UltraFindPayload();
    fr::UltraFindOptions opts;
    opts.min_score = 0;

    if (req->mode == 0) {
        payload->entries = fr::UltraFindEngine::scan_best_available(opts, &payload->stats);
        if (!payload->entries.empty()) {
            payload->saved_index = fr::UltraFindEngine::save_index(
                fr::UltraFindEngine::default_index_path(), payload->entries);
        }
    } else if (req->mode == 1) {
        payload->entries = fr::UltraFindEngine::scan_directory_parallel(req->path, opts, &payload->stats);
        if (!payload->entries.empty()) {
            payload->saved_index = fr::UltraFindEngine::save_index(
                fr::UltraFindEngine::default_index_path(), payload->entries);
        }
    } else if (req->mode == 3) {
        payload->entries = fr::UltraFindEngine::scan_shortcuts(opts, &payload->stats);
    } else if (req->mode == 4) {
        fr::UltraFindEngine::load_index(fr::UltraFindEngine::default_index_path(), payload->entries);
        fr::UltraFindEngine::sync_usn_deltas(payload->entries, fr::UltraFindEngine::default_index_path(),
                                             opts, &payload->stats);
        payload->saved_index = true;
    } else {
        payload->entries = fr::UltraFindEngine::scan_running_processes(&payload->stats);
    }

    HWND target = req->target;
    delete req;
    PostMessageW(target, WM_APP_UFIND_DONE, 0, reinterpret_cast<LPARAM>(payload));
    return 0;
}

void start_async_ultrafind(int mode, const std::wstring& path = L"") {
    if (g_app.scanning) return;
    g_app.scanning = true;
    const wchar_t* msg = (mode == 0) ? L"UltraFind: scanning via Everything SDK / NTFS MFT (auto-fallback)..."
                       : (mode == 1) ? L"UltraFind: scanning folder with parallel worker pool..."
                       : (mode == 3) ? L"UltraFind: resolving Desktop & Start Menu shortcuts..."
                       : (mode == 4) ? L"UltraFind: syncing NTFS USN Journal live deltas..."
                                     : L"UltraFind: inspecting currently running processes...";
    g_app.set_status(msg);
    auto* req = new UltraFindRequest{g_app.hwnd, mode, path};
    HANDLE h = CreateThread(nullptr, 0, ultrafind_worker_thread, req, 0, nullptr);
    if (h) CloseHandle(h);
}

void browse_folder_and_ultrafind(HWND owner) {
    BROWSEINFOW bi = {};
    bi.hwndOwner = owner;
    bi.lpszTitle = L"Select a folder for UltraFind parallel indexing";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    wchar_t path[MAX_PATH] = {};
    if (SHGetPathFromIDListW(pidl, path)) {
        start_async_ultrafind(1, path);
    }
    CoTaskMemFree(pidl);
}

void copy_text_to_clipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* p = GlobalLock(mem);
        if (p) {
            std::memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
            SetClipboardData(CF_UNICODETEXT, mem);
        }
    }
    CloseClipboard();
}

void browse_folder_and_scan(HWND owner) {
    BROWSEINFOW bi = {};
    bi.hwndOwner = owner;
    bi.lpszTitle = L"Select a folder to scan for legacy Win32 / DOS applications";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    wchar_t path[MAX_PATH] = {};
    if (SHGetPathFromIDListW(pidl, path)) {
        start_async_scan(false, path);
    }
    CoTaskMemFree(pidl);
}

std::wstring browse_exe_file(HWND owner, const wchar_t* title) {
    wchar_t file[MAX_PATH * 2] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrTitle = title;
    ofn.lpstrFilter = L"Executables (*.exe;*.com)\0*.exe;*.com\0All Files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = static_cast<DWORD>(sizeof(file) / sizeof(wchar_t));
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    return GetOpenFileNameW(&ofn) ? std::wstring(file) : L"";
}

void save_window_screenshot_bmp(HWND hwnd, const std::wstring& path) {
    RECT wr = {};
    if (!GetWindowRect(hwnd, &wr)) return;
    int w = wr.right - wr.left;
    int h = wr.bottom - wr.top;
    if (w <= 0 || h <= 0) return;

    HDC hdc_scr = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(hdc_scr);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 24;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(mem, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);

    // Paint full window + client + children into memory DC for reliable visual capture
    SendMessageW(hwnd, WM_PRINT, reinterpret_cast<WPARAM>(mem),
                 PRF_NONCLIENT | PRF_CLIENT | PRF_CHILDREN | PRF_ERASEBKGND);

    int row_stride = ((w * 3 + 3) & ~3);
    DWORD img_bytes = static_cast<DWORD>(row_stride * h);
    BITMAPFILEHEADER bfh = {};
    bfh.bfType = 0x4D42;
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    bfh.bfSize = bfh.bfOffBits + img_bytes;

    std::vector<uint8_t> out(bfh.bfSize);
    std::memcpy(out.data(), &bfh, sizeof(bfh));
    std::memcpy(out.data() + sizeof(bfh), &bmi.bmiHeader, sizeof(bmi.bmiHeader));
    std::memcpy(out.data() + bfh.bfOffBits, bits, img_bytes);
    fr::write_file_bytes(path, out.data(), out.size());

    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, hdc_scr);
}

void add_combo_items(HWND cmb, const std::vector<const wchar_t*>& labels) {
    for (const wchar_t* s : labels) {
        SendMessageW(cmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));
    }
    SendMessageW(cmb, CB_SETCURSEL, 0, 0);
}

WNDPROC g_orig_lv_proc = nullptr;

LRESULT CALLBACK dark_listview_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NOTIFY) {
        auto* hdr = reinterpret_cast<LPNMHDR>(lp);
        HWND lv_hdr = ListView_GetHeader(hwnd);
        if (hdr && hdr->hwndFrom == lv_hdr && hdr->code == NM_CUSTOMDRAW) {
            auto* cd = reinterpret_cast<LPNMCUSTOMDRAW>(lp);
            if (cd->dwDrawStage == CDDS_PREPAINT) {
                HBRUSH bg = CreateSolidBrush(Palette::BgCard);
                FillRect(cd->hdc, &cd->rc, bg);
                DeleteObject(bg);
                return CDRF_NOTIFYITEMDRAW;
            }
            if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
                HBRUSH bg = CreateSolidBrush(Palette::BgCard);
                FillRect(cd->hdc, &cd->rc, bg);
                DeleteObject(bg);
                HPEN p = CreatePen(PS_SOLID, 1, Palette::BorderSubtle);
                HGDIOBJ op = SelectObject(cd->hdc, p);
                MoveToEx(cd->hdc, cd->rc.right - 1, cd->rc.top + 4, nullptr);
                LineTo(cd->hdc, cd->rc.right - 1, cd->rc.bottom - 4);
                MoveToEx(cd->hdc, cd->rc.left, cd->rc.bottom - 1, nullptr);
                LineTo(cd->hdc, cd->rc.right, cd->rc.bottom - 1);
                SelectObject(cd->hdc, op);
                DeleteObject(p);
                wchar_t txt[64] = {};
                HDITEMW hdi = {};
                hdi.mask = HDI_TEXT;
                hdi.pszText = txt;
                hdi.cchTextMax = 64;
                Header_GetItem(lv_hdr, static_cast<int>(cd->dwItemSpec), &hdi);
                SetBkMode(cd->hdc, TRANSPARENT);
                SetTextColor(cd->hdc, Palette::TextMuted);
                SelectObject(cd->hdc, g_app.res.font_semibold);
                RECT tr = cd->rc;
                tr.left += g_app.S(6);
                DrawTextW(cd->hdc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                return CDRF_SKIPDEFAULT;
            }
        }
    }
    return CallWindowProcW(g_orig_lv_proc, hwnd, msg, wp, lp);
}

void create_all_controls(HWND hwnd) {
    HINSTANCE inst = GetModuleHandleW(nullptr);

    auto make_btn = [&](int tab, int id, const wchar_t* txt, ButtonKind kind) -> HWND {
        HWND c = CreateWindowExW(0, L"BUTTON", txt, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                 0, 0, 100, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                 inst, nullptr);
        g_app.btn_kind[id] = kind;
        g_app.btn_hover[id] = false;
        install_button_hover(c, &g_app.btn_hover[id]);
        if (tab >= 0 && tab < 5) g_app.tab_ctrls[tab].push_back(c);
        return c;
    };

    auto make_ctrl = [&](int tab, const wchar_t* cls, const wchar_t* txt, DWORD style, DWORD ex, int id) -> HWND {
        HWND c = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                 0, 0, 100, 26, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                 inst, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.res.font_regular), TRUE);
        fr::ThemeEngine::instance().apply_to_child_control(c, g_app.self_profile);
        if (tab >= 0 && tab < 5) g_app.tab_ctrls[tab].push_back(c);
        return c;
    };

    // Sidebar navigation buttons (5 views + Minimize to Tray)
    g_app.nav_btns[0] = make_btn(-1, IDC_NAV_APPS,    L"Applications",        ButtonKind::NavItemActive);
    g_app.nav_btns[1] = make_btn(-1, IDC_NAV_USEARCH, L"UltraSearch & Find",  ButtonKind::NavItem);
    g_app.nav_btns[2] = make_btn(-1, IDC_NAV_CONFIG,  L"Profiles & Config",   ButtonKind::NavItem);
    g_app.nav_btns[3] = make_btn(-1, IDC_NAV_IFEO,    L"IFEO Auto-Hook",      ButtonKind::NavItem);
    g_app.nav_btns[4] = make_btn(-1, IDC_NAV_DIAG,    L"System & Diagnostics",ButtonKind::NavItem);
    g_app.btn_tray    = make_btn(-1, IDC_NAV_TRAY,    L"Minimize to Tray",    ButtonKind::Secondary);

    // ===== TAB 0: APPLICATIONS =====
    make_btn(0, IDC_BTN_SCAN_DIR,       L"Scan Folder...",  ButtonKind::Secondary);
    make_btn(0, IDC_BTN_SCAN_INSTALLED, L"Scan Installed",  ButtonKind::Secondary);
    make_btn(0, IDC_BTN_ADD_EXE,        L"Add EXE...",      ButtonKind::Secondary);
    make_btn(0, IDC_BTN_LOAD_SAMPLES,   L"Load Samples",    ButtonKind::Secondary);
    g_app.edit_filter = make_ctrl(0, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 0, IDC_EDIT_FILTER);
    SendMessageW(g_app.edit_filter, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Filter apps or type..."));

    g_app.cmb_backend = make_ctrl(0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_CMB_BACKEND);
    add_combo_items(g_app.cmb_backend, {L"Auto (Best)", L"DComp + D2D1.1", L"D2D 1.0 (Win7)", L"Direct3D 9 (XP)", L"GDI Styling Only"});

    g_app.cmb_backdrop = make_ctrl(0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_CMB_BACKDROP);
    add_combo_items(g_app.cmb_backdrop, {L"Mica", L"Mica Alt", L"Acrylic", L"Dark Solid", L"None"});

    g_app.cmb_smartdark = make_ctrl(0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_CMB_SMARTDARK);
    add_combo_items(g_app.cmb_smartdark, {L"Full Smart-Dark Shader", L"SysColor Remap Only", L"Chrome Only", L"Off"});

    g_app.chk_xpchrome = make_ctrl(0, L"BUTTON", L"Force XP Chrome", BS_AUTOCHECKBOX, 0, IDC_CHK_XPCHROME);

    g_app.list = make_ctrl(0, WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER, 0, IDC_LISTVIEW);
    ListView_SetExtendedListViewStyle(g_app.list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    ListView_SetBkColor(g_app.list, Palette::BgInput);
    ListView_SetTextBkColor(g_app.list, Palette::BgInput);
    ListView_SetTextColor(g_app.list, Palette::TextPrimary);

    // Custom dark painting for SysHeader32 (ListView column header) on XP through Win11
    g_orig_lv_proc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_app.list, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&dark_listview_proc)));
    HWND lv_hdr = ListView_GetHeader(g_app.list);
    if (lv_hdr) {
        fr::ThemeEngine::instance().apply_to_child_control(lv_hdr, g_app.self_profile);
    }

    auto add_col = [&](int i, const wchar_t* title, int w) {
        LVCOLUMNW col = {};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = const_cast<wchar_t*>(title);
        col.cx = g_app.S(w);
        ListView_InsertColumn(g_app.list, i, &col);
    };
    add_col(0, L"Application", 168);
    add_col(1, L"Type",        132);
    add_col(2, L"Arch",        56);
    add_col(3, L"Score",       52);
    add_col(4, L"Status",      74);
    add_col(5, L"Path",        260);

    make_btn(0, IDC_BTN_SAVE_APP_PROFILE, L"Save Per-App Preset", ButtonKind::Secondary);
    make_btn(0, IDC_BTN_LAUNCH,           L"Launch Modernized",   ButtonKind::Primary);
    make_btn(0, IDC_BTN_CONSOLE,          L"GPU Console",         ButtonKind::Secondary);
    make_btn(0, IDC_BTN_WRAP,             L"Deploy Proxy",        ButtonKind::Secondary);
    make_btn(0, IDC_BTN_UNWRAP,           L"Remove Proxy",        ButtonKind::Danger);
    make_btn(0, IDC_BTN_PATCH,            L"Static PE Patch",     ButtonKind::Secondary);
    make_btn(0, IDC_BTN_UNPATCH,          L"Unpatch (.bak)",      ButtonKind::Danger);
    make_btn(0, IDC_BTN_ADD_IFEO,         L"+ IFEO",              ButtonKind::Secondary);

    // ===== TAB 1: ULTRASEARCH & ULTRAFIND =====
    make_btn(1, IDC_US_BTN_MFT_C,      L"UltraFind (Best)",  ButtonKind::Primary);
    make_btn(1, IDC_US_BTN_FOLDER,     L"Folder...",         ButtonKind::Secondary);
    make_btn(1, IDC_US_BTN_RUNNING,    L"Running",           ButtonKind::Secondary);
    make_btn(1, IDC_US_BTN_SHORTCUTS,  L"Shortcuts",         ButtonKind::Secondary);
    make_btn(1, IDC_US_BTN_SYNC_USN,   L"Sync USN",          ButtonKind::Secondary);
    make_btn(1, IDC_US_BTN_DUPLICATES, L"Duplicates",        ButtonKind::Secondary);

    g_app.us_preset = make_ctrl(1, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_US_CMB_PRESET);
    for (const auto& pr : fr::UltraSearchEngine::builtin_presets()) {
        std::wstring lbl = fr::utf8_to_wide(pr.label);
        SendMessageW(g_app.us_preset, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl.c_str()));
    }
    SendMessageW(g_app.us_preset, CB_SETCURSEL, 0, 0);

    g_app.us_query = make_ctrl(1, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 0, IDC_US_EDIT_QUERY);
    SendMessageW(g_app.us_query, EM_SETCUEBANNER, TRUE,
                 reinterpret_cast<LPARAM>(L"UltraSearch (Ctrl+Alt+F): bits:32 score>=70 framework:vb6|mfc|mshtml -signed"));

    // Multi-select enabled (no LVS_SINGLESEL) for bulk batch operations!
    g_app.us_list = make_ctrl(1, WC_LISTVIEWW, L"", LVS_REPORT | LVS_SHOWSELALWAYS | WS_BORDER, 0, IDC_US_LISTVIEW);
    ListView_SetExtendedListViewStyle(g_app.us_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    ListView_SetBkColor(g_app.us_list, Palette::BgInput);
    ListView_SetTextBkColor(g_app.us_list, Palette::BgInput);
    ListView_SetTextColor(g_app.us_list, Palette::TextPrimary);
    SetWindowLongPtrW(g_app.us_list, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&dark_listview_proc));
    if (HWND uh = ListView_GetHeader(g_app.us_list)) {
        fr::ThemeEngine::instance().apply_to_child_control(uh, g_app.self_profile);
    }

    auto add_us_col = [&](int i, const wchar_t* title, int w) {
        LVCOLUMNW col = {};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = const_cast<wchar_t*>(title);
        col.cx = g_app.S(w);
        ListView_InsertColumn(g_app.us_list, i, &col);
    };
    add_us_col(0, L"Application", 172);
    add_us_col(1, L"Type",        132);
    add_us_col(2, L"Arch",        56);
    add_us_col(3, L"Score",       52);
    add_us_col(4, L"Size",        72);
    add_us_col(5, L"Status",      74);
    add_us_col(6, L"Path",        320);

    make_btn(1, IDC_US_BTN_LAUNCH,     L"Launch Modern",   ButtonKind::Primary);
    make_btn(1, IDC_US_BTN_LAUNCH_HUD, L"Launch + HUD",    ButtonKind::Secondary);
    make_btn(1, IDC_US_BTN_ATTACH,     L"Hot-Attach",      ButtonKind::Secondary);
    make_btn(1, IDC_US_BTN_SHORTCUT,   L"+ Shortcut",      ButtonKind::Secondary);
    make_btn(1, IDC_US_BTN_ULTRAV,     L"UltraView2",      ButtonKind::Secondary);
    make_btn(1, IDC_US_BTN_WRAP,       L"Batch Proxy",     ButtonKind::Secondary);
    make_btn(1, IDC_US_BTN_PATCH,      L"Batch Patch",     ButtonKind::Secondary);
    make_btn(1, IDC_US_BTN_UNPATCH,    L"Unpatch",         ButtonKind::Danger);

    // ===== TAB 2: PROFILES & CONFIG =====
    g_app.cfg_backend   = make_ctrl(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_CFG_BACKEND);
    add_combo_items(g_app.cfg_backend, {L"Auto (Best)", L"DComp + D2D1.1", L"D2D 1.0 (Win7)", L"Direct3D 9 (XP)", L"GDI Styling Only"});
    g_app.cfg_themepack = make_ctrl(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_CFG_THEMEPACK);
    add_combo_items(g_app.cfg_themepack, {L"Win11 Dark", L"Mica Light", L"Midnight OLED", L"Solarized Dark", L"Retro Aero", L"XP Luna Dark"});
    g_app.cfg_backdrop  = make_ctrl(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_CFG_BACKDROP);
    add_combo_items(g_app.cfg_backdrop, {L"Mica", L"Mica Alt", L"Acrylic", L"Dark Solid", L"None"});
    g_app.cfg_smartdark = make_ctrl(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_CFG_SMARTDARK);
    add_combo_items(g_app.cfg_smartdark, {L"Full Smart-Dark Shader", L"SysColor Remap Only", L"Chrome Only", L"Off"});
    g_app.cfg_dpi       = make_ctrl(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_CFG_DPI);
    add_combo_items(g_app.cfg_dpi, {L"Virtual-DPI GPU (Recommended)", L"Per-Monitor V2 Raw", L"System DPI", L"Unaware"});

    g_app.cfg_strength  = make_ctrl(2, L"EDIT", L"0.85", WS_BORDER | ES_AUTOHSCROLL, 0, IDC_CFG_STRENGTH);
    g_app.cfg_threshold = make_ctrl(2, L"EDIT", L"0.72", WS_BORDER | ES_AUTOHSCROLL, 0, IDC_CFG_THRESHOLD);
    g_app.cfg_fpslimit  = make_ctrl(2, L"EDIT", L"0",    WS_BORDER | ES_AUTOHSCROLL, 0, IDC_CFG_FPSLIMIT);
    g_app.cfg_dosbox    = make_ctrl(2, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 0, IDC_CFG_DOSBOX);
    g_app.cfg_otvdm     = make_ctrl(2, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 0, IDC_CFG_OTVDM);
    make_btn(2, IDC_CFG_DOSBOX_BROWSE, L"Browse...", ButtonKind::Secondary);
    make_btn(2, IDC_CFG_OTVDM_BROWSE,  L"Browse...", ButtonKind::Secondary);

    g_app.cfg_darktitle  = make_ctrl(2, L"BUTTON", L"Dark Titlebar && Frame",      BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_DARKTITLE);
    g_app.cfg_rounded    = make_ctrl(2, L"BUTTON", L"Rounded Window Corners",      BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_ROUNDED);
    g_app.cfg_dwrite     = make_ctrl(2, L"BUTTON", L"DirectWrite Crisp Text",      BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_DWRITE);
    g_app.cfg_vsync      = make_ctrl(2, L"BUTTON", L"GPU VSync Presentation",      BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_VSYNC);
    g_app.cfg_shift      = make_ctrl(2, L"BUTTON", L"Hold Shift to Bypass Hooks",  BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_SHIFT);
    g_app.cfg_mica_bleed = make_ctrl(2, L"BUTTON", L"Mica Client-Area Bleed",      BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_MICA_BLEED);
    g_app.cfg_memdc      = make_ctrl(2, L"BUTTON", L"MemDC Vector/Text Replay",    BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_MEMDC);
    g_app.cfg_watchdog   = make_ctrl(2, L"BUTTON", L"Crash-Watchdog Safe Mode",    BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_WATCHDOG);
    g_app.cfg_myterms    = make_ctrl(2, L"BUTTON", L"Use MyTerms for Console Apps",BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_MYTERMS);
    g_app.cfg_modfonts   = make_ctrl(2, L"BUTTON", L"Modernize Legacy Fonts",      BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_MODFONTS);
    g_app.cfg_resizedlg  = make_ctrl(2, L"BUTTON", L"Resizable Fixed Dialogs",     BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_RESIZEDLG);
    g_app.cfg_watch      = make_ctrl(2, L"BUTTON", L"Background Program Watcher",  BS_AUTOCHECKBOX, 0, IDC_CFG_CHK_WATCH);
    g_app.cfg_avx_redirect = make_ctrl(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_CFG_AVX_REDIRECT);
    add_combo_items(g_app.cfg_avx_redirect, {L"Auto (SSE CPUs)", L"Off", L"Emulate (#UD Trap)", L"Emulate + Spoof API"});

    make_btn(2, IDC_CFG_BTN_SAVE,        L"Save fastredirect.json", ButtonKind::Primary);
    make_btn(2, IDC_CFG_BTN_RELOAD,      L"Reload",                 ButtonKind::Secondary);
    make_btn(2, IDC_CFG_BTN_EXPORT_PROF, L"Export Profile...",      ButtonKind::Secondary);
    make_btn(2, IDC_CFG_BTN_IMPORT_PROF, L"Import Profile...",      ButtonKind::Secondary);
    make_btn(2, IDC_CFG_BTN_RESET_WD,    L"Reset Watchdog",         ButtonKind::Danger);

    // ===== TAB 3: IFEO AUTO-HOOK =====
    g_app.ifeo_edit = make_ctrl(3, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 0, IDC_IFEO_EDIT_NAME);
    SendMessageW(g_app.ifeo_edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"e.g. oldapp.exe"));
    make_btn(3, IDC_IFEO_BTN_ADD,     L"Register IFEO Hook", ButtonKind::Primary);
    make_btn(3, IDC_IFEO_BTN_REMOVE,  L"Remove Selected",    ButtonKind::Danger);
    make_btn(3, IDC_IFEO_BTN_REFRESH, L"Refresh",            ButtonKind::Secondary);
    g_app.ifeo_list = make_ctrl(3, L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 0, IDC_IFEO_LIST);

    // ===== TAB 4: SYSTEM & DIAGNOSTICS =====
    make_btn(4, IDC_DIAG_BTN_INST_OTVDM,    L"Install otvdm",            ButtonKind::Secondary);
    make_btn(4, IDC_DIAG_BTN_INST_DOSBOX,   L"Install DOSBox-X",         ButtonKind::Secondary);
    make_btn(4, IDC_DIAG_BTN_INST_DGVOODOO, L"Install dgVoodoo2",        ButtonKind::Secondary);
    make_btn(4, IDC_DIAG_BTN_INST_MYTERMS,  L"Install MyTerms",          ButtonKind::Secondary);
    make_btn(4, IDC_DIAG_BTN_UPDATE,        L"Check Updates",            ButtonKind::Secondary);
    make_btn(4, IDC_DIAG_BTN_SHELL_MENU,    L"Toggle Explorer Submenu",  ButtonKind::Secondary);
    make_btn(4, IDC_DIAG_BTN_SHELL_URI,     L"Toggle fastredirect://",   ButtonKind::Secondary);
    make_btn(4, IDC_DIAG_BTN_EXPORT_CAT,    L"Export Launcher Catalog",  ButtonKind::Secondary);
    make_btn(4, IDC_DIAG_BTN_WATCHER,       L"Toggle Live Watcher",      ButtonKind::Secondary);
    make_btn(4, IDC_DIAG_BTN_TEST_DCOMP,    L"Test DComp + Mica Sample", ButtonKind::Primary);
    make_btn(4, IDC_DIAG_BTN_TEST_XP,       L"Test XP D3D9 + Chrome",    ButtonKind::Secondary);
    make_btn(4, IDC_DIAG_BTN_TEST_CONSOLE,  L"Test GPU Console Sample",  ButtonKind::Secondary);

    // Status bar
    auto& os = fr::OsLoader::instance();
    os.ensure_graphics_loaded();
    std::wstring init_st = L"Ready  •  Host: " + fr::utf8_to_wide(os.tier_name()) +
                           L" (Build " + std::to_wstring(os.version.build) + L")  •  Drag & drop any legacy .exe to inspect";
    g_app.status = make_ctrl(-1, L"STATIC", init_st.c_str(), SS_ENDELLIPSIS, 0, IDC_STATUS);
    SendMessageW(g_app.status, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.res.font_small), TRUE);
}

void paint_inspector_card(HDC hdc, const RECT& rc) {
    draw_card(hdc, rc, L"Executable Inspector", g_app.res.font_semibold);
    const auto* item = g_app.selected_item();

    SetBkMode(hdc, TRANSPARENT);
    int x = rc.left + g_app.S(14);
    int w = (rc.right - rc.left) - g_app.S(28);
    int y = rc.top + g_app.S(46);

    if (!item) {
        SelectObject(hdc, g_app.res.font_regular);
        SetTextColor(hdc, Palette::TextMuted);
        RECT tr = {x, y, x + w, y + g_app.S(60)};
        DrawTextW(hdc, L"Select an application on the left or drag & drop any .exe / .com file to view PE headers, manifest flags, and legacy score.",
                  -1, &tr, DT_LEFT | DT_WORDBREAK);
        return;
    }

    // Filename
    SelectObject(hdc, g_app.res.font_semibold);
    SetTextColor(hdc, Palette::TextPrimary);
    std::wstring fname = fr::get_filename_w(item->path);
    RECT nr = {x, y, x + w, y + g_app.S(22)};
    DrawTextW(hdc, fname.c_str(), -1, &nr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += g_app.S(24);

    // Score bar
    SelectObject(hdc, g_app.res.font_small);
    SetTextColor(hdc, Palette::TextMuted);
    std::wstring slbl = L"Legacy Modernization Score: " + std::to_wstring(item->legacy_score) + L" / 100";
    RECT slr = {x, y, x + w, y + g_app.S(16)};
    DrawTextW(hdc, slbl.c_str(), -1, &slr, DT_LEFT | DT_SINGLELINE);
    y += g_app.S(18);

    RECT bar = {x, y, x + w, y + g_app.S(10)};
    draw_score_bar(hdc, bar, item->legacy_score);
    y += g_app.S(18);

    // Metadata rows
    auto draw_kv = [&](const wchar_t* k, const std::wstring& v, COLORREF vc = Palette::TextPrimary) {
        if (y + g_app.S(18) > rc.bottom - g_app.S(52)) return;
        SelectObject(hdc, g_app.res.font_small);
        SetTextColor(hdc, Palette::TextMuted);
        RECT kr = {x, y, x + g_app.S(98), y + g_app.S(17)};
        DrawTextW(hdc, k, -1, &kr, DT_LEFT | DT_SINGLELINE);
        SetTextColor(hdc, vc);
        RECT vr = {x + g_app.S(100), y, x + w, y + g_app.S(17)};
        DrawTextW(hdc, v.c_str(), -1, &vr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += g_app.S(19);
    };

    draw_kv(L"Classification:", fr::utf8_to_wide(fr::to_string(item->kind)), Palette::AccentCyan);
    if (item->framework != fr::LegacyFramework::None) {
        draw_kv(L"Framework:", fr::utf8_to_wide(fr::to_string(item->framework)), Palette::BadgePatched);
    }
    draw_kv(L"Architecture:", std::to_wstring(item->bits) + L"-bit");
    draw_kv(L"Subsystem:", std::to_wstring(item->major_subsys_ver) + L"." + std::to_wstring(item->minor_subsys_ver));
    draw_kv(L"DPI Manifest:", item->has_dpi_manifest ? L"Present" : L"Missing (Legacy)",
            item->has_dpi_manifest ? Palette::ScoreLow : Palette::ScoreHigh);
    draw_kv(L"ComCtl32 v6:", item->has_comctl_v6 ? L"Enabled" : L"Missing (Classic)",
            item->has_comctl_v6 ? Palette::ScoreLow : Palette::ScoreHigh);
    draw_kv(L"Authenticode:", item->is_signed ? L"Signed (Use Proxy/Launch)" : L"Unsigned (Patchable)",
            item->is_signed ? Palette::ScoreHigh : Palette::TextPrimary);

    std::wstring status_s = item->is_already_patched ? L"Statically Patched (.fredir)"
                          : item->has_proxy_deployed ? L"Drop-in Proxy Deployed"
                          : L"Original / Unmodified";
    draw_kv(L"Deployment:", status_s,
            item->is_already_patched ? Palette::BadgePatched
            : item->has_proxy_deployed ? Palette::BadgeWrapped : Palette::TextMuted);

    // Reasons list
    y += g_app.S(6);
    if (!item->reasons.empty() && y + g_app.S(36) < rc.bottom - g_app.S(52)) {
        SelectObject(hdc, g_app.res.font_semibold);
        SetTextColor(hdc, Palette::TextMuted);
        RECT rh = {x, y, x + w, y + g_app.S(16)};
        DrawTextW(hdc, L"Detection Signals:", -1, &rh, DT_LEFT | DT_SINGLELINE);
        y += g_app.S(18);

        SelectObject(hdc, g_app.res.font_small);
        SetTextColor(hdc, Palette::TextPrimary);
        for (const auto& rsn : item->reasons) {
            if (y + g_app.S(18) > rc.bottom - g_app.S(52)) break;
            std::wstring line = L"• " + fr::utf8_to_wide(rsn);
            RECT lr = {x, y, x + w, y + g_app.S(16)};
            DrawTextW(hdc, line.c_str(), -1, &lr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            y += g_app.S(17);
        }
    }

    // Top imported DLLs
    y += g_app.S(6);
    if (!item->imports.empty() && y + g_app.S(32) < rc.bottom - g_app.S(52)) {
        SelectObject(hdc, g_app.res.font_semibold);
        SetTextColor(hdc, Palette::TextMuted);
        RECT ih = {x, y, x + w, y + g_app.S(16)};
        DrawTextW(hdc, L"Imported DLLs:", -1, &ih, DT_LEFT | DT_SINGLELINE);
        y += g_app.S(18);

        std::wstring joined;
        for (size_t i = 0; i < item->imports.size() && i < 8; ++i) {
            if (i > 0) joined += L", ";
            joined += fr::utf8_to_wide(item->imports[i]);
        }
        SelectObject(hdc, g_app.res.font_mono);
        SetTextColor(hdc, Palette::TextMuted);
        RECT ir = {x, y, x + w, rc.bottom - g_app.S(50)};
        DrawTextW(hdc, joined.c_str(), -1, &ir, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
    }
}

void paint_main_canvas(HWND hwnd, HDC hdc, int w, int h) {
    // Double-buffer background & cards to avoid any flicker
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old_bmp = SelectObject(mem, bmp);

    RECT full = {0, 0, w, h};
    FillRect(mem, &full, g_app.res.br_window);

    // Sidebar rail
    int sb_w = g_app.S(205);
    RECT sb_rc = {0, 0, sb_w, h};
    FillRect(mem, &sb_rc, g_app.res.br_sidebar);

    HPEN div_pen = CreatePen(PS_SOLID, 1, Palette::BorderSubtle);
    HGDIOBJ old_p = SelectObject(mem, div_pen);
    MoveToEx(mem, sb_w, 0, nullptr);
    LineTo(mem, sb_w, h);
    SelectObject(mem, old_p);
    DeleteObject(div_pen);

    // Sidebar branding header (icon + title + subtitle)
    if (g_app.res.app_icon) {
        DrawIconEx(mem, g_app.S(16), g_app.S(18), g_app.res.app_icon,
                   g_app.S(36), g_app.S(36), 0, nullptr, DI_NORMAL);
    }
    SetBkMode(mem, TRANSPARENT);
    SelectObject(mem, g_app.res.font_title);
    SetTextColor(mem, Palette::TextPrimary);
    RECT brand_rc = {g_app.S(60), g_app.S(16), sb_w - g_app.S(10), g_app.S(38)};
    DrawTextW(mem, L"FastRedirect", -1, &brand_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(mem, g_app.res.font_small);
    SetTextColor(mem, Palette::AccentCyan);
    RECT sub_rc = {g_app.S(60), g_app.S(38), sb_w - g_app.S(10), g_app.S(54)};
    DrawTextW(mem, L"XP → Win11 GPU Engine", -1, &sub_rc, DT_LEFT | DT_TOP | DT_SINGLELINE);

    // Sidebar footer badge
    SelectObject(mem, g_app.res.font_small);
    SetTextColor(mem, Palette::TextSubtle);
    RECT foot_rc = {g_app.S(16), h - g_app.S(46), sb_w - g_app.S(12), h - g_app.S(12)};
    std::wstring ver_info = L"Native C++17 (" + std::to_wstring(sizeof(void*) * 8) + L"-bit)\nMSVCRT XP ABI Clean";
    DrawTextW(mem, ver_info.c_str(), -1, &foot_rc, DT_LEFT | DT_WORDBREAK);

    // Main Content Area Header
    int cx = sb_w + g_app.S(18);
    int cw = w - cx - g_app.S(18);
    const wchar_t* titles[5] = {
        L"Legacy Applications & Modernization",
        L"UltraFind & UltraSearch — Instant Drive Discovery",
        L"Global Profiles & fastredirect.json",
        L"IFEO Transparent Auto-Hook Manager",
        L"Host Capabilities & Live Diagnostics"
    };
    const wchar_t* subtitles[5] = {
        L"Scan folders or drag & drop Win32/DOS/Console binaries to launch, wrap, or statically PE-patch.",
        L"NTFS MFT whole-drive indexer + sub-millisecond Everything-style query engine (right-click any result for actions).",
        L"Configure default GPU backend, Win11 Mica backdrop, Smart-Dark shader parameters, and 16-bit emulators.",
        L"Register Image File Execution Options debugger hooks (recursion-safe) to modernize apps automatically on launch.",
        L"Runtime-detected OS tier and dynamically loaded DirectComposition, Direct2D, Direct3D 9, and ConPTY capabilities."
    };

    SelectObject(mem, g_app.res.font_title);
    SetTextColor(mem, Palette::TextPrimary);
    RECT hdr_rc = {cx, g_app.S(14), cx + cw, g_app.S(38)};
    DrawTextW(mem, titles[g_app.active_tab], -1, &hdr_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    SelectObject(mem, g_app.res.font_small);
    SetTextColor(mem, Palette::TextMuted);
    RECT shdr_rc = {cx, g_app.S(38), cx + cw, g_app.S(56)};
    DrawTextW(mem, subtitles[g_app.active_tab], -1, &shdr_rc, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    if (g_app.active_tab == 0) {
        // Preset labels
        int py = g_app.S(106);
        SelectObject(mem, g_app.res.font_small);
        SetTextColor(mem, Palette::TextMuted);
        RECT l1 = {cx, py + g_app.S(4), cx + g_app.S(60), py + g_app.S(22)};
        RECT l2 = {cx + g_app.S(208), py + g_app.S(4), cx + g_app.S(266), py + g_app.S(22)};
        RECT l3 = {cx + g_app.S(394), py + g_app.S(4), cx + g_app.S(462), py + g_app.S(22)};
        DrawTextW(mem, L"Backend:", -1, &l1, DT_LEFT | DT_SINGLELINE);
        DrawTextW(mem, L"Backdrop:", -1, &l2, DT_LEFT | DT_SINGLELINE);
        DrawTextW(mem, L"Dark Mode:", -1, &l3, DT_LEFT | DT_SINGLELINE);

        // Right-side PE Inspector Card
        int insp_w = std::min(g_app.S(315), std::max(g_app.S(240), cw / 3));
        int list_y = py + g_app.S(36);
        int list_h = h - list_y - g_app.S(82);
        int list_w = cw - insp_w - g_app.S(14);
        RECT insp_rc = {cx + list_w + g_app.S(14), list_y, cx + cw, list_y + std::max(g_app.S(120), list_h)};
        paint_inspector_card(mem, insp_rc);
    } else if (g_app.active_tab == 1) {
        // UltraSearch query stats strip above results ListView
        int sy = g_app.S(136);
        SelectObject(mem, g_app.res.font_small);
        SetTextColor(mem, Palette::AccentCyan);
        RECT sr = {cx, sy, cx + cw, sy + g_app.S(18)};
        DrawTextW(mem, g_app.us_stats_line.c_str(), -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else if (g_app.active_tab == 2) {
        // Config cards
        RECT card1 = {cx, g_app.S(66), cx + cw, g_app.S(330)};
        draw_card(mem, card1, L"Default Rendering, Theme Packs, DPI & Watchdog Profile", g_app.res.font_semibold);

        RECT card2 = {cx, g_app.S(340), cx + cw, g_app.S(454)};
        draw_card(mem, card2, L"16-bit DOS & Win16 Emulator Delegation Paths", g_app.res.font_semibold);

        SelectObject(mem, g_app.res.font_regular);
        SetTextColor(mem, Palette::TextMuted);
        int cy = g_app.S(106);
        auto lbl = [&](int x, int y, const wchar_t* t) {
            RECT r = {x, y + g_app.S(3), x + g_app.S(152), y + g_app.S(23)};
            DrawTextW(mem, t, -1, &r, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
        };
        lbl(cx + g_app.S(18), cy,          L"GPU Backend:");
        lbl(cx + g_app.S(18), cy + g_app.S(34),  L"Theme Pack:");
        lbl(cx + g_app.S(18), cy + g_app.S(68),  L"Window Backdrop:");
        lbl(cx + g_app.S(18), cy + g_app.S(102), L"Smart-Dark Mode:");
        lbl(cx + g_app.S(18), cy + g_app.S(136), L"DPI Strategy:");
        lbl(cx + g_app.S(18), cy + g_app.S(170), L"Str / Thr / FPS:");
        lbl(cx + g_app.S(664), cy + g_app.S(80), L"AVX/AVX2 -> SSE:");
        lbl(cx + g_app.S(18), g_app.S(380),      L"DOSBox-X Path:");
        lbl(cx + g_app.S(18), g_app.S(416),      L"otvdm / winevdm:");
    } else if (g_app.active_tab == 3) {
        RECT card = {cx, g_app.S(70), cx + cw, h - g_app.S(40)};
        draw_card(mem, card, L"Registered IFEO Applications (Requires Administrator)", g_app.res.font_semibold);
    } else if (g_app.active_tab == 4) {
        RECT card1 = {cx, g_app.S(66), cx + cw, g_app.S(258)};
        draw_card(mem, card1, L"Host Graphics, CPU ISA & OS Capabilities (Zero Vista+ Static Imports)", g_app.res.font_semibold);

        auto& os = fr::OsLoader::instance();
        os.ensure_shell_loaded();
        os.ensure_graphics_loaded();
        static fr::CpuIsaCapabilities s_cpu_caps = fr::detect_host_cpu_isa();

        struct CapRow { const wchar_t* name; std::wstring detail; bool ok; };
        std::vector<CapRow> rows = {
            {L"Host OS Tier", fr::utf8_to_wide(os.tier_name()) + L" (" + std::to_wstring(os.version.major) + L"." +
                              std::to_wstring(os.version.minor) + L" build " + std::to_wstring(os.version.build) + L")", true},
            {L"Host CPU ISA / AVX->SSE", fr::utf8_to_wide(s_cpu_caps.summary()) +
                              (s_cpu_caps.needs_avx_redirect() ? L" [AVX/AVX2->SSE VEH Ready]" : L" [Native AVX2+]"), true},
            {L"Win10/11 DirectComposition + D2D 1.1", os.has_dcomp_d2d() ? L"Available (Hardware / WARP)" : L"Unavailable", os.has_dcomp_d2d()},
            {L"Win7 Direct2D 1.0 + DirectWrite",      os.has_d2d_win7()  ? L"Available (GDI Interop)" : L"Unavailable", os.has_d2d_win7()},
            {L"XP SP3+ Direct3D 9 / 9Ex Backend",     os.has_d3d9()      ? L"Available (D3D9Ex + XP D3D9)" : L"Unavailable", os.has_d3d9()},
            {L"Win11 Mica / HLSL PS 4.0/2.0",         (os.has_dwm_mica() ? L"Mica + " : L"Fallback + ") +
                                                      std::wstring(os.pD3DCompile ? L"GPU Smart-Dark Shader" : L"CPU Shader"), os.has_dwm_mica()}
        };

        int y = g_app.S(102);
        for (const auto& r : rows) {
            SelectObject(mem, g_app.res.font_semibold);
            SetTextColor(mem, Palette::TextPrimary);
            RECT nr = {cx + g_app.S(16), y, cx + g_app.S(265), y + g_app.S(20)};
            DrawTextW(mem, r.name, -1, &nr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

            RECT badge = {cx + g_app.S(272), y + g_app.S(1), cx + g_app.S(346), y + g_app.S(18)};
            draw_rounded_box(mem, badge, 4,
                             r.ok ? RGB(0x16, 0x3A, 0x2B) : RGB(0x3A, 0x2E, 0x1A),
                             r.ok ? Palette::BadgePatched : Palette::ScoreHigh, 1);
            SelectObject(mem, g_app.res.font_small);
            SetTextColor(mem, r.ok ? Palette::BadgePatched : Palette::ScoreHigh);
            DrawTextW(mem, r.ok ? L"READY" : L"FALLBACK", -1, &badge, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            SelectObject(mem, g_app.res.font_regular);
            SetTextColor(mem, Palette::TextMuted);
            RECT dr = {cx + g_app.S(358), y, cx + cw - g_app.S(16), y + g_app.S(20)};
            DrawTextW(mem, r.detail.c_str(), -1, &dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            y += g_app.S(24);
        }

        // Companion Integrations card (2-column grid + inline installer row)
        RECT card2 = {cx, g_app.S(266), cx + cw, g_app.S(444)};
        draw_card(mem, card2, L"Companion Integrations (Inline Download & Auto-Discovery)", g_app.res.font_semibold);

        int col_w = (cw - g_app.S(40)) / 2;
        for (size_t i = 0; i < g_app.companions.size() && i < 8; ++i) {
            const auto& c = g_app.companions[i];
            int col = static_cast<int>(i % 2);
            int row = static_cast<int>(i / 2);
            int ix = cx + g_app.S(16) + col * (col_w + g_app.S(12));
            int iy = g_app.S(304) + row * g_app.S(25);

            SelectObject(mem, g_app.res.font_semibold);
            SetTextColor(mem, Palette::TextPrimary);
            RECT nr = {ix, iy, ix + g_app.S(112), iy + g_app.S(20)};
            std::wstring nm = fr::utf8_to_wide(c.name);
            DrawTextW(mem, nm.c_str(), -1, &nr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

            RECT bdg = {ix + g_app.S(116), iy + g_app.S(1), ix + g_app.S(172), iy + g_app.S(18)};
            COLORREF bgc = c.live_running ? RGB(0x10, 0x3D, 0x4A) : (c.available ? RGB(0x16, 0x3A, 0x2B) : RGB(0x2A, 0x2A, 0x30));
            COLORREF fgc = c.live_running ? Palette::AccentCyan : (c.available ? Palette::BadgePatched : Palette::TextMuted);
            draw_rounded_box(mem, bdg, 4, bgc, fgc, 1);
            SelectObject(mem, g_app.res.font_small);
            SetTextColor(mem, fgc);
            DrawTextW(mem, c.live_running ? L"LIVE" : (c.available ? L"READY" : L"NONE"),
                      -1, &bdg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            SetTextColor(mem, Palette::TextMuted);
            RECT dr = {ix + g_app.S(180), iy, ix + col_w, iy + g_app.S(20)};
            std::wstring det = fr::utf8_to_wide(c.detail);
            DrawTextW(mem, det.c_str(), -1, &dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }

        RECT card3 = {cx, g_app.S(450), cx + cw, g_app.S(558)};
        std::wstring shell_hdr = L"Shell Hooks (Explorer: " +
                                 std::wstring(fr::ShellIntegration::is_explorer_context_menu_registered() ? L"ON" : L"OFF") +
                                 L" | URI: " +
                                 std::wstring(fr::ShellIntegration::is_uri_protocol_registered() ? L"ON" : L"OFF") +
                                 L" | Live Watcher: " +
                                 std::wstring(g_app.watcher.is_running() ? L"ACTIVE" : L"OFF") +
                                 L") & Sample Verification";
        draw_card(mem, card3, shell_hdr.c_str(), g_app.res.font_semibold);
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old_bmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

LRESULT handle_listview_customdraw(LPNMLVCUSTOMDRAW cd) {
    switch (cd->nmcd.dwDrawStage) {
        case CDDS_PREPAINT:
            return CDRF_NOTIFYITEMDRAW;
        case CDDS_ITEMPREPAINT:
            // Prevent default white Windows selection rectangle so our dark selection fill shows cleanly
            cd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS);
            return CDRF_NOTIFYSUBITEMDRAW;
        case CDDS_SUBITEM | CDDS_ITEMPREPAINT: {
            cd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS);
            size_t row = static_cast<size_t>(cd->nmcd.dwItemSpec);
            bool selected = (ListView_GetItemState(g_app.list, static_cast<int>(row), LVIS_SELECTED) & LVIS_SELECTED) != 0;
            cd->clrTextBk = selected ? Palette::BgRowSel
                          : (row % 2 == 0) ? Palette::BgInput : Palette::BgRowAlt;
            cd->clrText = selected ? RGB(255, 255, 255) : Palette::TextPrimary;

            if (row < g_app.filtered_indices.size()) {
                const auto& item = g_app.all_items[g_app.filtered_indices[row]];
                if (cd->iSubItem == 1) {
                    cd->clrText = Palette::AccentCyan;
                } else if (cd->iSubItem == 3) {
                    cd->clrText = (item.legacy_score >= 75) ? Palette::ScoreHigh
                                : (item.legacy_score >= 40) ? Palette::ScoreMid
                                                            : Palette::ScoreLow;
                } else if (cd->iSubItem == 4) {
                    cd->clrText = item.is_already_patched ? Palette::BadgePatched
                                : item.has_proxy_deployed ? Palette::BadgeWrapped
                                : item.is_signed ? Palette::ScoreHigh : Palette::TextMuted;
                } else if (cd->iSubItem == 5) {
                    cd->clrText = Palette::TextMuted;
                }
            }
            return CDRF_NEWFONT;
        }
    }
    return CDRF_DODEFAULT;
}

LRESULT handle_us_listview_customdraw(LPNMLVCUSTOMDRAW cd) {
    switch (cd->nmcd.dwDrawStage) {
        case CDDS_PREPAINT:
            return CDRF_NOTIFYITEMDRAW;
        case CDDS_ITEMPREPAINT:
            cd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS);
            return CDRF_NOTIFYSUBITEMDRAW;
        case CDDS_SUBITEM | CDDS_ITEMPREPAINT: {
            cd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS);
            size_t row = static_cast<size_t>(cd->nmcd.dwItemSpec);
            bool selected = (ListView_GetItemState(g_app.us_list, static_cast<int>(row), LVIS_SELECTED) & LVIS_SELECTED) != 0;
            cd->clrTextBk = selected ? Palette::BgRowSel
                          : (row % 2 == 0) ? Palette::BgInput : Palette::BgRowAlt;
            cd->clrText = selected ? RGB(255, 255, 255) : Palette::TextPrimary;

            if (row < g_app.us_matched.size()) {
                const auto& item = g_app.uf_entries[g_app.us_matched[row]].info;
                if (cd->iSubItem == 1) cd->clrText = Palette::AccentCyan;
                else if (cd->iSubItem == 3) {
                    cd->clrText = (item.legacy_score >= 75) ? Palette::ScoreHigh
                                : (item.legacy_score >= 40) ? Palette::ScoreMid : Palette::ScoreLow;
                } else if (cd->iSubItem == 5) {
                    cd->clrText = item.is_already_patched ? Palette::BadgePatched
                                : item.has_proxy_deployed ? Palette::BadgeWrapped
                                : item.is_signed ? Palette::ScoreHigh : Palette::TextMuted;
                } else if (cd->iSubItem == 4 || cd->iSubItem == 6) {
                    cd->clrText = Palette::TextMuted;
                }
            }
            return CDRF_NEWFONT;
        }
    }
    return CDRF_DODEFAULT;
}

void add_tray_icon(HWND hwnd) {
    if (g_app.tray_active) return;
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = FR_TRAY_UID;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY_ICON;
    nid.hIcon = g_app.res.app_icon ? g_app.res.app_icon : LoadIconW(nullptr, IDI_APPLICATION);
    wcsncpy(nid.szTip, L"FastRedirect Studio — Press Ctrl+Alt+F for UltraSearch", 127);
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        g_app.tray_active = true;
    }
}

void remove_tray_icon(HWND hwnd) {
    if (!g_app.tray_active) return;
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = FR_TRAY_UID;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_app.tray_active = false;
}

void restore_from_tray(HWND hwnd, bool focus_ultrasearch) {
    ShowWindow(hwnd, SW_SHOW);
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
    if (focus_ultrasearch) {
        g_app.switch_tab(1);
        if (g_app.us_query) {
            SetFocus(g_app.us_query);
            SendMessageW(g_app.us_query, EM_SETSEL, 0, -1);
        }
    }
}

void show_tray_balloon(HWND hwnd, const std::wstring& title, const std::wstring& body) {
    if (!g_app.tray_active) return;
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = FR_TRAY_UID;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    wcsncpy(nid.szInfoTitle, title.c_str(), 63);
    wcsncpy(nid.szInfo, body.c_str(), 255);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void start_live_watcher(HWND hwnd) {
    if (g_app.watcher.is_running()) return;
    fr::WatchOptions wopts;
    wopts.mode = fr::parse_watch_mode(g_app.config.watch_mode);
    wopts.min_score = g_app.config.watch_min_score;
    wopts.runtime_dir = fr::get_module_dir_w();
    wopts.watch_always = g_app.config.watch_always;
    wopts.watch_ignore = g_app.config.watch_ignore;
    g_app.watcher.start(wopts, [hwnd](const fr::WatchEvent& ev) {
        auto* copy = new fr::WatchEvent(ev);
        PostMessageW(hwnd, WM_APP_WATCH_EVENT, 0, reinterpret_cast<LPARAM>(copy));
    });
}

struct CompanionInstallReq {
    HWND target = nullptr;
    std::string id;
    fr::GlobalConfig cfg;
};

DWORD WINAPI companion_install_thread(LPVOID param) {
    auto* req = reinterpret_cast<CompanionInstallReq*>(param);
    auto* msg_out = new std::string();
    bool ok = fr::CompanionManager::install_companion(
        req->id, req->cfg, fr::GlobalConfig::default_user_config_path(), nullptr, *msg_out);
    PostMessageW(req->target, WM_APP_COMPANION_DONE, ok ? 1 : 0, reinterpret_cast<LPARAM>(msg_out));
    delete req;
    return 0;
}

DWORD WINAPI update_check_thread(LPVOID param) {
    HWND target = reinterpret_cast<HWND>(param);
    auto* res = new fr::UpdateCheckResult(fr::Updater::check_for_update());
    PostMessageW(target, WM_APP_UPDATE_DONE, res->ok ? 1 : 0, reinterpret_cast<LPARAM>(res));
    return 0;
}

void start_async_companion_install(HWND hwnd, const std::string& id) {
    if (g_app.busy_download) {
        g_app.set_status(L"A companion download is already in progress...");
        return;
    }
    g_app.busy_download = true;
    g_app.set_status(L"Downloading & installing " + fr::utf8_to_wide(id) + L" inline...");
    auto* req = new CompanionInstallReq();
    req->target = hwnd;
    req->id = id;
    req->cfg = g_app.config;
    HANDLE h = CreateThread(nullptr, 0, &companion_install_thread, req, 0, nullptr);
    if (h) CloseHandle(h);
    else { delete req; g_app.busy_download = false; }
}

void show_tray_menu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_TRAY_FLYOUT,    L"Open Taskbar Watcher Flyout (Ctrl+Alt+W)");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_TRYACTIVE, L"Try Live Hook on Active Window (Ctrl+Alt+H)");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_USEARCH,   L"UltraSearch Quick Launch (Ctrl+Alt+F)");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_OPEN,      L"Open FastRedirect Studio");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_RUNNING,   L"Scan Running Legacy Processes");
    AppendMenuW(menu, MF_STRING | (g_app.watcher.is_running() ? MF_CHECKED : 0),
                IDM_TRAY_WATCHER, L"Live Legacy Program Watcher");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT,      L"Exit FastRedirect");
    SetForegroundWindow(hwnd);
    POINT pt = {};
    GetCursorPos(&pt);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void flyout_set_status(const std::wstring& s) {
    if (g_app.fly_status) SetWindowTextW(g_app.fly_status, s.c_str());
    g_app.set_status(s);
}

void flyout_refresh_windows() {
    if (!g_app.fly_list) return;
    SendMessageW(g_app.fly_list, LB_RESETCONTENT, 0, 0);
    g_app.fly_windows = fr::enumerate_hookable_windows();
    g_app.fly_scores.clear();

    struct Row { fr::ActiveWindowTarget win; int score; int bits; };
    std::vector<Row> rows;
    rows.reserve(g_app.fly_windows.size());
    for (const auto& w : g_app.fly_windows) {
        auto inf = fr::inspect_binary(w.exe_path);
        rows.push_back({w, inf.valid ? inf.legacy_score : 0, inf.valid ? inf.bits : 0});
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.win.title < b.win.title;
    });

    g_app.fly_windows.clear();
    for (const auto& r : rows) {
        g_app.fly_windows.push_back(r.win);
        g_app.fly_scores.push_back(r.score);
        std::wstring fname = fr::get_filename_w(r.win.exe_path);
        wchar_t line[320];
        swprintf(line, 320, L"[%02d | %d-bit] %ls — %ls",
                 r.score, r.bits, fname.c_str(), r.win.title.c_str());
        SendMessageW(g_app.fly_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line));
    }
    if (!g_app.fly_windows.empty()) {
        SendMessageW(g_app.fly_list, LB_SETCURSEL, 0, 0);
    }
}

float flyout_selected_scale() {
    static const float kScales[] = {1.0f, 1.25f, 1.35f, 1.50f, 1.75f, 2.0f};
    int idx = g_app.fly_scale ? static_cast<int>(SendMessageW(g_app.fly_scale, CB_GETCURSEL, 0, 0)) : 0;
    if (idx < 0 || idx >= 6) idx = 0;
    return kScales[idx];
}

void flyout_apply_try_profile(const std::wstring& exe_path) {
    std::string key = fr::to_lower_a(fr::wide_to_utf8(fr::get_filename_w(exe_path)));
    fr::AppProfile prof = g_app.config.resolve_for_exe(exe_path);
    prof.ui_scale = flyout_selected_scale();
    prof.font_scale = (prof.ui_scale > 1.05f) ? std::min(1.5f, 1.0f + (prof.ui_scale - 1.0f) * 0.5f) : 1.0f;
    prof.modernize_fonts = g_app.fly_fonts && (SendMessageW(g_app.fly_fonts, BM_GETCHECK, 0, 0) == BST_CHECKED);
    prof.resizable_dialogs = g_app.fly_resize && (SendMessageW(g_app.fly_resize, BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_app.config.apps[key] = prof;
    g_app.config.save_to_file(fr::GlobalConfig::default_user_config_path());
}

void try_hook_active_window_live(HWND main_hwnd) {
    fr::ActiveWindowTarget fg;
    if (!fr::get_foreground_window_target(fg)) {
        show_tray_balloon(main_hwnd, L"FastRedirect Try-Live", L"No hookable foreground window active.");
        g_app.set_status(L"Ctrl+Alt+H: No hookable foreground window active.");
        return;
    }
    flyout_apply_try_profile(fg.exe_path);
    std::string msg;
    bool ok = fr::attach_to_running_process(fg.pid, fr::get_module_dir_w(), msg);
    std::wstring fname = fr::get_filename_w(fg.exe_path);
    std::wstring status = (ok ? L"Live-hooked " : L"Attach failed for ") + fname + L" — " + fr::utf8_to_wide(msg);
    flyout_set_status(status);
    show_tray_balloon(main_hwnd,
                      ok ? (L"Trying FastRedirect on " + fname) : L"FastRedirect Attach Failed",
                      ok ? L"Press Ctrl+Shift+F12 ([P]=Make Permanent) or Ctrl+Alt+W to lock in."
                         : fr::utf8_to_wide(msg));
}

LRESULT CALLBACK flyout_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            fr::ThemeEngine::instance().apply_to_window(hwnd, g_app.self_profile);
            auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int x, int y, int w, int h, int id) {
                HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                         g_app.S(x), g_app.S(y), g_app.S(w), g_app.S(h),
                                         hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                         GetModuleHandleW(nullptr), nullptr);
                SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.res.font_regular), TRUE);
                return c;
            };
            mk(L"BUTTON", L"Watcher",  BS_PUSHBUTTON, 224, 10, 76, 26, IDC_FLY_BTN_WATCHER);
            mk(L"BUTTON", L"Studio",   BS_PUSHBUTTON, 306, 10, 80, 26, IDC_FLY_BTN_STUDIO);
            g_app.fly_list = mk(L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 14, 48, 372, 168, IDC_FLY_LIST);

            g_app.fly_scale = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 14, 224, 112, 160, IDC_FLY_CMB_SCALE);
            const wchar_t* scales[] = {L"UI 1.00x", L"UI 1.25x", L"UI 1.35x", L"UI 1.50x", L"UI 1.75x", L"UI 2.00x"};
            for (const wchar_t* s : scales) SendMessageW(g_app.fly_scale, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));
            SendMessageW(g_app.fly_scale, CB_SETCURSEL, 1, 0);

            g_app.fly_fonts = mk(L"BUTTON", L"Modern Fonts", BS_AUTOCHECKBOX, 134, 226, 118, 22, IDC_FLY_CHK_FONTS);
            g_app.fly_resize = mk(L"BUTTON", L"Resize Dialogs", BS_AUTOCHECKBOX, 256, 226, 130, 22, IDC_FLY_CHK_RESIZE);
            SendMessageW(g_app.fly_fonts, BM_SETCHECK, BST_CHECKED, 0);
            SendMessageW(g_app.fly_resize, BM_SETCHECK, BST_CHECKED, 0);

            mk(L"BUTTON", L"Try Live Hook (On-The-Fly)", BS_DEFPUSHBUTTON, 14, 258, 286, 32, IDC_FLY_BTN_TRY);
            mk(L"BUTTON", L"Refresh",                    BS_PUSHBUTTON,    306, 258, 80, 32, IDC_FLY_BTN_REFRESH);

            mk(L"BUTTON", L"Make Permanent (Proxy)", BS_PUSHBUTTON, 14, 300, 182, 30, IDC_FLY_BTN_PERM_PROXY);
            mk(L"BUTTON", L"PE Patch (.fredir)",     BS_PUSHBUTTON, 204, 300, 182, 30, IDC_FLY_BTN_PERM_PATCH);
            mk(L"BUTTON", L"Always Auto-Hook",       BS_PUSHBUTTON, 14, 336, 182, 28, IDC_FLY_BTN_PERM_WATCH);
            mk(L"BUTTON", L"Undo / Revert",          BS_PUSHBUTTON, 204, 336, 182, 28, IDC_FLY_BTN_REVERT);

            g_app.fly_status = mk(L"STATIC", L"Select a window -> Try Live Hook -> Make Permanent if it works!",
                                  SS_ENDELLIPSIS, 14, 374, 372, 36, IDC_FLY_STATUS);
            SendMessageW(g_app.fly_status, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.res.font_small), TRUE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, g_app.res.br_card);
            HPEN pen = CreatePen(PS_SOLID, 1, Palette::BorderStrong);
            HGDIOBJ op = SelectObject(hdc, pen);
            HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Rectangle(hdc, 0, 0, rc.right, rc.bottom);
            SelectObject(hdc, ob);
            SelectObject(hdc, op);
            DeleteObject(pen);

            SetBkMode(hdc, TRANSPARENT);
            SelectObject(hdc, g_app.res.font_semibold);
            SetTextColor(hdc, Palette::AccentCyan);
            RECT tr = {g_app.S(14), g_app.S(10), g_app.S(220), g_app.S(36)};
            std::wstring hdr = std::wstring(L"FastRedirect Flyout • ") +
                               (g_app.watcher.is_running() ? L"WATCHING" : L"READY");
            DrawTextW(hdc, hdr.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, Palette::TextPrimary);
            SetBkColor(hdc, (msg == WM_CTLCOLORLISTBOX) ? Palette::BgInput : Palette::BgCard);
            return reinterpret_cast<LRESULT>((msg == WM_CTLCOLORLISTBOX) ? g_app.res.br_input : g_app.res.br_card);
        }
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && g_app.auto_exit_ms == 0) {
                ShowWindow(hwnd, SW_HIDE);
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            break;
        case WM_COMMAND: {
            int id = LOWORD(wp);
            std::wstring rt_dir = fr::get_module_dir_w();
            if (id == IDC_FLY_BTN_REFRESH) {
                flyout_refresh_windows();
                flyout_set_status(L"Refreshed " + std::to_wstring(g_app.fly_windows.size()) + L" open window(s).");
                return 0;
            }
            if (id == IDC_FLY_BTN_STUDIO) {
                ShowWindow(hwnd, SW_HIDE);
                restore_from_tray(g_app.hwnd, false);
                return 0;
            }
            if (id == IDC_FLY_BTN_WATCHER) {
                SendMessageW(g_app.hwnd, WM_COMMAND, MAKEWPARAM(IDM_TRAY_WATCHER, 0), 0);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            int sel = g_app.fly_list ? static_cast<int>(SendMessageW(g_app.fly_list, LB_GETCURSEL, 0, 0)) : -1;
            if (sel < 0 || static_cast<size_t>(sel) >= g_app.fly_windows.size()) {
                flyout_set_status(L"Select an open application window from the list first.");
                return 0;
            }
            const auto target = g_app.fly_windows[static_cast<size_t>(sel)];
            std::wstring cli = rt_dir + L"\\fastredirect.exe";
            if (!fr::file_exists_w(cli)) cli = rt_dir + L"\\fastredirect32.exe";

            if (id == IDC_FLY_BTN_TRY) {
                flyout_apply_try_profile(target.exe_path);
                std::string msg;
                bool ok = fr::attach_to_running_process(target.pid, rt_dir, msg);
                flyout_set_status(fr::utf8_to_wide(ok ? (msg + " — Works? Click Make Permanent!") : msg));
                return 0;
            }
            if (id == IDC_FLY_BTN_PERM_PROXY || id == IDC_FLY_BTN_PERM_PATCH || id == IDC_FLY_BTN_PERM_WATCH) {
                flyout_apply_try_profile(target.exe_path);
                std::string method = (id == IDC_FLY_BTN_PERM_PATCH) ? "patch"
                                   : (id == IDC_FLY_BTN_PERM_WATCH) ? "watch" : "proxy";
                std::string msg;
                fr::make_app_permanent(target.exe_path, method, rt_dir, cli, msg);
                g_app.config = fr::GlobalConfig::load_for_current_process(rt_dir);
                if (method == "watch" && !g_app.watcher.is_running()) start_live_watcher(g_app.hwnd);
                flyout_set_status(fr::utf8_to_wide(msg));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_FLY_BTN_REVERT) {
                std::string m1, m2;
                bool r1 = fr::remove_proxy_wrapper(target.exe_path, m1);
                auto r2 = fr::unpatch_executable(target.exe_path);
                std::string fname = fr::to_lower_a(fr::wide_to_utf8(fr::get_filename_w(target.exe_path)));
                auto& wa = g_app.config.watch_always;
                wa.erase(std::remove(wa.begin(), wa.end(), fname), wa.end());
                g_app.config.save_to_file(fr::GlobalConfig::default_user_config_path());
                flyout_set_status(L"Reverted permanent rules for " + fr::get_filename_w(target.exe_path) +
                                  ((r1 || r2.ok) ? L" (proxy/patch removed)" : L" (watch rule cleared)"));
                return 0;
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void toggle_taskbar_flyout(HWND main_hwnd) {
    if (!g_app.flyout_hwnd || !IsWindow(g_app.flyout_hwnd)) {
        static bool registered = false;
        if (!registered) {
            WNDCLASSW wc = {};
            wc.lpfnWndProc = flyout_wnd_proc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            wc.lpszClassName = L"FastRedirectFlyoutWnd";
            RegisterClassW(&wc);
            registered = true;
        }
        g_app.flyout_hwnd = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
            L"FastRedirectFlyoutWnd", L"FastRedirect Watcher Flyout",
            WS_POPUP | WS_CLIPCHILDREN,
            0, 0, g_app.S(400), g_app.S(422),
            main_hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    }
    if (!g_app.flyout_hwnd) return;

    if (IsWindowVisible(g_app.flyout_hwnd)) {
        ShowWindow(g_app.flyout_hwnd, SW_HIDE);
        return;
    }

    RECT wa = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int fw = g_app.S(400);
    int fh = g_app.S(422);
    int fx = wa.right - fw - g_app.S(12);
    int fy = wa.bottom - fh - g_app.S(12);
    SetWindowPos(g_app.flyout_hwnd, HWND_TOPMOST, fx, fy, fw, fh, SWP_SHOWWINDOW);
    flyout_refresh_windows();
    SetForegroundWindow(g_app.flyout_hwnd);
    InvalidateRect(g_app.flyout_hwnd, nullptr, TRUE);
}

void show_us_context_menu(HWND hwnd) {
    auto items = g_app.selected_us_items();
    if (items.empty()) return;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_CTX_LAUNCH,     L"Launch Modernized");
    AppendMenuW(menu, MF_STRING, IDM_CTX_LAUNCH_HUD, L"Launch with GPU HUD");
    AppendMenuW(menu, MF_STRING, IDM_CTX_ATTACH,     L"Hot-Attach to Live Running Process");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_CTX_OPEN_DIR,   L"Open Containing Folder");
    AppendMenuW(menu, MF_STRING, IDM_CTX_COPY_PATH,  L"Copy Full Path");
    AppendMenuW(menu, MF_STRING, IDM_CTX_SHORTCUT,   L"Create Modernized Desktop Shortcut");
    AppendMenuW(menu, MF_STRING, IDM_CTX_ULTRAV,     L"Deploy UltraView2 Bridge (WebView2/MSHTML)");
    AppendMenuW(menu, MF_STRING, IDM_CTX_DGVOODOO,   L"Deploy dgVoodoo2 Bridge (DirectDraw/D3D8)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    std::wstring n_suffix = (items.size() > 1) ? (L" (" + std::to_wstring(items.size()) + L" selected)") : L"";
    AppendMenuW(menu, MF_STRING, IDM_CTX_WRAP,       (L"Deploy Proxy (version.dll)" + n_suffix).c_str());
    AppendMenuW(menu, MF_STRING, IDM_CTX_PATCH,      (L"Static PE Patch (.fredir + .bak)" + n_suffix).c_str());
    AppendMenuW(menu, MF_STRING, IDM_CTX_UNPATCH,    (L"Unpatch / Restore .bak" + n_suffix).c_str());
    AppendMenuW(menu, MF_STRING, IDM_CTX_IFEO,       L"Register IFEO Auto-Hook");

    POINT pt = {};
    GetCursorPos(&pt);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
}

LRESULT CALLBACK studio_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    LRESULT out = 0;
    if (fr::ThemeEngine::instance().handle_xp_nc_message(hwnd, msg, wp, lp, g_app.self_profile, out)) {
        return out;
    }

    switch (msg) {
        case WM_CREATE: {
            g_app.hwnd = hwnd;
            g_app.dpi = static_cast<int>(fr::DpiMapper::instance().query_hwnd_dpi(hwnd));
            g_app.res.init(GetModuleHandleW(nullptr), g_app.dpi);
            fr::ThemeEngine::instance().apply_to_window(hwnd, g_app.self_profile);
            create_all_controls(hwnd);
            DragAcceptFiles(hwnd, TRUE);
            g_app.load_samples();
            g_app.load_ultrafind_cache_or_samples();
            g_app.switch_tab(g_app.initial_tab);
            g_app.hotkey_registered = RegisterHotKey(hwnd, FR_HOTKEY_USEARCH, MOD_CONTROL | MOD_ALT, 'F') != FALSE;
            g_app.flyout_hotkey_reg = RegisterHotKey(hwnd, FR_HOTKEY_FLYOUT, MOD_CONTROL | MOD_ALT, 'W') != FALSE;
            g_app.tryactive_hotkey_reg = RegisterHotKey(hwnd, FR_HOTKEY_TRYACTIVE, MOD_CONTROL | MOD_ALT, 'H') != FALSE;
            if (g_app.start_in_tray || g_app.start_in_flyout) {
                add_tray_icon(hwnd);
            }
            if (g_app.config.watch_enabled || g_app.start_in_flyout) {
                start_live_watcher(hwnd);
            }
            if (g_app.start_in_flyout) {
                toggle_taskbar_flyout(hwnd);
            }
            SetTimer(hwnd, 203, 15000, nullptr); // Background USN Journal delta sync when in tray
            if (!g_app.screenshot_path.empty()) {
                SetTimer(hwnd, 201, 450, nullptr);
            }
            if (g_app.auto_exit_ms > 0) {
                SetTimer(hwnd, 202, static_cast<UINT>(g_app.auto_exit_ms), nullptr);
            }
            return 0;
        }
        case WM_HOTKEY:
            if (wp == FR_HOTKEY_USEARCH) {
                restore_from_tray(hwnd, true);
                return 0;
            }
            if (wp == FR_HOTKEY_FLYOUT) {
                add_tray_icon(hwnd);
                toggle_taskbar_flyout(hwnd);
                return 0;
            }
            if (wp == FR_HOTKEY_TRYACTIVE) {
                add_tray_icon(hwnd);
                try_hook_active_window_live(hwnd);
                return 0;
            }
            break;
        case WM_APP_TRAY_ICON:
            if (lp == WM_LBUTTONUP) {
                toggle_taskbar_flyout(hwnd);
            } else if (lp == WM_LBUTTONDBLCLK) {
                if (g_app.flyout_hwnd) ShowWindow(g_app.flyout_hwnd, SW_HIDE);
                restore_from_tray(hwnd, false);
            } else if (lp == WM_RBUTTONUP) {
                show_tray_menu(hwnd);
            }
            return 0;
        case WM_CLOSE:
            if (g_app.tray_active && !g_app.force_quit) {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_TIMER:
            if (wp == 201) {
                KillTimer(hwnd, 201);
                save_window_screenshot_bmp(hwnd, g_app.screenshot_path);
            } else if (wp == 202) {
                DestroyWindow(hwnd);
            } else if (wp == 203) {
                if (g_app.tray_active && !IsWindowVisible(hwnd) && !g_app.scanning && !g_app.uf_entries.empty()) {
                    start_async_ultrafind(4);
                }
            }
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = g_app.S(960);
            mmi->ptMinTrackSize.y = g_app.S(580);
            return 0;
        }
        case WM_SIZE:
            g_app.layout(LOWORD(lp), HIWORD(lp));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT cr = {};
            GetClientRect(hwnd, &cr);
            paint_main_canvas(hwnd, hdc, cr.right - cr.left, cr.bottom - cr.top);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_PRINTCLIENT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            RECT cr = {};
            GetClientRect(hwnd, &cr);
            paint_main_canvas(hwnd, hdc, cr.right - cr.left, cr.bottom - cr.top);
            return 0;
        }
        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            if (dis && dis->CtlType == ODT_BUTTON) {
                int id = static_cast<int>(dis->CtlID);
                ButtonKind kind = g_app.btn_kind.count(id) ? g_app.btn_kind[id] : ButtonKind::Secondary;
                bool hov = g_app.btn_hover.count(id) ? g_app.btn_hover[id] : false;
                HFONT f = (kind == ButtonKind::Primary || kind == ButtonKind::NavItemActive)
                              ? g_app.res.font_semibold : g_app.res.font_regular;
                draw_fluent_button(dis, kind, hov, f);
                return TRUE;
            }
            break;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            HWND ctrl = reinterpret_cast<HWND>(lp);
            SetTextColor(hdc, (ctrl == g_app.status) ? Palette::TextMuted : Palette::TextPrimary);
            bool in_card = (g_app.active_tab == 2 && ctrl != g_app.status);
            SetBkColor(hdc, in_card ? Palette::BgCard : Palette::BgWindow);
            return reinterpret_cast<LRESULT>(in_card ? g_app.res.br_card : g_app.res.br_window);
        }
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, Palette::TextPrimary);
            SetBkColor(hdc, Palette::BgInput);
            return reinterpret_cast<LRESULT>(g_app.res.br_input);
        }
        case WM_NOTIFY: {
            auto* hdr = reinterpret_cast<LPNMHDR>(lp);
            if (hdr && hdr->hwndFrom == ListView_GetHeader(g_app.list) && hdr->code == NM_CUSTOMDRAW) {
                auto* cd = reinterpret_cast<LPNMCUSTOMDRAW>(lp);
                if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
                    HBRUSH bg = CreateSolidBrush(Palette::BgCard);
                    FillRect(cd->hdc, &cd->rc, bg);
                    DeleteObject(bg);
                    HPEN p = CreatePen(PS_SOLID, 1, Palette::BorderSubtle);
                    HGDIOBJ op = SelectObject(cd->hdc, p);
                    MoveToEx(cd->hdc, cd->rc.right - 1, cd->rc.top + 4, nullptr);
                    LineTo(cd->hdc, cd->rc.right - 1, cd->rc.bottom - 4);
                    MoveToEx(cd->hdc, cd->rc.left, cd->rc.bottom - 1, nullptr);
                    LineTo(cd->hdc, cd->rc.right, cd->rc.bottom - 1);
                    SelectObject(cd->hdc, op);
                    DeleteObject(p);
                    wchar_t txt[64] = {};
                    HDITEMW hdi = {};
                    hdi.mask = HDI_TEXT;
                    hdi.pszText = txt;
                    hdi.cchTextMax = 64;
                    Header_GetItem(hdr->hwndFrom, static_cast<int>(cd->dwItemSpec), &hdi);
                    SetBkMode(cd->hdc, TRANSPARENT);
                    SetTextColor(cd->hdc, Palette::TextMuted);
                    SelectObject(cd->hdc, g_app.res.font_semibold);
                    RECT tr = cd->rc;
                    tr.left += g_app.S(6);
                    DrawTextW(cd->hdc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                    return CDRF_SKIPDEFAULT;
                }
            }
            if (hdr && hdr->idFrom == IDC_LISTVIEW) {
                if (hdr->code == NM_CUSTOMDRAW) {
                    return handle_listview_customdraw(reinterpret_cast<LPNMLVCUSTOMDRAW>(lp));
                }
                if (hdr->code == LVN_ITEMCHANGED) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                if (hdr->code == NM_DBLCLK) {
                    PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDC_BTN_LAUNCH, BN_CLICKED), 0);
                }
            }
            if (hdr && hdr->idFrom == IDC_US_LISTVIEW) {
                if (hdr->code == NM_CUSTOMDRAW) {
                    return handle_us_listview_customdraw(reinterpret_cast<LPNMLVCUSTOMDRAW>(lp));
                }
                if (hdr->code == NM_DBLCLK) {
                    PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDC_US_BTN_LAUNCH, BN_CLICKED), 0);
                }
                if (hdr->code == NM_RCLICK) {
                    show_us_context_menu(hwnd);
                }
            }
            break;
        }
        case WM_APP_UFIND_DONE: {
            auto* payload = reinterpret_cast<UltraFindPayload*>(lp);
            g_app.scanning = false;
            if (payload) {
                g_app.uf_entries = std::move(payload->entries);
                char srcbuf[128];
                std::snprintf(srcbuf, sizeof(srcbuf), "%s (%.0f ms, %llu records)",
                              payload->stats.method.c_str(), payload->stats.elapsed_ms,
                              static_cast<unsigned long long>(payload->stats.total_records));
                g_app.uf_source = srcbuf;
                g_app.run_ultrasearch_query();
                wchar_t msgbuf[256];
                swprintf(msgbuf, 256, L"UltraFind [%hs] indexed %zu apps in %.0f ms%s",
                         payload->stats.method.c_str(), g_app.uf_entries.size(),
                         payload->stats.elapsed_ms,
                         payload->saved_index ? L" (saved ultrafind.idx)" : L"");
                g_app.set_status(msgbuf);
                delete payload;
            }
            return 0;
        }
        case WM_APP_SCAN_DONE: {
            auto* payload = reinterpret_cast<ScanPayload*>(lp);
            g_app.scanning = false;
            if (payload) {
                g_app.all_items = std::move(payload->results);
                g_app.populate_filtered_list();
                g_app.set_status(payload->summary);
                delete payload;
            }
            return 0;
        }
        case WM_APP_COMPANION_DONE: {
            auto* msg = reinterpret_cast<std::string*>(lp);
            g_app.busy_download = false;
            g_app.config = fr::GlobalConfig::load_for_current_process(fr::get_module_dir_w());
            g_app.companions = fr::Integrations::detect_companions(g_app.config, fr::get_module_dir_w());
            if (msg) {
                g_app.set_status(fr::utf8_to_wide(*msg));
                delete msg;
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_APP_UPDATE_DONE: {
            auto* res = reinterpret_cast<fr::UpdateCheckResult*>(lp);
            g_app.busy_download = false;
            if (res) {
                g_app.set_status(fr::utf8_to_wide(res->message));
                delete res;
            }
            return 0;
        }
        case WM_APP_WATCH_EVENT: {
            auto* ev = reinterpret_cast<fr::WatchEvent*>(lp);
            if (ev) {
                std::wstring fname = fr::get_filename_w(ev->exe_path);
                std::wstring title = (ev->kind == fr::WatchEvent::Kind::NewProgramInstalled)
                                         ? L"New Legacy Program Installed"
                                         : (ev->auto_attached ? L"Auto-Modernized Legacy App" : L"Legacy App Detected");
                std::wstring body = fname + L" — " + fr::utf8_to_wide(ev->action_message);
                g_app.set_status(title + L": " + body);
                show_tray_balloon(hwnd, title, body);
                delete ev;
            }
            return 0;
        }
        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(wp);
            UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            g_app.switch_tab(0);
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
            int code = HIWORD(wp);
            std::wstring rt_dir = fr::get_module_dir_w();

            if (id == IDC_EDIT_FILTER && code == EN_CHANGE) {
                g_app.populate_filtered_list();
                return 0;
            }
            if (id == IDC_US_EDIT_QUERY && code == EN_CHANGE) {
                g_app.run_ultrasearch_query();
                return 0;
            }
            if (id == IDC_US_CMB_PRESET && code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(g_app.us_preset, CB_GETCURSEL, 0, 0));
                const auto& presets = fr::UltraSearchEngine::builtin_presets();
                if (sel >= 0 && static_cast<size_t>(sel) < presets.size()) {
                    SetWindowTextW(g_app.us_query, fr::utf8_to_wide(presets[sel].query).c_str());
                    g_app.run_ultrasearch_query();
                }
                return 0;
            }

            // UltraFind & UltraSearch toolbar actions
            if (id == IDC_US_BTN_MFT_C)     { start_async_ultrafind(0, L"C:\\"); return 0; }
            if (id == IDC_US_BTN_FOLDER)    { browse_folder_and_ultrafind(hwnd); return 0; }
            if (id == IDC_US_BTN_RUNNING)   { start_async_ultrafind(2); return 0; }
            if (id == IDC_US_BTN_SHORTCUTS) { start_async_ultrafind(3); return 0; }
            if (id == IDC_US_BTN_SYNC_USN)  { start_async_ultrafind(4); return 0; }
            if (id == IDC_US_BTN_DUPLICATES) {
                auto groups = fr::UltraFindEngine::find_duplicates(g_app.uf_entries);
                if (groups.empty()) {
                    g_app.set_status(L"No duplicate executables found in the current index.");
                } else {
                    std::wstring q = L"name:" + fr::utf8_to_wide(groups.front().filename);
                    SetWindowTextW(g_app.us_query, q.c_str());
                    g_app.run_ultrasearch_query();
                    g_app.set_status(L"Found " + std::to_wstring(groups.size()) +
                                     L" duplicate group(s) — showing top duplicate: " +
                                     fr::utf8_to_wide(groups.front().filename) + L" (" +
                                     std::to_wstring(groups.front().entry_indices.size()) + L" copies).");
                }
                return 0;
            }

            // Tray menu & Minimize to Tray button
            if (id == IDC_NAV_TRAY) {
                add_tray_icon(hwnd);
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            if (id == IDM_TRAY_FLYOUT)    { toggle_taskbar_flyout(hwnd); return 0; }
            if (id == IDM_TRAY_TRYACTIVE) { try_hook_active_window_live(hwnd); return 0; }
            if (id == IDM_TRAY_USEARCH)   { restore_from_tray(hwnd, true); return 0; }
            if (id == IDM_TRAY_OPEN)    { restore_from_tray(hwnd, false); return 0; }
            if (id == IDM_TRAY_RUNNING) { restore_from_tray(hwnd, true); start_async_ultrafind(2); return 0; }
            if (id == IDM_TRAY_WATCHER || id == IDC_DIAG_BTN_WATCHER) {
                if (g_app.watcher.is_running()) {
                    g_app.watcher.stop();
                    g_app.set_status(L"Live Legacy Program Watcher stopped.");
                } else {
                    start_live_watcher(hwnd);
                    g_app.set_status(L"Live Legacy Program Watcher active (monitoring new processes & installs).");
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (id == IDM_TRAY_EXIT)    { g_app.force_quit = true; DestroyWindow(hwnd); return 0; }

            // UltraSearch result actions (including multi-select batch ops & live hot-attach)
            if (id == IDC_US_BTN_LAUNCH || id == IDC_US_BTN_LAUNCH_HUD || id == IDC_US_BTN_ATTACH ||
                id == IDC_US_BTN_SHORTCUT || id == IDC_US_BTN_ULTRAV || id == IDC_US_BTN_WRAP ||
                id == IDC_US_BTN_PATCH || id == IDC_US_BTN_UNPATCH || (id >= IDM_CTX_LAUNCH && id <= IDM_CTX_IFEO)) {
                auto items = g_app.selected_us_items();
                if (items.empty()) {
                    g_app.set_status(L"Select one or more items from UltraSearch results first.");
                    return 0;
                }
                const auto* us_item = items.front();
                const auto& r = us_item->info;
                if (id == IDC_US_BTN_LAUNCH || id == IDM_CTX_LAUNCH ||
                    id == IDC_US_BTN_LAUNCH_HUD || id == IDM_CTX_LAUNCH_HUD) {
                    if (r.kind == fr::BinaryKind::Dos16 || r.kind == fr::BinaryKind::Win16) {
                        auto dr = fr::launch_legacy_16bit(r.path, L"", g_app.config, rt_dir);
                        g_app.set_status(fr::utf8_to_wide(dr.message));
                    } else if (r.kind == fr::BinaryKind::Win32Console) {
                        fr::ConsoleRunOptions copts;
                        copts.exe_path = r.path;
                        copts.profile = g_app.config.resolve_for_exe(r.path);
                        std::string mmsg;
                        if (copts.profile.use_myterms_console &&
                            fr::Integrations::launch_in_myterms(r.path, L"", g_app.config, rt_dir, mmsg)) {
                            g_app.set_status(fr::utf8_to_wide(mmsg));
                        } else {
                            fr::run_gpu_console(copts);
                        }
                    } else {
                        fr::LaunchOptions opts;
                        opts.exe_path = r.path;
                        opts.runtime_dir = rt_dir;
                        opts.env_show_hud = (id == IDC_US_BTN_LAUNCH_HUD || id == IDM_CTX_LAUNCH_HUD);
                        auto lr = fr::launch_and_inject(opts);
                        g_app.set_status(fr::utf8_to_wide(lr.message));
                    }
                    return 0;
                }
                if (id == IDC_US_BTN_ATTACH || id == IDM_CTX_ATTACH) {
                    DWORD pid = us_item->running_pid ? us_item->running_pid
                                                     : fr::find_running_pid_by_name(r.path);
                    if (pid == 0) {
                        g_app.set_status(L"Process is not currently running — click Launch Modern or Running.");
                        return 0;
                    }
                    std::string msg;
                    fr::attach_to_running_process(pid, rt_dir, msg);
                    g_app.set_status(fr::utf8_to_wide(msg));
                    return 0;
                }
                if (id == IDC_US_BTN_SHORTCUT || id == IDM_CTX_SHORTCUT) {
                    std::wstring cli = rt_dir + L"\\fastredirect.exe";
                    if (!fr::file_exists_w(cli)) cli = rt_dir + L"\\fastredirect32.exe";
                    std::wstring created;
                    std::string msg;
                    fr::ShellIntegration::create_modernized_shortcut(r.path, cli, L"", L"", created, msg);
                    g_app.set_status(fr::utf8_to_wide(msg));
                    return 0;
                }
                if (id == IDC_US_BTN_ULTRAV || id == IDM_CTX_ULTRAV) {
                    std::string msg;
                    fr::Integrations::deploy_ultraview2_bridge(r.path, rt_dir, g_app.config, msg);
                    g_app.set_status(fr::utf8_to_wide(msg));
                    return 0;
                }
                if (id == IDM_CTX_DGVOODOO) {
                    std::string msg;
                    fr::Integrations::deploy_dgvoodoo2_bridge(r.path, rt_dir, g_app.config, msg);
                    g_app.set_status(fr::utf8_to_wide(msg));
                    return 0;
                }
                if (id == IDM_CTX_OPEN_DIR) {
                    std::wstring arg = L"/select,\"" + r.path + L"\"";
                    ShellExecuteW(hwnd, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOW);
                    return 0;
                }
                if (id == IDM_CTX_COPY_PATH) {
                    std::wstring all_paths;
                    for (size_t i = 0; i < items.size(); ++i) {
                        if (i > 0) all_paths += L"\r\n";
                        all_paths += items[i]->info.path;
                    }
                    copy_text_to_clipboard(hwnd, all_paths);
                    g_app.set_status(L"Copied " + std::to_wstring(items.size()) + L" path(s) to clipboard.");
                    return 0;
                }
                if (id == IDC_US_BTN_WRAP || id == IDM_CTX_WRAP) {
                    int ok_n = 0, skip_n = 0;
                    std::string last_msg;
                    for (const auto* it : items) {
                        std::string msg;
                        if (fr::deploy_proxy_wrapper(it->info.path, rt_dir, msg)) ++ok_n;
                        else ++skip_n;
                        last_msg = msg;
                    }
                    g_app.set_status(items.size() == 1 ? fr::utf8_to_wide(last_msg)
                                     : (L"Batch Proxy Deploy: " + std::to_wstring(ok_n) + L" succeeded, " +
                                        std::to_wstring(skip_n) + L" skipped."));
                    return 0;
                }
                if (id == IDC_US_BTN_PATCH || id == IDM_CTX_PATCH) {
                    int ok_n = 0, skip_n = 0;
                    std::string last_msg;
                    fr::PatchOptions popts;
                    popts.runtime_dir = rt_dir;
                    for (const auto* it : items) {
                        auto pr = fr::patch_executable(it->info.path, popts);
                        if (pr.ok) ++ok_n; else ++skip_n;
                        last_msg = pr.message;
                    }
                    g_app.set_status(items.size() == 1 ? fr::utf8_to_wide(last_msg)
                                     : (L"Batch Static PE Patch: " + std::to_wstring(ok_n) + L" patched, " +
                                        std::to_wstring(skip_n) + L" skipped (signed/already patched)."));
                    return 0;
                }
                if (id == IDC_US_BTN_UNPATCH || id == IDM_CTX_UNPATCH) {
                    int ok_n = 0, skip_n = 0;
                    std::string last_msg;
                    for (const auto* it : items) {
                        auto pr = fr::unpatch_executable(it->info.path);
                        if (pr.ok) ++ok_n; else ++skip_n;
                        last_msg = pr.message;
                    }
                    g_app.set_status(items.size() == 1 ? fr::utf8_to_wide(last_msg)
                                     : (L"Batch Unpatch (.bak): " + std::to_wstring(ok_n) + L" restored, " +
                                        std::to_wstring(skip_n) + L" skipped."));
                    return 0;
                }
                if (id == IDM_CTX_IFEO) {
                    std::string msg;
                    std::wstring cli = rt_dir + L"\\fastredirect.exe";
                    if (!fr::file_exists_w(cli)) cli = rt_dir + L"\\fastredirect32.exe";
                    fr::ifeo_register(r.path, cli, msg);
                    g_app.set_status(fr::utf8_to_wide(msg));
                    return 0;
                }
            }

            // Sidebar navigation
            if (id >= IDC_NAV_APPS && id <= IDC_NAV_DIAG) {
                g_app.switch_tab(id - IDC_NAV_APPS);
                return 0;
            }

            // Discovery buttons
            if (id == IDC_BTN_SCAN_DIR) { browse_folder_and_scan(hwnd); return 0; }
            if (id == IDC_BTN_SCAN_INSTALLED) { start_async_scan(true); return 0; }
            if (id == IDC_BTN_LOAD_SAMPLES) { g_app.load_samples(); return 0; }
            if (id == IDC_BTN_ADD_EXE) {
                auto f = browse_exe_file(hwnd, L"Select Legacy Executable");
                if (!f.empty()) g_app.add_single_exe(f);
                return 0;
            }

            // Config tab buttons
            if (id == IDC_CFG_DOSBOX_BROWSE) {
                auto f = browse_exe_file(hwnd, L"Select DOSBox-X Executable");
                if (!f.empty()) SetWindowTextW(g_app.cfg_dosbox, f.c_str());
                return 0;
            }
            if (id == IDC_CFG_OTVDM_BROWSE) {
                auto f = browse_exe_file(hwnd, L"Select otvdm / winevdm Executable");
                if (!f.empty()) SetWindowTextW(g_app.cfg_otvdm, f.c_str());
                return 0;
            }
            if (id == IDC_CFG_BTN_SAVE) { g_app.save_controls_to_config(); return 0; }
            if (id == IDC_CFG_BTN_RELOAD) {
                fr::GlobalConfig::load_from_file(g_app.config_path, g_app.config);
                g_app.load_config_to_controls();
                g_app.set_status(L"Reloaded configuration from " + g_app.config_path);
                return 0;
            }
            if (id == IDC_CFG_BTN_EXPORT_PROF) {
                wchar_t file[MAX_PATH * 2] = L"default.frprofile.json";
                OPENFILENAMEW ofn = {};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"FastRedirect Profile (*.frprofile.json)\0*.frprofile.json\0All Files\0*.*\0";
                ofn.lpstrFile = file;
                ofn.nMaxFile = static_cast<DWORD>(sizeof(file) / sizeof(wchar_t));
                ofn.lpstrDefExt = L"json";
                ofn.Flags = OFN_OVERWRITEPROMPT;
                if (GetSaveFileNameW(&ofn)) {
                    std::string msg;
                    fr::Integrations::export_app_profile("default", g_app.config.defaults, file, msg);
                    g_app.set_status(fr::utf8_to_wide(msg));
                }
                return 0;
            }
            if (id == IDC_CFG_BTN_IMPORT_PROF) {
                wchar_t file[MAX_PATH * 2] = {};
                OPENFILENAMEW ofn = {};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"FastRedirect Profile (*.frprofile.json;*.json)\0*.frprofile.json;*.json\0All Files\0*.*\0";
                ofn.lpstrFile = file;
                ofn.nMaxFile = static_cast<DWORD>(sizeof(file) / sizeof(wchar_t));
                ofn.Flags = OFN_FILEMUSTEXIST;
                if (GetOpenFileNameW(&ofn)) {
                    std::string app_name, msg;
                    fr::AppProfile prof;
                    if (fr::Integrations::import_app_profile(file, app_name, prof, msg)) {
                        if (app_name == "default") g_app.config.defaults = prof;
                        else g_app.config.apps[app_name] = prof;
                        g_app.config.save_to_file(g_app.config_path);
                        g_app.load_config_to_controls();
                    }
                    g_app.set_status(fr::utf8_to_wide(msg));
                }
                return 0;
            }
            if (id == IDC_CFG_BTN_RESET_WD) {
                fr::CrashWatchdog::reset();
                g_app.set_status(L"Crash-Watchdog Safe Mode history cleared for all apps.");
                return 0;
            }

            // IFEO tab buttons
            if (id == IDC_IFEO_BTN_REFRESH) { g_app.refresh_ifeo_list(); return 0; }
            if (id == IDC_IFEO_BTN_ADD) {
                wchar_t buf[256] = {};
                GetWindowTextW(g_app.ifeo_edit, buf, 256);
                if (buf[0]) {
                    std::string msg;
                    std::wstring cli = rt_dir + L"\\fastredirect.exe";
                    if (!fr::file_exists_w(cli)) cli = rt_dir + L"\\fastredirect32.exe";
                    fr::ifeo_register(buf, cli, msg);
                    g_app.set_status(fr::utf8_to_wide(msg));
                    g_app.refresh_ifeo_list();
                }
                return 0;
            }
            if (id == IDC_IFEO_BTN_REMOVE) {
                int sel = static_cast<int>(SendMessageW(g_app.ifeo_list, LB_GETCURSEL, 0, 0));
                if (sel >= 0) {
                    wchar_t buf[256] = {};
                    SendMessageW(g_app.ifeo_list, LB_GETTEXT, sel, reinterpret_cast<LPARAM>(buf));
                    std::string msg;
                    fr::ifeo_unregister(buf, msg);
                    g_app.set_status(fr::utf8_to_wide(msg));
                    g_app.refresh_ifeo_list();
                }
                return 0;
            }

            // Diagnostics inline companion installers, updater, shell integration & quick tests
            if (id == IDC_DIAG_BTN_INST_OTVDM)    { start_async_companion_install(hwnd, "otvdm"); return 0; }
            if (id == IDC_DIAG_BTN_INST_DOSBOX)   { start_async_companion_install(hwnd, "dosbox"); return 0; }
            if (id == IDC_DIAG_BTN_INST_DGVOODOO) { start_async_companion_install(hwnd, "dgvoodoo2"); return 0; }
            if (id == IDC_DIAG_BTN_INST_MYTERMS)  { start_async_companion_install(hwnd, "myterms"); return 0; }
            if (id == IDC_DIAG_BTN_UPDATE) {
                if (!g_app.busy_download) {
                    g_app.busy_download = true;
                    g_app.set_status(L"Checking GitLab Releases for FastRedirect updates...");
                    HANDLE h = CreateThread(nullptr, 0, &update_check_thread, hwnd, 0, nullptr);
                    if (h) CloseHandle(h);
                    else g_app.busy_download = false;
                }
                return 0;
            }
            if (id == IDC_DIAG_BTN_SHELL_MENU) {
                std::string msg;
                if (fr::ShellIntegration::is_explorer_context_menu_registered()) {
                    fr::ShellIntegration::unregister_explorer_context_menu(msg);
                } else {
                    std::wstring cli = rt_dir + L"\\fastredirect.exe";
                    if (!fr::file_exists_w(cli)) cli = rt_dir + L"\\fastredirect32.exe";
                    std::wstring ico = fr::file_exists_w(rt_dir + L"\\fastredirect.ico") ? (rt_dir + L"\\fastredirect.ico") : cli;
                    fr::ShellIntegration::register_explorer_context_menu(cli, fr::get_exe_path_w(), ico, msg);
                }
                g_app.set_status(fr::utf8_to_wide(msg));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_DIAG_BTN_SHELL_URI) {
                std::string msg;
                if (fr::ShellIntegration::is_uri_protocol_registered()) {
                    fr::ShellIntegration::unregister_uri_protocol(msg);
                } else {
                    std::wstring cli = rt_dir + L"\\fastredirect.exe";
                    if (!fr::file_exists_w(cli)) cli = rt_dir + L"\\fastredirect32.exe";
                    std::wstring ico = fr::file_exists_w(rt_dir + L"\\fastredirect.ico") ? (rt_dir + L"\\fastredirect.ico") : cli;
                    fr::ShellIntegration::register_uri_protocol(cli, ico, msg);
                }
                g_app.set_status(fr::utf8_to_wide(msg));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_DIAG_BTN_EXPORT_CAT) {
                wchar_t file[MAX_PATH * 2] = L"fastredirect_catalog.json";
                OPENFILENAMEW ofn = {};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"JSON Catalog (*.json)\0*.json\0All Files\0*.*\0";
                ofn.lpstrFile = file;
                ofn.nMaxFile = static_cast<DWORD>(sizeof(file) / sizeof(wchar_t));
                ofn.lpstrDefExt = L"json";
                ofn.Flags = OFN_OVERWRITEPROMPT;
                if (GetSaveFileNameW(&ofn)) {
                    std::wstring cli = rt_dir + L"\\fastredirect.exe";
                    if (!fr::file_exists_w(cli)) cli = rt_dir + L"\\fastredirect32.exe";
                    std::string msg;
                    fr::Integrations::export_launcher_catalog(g_app.uf_entries, cli, file, msg);
                    g_app.set_status(fr::utf8_to_wide(msg));
                }
                return 0;
            }
            if (id == IDC_DIAG_BTN_TEST_DCOMP) {
                fr::LaunchOptions opts;
                opts.exe_path = rt_dir + L"\\samples\\legacy_gdi_app32.exe";
                opts.runtime_dir = rt_dir;
                opts.env_backend = "dcomp";
                opts.env_backdrop = "mica";
                auto lr = fr::launch_and_inject(opts);
                g_app.set_status(fr::utf8_to_wide(lr.message));
                return 0;
            }
            if (id == IDC_DIAG_BTN_TEST_XP) {
                fr::LaunchOptions opts;
                opts.exe_path = rt_dir + L"\\samples\\hardcoded_white_app32.exe";
                opts.runtime_dir = rt_dir;
                opts.env_backend = "d3d9";
                opts.env_force_xp_chrome = true;
                auto lr = fr::launch_and_inject(opts);
                g_app.set_status(fr::utf8_to_wide(lr.message));
                return 0;
            }
            if (id == IDC_DIAG_BTN_TEST_CONSOLE) {
                fr::ConsoleRunOptions copts;
                copts.exe_path = rt_dir + L"\\samples\\legacy_console_app32.exe";
                copts.profile = g_app.config.defaults;
                fr::run_gpu_console(copts);
                return 0;
            }

            // Actions requiring a selected app on Tab 0
            const auto* item = g_app.selected_item();
            if (!item) {
                if (id >= IDC_BTN_LAUNCH && id <= IDC_BTN_SAVE_APP_PROFILE) {
                    g_app.set_status(L"Select an application from the list first.");
                }
                return 0;
            }

            if (id == IDC_BTN_SAVE_APP_PROFILE) {
                std::string key = fr::to_lower_a(fr::wide_to_utf8(fr::get_filename_w(item->path)));
                fr::AppProfile p = g_app.config.defaults;
                p.backend = fr::parse_backend(g_app.combo_backend(g_app.cmb_backend));
                p.backdrop = fr::parse_backdrop(g_app.combo_backdrop(g_app.cmb_backdrop));
                p.smart_dark = fr::parse_smart_dark(g_app.combo_smartdark(g_app.cmb_smartdark));
                p.force_xp_chrome = SendMessageW(g_app.chk_xpchrome, BM_GETCHECK, 0, 0) == BST_CHECKED;
                g_app.config.apps[key] = p;
                g_app.config.save_to_file(g_app.config_path);
                g_app.set_status(L"Saved per-app profile for " + fr::get_filename_w(item->path) + L" to fastredirect.json");
                return 0;
            }
            if (id == IDC_BTN_LAUNCH) {
                if (item->kind == fr::BinaryKind::Dos16 || item->kind == fr::BinaryKind::Win16) {
                    auto dr = fr::launch_legacy_16bit(item->path, L"", g_app.config, rt_dir);
                    g_app.set_status(fr::utf8_to_wide(dr.message));
                } else {
                    fr::LaunchOptions opts;
                    opts.exe_path = item->path;
                    opts.runtime_dir = rt_dir;
                    opts.env_backend = g_app.combo_backend(g_app.cmb_backend);
                    opts.env_backdrop = g_app.combo_backdrop(g_app.cmb_backdrop);
                    opts.env_smart_dark = g_app.combo_smartdark(g_app.cmb_smartdark);
                    opts.env_force_xp_chrome = SendMessageW(g_app.chk_xpchrome, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    auto lr = fr::launch_and_inject(opts);
                    g_app.set_status(fr::utf8_to_wide(lr.message));
                }
                return 0;
            }
            if (id == IDC_BTN_CONSOLE) {
                fr::ConsoleRunOptions copts;
                copts.exe_path = item->path;
                copts.profile = g_app.config.resolve_for_exe(item->path);
                copts.profile.backend = fr::parse_backend(g_app.combo_backend(g_app.cmb_backend));
                copts.profile.backdrop = fr::parse_backdrop(g_app.combo_backdrop(g_app.cmb_backdrop));
                copts.profile.force_xp_chrome = SendMessageW(g_app.chk_xpchrome, BM_GETCHECK, 0, 0) == BST_CHECKED;
                fr::run_gpu_console(copts);
                return 0;
            }
            if (id == IDC_BTN_WRAP) {
                std::string msg;
                fr::deploy_proxy_wrapper(item->path, rt_dir, msg);
                g_app.set_status(fr::utf8_to_wide(msg));
                g_app.refresh_selected_item();
                return 0;
            }
            if (id == IDC_BTN_UNWRAP) {
                std::string msg;
                fr::remove_proxy_wrapper(item->path, msg);
                g_app.set_status(fr::utf8_to_wide(msg));
                g_app.refresh_selected_item();
                return 0;
            }
            if (id == IDC_BTN_PATCH) {
                fr::PatchOptions popts;
                popts.runtime_dir = rt_dir;
                auto pr = fr::patch_executable(item->path, popts);
                g_app.set_status(fr::utf8_to_wide(pr.message));
                g_app.refresh_selected_item();
                return 0;
            }
            if (id == IDC_BTN_UNPATCH) {
                auto pr = fr::unpatch_executable(item->path);
                g_app.set_status(fr::utf8_to_wide(pr.message));
                g_app.refresh_selected_item();
                return 0;
            }
            if (id == IDC_BTN_ADD_IFEO) {
                std::string msg;
                std::wstring cli = rt_dir + L"\\fastredirect.exe";
                if (!fr::file_exists_w(cli)) cli = rt_dir + L"\\fastredirect32.exe";
                fr::ifeo_register(item->path, cli, msg);
                g_app.set_status(fr::utf8_to_wide(msg));
                return 0;
            }
            return 0;
        }
        case WM_DESTROY:
            g_app.watcher.stop();
            if (g_app.flyout_hwnd && IsWindow(g_app.flyout_hwnd)) {
                DestroyWindow(g_app.flyout_hwnd);
                g_app.flyout_hwnd = nullptr;
            }
            if (g_app.hotkey_registered) {
                UnregisterHotKey(hwnd, FR_HOTKEY_USEARCH);
                g_app.hotkey_registered = false;
            }
            if (g_app.flyout_hotkey_reg) {
                UnregisterHotKey(hwnd, FR_HOTKEY_FLYOUT);
                g_app.flyout_hotkey_reg = false;
            }
            if (g_app.tryactive_hotkey_reg) {
                UnregisterHotKey(hwnd, FR_HOTKEY_TRYACTIVE);
                g_app.tryactive_hotkey_reg = false;
            }
            remove_tray_icon(hwnd);
            g_app.res.destroy();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void parse_gui_cmdline() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--screenshot" && i + 1 < argc) {
            g_app.screenshot_path = argv[++i];
        } else if (a == L"--auto-exit-ms" && i + 1 < argc) {
            g_app.auto_exit_ms = _wtoi(argv[++i]);
        } else if (a.rfind(L"--auto-exit-ms=", 0) == 0) {
            g_app.auto_exit_ms = _wtoi(a.c_str() + 15);
        } else if (a == L"--force-xp-chrome") {
            g_app.self_profile.force_xp_chrome = true;
        } else if (a == L"--tray") {
            g_app.start_in_tray = true;
        } else if (a == L"--flyout") {
            g_app.start_in_tray = true;
            g_app.start_in_flyout = true;
        } else if (a == L"--tab" && i + 1 < argc) {
            g_app.initial_tab = std::clamp(_wtoi(argv[++i]), 0, 4);
        }
    }
    LocalFree(argv);
}

} // namespace

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE, LPSTR, int show) {
    CoInitialize(nullptr);
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    std::wstring rt_dir = fr::get_module_dir_w();
    g_app.config_path = rt_dir + L"\\fastredirect.json";
    g_app.config = fr::GlobalConfig::load_for_current_process(rt_dir);
    g_app.self_profile = g_app.config.defaults;
    g_app.self_profile.backdrop = fr::BackdropStyle::Mica;
    g_app.self_profile.smart_dark = fr::SmartDarkMode::SysColorOnly;
    g_app.self_profile.dpi_mode = fr::DpiMode::PerMonitorV2Raw;
    parse_gui_cmdline();

    fr::DpiMapper::instance().init_process(g_app.self_profile);
    fr::ThemeEngine::instance().init_process(g_app.self_profile);

    WNDCLASSW wc = {};
    wc.lpfnWndProc = studio_wnd_proc;
    wc.hInstance = hinst;
    wc.hIcon = LoadIconW(hinst, MAKEINTRESOURCEW(101));
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"FastRedirectStudioWnd";
    RegisterClassW(&wc);

    UINT sys_dpi = fr::DpiMapper::instance().query_hwnd_dpi(nullptr);
    int win_w = MulDiv(1140, static_cast<int>(sys_dpi), 96);
    int win_h = MulDiv(700, static_cast<int>(sys_dpi), 96);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"FastRedirect Studio — Legacy Win32 / DOS GPU Modernizer",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, win_w, win_h,
        nullptr, nullptr, hinst, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, g_app.start_in_tray ? SW_HIDE : show);
    if (!g_app.start_in_tray) UpdateWindow(hwnd);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        // Ctrl+A selects all rows in UltraSearch ListView for bulk batch operations
        if (msg.message == WM_KEYDOWN && msg.wParam == 'A' &&
            (GetKeyState(VK_CONTROL) & 0x8000) && GetFocus() == g_app.us_list) {
            ListView_SetItemState(g_app.us_list, -1, LVIS_SELECTED, LVIS_SELECTED);
            continue;
        }
        // Enter inside UltraSearch query box launches selected app immediately
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && GetFocus() == g_app.us_query) {
            PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDC_US_BTN_LAUNCH, BN_CLICKED), 0);
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CoUninitialize();
    return static_cast<int>(msg.wParam);
}
