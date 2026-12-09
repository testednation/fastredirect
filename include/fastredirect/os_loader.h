#pragma once

#include "fastredirect/common.h"

namespace fr {

enum class OsTier {
    WinXP = 0,     // 5.1 / 5.2
    WinVista = 1,  // 6.0
    Win7 = 2,      // 6.1
    Win8 = 3,      // 6.2 / 6.3
    Win10 = 4,     // 10.0 (< 22000)
    Win11 = 5      // 10.0 (>= 22000)
};

struct OsVersionInfo {
    DWORD major = 5;
    DWORD minor = 1;
    DWORD build = 2600;
    OsTier tier = OsTier::WinXP;
    bool is_64bit_os = false;
    bool is_wow64 = false;
};

// DWM / UxTheme / Composition structures defined locally for XP-header independence
struct FrMargins {
    int cxLeftWidth;
    int cxRightWidth;
    int cyTopHeight;
    int cyBottomHeight;
};

struct FrDwmBlurBehind {
    DWORD dwFlags;
    BOOL fEnable;
    HRGN hRgnBlur;
    BOOL fTransitionOnMaximized;
};

enum FrAccentState : int {
    ACCENT_DISABLED = 0,
    ACCENT_ENABLE_GRADIENT = 1,
    ACCENT_ENABLE_TRANSPARENTGRADIENT = 2,
    ACCENT_ENABLE_BLURBEHIND = 3,
    ACCENT_ENABLE_ACRYLICBLURBEHIND = 4,
    ACCENT_INVALID_STATE = 5
};

struct FrAccentPolicy {
    int accent_state;
    int accent_flags;
    DWORD gradient_color;
    int animation_id;
};

struct FrWindowCompositionAttribData {
    DWORD attrib;
    PVOID pvData;
    SIZE_T cbData;
};

enum FrPreferredAppMode : int {
    FR_APPMODE_DEFAULT = 0,
    FR_APPMODE_ALLOW_DARK = 1,
    FR_APPMODE_FORCE_DARK = 2,
    FR_APPMODE_FORCE_LIGHT = 3,
    FR_APPMODE_MAX = 4
};

// DWMWA constants
static constexpr DWORD FR_DWMWA_USE_IMMERSIVE_DARK_MODE_PRE20H1 = 19;
static constexpr DWORD FR_DWMWA_USE_IMMERSIVE_DARK_MODE = 20;
static constexpr DWORD FR_DWMWA_WINDOW_CORNER_PREFERENCE = 33;
static constexpr DWORD FR_DWMWA_BORDER_COLOR = 34;
static constexpr DWORD FR_DWMWA_CAPTION_COLOR = 35;
static constexpr DWORD FR_DWMWA_TEXT_COLOR = 36;
static constexpr DWORD FR_DWMWA_SYSTEMBACKDROP_TYPE = 38;

static constexpr DWORD FR_DWMSBT_AUTO = 0;
static constexpr DWORD FR_DWMSBT_NONE = 1;
static constexpr DWORD FR_DWMSBT_MAINWINDOW = 2;       // Mica
static constexpr DWORD FR_DWMSBT_TRANSIENTWINDOW = 3;  // Acrylic
static constexpr DWORD FR_DWMSBT_TABBEDWINDOW = 4;     // Mica Alt

static constexpr DWORD FR_DWMWCP_DEFAULT = 0;
static constexpr DWORD FR_DWMWCP_DONOTROUND = 1;
static constexpr DWORD FR_DWMWCP_ROUND = 2;
static constexpr DWORD FR_DWMWCP_ROUNDSMALL = 3;

// Dynamic function pointer table (every post-XP API resolved safely at runtime)
struct OsLoader {
    OsVersionInfo version;

    // Modules (cached, never freed prematurely)
    HMODULE h_ntdll = nullptr;
    HMODULE h_kernel32 = nullptr;
    HMODULE h_user32 = nullptr;
    HMODULE h_dwmapi = nullptr;
    HMODULE h_uxtheme = nullptr;
    HMODULE h_shcore = nullptr;
    HMODULE h_d3d11 = nullptr;
    HMODULE h_dxgi = nullptr;
    HMODULE h_d2d1 = nullptr;
    HMODULE h_dwrite = nullptr;
    HMODULE h_dcomp = nullptr;
    HMODULE h_d3d9 = nullptr;
    HMODULE h_d3dcompiler = nullptr;
    HMODULE h_imagehlp = nullptr;

    // DWM
    HRESULT(WINAPI* pDwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD) = nullptr;
    HRESULT(WINAPI* pDwmExtendFrameIntoClientArea)(HWND, const FrMargins*) = nullptr;
    HRESULT(WINAPI* pDwmEnableBlurBehindWindow)(HWND, const FrDwmBlurBehind*) = nullptr;
    HRESULT(WINAPI* pDwmIsCompositionEnabled)(BOOL*) = nullptr;

    // User32 (Win10/11)
    BOOL(WINAPI* pSetWindowCompositionAttribute)(HWND, FrWindowCompositionAttribData*) = nullptr;
    BOOL(WINAPI* pSetProcessDPIAware)() = nullptr;
    BOOL(WINAPI* pSetProcessDpiAwarenessContext)(HANDLE) = nullptr;
    UINT(WINAPI* pGetDpiForWindow)(HWND) = nullptr;
    UINT(WINAPI* pGetDpiForSystem)() = nullptr;
    BOOL(WINAPI* pEnableNonClientDpiScaling)(HWND) = nullptr;
    BOOL(WINAPI* pAdjustWindowRectExForDpi)(LPRECT, DWORD, BOOL, DWORD, UINT) = nullptr;

    // Shcore (Win8.1+)
    HRESULT(WINAPI* pSetProcessDpiAwareness)(int) = nullptr;
    HRESULT(WINAPI* pGetDpiForMonitor)(HMONITOR, int, UINT*, UINT*) = nullptr;

    // UxTheme (WinXP+ / Win10 1809+ ordinals)
    HRESULT(WINAPI* pSetWindowTheme)(HWND, LPCWSTR, LPCWSTR) = nullptr;
    int(WINAPI* pSetPreferredAppMode)(int) = nullptr;       // ordinal 135 (1903+)
    bool(WINAPI* pAllowDarkModeForApp)(bool) = nullptr;     // ordinal 135 (1809)
    bool(WINAPI* pAllowDarkModeForWindow)(HWND, bool) = nullptr; // ordinal 133
    void(WINAPI* pFlushMenuThemes)() = nullptr;             // ordinal 136
    void(WINAPI* pRefreshImmersiveColorPolicyState)() = nullptr; // ordinal 104

    // DirectX / Direct2D / DirectWrite / DirectComposition
    void* pD3D11CreateDevice = nullptr;
    void* pCreateDXGIFactory1 = nullptr;
    void* pD2D1CreateFactory = nullptr;
    void* pDWriteCreateFactory = nullptr;
    void* pDCompositionCreateDevice = nullptr;
    void* pDirect3DCreate9 = nullptr;
    void* pDirect3DCreate9Ex = nullptr;
    void* pD3DCompile = nullptr;

    // ConPTY (Win10 1809+)
    HRESULT(WINAPI* pCreatePseudoConsole)(COORD, HANDLE, HANDLE, DWORD, HANDLE*) = nullptr;
    HRESULT(WINAPI* pResizePseudoConsole)(HANDLE, COORD) = nullptr;
    void(WINAPI* pClosePseudoConsole)(HANDLE) = nullptr;

    // ImageHlp (PE CheckSum)
    PIMAGE_NT_HEADERS(WINAPI* pCheckSumMappedFile)(PVOID, DWORD, PDWORD, PDWORD) = nullptr;

    // Feature availability queries
    bool has_dcomp_d2d() const {
        return pD3D11CreateDevice && pD2D1CreateFactory && pDWriteCreateFactory && pDCompositionCreateDevice;
    }
    bool has_d2d_win7() const {
        return pD2D1CreateFactory && pDWriteCreateFactory;
    }
    bool has_d3d9() const {
        return pDirect3DCreate9 != nullptr;
    }
    bool has_dwm_mica() const {
        return version.tier >= OsTier::Win11 && version.build >= 22621 && pDwmSetWindowAttribute != nullptr;
    }
    bool has_conpty() const {
        return pCreatePseudoConsole && pResizePseudoConsole && pClosePseudoConsole;
    }

    static OsLoader& instance();
    void ensure_shell_loaded();    // Safe to call outside DllMain (loads dwmapi, uxtheme, shcore, imagehlp)
    void ensure_graphics_loaded(); // Safe to call outside DllMain (loads d3d11, dxgi, d2d1, dwrite, dcomp, d3d9)
    const char* tier_name() const;
    bool is_dwm_composition_active() const;

private:
    OsLoader();
    bool shell_loaded_ = false;
    bool graphics_loaded_ = false;
    Mutex init_mutex_;
};

} // namespace fr
