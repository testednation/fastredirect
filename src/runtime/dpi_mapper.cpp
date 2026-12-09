#include "fastredirect/dpi_mapper.h"
#include "fastredirect/os_loader.h"
#include <cmath>

namespace fr {

namespace {
// DPI_AWARENESS_CONTEXT values (defined explicitly for XP headers)
static HANDLE kDpiCtxPerMonitorV2 = reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4));
static HANDLE kDpiCtxPerMonitor   = reinterpret_cast<HANDLE>(static_cast<intptr_t>(-3));
static HANDLE kDpiCtxSystemAware  = reinterpret_cast<HANDLE>(static_cast<intptr_t>(-2));
static HANDLE kDpiCtxUnaware      = reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1));
} // namespace

DpiMapper& DpiMapper::instance() {
    static DpiMapper inst;
    return inst;
}

void DpiMapper::init_process(const AppProfile& profile) {
    LockGuard lk(mutex_);
    if (process_dpi_initialized_) return;
    process_dpi_initialized_ = true;

    auto& os = OsLoader::instance();
    if (profile.dpi_mode == DpiMode::Unaware) {
        if (os.pSetProcessDpiAwarenessContext) {
            os.pSetProcessDpiAwarenessContext(kDpiCtxUnaware);
        }
        log_msg(LogLevel::Info, "dpi", "DPI mode: Unaware");
        return;
    }

    if (profile.dpi_mode == DpiMode::SystemDpi) {
        if (os.pSetProcessDpiAwarenessContext) {
            os.pSetProcessDpiAwarenessContext(kDpiCtxSystemAware);
        } else if (os.pSetProcessDpiAwareness) {
            os.pSetProcessDpiAwareness(1); // PROCESS_SYSTEM_DPI_AWARE
        } else if (os.pSetProcessDPIAware) {
            os.pSetProcessDPIAware();
        }
        log_msg(LogLevel::Info, "dpi", "DPI mode: System DPI");
        return;
    }

    // VirtualDpiGpu or PerMonitorV2Raw -> request highest native monitor DPI awareness
    bool ok = false;
    if (os.pSetProcessDpiAwarenessContext) {
        ok = os.pSetProcessDpiAwarenessContext(kDpiCtxPerMonitorV2) != FALSE;
        if (!ok) ok = os.pSetProcessDpiAwarenessContext(kDpiCtxPerMonitor) != FALSE;
    }
    if (!ok && os.pSetProcessDpiAwareness) {
        ok = SUCCEEDED(os.pSetProcessDpiAwareness(2)); // PROCESS_PER_MONITOR_DPI_AWARE
    }
    if (!ok && os.pSetProcessDPIAware) {
        ok = os.pSetProcessDPIAware() != FALSE;
    }

    log_msg(LogLevel::Info, "dpi", "DPI awareness initialized (mode=%s, native_ok=%d)",
            to_string(profile.dpi_mode), ok ? 1 : 0);
}

UINT DpiMapper::query_hwnd_dpi(HWND hwnd) const {
    auto& os = OsLoader::instance();
    if (hwnd && os.pGetDpiForWindow) {
        UINT d = os.pGetDpiForWindow(hwnd);
        if (d >= 96) return d;
    }
    if (hwnd && os.pGetDpiForMonitor) {
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        UINT dx = 96, dy = 96;
        if (mon && SUCCEEDED(os.pGetDpiForMonitor(mon, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx >= 96) {
            return dx;
        }
    }
    if (os.pGetDpiForSystem) {
        UINT d = os.pGetDpiForSystem();
        if (d >= 96) return d;
    }
    HDC screen = GetDC(nullptr);
    UINT dpi = 96;
    if (screen) {
        int lx = GetDeviceCaps(screen, LOGPIXELSX);
        if (lx >= 96) dpi = static_cast<UINT>(lx);
        ReleaseDC(nullptr, screen);
    }
    return dpi;
}

WindowDpiState DpiMapper::get_window_dpi(HWND hwnd, const AppProfile& profile) {
    LockGuard lk(mutex_);
    auto it = states_.find(hwnd);
    if (it != states_.end()) return it->second;

    WindowDpiState st;
    st.dpi = query_hwnd_dpi(hwnd);
    st.scale = static_cast<float>(st.dpi) / 96.0f;
    st.virtual_dpi_active = (profile.dpi_mode == DpiMode::VirtualDpiGpu && st.scale > 1.01f);
    if (hwnd) states_[hwnd] = st;
    return st;
}

void DpiMapper::on_dpi_changed(HWND hwnd, UINT new_dpi, const RECT* suggested_rect,
                               const AppProfile& profile) {
    if (new_dpi < 96) new_dpi = 96;
    {
        LockGuard lk(mutex_);
        WindowDpiState& st = states_[hwnd];
        st.dpi = new_dpi;
        st.scale = static_cast<float>(new_dpi) / 96.0f;
        st.virtual_dpi_active = (profile.dpi_mode == DpiMode::VirtualDpiGpu && st.scale > 1.01f);
    }
    if (suggested_rect && hwnd && IsWindow(hwnd)) {
        SetWindowPos(hwnd, nullptr,
                     suggested_rect->left, suggested_rect->top,
                     suggested_rect->right - suggested_rect->left,
                     suggested_rect->bottom - suggested_rect->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    log_msg(LogLevel::Info, "dpi", "Window 0x%p DPI changed to %u (scale=%.2fx)",
            hwnd, new_dpi, static_cast<double>(new_dpi) / 96.0);
}

void DpiMapper::remove_window(HWND hwnd) {
    LockGuard lk(mutex_);
    states_.erase(hwnd);
}

int DpiMapper::phys_to_logical(HWND hwnd, int v, const AppProfile& profile) {
    auto st = get_window_dpi(hwnd, profile);
    if (!st.virtual_dpi_active) return v;
    return static_cast<int>(std::lround(static_cast<float>(v) / st.scale));
}

int DpiMapper::logical_to_phys(HWND hwnd, int v, const AppProfile& profile) {
    auto st = get_window_dpi(hwnd, profile);
    if (!st.virtual_dpi_active) return v;
    return static_cast<int>(std::lround(static_cast<float>(v) * st.scale));
}

void DpiMapper::rect_phys_to_logical(HWND hwnd, RECT& rc, const AppProfile& profile) {
    auto st = get_window_dpi(hwnd, profile);
    if (!st.virtual_dpi_active) return;
    rc.left = static_cast<LONG>(std::lround(static_cast<float>(rc.left) / st.scale));
    rc.top = static_cast<LONG>(std::lround(static_cast<float>(rc.top) / st.scale));
    rc.right = static_cast<LONG>(std::lround(static_cast<float>(rc.right) / st.scale));
    rc.bottom = static_cast<LONG>(std::lround(static_cast<float>(rc.bottom) / st.scale));
}

void DpiMapper::rect_logical_to_phys(HWND hwnd, RECT& rc, const AppProfile& profile) {
    auto st = get_window_dpi(hwnd, profile);
    if (!st.virtual_dpi_active) return;
    rc.left = static_cast<LONG>(std::lround(static_cast<float>(rc.left) * st.scale));
    rc.top = static_cast<LONG>(std::lround(static_cast<float>(rc.top) * st.scale));
    rc.right = static_cast<LONG>(std::lround(static_cast<float>(rc.right) * st.scale));
    rc.bottom = static_cast<LONG>(std::lround(static_cast<float>(rc.bottom) * st.scale));
}

LPARAM DpiMapper::lparam_phys_to_logical(HWND hwnd, LPARAM lp, const AppProfile& profile) {
    auto st = get_window_dpi(hwnd, profile);
    if (!st.virtual_dpi_active) return lp;
    int x = static_cast<short>(LOWORD(lp));
    int y = static_cast<short>(HIWORD(lp));
    short lx = static_cast<short>(std::lround(static_cast<float>(x) / st.scale));
    short ly = static_cast<short>(std::lround(static_cast<float>(y) / st.scale));
    return MAKELPARAM(lx, ly);
}

} // namespace fr
