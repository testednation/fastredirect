#pragma once

namespace fr {

// Embedded HLSL Smart-Dark Luminance-Preserving Shader (PS 4.0 for D3D11 / Win7-11)
// Inverts high-luminance, low-saturation UI surfaces (e.g. hardcoded RGB(255,255,255))
// into dark Fluent charcoal while preserving hue on saturated accents, buttons, and photos.
inline constexpr const char* kSmartDarkHlslPS40 = R"(
Texture2D tex0 : register(t0);
SamplerState samp0 : register(s0);

cbuffer SmartDarkParams : register(b0) {
    float threshold;
    float strength;
    float mica_punch;
    float pad0;
};

struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float4 main(VSOut inp) : SV_TARGET {
    float4 c = tex0.Sample(samp0, inp.uv);
    float maxc = max(c.r, max(c.g, c.b));
    float minc = min(c.r, min(c.g, c.b));
    float lum  = dot(c.rgb, float3(0.2126, 0.7152, 0.0722));
    float sat  = (maxc > 0.001) ? ((maxc - minc) / maxc) : 0.0;

    // Invert neutral/low-saturation bright regions and very dark text on bright pages
    float neutral = saturate(1.0 - sat * 2.8);
    float bright_mask = smoothstep(threshold * 0.7, threshold, lum) * neutral;
    float dark_text_mask = (1.0 - smoothstep(0.08, 0.28, lum)) * neutral;

    float3 inv_bg = float3(0.118, 0.118, 0.122) + (1.0 - lum) * 0.14;
    float3 inv_fg = float3(0.92, 0.92, 0.94);

    float3 out_rgb = lerp(c.rgb, inv_bg, bright_mask * strength);
    out_rgb = lerp(out_rgb, inv_fg, dark_text_mask * strength * 0.85);

    float out_a = c.a;
    if (mica_punch > 0.5 && bright_mask > 0.85) {
        out_a = 0.78;
        out_rgb *= out_a;
    }
    return float4(out_rgb, out_a);
}
)";

// Fullscreen triangle vertex shader (PS 4.0 companion, no vertex buffer needed)
inline constexpr const char* kFullscreenVs40 = R"(
struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut main(uint id : SV_VertexID) {
    VSOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}
)";

// Embedded HLSL Smart-Dark Luminance Shader (PS 2.0 for Direct3D 9 / Windows XP)
inline constexpr const char* kSmartDarkHlslPS20 = R"(
sampler2D tex0 : register(s0);
float4 params : register(c0); // x=threshold, y=strength, z=mica_punch

float4 main(float2 uv : TEXCOORD0) : COLOR0 {
    float4 c = tex2D(tex0, uv);
    float maxc = max(c.r, max(c.g, c.b));
    float minc = min(c.r, min(c.g, c.b));
    float lum = dot(c.rgb, float3(0.2126, 0.7152, 0.0722));
    float sat = (maxc > 0.001) ? ((maxc - minc) / maxc) : 0.0;
    float neutral = saturate(1.0 - sat * 2.8);
    float bright = saturate((lum - params.x * 0.7) / max(0.05, params.x * 0.3)) * neutral;
    float darktxt = (1.0 - saturate((lum - 0.08) / 0.20)) * neutral;
    float3 inv_bg = float3(0.118, 0.118, 0.122) + (1.0 - lum) * 0.14;
    float3 inv_fg = float3(0.92, 0.92, 0.94);
    float3 rgb = lerp(c.rgb, inv_bg, bright * params.y);
    rgb = lerp(rgb, inv_fg, darktxt * params.y * 0.85);
    return float4(rgb, 1.0);
}
)";

} // namespace fr
