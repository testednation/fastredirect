// Windows 7 / Vista Platform Update Backend: Direct2D 1.0 + DirectWrite + GDI_COMPATIBLE Interop
// Zero static Vista+ imports: all entrypoints dynamically loaded via fr::OsLoader.

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include "fastredirect/render_backend.h"
#include "fastredirect/os_loader.h"

#include <d2d1.h>
#include <dwrite.h>
#include <cmath>
#include <unordered_map>

namespace fr {

namespace {

static const IID kIID_ID2D1Factory      = {0x06152247,0x6f50,0x465a,{0x92,0x45,0x11,0x8b,0xfd,0x3b,0x60,0x07}};
static const IID kIID_IDWriteFactory    = {0xb859ee5a,0xd838,0x4b5b,{0xa2,0xe8,0x1a,0xdc,0x7d,0x93,0xdb,0x48}};
static const IID kIID_ID2D1GdiInterop   = {0xe0db51c3,0x6f77,0x4bae,{0xb3,0xd5,0xe4,0x75,0x09,0xb3,0x58,0x38}};

using PfnD2D1CreateFactory = HRESULT(WINAPI*)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS*, void**);
using PfnDWriteCreateFactory = HRESULT(WINAPI*)(DWRITE_FACTORY_TYPE, REFIID, IUnknown**);

inline D2D1_COLOR_F colorref_to_d2d(COLORREF c, float a = 1.0f) {
    return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, a);
}

class BackendD2DWin7 final : public IRenderBackend {
public:
    const char* name() const override { return "D2D1.0+DirectWrite(Win7)"; }

    bool initialize(HWND hwnd, uint32_t phys_w, uint32_t phys_h,
                    float dpi_scale, const AppProfile& profile) override {
        hwnd_ = hwnd;
        width_ = phys_w > 0 ? phys_w : 1;
        height_ = phys_h > 0 ? phys_h : 1;
        dpi_scale_ = dpi_scale > 0.1f ? dpi_scale : 1.0f;
        profile_ = profile;

        auto& os = OsLoader::instance();
        os.ensure_graphics_loaded();
        auto pD2D1 = reinterpret_cast<PfnD2D1CreateFactory>(os.pD2D1CreateFactory);
        auto pDW = reinterpret_cast<PfnDWriteCreateFactory>(os.pDWriteCreateFactory);
        if (!pD2D1 || !pDW) return false;

        D2D1_FACTORY_OPTIONS fopts = {};
        if (FAILED(pD2D1(D2D1_FACTORY_TYPE_SINGLE_THREADED, kIID_ID2D1Factory, &fopts,
                         factory_.put_void()))) return false;
        if (FAILED(pDW(DWRITE_FACTORY_TYPE_SHARED, kIID_IDWriteFactory,
                       reinterpret_cast<IUnknown**>(dwrite_.put())))) return false;

        D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f, D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE);
        D2D1_HWND_RENDER_TARGET_PROPERTIES hrtp = D2D1::HwndRenderTargetProperties(
            hwnd_, D2D1::SizeU(width_, height_),
            profile_.vsync ? D2D1_PRESENT_OPTIONS_NONE : D2D1_PRESENT_OPTIONS_IMMEDIATELY);

        if (FAILED(factory_->CreateHwndRenderTarget(rtp, hrtp, rt_.put()))) {
            // Fallback without premultiplied alpha
            rtp.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
            if (FAILED(factory_->CreateHwndRenderTarget(rtp, hrtp, rt_.put()))) return false;
        }
        rt_->QueryInterface(kIID_ID2D1GdiInterop, gdi_interop_.put_void());

        log_msg(LogLevel::Info, "backend", "Initialized %s (%ux%u, scale=%.2f)",
                name(), width_, height_, static_cast<double>(dpi_scale_));
        return true;
    }

    bool resize(uint32_t phys_w, uint32_t phys_h, float dpi_scale) override {
        if (!rt_ || phys_w == 0 || phys_h == 0) return true;
        width_ = phys_w;
        height_ = phys_h;
        dpi_scale_ = dpi_scale > 0.1f ? dpi_scale : 1.0f;
        return SUCCEEDED(rt_->Resize(D2D1::SizeU(width_, height_)));
    }

    bool begin_frame() override {
        if (!rt_) return false;
        if (in_frame_) return true;
        rt_->BeginDraw();
        rt_->SetTransform(D2D1::Matrix3x2F::Scale(dpi_scale_, dpi_scale_));
        in_frame_ = true;
        return true;
    }

    bool end_frame(bool) override {
        if (!in_frame_ || !rt_) return false;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        if (clip_pushed_) {
            rt_->PopAxisAlignedClip();
            clip_pushed_ = false;
        }
        HRESULT hr = rt_->EndDraw();
        in_frame_ = false;
        return SUCCEEDED(hr);
    }

    HDC acquire_gdi_dc(bool preserve_contents) override {
        if (!in_frame_ || !gdi_interop_) return nullptr;
        if (gdi_dc_active_) return active_dc_;
        HDC hdc = nullptr;
        if (SUCCEEDED(gdi_interop_->GetDC(
                preserve_contents ? D2D1_DC_INITIALIZE_MODE_COPY : D2D1_DC_INITIALIZE_MODE_CLEAR,
                &hdc)) && hdc) {
            gdi_dc_active_ = true;
            active_dc_ = hdc;
            return hdc;
        }
        return nullptr;
    }

    void release_gdi_dc(const RECT* dirty_rc) override {
        if (!gdi_dc_active_ || !gdi_interop_) return;
        gdi_interop_->ReleaseDC(const_cast<RECT*>(dirty_rc));
        gdi_dc_active_ = false;
        active_dc_ = nullptr;
    }

    void clear(COLORREF color, float alpha) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        rt_->Clear(colorref_to_d2d(color, alpha));
    }

    void fill_rect(const RECT& rc, COLORREF color, float alpha) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        if (auto br = get_brush(color, alpha)) {
            rt_->FillRectangle(D2D1::RectF(static_cast<float>(rc.left), static_cast<float>(rc.top),
                                           static_cast<float>(rc.right), static_cast<float>(rc.bottom)), br);
        }
    }

    void draw_rect(const RECT& rc, COLORREF fill, bool has_fill,
                   COLORREF stroke, float stroke_w, float rx, float ry) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        D2D1_RECT_F r = D2D1::RectF(static_cast<float>(rc.left), static_cast<float>(rc.top),
                                    static_cast<float>(rc.right), static_cast<float>(rc.bottom));
        if (rx > 0.0f || ry > 0.0f) {
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, rx, ry);
            if (has_fill) { if (auto b = get_brush(fill, 1.0f)) rt_->FillRoundedRectangle(rr, b); }
            if (stroke_w > 0.0f) { if (auto b = get_brush(stroke, 1.0f)) rt_->DrawRoundedRectangle(rr, b, stroke_w); }
        } else {
            if (has_fill) { if (auto b = get_brush(fill, 1.0f)) rt_->FillRectangle(r, b); }
            if (stroke_w > 0.0f) { if (auto b = get_brush(stroke, 1.0f)) rt_->DrawRectangle(r, b, stroke_w); }
        }
    }

    void draw_ellipse(const RECT& rc, COLORREF fill, bool has_fill,
                      COLORREF stroke, float stroke_w) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        D2D1_ELLIPSE el = D2D1::Ellipse(
            D2D1::Point2F((rc.left + rc.right) * 0.5f, (rc.top + rc.bottom) * 0.5f),
            (rc.right - rc.left) * 0.5f, (rc.bottom - rc.top) * 0.5f);
        if (has_fill) { if (auto b = get_brush(fill, 1.0f)) rt_->FillEllipse(el, b); }
        if (stroke_w > 0.0f) { if (auto b = get_brush(stroke, 1.0f)) rt_->DrawEllipse(el, b, stroke_w); }
    }

    void draw_line(int x1, int y1, int x2, int y2, COLORREF color, float width) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        if (auto br = get_brush(color, 1.0f)) {
            rt_->DrawLine(D2D1::Point2F(static_cast<float>(x1) + 0.5f, static_cast<float>(y1) + 0.5f),
                          D2D1::Point2F(static_cast<float>(x2) + 0.5f, static_cast<float>(y2) + 0.5f),
                          br, width > 0.0f ? width : 1.0f);
        }
    }

    void draw_text(const wchar_t* text, size_t len, const RECT& rc,
                   COLORREF color, const LOGFONTW& lf, UINT format) override {
        if (!in_frame_ || !dwrite_ || !text || len == 0) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        std::wstring face = lf.lfFaceName[0] ? lf.lfFaceName : L"Segoe UI";
        float px = lf.lfHeight != 0 ? std::fabs(static_cast<float>(lf.lfHeight)) : 14.0f;
        ComPtr<IDWriteTextFormat> tf;
        if (FAILED(dwrite_->CreateTextFormat(face.c_str(), nullptr,
                                             lf.lfWeight >= 600 ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                             lf.lfItalic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                             DWRITE_FONT_STRETCH_NORMAL, px, L"en-us", tf.put()))) return;
        if (format & DT_CENTER) tf->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        if (format & DT_VCENTER) tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (auto br = get_brush(color, 1.0f)) {
            D2D1_RECT_F r = D2D1::RectF(static_cast<float>(rc.left), static_cast<float>(rc.top),
                                        static_cast<float>(rc.right), static_cast<float>(rc.bottom));
            rt_->DrawText(text, static_cast<UINT32>(len), tf.get(), &r, br);
        }
    }

    void blit_bgra(const void* bgra_pixels, int src_w, int src_h, int stride,
                   const RECT& dst_rc, float alpha) override {
        if (!in_frame_ || !bgra_pixels || src_w <= 0 || src_h <= 0) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        std::vector<uint8_t> tmp;
        const void* ptr = bgra_pixels;
        if (profile_.smart_dark == SmartDarkMode::SysColorAndShader) {
            tmp.assign(static_cast<const uint8_t*>(bgra_pixels),
                       static_cast<const uint8_t*>(bgra_pixels) + static_cast<size_t>(stride) * src_h);
            apply_smart_dark_bgra_cpu(tmp.data(), src_w, src_h, stride,
                                      profile_.smart_dark_threshold, profile_.smart_dark_strength, false);
            ptr = tmp.data();
        }
        D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        ComPtr<ID2D1Bitmap> bmp;
        if (FAILED(rt_->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(src_w), static_cast<UINT32>(src_h)),
                                     ptr, static_cast<UINT32>(stride), &bp, bmp.put()))) return;
        D2D1_RECT_F dr = D2D1::RectF(static_cast<float>(dst_rc.left), static_cast<float>(dst_rc.top),
                                     static_cast<float>(dst_rc.right), static_cast<float>(dst_rc.bottom));
        rt_->DrawBitmap(bmp.get(), &dr, alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }

    void set_clip_rect(const RECT* rc) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        if (clip_pushed_) { rt_->PopAxisAlignedClip(); clip_pushed_ = false; }
        if (rc) {
            rt_->PushAxisAlignedClip(D2D1::RectF(static_cast<float>(rc->left), static_cast<float>(rc->top),
                                                 static_cast<float>(rc->right), static_cast<float>(rc->bottom)),
                                     D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            clip_pushed_ = true;
        }
    }

    void apply_smart_dark_pass(const AppProfile& profile) override {
        profile_ = profile;
    }

private:
    ID2D1SolidColorBrush* get_brush(COLORREF color, float alpha) {
        if (!rt_) return nullptr;
        D2D1_COLOR_F cf = colorref_to_d2d(color, alpha);
        if (!brush_) rt_->CreateSolidColorBrush(cf, brush_.put());
        else brush_->SetColor(cf);
        return brush_.get();
    }

    HWND hwnd_ = nullptr;
    uint32_t width_ = 1, height_ = 1;
    float dpi_scale_ = 1.0f;
    AppProfile profile_;
    bool in_frame_ = false;
    bool gdi_dc_active_ = false;
    bool clip_pushed_ = false;
    HDC active_dc_ = nullptr;

    ComPtr<ID2D1Factory> factory_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1GdiInteropRenderTarget> gdi_interop_;
    ComPtr<ID2D1SolidColorBrush> brush_;
};

} // namespace

std::unique_ptr<IRenderBackend> create_d2d_win7_backend() {
    return std::make_unique<BackendD2DWin7>();
}

} // namespace fr
