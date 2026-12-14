#pragma once

#include "fastredirect/common.h"
#include <map>
#include <string>

namespace fr {

struct ParsedUri {
    bool valid = false;
    std::string action; // "launch", "search", "inspect", "wrap", "patch"
    std::map<std::string, std::string> params;
};

class ShellIntegration {
public:
    // Register/unregister cascading Explorer right-click submenu on .exe files (HKCU, zero admin required)
    static bool register_explorer_context_menu(const std::wstring& cli_path,
                                               const std::wstring& gui_path,
                                               const std::wstring& icon_path,
                                               std::string& out_msg);
    static bool unregister_explorer_context_menu(std::string& out_msg);
    static bool is_explorer_context_menu_registered();

    // Register/unregister fastredirect:// custom URI protocol (HKCU)
    static bool register_uri_protocol(const std::wstring& cli_path,
                                      const std::wstring& icon_path,
                                      std::string& out_msg);
    static bool unregister_uri_protocol(std::string& out_msg);
    static bool is_uri_protocol_registered();

    // Parse a fastredirect://action?key=val&... URI
    static ParsedUri parse_uri(const std::string& uri_utf8);

    // Create a modernized Desktop shortcut (.lnk) pointing to FastRedirect launcher
    // while inheriting the target executable's native icon!
    static bool create_modernized_shortcut(const std::wstring& target_exe,
                                           const std::wstring& cli_path,
                                           const std::wstring& out_lnk_path, // empty = Desktop\<AppName> (FastRedirect).lnk
                                           const std::wstring& extra_launch_args,
                                           std::wstring& out_created_path,
                                           std::string& out_msg);
};

} // namespace fr
