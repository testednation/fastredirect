#include "fastredirect/config.h"

namespace fr {

const char* to_string(BackendPreference b) {
    switch (b) {
        case BackendPreference::Auto: return "auto";
        case BackendPreference::DCompD2D: return "dcomp";
        case BackendPreference::D2DWin7: return "d2d7";
        case BackendPreference::D3D9XP: return "d3d9";
        case BackendPreference::GdiOnly: return "gdi_only";
    }
    return "auto";
}

const char* to_string(BackdropStyle b) {
    switch (b) {
        case BackdropStyle::Auto: return "auto";
        case BackdropStyle::None: return "none";
        case BackdropStyle::Mica: return "mica";
        case BackdropStyle::MicaAlt: return "mica_alt";
        case BackdropStyle::Acrylic: return "acrylic";
        case BackdropStyle::DarkSolid: return "dark_solid";
    }
    return "mica";
}

const char* to_string(SmartDarkMode m) {
    switch (m) {
        case SmartDarkMode::Off: return "off";
        case SmartDarkMode::ChromeOnly: return "chrome_only";
        case SmartDarkMode::SysColorOnly: return "syscolor_only";
        case SmartDarkMode::SysColorAndShader: return "syscolor_and_shader";
    }
    return "syscolor_and_shader";
}

const char* to_string(DpiMode d) {
    switch (d) {
        case DpiMode::VirtualDpiGpu: return "virtual_dpi_gpu";
        case DpiMode::PerMonitorV2Raw: return "per_monitor_v2";
        case DpiMode::SystemDpi: return "system";
        case DpiMode::Unaware: return "unaware";
    }
    return "virtual_dpi_gpu";
}

const char* to_string(ThemePack t) {
    switch (t) {
        case ThemePack::Win11Dark: return "win11_dark";
        case ThemePack::MicaLight: return "mica_light";
        case ThemePack::MidnightOled: return "midnight_oled";
        case ThemePack::SolarizedDark: return "solarized_dark";
        case ThemePack::RetroAero: return "retro_aero";
        case ThemePack::XpLunaDark: return "xp_luna_dark";
    }
    return "win11_dark";
}

BackendPreference parse_backend(const std::string& s) {
    auto v = to_lower_a(s);
    if (v == "dcomp" || v == "dcomp_d2d" || v == "d2d11") return BackendPreference::DCompD2D;
    if (v == "d2d7" || v == "d2d" || v == "win7") return BackendPreference::D2DWin7;
    if (v == "d3d9" || v == "xp") return BackendPreference::D3D9XP;
    if (v == "gdi_only" || v == "none") return BackendPreference::GdiOnly;
    return BackendPreference::Auto;
}

BackdropStyle parse_backdrop(const std::string& s) {
    auto v = to_lower_a(s);
    if (v == "none") return BackdropStyle::None;
    if (v == "mica") return BackdropStyle::Mica;
    if (v == "mica_alt" || v == "tabbed") return BackdropStyle::MicaAlt;
    if (v == "acrylic") return BackdropStyle::Acrylic;
    if (v == "dark_solid" || v == "solid") return BackdropStyle::DarkSolid;
    return BackdropStyle::Auto;
}

SmartDarkMode parse_smart_dark(const std::string& s) {
    auto v = to_lower_a(s);
    if (v == "off") return SmartDarkMode::Off;
    if (v == "chrome_only") return SmartDarkMode::ChromeOnly;
    if (v == "syscolor_only") return SmartDarkMode::SysColorOnly;
    if (v == "syscolor_and_shader" || v == "full") return SmartDarkMode::SysColorAndShader;
    return SmartDarkMode::SysColorAndShader;
}

DpiMode parse_dpi_mode(const std::string& s) {
    auto v = to_lower_a(s);
    if (v == "per_monitor_v2" || v == "raw") return DpiMode::PerMonitorV2Raw;
    if (v == "system") return DpiMode::SystemDpi;
    if (v == "unaware") return DpiMode::Unaware;
    return DpiMode::VirtualDpiGpu;
}

ThemePack parse_theme_pack(const std::string& s) {
    auto v = to_lower_a(s);
    if (v == "mica_light" || v == "light") return ThemePack::MicaLight;
    if (v == "midnight_oled" || v == "oled") return ThemePack::MidnightOled;
    if (v == "solarized_dark" || v == "solarized") return ThemePack::SolarizedDark;
    if (v == "retro_aero" || v == "aero") return ThemePack::RetroAero;
    if (v == "xp_luna_dark" || v == "luna") return ThemePack::XpLunaDark;
    return ThemePack::Win11Dark;
}

namespace {

Json profile_to_json(const AppProfile& p) {
    Json j = Json::object();
    j["enabled"] = p.enabled;
    j["backend"] = to_string(p.backend);
    j["backdrop"] = to_string(p.backdrop);
    j["smart_dark"] = to_string(p.smart_dark);
    j["dpi_mode"] = to_string(p.dpi_mode);
    j["theme_pack"] = to_string(p.theme_pack);
    j["dark_titlebar"] = p.dark_titlebar;
    j["rounded_corners"] = p.rounded_corners;
    j["force_xp_chrome"] = p.force_xp_chrome;
    j["gdi_translation"] = p.gdi_translation;
    j["directwrite_text"] = p.directwrite_text;
    j["modernize_fonts"] = p.modernize_fonts;
    j["resizable_dialogs"] = p.resizable_dialogs;
    j["ui_scale"] = static_cast<double>(p.ui_scale);
    j["font_scale"] = static_cast<double>(p.font_scale);
    j["layout_mode"] = p.layout_mode;
    j["memdc_vector_replay"] = p.memdc_vector_replay;
    j["vsync"] = p.vsync;
    j["show_hud"] = p.show_hud;
    j["auto_framework_presets"] = p.auto_framework_presets;
    j["safe_mode_watchdog"] = p.safe_mode_watchdog;
    j["fps_limit"] = p.fps_limit;
    j["smart_dark_strength"] = static_cast<double>(p.smart_dark_strength);
    j["smart_dark_threshold"] = static_cast<double>(p.smart_dark_threshold);
    j["mica_client_bleed"] = p.mica_client_bleed;
    j["console_font"] = p.console_font;
    j["console_font_size"] = p.console_font_size;
    j["console_crt_shader"] = p.console_crt_shader;
    j["use_myterms_console"] = p.use_myterms_console;
    j["cpu_isa_redirect"] = to_string(p.cpu_isa_redirect);
    return j;
}

void apply_profile_json(const Json& j, AppProfile& p) {
    if (!j.is_object()) return;
    if (j.has("enabled")) p.enabled = j.get("enabled").as_bool(p.enabled);
    if (j.has("backend")) p.backend = parse_backend(j.get("backend").as_string("auto"));
    if (j.has("backdrop")) p.backdrop = parse_backdrop(j.get("backdrop").as_string("mica"));
    if (j.has("smart_dark")) p.smart_dark = parse_smart_dark(j.get("smart_dark").as_string("syscolor_and_shader"));
    if (j.has("dpi_mode")) p.dpi_mode = parse_dpi_mode(j.get("dpi_mode").as_string("virtual_dpi_gpu"));
    if (j.has("theme_pack")) p.theme_pack = parse_theme_pack(j.get("theme_pack").as_string("win11_dark"));
    if (j.has("dark_titlebar")) p.dark_titlebar = j.get("dark_titlebar").as_bool(p.dark_titlebar);
    if (j.has("rounded_corners")) p.rounded_corners = j.get("rounded_corners").as_bool(p.rounded_corners);
    if (j.has("force_xp_chrome")) p.force_xp_chrome = j.get("force_xp_chrome").as_bool(p.force_xp_chrome);
    if (j.has("gdi_translation")) p.gdi_translation = j.get("gdi_translation").as_bool(p.gdi_translation);
    if (j.has("directwrite_text")) p.directwrite_text = j.get("directwrite_text").as_bool(p.directwrite_text);
    if (j.has("modernize_fonts")) p.modernize_fonts = j.get("modernize_fonts").as_bool(p.modernize_fonts);
    if (j.has("resizable_dialogs")) p.resizable_dialogs = j.get("resizable_dialogs").as_bool(p.resizable_dialogs);
    if (j.has("ui_scale")) p.ui_scale = static_cast<float>(j.get("ui_scale").as_double(p.ui_scale));
    if (j.has("font_scale")) p.font_scale = static_cast<float>(j.get("font_scale").as_double(p.font_scale));
    if (j.has("layout_mode")) p.layout_mode = j.get("layout_mode").as_string(p.layout_mode);
    if (j.has("memdc_vector_replay")) p.memdc_vector_replay = j.get("memdc_vector_replay").as_bool(p.memdc_vector_replay);
    if (j.has("vsync")) p.vsync = j.get("vsync").as_bool(p.vsync);
    if (j.has("show_hud")) p.show_hud = j.get("show_hud").as_bool(p.show_hud);
    if (j.has("auto_framework_presets")) p.auto_framework_presets = j.get("auto_framework_presets").as_bool(p.auto_framework_presets);
    if (j.has("safe_mode_watchdog")) p.safe_mode_watchdog = j.get("safe_mode_watchdog").as_bool(p.safe_mode_watchdog);
    if (j.has("fps_limit")) p.fps_limit = j.get("fps_limit").as_int(p.fps_limit);
    if (j.has("smart_dark_strength")) p.smart_dark_strength = static_cast<float>(j.get("smart_dark_strength").as_double(p.smart_dark_strength));
    if (j.has("smart_dark_threshold")) p.smart_dark_threshold = static_cast<float>(j.get("smart_dark_threshold").as_double(p.smart_dark_threshold));
    if (j.has("mica_client_bleed")) p.mica_client_bleed = j.get("mica_client_bleed").as_bool(p.mica_client_bleed);
    if (j.has("console_font")) p.console_font = j.get("console_font").as_string(p.console_font);
    if (j.has("console_font_size")) p.console_font_size = j.get("console_font_size").as_int(p.console_font_size);
    if (j.has("console_crt_shader")) p.console_crt_shader = j.get("console_crt_shader").as_bool(p.console_crt_shader);
    if (j.has("use_myterms_console")) p.use_myterms_console = j.get("use_myterms_console").as_bool(p.use_myterms_console);
    if (j.has("cpu_isa_redirect")) p.cpu_isa_redirect = parse_cpu_isa_redirect(j.get("cpu_isa_redirect").as_string("auto"));
}

void apply_env_overrides(AppProfile& p) {
    char buf[128] = {};
    if (GetEnvironmentVariableA("FR_BACKEND", buf, sizeof(buf)) > 0) {
        p.backend = parse_backend(buf);
    }
    if (GetEnvironmentVariableA("FR_BACKDROP", buf, sizeof(buf)) > 0) {
        p.backdrop = parse_backdrop(buf);
    }
    if (GetEnvironmentVariableA("FR_SMART_DARK", buf, sizeof(buf)) > 0) {
        p.smart_dark = parse_smart_dark(buf);
    }
    if (GetEnvironmentVariableA("FR_DPI_MODE", buf, sizeof(buf)) > 0) {
        p.dpi_mode = parse_dpi_mode(buf);
    }
    if (GetEnvironmentVariableA("FR_THEME", buf, sizeof(buf)) > 0) {
        p.theme_pack = parse_theme_pack(buf);
    }
    if (GetEnvironmentVariableA("FR_FPS_LIMIT", buf, sizeof(buf)) > 0) {
        p.fps_limit = std::atoi(buf);
    }
    if (GetEnvironmentVariableA("FR_FORCE_XP_CHROME", buf, sizeof(buf)) > 0) {
        p.force_xp_chrome = (std::string(buf) == "1" || to_lower_a(buf) == "true");
    }
    if (GetEnvironmentVariableA("FR_GDI_TRANSLATION", buf, sizeof(buf)) > 0) {
        p.gdi_translation = !(std::string(buf) == "0" || to_lower_a(buf) == "false");
    }
    if (GetEnvironmentVariableA("FR_HUD", buf, sizeof(buf)) > 0) {
        p.show_hud = (std::string(buf) == "1" || to_lower_a(buf) == "true");
    }
    if (GetEnvironmentVariableA("FR_MODERNIZE_FONTS", buf, sizeof(buf)) > 0) {
        p.modernize_fonts = (std::string(buf) == "1" || to_lower_a(buf) == "true");
    }
    if (GetEnvironmentVariableA("FR_RESIZABLE_DIALOGS", buf, sizeof(buf)) > 0) {
        p.resizable_dialogs = (std::string(buf) == "1" || to_lower_a(buf) == "true");
    }
    if (GetEnvironmentVariableA("FR_UI_SCALE", buf, sizeof(buf)) > 0) {
        float v = static_cast<float>(std::atof(buf));
        if (v >= 0.5f && v <= 3.0f) p.ui_scale = v;
    }
    if (GetEnvironmentVariableA("FR_FONT_SCALE", buf, sizeof(buf)) > 0) {
        float v = static_cast<float>(std::atof(buf));
        if (v >= 0.5f && v <= 2.5f) p.font_scale = v;
    }
    if (GetEnvironmentVariableA("FR_LAYOUT_MODE", buf, sizeof(buf)) > 0) {
        p.layout_mode = to_lower_a(buf);
    }
    if (GetEnvironmentVariableA("FR_CPU_ISA_REDIRECT", buf, sizeof(buf)) > 0) {
        p.cpu_isa_redirect = parse_cpu_isa_redirect(buf);
    } else if (GetEnvironmentVariableA("FR_AVX_REDIRECT", buf, sizeof(buf)) > 0) {
        p.cpu_isa_redirect = parse_cpu_isa_redirect(buf);
    }
}

} // namespace

Json AppProfile::to_json() const {
    return profile_to_json(*this);
}

AppProfile AppProfile::from_json(const Json& j) {
    AppProfile p;
    apply_profile_json(j, p);
    return p;
}

std::wstring GlobalConfig::default_user_config_path() {
    wchar_t appdata[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", appdata, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 32) {
        std::wstring dir = std::wstring(appdata, n) + L"\\FastRedirect";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\fastredirect.json";
    }
    return get_module_dir_w() + L"\\fastredirect.json";
}

Json GlobalConfig::to_json() const {
    Json root = Json::object();
    root["version"] = 2;
    root["allow_shift_bypass"] = allow_shift_bypass;
    root["log_level"] = static_cast<int>(log_level);
    root["dosbox_path"] = dosbox_path;
    root["otvdm_path"] = otvdm_path;
    root["ultraview2_path"] = ultraview2_path;
    root["myterms_path"] = myterms_path;
    root["dgvoodoo_path"] = dgvoodoo_path;
    root["watch_enabled"] = watch_enabled;
    root["watch_mode"] = watch_mode;
    root["watch_min_score"] = watch_min_score;

    Json wa = Json::array();
    for (const auto& e : watch_always) wa.push_back(e);
    root["watch_always"] = std::move(wa);

    Json wi = Json::array();
    for (const auto& e : watch_ignore) wi.push_back(e);
    root["watch_ignore"] = std::move(wi);

    Json excl = Json::array();
    for (const auto& e : extra_exclusions) excl.push_back(e);
    root["extra_exclusions"] = std::move(excl);

    root["defaults"] = profile_to_json(defaults);

    Json app_map = Json::object();
    for (const auto& kv : apps) {
        app_map[kv.first] = profile_to_json(kv.second);
    }
    root["apps"] = std::move(app_map);
    return root;
}

GlobalConfig GlobalConfig::from_json(const Json& j) {
    GlobalConfig cfg;
    if (!j.is_object()) return cfg;
    if (j.has("allow_shift_bypass")) cfg.allow_shift_bypass = j.get("allow_shift_bypass").as_bool(true);
    if (j.has("log_level")) cfg.log_level = static_cast<LogLevel>(j.get("log_level").as_int(1));
    if (j.has("dosbox_path")) cfg.dosbox_path = j.get("dosbox_path").as_string("");
    if (j.has("otvdm_path")) cfg.otvdm_path = j.get("otvdm_path").as_string("");
    if (j.has("ultraview2_path")) cfg.ultraview2_path = j.get("ultraview2_path").as_string("");
    if (j.has("myterms_path")) cfg.myterms_path = j.get("myterms_path").as_string("");
    if (j.has("dgvoodoo_path")) cfg.dgvoodoo_path = j.get("dgvoodoo_path").as_string("");
    if (j.has("watch_enabled")) cfg.watch_enabled = j.get("watch_enabled").as_bool(false);
    if (j.has("watch_mode")) cfg.watch_mode = j.get("watch_mode").as_string("notify");
    if (j.has("watch_min_score")) cfg.watch_min_score = j.get("watch_min_score").as_int(60);
    if (j.has("watch_always") && j.get("watch_always").is_array()) {
        for (const auto& item : j.get("watch_always").as_array()) {
            if (item.is_string()) cfg.watch_always.push_back(to_lower_a(item.as_string()));
        }
    }
    if (j.has("watch_ignore") && j.get("watch_ignore").is_array()) {
        for (const auto& item : j.get("watch_ignore").as_array()) {
            if (item.is_string()) cfg.watch_ignore.push_back(to_lower_a(item.as_string()));
        }
    }
    if (j.has("extra_exclusions") && j.get("extra_exclusions").is_array()) {
        for (const auto& item : j.get("extra_exclusions").as_array()) {
            if (item.is_string()) cfg.extra_exclusions.push_back(to_lower_a(item.as_string()));
        }
    }
    if (j.has("defaults")) {
        apply_profile_json(j.get("defaults"), cfg.defaults);
    }
    if (j.has("apps") && j.get("apps").is_object()) {
        for (const auto& kv : j.get("apps").as_object()) {
            AppProfile prof = cfg.defaults;
            apply_profile_json(kv.second, prof);
            cfg.apps[to_lower_a(kv.first)] = prof;
        }
    }
    return cfg;
}

bool GlobalConfig::load_from_file(const std::wstring& path, GlobalConfig& out) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path, bytes)) return false;
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    Json j;
    std::string err;
    if (!Json::parse(text, j, &err)) {
        log_msg(LogLevel::Warn, "config", "JSON parse error in %s: %s",
                wide_to_utf8(path).c_str(), err.c_str());
        return false;
    }
    out = from_json(j);
    return true;
}

bool GlobalConfig::save_to_file(const std::wstring& path) const {
    std::string text = to_json().dump(2) + "\n";
    return write_file_bytes(path, text.data(), text.size());
}

GlobalConfig GlobalConfig::load_for_current_process(const std::wstring& runtime_dir) {
    GlobalConfig cfg;
    // Search order:
    // 1. Explicit FR_CONFIG_PATH env var
    // 2. Local fastredirect.json beside target EXE (when target EXE is outside runtime_dir)
    // 3. Per-user %LOCALAPPDATA%\FastRedirect\fastredirect.json (written by Live Tweaker & profile import)
    // 4. Global fastredirect.json beside fr_runtimeXX.dll / CLI / GUI
    wchar_t env_cfg[MAX_PATH * 4] = {};
    if (GetEnvironmentVariableW(L"FR_CONFIG_PATH", env_cfg, static_cast<DWORD>(sizeof(env_cfg) / sizeof(wchar_t))) > 0) {
        if (load_from_file(env_cfg, cfg)) return cfg;
    }

    std::wstring exe_dir = get_directory_w(get_exe_path_w());
    bool same_as_runtime = !runtime_dir.empty() && to_lower_w(exe_dir) == to_lower_w(runtime_dir);
    if (!same_as_runtime) {
        if (load_from_file(exe_dir + L"\\fastredirect.json", cfg)) return cfg;
    }

    wchar_t appdata[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", appdata, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 32) {
        std::wstring user_cfg = std::wstring(appdata, n) + L"\\FastRedirect\\fastredirect.json";
        if (file_exists_w(user_cfg) && load_from_file(user_cfg, cfg)) return cfg;
    }

    if (!runtime_dir.empty()) {
        if (load_from_file(runtime_dir + L"\\fastredirect.json", cfg)) return cfg;
    } else {
        if (load_from_file(exe_dir + L"\\fastredirect.json", cfg)) return cfg;
    }

    return cfg;
}

AppProfile GlobalConfig::resolve_for_exe(const std::wstring& exe_path) const {
    std::string name = to_lower_a(wide_to_utf8(get_filename_w(exe_path)));
    AppProfile prof = defaults;
    auto it = apps.find(name);
    if (it != apps.end()) {
        prof = it->second;
    }
    apply_env_overrides(prof);
    return prof;
}

} // namespace fr
