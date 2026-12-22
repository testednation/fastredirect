#include "fastredirect/layout_engine.h"
#include "fastredirect/gdi_translator.h"
#include <algorithm>
#include <cmath>

namespace fr {

namespace {

bool is_dialog_or_fixed_toplevel(HWND hwnd) {
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (style & WS_CHILD) return false;
    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, 64) > 0 && wcscmp(cls, L"#32770") == 0) {
        return true;
    }
    // Non-resizable top-level tool/app window with caption or dialog frame
    bool has_caption = (style & (WS_CAPTION | WS_DLGFRAME)) != 0;
    bool has_thick = (style & WS_THICKFRAME) != 0;
    return has_caption && !has_thick;
}

void classify_child_anchors(HWND child, const RECT& rc, int parent_w, int parent_h,
                            ChildControlSnapshot& out) {
    wchar_t cls_buf[64] = {};
    GetClassNameW(child, cls_buf, 64);
    std::wstring cls = to_lower_w(cls_buf);
    LONG_PTR style = GetWindowLongPtrW(child, GWL_STYLE);

    int cw = rc.right - rc.left;
    int ch = rc.bottom - rc.top;

    // Bottom-area buttons (OK / Cancel / Apply / Help) stay pinned to bottom-right
    if (cls == L"button") {
        DWORD btn_type = static_cast<DWORD>(style & BS_TYPEMASK);
        bool is_groupbox = (btn_type == BS_GROUPBOX);
        if (is_groupbox) {
            out.stretch_w = (cw > parent_w * 45 / 100);
            out.stretch_h = (ch > parent_h * 35 / 100);
            return;
        }
        bool near_bottom = (parent_h > 0 && rc.bottom >= parent_h - 48);
        bool near_right = (parent_w > 0 && rc.left >= parent_w / 2);
        if (near_bottom) {
            out.pin_bottom = true;
            if (near_right) out.pin_right = true;
        } else if (near_right && cw < 120) {
            out.pin_right = true;
        }
        return;
    }

    // Scrollable / multi-item views stretch in both dimensions
    if (cls == L"listbox" || cls == L"syslistview32" || cls == L"systreeview32" ||
        cls == L"mdiclient" || cls.find(L"richedit") != std::wstring::npos ||
        (cls == L"edit" && (style & ES_MULTILINE))) {
        out.stretch_w = true;
        out.stretch_h = true;
        return;
    }

    // Horizontal single-line inputs, comboboxes, toolbars & tab controls stretch horizontally
    if (cls == L"edit" || cls == L"combobox" || cls == L"systabcontrol32" ||
        cls == L"toolbarwindow32" || cls == L"msctls_trackbar32") {
        if (parent_w > 0 && cw >= parent_w * 35 / 100) {
            out.stretch_w = true;
        }
        if (cls == L"systabcontrol32" && parent_h > 0 && ch >= parent_h * 45 / 100) {
            out.stretch_h = true;
        }
        return;
    }

    if (cls == L"msctls_statusbar32") {
        out.pin_bottom = true;
        out.stretch_w = true;
        return;
    }
}

struct EnumSnapCtx {
    HWND parent;
    int pw;
    int ph;
    std::vector<ChildControlSnapshot>* out;
};

BOOL CALLBACK enum_child_snap_cb(HWND child, LPARAM lp) {
    auto* c = reinterpret_cast<EnumSnapCtx*>(lp);
    if (GetParent(child) != c->parent) return TRUE;

    RECT wr = {};
    if (!GetWindowRect(child, &wr)) return TRUE;
    POINT tl = {wr.left, wr.top};
    POINT br = {wr.right, wr.bottom};
    ScreenToClient(c->parent, &tl);
    ScreenToClient(c->parent, &br);

    ChildControlSnapshot snap;
    snap.hwnd = child;
    snap.orig_rc = {tl.x, tl.y, br.x, br.y};

    HFONT hf = reinterpret_cast<HFONT>(SendMessageW(child, WM_GETFONT, 0, 0));
    if (hf) {
        LOGFONTW lf = {};
        if (GetObjectW(hf, sizeof(lf), &lf) == sizeof(lf)) {
            snap.orig_font_height = lf.lfHeight;
        }
    }
    classify_child_anchors(child, snap.orig_rc, c->pw, c->ph, snap);
    c->out->push_back(snap);
    return TRUE;
}

} // namespace

LayoutEngine& LayoutEngine::instance() {
    static LayoutEngine inst;
    return inst;
}

void LayoutEngine::snapshot_children_locked(HWND hwnd, WindowLayoutState& st) {
    st.children.clear();
    RECT cr = {};
    if (!GetClientRect(hwnd, &cr)) return;
    st.orig_client_w = std::max<int>(1, cr.right - cr.left);
    st.orig_client_h = std::max<int>(1, cr.bottom - cr.top);
    EnumSnapCtx ctx{hwnd, st.orig_client_w, st.orig_client_h, &st.children};
    EnumChildWindows(hwnd, &enum_child_snap_cb, reinterpret_cast<LPARAM>(&ctx));
}

HFONT LayoutEngine::get_scaled_font_locked(int target_height, const wchar_t* face) {
    if (target_height == 0) target_height = -14;
    auto it = scaled_fonts_.find(target_height);
    if (it != scaled_fonts_.end()) return it->second;

    LOGFONTW lf = {};
    lf.lfHeight = target_height;
    lf.lfWeight = FW_NORMAL;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcsncpy(lf.lfFaceName, (face && face[0]) ? face : L"Segoe UI", LF_FACESIZE - 1);
    HFONT hf = CreateFontIndirectW(&lf);
    if (hf) scaled_fonts_[target_height] = hf;
    return hf;
}

void LayoutEngine::attach_window(HWND hwnd, const AppProfile& profile) {
    if (!hwnd || !IsWindow(hwnd)) return;
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (style & WS_CHILD) return;

    bool want_resize = profile.resizable_dialogs && is_dialog_or_fixed_toplevel(hwnd);
    bool want_scale = (std::fabs(profile.ui_scale - 1.0f) > 0.02f);
    bool want_font = (std::fabs(profile.font_scale - 1.0f) > 0.02f);
    if (!want_resize && !want_scale && !want_font) return;

    WindowLayoutState st_copy;
    bool apply_initial_zoom = false;
    {
        LockGuard lk(mutex_);
        auto& st = windows_[hwnd];
        st.hwnd = hwnd;
        if (st.orig_client_w == 0) {
            snapshot_children_locked(hwnd, st);
        }
        if (want_resize && !st.resizable_applied) {
            LONG_PTR new_style = style | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_CLIPCHILDREN;
            SetWindowLongPtrW(hwnd, GWL_STYLE, new_style);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            st.resizable_applied = true;
            log_msg(LogLevel::Info, "layout", "Enabled resizable frame on HWND 0x%p (%zu child controls)",
                    hwnd, st.children.size());
        }
        if (want_scale && !st.initial_scaled) {
            st.initial_scaled = true;
            apply_initial_zoom = true;
        }
        st_copy = st;
    }

    if (apply_initial_zoom) {
        RECT wr = {};
        if (GetWindowRect(hwnd, &wr)) {
            float sc = std::clamp(profile.ui_scale, 0.5f, 3.0f);
            int nw = static_cast<int>(std::lround((wr.right - wr.left) * sc));
            int nh = static_cast<int>(std::lround((wr.bottom - wr.top) * sc));
            SetWindowPos(hwnd, nullptr, 0, 0, nw, nh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            log_msg(LogLevel::Info, "layout", "Applied ui_scale=%.2fx to HWND 0x%p (%dx%d)",
                    static_cast<double>(sc), hwnd, nw, nh);
        }
    } else if (want_font && !st_copy.children.empty()) {
        LockGuard lk(mutex_);
        float fsc = std::clamp(profile.font_scale, 0.5f, 2.5f);
        for (const auto& c : st_copy.children) {
            if (!IsWindow(c.hwnd)) continue;
            int base_h = (c.orig_font_height != 0) ? c.orig_font_height : -12;
            int scaled_h = static_cast<int>(std::lround(base_h * fsc));
            if (HFONT hf = get_scaled_font_locked(scaled_h, L"Segoe UI")) {
                SendMessageW(c.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(hf), TRUE);
            }
        }
    }
}

void LayoutEngine::remove_window(HWND hwnd) {
    LockGuard lk(mutex_);
    windows_.erase(hwnd);
}

RECT LayoutEngine::compute_child_rect(const ChildControlSnapshot& c,
                                      int orig_w, int orig_h,
                                      int new_w, int new_h,
                                      bool proportional) {
    if (orig_w <= 0 || orig_h <= 0 || new_w <= 0 || new_h <= 0) return c.orig_rc;

    if (proportional) {
        double sx = static_cast<double>(new_w) / static_cast<double>(orig_w);
        double sy = static_cast<double>(new_h) / static_cast<double>(orig_h);
        RECT out;
        out.left   = static_cast<LONG>(std::lround(c.orig_rc.left * sx));
        out.top    = static_cast<LONG>(std::lround(c.orig_rc.top * sy));
        out.right  = static_cast<LONG>(std::lround(c.orig_rc.right * sx));
        out.bottom = static_cast<LONG>(std::lround(c.orig_rc.bottom * sy));
        return out;
    }

    int dw = new_w - orig_w;
    int dh = new_h - orig_h;
    RECT out = c.orig_rc;

    if (c.pin_right) {
        out.left += dw;
        out.right += dw;
    } else if (c.stretch_w) {
        out.right += dw;
    }

    if (c.pin_bottom) {
        out.top += dh;
        out.bottom += dh;
    } else if (c.stretch_h) {
        out.bottom += dh;
    }

    if (out.right < out.left + 8) out.right = out.left + 8;
    if (out.bottom < out.top + 8) out.bottom = out.top + 8;
    return out;
}

void LayoutEngine::on_size(HWND hwnd, int new_w, int new_h, const AppProfile& profile) {
    if (!hwnd || new_w <= 0 || new_h <= 0) return;
    if (!profile.resizable_dialogs && std::fabs(profile.ui_scale - 1.0f) <= 0.02f) return;

    LockGuard lk(mutex_);
    auto it = windows_.find(hwnd);
    if (it == windows_.end()) return;
    auto& st = it->second;
    if (st.children.empty() || st.orig_client_w <= 0 || st.orig_client_h <= 0) return;

    bool proportional = (to_lower_a(profile.layout_mode) == "proportional") ||
                        (std::fabs(profile.ui_scale - 1.0f) > 0.02f && !st.resizable_applied);

    HDWP hdwp = BeginDeferWindowPos(static_cast<int>(st.children.size()));
    double scale_y = static_cast<double>(new_h) / static_cast<double>(st.orig_client_h);
    double fmult = (proportional ? std::clamp(scale_y, 0.75, 2.5) : 1.0) *
                   static_cast<double>(std::clamp(profile.font_scale, 0.5f, 2.5f));
    bool update_font = std::fabs(fmult - 1.0) > 0.08;

    for (const auto& c : st.children) {
        if (!IsWindow(c.hwnd)) continue;
        RECT nr = compute_child_rect(c, st.orig_client_w, st.orig_client_h, new_w, new_h, proportional);
        int cw = std::max<int>(4, nr.right - nr.left);
        int ch = std::max<int>(4, nr.bottom - nr.top);
        if (hdwp) {
            hdwp = DeferWindowPos(hdwp, c.hwnd, nullptr, nr.left, nr.top, cw, ch,
                                  SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            MoveWindow(c.hwnd, nr.left, nr.top, cw, ch, FALSE);
        }
        if (update_font) {
            int base_h = (c.orig_font_height != 0) ? c.orig_font_height : -12;
            int sh = static_cast<int>(std::lround(base_h * fmult));
            if (HFONT hf = get_scaled_font_locked(sh, L"Segoe UI")) {
                SendMessageW(c.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(hf), FALSE);
            }
        }
    }
    if (hdwp) EndDeferWindowPos(hdwp);
}

bool LayoutEngine::remap_mouse_lparam(UINT msg, LPARAM& lp, float ui_scale) {
    if (std::fabs(ui_scale - 1.0f) <= 0.02f || ui_scale < 0.25f) return false;
    bool is_client_mouse = (msg == WM_MOUSEMOVE ||
                            msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK ||
                            msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP || msg == WM_RBUTTONDBLCLK ||
                            msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP || msg == WM_MBUTTONDBLCLK);
    if (!is_client_mouse) return false;

    int x = static_cast<int>(static_cast<short>(LOWORD(lp)));
    int y = static_cast<int>(static_cast<short>(HIWORD(lp)));
    int lx = static_cast<int>(std::lround(static_cast<double>(x) / static_cast<double>(ui_scale)));
    int ly = static_cast<int>(std::lround(static_cast<double>(y) / static_cast<double>(ui_scale)));
    lp = MAKELPARAM(static_cast<WORD>(static_cast<short>(lx)),
                    static_cast<WORD>(static_cast<short>(ly)));
    return true;
}

bool LayoutEngine::scale_logfont(LOGFONTW& lf, float font_scale) {
    if (std::fabs(font_scale - 1.0f) <= 0.02f) return false;
    float sc = std::clamp(font_scale, 0.5f, 2.5f);
    if (lf.lfHeight == 0) {
        lf.lfHeight = static_cast<LONG>(std::lround(-12.0f * sc));
    } else {
        LONG nh = static_cast<LONG>(std::lround(static_cast<double>(lf.lfHeight) * static_cast<double>(sc)));
        if (nh == 0) nh = (lf.lfHeight < 0) ? -1 : 1;
        lf.lfHeight = nh;
    }
    if (lf.lfWidth != 0) {
        lf.lfWidth = static_cast<LONG>(std::lround(static_cast<double>(lf.lfWidth) * static_cast<double>(sc)));
    }
    lf.lfQuality = CLEARTYPE_QUALITY;
    return true;
}

void LayoutEngine::shutdown() {
    LockGuard lk(mutex_);
    windows_.clear();
    for (auto& kv : scaled_fonts_) {
        if (kv.second) DeleteObject(kv.second);
    }
    scaled_fonts_.clear();
}

} // namespace fr
