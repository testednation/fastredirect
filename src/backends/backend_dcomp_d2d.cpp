// Win8 / Win10 / Win11 Backend: Direct3D 11 + Direct2D 1.1 + DirectWrite + DirectComposition
// Zero static Vista+ imports: all entrypoints loaded dynamically through fr::OsLoader.

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include "fastredirect/render_backend.h"
#include "fastredirect/os_loader.h"
#include "smart_dark_shaders.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <dcomp.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace fr {

namespace {

// Explicit COM IIDs (zero static dependency on d2d1.lib / dcomp.lib / dxguid.lib)
static const IID kIID_IDXGIDevice       = {0x54ec77fa,0x1377,0x44e6,{0x8c,0x32,0x88,0xfd,0x5f,0x44,0xc8,0x4c}};
static const IID kIID_IDXGIFactory2     = {0x50c83a1c,0xe072,0x4c48,{0x87,0xb0,0x36,0x30,0xfa,0x36,0xa6,0xd0}};
static const IID kIID_IDXGISurface1     = {0x4ae63092,0x6327,0x4c1b,{0x80,0xae,0xbf,0xe1,0x2e,0xa3,0x2b,0x86}};
static const IID kIID_ID3D11Texture2D   = {0x6f15aaf2,0xd208,0x4e89,{0x9a,0xb4,0x48,0x95,0x35,0xd3,0x4f,0x9c}};
static const IID kIID_ID2D1Factory1     = {0xbb12d362,0xdaee,0x4b9a,{0xaa,0x1d,0x14,0xba,0x40,0x1c,0xfa,0x1f}};
static const IID kIID_IDWriteFactory    = {0xb859ee5a,0xd838,0x4b5b,{0xa2,0xe8,0x1a,0xdc,0x7d,0x93,0xdb,0x48}};
static const IID kIID_IDCompositionDevice = {0xc37ea93a,0xe7aa,0x450d,{0xb1,0x6f,0x97,0x46,0xcb,0x04,0x07,0xf3}};
static const IID kIID_ID2D1GdiInterop   = {0xe0db51c3,0x6f77,0x4bae,{0xb3,0xd5,0xe4,0x75,0x09,0xb3,0x58,0x38}};

using PfnD3D11CreateDevice = HRESULT(WINAPI*)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
    const D3D_FEATURE_LEVEL*, UINT, UINT, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
using PfnD2D1CreateFactory = HRESULT(WINAPI*)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS*, void**);
using PfnDWriteCreateFactory = HRESULT(WINAPI*)(DWRITE_FACTORY_TYPE, REFIID, IUnknown**);
using PfnDCompCreateDevice = HRESULT(WINAPI*)(IDXGIDevice*, REFIID, void**);
using PfnD3DCompile = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
    LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

inline D2D1_COLOR_F colorref_to_d2d(COLORREF c, float a = 1.0f) {
    return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, a);
}

struct SmartDarkCB {
    float threshold;
    float strength;
    float mica_punch;
    float pad0;
};

class BackendDCompD2D final : public IRenderBackend {
public:
    const char* name() const override { return "DComp+D2D1.1+DirectWrite"; }

    bool initialize(HWND hwnd, uint32_t phys_w, uint32_t phys_h,
                    float dpi_scale, const AppProfile& profile) override {
        hwnd_ = hwnd;
        width_ = phys_w > 0 ? phys_w : 1;
        height_ = phys_h > 0 ? phys_h : 1;
        dpi_scale_ = dpi_scale > 0.1f ? dpi_scale : 1.0f;
        profile_ = profile;

        auto& os = OsLoader::instance();
        os.ensure_graphics_loaded();
        auto pD3D11 = reinterpret_cast<PfnD3D11CreateDevice>(os.pD3D11CreateDevice);
        auto pD2D1  = reinterpret_cast<PfnD2D1CreateFactory>(os.pD2D1CreateFactory);
        auto pDW    = reinterpret_cast<PfnDWriteCreateFactory>(os.pDWriteCreateFactory);
        auto pDComp = reinterpret_cast<PfnDCompCreateDevice>(os.pDCompositionCreateDevice);
        if (!pD3D11 || !pD2D1 || !pDW || !pDComp) return false;

        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_FEATURE_LEVEL levels[] = {
            D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
        };
        D3D_FEATURE_LEVEL chosen = D3D_FEATURE_LEVEL_11_0;
        HRESULT hr = pD3D11(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                            levels, 4, D3D11_SDK_VERSION,
                            d3d_dev_.put(), &chosen, d3d_ctx_.put());
        if (FAILED(hr)) {
            hr = pD3D11(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                        levels, 4, D3D11_SDK_VERSION,
                        d3d_dev_.put(), &chosen, d3d_ctx_.put());
            if (FAILED(hr)) return false;
        }

        ComPtr<IDXGIDevice> dxgi_dev;
        if (FAILED(d3d_dev_->QueryInterface(kIID_IDXGIDevice, dxgi_dev.put_void()))) return false;

        D2D1_FACTORY_OPTIONS fopts = {};
        if (FAILED(pD2D1(D2D1_FACTORY_TYPE_MULTI_THREADED, kIID_ID2D1Factory1, &fopts,
                         d2d_factory_.put_void()))) return false;

        if (FAILED(d2d_factory_->CreateDevice(dxgi_dev.get(), d2d_dev_.put()))) return false;
        if (FAILED(d2d_dev_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, d2d_ctx_.put()))) return false;

        if (FAILED(pDW(DWRITE_FACTORY_TYPE_SHARED, kIID_IDWriteFactory,
                       reinterpret_cast<IUnknown**>(dwrite_.put())))) return false;

        // Create DirectComposition device, target, visual & swapchain
        ComPtr<IDXGIAdapter> adapter;
        if (FAILED(dxgi_dev->GetAdapter(adapter.put()))) return false;
        ComPtr<IDXGIFactory2> factory2;
        if (FAILED(adapter->GetParent(kIID_IDXGIFactory2, factory2.put_void()))) return false;

        DXGI_SWAP_CHAIN_DESC1 scd = {};
        scd.Width = width_;
        scd.Height = height_;
        scd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scd.SampleDesc.Count = 1;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.BufferCount = 2;
        scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        scd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (FAILED(factory2->CreateSwapChainForComposition(dxgi_dev.get(), &scd, nullptr,
                                                           swapchain_.put()))) {
            return false;
        }

        if (FAILED(pDComp(dxgi_dev.get(), kIID_IDCompositionDevice, dcomp_dev_.put_void()))) return false;
        // topmost = FALSE keeps native Win32 child controls (BUTTON, EDIT, etc.) visible above our GPU client layer
        if (FAILED(dcomp_dev_->CreateTargetForHwnd(hwnd_, FALSE, dcomp_target_.put()))) return false;
        if (FAILED(dcomp_dev_->CreateVisual(dcomp_visual_.put()))) return false;
        if (FAILED(dcomp_visual_->SetContent(swapchain_.get()))) return false;
        if (FAILED(dcomp_target_->SetRoot(dcomp_visual_.get()))) return false;
        dcomp_dev_->Commit();

        if (!create_surfaces()) return false;
        init_smart_dark_shader();

        log_msg(LogLevel::Info, "backend", "Initialized %s (%ux%u, scale=%.2f, shader=%d)",
                name(), width_, height_, static_cast<double>(dpi_scale_),
                smart_dark_ps_ ? 1 : 0);
        return true;
    }

    bool resize(uint32_t phys_w, uint32_t phys_h, float dpi_scale) override {
        if (phys_w == 0 || phys_h == 0) return true;
        if (phys_w == width_ && phys_h == height_ && std::fabs(dpi_scale - dpi_scale_) < 0.01f) {
            return true;
        }
        width_ = phys_w;
        height_ = phys_h;
        dpi_scale_ = dpi_scale > 0.1f ? dpi_scale : 1.0f;

        release_surfaces();
        if (swapchain_) {
            HRESULT hr = swapchain_->ResizeBuffers(0, width_, height_, DXGI_FORMAT_UNKNOWN, 0);
            if (FAILED(hr)) return false;
        }
        bool ok = create_surfaces();
        if (ok && dcomp_dev_) dcomp_dev_->Commit();
        return ok;
    }

    bool begin_frame() override {
        if (!d2d_ctx_ || !canvas_bitmap_) return false;
        if (in_frame_) return true;
        d2d_ctx_->SetTarget(canvas_bitmap_.get());
        d2d_ctx_->BeginDraw();
        d2d_ctx_->SetTransform(D2D1::Matrix3x2F::Scale(dpi_scale_, dpi_scale_));
        in_frame_ = true;
        smart_dark_requested_ = false;
        return true;
    }

    bool end_frame(bool vsync) override {
        if (!in_frame_) return false;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        if (clip_pushed_) {
            d2d_ctx_->PopAxisAlignedClip();
            clip_pushed_ = false;
        }
        HRESULT hr = d2d_ctx_->EndDraw();
        in_frame_ = false;
        if (FAILED(hr)) return false;

        resolve_canvas_to_swapchain();

        if (swapchain_) {
            swapchain_->Present(vsync ? 1 : 0, 0);
        }
        if (dcomp_dev_) {
            dcomp_dev_->Commit();
        }
        return true;
    }

    HDC acquire_gdi_dc(bool preserve_contents) override {
        if (!in_frame_ || !gdi_interop_) return nullptr;
        if (gdi_dc_active_) return active_gdi_dc_;
        HDC hdc = nullptr;
        HRESULT hr = gdi_interop_->GetDC(
            preserve_contents ? D2D1_DC_INITIALIZE_MODE_COPY : D2D1_DC_INITIALIZE_MODE_CLEAR,
            &hdc);
        if (SUCCEEDED(hr) && hdc) {
            gdi_dc_active_ = true;
            active_gdi_dc_ = hdc;
            return hdc;
        }
        return nullptr;
    }

    void release_gdi_dc(const RECT* dirty_rc) override {
        if (!gdi_dc_active_ || !gdi_interop_) return;
        gdi_interop_->ReleaseDC(const_cast<RECT*>(dirty_rc));
        gdi_dc_active_ = false;
        active_gdi_dc_ = nullptr;
    }

    void clear(COLORREF color, float alpha) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        d2d_ctx_->Clear(colorref_to_d2d(color, alpha));
    }

    void fill_rect(const RECT& rc, COLORREF color, float alpha) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        auto brush = get_brush(color, alpha);
        if (!brush) return;
        D2D1_RECT_F r = D2D1::RectF(static_cast<float>(rc.left), static_cast<float>(rc.top),
                                    static_cast<float>(rc.right), static_cast<float>(rc.bottom));
        d2d_ctx_->FillRectangle(r, brush);
    }

    void draw_rect(const RECT& rc, COLORREF fill, bool has_fill,
                   COLORREF stroke, float stroke_w, float rx, float ry) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        D2D1_RECT_F r = D2D1::RectF(static_cast<float>(rc.left), static_cast<float>(rc.top),
                                    static_cast<float>(rc.right), static_cast<float>(rc.bottom));
        if (rx > 0.0f || ry > 0.0f) {
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, rx, ry);
            if (has_fill) {
                if (auto br = get_brush(fill, 1.0f)) d2d_ctx_->FillRoundedRectangle(rr, br);
            }
            if (stroke_w > 0.0f) {
                if (auto br = get_brush(stroke, 1.0f)) d2d_ctx_->DrawRoundedRectangle(rr, br, stroke_w);
            }
        } else {
            if (has_fill) {
                if (auto br = get_brush(fill, 1.0f)) d2d_ctx_->FillRectangle(r, br);
            }
            if (stroke_w > 0.0f) {
                if (auto br = get_brush(stroke, 1.0f)) d2d_ctx_->DrawRectangle(r, br, stroke_w);
            }
        }
    }

    void draw_ellipse(const RECT& rc, COLORREF fill, bool has_fill,
                      COLORREF stroke, float stroke_w) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        float cx = (rc.left + rc.right) * 0.5f;
        float cy = (rc.top + rc.bottom) * 0.5f;
        float rx = (rc.right - rc.left) * 0.5f;
        float ry = (rc.bottom - rc.top) * 0.5f;
        D2D1_ELLIPSE el = D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry);
        if (has_fill) {
            if (auto br = get_brush(fill, 1.0f)) d2d_ctx_->FillEllipse(el, br);
        }
        if (stroke_w > 0.0f) {
            if (auto br = get_brush(stroke, 1.0f)) d2d_ctx_->DrawEllipse(el, br, stroke_w);
        }
    }

    void draw_line(int x1, int y1, int x2, int y2, COLORREF color, float width) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        if (auto br = get_brush(color, 1.0f)) {
            d2d_ctx_->DrawLine(D2D1::Point2F(static_cast<float>(x1) + 0.5f, static_cast<float>(y1) + 0.5f),
                               D2D1::Point2F(static_cast<float>(x2) + 0.5f, static_cast<float>(y2) + 0.5f),
                               br, width > 0.0f ? width : 1.0f);
        }
    }

    void draw_text(const wchar_t* text, size_t len, const RECT& rc,
                   COLORREF color, const LOGFONTW& lf, UINT format) override {
        if (!in_frame_ || !dwrite_ || !text || len == 0) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        auto fmt = get_text_format(lf, format);
        auto br = get_brush(color, 1.0f);
        if (!fmt || !br) return;
        D2D1_RECT_F r = D2D1::RectF(static_cast<float>(rc.left), static_cast<float>(rc.top),
                                    static_cast<float>(rc.right), static_cast<float>(rc.bottom));
        d2d_ctx_->DrawText(text, static_cast<UINT32>(len), fmt, &r, br,
                           D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }

    void blit_bgra(const void* bgra_pixels, int src_w, int src_h, int stride,
                   const RECT& dst_rc, float alpha) override {
        if (!in_frame_ || !bgra_pixels || src_w <= 0 || src_h <= 0) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);

        D2D1_BITMAP_PROPERTIES1 bp = {};
        bp.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
        bp.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
        bp.dpiX = 96.0f;
        bp.dpiY = 96.0f;

        ComPtr<ID2D1Bitmap1> bmp;
        HRESULT hr = d2d_ctx_->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(src_w), static_cast<UINT32>(src_h)),
                                            bgra_pixels, static_cast<UINT32>(stride), &bp, bmp.put());
        if (FAILED(hr) || !bmp) return;

        D2D1_RECT_F dr = D2D1::RectF(static_cast<float>(dst_rc.left), static_cast<float>(dst_rc.top),
                                     static_cast<float>(dst_rc.right), static_cast<float>(dst_rc.bottom));
        d2d_ctx_->DrawBitmap(bmp.get(), &dr, alpha, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }

    void set_clip_rect(const RECT* rc) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        if (clip_pushed_) {
            d2d_ctx_->PopAxisAlignedClip();
            clip_pushed_ = false;
        }
        if (rc) {
            D2D1_RECT_F r = D2D1::RectF(static_cast<float>(rc->left), static_cast<float>(rc->top),
                                        static_cast<float>(rc->right), static_cast<float>(rc->bottom));
            d2d_ctx_->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            clip_pushed_ = true;
        }
    }

    void apply_smart_dark_pass(const AppProfile& profile) override {
        profile_ = profile;
        smart_dark_requested_ = (profile.smart_dark == SmartDarkMode::SysColorAndShader);
    }

private:
    bool create_surfaces() {
        // 1. GDI-compatible offscreen D3D11 canvas texture
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = width_;
        td.Height = height_;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        td.MiscFlags = D3D11_RESOURCE_MISC_GDI_COMPATIBLE;
        if (FAILED(d3d_dev_->CreateTexture2D(&td, nullptr, canvas_tex_.put()))) return false;
        if (FAILED(d3d_dev_->CreateShaderResourceView(canvas_tex_.get(), nullptr, canvas_srv_.put()))) return false;

        ComPtr<IDXGISurface1> surf1;
        if (FAILED(canvas_tex_->QueryInterface(kIID_IDXGISurface1, surf1.put_void()))) return false;

        D2D1_BITMAP_PROPERTIES1 bp = {};
        bp.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
        bp.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
        bp.dpiX = 96.0f;
        bp.dpiY = 96.0f;
        bp.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_GDI_COMPATIBLE;
        if (FAILED(d2d_ctx_->CreateBitmapFromDxgiSurface(surf1.get(), &bp, canvas_bitmap_.put()))) {
            return false;
        }

        d2d_ctx_->QueryInterface(kIID_ID2D1GdiInterop, gdi_interop_.put_void());

        // 2. Swapchain backbuffer RTV
        ComPtr<ID3D11Texture2D> backbuf;
        if (FAILED(swapchain_->GetBuffer(0, kIID_ID3D11Texture2D, backbuf.put_void()))) return false;
        if (FAILED(d3d_dev_->CreateRenderTargetView(backbuf.get(), nullptr, backbuf_rtv_.put()))) return false;

        return true;
    }

    void release_surfaces() {
        if (d2d_ctx_) d2d_ctx_->SetTarget(nullptr);
        gdi_interop_.reset();
        canvas_bitmap_.reset();
        canvas_srv_.reset();
        canvas_tex_.reset();
        backbuf_rtv_.reset();
    }

    void init_smart_dark_shader() {
        auto pCompile = reinterpret_cast<PfnD3DCompile>(OsLoader::instance().pD3DCompile);
        if (!pCompile || !d3d_dev_) return;

        ComPtr<ID3DBlob> vs_blob, ps_blob, err_blob;
        if (SUCCEEDED(pCompile(kFullscreenVs40, std::strlen(kFullscreenVs40), "fs_vs",
                               nullptr, nullptr, "main", "vs_4_0", 0, 0,
                               vs_blob.put(), err_blob.put()))) {
            d3d_dev_->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(),
                                         nullptr, fs_vs_.put());
        }
        err_blob.reset();
        if (SUCCEEDED(pCompile(kSmartDarkHlslPS40, std::strlen(kSmartDarkHlslPS40), "sd_ps",
                               nullptr, nullptr, "main", "ps_4_0", 0, 0,
                               ps_blob.put(), err_blob.put()))) {
            d3d_dev_->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(),
                                        nullptr, smart_dark_ps_.put());
        }

        D3D11_BUFFER_DESC cbd = {};
        cbd.ByteWidth = sizeof(SmartDarkCB);
        cbd.Usage = D3D11_USAGE_DYNAMIC;
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        d3d_dev_->CreateBuffer(&cbd, nullptr, sd_cb_.put());

        D3D11_SAMPLER_DESC sd = {};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        d3d_dev_->CreateSamplerState(&sd, sampler_.put());
    }

    void resolve_canvas_to_swapchain() {
        if (!d3d_ctx_ || !swapchain_ || !canvas_tex_) return;
        ComPtr<ID3D11Texture2D> backbuf;
        if (FAILED(swapchain_->GetBuffer(0, kIID_ID3D11Texture2D, backbuf.put_void()))) return;

        if (smart_dark_requested_ && fs_vs_ && smart_dark_ps_ && sd_cb_ && backbuf_rtv_ && canvas_srv_) {
            D3D11_MAPPED_SUBRESOURCE mapped = {};
            if (SUCCEEDED(d3d_ctx_->Map(sd_cb_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
                auto* cb = reinterpret_cast<SmartDarkCB*>(mapped.pData);
                cb->threshold = profile_.smart_dark_threshold;
                cb->strength = profile_.smart_dark_strength;
                cb->mica_punch = profile_.mica_client_bleed ? 1.0f : 0.0f;
                cb->pad0 = 0.0f;
                d3d_ctx_->Unmap(sd_cb_.get(), 0);
            }

            ID3D11RenderTargetView* rtv = backbuf_rtv_.get();
            d3d_ctx_->OMSetRenderTargets(1, &rtv, nullptr);
            D3D11_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
            d3d_ctx_->RSSetViewports(1, &vp);
            d3d_ctx_->IASetInputLayout(nullptr);
            d3d_ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            d3d_ctx_->VSSetShader(fs_vs_.get(), nullptr, 0);
            d3d_ctx_->PSSetShader(smart_dark_ps_.get(), nullptr, 0);
            ID3D11Buffer* cbs[] = {sd_cb_.get()};
            d3d_ctx_->PSSetConstantBuffers(0, 1, cbs);
            ID3D11ShaderResourceView* srvs[] = {canvas_srv_.get()};
            d3d_ctx_->PSSetShaderResources(0, 1, srvs);
            ID3D11SamplerState* samps[] = {sampler_.get()};
            d3d_ctx_->PSSetSamplers(0, 1, samps);
            d3d_ctx_->Draw(3, 0);

            ID3D11ShaderResourceView* null_srv[] = {nullptr};
            d3d_ctx_->PSSetShaderResources(0, 1, null_srv);
        } else {
            d3d_ctx_->CopyResource(backbuf.get(), canvas_tex_.get());
        }
    }

    ID2D1SolidColorBrush* get_brush(COLORREF color, float alpha) {
        if (!d2d_ctx_) return nullptr;
        D2D1_COLOR_F cf = colorref_to_d2d(color, alpha);
        if (!solid_brush_) {
            d2d_ctx_->CreateSolidColorBrush(cf, solid_brush_.put());
        } else {
            solid_brush_->SetColor(cf);
        }
        return solid_brush_.get();
    }

    IDWriteTextFormat* get_text_format(const LOGFONTW& lf, UINT format) {
        std::wstring face = lf.lfFaceName[0] ? lf.lfFaceName : L"Segoe UI";
        float px = lf.lfHeight != 0 ? std::fabs(static_cast<float>(lf.lfHeight)) : 14.0f;
        if (px < 8.0f) px = 8.0f;
        if (px > 128.0f) px = 128.0f;
        DWRITE_FONT_WEIGHT weight = (lf.lfWeight >= 600) ? DWRITE_FONT_WEIGHT_SEMI_BOLD
                                  : (lf.lfWeight >= 500) ? DWRITE_FONT_WEIGHT_MEDIUM
                                  : DWRITE_FONT_WEIGHT_NORMAL;
        DWRITE_FONT_STYLE style = lf.lfItalic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;

        std::wstring key = face + L"|" + std::to_wstring(static_cast<int>(px)) + L"|" +
                           std::to_wstring(static_cast<int>(weight)) + L"|" +
                           std::to_wstring(static_cast<int>(style)) + L"|" +
                           std::to_wstring(format & (DT_CENTER | DT_RIGHT | DT_VCENTER | DT_BOTTOM | DT_SINGLELINE));
        auto it = text_cache_.find(key);
        if (it != text_cache_.end()) return it->second.get();

        ComPtr<IDWriteTextFormat> tf;
        if (FAILED(dwrite_->CreateTextFormat(face.c_str(), nullptr, weight, style,
                                             DWRITE_FONT_STRETCH_NORMAL, px, L"en-us", tf.put()))) {
            if (FAILED(dwrite_->CreateTextFormat(L"Segoe UI", nullptr, weight, style,
                                                 DWRITE_FONT_STRETCH_NORMAL, px, L"en-us", tf.put()))) {
                return nullptr;
            }
        }
        if (format & DT_CENTER) tf->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        else if (format & DT_RIGHT) tf->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        else tf->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

        if (format & DT_VCENTER) tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        else if (format & DT_BOTTOM) tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_FAR);
        else tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

        if (format & DT_SINGLELINE) tf->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

        auto* raw = tf.get();
        if (text_cache_.size() > 64) text_cache_.clear();
        text_cache_[key] = std::move(tf);
        return raw;
    }

    HWND hwnd_ = nullptr;
    uint32_t width_ = 1;
    uint32_t height_ = 1;
    float dpi_scale_ = 1.0f;
    AppProfile profile_;
    bool in_frame_ = false;
    bool gdi_dc_active_ = false;
    bool clip_pushed_ = false;
    bool smart_dark_requested_ = false;
    HDC active_gdi_dc_ = nullptr;

    ComPtr<ID3D11Device> d3d_dev_;
    ComPtr<ID3D11DeviceContext> d3d_ctx_;
    ComPtr<ID2D1Factory1> d2d_factory_;
    ComPtr<ID2D1Device> d2d_dev_;
    ComPtr<ID2D1DeviceContext> d2d_ctx_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IDXGISwapChain1> swapchain_;
    ComPtr<IDCompositionDevice> dcomp_dev_;
    ComPtr<IDCompositionTarget> dcomp_target_;
    ComPtr<IDCompositionVisual> dcomp_visual_;

    ComPtr<ID3D11Texture2D> canvas_tex_;
    ComPtr<ID3D11ShaderResourceView> canvas_srv_;
    ComPtr<ID2D1Bitmap1> canvas_bitmap_;
    ComPtr<ID2D1GdiInteropRenderTarget> gdi_interop_;
    ComPtr<ID3D11RenderTargetView> backbuf_rtv_;
    ComPtr<ID2D1SolidColorBrush> solid_brush_;

    ComPtr<ID3D11VertexShader> fs_vs_;
    ComPtr<ID3D11PixelShader> smart_dark_ps_;
    ComPtr<ID3D11Buffer> sd_cb_;
    ComPtr<ID3D11SamplerState> sampler_;

    std::unordered_map<std::wstring, ComPtr<IDWriteTextFormat>> text_cache_;
};

} // namespace

std::unique_ptr<IRenderBackend> create_dcomp_d2d_backend() {
    return std::make_unique<BackendDCompD2D>();
}

} // namespace fr
