#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/os_loader.h"
#include "fastredirect/watchdog.h"

namespace fr {
void runtime_install_hooks(const AppProfile& profile);
void runtime_retro_attach_existing_windows();
void runtime_uninstall_hooks();
} // namespace fr

namespace {

volatile LONG g_bootstrapped = 0;
HMODULE g_self_module = nullptr;

// Apply curated framework presets safely (uses GetModuleHandleW only — 100% DllMain loader-lock safe)
void apply_curated_framework_preset(fr::AppProfile& prof) {
    if (!prof.auto_framework_presets) return;
    if (GetModuleHandleW(L"ddraw.dll") || GetModuleHandleW(L"d3d8.dll")) {
        // DirectDraw / D3D8 apps own exclusive video surfaces: modernize chrome/DPI without GDI fighting
        prof.gdi_translation = false;
        prof.backend = fr::BackendPreference::GdiOnly;
        fr::log_msg(fr::LogLevel::Info, "preset", "Applied curated DirectDraw/D3D8 preset (chrome + DPI safe mode)");
    } else if (GetModuleHandleW(L"msvbvm60.dll") || GetModuleHandleW(L"msvbvm50.dll")) {
        prof.dpi_mode = fr::DpiMode::VirtualDpiGpu;
        prof.smart_dark = fr::SmartDarkMode::SysColorAndShader;
        fr::log_msg(fr::LogLevel::Info, "preset", "Applied curated Visual Basic 5/6 preset (Virtual-DPI + Smart-Dark)");
    } else if (GetModuleHandleW(L"mfc42.dll") || GetModuleHandleW(L"mfc42u.dll") ||
               GetModuleHandleW(L"mfc71.dll") || GetModuleHandleW(L"mfc71u.dll")) {
        prof.directwrite_text = true;
        prof.dark_titlebar = true;
        fr::log_msg(fr::LogLevel::Info, "preset", "Applied curated Classic MFC preset (DirectWrite + Dark Explorer)");
    } else if (GetModuleHandleW(L"borlndmm.dll")) {
        prof.dpi_mode = fr::DpiMode::VirtualDpiGpu;
        fr::log_msg(fr::LogLevel::Info, "preset", "Applied curated Delphi/VCL preset (Virtual-DPI)");
    }
}

DWORD WINAPI retro_attach_thread(LPVOID) {
    // Runs strictly outside DllMain loader lock so hot-attaching to already-open windows is 100% deadlock-free
    Sleep(40);
    fr::runtime_retro_attach_existing_windows();
    return 0;
}

void init_runtime(HMODULE self_mod) {
    if (InterlockedCompareExchange(&g_bootstrapped, 1, 0) != 0) return;

    std::wstring exe_path = fr::get_exe_path_w();
    if (fr::is_process_excluded(exe_path)) return;

    std::wstring rt_dir = fr::get_module_dir_w(self_mod);
    auto cfg = fr::GlobalConfig::load_for_current_process(rt_dir);

    if (cfg.allow_shift_bypass && fr::is_shift_bypass_held()) {
        return;
    }

    // Check extra user exclusions
    std::string fname = fr::to_lower_a(fr::wide_to_utf8(fr::get_filename_w(exe_path)));
    for (const auto& ex : cfg.extra_exclusions) {
        if (ex == fname) return;
    }

    // Optional log file path via FR_LOG_FILE or beside runtime in temp
    wchar_t log_env[MAX_PATH * 4] = {};
    if (GetEnvironmentVariableW(L"FR_LOG_FILE", log_env, static_cast<DWORD>(sizeof(log_env) / sizeof(wchar_t))) > 0) {
        fr::log_init(log_env, cfg.log_level);
    } else {
        fr::log_set_level(cfg.log_level);
    }

    auto prof = cfg.resolve_for_exe(exe_path);
    if (!prof.enabled) return;

    // Only auto-apply curated framework presets when user has not explicitly customized this exe
    if (cfg.apps.find(fname) == cfg.apps.end()) {
        apply_curated_framework_preset(prof);
    }

    // Automatic Crash-Watchdog ("Safe Mode"): fall back to Chrome-only if prior launches crashed quickly
    if (fr::CrashWatchdog::on_startup(exe_path, prof.safe_mode_watchdog)) {
        prof.gdi_translation = false;
        prof.backend = fr::BackendPreference::GdiOnly;
        prof.smart_dark = fr::SmartDarkMode::ChromeOnly;
        fr::log_msg(fr::LogLevel::Warn, "watchdog",
                    "Safe Mode engaged for %s after repeated startup crashes (GDI translation disabled)",
                    fname.c_str());
    }

    auto& os = fr::OsLoader::instance();
    fr::log_msg(fr::LogLevel::Info, "runtime", "FastRedirect attached to %s (%d-bit) on %s (build %lu)",
                fr::wide_to_utf8(exe_path).c_str(),
                static_cast<int>(sizeof(void*) * 8),
                os.tier_name(), static_cast<unsigned long>(os.version.build));

    fr::runtime_install_hooks(prof);

    // Deferred retro-attach for any already-open windows (essential for live hot-attach!)
    HANDLE hRetro = CreateThread(nullptr, 0, retro_attach_thread, nullptr, 0, nullptr);
    if (hRetro) CloseHandle(hRetro);
}

} // namespace

// Exported at ordinal #1 so static PE patcher (.fredir import) loads & binds cleanly
extern "C" __declspec(dllexport) void WINAPI FR_Bootstrap() {
    init_runtime(g_self_module);
}

extern "C" BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self_module = hinst;
        DisableThreadLibraryCalls(hinst);
        init_runtime(hinst);
    } else if (reason == DLL_PROCESS_DETACH) {
        fr::runtime_uninstall_hooks();
    }
    return TRUE;
}
