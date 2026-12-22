#pragma once

#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/ultrafind.h"
#include <string>
#include <vector>

namespace fr {

struct CompanionInfo {
    std::string id;        // "ultraview2", "everything", "myterms", "starlauncher", "stardesktop", "dosbox", "otvdm", "dgvoodoo2"
    std::string name;
    bool available = false;
    bool live_running = false;
    std::wstring path;
    std::string detail;
};

struct CommunityPreset {
    std::string id;
    std::string name;
    std::string exe_pattern;
    std::string description;
    AppProfile profile;
};

class Integrations {
public:
    // Auto-discover companion apps & runtime bridges on the machine
    static std::vector<CompanionInfo> detect_companions(const GlobalConfig& cfg,
                                                        const std::wstring& runtime_dir);

    static std::wstring find_ultraview2_dir(const GlobalConfig& cfg, const std::wstring& runtime_dir);
    static std::wstring find_myterms_exe(const GlobalConfig& cfg, const std::wstring& runtime_dir);
    static std::wstring find_dgvoodoo2_dir(const GlobalConfig& cfg, const std::wstring& runtime_dir);

    // Deploy bitness-matched UltraView2 WebView2Loader / UltraViewShell beside a target app
    static bool deploy_ultraview2_bridge(const std::wstring& target_exe,
                                         const std::wstring& runtime_dir,
                                         const GlobalConfig& cfg,
                                         std::string& out_msg);

    // Deploy / remove bitness-matched dgVoodoo2 DirectDraw/D3D8 bridge DLLs + dgVoodoo.conf beside a target app
    static bool deploy_dgvoodoo2_bridge(const std::wstring& target_exe,
                                        const std::wstring& runtime_dir,
                                        const GlobalConfig& cfg,
                                        std::string& out_msg);

    static bool remove_dgvoodoo2_bridge(const std::wstring& target_exe,
                                        std::string& out_msg);

    // Launch a legacy console executable inside MyTerms if installed
    static bool launch_in_myterms(const std::wstring& target_exe,
                                  const std::wstring& args,
                                  const GlobalConfig& cfg,
                                  const std::wstring& runtime_dir,
                                  std::string& out_msg);

    // Export UltraFind index as a JSON catalog for StarLauncher / StarDesktop
    static bool export_launcher_catalog(const std::vector<UltraFindEntry>& entries,
                                        const std::wstring& cli_path,
                                        const std::wstring& out_json_path,
                                        std::string& out_msg);

    // Shareable single-app .frprofile.json import / export
    static bool export_app_profile(const std::string& exe_name,
                                   const AppProfile& profile,
                                   const std::wstring& out_path,
                                   std::string& out_msg);

    static bool import_app_profile(const std::wstring& in_path,
                                   std::string& out_exe_name,
                                   AppProfile& out_profile,
                                   std::string& out_msg);

    // Built-in Community Classic App Presets (Winamp, IrfanView, Total Commander, VB6, MFC, etc.)
    static const std::vector<CommunityPreset>& community_presets();
};

} // namespace fr
