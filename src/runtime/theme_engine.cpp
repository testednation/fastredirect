#include "fastredirect/theme_engine.h"
#include "fastredirect/os_loader.h"
#include <unordered_map>

namespace fr {

namespace {

constexpr COLORREF kDarkBg       = RGB(0x1E, 0x1E, 0x1E);
constexpr COLORREF kDarkSurface  = RGB(0x2B, 0x2B, 0x2B);
constexpr COLORREF kDarkMenu     = RGB(0x25, 0x25, 0x26);
constexpr COLORREF kDarkText     = RGB(0xF0, 0xF0, 0xF0);
constexpr COLORREF kDarkSubText  = RGB(0x9E, 0x9E, 0x9E);
constexpr COLORREF kDarkBorder   = RGB(0x3E, 0x3E, 0x42);
constexpr COLORREF kDarkHilight  = RGB(0x4E, 0x4E, 0x54);
constexpr COLORREF kDarkAccent   = RGB(0x00, 0x78, 0xD4);
constexpr COLORREF kDarkTitleAct = RGB(0x20, 0x20, 0x20);
constexpr COLORREF kDarkTitleIn  = RGB(0x2B, 0x2B, 0x2B);
constexpr COLORREF kCloseHover   = RGB(0xC4, 0x2B, 0x1C);
constexpr COLORREF kBtnHover     = RGB(0x3D, 0x3D, 0x3D);

constexpr int kXpCaptionHeight = 32;
constexpr int kXpBorderWidth = 1;
constexpr int kXpButtonWidth = 44;

Mutex g_xp_nc_mutex;
struct XpStateEntry {
    int hover = 0;   // 0=none, 1=min, 2=max, 3=close
    int pressed = 0;
    bool active = true;
};
std::unordered_map<HWND, XpStateEntry> g_xp_states;

} // namespace

ThemeEngine& ThemeEngine::instance() {
    static ThemeEngine inst;
    return inst;
}

ThemeEngine::~ThemeEngine() {
    shutdown();
}

void ThemeEngine::init_process(const AppProfile& profile) {
    LockGuard lock(mutex_);
    if (initialized_) return;
    initialized_ = true;

    auto& os = OsLoader::instance();
    os.ensure_shell_loaded();
    bool want_dark = profile.dark_titlebar || profile.smart_dark != SmartDarkMode::Off;

    if (want_dark) {
        if (os.pSetPreferredAppMode) {
            os.pSetPreferredAppMode(FR_APPMODE_FORCE_DARK);
        } else if (os.pAllowDarkModeForApp) {
            os.pAllowDarkModeForApp(true);
        }
        if (os.pRefreshImmersiveColorPolicyState) {
            os.pRefreshImmersiveColorPolicyState();
        }
        if (os.pFlushMenuThemes) {
            os.pFlushMenuThemes();
        }
    }

    log_msg(LogLevel::Info, "theme", "ThemeEngine initialized (OS=%s, dark=%d, backdrop=%s, xp_chrome=%d)",
            os.tier_name(), want_dark ? 1 : 0, to_string(profile.backdrop),
            profile.force_xp_chrome ? 1 : 0);
}

void ThemeEngine::shutdown() {
    LockGuard lock(mutex_);
    for (int i = 0; i < 32; ++i) {
        if (dark_brushes_[i]) {
            DeleteObject(dark_brushes_[i]);
            dark_brushes_[i] = nullptr;
        }
    }
    initialized_ = false;
}

bool ThemeEngine::should_remap_syscolors(const AppProfile& profile) const {
    return profile.smart_dark == SmartDarkMode::SysColorOnly ||
           profile.smart_dark == SmartDarkMode::SysColorAndShader;
}

COLORREF ThemeEngine::remap_sys_color(int nIndex, COLORREF orig) const {
    switch (nIndex) {
        case COLOR_WINDOW:
        case COLOR_APPWORKSPACE:
            return kDarkBg;
        case COLOR_BTNFACE:
        case COLOR_SCROLLBAR:
        case COLOR_INACTIVECAPTION:
        case COLOR_GRADIENTINACTIVECAPTION:
            return kDarkSurface;
        case COLOR_MENU:
        case COLOR_MENUBAR:
        case COLOR_INFOBK:
            return kDarkMenu;
        case COLOR_WINDOWTEXT:
        case COLOR_BTNTEXT:
        case COLOR_MENUTEXT:
        case COLOR_CAPTIONTEXT:
        case COLOR_INFOTEXT:
            return kDarkText;
        case COLOR_GRAYTEXT:
        case COLOR_INACTIVECAPTIONTEXT:
            return kDarkSubText;
        case COLOR_3DSHADOW:
        case COLOR_3DDKSHADOW:
        case COLOR_WINDOWFRAME:
        case COLOR_ACTIVEBORDER:
        case COLOR_INACTIVEBORDER:
            return kDarkBorder;
        case COLOR_3DHILIGHT:
        case COLOR_3DLIGHT:
            return kDarkHilight;
        case COLOR_HIGHLIGHT:
        case COLOR_MENUHILIGHT:
        case COLOR_HOTLIGHT:
        case COLOR_ACTIVECAPTION:
        case COLOR_GRADIENTACTIVECAPTION:
            return kDarkAccent;
        case COLOR_HIGHLIGHTTEXT:
            return RGB(255, 255, 255);
        default:
            return orig;
    }
}

HBRUSH ThemeEngine::get_dark_sys_brush(int nIndex) {
    if (nIndex < 0 || nIndex >= 32) return nullptr;
    LockGuard lock(mutex_);
    if (!dark_brushes_[nIndex]) {
        COLORREF c = remap_sys_color(nIndex, kDarkBg);
        dark_brushes_[nIndex] = CreateSolidBrush(c);
    }
    return dark_brushes_[nIndex];
}

bool ThemeEngine::uses_custom_xp_chrome(HWND hwnd, const AppProfile& profile) const {
    if (!hwnd || !IsWindow(hwnd)) return false;
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if ((style & WS_CHILD) || !(style & WS_CAPTION)) return false;
    if (profile.force_xp_chrome) return true;
    auto& os = OsLoader::instance();
    if (os.version.tier == OsTier::WinXP) return true;
    if (os.version.tier <= OsTier::Win7 && !os.is_dwm_composition_active()) return true;
    return false;
}

void ThemeEngine::apply_to_window(HWND hwnd, const AppProfile& profile) {
    if (!hwnd || !IsWindow(hwnd)) return;
    auto& os = OsLoader::instance();
    os.ensure_shell_loaded();
    init_process(profile);
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (style & WS_CHILD) {
        apply_to_child_control(hwnd, profile);
        return;
    }

    if (uses_custom_xp_chrome(hwnd, profile)) {
        // Apply rounded region on XP / custom dark chrome
        if (profile.rounded_corners) {
            RECT wr = {};
            if (GetWindowRect(hwnd, &wr)) {
                HRGN rgn = CreateRoundRectRgn(0, 0, (wr.right - wr.left) + 1,
                                              (wr.bottom - wr.top) + 1, 12, 12);
                SetWindowRgn(hwnd, rgn, TRUE);
            }
        }
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        return;
    }

    // Modern Windows (Vista / 7 / 10 / 11) DWM + UxTheme styling
    if (profile.dark_titlebar || profile.smart_dark != SmartDarkMode::Off) {
        if (os.pAllowDarkModeForWindow) {
            os.pAllowDarkModeForWindow(hwnd, true);
        }
        if (os.pDwmSetWindowAttribute) {
            BOOL dark = TRUE;
            if (FAILED(os.pDwmSetWindowAttribute(hwnd, FR_DWMWA_USE_IMMERSIVE_DARK_MODE,
                                                 &dark, sizeof(dark)))) {
                os.pDwmSetWindowAttribute(hwnd, FR_DWMWA_USE_IMMERSIVE_DARK_MODE_PRE20H1,
                                          &dark, sizeof(dark));
            }
        }
    }

    // Rounded corners (Win11 22000+)
    if (os.version.tier >= OsTier::Win11 && os.pDwmSetWindowAttribute) {
        DWORD pref = profile.rounded_corners ? FR_DWMWCP_ROUND : FR_DWMWCP_DONOTROUND;
        os.pDwmSetWindowAttribute(hwnd, FR_DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));
    }

    // Backdrop (Mica / Mica Alt / Acrylic / Win7 Blur)
    if (profile.backdrop != BackdropStyle::None) {
        if (os.has_dwm_mica() && os.pDwmSetWindowAttribute) {
            DWORD sbt = FR_DWMSBT_MAINWINDOW;
            if (profile.backdrop == BackdropStyle::MicaAlt) sbt = FR_DWMSBT_TABBEDWINDOW;
            else if (profile.backdrop == BackdropStyle::Acrylic) sbt = FR_DWMSBT_TRANSIENTWINDOW;
            else if (profile.backdrop == BackdropStyle::DarkSolid) sbt = FR_DWMSBT_NONE;

            os.pDwmSetWindowAttribute(hwnd, FR_DWMWA_SYSTEMBACKDROP_TYPE, &sbt, sizeof(sbt));

            if (profile.backdrop == BackdropStyle::DarkSolid) {
                COLORREF cap = kDarkTitleAct;
                COLORREF border = kDarkBorder;
                os.pDwmSetWindowAttribute(hwnd, FR_DWMWA_CAPTION_COLOR, &cap, sizeof(cap));
                os.pDwmSetWindowAttribute(hwnd, FR_DWMWA_BORDER_COLOR, &border, sizeof(border));
            } else if (profile.mica_client_bleed && os.pDwmExtendFrameIntoClientArea) {
                FrMargins m = {-1, -1, -1, -1};
                os.pDwmExtendFrameIntoClientArea(hwnd, &m);
            }
        } else if (os.version.tier == OsTier::Win10 && os.pSetWindowCompositionAttribute &&
                   (profile.backdrop == BackdropStyle::Acrylic || profile.backdrop == BackdropStyle::Mica)) {
            FrAccentPolicy pol = {};
            pol.accent_state = (profile.backdrop == BackdropStyle::Acrylic)
                                   ? ACCENT_ENABLE_ACRYLICBLURBEHIND
                                   : ACCENT_ENABLE_BLURBEHIND;
            pol.accent_flags = 2;
            pol.gradient_color = 0xCC1E1E1E; // translucent dark charcoal
            FrWindowCompositionAttribData data = {19, &pol, sizeof(pol)};
            os.pSetWindowCompositionAttribute(hwnd, &data);
        } else if (os.version.tier <= OsTier::Win7 && os.is_dwm_composition_active() &&
                   os.pDwmEnableBlurBehindWindow) {
            FrDwmBlurBehind bb = {};
            bb.dwFlags = 1; // DWM_BB_ENABLE
            bb.fEnable = TRUE;
            os.pDwmEnableBlurBehindWindow(hwnd, &bb);
        }
    }

    // Apply dark explorer scrollbars/menus to window and existing children
    if (os.pSetWindowTheme && (profile.dark_titlebar || profile.smart_dark != SmartDarkMode::Off)) {
        os.pSetWindowTheme(hwnd, L"DarkMode_Explorer", nullptr);
    }
}

void ThemeEngine::apply_to_child_control(HWND hwnd, const AppProfile& profile) {
    if (!hwnd || !IsWindow(hwnd)) return;
    if (profile.smart_dark == SmartDarkMode::Off && !profile.dark_titlebar) return;

    auto& os = OsLoader::instance();
    if (os.pAllowDarkModeForWindow) {
        os.pAllowDarkModeForWindow(hwnd, true);
    }
    if (os.pSetWindowTheme) {
        wchar_t cls[64] = {};
        GetClassNameW(hwnd, cls, 64);
        std::wstring low = to_lower_w(cls);
        if (low == L"button" || low == L"edit" || low == L"combobox" ||
            low == L"listbox" || low == L"scrollbar" || low == L"syslistview32" ||
            low == L"systreeview32" || low == L"toolbarwindow32" || low == L"sysheader32") {
            os.pSetWindowTheme(hwnd, L"DarkMode_Explorer", nullptr);
        }
    }
}

bool ThemeEngine::handle_ctlcolor(UINT msg, HDC hdc, HWND, const AppProfile& profile, LRESULT& out) {
    if (!should_remap_syscolors(profile) || !hdc) return false;
    switch (msg) {
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
            SetTextColor(hdc, kDarkText);
            SetBkColor(hdc, kDarkBg);
            SetBkMode(hdc, OPAQUE);
            out = reinterpret_cast<LRESULT>(get_dark_sys_brush(COLOR_WINDOW));
            return true;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLORDLG:
        case WM_CTLCOLORSCROLLBAR:
            SetTextColor(hdc, kDarkText);
            SetBkColor(hdc, kDarkSurface);
            SetBkMode(hdc, TRANSPARENT);
            out = reinterpret_cast<LRESULT>(get_dark_sys_brush(COLOR_BTNFACE));
            return true;
        default:
            return false;
    }
}

void ThemeEngine::get_xp_nc_button_rects(HWND hwnd, RECT& rcMin, RECT& rcMax, RECT& rcClose) const {
    RECT wr = {};
    GetWindowRect(hwnd, &wr);
    int w = wr.right - wr.left;
    rcClose = {w - kXpBorderWidth - kXpButtonWidth, kXpBorderWidth,
               w - kXpBorderWidth, kXpCaptionHeight};
    rcMax = {rcClose.left - kXpButtonWidth, kXpBorderWidth,
             rcClose.left, kXpCaptionHeight};
    rcMin = {rcMax.left - kXpButtonWidth, kXpBorderWidth,
             rcMax.left, kXpCaptionHeight};
}

ThemeEngine::XpNcButton ThemeEngine::hit_test_xp_buttons(HWND hwnd, POINT screen_pt) const {
    RECT wr = {};
    if (!GetWindowRect(hwnd, &wr)) return XpNcButton::None;
    POINT pt = {screen_pt.x - wr.left, screen_pt.y - wr.top};
    RECT rcMin, rcMax, rcClose;
    get_xp_nc_button_rects(hwnd, rcMin, rcMax, rcClose);
    if (PtInRect(&rcClose, pt)) return XpNcButton::Close;
    if (PtInRect(&rcMax, pt)) return XpNcButton::Maximize;
    if (PtInRect(&rcMin, pt)) return XpNcButton::Minimize;
    return XpNcButton::None;
}

void ThemeEngine::paint_xp_nc_frame(HWND hwnd, const AppProfile& profile, bool active) {
    HDC hdc = GetWindowDC(hwnd);
    if (!hdc) return;

    RECT wr = {};
    GetWindowRect(hwnd, &wr);
    int w = wr.right - wr.left;
    int h = wr.bottom - wr.top;

    // Caption bar background
    RECT cap_rc = {0, 0, w, kXpCaptionHeight};
    HBRUSH cap_br = CreateSolidBrush(active ? kDarkTitleAct : kDarkTitleIn);
    FillRect(hdc, &cap_rc, cap_br);
    DeleteObject(cap_br);

    // Subtle dark outer borders (left, right, bottom)
    HBRUSH border_br = CreateSolidBrush(kDarkBorder);
    RECT left_b = {0, kXpCaptionHeight, kXpBorderWidth, h};
    RECT right_b = {w - kXpBorderWidth, kXpCaptionHeight, w, h};
    RECT bot_b = {0, h - kXpBorderWidth, w, h};
    RECT top_b = {0, 0, w, kXpBorderWidth};
    FillRect(hdc, &left_b, border_br);
    FillRect(hdc, &right_b, border_br);
    FillRect(hdc, &bot_b, border_br);
    FillRect(hdc, &top_b, border_br);
    DeleteObject(border_br);

    // Hover state
    int hover_id = 0;
    {
        LockGuard lk(g_xp_nc_mutex);
        auto it = g_xp_states.find(hwnd);
        if (it != g_xp_states.end()) hover_id = it->second.hover;
    }

    RECT rcMin, rcMax, rcClose;
    get_xp_nc_button_rects(hwnd, rcMin, rcMax, rcClose);

    auto draw_btn = [&](const RECT& r, int id, bool is_close) {
        if (hover_id == id) {
            HBRUSH hb = CreateSolidBrush(is_close ? kCloseHover : kBtnHover);
            FillRect(hdc, &r, hb);
            DeleteObject(hb);
        }
        HPEN pen = CreatePen(PS_SOLID, 1, active ? kDarkText : kDarkSubText);
        HGDIOBJ oldp = SelectObject(hdc, pen);
        int cx = (r.left + r.right) / 2;
        int cy = (r.top + r.bottom) / 2;
        if (id == 1) { // Minimize
            MoveToEx(hdc, cx - 5, cy + 1, nullptr);
            LineTo(hdc, cx + 6, cy + 1);
        } else if (id == 2) { // Maximize
            HGDIOBJ oldb = SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Rectangle(hdc, cx - 5, cy - 4, cx + 6, cy + 6);
            SelectObject(hdc, oldb);
        } else if (id == 3) { // Close
            MoveToEx(hdc, cx - 5, cy - 5, nullptr);
            LineTo(hdc, cx + 6, cy + 6);
            MoveToEx(hdc, cx + 5, cy - 5, nullptr);
            LineTo(hdc, cx - 6, cy + 6);
        }
        SelectObject(hdc, oldp);
        DeleteObject(pen);
    };

    draw_btn(rcMin, 1, false);
    draw_btn(rcMax, 2, false);
    draw_btn(rcClose, 3, true);

    // Window title text
    wchar_t title[256] = {};
    GetWindowTextW(hwnd, title, 256);
    HFONT font = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HGDIOBJ oldf = SelectObject(hdc, font);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, active ? kDarkText : kDarkSubText);
    RECT text_rc = {12, 0, rcMin.left - 8, kXpCaptionHeight};
    DrawTextW(hdc, title, -1, &text_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(hdc, oldf);
    DeleteObject(font);

    ReleaseDC(hwnd, hdc);
}

bool ThemeEngine::handle_xp_nc_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                       const AppProfile& profile, LRESULT& out) {
    if (!uses_custom_xp_chrome(hwnd, profile)) return false;

    switch (msg) {
        case WM_NCCALCSIZE: {
            if (wp) {
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
                params->rgrc[0].left += kXpBorderWidth;
                params->rgrc[0].right -= kXpBorderWidth;
                params->rgrc[0].top += kXpCaptionHeight;
                params->rgrc[0].bottom -= kXpBorderWidth;
                out = 0;
                return true;
            }
            return false;
        }
        case WM_NCPAINT: {
            bool active = (GetActiveWindow() == hwnd);
            paint_xp_nc_frame(hwnd, profile, active);
            out = 0;
            return true;
        }
        case WM_NCACTIVATE: {
            bool active = (wp != FALSE);
            {
                LockGuard lk(g_xp_nc_mutex);
                g_xp_states[hwnd].active = active;
            }
            paint_xp_nc_frame(hwnd, profile, active);
            out = TRUE;
            return true;
        }
        case WM_SIZE: {
            if (profile.rounded_corners && wp != SIZE_MINIMIZED) {
                RECT wr = {};
                if (GetWindowRect(hwnd, &wr)) {
                    if (wp == SIZE_MAXIMIZED) {
                        SetWindowRgn(hwnd, nullptr, TRUE);
                    } else {
                        HRGN rgn = CreateRoundRectRgn(0, 0, (wr.right - wr.left) + 1,
                                                      (wr.bottom - wr.top) + 1, 12, 12);
                        SetWindowRgn(hwnd, rgn, TRUE);
                    }
                }
            }
            return false;
        }
        case WM_NCHITTEST: {
            POINT pt = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
            RECT wr = {};
            GetWindowRect(hwnd, &wr);
            const int g = 6;
            bool left = pt.x < wr.left + g;
            bool right = pt.x >= wr.right - g;
            bool top = pt.y < wr.top + g;
            bool bottom = pt.y >= wr.bottom - g;
            if (top && left) { out = HTTOPLEFT; return true; }
            if (top && right) { out = HTTOPRIGHT; return true; }
            if (bottom && left) { out = HTBOTTOMLEFT; return true; }
            if (bottom && right) { out = HTBOTTOMRIGHT; return true; }
            if (left) { out = HTLEFT; return true; }
            if (right) { out = HTRIGHT; return true; }
            if (top) { out = HTTOP; return true; }
            if (bottom) { out = HTBOTTOM; return true; }

            if (pt.y < wr.top + kXpCaptionHeight) {
                auto btn = hit_test_xp_buttons(hwnd, pt);
                if (btn == XpNcButton::Close) { out = HTCLOSE; return true; }
                if (btn == XpNcButton::Maximize) { out = HTMAXBUTTON; return true; }
                if (btn == XpNcButton::Minimize) { out = HTMINBUTTON; return true; }
                out = HTCAPTION;
                return true;
            }
            out = HTCLIENT;
            return true;
        }
        case WM_NCMOUSEMOVE: {
            POINT pt = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
            int b = static_cast<int>(hit_test_xp_buttons(hwnd, pt));
            bool changed = false;
            {
                LockGuard lk(g_xp_nc_mutex);
                auto& st = g_xp_states[hwnd];
                if (st.hover != b) { st.hover = b; changed = true; }
            }
            if (changed) paint_xp_nc_frame(hwnd, profile, GetActiveWindow() == hwnd);
            return false;
        }
        case WM_NCLBUTTONDOWN: {
            if (wp == HTCLOSE || wp == HTMAXBUTTON || wp == HTMINBUTTON) {
                out = 0;
                return true;
            }
            return false;
        }
        case WM_NCLBUTTONUP: {
            if (wp == HTCLOSE) {
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
                out = 0;
                return true;
            }
            if (wp == HTMINBUTTON) {
                ShowWindow(hwnd, SW_MINIMIZE);
                out = 0;
                return true;
            }
            if (wp == HTMAXBUTTON) {
                ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
                out = 0;
                return true;
            }
            return false;
        }
        case WM_NCDESTROY: {
            LockGuard lk(g_xp_nc_mutex);
            g_xp_states.erase(hwnd);
            return false;
        }
        default:
            return false;
    }
}

} // namespace fr
