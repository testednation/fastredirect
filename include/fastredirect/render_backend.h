#pragma once

#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include <memory>

namespace fr {

// Shared CPU Smart-Dark pixel helper (used as fallback when HLSL compiler is unavailable on old XP)
void apply_smart_dark_bgra_cpu(uint8_t* bgra, int width, int height, int stride,
                               float threshold, float strength, bool mica_alpha_punch);

// Abstract GPU Render Backend interface (implemented by DComp+D2D1.1, Win7 D2D1.0, and XP D3D9)
class IRenderBackend {
public:
    virtual ~IRenderBackend() = default;

    virtual const char* name() const = 0;
    virtual bool initialize(HWND hwnd, uint32_t phys_w, uint32_t phys_h,
                            float dpi_scale, const AppProfile& profile) = 0;
    virtual bool resize(uint32_t phys_w, uint32_t phys_h, float dpi_scale) = 0;

    virtual bool begin_frame() = 0;
    virtual bool end_frame(bool vsync) = 0;

    // Shared GDI-Interop surface access (ensures unhooked GDI calls & child widgets never vanish)
    virtual HDC acquire_gdi_dc(bool preserve_contents) = 0;
    virtual void release_gdi_dc(const RECT* dirty_rc = nullptr) = 0;

    // GPU-accelerated GDI primitive equivalents (logical coordinates; scaled to physical DPI by backend)
    virtual void clear(COLORREF color, float alpha = 1.0f) = 0;
    virtual void fill_rect(const RECT& rc, COLORREF color, float alpha = 1.0f) = 0;
    virtual void draw_rect(const RECT& rc, COLORREF fill, bool has_fill,
                           COLORREF stroke, float stroke_w, float rx = 0.0f, float ry = 0.0f) = 0;
    virtual void draw_ellipse(const RECT& rc, COLORREF fill, bool has_fill,
                              COLORREF stroke, float stroke_w) = 0;
    virtual void draw_line(int x1, int y1, int x2, int y2, COLORREF color, float width) = 0;
    virtual void draw_text(const wchar_t* text, size_t len, const RECT& rc,
                           COLORREF color, const LOGFONTW& lf, UINT format) = 0;
    virtual void blit_bgra(const void* bgra_pixels, int src_w, int src_h, int stride,
                           const RECT& dst_rc, float alpha = 1.0f) = 0;
    virtual void set_clip_rect(const RECT* rc) = 0;

    // Post-process Smart-Dark luminance pass (HLSL shader on GPU or CPU fallback)
    virtual void apply_smart_dark_pass(const AppProfile& profile) = 0;
};

// Runtime backend factory (respects profile.backend override + OsLoader capabilities)
std::unique_ptr<IRenderBackend> create_render_backend(const AppProfile& profile);

// Individual backend constructors
std::unique_ptr<IRenderBackend> create_dcomp_d2d_backend();
std::unique_ptr<IRenderBackend> create_d2d_win7_backend();
std::unique_ptr<IRenderBackend> create_d3d9_xp_backend();

} // namespace fr
