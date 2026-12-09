#pragma once

#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/render_backend.h"
#include <memory>
#include <unordered_map>

namespace fr {

struct WindowGpuContext {
    HWND hwnd = nullptr;
    std::unique_ptr<IRenderBackend> backend;
    uint32_t phys_w = 0;
    uint32_t phys_h = 0;
    float dpi_scale = 1.0f;
    bool in_paint = false;
    bool backend_failed = false;
    HDC paint_dc = nullptr;
    uint64_t frame_count = 0;
    uint64_t gpu_ops = 0;
};

class GdiTranslator {
public:
    static GdiTranslator& instance();

    void configure(const AppProfile& profile);
    const AppProfile& profile() const { return profile_; }

    // Window lifecycle
    void on_window_created(HWND hwnd);
    void on_window_resized(HWND hwnd, uint32_t phys_w, uint32_t phys_h, float dpi_scale);
    void on_window_destroyed(HWND hwnd);

    // Paint lifecycle
    bool on_begin_paint(HWND hwnd, HDC hdc, const PAINTSTRUCT& ps);
    void on_end_paint(HWND hwnd, const PAINTSTRUCT& ps);

    // Check if an HDC is currently bound to an active GPU paint session
    WindowGpuContext* find_active_context(HDC hdc);

    // Translated GDI primitives (return true if handled on GPU)
    bool translate_fill_rect(HDC hdc, const RECT* rc, HBRUSH brush);
    bool translate_rectangle(HDC hdc, int l, int t, int r, int b);
    bool translate_round_rect(HDC hdc, int l, int t, int r, int b, int w, int h);
    bool translate_ellipse(HDC hdc, int l, int t, int r, int b);
    bool translate_line_to(HDC hdc, int x, int y);
    bool translate_ext_text_out(HDC hdc, int x, int y, UINT opts, const RECT* lprect,
                                const wchar_t* text, UINT count);
    bool translate_draw_text(HDC hdc, const wchar_t* text, int count, RECT* rc, UINT format);
    bool translate_bitblt(HDC dst_dc, int dx, int dy, int w, int h,
                          HDC src_dc, int sx, int sy, DWORD rop);
    bool translate_stretchblt(HDC dst_dc, int dx, int dy, int dw, int dh,
                              HDC src_dc, int sx, int sy, int sw, int sh, DWORD rop);

    // Shutdown cleanly
    void shutdown();

private:
    GdiTranslator() = default;
    bool should_gpu_redirect(HWND hwnd) const;
    bool extract_brush_color(HDC hdc, HBRUSH br, COLORREF& out_color, bool& is_null) const;
    bool extract_pen_info(HDC hdc, COLORREF& out_color, float& out_width) const;
    LOGFONTW extract_font_info(HDC hdc) const;

    Mutex mutex_;
    AppProfile profile_;
    std::unordered_map<HWND, std::unique_ptr<WindowGpuContext>> windows_;
    std::unordered_map<HDC, HWND> active_paint_dcs_;
};

} // namespace fr
