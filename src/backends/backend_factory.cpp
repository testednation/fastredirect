#include "fastredirect/render_backend.h"
#include "fastredirect/os_loader.h"
#include <algorithm>
#include <cmath>

namespace fr {

void apply_smart_dark_bgra_cpu(uint8_t* bgra, int width, int height, int stride,
                               float threshold, float strength, bool mica_alpha_punch) {
    if (!bgra || width <= 0 || height <= 0) return;
    const float t0 = threshold * 0.7f;
    const float tspan = (threshold - t0) > 0.05f ? (threshold - t0) : 0.05f;

    for (int y = 0; y < height; ++y) {
        uint8_t* row = bgra + static_cast<size_t>(y) * stride;
        for (int x = 0; x < width; ++x) {
            uint8_t* px = row + x * 4;
            float b = px[0] / 255.0f;
            float g = px[1] / 255.0f;
            float r = px[2] / 255.0f;

            float maxc = std::max(r, std::max(g, b));
            float minc = std::min(r, std::min(g, b));
            float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            float sat = (maxc > 0.001f) ? ((maxc - minc) / maxc) : 0.0f;
            float neutral = std::clamp(1.0f - sat * 2.8f, 0.0f, 1.0f);

            float bright = std::clamp((lum - t0) / tspan, 0.0f, 1.0f) * neutral;
            float darktxt = (1.0f - std::clamp((lum - 0.08f) / 0.20f, 0.0f, 1.0f)) * neutral;

            float inv_r = 0.118f + (1.0f - lum) * 0.14f;
            float inv_g = 0.118f + (1.0f - lum) * 0.14f;
            float inv_b = 0.122f + (1.0f - lum) * 0.14f;

            float k1 = bright * strength;
            float k2 = darktxt * strength * 0.85f;
            r = r + (inv_r - r) * k1;
            g = g + (inv_g - g) * k1;
            b = b + (inv_b - b) * k1;

            r = r + (0.92f - r) * k2;
            g = g + (0.92f - g) * k2;
            b = b + (0.94f - b) * k2;

            float a = 1.0f;
            if (mica_alpha_punch && bright > 0.85f) {
                a = 0.78f;
                r *= a; g *= a; b *= a;
            }

            px[0] = static_cast<uint8_t>(std::clamp(b * 255.0f, 0.0f, 255.0f));
            px[1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 0.0f, 255.0f));
            px[2] = static_cast<uint8_t>(std::clamp(r * 255.0f, 0.0f, 255.0f));
            px[3] = static_cast<uint8_t>(std::clamp(a * 255.0f, 0.0f, 255.0f));
        }
    }
}

std::unique_ptr<IRenderBackend> create_render_backend(const AppProfile& profile) {
    auto& os = OsLoader::instance();
    os.ensure_graphics_loaded();

    if (profile.backend == BackendPreference::GdiOnly) {
        return nullptr;
    }

    auto try_dcomp = [&]() -> std::unique_ptr<IRenderBackend> {
        if (os.has_dcomp_d2d()) return create_dcomp_d2d_backend();
        return nullptr;
    };
    auto try_d2d7 = [&]() -> std::unique_ptr<IRenderBackend> {
        if (os.has_d2d_win7()) return create_d2d_win7_backend();
        return nullptr;
    };
    auto try_d3d9 = [&]() -> std::unique_ptr<IRenderBackend> {
        if (os.has_d3d9()) return create_d3d9_xp_backend();
        return nullptr;
    };

    switch (profile.backend) {
        case BackendPreference::DCompD2D:
            if (auto b = try_dcomp()) return b;
            if (auto b = try_d2d7()) return b;
            return try_d3d9();
        case BackendPreference::D2DWin7:
            if (auto b = try_d2d7()) return b;
            return try_d3d9();
        case BackendPreference::D3D9XP:
            return try_d3d9();
        case BackendPreference::Auto:
        default:
            if (os.version.tier >= OsTier::Win8) {
                if (auto b = try_dcomp()) return b;
            }
            if (os.version.tier >= OsTier::WinVista) {
                if (auto b = try_d2d7()) return b;
            }
            return try_d3d9();
    }
}

} // namespace fr
