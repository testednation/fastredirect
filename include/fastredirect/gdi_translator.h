#pragma once

#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/render_backend.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace fr {

struct GpuDrawCmd {
    enum class Type { FillRect, Rect, Ellipse, Line, Text } type = Type::FillRect;
    RECT rc = {};
    POINT p0 = {}, p1 = {};
    COLORREF fill = 0;
    COLORREF stroke = 0;
    bool has_fill = false;
    float stroke_w = 0.0f;
    float rx = 0.0f;
    float ry = 0.0f;
    std::wstring text;
    LOGFONTW font = {};
    UINT text_fmt = 0;
};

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
    uint64_t memdc_replays = 0;
    int64_t last_frame_qpc = 0;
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

    // Memory DC lifecycle (for double-buffered vector/DirectWrite replay)
    void on_create_compatible_dc(HDC mem_dc);
    void on_delete_dc(HDC hdc);

    // Paint lifecycle
    bool on_begin_paint(HWND hwnd, HDC hdc, const PAINTSTRUCT& ps);
    void on_end_paint(HWND hwnd, const PAINTSTRUCT& ps);

    // Live In-App Tweaker overlay (Ctrl+Shift+F12) & Live A/B Bypass toggle (Ctrl+Shift+F11)
    bool toggle_tweaker();
    bool is_tweaker_visible() const { return tweaker_visible_; }
    bool handle_tweaker_key(WPARAM vk, HWND hwnd, AppProfile& shared_profile);

    bool toggle_live_bypass();
    bool is_live_bypass() const { return live_bypass_; }

    // Substitute legacy bitmap/XP UI face names (MS Sans Serif, MS Shell Dlg, Tahoma, Fixedsys, etc.)
    static bool modernize_logfont(LOGFONTW& lf);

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
    bool record_mem_dc_cmd(HDC hdc, const GpuDrawCmd& cmd);
    void draw_tweaker_overlay(WindowGpuContext& ctx);

    Mutex mutex_;
    AppProfile profile_;
    bool tweaker_visible_ = false;
    bool live_bypass_ = false;
    bool watchdog_marked_healthy_ = false;
    int64_t qpc_freq_ = 0;
    std::wstring tweaker_status_;
    std::unordered_map<HWND, std::unique_ptr<WindowGpuContext>> windows_;
    std::unordered_map<HDC, HWND> active_paint_dcs_;
    std::unordered_map<HDC, std::vector<GpuDrawCmd>> mem_dcs_;
};

} // namespace fr
