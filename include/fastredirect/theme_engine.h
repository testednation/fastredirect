#pragma once

#include "fastredirect/common.h"
#include "fastredirect/config.h"

namespace fr {

class ThemeEngine {
public:
    static ThemeEngine& instance();

    // Initialize process-wide dark mode (uxtheme ordinals) and cached dark brushes
    void init_process(const AppProfile& profile);
    void set_theme_pack(ThemePack pack);
    void shutdown();

    // Apply modern window styling to a top-level or child HWND (tier-appropriate: Win11 -> WinXP)
    void apply_to_window(HWND hwnd, const AppProfile& profile);

    // Style a newly created child control (buttons, edits, listviews, scrollbars)
    void apply_to_child_control(HWND hwnd, const AppProfile& profile);

    // Remap GetSysColor / GetSysColorBrush for Smart-Dark mode
    bool should_remap_syscolors(const AppProfile& profile) const;
    COLORREF remap_sys_color(int nIndex, COLORREF orig) const;
    HBRUSH get_dark_sys_brush(int nIndex);

    // Handle WM_CTLCOLOR* messages for dark child controls
    bool handle_ctlcolor(UINT msg, HDC hdc, HWND ctrl, const AppProfile& profile, LRESULT& out);

    // Handle custom modern dark Non-Client chrome on Windows XP (or when force_xp_chrome is set)
    bool uses_custom_xp_chrome(HWND hwnd, const AppProfile& profile) const;
    bool handle_xp_nc_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                              const AppProfile& profile, LRESULT& out);

private:
    ThemeEngine() = default;
    ~ThemeEngine();

    enum class XpNcButton { None = 0, Minimize, Maximize, Close };

    struct XpNcState {
        XpNcButton hover = XpNcButton::None;
        XpNcButton pressed = XpNcButton::None;
        bool active = true;
    };

    void paint_xp_nc_frame(HWND hwnd, const AppProfile& profile, bool active);
    void get_xp_nc_button_rects(HWND hwnd, RECT& rcMin, RECT& rcMax, RECT& rcClose) const;
    XpNcButton hit_test_xp_buttons(HWND hwnd, POINT screen_pt) const;

    Mutex mutex_;
    bool initialized_ = false;
    HBRUSH dark_brushes_[32] = {};
};

} // namespace fr
