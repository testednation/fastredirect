#include "fluent_ui.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace fr::ui {

namespace {

struct HoverEntry {
    WNDPROC orig = nullptr;
    bool* flag = nullptr;
    bool tracking = false;
};

std::unordered_map<HWND, HoverEntry> g_hover_map;

LRESULT CALLBACK hover_btn_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto it = g_hover_map.find(hwnd);
    if (it == g_hover_map.end()) return DefWindowProcW(hwnd, msg, wp, lp);
    HoverEntry& ent = it->second;
    WNDPROC orig = ent.orig;

    if (msg == WM_MOUSEMOVE) {
        if (!ent.tracking) {
            TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            ent.tracking = true;
            if (ent.flag && !*ent.flag) {
                *ent.flag = true;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
    } else if (msg == WM_MOUSELEAVE) {
        ent.tracking = false;
        if (ent.flag && *ent.flag) {
            *ent.flag = false;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    } else if (msg == WM_NCDESTROY) {
        g_hover_map.erase(it);
    }

    return CallWindowProcW(orig, hwnd, msg, wp, lp);
}

} // namespace

void install_button_hover(HWND btn, bool* hover_slot) {
    if (!btn || !hover_slot) return;
    WNDPROC prev = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(btn, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&hover_btn_proc)));
    if (prev && prev != &hover_btn_proc) {
        g_hover_map[btn] = {prev, hover_slot, false};
    }
}

void draw_rounded_box(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF border, int border_w) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = (border_w > 0) ? CreatePen(PS_SOLID, border_w, border)
                              : static_cast<HPEN>(GetStockObject(NULL_PEN));
    HGDIOBJ old_br = SelectObject(hdc, br);
    HGDIOBJ old_pen = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius * 2, radius * 2);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(br);
    if (border_w > 0) DeleteObject(pen);
}

void draw_fluent_button(const DRAWITEMSTRUCT* dis, ButtonKind kind, bool hovered, HFONT font) {
    if (!dis) return;
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    bool disabled = (dis->itemState & ODS_DISABLED) != 0;

    // Clear parent corner pixels behind rounded corners
    COLORREF parent_bg = (kind == ButtonKind::NavItem || kind == ButtonKind::NavItemActive)
                             ? Palette::BgSidebar
                             : Palette::BgWindow;
    HBRUSH pbr = CreateSolidBrush(parent_bg);
    FillRect(hdc, &rc, pbr);
    DeleteObject(pbr);

    COLORREF fill = Palette::BgCard;
    COLORREF border = Palette::BorderSubtle;
    COLORREF text_col = Palette::TextPrimary;
    int border_w = 1;
    int radius = 6;

    switch (kind) {
        case ButtonKind::Primary:
            fill = disabled ? RGB(0x2A, 0x35, 0x45)
                 : pressed  ? Palette::AccentPress
                 : hovered  ? Palette::AccentHover
                            : Palette::Accent;
            border = fill;
            text_col = disabled ? Palette::TextSubtle : RGB(255, 255, 255);
            border_w = 0;
            break;
        case ButtonKind::Secondary:
            fill = disabled ? RGB(0x1C, 0x20, 0x28)
                 : pressed  ? RGB(0x1D, 0x21, 0x2A)
                 : hovered  ? Palette::BgCardHover
                            : RGB(0x24, 0x29, 0x34);
            border = hovered ? Palette::BorderStrong : Palette::BorderSubtle;
            text_col = disabled ? Palette::TextSubtle : Palette::TextPrimary;
            break;
        case ButtonKind::Danger:
            fill = disabled ? RGB(0x24, 0x1E, 0x20)
                 : pressed  ? RGB(0x2F, 0x1A, 0x1F)
                 : hovered  ? Palette::DangerHover
                            : Palette::DangerBg;
            border = Palette::DangerBorder;
            text_col = disabled ? Palette::TextSubtle : Palette::DangerText;
            break;
        case ButtonKind::NavItem:
            fill = pressed ? RGB(0x25, 0x2A, 0x36)
                 : hovered ? RGB(0x23, 0x27, 0x33)
                           : Palette::BgSidebar;
            border = fill;
            border_w = 0;
            text_col = hovered ? Palette::TextPrimary : Palette::TextMuted;
            break;
        case ButtonKind::NavItemActive:
            fill = RGB(0x25, 0x2B, 0x38);
            border = RGB(0x34, 0x3C, 0x4E);
            text_col = Palette::TextPrimary;
            break;
    }

    RECT inner = rc;
    InflateRect(&inner, -1, -1);
    draw_rounded_box(hdc, inner, radius, fill, border, border_w);

    // Active left accent pill for NavItemActive
    if (kind == ButtonKind::NavItemActive) {
        RECT pill = {inner.left + 3, inner.top + 8, inner.left + 6, inner.bottom - 8};
        draw_rounded_box(hdc, pill, 2, Palette::AccentCyan, Palette::AccentCyan, 0);
    }

    wchar_t text[128] = {};
    GetWindowTextW(dis->hwndItem, text, 128);
    HGDIOBJ oldf = font ? SelectObject(hdc, font) : nullptr;
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, text_col);

    RECT tr = inner;
    UINT fmt = DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX;
    if (kind == ButtonKind::NavItem || kind == ButtonKind::NavItemActive) {
        tr.left += 16;
        fmt |= DT_LEFT;
    } else {
        fmt |= DT_CENTER;
    }
    DrawTextW(hdc, text, -1, &tr, fmt);
    if (oldf) SelectObject(hdc, oldf);
}

void draw_card(HDC hdc, const RECT& rc, const wchar_t* title, HFONT title_font) {
    draw_rounded_box(hdc, rc, 8, Palette::BgCard, Palette::BorderSubtle, 1);
    if (title && title[0]) {
        HGDIOBJ oldf = title_font ? SelectObject(hdc, title_font) : nullptr;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, Palette::TextPrimary);
        RECT tr = {rc.left + 14, rc.top + 10, rc.right - 14, rc.top + 32};
        DrawTextW(hdc, title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (oldf) SelectObject(hdc, oldf);

        HPEN sep = CreatePen(PS_SOLID, 1, Palette::BorderSubtle);
        HGDIOBJ oldp = SelectObject(hdc, sep);
        MoveToEx(hdc, rc.left + 12, rc.top + 36, nullptr);
        LineTo(hdc, rc.right - 12, rc.top + 36);
        SelectObject(hdc, oldp);
        DeleteObject(sep);
    }
}

void draw_score_bar(HDC hdc, const RECT& rc, int score) {
    score = std::clamp(score, 0, 100);
    draw_rounded_box(hdc, rc, 4, Palette::BgInput, Palette::BorderSubtle, 1);
    int fill_w = static_cast<int>((rc.right - rc.left - 2) * (score / 100.0));
    if (fill_w > 2) {
        COLORREF col = (score >= 75) ? Palette::ScoreHigh
                     : (score >= 40) ? Palette::ScoreMid
                                     : Palette::ScoreLow;
        RECT fr = {rc.left + 1, rc.top + 1, rc.left + 1 + fill_w, rc.bottom - 1};
        draw_rounded_box(hdc, fr, 3, col, col, 0);
    }
}

void UiResources::init(HINSTANCE inst, int dpi) {
    destroy();
    auto scale = [&](int pt) { return -MulDiv(pt, dpi > 0 ? dpi : 96, 72); };
    font_regular  = CreateFontW(scale(9),  0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    font_semibold = CreateFontW(scale(9),  0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    font_title    = CreateFontW(scale(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    font_small    = CreateFontW(scale(8),  0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    font_mono     = CreateFontW(scale(9),  0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    br_window  = CreateSolidBrush(Palette::BgWindow);
    br_sidebar = CreateSolidBrush(Palette::BgSidebar);
    br_card    = CreateSolidBrush(Palette::BgCard);
    br_input   = CreateSolidBrush(Palette::BgInput);

    app_icon = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(101), IMAGE_ICON, 36, 36, LR_DEFAULTCOLOR));
}

void UiResources::destroy() {
    auto del_obj = [](auto& h) { if (h) { DeleteObject(h); h = nullptr; } };
    del_obj(font_regular);
    del_obj(font_semibold);
    del_obj(font_title);
    del_obj(font_small);
    del_obj(font_mono);
    del_obj(br_window);
    del_obj(br_sidebar);
    del_obj(br_card);
    del_obj(br_input);
    if (app_icon) { DestroyIcon(app_icon); app_icon = nullptr; }
}

} // namespace fr::ui
