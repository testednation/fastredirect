#include "fastredirect/gdi_translator.h"
#include "fastredirect/dpi_mapper.h"
#include <algorithm>
#include <vector>

namespace fr {

GdiTranslator& GdiTranslator::instance() {
    static GdiTranslator inst;
    return inst;
}

void GdiTranslator::configure(const AppProfile& profile) {
    LockGuard lk(mutex_);
    profile_ = profile;
}

bool GdiTranslator::should_gpu_redirect(HWND hwnd) const {
    if (!profile_.gdi_translation || profile_.backend == BackendPreference::GdiOnly) return false;
    if (!hwnd || !IsWindow(hwnd)) return false;

    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (style & WS_CHILD) return false;

    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, 64) > 0) {
        // Skip system menus, tooltips, IME, and shadows
        if (wcscmp(cls, L"#32768") == 0 || wcscmp(cls, L"tooltips_class32") == 0 ||
            wcscmp(cls, L"SysShadow") == 0 || wcscmp(cls, L"IME") == 0 ||
            wcscmp(cls, L"MSCTFIME UI") == 0) {
            return false;
        }
    }
    return true;
}

void GdiTranslator::on_window_created(HWND hwnd) {
    if (!should_gpu_redirect(hwnd)) return;
    LockGuard lk(mutex_);
    if (windows_.find(hwnd) != windows_.end()) return;

    auto ctx = std::make_unique<WindowGpuContext>();
    ctx->hwnd = hwnd;
    windows_[hwnd] = std::move(ctx);
}

void GdiTranslator::on_window_resized(HWND hwnd, uint32_t phys_w, uint32_t phys_h, float dpi_scale) {
    LockGuard lk(mutex_);
    auto it = windows_.find(hwnd);
    if (it == windows_.end() || !it->second) return;
    auto& ctx = *it->second;
    ctx.phys_w = phys_w;
    ctx.phys_h = phys_h;
    ctx.dpi_scale = dpi_scale;
    if (ctx.backend && phys_w > 0 && phys_h > 0) {
        ctx.backend->resize(phys_w, phys_h, dpi_scale);
    }
}

void GdiTranslator::on_window_destroyed(HWND hwnd) {
    LockGuard lk(mutex_);
    auto it = windows_.find(hwnd);
    if (it != windows_.end()) {
        if (it->second && it->second->paint_dc) {
            active_paint_dcs_.erase(it->second->paint_dc);
        }
        windows_.erase(it);
    }
}

bool GdiTranslator::on_begin_paint(HWND hwnd, HDC hdc, const PAINTSTRUCT&) {
    if (!hdc || !should_gpu_redirect(hwnd)) return false;

    LockGuard lk(mutex_);
    auto& slot = windows_[hwnd];
    if (!slot) {
        slot = std::make_unique<WindowGpuContext>();
        slot->hwnd = hwnd;
    }

    RECT rc = {};
    if (!GetClientRect(hwnd, &rc)) return false;
    uint32_t pw = static_cast<uint32_t>(std::max<LONG>(1, rc.right - rc.left));
    uint32_t ph = static_cast<uint32_t>(std::max<LONG>(1, rc.bottom - rc.top));

    auto dpi_state = DpiMapper::instance().get_window_dpi(hwnd, profile_);
    float scale = dpi_state.virtual_dpi_active ? dpi_state.scale : 1.0f;

    if (!slot->backend) {
        if (slot->backend_failed) return false;
        slot->backend = create_render_backend(profile_);
        if (slot->backend) {
            if (!slot->backend->initialize(hwnd, pw, ph, scale, profile_)) {
                log_msg(LogLevel::Warn, "gdi", "Backend %s failed to initialize for HWND 0x%p; falling back to GDI",
                        slot->backend->name(), hwnd);
                slot->backend.reset();
                slot->backend_failed = true;
                return false;
            }
            slot->phys_w = pw;
            slot->phys_h = ph;
            slot->dpi_scale = scale;
            log_msg(LogLevel::Info, "gdi", "Attached %s to HWND 0x%p (%ux%u, scale=%.2f)",
                    slot->backend->name(), hwnd, pw, ph, static_cast<double>(scale));
        } else {
            return false;
        }
    } else if (slot->phys_w != pw || slot->phys_h != ph || std::fabs(slot->dpi_scale - scale) > 0.01f) {
        slot->phys_w = pw;
        slot->phys_h = ph;
        slot->dpi_scale = scale;
        slot->backend->resize(pw, ph, scale);
    }

    if (!slot->backend->begin_frame()) return false;

    slot->in_paint = true;
    slot->paint_dc = hdc;
    active_paint_dcs_[hdc] = hwnd;
    return true;
}

void GdiTranslator::on_end_paint(HWND hwnd, const PAINTSTRUCT&) {
    LockGuard lk(mutex_);
    auto it = windows_.find(hwnd);
    if (it == windows_.end() || !it->second || !it->second->in_paint) return;

    auto& ctx = *it->second;
    if (ctx.paint_dc) {
        active_paint_dcs_.erase(ctx.paint_dc);
        ctx.paint_dc = nullptr;
    }
    ctx.in_paint = false;

    if (ctx.backend) {
        if (profile_.show_hud && ctx.phys_w > 220 && ctx.phys_h > 40) {
            int lw = static_cast<int>(ctx.phys_w / (ctx.dpi_scale > 0.1f ? ctx.dpi_scale : 1.0f));
            RECT pill = {lw - 235, 6, lw - 6, 28};
            ctx.backend->draw_rect(pill, RGB(18, 22, 30), true, RGB(56, 189, 248), 1.0f, 5.0f, 5.0f);
            wchar_t hud[128];
            swprintf(hud, 128, L"FR | %hs | %.2fx | F#%llu",
                     ctx.backend->name(), static_cast<double>(ctx.dpi_scale),
                     static_cast<unsigned long long>(ctx.frame_count + 1));
            LOGFONTW lf = {};
            lf.lfHeight = -11;
            lf.lfWeight = FW_SEMIBOLD;
            wcscpy(lf.lfFaceName, L"Segoe UI");
            ctx.backend->draw_text(hud, wcslen(hud), pill, RGB(230, 242, 255),
                                   lf, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (profile_.smart_dark == SmartDarkMode::SysColorAndShader) {
            ctx.backend->apply_smart_dark_pass(profile_);
        }
        ctx.backend->end_frame(profile_.vsync);
        ctx.frame_count++;
        if (ctx.frame_count == 1) {
            log_msg(LogLevel::Info, "gdi", "First GPU frame presented on HWND 0x%p via %s (ops=%llu)",
                    hwnd, ctx.backend->name(), static_cast<unsigned long long>(ctx.gpu_ops));
        }
    }
}

WindowGpuContext* GdiTranslator::find_active_context(HDC hdc) {
    if (!hdc) return nullptr;
    LockGuard lk(mutex_);
    auto dit = active_paint_dcs_.find(hdc);
    if (dit == active_paint_dcs_.end()) return nullptr;
    auto wit = windows_.find(dit->second);
    if (wit == windows_.end() || !wit->second || !wit->second->in_paint || !wit->second->backend) {
        return nullptr;
    }
    return wit->second.get();
}

bool GdiTranslator::extract_brush_color(HDC hdc, HBRUSH br, COLORREF& out_color, bool& is_null) const {
    is_null = false;
    if (!br) br = static_cast<HBRUSH>(GetCurrentObject(hdc, OBJ_BRUSH));
    if (!br) { is_null = true; return false; }

    // Handle system color pseudo-brush handles (COLOR_* + 1)
    uintptr_t raw = reinterpret_cast<uintptr_t>(br);
    if (raw > 0 && raw <= 31) {
        out_color = GetSysColor(static_cast<int>(raw - 1));
        return true;
    }

    LOGBRUSH lb = {};
    if (GetObjectW(br, sizeof(lb), &lb) == sizeof(lb)) {
        if (lb.lbStyle == BS_NULL) { is_null = true; return true; }
        if (lb.lbStyle == BS_SOLID) {
            out_color = lb.lbColor;
            return true;
        }
    }
    return false;
}

bool GdiTranslator::extract_pen_info(HDC hdc, COLORREF& out_color, float& out_width) const {
    HPEN pen = static_cast<HPEN>(GetCurrentObject(hdc, OBJ_PEN));
    if (!pen) { out_color = 0; out_width = 0.0f; return false; }
    LOGPEN lp = {};
    if (GetObjectW(pen, sizeof(lp), &lp) == sizeof(lp)) {
        if (lp.lopnStyle == PS_NULL) { out_width = 0.0f; return true; }
        out_color = lp.lopnColor;
        out_width = lp.lopnWidth.x > 0 ? static_cast<float>(lp.lopnWidth.x) : 1.0f;
        return true;
    }
    out_color = RGB(200, 200, 200);
    out_width = 1.0f;
    return true;
}

LOGFONTW GdiTranslator::extract_font_info(HDC hdc) const {
    LOGFONTW lf = {};
    HFONT f = static_cast<HFONT>(GetCurrentObject(hdc, OBJ_FONT));
    if (!f || GetObjectW(f, sizeof(lf), &lf) != sizeof(lf)) {
        lf.lfHeight = -14;
        lf.lfWeight = FW_NORMAL;
        wcscpy(lf.lfFaceName, L"Segoe UI");
    }
    return lf;
}

bool GdiTranslator::translate_fill_rect(HDC hdc, const RECT* rc, HBRUSH brush) {
    if (!rc) return false;
    auto* ctx = find_active_context(hdc);
    if (!ctx) return false;

    COLORREF col = 0;
    bool is_null = false;
    if (!extract_brush_color(hdc, brush, col, is_null)) return false;
    if (!is_null) {
        ctx->backend->fill_rect(*rc, col, 1.0f);
        ctx->gpu_ops++;
    }
    return true;
}

bool GdiTranslator::translate_rectangle(HDC hdc, int l, int t, int r, int b) {
    auto* ctx = find_active_context(hdc);
    if (!ctx) return false;

    COLORREF fill = 0, stroke = 0;
    bool is_null = false;
    float sw = 1.0f;
    extract_brush_color(hdc, nullptr, fill, is_null);
    extract_pen_info(hdc, stroke, sw);

    RECT rc = {l, t, r, b};
    ctx->backend->draw_rect(rc, fill, !is_null, stroke, sw, 0.0f, 0.0f);
    ctx->gpu_ops++;
    return true;
}

bool GdiTranslator::translate_round_rect(HDC hdc, int l, int t, int r, int b, int w, int h) {
    auto* ctx = find_active_context(hdc);
    if (!ctx) return false;

    COLORREF fill = 0, stroke = 0;
    bool is_null = false;
    float sw = 1.0f;
    extract_brush_color(hdc, nullptr, fill, is_null);
    extract_pen_info(hdc, stroke, sw);

    RECT rc = {l, t, r, b};
    ctx->backend->draw_rect(rc, fill, !is_null, stroke, sw, w * 0.5f, h * 0.5f);
    ctx->gpu_ops++;
    return true;
}

bool GdiTranslator::translate_ellipse(HDC hdc, int l, int t, int r, int b) {
    auto* ctx = find_active_context(hdc);
    if (!ctx) return false;

    COLORREF fill = 0, stroke = 0;
    bool is_null = false;
    float sw = 1.0f;
    extract_brush_color(hdc, nullptr, fill, is_null);
    extract_pen_info(hdc, stroke, sw);

    RECT rc = {l, t, r, b};
    ctx->backend->draw_ellipse(rc, fill, !is_null, stroke, sw);
    ctx->gpu_ops++;
    return true;
}

bool GdiTranslator::translate_line_to(HDC hdc, int x, int y) {
    auto* ctx = find_active_context(hdc);
    if (!ctx) return false;

    POINT cur = {};
    GetCurrentPositionEx(hdc, &cur);
    COLORREF stroke = 0;
    float sw = 1.0f;
    extract_pen_info(hdc, stroke, sw);
    if (sw > 0.0f) {
        ctx->backend->draw_line(cur.x, cur.y, x, y, stroke, sw);
        ctx->gpu_ops++;
    }
    MoveToEx(hdc, x, y, nullptr);
    return true;
}

bool GdiTranslator::translate_ext_text_out(HDC hdc, int x, int y, UINT opts, const RECT* lprect,
                                           const wchar_t* text, UINT count) {
    if (!profile_.directwrite_text) return false;
    auto* ctx = find_active_context(hdc);
    if (!ctx) return false;

    if ((opts & ETO_OPAQUE) && lprect) {
        ctx->backend->fill_rect(*lprect, GetBkColor(hdc), 1.0f);
    }
    if (text && count > 0) {
        RECT rc = {};
        if (lprect && (opts & ETO_CLIPPED)) {
            rc = *lprect;
        } else {
            rc = {x, y, x + 4096, y + 256};
        }
        LOGFONTW lf = extract_font_info(hdc);
        ctx->backend->draw_text(text, count, rc, GetTextColor(hdc), lf, DT_LEFT | DT_TOP | DT_SINGLELINE);
        ctx->gpu_ops++;
    }
    return true;
}

bool GdiTranslator::translate_draw_text(HDC hdc, const wchar_t* text, int count, RECT* rc, UINT format) {
    if (!profile_.directwrite_text || !rc || !text) return false;
    if (format & DT_CALCRECT) return false; // Let GDI calculate layout rects accurately
    auto* ctx = find_active_context(hdc);
    if (!ctx) return false;

    size_t len = (count < 0) ? wcslen(text) : static_cast<size_t>(count);
    if (len == 0) return true;

    LOGFONTW lf = extract_font_info(hdc);
    ctx->backend->draw_text(text, len, *rc, GetTextColor(hdc), lf, format);
    ctx->gpu_ops++;
    return true;
}

bool GdiTranslator::translate_stretchblt(HDC dst_dc, int dx, int dy, int dw, int dh,
                                         HDC src_dc, int sx, int sy, int sw, int sh, DWORD rop) {
    if (rop != SRCCOPY || !src_dc || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return false;
    auto* ctx = find_active_context(dst_dc);
    if (!ctx) return false;

    // Extract source DC region into a top-down 32-bit BGRA DIB section
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = sw;
    bmi.bmiHeader.biHeight = -sh; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC tmp_dc = CreateCompatibleDC(src_dc);
    if (!tmp_dc) return false;
    HBITMAP dib = CreateDIBSection(tmp_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(tmp_dc);
        return false;
    }

    HGDIOBJ old_b = SelectObject(tmp_dc, dib);
    // Note: caller must have already entered HookGuard so this BitBlt calls the original GDI!
    BOOL ok = BitBlt(tmp_dc, 0, 0, sw, sh, src_dc, sx, sy, SRCCOPY);
    SelectObject(tmp_dc, old_b);

    if (ok) {
        RECT dst_rc = {dx, dy, dx + dw, dy + dh};
        ctx->backend->blit_bgra(bits, sw, sh, sw * 4, dst_rc, 1.0f);
        ctx->gpu_ops++;
    }

    DeleteObject(dib);
    DeleteDC(tmp_dc);
    return ok != FALSE;
}

bool GdiTranslator::translate_bitblt(HDC dst_dc, int dx, int dy, int w, int h,
                                     HDC src_dc, int sx, int sy, DWORD rop) {
    return translate_stretchblt(dst_dc, dx, dy, w, h, src_dc, sx, sy, w, h, rop);
}

void GdiTranslator::shutdown() {
    LockGuard lk(mutex_);
    active_paint_dcs_.clear();
    windows_.clear();
}

} // namespace fr
