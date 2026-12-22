#pragma once

#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include <unordered_map>
#include <vector>

namespace fr {

struct ChildControlSnapshot {
    HWND hwnd = nullptr;
    RECT orig_rc = {};
    int orig_font_height = 0;
    bool pin_right = false;
    bool pin_bottom = false;
    bool stretch_w = false;
    bool stretch_h = false;
};

struct WindowLayoutState {
    HWND hwnd = nullptr;
    int orig_client_w = 0;
    int orig_client_h = 0;
    bool initial_scaled = false;
    bool resizable_applied = false;
    std::vector<ChildControlSnapshot> children;
};

// Handles Lotus-era UI modernization:
//  - Arbitrary ui_scale GPU zoom + mouse coordinate remapping
//  - Making fixed-size legacy dialogs resizable (WS_THICKFRAME | WS_MAXIMIZEBOX)
//  - Smart child-control anchoring/reflow & proportional control + font scaling on WM_SIZE
class LayoutEngine {
public:
    static LayoutEngine& instance();

    void attach_window(HWND hwnd, const AppProfile& profile);
    void remove_window(HWND hwnd);
    void on_size(HWND hwnd, int new_w, int new_h, const AppProfile& profile);

    // Remaps mouse message lParam (client x, y) when ui_scale != 1.0 so custom canvases
    // (spreadsheet grids, SmartIcons) receive exact logical coordinates.
    static bool remap_mouse_lparam(UINT msg, LPARAM& lp, float ui_scale);

    // Scales a LOGFONTW's lfHeight cleanly by font_scale (returns true if modified)
    static bool scale_logfont(LOGFONTW& lf, float font_scale);

    // Computes scaled/anchored rect for a child control given window size change
    static RECT compute_child_rect(const ChildControlSnapshot& c,
                                   int orig_w, int orig_h,
                                   int new_w, int new_h,
                                   bool proportional);

    void shutdown();

private:
    LayoutEngine() = default;
    void snapshot_children_locked(HWND hwnd, WindowLayoutState& st);
    HFONT get_scaled_font_locked(int target_height, const wchar_t* face);

    Mutex mutex_;
    std::unordered_map<HWND, WindowLayoutState> windows_;
    std::unordered_map<int, HFONT> scaled_fonts_;
};

} // namespace fr
