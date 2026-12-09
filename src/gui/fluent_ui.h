#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <commctrl.h>
#include <string>

namespace fr::ui {

// Fluent Dark Color Palette (renders identically from XP SP3 to Win11)
struct Palette {
    static constexpr COLORREF BgWindow     = RGB(0x16, 0x18, 0x1E);
    static constexpr COLORREF BgSidebar    = RGB(0x1B, 0x1E, 0x26);
    static constexpr COLORREF BgCard       = RGB(0x21, 0x25, 0x2F);
    static constexpr COLORREF BgCardHover  = RGB(0x28, 0x2D, 0x3A);
    static constexpr COLORREF BgInput      = RGB(0x1A, 0x1D, 0x24);
    static constexpr COLORREF BgRowAlt     = RGB(0x1D, 0x21, 0x2A);
    static constexpr COLORREF BgRowSel     = RGB(0x13, 0x3A, 0x5E);
    static constexpr COLORREF BorderSubtle = RGB(0x31, 0x37, 0x46);
    static constexpr COLORREF BorderStrong = RGB(0x45, 0x4E, 0x63);

    static constexpr COLORREF Accent       = RGB(0x00, 0x78, 0xD4);
    static constexpr COLORREF AccentHover  = RGB(0x1A, 0x8C, 0xE6);
    static constexpr COLORREF AccentPress  = RGB(0x00, 0x5E, 0xA8);
    static constexpr COLORREF AccentCyan   = RGB(0x38, 0xBD, 0xF8);

    static constexpr COLORREF DangerBg     = RGB(0x3B, 0x22, 0x28);
    static constexpr COLORREF DangerHover  = RGB(0x52, 0x2B, 0x33);
    static constexpr COLORREF DangerBorder = RGB(0x70, 0x3A, 0x44);
    static constexpr COLORREF DangerText   = RGB(0xF8, 0x96, 0xA0);

    static constexpr COLORREF TextPrimary  = RGB(0xF2, 0xF4, 0xF8);
    static constexpr COLORREF TextMuted    = RGB(0x9A, 0xA3, 0xB5);
    static constexpr COLORREF TextSubtle   = RGB(0x6D, 0x76, 0x8A);

    static constexpr COLORREF ScoreHigh    = RGB(0xFB, 0xBF, 0x24); // Amber
    static constexpr COLORREF ScoreMid     = RGB(0x38, 0xBD, 0xF8); // Cyan
    static constexpr COLORREF ScoreLow     = RGB(0x4A, 0xDE, 0x80); // Green
    static constexpr COLORREF BadgePatched = RGB(0x34, 0xD3, 0x99); // Emerald
    static constexpr COLORREF BadgeWrapped = RGB(0x60, 0xA5, 0xFA); // Sky
};

enum class ButtonKind {
    Secondary = 0,
    Primary,
    Danger,
    NavItem,
    NavItemActive
};

// Paint a rounded rectangle with optional border (clean GDI, XP through Win11)
void draw_rounded_box(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF border, int border_w = 1);

// Paint an owner-drawn Fluent button (call from WM_DRAWITEM)
void draw_fluent_button(const DRAWITEMSTRUCT* dis, ButtonKind kind, bool hovered, HFONT font);

// Attach hover tracking to an owner-drawn button so mouseover repaints smoothly
void install_button_hover(HWND btn, bool* hover_slot);

// Draw a section card with title & subtle rounded border
void draw_card(HDC hdc, const RECT& rc, const wchar_t* title, HFONT title_font);

// Draw a progress/score bar
void draw_score_bar(HDC hdc, const RECT& rc, int score);

// Cached dark GDI brushes for WM_CTLCOLOR*
struct UiResources {
    HFONT font_regular = nullptr;
    HFONT font_semibold = nullptr;
    HFONT font_title = nullptr;
    HFONT font_small = nullptr;
    HFONT font_mono = nullptr;

    HBRUSH br_window = nullptr;
    HBRUSH br_sidebar = nullptr;
    HBRUSH br_card = nullptr;
    HBRUSH br_input = nullptr;
    HICON app_icon = nullptr;

    void init(HINSTANCE inst, int dpi);
    void destroy();
};

} // namespace fr::ui
