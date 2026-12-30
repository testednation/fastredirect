#pragma once

#include "fastredirect/common.h"
#include "fastredirect/cpu_isa_redirect.h"
#include "fastredirect/json.h"
#include <map>
#include <string>
#include <vector>

namespace fr {

enum class BackendPreference {
    Auto = 0,
    DCompD2D,   // Win8-11: DirectComposition + D2D1.1 + DirectWrite
    D2DWin7,    // Win7: D2D1.0 + DirectWrite + GDI_COMPATIBLE
    D3D9XP,     // WinXP+: Direct3D 9 + GetDC interop
    GdiOnly     // Styling/DPI only without GPU GDI replacement
};

enum class BackdropStyle {
    Auto = 0,
    None,
    Mica,
    MicaAlt,
    Acrylic,
    DarkSolid
};

enum class SmartDarkMode {
    Off = 0,
    ChromeOnly,
    SysColorOnly,
    SysColorAndShader
};

enum class DpiMode {
    VirtualDpiGpu = 0, // Recommended: Per-Monitor V2 swapchain + GPU scale + logical app coords
    PerMonitorV2Raw,   // Pass native DPI directly to app
    SystemDpi,
    Unaware
};

enum class ThemePack {
    Win11Dark = 0,
    MicaLight,
    MidnightOled,
    SolarizedDark,
    RetroAero,
    XpLunaDark
};

struct AppProfile {
    bool enabled = true;
    BackendPreference backend = BackendPreference::Auto;
    BackdropStyle backdrop = BackdropStyle::Mica;
    SmartDarkMode smart_dark = SmartDarkMode::SysColorAndShader;
    DpiMode dpi_mode = DpiMode::VirtualDpiGpu;
    ThemePack theme_pack = ThemePack::Win11Dark;

    bool dark_titlebar = true;
    bool rounded_corners = true;
    bool force_xp_chrome = false;
    bool gdi_translation = true;
    bool directwrite_text = true;
    bool modernize_fonts = false;
    bool resizable_dialogs = false;
    float ui_scale = 1.0f;     // Arbitrary whole-UI zoom multiplier (0.5 - 3.0)
    float font_scale = 1.0f;   // Font height multiplier (0.5 - 2.5)
    std::string layout_mode = "auto"; // "auto" (anchor/reflow) or "proportional"
    bool memdc_vector_replay = true;
    bool vsync = true;
    bool show_hud = false;
    bool auto_framework_presets = true;
    bool safe_mode_watchdog = true;
    int fps_limit = 0; // 0 = unlimited
    float smart_dark_strength = 0.85f;
    float smart_dark_threshold = 0.72f;
    bool mica_client_bleed = false;

    // Console renderer options
    std::string console_font = "Cascadia Mono";
    int console_font_size = 15;
    bool console_crt_shader = false;
    bool use_myterms_console = false;

    // CPU ISA Redirect (AVX/AVX2/FMA/BMI/F16C/SSE4 -> SSE software emulation on older CPUs)
    CpuIsaRedirectMode cpu_isa_redirect = CpuIsaRedirectMode::Auto;

    Json to_json() const;
    static AppProfile from_json(const Json& j);
};

struct GlobalConfig {
    AppProfile defaults;
    std::map<std::string, AppProfile> apps; // lowercase exe filename -> override
    std::vector<std::string> extra_exclusions;
    std::string dosbox_path;
    std::string otvdm_path;
    std::string ultraview2_path;
    std::string myterms_path;
    std::string dgvoodoo_path;
    LogLevel log_level = LogLevel::Info;
    bool allow_shift_bypass = true;

    // Live New-Program Watcher & Auto-Hooker settings
    bool watch_enabled = false;
    std::string watch_mode = "notify"; // "notify", "auto_attach", "rules_only"
    int watch_min_score = 60;
    std::vector<std::string> watch_always;
    std::vector<std::string> watch_ignore;

    static GlobalConfig load_for_current_process(const std::wstring& runtime_dir = L"");
    static std::wstring default_user_config_path();
    static bool load_from_file(const std::wstring& path, GlobalConfig& out);
    bool save_to_file(const std::wstring& path) const;

    AppProfile resolve_for_exe(const std::wstring& exe_path) const;

    Json to_json() const;
    static GlobalConfig from_json(const Json& j);
};

const char* to_string(BackendPreference b);
const char* to_string(BackdropStyle b);
const char* to_string(SmartDarkMode m);
const char* to_string(DpiMode d);
const char* to_string(ThemePack t);

BackendPreference parse_backend(const std::string& s);
BackdropStyle parse_backdrop(const std::string& s);
SmartDarkMode parse_smart_dark(const std::string& s);
DpiMode parse_dpi_mode(const std::string& s);
ThemePack parse_theme_pack(const std::string& s);

} // namespace fr
