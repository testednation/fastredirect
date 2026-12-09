#include "fastredirect/os_loader.h"

namespace fr {

namespace {
struct RtlOsVersionInfoExW {
    ULONG dwOSVersionInfoSize;
    ULONG dwMajorVersion;
    ULONG dwMinorVersion;
    ULONG dwBuildNumber;
    ULONG dwPlatformId;
    WCHAR szCSDVersion[128];
    USHORT wServicePackMajor;
    USHORT wServicePackMinor;
    USHORT wSuiteMask;
    UCHAR wProductType;
    UCHAR wReserved;
};
using RtlGetVersionFn = LONG(WINAPI*)(RtlOsVersionInfoExW*);
using IsWow64ProcessFn = BOOL(WINAPI*)(HANDLE, PBOOL);
} // namespace

OsLoader& OsLoader::instance() {
    static OsLoader inst;
    return inst;
}

OsLoader::OsLoader() {
    h_ntdll = GetModuleHandleW(L"ntdll.dll");
    h_kernel32 = GetModuleHandleW(L"kernel32.dll");
    h_user32 = GetModuleHandleW(L"user32.dll");

    // Detect real OS version via RtlGetVersion (unaffected by compatibility shims/manifests)
    if (h_ntdll) {
        auto rtl_get_ver = reinterpret_cast<RtlGetVersionFn>(
            GetProcAddress(h_ntdll, "RtlGetVersion"));
        if (rtl_get_ver) {
            RtlOsVersionInfoExW vi = {};
            vi.dwOSVersionInfoSize = sizeof(vi);
            if (rtl_get_ver(&vi) == 0) {
                version.major = vi.dwMajorVersion;
                version.minor = vi.dwMinorVersion;
                version.build = vi.dwBuildNumber;
            }
        }
    }

    if (version.major >= 10) {
        version.tier = (version.build >= 22000) ? OsTier::Win11 : OsTier::Win10;
    } else if (version.major == 6) {
        if (version.minor == 0) version.tier = OsTier::WinVista;
        else if (version.minor == 1) version.tier = OsTier::Win7;
        else version.tier = OsTier::Win8;
    } else {
        version.tier = OsTier::WinXP;
    }

#if defined(_WIN64)
    version.is_64bit_os = true;
    version.is_wow64 = false;
#else
    version.is_wow64 = false;
    if (h_kernel32) {
        auto pIsWow64 = reinterpret_cast<IsWow64ProcessFn>(
            GetProcAddress(h_kernel32, "IsWow64Process"));
        BOOL wow = FALSE;
        if (pIsWow64 && pIsWow64(GetCurrentProcess(), &wow) && wow) {
            version.is_wow64 = true;
            version.is_64bit_os = true;
        }
    }
#endif

    // Kernel32 ConPTY (Win10 1809+)
    if (h_kernel32) {
        pCreatePseudoConsole = reinterpret_cast<decltype(pCreatePseudoConsole)>(
            GetProcAddress(h_kernel32, "CreatePseudoConsole"));
        pResizePseudoConsole = reinterpret_cast<decltype(pResizePseudoConsole)>(
            GetProcAddress(h_kernel32, "ResizePseudoConsole"));
        pClosePseudoConsole = reinterpret_cast<decltype(pClosePseudoConsole)>(
            GetProcAddress(h_kernel32, "ClosePseudoConsole"));
    }

    // User32 post-XP APIs
    if (h_user32) {
        pSetWindowCompositionAttribute = reinterpret_cast<decltype(pSetWindowCompositionAttribute)>(
            GetProcAddress(h_user32, "SetWindowCompositionAttribute"));
        pSetProcessDPIAware = reinterpret_cast<decltype(pSetProcessDPIAware)>(
            GetProcAddress(h_user32, "SetProcessDPIAware"));
        pSetProcessDpiAwarenessContext = reinterpret_cast<decltype(pSetProcessDpiAwarenessContext)>(
            GetProcAddress(h_user32, "SetProcessDpiAwarenessContext"));
        pGetDpiForWindow = reinterpret_cast<decltype(pGetDpiForWindow)>(
            GetProcAddress(h_user32, "GetDpiForWindow"));
        pGetDpiForSystem = reinterpret_cast<decltype(pGetDpiForSystem)>(
            GetProcAddress(h_user32, "GetDpiForSystem"));
        pEnableNonClientDpiScaling = reinterpret_cast<decltype(pEnableNonClientDpiScaling)>(
            GetProcAddress(h_user32, "EnableNonClientDpiScaling"));
        pAdjustWindowRectExForDpi = reinterpret_cast<decltype(pAdjustWindowRectExForDpi)>(
            GetProcAddress(h_user32, "AdjustWindowRectExForDpi"));
    }

    // Note: Only GetModuleHandleW (never LoadLibraryW) in constructor so it is 100% DllMain loader-lock safe!
    // Call ensure_shell_loaded() / ensure_graphics_loaded() outside DllMain.
}

void OsLoader::ensure_shell_loaded() {
    LockGuard lock(init_mutex_);
    if (shell_loaded_) return;
    shell_loaded_ = true;

    // DWM (Vista+)
    if (version.tier >= OsTier::WinVista) {
        h_dwmapi = LoadLibraryW(L"dwmapi.dll");
        if (h_dwmapi) {
            pDwmSetWindowAttribute = reinterpret_cast<decltype(pDwmSetWindowAttribute)>(
                GetProcAddress(h_dwmapi, "DwmSetWindowAttribute"));
            pDwmExtendFrameIntoClientArea = reinterpret_cast<decltype(pDwmExtendFrameIntoClientArea)>(
                GetProcAddress(h_dwmapi, "DwmExtendFrameIntoClientArea"));
            pDwmEnableBlurBehindWindow = reinterpret_cast<decltype(pDwmEnableBlurBehindWindow)>(
                GetProcAddress(h_dwmapi, "DwmEnableBlurBehindWindow"));
            pDwmIsCompositionEnabled = reinterpret_cast<decltype(pDwmIsCompositionEnabled)>(
                GetProcAddress(h_dwmapi, "DwmIsCompositionEnabled"));
        }
    }

    // Shcore (Win8.1+)
    if (version.tier >= OsTier::Win8) {
        h_shcore = LoadLibraryW(L"shcore.dll");
        if (h_shcore) {
            pSetProcessDpiAwareness = reinterpret_cast<decltype(pSetProcessDpiAwareness)>(
                GetProcAddress(h_shcore, "SetProcessDpiAwareness"));
            pGetDpiForMonitor = reinterpret_cast<decltype(pGetDpiForMonitor)>(
                GetProcAddress(h_shcore, "GetDpiForMonitor"));
        }
    }

    // UxTheme (XP+ for SetWindowTheme, Win10 1809+ for dark mode ordinals)
    h_uxtheme = LoadLibraryW(L"uxtheme.dll");
    if (h_uxtheme) {
        pSetWindowTheme = reinterpret_cast<decltype(pSetWindowTheme)>(
            GetProcAddress(h_uxtheme, "SetWindowTheme"));
        if (version.tier >= OsTier::Win10 && version.build >= 17763) {
            pRefreshImmersiveColorPolicyState = reinterpret_cast<decltype(pRefreshImmersiveColorPolicyState)>(
                GetProcAddress(h_uxtheme, MAKEINTRESOURCEA(104)));
            pAllowDarkModeForWindow = reinterpret_cast<decltype(pAllowDarkModeForWindow)>(
                GetProcAddress(h_uxtheme, MAKEINTRESOURCEA(133)));
            pFlushMenuThemes = reinterpret_cast<decltype(pFlushMenuThemes)>(
                GetProcAddress(h_uxtheme, MAKEINTRESOURCEA(136)));
            if (version.build >= 18362) {
                pSetPreferredAppMode = reinterpret_cast<decltype(pSetPreferredAppMode)>(
                    GetProcAddress(h_uxtheme, MAKEINTRESOURCEA(135)));
            } else {
                pAllowDarkModeForApp = reinterpret_cast<decltype(pAllowDarkModeForApp)>(
                    GetProcAddress(h_uxtheme, MAKEINTRESOURCEA(135)));
            }
        }
    }

    // ImageHlp (XP+ for PE checksums)
    h_imagehlp = LoadLibraryW(L"imagehlp.dll");
    if (h_imagehlp) {
        pCheckSumMappedFile = reinterpret_cast<decltype(pCheckSumMappedFile)>(
            GetProcAddress(h_imagehlp, "CheckSumMappedFile"));
    }
}

void OsLoader::ensure_graphics_loaded() {
    LockGuard lock(init_mutex_);
    if (graphics_loaded_) return;
    graphics_loaded_ = true;

    // Direct3D 11 / DXGI / D2D1 / DirectWrite / DirectComposition (Win7+)
    if (version.tier >= OsTier::WinVista) {
        h_d3d11 = LoadLibraryW(L"d3d11.dll");
        if (h_d3d11) {
            pD3D11CreateDevice = reinterpret_cast<void*>(GetProcAddress(h_d3d11, "D3D11CreateDevice"));
        }
        h_dxgi = LoadLibraryW(L"dxgi.dll");
        if (h_dxgi) {
            pCreateDXGIFactory1 = reinterpret_cast<void*>(GetProcAddress(h_dxgi, "CreateDXGIFactory1"));
        }
        h_d2d1 = LoadLibraryW(L"d2d1.dll");
        if (h_d2d1) {
            pD2D1CreateFactory = reinterpret_cast<void*>(GetProcAddress(h_d2d1, "D2D1CreateFactory"));
        }
        h_dwrite = LoadLibraryW(L"dwrite.dll");
        if (h_dwrite) {
            pDWriteCreateFactory = reinterpret_cast<void*>(GetProcAddress(h_dwrite, "DWriteCreateFactory"));
        }
    }

    if (version.tier >= OsTier::Win8) {
        h_dcomp = LoadLibraryW(L"dcomp.dll");
        if (h_dcomp) {
            pDCompositionCreateDevice = reinterpret_cast<void*>(
                GetProcAddress(h_dcomp, "DCompositionCreateDevice"));
        }
    }

    // Direct3D 9 (Available on XP SP3 through Win11!)
    h_d3d9 = LoadLibraryW(L"d3d9.dll");
    if (h_d3d9) {
        pDirect3DCreate9 = reinterpret_cast<void*>(GetProcAddress(h_d3d9, "Direct3DCreate9"));
        pDirect3DCreate9Ex = reinterpret_cast<void*>(GetProcAddress(h_d3d9, "Direct3DCreate9Ex"));
    }

    // D3DCompiler (optional runtime HLSL compilation; try newest to oldest)
    const wchar_t* compilers[] = {
        L"d3dcompiler_47.dll",
        L"d3dcompiler_43.dll",
        L"d3dcompiler_42.dll"
    };
    for (const wchar_t* dll : compilers) {
        h_d3dcompiler = LoadLibraryW(dll);
        if (h_d3dcompiler) {
            pD3DCompile = reinterpret_cast<void*>(GetProcAddress(h_d3dcompiler, "D3DCompile"));
            if (pD3DCompile) break;
        }
    }
}

const char* OsLoader::tier_name() const {
    switch (version.tier) {
        case OsTier::WinXP: return "Windows XP";
        case OsTier::WinVista: return "Windows Vista";
        case OsTier::Win7: return "Windows 7";
        case OsTier::Win8: return "Windows 8/8.1";
        case OsTier::Win10: return "Windows 10";
        case OsTier::Win11: return "Windows 11";
    }
    return "Unknown";
}

bool OsLoader::is_dwm_composition_active() const {
    if (!pDwmIsCompositionEnabled) return false;
    BOOL enabled = FALSE;
    return SUCCEEDED(pDwmIsCompositionEnabled(&enabled)) && enabled;
}

} // namespace fr
