#pragma once

#include "fastredirect/common.h"
#include <string>
#include <vector>

namespace fr {

struct LaunchOptions {
    std::wstring exe_path;
    std::wstring arguments;
    std::wstring working_dir;
    std::wstring runtime_dir;
    bool ifeo_mode = false;       // Uses DEBUG_ONLY_THIS_PROCESS + DebugActiveProcessStop to prevent recursion
    bool wait_for_exit = false;
    std::string env_backend;      // Optional FR_BACKEND override
    std::string env_backdrop;     // Optional FR_BACKDROP override
    std::string env_smart_dark;   // Optional FR_SMART_DARK override
    std::string env_theme;        // Optional FR_THEME override
    int env_fps_limit = 0;        // Optional FR_FPS_LIMIT override
    bool env_force_xp_chrome = false;
    bool env_show_hud = false;
    bool env_modernize_fonts = false;
    bool env_resizable_dialogs = false;
    float env_ui_scale = 0.0f;   // > 0 sets FR_UI_SCALE
    float env_font_scale = 0.0f; // > 0 sets FR_FONT_SCALE
    std::string env_cpu_isa_redirect; // Optional FR_CPU_ISA_REDIRECT override (off|auto|emulate|spoof)
};

struct ActiveWindowTarget {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    std::wstring title;
    std::wstring exe_path;
};

// Enumerates visible top-level non-system windows (for Taskbar Flyout & on-the-fly hooking)
std::vector<ActiveWindowTarget> enumerate_hookable_windows();
bool get_foreground_window_target(ActiveWindowTarget& out);

// Applies a profile + persistence method ("proxy" | "patch" | "ifeo" | "watch") to make a live try permanent
bool make_app_permanent(const std::wstring& exe_path,
                        const std::string& method,
                        const std::wstring& runtime_dir,
                        const std::wstring& cli_path,
                        std::string& out_msg);

struct LaunchResult {
    bool ok = false;
    DWORD pid = 0;
    DWORD exit_code = 0;
    std::string message;
};

// Launches a Win32 PE32 or PE32+ app suspended, injects fr_runtimeXX.dll before entrypoint,
// and resumes execution. Automatically routes cross-bitness launches via fr_inject32/64.exe.
LaunchResult launch_and_inject(const LaunchOptions& opts);

// Direct same-bitness injection into an already-suspended process handle
bool inject_dll_into_process(HANDLE hProcess, const std::wstring& dll_path, std::string& err);

// Live hot-attach into an already-running legacy Win32 process (auto-routes cross-bitness x86/x64)
bool attach_to_running_process(DWORD pid, const std::wstring& runtime_dir, std::string& msg);
DWORD find_running_pid_by_name(const std::wstring& exe_name_or_path);

// Drop-in proxy DLL deployment (version.dll + fr_runtimeXX.dll + fastredirect.json)
bool deploy_proxy_wrapper(const std::wstring& exe_path, const std::wstring& runtime_dir, std::string& msg);
bool remove_proxy_wrapper(const std::wstring& exe_path, std::string& msg);

// Windows Image File Execution Options (IFEO) debugger registration (requires Admin)
bool ifeo_register(const std::wstring& exe_name, const std::wstring& launcher_exe_path, std::string& msg);
bool ifeo_unregister(const std::wstring& exe_name, std::string& msg);
std::vector<std::wstring> ifeo_list_registered();

} // namespace fr
