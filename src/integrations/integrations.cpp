#include "fastredirect/integrations.h"
#include "fastredirect/pe_inspector.h"
#include "fastredirect/json.h"
#include <algorithm>

namespace fr {

namespace {

bool dir_exists_w(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring first_existing_file(const std::vector<std::wstring>& candidates) {
    for (const auto& c : candidates) {
        if (!c.empty() && file_exists_w(c)) return c;
    }
    return L"";
}

std::wstring first_existing_dir(const std::vector<std::wstring>& candidates) {
    for (const auto& c : candidates) {
        if (!c.empty() && dir_exists_w(c)) return c;
    }
    return L"";
}

std::string url_encode_simple(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[(c >> 4) & 0xF]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

} // namespace

std::wstring Integrations::find_ultraview2_dir(const GlobalConfig& cfg, const std::wstring& runtime_dir) {
    std::vector<std::wstring> cands;
    if (!cfg.ultraview2_path.empty()) cands.push_back(utf8_to_wide(cfg.ultraview2_path));
    cands.push_back(L"C:\\Program Files\\UltraView2");
    cands.push_back(L"C:\\Program Files (x86)\\UltraView2");
    cands.push_back(runtime_dir + L"\\ultraview2");
    cands.push_back(runtime_dir + L"\\third_party\\ultraview2");
    cands.push_back(get_directory_w(runtime_dir) + L"\\third_party\\ultraview2");
    return first_existing_dir(cands);
}

std::wstring Integrations::find_myterms_exe(const GlobalConfig& cfg, const std::wstring& runtime_dir) {
    std::vector<std::wstring> cands;
    if (!cfg.myterms_path.empty()) cands.push_back(utf8_to_wide(cfg.myterms_path));
    cands.push_back(L"C:\\Program Files\\MyTerms\\MyTerms.exe");
    cands.push_back(L"C:\\Program Files (x86)\\MyTerms\\MyTerms.exe");
    wchar_t userprof[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"USERPROFILE", userprof, MAX_PATH) > 0) {
        std::wstring up(userprof);
        cands.push_back(up + L"\\Documents\\MyTerms\\build\\MyTerms.exe");
        cands.push_back(up + L"\\Documents\\MyTerms\\dist\\MyTerms.exe");
        cands.push_back(up + L"\\Documents\\MyTerms\\MyTerms.exe");
    }
    cands.push_back(runtime_dir + L"\\MyTerms.exe");
    return first_existing_file(cands);
}

std::vector<CompanionInfo> Integrations::detect_companions(const GlobalConfig& cfg,
                                                           const std::wstring& runtime_dir) {
    std::vector<CompanionInfo> out;
    wchar_t userprof[MAX_PATH] = {};
    std::wstring up;
    if (GetEnvironmentVariableW(L"USERPROFILE", userprof, MAX_PATH) > 0) up = userprof;

    // 1. UltraView2
    {
        CompanionInfo c;
        c.id = "ultraview2";
        c.name = "UltraView2";
        c.path = find_ultraview2_dir(cfg, runtime_dir);
        c.available = !c.path.empty();
        if (c.available) {
            bool has_core = file_exists_w(c.path + L"\\WebCore.dll") ||
                            file_exists_w(c.path + L"\\libcef.dll") ||
                            file_exists_w(c.path + L"\\UltraViewRuntime.exe");
            c.detail = has_core ? "Full Chromium/CEF Runtime + Loader ready"
                                : "Bundled UltraView2 Loader/Shell bridge ready";
        } else {
            c.detail = "Not found";
        }
        out.push_back(std::move(c));
    }

    // 2. VoidTools Everything SDK
    {
        CompanionInfo c;
        c.id = "everything";
        c.name = "Everything SDK";
        std::wstring dll_path;
        bool live = UltraFindEngine::is_everything_available(&dll_path);
        c.live_running = live;
        if (!dll_path.empty()) {
            c.path = dll_path;
            c.available = true;
        } else {
            const wchar_t* dn = (sizeof(void*) == 8) ? L"Everything64.dll" : L"Everything32.dll";
            c.path = first_existing_file({
                runtime_dir + L"\\" + dn,
                runtime_dir + L"\\third_party\\everything\\" + dn,
                get_directory_w(runtime_dir) + L"\\third_party\\everything\\" + dn,
                L"C:\\Program Files\\Everything\\" + std::wstring(dn)
            });
            c.available = !c.path.empty();
        }
        c.detail = live ? "Live Everything DB connected (<50ms scan)"
                        : (c.available ? "SDK DLL bundled (start Everything service for instant IPC)" : "Not found");
        out.push_back(std::move(c));
    }

    // 3. MyTerms
    {
        CompanionInfo c;
        c.id = "myterms";
        c.name = "MyTerms";
        c.path = find_myterms_exe(cfg, runtime_dir);
        c.available = !c.path.empty();
        c.detail = c.available ? "Native XP-to-Win11 GPU terminal ready" : "Not installed";
        out.push_back(std::move(c));
    }

    // 4. StarLauncher
    {
        CompanionInfo c;
        c.id = "starlauncher";
        c.name = "StarLauncher";
        std::vector<std::wstring> cands = {L"C:\\Program Files\\StarLauncher"};
        if (!up.empty()) cands.push_back(up + L"\\Documents\\StarLauncher");
        c.path = first_existing_dir(cands);
        c.available = !c.path.empty();
        c.detail = c.available ? "Catalog export target detected" : "Not installed (JSON export still available)";
        out.push_back(std::move(c));
    }

    // 5. StarDesktop
    {
        CompanionInfo c;
        c.id = "stardesktop";
        c.name = "StarDesktop";
        std::vector<std::wstring> cands = {L"C:\\Program Files\\StarDesktop\\StarDesktop.exe"};
        if (!up.empty()) cands.push_back(up + L"\\Documents\\StarDesktop\\StarDesktop.exe");
        c.path = first_existing_file(cands);
        c.available = !c.path.empty();
        c.detail = c.available ? "Modern desktop shell detected" : "Not installed";
        out.push_back(std::move(c));
    }

    // 6. DOSBox-X / DOSBox
    {
        CompanionInfo c;
        c.id = "dosbox";
        c.name = "DOSBox-X";
        std::vector<std::wstring> cands;
        if (!cfg.dosbox_path.empty()) cands.push_back(utf8_to_wide(cfg.dosbox_path));
        cands.push_back(L"C:\\DOSBox-X\\dosbox-x.exe");
        cands.push_back(L"C:\\Program Files\\DOSBox-X\\dosbox-x.exe");
        cands.push_back(L"C:\\Program Files (x86)\\DOSBox-0.74-3\\DOSBox.exe");
        c.path = first_existing_file(cands);
        c.available = !c.path.empty();
        c.detail = c.available ? "16-bit DOS delegator ready" : "Optional (install DOSBox-X for 16-bit DOS)";
        out.push_back(std::move(c));
    }

    // 7. otvdm / WineVDM
    {
        CompanionInfo c;
        c.id = "otvdm";
        c.name = "otvdm (Win16)";
        std::vector<std::wstring> cands;
        if (!cfg.otvdm_path.empty()) cands.push_back(utf8_to_wide(cfg.otvdm_path));
        cands.push_back(L"C:\\otvdm\\otvdmw.exe");
        cands.push_back(L"C:\\otvdm\\otvdm.exe");
        cands.push_back(L"C:\\Program Files\\otvdm\\otvdmw.exe");
        cands.push_back(L"C:\\Program Files\\otvdm\\otvdm.exe");
        cands.push_back(L"C:\\Program Files\\StarInstaller\\WineVDM\\otvdmw.exe");
        cands.push_back(L"C:\\Program Files\\StarInstaller\\WineVDM\\otvdm.exe");
        cands.push_back(L"C:\\Program Files (x86)\\StarInstaller\\WineVDM\\otvdmw.exe");
        cands.push_back(L"C:\\Program Files (x86)\\StarInstaller\\WineVDM\\otvdm.exe");
        c.path = first_existing_file(cands);
        c.available = !c.path.empty();
        c.detail = c.available ? "16-bit Win16 delegator ready" : "Optional (install otvdm for Win16 NE apps)";
        out.push_back(std::move(c));
    }

    // 8. dgVoodoo2
    {
        CompanionInfo c;
        c.id = "dgvoodoo2";
        c.name = "dgVoodoo2";
        std::vector<std::wstring> cands;
        if (!cfg.dgvoodoo_path.empty()) cands.push_back(utf8_to_wide(cfg.dgvoodoo_path));
        cands.push_back(L"C:\\dgVoodoo2");
        cands.push_back(L"C:\\Program Files\\dgVoodoo2");
        cands.push_back(L"C:\\Program Files\\StarInstaller\\XPGameFixes\\dgVoodoo2");
        cands.push_back(L"C:\\Program Files (x86)\\StarInstaller\\XPGameFixes\\dgVoodoo2");
        c.path = first_existing_dir(cands);
        c.available = !c.path.empty();
        c.detail = c.available ? "DirectDraw/D3D8 GPU wrapper available" : "Optional (for legacy DirectDraw/D3D8 titles)";
        out.push_back(std::move(c));
    }

    return out;
}

bool Integrations::deploy_ultraview2_bridge(const std::wstring& target_exe,
                                            const std::wstring& runtime_dir,
                                            const GlobalConfig& cfg,
                                            std::string& out_msg) {
    auto info = inspect_binary(target_exe);
    if (!info.valid || (info.bits != 32 && info.bits != 64)) {
        out_msg = "Target is not a valid 32-bit or 64-bit Win32 executable.";
        return false;
    }

    std::wstring uv_dir = find_ultraview2_dir(cfg, runtime_dir);
    if (uv_dir.empty()) {
        out_msg = "UltraView2 directory not found (configure ultraview2_path or install C:\\Program Files\\UltraView2).";
        return false;
    }

    std::wstring app_dir = get_directory_w(target_exe);
    int copied = 0;

    auto copy_with_bak = [&](const std::wstring& src, const std::wstring& dst_name) {
        if (!file_exists_w(src)) return;
        std::wstring dst = app_dir + L"\\" + dst_name;
        if (file_exists_w(dst) && !file_exists_w(dst + L".frbak")) {
            CopyFileW(dst.c_str(), (dst + L".frbak").c_str(), TRUE);
        }
        if (CopyFileW(src.c_str(), dst.c_str(), FALSE)) {
            ++copied;
        }
    };

    auto first_matching_bits_file = [&](const std::vector<std::wstring>& candidates) -> std::wstring {
        for (const auto& cand : candidates) {
            if (cand.empty() || !file_exists_w(cand)) continue;
            auto dll_info = inspect_binary(cand);
            if (dll_info.valid && dll_info.bits == info.bits) {
                return cand;
            }
        }
        return L"";
    };

    if (info.bits == 64) {
        copy_with_bak(first_matching_bits_file({
            uv_dir + L"\\x64\\WebView2Loader.dll",
            uv_dir + L"\\WebView2Loader.dll",
            runtime_dir + L"\\ultraview2\\x64\\WebView2Loader.dll"
        }), L"WebView2Loader.dll");
        copy_with_bak(first_matching_bits_file({
            uv_dir + L"\\x64\\UltraViewShell.dll",
            uv_dir + L"\\UltraViewShell.dll",
            runtime_dir + L"\\ultraview2\\x64\\UltraViewShell.dll"
        }), L"UltraViewShell.dll");
    } else {
        copy_with_bak(first_matching_bits_file({
            uv_dir + L"\\x86\\WebView2Loader.dll",
            uv_dir + L"\\WebView2Loader.dll",
            runtime_dir + L"\\ultraview2\\x86\\WebView2Loader.dll"
        }), L"WebView2Loader.dll");
        copy_with_bak(first_matching_bits_file({
            uv_dir + L"\\x86\\UltraViewShell.dll",
            uv_dir + L"\\UltraViewShell.dll",
            runtime_dir + L"\\ultraview2\\x86\\UltraViewShell.dll"
        }), L"UltraViewShell.dll");
    }

    if (copied == 0) {
        out_msg = "No bitness-matched UltraView2 bridge DLLs were found in " + wide_to_utf8(uv_dir);
        return false;
    }

    out_msg = "Deployed " + std::to_string(copied) + " UltraView2 (" + std::to_string(info.bits) +
              "-bit) bridge DLL(s) beside " + wide_to_utf8(get_filename_w(target_exe)) +
              " from " + wide_to_utf8(uv_dir);
    return true;
}

bool Integrations::launch_in_myterms(const std::wstring& target_exe,
                                     const std::wstring& args,
                                     const GlobalConfig& cfg,
                                     const std::wstring& runtime_dir,
                                     std::string& out_msg) {
    std::wstring mt = find_myterms_exe(cfg, runtime_dir);
    if (mt.empty()) {
        out_msg = "MyTerms executable not found.";
        return false;
    }

    std::wstring cmd = L"\"" + mt + L"\" -e \"" + target_exe + L"\"";
    if (!args.empty()) cmd += L" " + args;

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> mut(cmd.begin(), cmd.end());
    mut.push_back(L'\0');

    std::wstring work_dir = get_directory_w(target_exe);
    if (!CreateProcessW(mt.c_str(), mut.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        work_dir.empty() ? nullptr : work_dir.c_str(), &si, &pi)) {
        out_msg = "CreateProcessW failed for MyTerms (err=" + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    out_msg = "Launched " + wide_to_utf8(get_filename_w(target_exe)) + " inside MyTerms (" + wide_to_utf8(mt) + ")";
    return true;
}

bool Integrations::export_launcher_catalog(const std::vector<UltraFindEntry>& entries,
                                           const std::wstring& cli_path,
                                           const std::wstring& out_json_path,
                                           std::string& out_msg) {
    Json root = Json::object();
    root["version"] = 2;
    root["generator"] = std::string("FastRedirect v") + FR_VERSION_STRING;
    root["count"] = static_cast<int>(entries.size());
    Json arr = Json::array();

    std::string cli_u8 = wide_to_utf8(cli_path);
    for (const auto& e : entries) {
        std::string p8 = wide_to_utf8(e.info.path);
        std::string name8 = wide_to_utf8(get_filename_w(e.info.path));
        Json item = Json::object();
        item["name"] = name8;
        item["path"] = p8;
        item["bits"] = e.info.bits;
        item["kind"] = to_string(e.info.kind);
        item["framework"] = to_string(e.info.framework);
        item["legacy_score"] = e.info.legacy_score;
        item["file_size"] = static_cast<int64_t>(e.file_size);
        item["patched"] = e.info.is_already_patched;
        item["wrapped"] = e.info.has_proxy_deployed;
        item["launch_cmd"] = "\"" + cli_u8 + "\" launch \"" + p8 + "\"";
        item["uri"] = "fastredirect://launch?path=" + url_encode_simple(p8);
        arr.push_back(std::move(item));
    }
    root["apps"] = std::move(arr);

    std::string text = root.dump(2);
    if (!write_file_bytes(out_json_path, text.data(), text.size())) {
        out_msg = "Failed to write catalog JSON to " + wide_to_utf8(out_json_path);
        return false;
    }
    out_msg = "Exported " + std::to_string(entries.size()) + " apps to " + wide_to_utf8(out_json_path);
    return true;
}

bool Integrations::export_app_profile(const std::string& exe_name,
                                      const AppProfile& profile,
                                      const std::wstring& out_path,
                                      std::string& out_msg) {
    Json root = Json::object();
    root["format"] = "fastredirect.profile.v2";
    root["exe"] = to_lower_a(exe_name);
    root["profile"] = profile.to_json();
    std::string text = root.dump(2);
    if (!write_file_bytes(out_path, text.data(), text.size())) {
        out_msg = "Failed to export profile to " + wide_to_utf8(out_path);
        return false;
    }
    out_msg = "Exported profile for " + exe_name + " to " + wide_to_utf8(out_path);
    return true;
}

bool Integrations::import_app_profile(const std::wstring& in_path,
                                      std::string& out_exe_name,
                                      AppProfile& out_profile,
                                      std::string& out_msg) {
    std::vector<uint8_t> data;
    if (!read_file_bytes(in_path, data) || data.empty()) {
        out_msg = "Could not read profile file: " + wide_to_utf8(in_path);
        return false;
    }
    Json root;
    std::string err;
    if (!Json::parse(std::string(reinterpret_cast<const char*>(data.data()), data.size()), root, &err)) {
        out_msg = "Invalid JSON in profile file: " + err;
        return false;
    }
    if (!root.is_object() || !root.has("profile")) {
        out_msg = "Missing 'profile' object in .frprofile.json";
        return false;
    }
    out_exe_name = to_lower_a(root["exe"].as_string(""));
    if (out_exe_name.empty()) {
        out_msg = "Missing 'exe' name in .frprofile.json";
        return false;
    }
    out_profile = AppProfile::from_json(root["profile"]);
    out_msg = "Imported profile for " + out_exe_name;
    return true;
}

const std::vector<CommunityPreset>& Integrations::community_presets() {
    static std::vector<CommunityPreset> presets = []() {
        std::vector<CommunityPreset> v;
        {
            CommunityPreset p;
            p.id = "winamp";
            p.name = "Winamp Classic (OLED Dark + Virtual-DPI)";
            p.exe_pattern = "winamp.exe";
            p.description = "Crisp GPU scaling & Midnight OLED dark chrome for classic Winamp skins";
            p.profile.theme_pack = ThemePack::MidnightOled;
            p.profile.smart_dark = SmartDarkMode::ChromeOnly;
            p.profile.dpi_mode = DpiMode::VirtualDpiGpu;
            p.profile.memdc_vector_replay = true;
            v.push_back(std::move(p));
        }
        {
            CommunityPreset p;
            p.id = "irfanview";
            p.name = "IrfanView (Win11 Dark + Smart-Dark Chrome)";
            p.exe_pattern = "i_view32.exe";
            p.description = "Dark Win11 chrome without inverting loaded photos (SysColorOnly)";
            p.profile.theme_pack = ThemePack::Win11Dark;
            p.profile.smart_dark = SmartDarkMode::SysColorOnly;
            p.profile.dpi_mode = DpiMode::VirtualDpiGpu;
            p.profile.backdrop = BackdropStyle::Mica;
            v.push_back(std::move(p));
        }
        {
            CommunityPreset p;
            p.id = "totalcmd";
            p.name = "Total Commander (DirectWrite + Solarized Dark)";
            p.exe_pattern = "totalcmd.exe";
            p.description = "ClearType DirectWrite file lists + Solarized Dark theme pack";
            p.profile.theme_pack = ThemePack::SolarizedDark;
            p.profile.smart_dark = SmartDarkMode::SysColorAndShader;
            p.profile.directwrite_text = true;
            p.profile.memdc_vector_replay = true;
            v.push_back(std::move(p));
        }
        {
            CommunityPreset p;
            p.id = "vb6";
            p.name = "Visual Basic 5/6 Classic";
            p.exe_pattern = "*.exe (VB6)";
            p.description = "Virtual-DPI GPU scaling + Full Smart-Dark + MemDC vector replay";
            p.profile.theme_pack = ThemePack::Win11Dark;
            p.profile.smart_dark = SmartDarkMode::SysColorAndShader;
            p.profile.dpi_mode = DpiMode::VirtualDpiGpu;
            p.profile.memdc_vector_replay = true;
            v.push_back(std::move(p));
        }
        {
            CommunityPreset p;
            p.id = "ddraw_safe";
            p.name = "DirectDraw / Classic 2D Game (Safe Chrome + 60 FPS)";
            p.exe_pattern = "*.exe (DirectDraw)";
            p.description = "Dark modern titlebar without GDI contention, 60 FPS frame pacer";
            p.profile.gdi_translation = false;
            p.profile.backend = BackendPreference::GdiOnly;
            p.profile.smart_dark = SmartDarkMode::ChromeOnly;
            p.profile.fps_limit = 60;
            v.push_back(std::move(p));
        }
        {
            CommunityPreset p;
            p.id = "retro_aero";
            p.name = "Retro Aero Glass + Acrylic";
            p.exe_pattern = "*";
            p.description = "Translucent Acrylic backdrop with Retro Aero accent palette";
            p.profile.theme_pack = ThemePack::RetroAero;
            p.profile.backdrop = BackdropStyle::Acrylic;
            p.profile.smart_dark = SmartDarkMode::SysColorAndShader;
            v.push_back(std::move(p));
        }
        return v;
    }();
    return presets;
}

} // namespace fr
