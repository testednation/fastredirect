#pragma once

#include "fastredirect/common.h"
#include "fastredirect/cpu_isa_redirect.h"
#include "fastredirect/json.h"
#include <string>
#include <vector>

namespace fr {

enum class BinaryKind {
    Unknown = 0,
    Dos16,
    Win16,
    Win32Console,
    Win32LegacyGui,
    Win32Modern
};

enum class LegacyFramework {
    None = 0,
    VisualBasic,   // msvbvm60.dll / msvbvm50.dll
    MfcClassic,    // mfc42.dll / mfc71.dll / mfc80-140
    DirectDraw,    // ddraw.dll / d3d8.dll / d3dim.dll
    DelphiVcl,     // borlndmm.dll / vcl*.bpl / rtl*.bpl
    LegacyQt,      // qtcore4.dll / qtgui4.dll / qt5widgets.dll
    TclTk,         // tcl8*.dll / tk8*.dll
    DotNetWinForms,// mscoree.dll
    MshtmlIe,      // mshtml.dll / shdocvw.dll / ieframe.dll / urlmon.dll
    WebView2       // webview2loader.dll
};

struct PeInspectionResult {
    std::wstring path;
    bool valid = false;
    BinaryKind kind = BinaryKind::Unknown;
    LegacyFramework framework = LegacyFramework::None;
    int bits = 0; // 16, 32, or 64
    uint16_t machine = 0;
    uint16_t subsystem = 0;
    uint16_t major_os_ver = 0;
    uint16_t minor_os_ver = 0;
    uint16_t major_subsys_ver = 0;
    uint16_t minor_subsys_ver = 0;
    uint32_t checksum = 0;
    bool is_dll = false;
    bool is_signed = false;
    bool is_already_patched = false;
    bool is_system_protected = false;
    bool is_excluded = false;
    bool has_manifest = false;
    bool has_dpi_manifest = false;
    bool has_comctl_v6 = false;
    bool uses_gdi = false;
    bool uses_modern_gpu = false;
    bool has_proxy_deployed = false;

    int legacy_score = 0; // 0..100
    BinaryIsaInfo cpu_isa;
    std::vector<std::string> imports;
    std::vector<std::string> reasons;
    std::string manifest_xml;

    Json to_json() const;
};

const char* to_string(BinaryKind k);
const char* to_string(LegacyFramework f);
LegacyFramework detect_framework_from_imports(const std::vector<std::string>& imports);

// Inspect any MZ/NE/PE32/PE32+ file on disk without executing it
PeInspectionResult inspect_binary(const std::wstring& path);

// Scan a directory tree for legacy applications
std::vector<PeInspectionResult> scan_directory(const std::wstring& root_dir,
                                               bool recursive = true,
                                               int max_depth = 5,
                                               int min_score = 1);

// Scan installed applications (Start Menu shortcuts / Program Files / Uninstall registry)
std::vector<PeInspectionResult> scan_installed_apps(int min_score = 20);

} // namespace fr
