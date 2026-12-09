#pragma once

#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include <unordered_map>

namespace fr {

struct WindowDpiState {
    UINT dpi = 96;
    float scale = 1.0f;
    bool virtual_dpi_active = false;
};

class DpiMapper {
public:
    static DpiMapper& instance();

    // Configure process DPI awareness before any HWND is created
    void init_process(const AppProfile& profile);

    // Query and cache DPI for a window
    WindowDpiState get_window_dpi(HWND hwnd, const AppProfile& profile);
    void on_dpi_changed(HWND hwnd, UINT new_dpi, const RECT* suggested_rect, const AppProfile& profile);
    void remove_window(HWND hwnd);

    // Coordinate transforms between Physical (swapchain/OS) and Logical (legacy 96-DPI app)
    int phys_to_logical(HWND hwnd, int v, const AppProfile& profile);
    int logical_to_phys(HWND hwnd, int v, const AppProfile& profile);
    void rect_phys_to_logical(HWND hwnd, RECT& rc, const AppProfile& profile);
    void rect_logical_to_phys(HWND hwnd, RECT& rc, const AppProfile& profile);
    LPARAM lparam_phys_to_logical(HWND hwnd, LPARAM lp, const AppProfile& profile);

    // Query system/monitor DPI safely across XP -> Win11
    UINT query_hwnd_dpi(HWND hwnd) const;

private:
    DpiMapper() = default;
    Mutex mutex_;
    std::unordered_map<HWND, WindowDpiState> states_;
    bool process_dpi_initialized_ = false;
};

} // namespace fr
