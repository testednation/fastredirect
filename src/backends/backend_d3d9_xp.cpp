// Windows XP SP3 through Windows 11 Backend: Direct3D 9 + GetDC Interop + PS 2.0 Smart-Dark Shader
// Zero static post-XP imports: Direct3DCreate9 & D3DCompile loaded dynamically via fr::OsLoader.

#include "fastredirect/render_backend.h"
#include "fastredirect/os_loader.h"
#include "smart_dark_shaders.h"

#include <d3d9.h>
#include <d3dcompiler.h>
#include <cmath>
#include <vector>

namespace fr {

namespace {

using PfnDirect3DCreate9 = IDirect3D9*(WINAPI*)(UINT);
using PfnDirect3DCreate9Ex = HRESULT(WINAPI*)(UINT, IDirect3D9Ex**);
using PfnD3DCompile = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
    LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

struct ColorVertex {
    float x, y, z, rhw;
    D3DCOLOR color;
};
constexpr DWORD kFvfColor = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;

struct TexVertex {
    float x, y, z, rhw;
    D3DCOLOR color;
    float u, v;
};
constexpr DWORD kFvfTex = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

inline D3DCOLOR colorref_to_d3d(COLORREF c, float alpha = 1.0f) {
    BYTE a = static_cast<BYTE>(alpha * 255.0f);
    return D3DCOLOR_ARGB(a, GetRValue(c), GetGValue(c), GetBValue(c));
}

class BackendD3D9XP final : public IRenderBackend {
public:
    const char* name() const override { return "Direct3D9-XP"; }

    bool initialize(HWND hwnd, uint32_t phys_w, uint32_t phys_h,
                    float dpi_scale, const AppProfile& profile) override {
        hwnd_ = hwnd;
        width_ = phys_w > 0 ? phys_w : 1;
        height_ = phys_h > 0 ? phys_h : 1;
        dpi_scale_ = dpi_scale > 0.1f ? dpi_scale : 1.0f;
        profile_ = profile;

        auto& os = OsLoader::instance();
        os.ensure_graphics_loaded();
        auto pCreate9Ex = reinterpret_cast<PfnDirect3DCreate9Ex>(os.pDirect3DCreate9Ex);
        auto pCreate9 = reinterpret_cast<PfnDirect3DCreate9>(os.pDirect3DCreate9);
        if (!pCreate9 && !pCreate9Ex) return false;

        fill_pp(profile_.vsync);

        HRESULT hr = E_FAIL;
        // Prefer Direct3D9Ex on Vista–Win11 WDDM (supports hybrid GPUs cleanly),
        // falling back to classic Direct3D9 on Windows XP SP3.
        if (pCreate9Ex && SUCCEEDED(pCreate9Ex(D3D_SDK_VERSION, d3d9_ex_.put())) && d3d9_ex_) {
            hr = d3d9_ex_->CreateDeviceEx(
                D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd_,
                D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED | D3DCREATE_FPU_PRESERVE,
                &pp_, nullptr, dev_ex_.put());
            if (FAILED(hr)) {
                hr = d3d9_ex_->CreateDeviceEx(
                    D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd_,
                    D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED | D3DCREATE_FPU_PRESERVE,
                    &pp_, nullptr, dev_ex_.put());
            }
            if (SUCCEEDED(hr) && dev_ex_) {
                dev_ex_->AddRef();
                dev_ = ComPtr<IDirect3DDevice9>(dev_ex_.get());
            } else {
                d3d9_ex_.reset();
            }
        }

        if (!dev_ && pCreate9) {
            d3d9_ = ComPtr<IDirect3D9>(pCreate9(D3D_SDK_VERSION));
            if (d3d9_) {
                hr = d3d9_->CreateDevice(
                    D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd_,
                    D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED | D3DCREATE_FPU_PRESERVE,
                    &pp_, dev_.put());
                if (FAILED(hr)) {
                    hr = d3d9_->CreateDevice(
                        D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd_,
                        D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED | D3DCREATE_FPU_PRESERVE,
                        &pp_, dev_.put());
                }
            }
        }

        if (!dev_) {
            log_msg(LogLevel::Warn, "backend", "Direct3D9 CreateDevice failed (hr=0x%08lx)",
                    static_cast<unsigned long>(hr));
            return false;
        }

        create_interop_surface();
        init_ps20_shader();

        log_msg(LogLevel::Info, "backend", "Initialized %s (%s, %ux%u, scale=%.2f, ps20=%d)",
                name(), dev_ex_ ? "D3D9Ex" : "D3D9-XP",
                width_, height_, static_cast<double>(dpi_scale_),
                smart_dark_ps_ ? 1 : 0);
        return true;
    }

    bool resize(uint32_t phys_w, uint32_t phys_h, float dpi_scale) override {
        if (!dev_ || phys_w == 0 || phys_h == 0) return true;
        if (phys_w == width_ && phys_h == height_ && std::fabs(dpi_scale - dpi_scale_) < 0.01f) {
            return true;
        }
        width_ = phys_w;
        height_ = phys_h;
        dpi_scale_ = dpi_scale > 0.1f ? dpi_scale : 1.0f;
        interop_surf_.reset();
        fill_pp(profile_.vsync);
        HRESULT hr = dev_ex_ ? dev_ex_->ResetEx(&pp_, nullptr) : dev_->Reset(&pp_);
        if (FAILED(hr)) return false;
        create_interop_surface();
        return true;
    }

    bool begin_frame() override {
        if (!dev_) return false;
        if (in_frame_) return true;
        if (FAILED(dev_->BeginScene())) return false;
        dev_->SetRenderState(D3DRS_ZENABLE, FALSE);
        dev_->SetRenderState(D3DRS_LIGHTING, FALSE);
        dev_->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        dev_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        dev_->SetPixelShader(nullptr);
        dev_->SetTexture(0, nullptr);
        in_frame_ = true;
        smart_dark_requested_ = false;
        return true;
    }

    bool end_frame(bool) override {
        if (!in_frame_ || !dev_) return false;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        dev_->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        dev_->EndScene();
        HRESULT hr = dev_->Present(nullptr, nullptr, nullptr, nullptr);
        in_frame_ = false;
        if (hr == D3DERR_DEVICELOST) {
            if (dev_->TestCooperativeLevel() == D3DERR_DEVICENOTRESET) {
                interop_surf_.reset();
                if (SUCCEEDED(dev_->Reset(&pp_))) create_interop_surface();
            }
        }
        return SUCCEEDED(hr);
    }

    HDC acquire_gdi_dc(bool preserve_contents) override {
        if (!in_frame_ || !dev_ || !interop_surf_) return nullptr;
        if (gdi_dc_active_) return active_dc_;
        if (preserve_contents) {
            ComPtr<IDirect3DSurface9> bb;
            if (SUCCEEDED(dev_->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, bb.put()))) {
                dev_->GetRenderTargetData(bb.get(), interop_surf_.get());
            }
        }
        HDC hdc = nullptr;
        if (SUCCEEDED(interop_surf_->GetDC(&hdc)) && hdc) {
            gdi_dc_active_ = true;
            active_dc_ = hdc;
            return hdc;
        }
        return nullptr;
    }

    void release_gdi_dc(const RECT*) override {
        if (!gdi_dc_active_ || !interop_surf_ || !dev_) return;
        interop_surf_->ReleaseDC(active_dc_);
        gdi_dc_active_ = false;
        active_dc_ = nullptr;

        ComPtr<IDirect3DSurface9> bb;
        if (SUCCEEDED(dev_->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, bb.put()))) {
            dev_->UpdateSurface(interop_surf_.get(), nullptr, bb.get(), nullptr);
        }
    }

    void clear(COLORREF color, float alpha) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        dev_->Clear(0, nullptr, D3DCLEAR_TARGET, colorref_to_d3d(color, alpha), 1.0f, 0);
    }

    void fill_rect(const RECT& rc, COLORREF color, float alpha) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        float l = rc.left * dpi_scale_, t = rc.top * dpi_scale_;
        float r = rc.right * dpi_scale_, b = rc.bottom * dpi_scale_;
        D3DCOLOR col = colorref_to_d3d(color, alpha);
        ColorVertex v[4] = {
            {l, t, 0.0f, 1.0f, col},
            {r, t, 0.0f, 1.0f, col},
            {l, b, 0.0f, 1.0f, col},
            {r, b, 0.0f, 1.0f, col}
        };
        dev_->SetTexture(0, nullptr);
        dev_->SetPixelShader(nullptr);
        dev_->SetFVF(kFvfColor);
        dev_->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(ColorVertex));
    }

    void draw_rect(const RECT& rc, COLORREF fill, bool has_fill,
                   COLORREF stroke, float stroke_w, float, float) override {
        if (has_fill) fill_rect(rc, fill, 1.0f);
        if (stroke_w > 0.0f) {
            draw_line(rc.left, rc.top, rc.right, rc.top, stroke, stroke_w);
            draw_line(rc.right, rc.top, rc.right, rc.bottom, stroke, stroke_w);
            draw_line(rc.right, rc.bottom, rc.left, rc.bottom, stroke, stroke_w);
            draw_line(rc.left, rc.bottom, rc.left, rc.top, stroke, stroke_w);
        }
    }

    void draw_ellipse(const RECT& rc, COLORREF fill, bool has_fill,
                      COLORREF stroke, float stroke_w) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        constexpr int kSegs = 32;
        float cx = (rc.left + rc.right) * 0.5f * dpi_scale_;
        float cy = (rc.top + rc.bottom) * 0.5f * dpi_scale_;
        float rx = (rc.right - rc.left) * 0.5f * dpi_scale_;
        float ry = (rc.bottom - rc.top) * 0.5f * dpi_scale_;

        dev_->SetTexture(0, nullptr);
        dev_->SetPixelShader(nullptr);
        dev_->SetFVF(kFvfColor);

        if (has_fill) {
            std::vector<ColorVertex> fan;
            fan.reserve(kSegs + 2);
            D3DCOLOR c = colorref_to_d3d(fill, 1.0f);
            fan.push_back({cx, cy, 0.0f, 1.0f, c});
            for (int i = 0; i <= kSegs; ++i) {
                float a = (6.2831853f * i) / kSegs;
                fan.push_back({cx + std::cos(a) * rx, cy + std::sin(a) * ry, 0.0f, 1.0f, c});
            }
            dev_->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, kSegs, fan.data(), sizeof(ColorVertex));
        }
        if (stroke_w > 0.0f) {
            std::vector<ColorVertex> ring;
            ring.reserve(kSegs + 1);
            D3DCOLOR c = colorref_to_d3d(stroke, 1.0f);
            for (int i = 0; i <= kSegs; ++i) {
                float a = (6.2831853f * i) / kSegs;
                ring.push_back({cx + std::cos(a) * rx, cy + std::sin(a) * ry, 0.0f, 1.0f, c});
            }
            dev_->DrawPrimitiveUP(D3DPT_LINESTRIP, kSegs, ring.data(), sizeof(ColorVertex));
        }
    }

    void draw_line(int x1, int y1, int x2, int y2, COLORREF color, float) override {
        if (!in_frame_) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);
        D3DCOLOR c = colorref_to_d3d(color, 1.0f);
        ColorVertex v[2] = {
            {x1 * dpi_scale_, y1 * dpi_scale_, 0.0f, 1.0f, c},
            {x2 * dpi_scale_, y2 * dpi_scale_, 0.0f, 1.0f, c}
        };
        dev_->SetTexture(0, nullptr);
        dev_->SetPixelShader(nullptr);
        dev_->SetFVF(kFvfColor);
        dev_->DrawPrimitiveUP(D3DPT_LINELIST, 1, v, sizeof(ColorVertex));
    }

    void draw_text(const wchar_t* text, size_t len, const RECT& rc,
                   COLORREF color, const LOGFONTW& lf, UINT format) override {
        if (!in_frame_ || !text || len == 0) return;
        // On XP D3D9, draw crisp ClearType text through the GDI-interop surface scaled by dpi_scale_
        HDC hdc = acquire_gdi_dc(true);
        if (!hdc) return;
        LOGFONTW scaled_lf = lf;
        if (scaled_lf.lfHeight == 0) scaled_lf.lfHeight = -14;
        scaled_lf.lfHeight = static_cast<LONG>(std::lround(scaled_lf.lfHeight * dpi_scale_));
        scaled_lf.lfQuality = CLEARTYPE_QUALITY;
        HFONT f = CreateFontIndirectW(&scaled_lf);
        HGDIOBJ oldf = SelectObject(hdc, f);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, color);
        RECT sr = {
            static_cast<LONG>(rc.left * dpi_scale_),
            static_cast<LONG>(rc.top * dpi_scale_),
            static_cast<LONG>(rc.right * dpi_scale_),
            static_cast<LONG>(rc.bottom * dpi_scale_)
        };
        DrawTextW(hdc, text, static_cast<int>(len), &sr, format);
        SelectObject(hdc, oldf);
        DeleteObject(f);
        release_gdi_dc(&sr);
    }

    void blit_bgra(const void* bgra_pixels, int src_w, int src_h, int stride,
                   const RECT& dst_rc, float alpha) override {
        if (!in_frame_ || !dev_ || !bgra_pixels || src_w <= 0 || src_h <= 0) return;
        if (gdi_dc_active_) release_gdi_dc(nullptr);

        // Use SYSTEMMEM staging + UpdateTexture -> works on both XP D3D9 and Vista-Win11 D3D9Ex
        ComPtr<IDirect3DTexture9> sys_tex, gpu_tex;
        if (FAILED(dev_->CreateTexture(static_cast<UINT>(src_w), static_cast<UINT>(src_h), 1,
                                       0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, sys_tex.put(), nullptr))) {
            return;
        }
        if (FAILED(dev_->CreateTexture(static_cast<UINT>(src_w), static_cast<UINT>(src_h), 1,
                                       0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, gpu_tex.put(), nullptr))) {
            return;
        }
        D3DLOCKED_RECT lr = {};
        if (SUCCEEDED(sys_tex->LockRect(0, &lr, nullptr, 0))) {
            bool cpu_sd = (profile_.smart_dark == SmartDarkMode::SysColorAndShader && !smart_dark_ps_);
            for (int y = 0; y < src_h; ++y) {
                uint8_t* dst_row = static_cast<uint8_t*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch;
                const uint8_t* src_row = static_cast<const uint8_t*>(bgra_pixels) + static_cast<size_t>(y) * stride;
                std::memcpy(dst_row, src_row, static_cast<size_t>(src_w) * 4);
                for (int x = 0; x < src_w; ++x) dst_row[x * 4 + 3] = 255;
            }
            if (cpu_sd) {
                apply_smart_dark_bgra_cpu(static_cast<uint8_t*>(lr.pBits), src_w, src_h, lr.Pitch,
                                          profile_.smart_dark_threshold, profile_.smart_dark_strength, false);
            }
            sys_tex->UnlockRect(0);
        }
        dev_->UpdateTexture(sys_tex.get(), gpu_tex.get());
        auto& tex = gpu_tex;

        float l = dst_rc.left * dpi_scale_ - 0.5f;
        float t = dst_rc.top * dpi_scale_ - 0.5f;
        float r = dst_rc.right * dpi_scale_ - 0.5f;
        float b = dst_rc.bottom * dpi_scale_ - 0.5f;
        D3DCOLOR col = D3DCOLOR_ARGB(static_cast<BYTE>(alpha * 255.0f), 255, 255, 255);
        TexVertex v[4] = {
            {l, t, 0.0f, 1.0f, col, 0.0f, 0.0f},
            {r, t, 0.0f, 1.0f, col, 1.0f, 0.0f},
            {l, b, 0.0f, 1.0f, col, 0.0f, 1.0f},
            {r, b, 0.0f, 1.0f, col, 1.0f, 1.0f}
        };

        dev_->SetTexture(0, tex.get());
        dev_->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev_->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        if (profile_.smart_dark == SmartDarkMode::SysColorAndShader && smart_dark_ps_) {
            float params[4] = {profile_.smart_dark_threshold, profile_.smart_dark_strength, 0.0f, 0.0f};
            dev_->SetPixelShaderConstantF(0, params, 1);
            dev_->SetPixelShader(smart_dark_ps_.get());
        } else {
            dev_->SetPixelShader(nullptr);
        }
        dev_->SetFVF(kFvfTex);
        dev_->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(TexVertex));
        dev_->SetPixelShader(nullptr);
        dev_->SetTexture(0, nullptr);
    }

    void set_clip_rect(const RECT* rc) override {
        if (!in_frame_ || !dev_) return;
        if (rc) {
            RECT sr = {
                static_cast<LONG>(rc->left * dpi_scale_),
                static_cast<LONG>(rc->top * dpi_scale_),
                static_cast<LONG>(rc->right * dpi_scale_),
                static_cast<LONG>(rc->bottom * dpi_scale_)
            };
            dev_->SetScissorRect(&sr);
            dev_->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
        } else {
            dev_->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        }
    }

    void apply_smart_dark_pass(const AppProfile& profile) override {
        profile_ = profile;
        smart_dark_requested_ = (profile.smart_dark == SmartDarkMode::SysColorAndShader);
    }

private:
    void fill_pp(bool vsync) {
        std::memset(&pp_, 0, sizeof(pp_));
        pp_.Windowed = TRUE;
        pp_.SwapEffect = D3DSWAPEFFECT_DISCARD;
        pp_.hDeviceWindow = hwnd_;
        pp_.BackBufferFormat = D3DFMT_UNKNOWN;
        pp_.BackBufferCount = 1;
        pp_.BackBufferWidth = width_;
        pp_.BackBufferHeight = height_;
        pp_.PresentationInterval = vsync ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
        pp_.Flags = 0;
    }

    void create_interop_surface() {
        if (!dev_) return;
        dev_->CreateOffscreenPlainSurface(width_, height_, D3DFMT_X8R8G8B8,
                                          D3DPOOL_SYSTEMMEM, interop_surf_.put(), nullptr);
    }

    void init_ps20_shader() {
        auto pCompile = reinterpret_cast<PfnD3DCompile>(OsLoader::instance().pD3DCompile);
        if (!pCompile || !dev_) return;
        ComPtr<ID3DBlob> ps_blob, err_blob;
        if (SUCCEEDED(pCompile(kSmartDarkHlslPS20, std::strlen(kSmartDarkHlslPS20), "sd_ps20",
                               nullptr, nullptr, "main", "ps_2_0", 0, 0,
                               ps_blob.put(), err_blob.put()))) {
            dev_->CreatePixelShader(static_cast<const DWORD*>(ps_blob->GetBufferPointer()),
                                    smart_dark_ps_.put());
        }
    }

    HWND hwnd_ = nullptr;
    uint32_t width_ = 1, height_ = 1;
    float dpi_scale_ = 1.0f;
    AppProfile profile_;
    D3DPRESENT_PARAMETERS pp_ = {};
    bool in_frame_ = false;
    bool gdi_dc_active_ = false;
    bool smart_dark_requested_ = false;
    HDC active_dc_ = nullptr;

    ComPtr<IDirect3D9> d3d9_;
    ComPtr<IDirect3D9Ex> d3d9_ex_;
    ComPtr<IDirect3DDevice9> dev_;
    ComPtr<IDirect3DDevice9Ex> dev_ex_;
    ComPtr<IDirect3DSurface9> interop_surf_;
    ComPtr<IDirect3DPixelShader9> smart_dark_ps_;
};

} // namespace

std::unique_ptr<IRenderBackend> create_d3d9_xp_backend() {
    return std::make_unique<BackendD3D9XP>();
}

} // namespace fr
