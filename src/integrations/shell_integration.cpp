#include "fastredirect/shell_integration.h"
#include <shlobj.h>
#include <vector>

namespace fr {

namespace {

static const CLSID kFrShellLinkClsid = {0x00021401, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const IID kFrShellLinkWIid    = {0x000214F9, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const IID kFrPersistFileIid   = {0x0000010B, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

const wchar_t* kCtxRoot = L"Software\\Classes\\exefile\\shell\\FastRedirect";
const wchar_t* kUriRoot = L"Software\\Classes\\fastredirect";

bool reg_set_sz(HKEY root, const std::wstring& subkey, const wchar_t* name, const std::wstring& val) {
    HKEY hk = nullptr;
    if (RegCreateKeyExW(root, subkey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hk, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    DWORD bytes = static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t));
    LONG rc = RegSetValueExW(hk, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()), bytes);
    RegCloseKey(hk);
    return rc == ERROR_SUCCESS;
}

// XP-safe recursive registry key deletion (does not require Vista+ RegDeleteTreeW)
void reg_delete_tree_xp(HKEY root, const std::wstring& subkey) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_READ | KEY_WRITE, &hk) != ERROR_SUCCESS) {
        return;
    }
    std::vector<std::wstring> children;
    wchar_t name[256];
    DWORD idx = 0;
    while (true) {
        DWORD len = 256;
        if (RegEnumKeyExW(hk, idx++, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        children.emplace_back(name, len);
    }
    RegCloseKey(hk);
    for (const auto& ch : children) {
        reg_delete_tree_xp(root, subkey + L"\\" + ch);
    }
    RegDeleteKeyW(root, subkey.c_str());
}

int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string url_decode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int h1 = hex_val(s[i + 1]);
            int h2 = hex_val(s[i + 2]);
            if (h1 >= 0 && h2 >= 0) {
                out.push_back(static_cast<char>((h1 << 4) | h2));
                i += 2;
                continue;
            }
        } else if (s[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

} // namespace

bool ShellIntegration::register_explorer_context_menu(const std::wstring& cli_path,
                                                      const std::wstring& gui_path,
                                                      const std::wstring& icon_path,
                                                      std::string& out_msg) {
    std::wstring ico = !icon_path.empty() ? icon_path : cli_path;

    // Cascading Explorer submenu using SubCommands="" + nested shell\ subkeys (works Win7-Win11; XP sees top entry)
    if (!reg_set_sz(HKEY_CURRENT_USER, kCtxRoot, L"MUIVerb", L"FastRedirect") ||
        !reg_set_sz(HKEY_CURRENT_USER, kCtxRoot, L"Icon", ico) ||
        !reg_set_sz(HKEY_CURRENT_USER, kCtxRoot, L"SubCommands", L"")) {
        out_msg = "Failed to write HKCU Explorer context menu root.";
        return false;
    }

    struct SubCmd {
        const wchar_t* key;
        const wchar_t* label;
        std::wstring cmd;
    };

    std::wstring studio = !gui_path.empty() ? gui_path : cli_path;
    std::vector<SubCmd> cmds = {
        {L"01_LaunchMica",   L"Launch Modernized (Mica + GPU)",
         L"\"" + cli_path + L"\" launch \"%1\""},
        {L"02_LaunchHud",    L"Launch with GPU HUD & Live Tweaker",
         L"\"" + cli_path + L"\" launch --hud \"%1\""},
        {L"03_LaunchXpD3D9", L"Launch in XP D3D9 Mode",
         L"\"" + cli_path + L"\" launch --backend d3d9 --force-xp-chrome \"%1\""},
        {L"04_DeployProxy",  L"Deploy version.dll Proxy (Non-Destructive)",
         L"\"" + cli_path + L"\" wrap \"%1\""},
        {L"05_StaticPatch",  L"Static PE Patch (.fredir)",
         L"\"" + cli_path + L"\" patch \"%1\""},
        {L"06_Shortcut",     L"Create Modernized Desktop Shortcut",
         L"\"" + cli_path + L"\" shortcut \"%1\""},
        {L"07_Studio",       L"Open FastRedirect Studio",
         L"\"" + studio + L"\""}
    };

    for (const auto& sc : cmds) {
        std::wstring base = std::wstring(kCtxRoot) + L"\\shell\\" + sc.key;
        reg_set_sz(HKEY_CURRENT_USER, base, L"MUIVerb", sc.label);
        reg_set_sz(HKEY_CURRENT_USER, base, L"Icon", ico);
        reg_set_sz(HKEY_CURRENT_USER, base + L"\\command", nullptr, sc.cmd);
    }

    out_msg = "Registered cascading FastRedirect Explorer context submenu in HKCU.";
    return true;
}

bool ShellIntegration::unregister_explorer_context_menu(std::string& out_msg) {
    reg_delete_tree_xp(HKEY_CURRENT_USER, kCtxRoot);
    out_msg = "Removed FastRedirect Explorer context submenu from HKCU.";
    return true;
}

bool ShellIntegration::is_explorer_context_menu_registered() {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kCtxRoot, 0, KEY_READ, &hk) == ERROR_SUCCESS) {
        RegCloseKey(hk);
        return true;
    }
    return false;
}

bool ShellIntegration::register_uri_protocol(const std::wstring& cli_path,
                                             const std::wstring& icon_path,
                                             std::string& out_msg) {
    std::wstring ico = !icon_path.empty() ? icon_path : cli_path;
    if (!reg_set_sz(HKEY_CURRENT_USER, kUriRoot, nullptr, L"URL:FastRedirect Protocol") ||
        !reg_set_sz(HKEY_CURRENT_USER, kUriRoot, L"URL Protocol", L"") ||
        !reg_set_sz(HKEY_CURRENT_USER, std::wstring(kUriRoot) + L"\\DefaultIcon", nullptr, ico + L",0") ||
        !reg_set_sz(HKEY_CURRENT_USER, std::wstring(kUriRoot) + L"\\shell\\open\\command", nullptr,
                    L"\"" + cli_path + L"\" --uri \"%1\"")) {
        out_msg = "Failed to register fastredirect:// URI protocol in HKCU.";
        return false;
    }
    out_msg = "Registered fastredirect:// URI protocol handler in HKCU.";
    return true;
}

bool ShellIntegration::unregister_uri_protocol(std::string& out_msg) {
    reg_delete_tree_xp(HKEY_CURRENT_USER, kUriRoot);
    out_msg = "Removed fastredirect:// URI protocol handler from HKCU.";
    return true;
}

bool ShellIntegration::is_uri_protocol_registered() {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kUriRoot, 0, KEY_READ, &hk) == ERROR_SUCCESS) {
        RegCloseKey(hk);
        return true;
    }
    return false;
}

ParsedUri ShellIntegration::parse_uri(const std::string& uri_utf8) {
    ParsedUri out;
    std::string s = uri_utf8;
    // Strip surrounding quotes if shell passed them
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        s = s.substr(1, s.size() - 2);
    }
    const std::string scheme = "fastredirect://";
    std::string low = to_lower_a(s);
    if (low.rfind(scheme, 0) != 0) return out;

    std::string rest = s.substr(scheme.size());
    size_t qpos = rest.find('?');
    std::string action = (qpos == std::string::npos) ? rest : rest.substr(0, qpos);
    while (!action.empty() && action.back() == '/') action.pop_back();
    out.action = to_lower_a(action);
    out.valid = !out.action.empty();

    if (qpos != std::string::npos) {
        std::string qs = rest.substr(qpos + 1);
        size_t pos = 0;
        while (pos <= qs.size()) {
            size_t amp = qs.find('&', pos);
            std::string pair = (amp == std::string::npos) ? qs.substr(pos) : qs.substr(pos, amp - pos);
            size_t eq = pair.find('=');
            if (eq != std::string::npos) {
                std::string k = to_lower_a(url_decode(pair.substr(0, eq)));
                std::string v = url_decode(pair.substr(eq + 1));
                if (!k.empty()) out.params[k] = v;
            }
            if (amp == std::string::npos) break;
            pos = amp + 1;
        }
    }
    return out;
}

bool ShellIntegration::create_modernized_shortcut(const std::wstring& target_exe,
                                                  const std::wstring& cli_path,
                                                  const std::wstring& out_lnk_path,
                                                  const std::wstring& extra_launch_args,
                                                  std::wstring& out_created_path,
                                                  std::string& out_msg) {
    if (!file_exists_w(target_exe)) {
        out_msg = "Target executable not found: " + wide_to_utf8(target_exe);
        return false;
    }

    std::wstring lnk_path = out_lnk_path;
    if (lnk_path.empty()) {
        wchar_t up[MAX_PATH] = {};
        DWORD n = GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH);
        std::wstring desk = (n > 0 && n < MAX_PATH) ? (std::wstring(up, n) + L"\\Desktop")
                                                    : get_directory_w(target_exe);
        std::wstring stem = get_filename_w(target_exe);
        size_t dot = stem.find_last_of(L'.');
        if (dot != std::wstring::npos) stem = stem.substr(0, dot);
        lnk_path = desk + L"\\" + stem + L" (FastRedirect).lnk";
    }

    HMODULE hOle = LoadLibraryW(L"ole32.dll");
    if (!hOle) {
        out_msg = "Failed to load ole32.dll";
        return false;
    }

    using PfnCoInit = HRESULT(WINAPI*)(LPVOID);
    using PfnCoUninit = void(WINAPI*)();
    using PfnCoCreate = HRESULT(WINAPI*)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*);
    auto pCoInit = reinterpret_cast<PfnCoInit>(GetProcAddress(hOle, "CoInitialize"));
    auto pCoUninit = reinterpret_cast<PfnCoUninit>(GetProcAddress(hOle, "CoUninitialize"));
    auto pCoCreate = reinterpret_cast<PfnCoCreate>(GetProcAddress(hOle, "CoCreateInstance"));
    if (!pCoInit || !pCoUninit || !pCoCreate) {
        FreeLibrary(hOle);
        out_msg = "COM functions unavailable in ole32.dll";
        return false;
    }

    bool ok = false;
    HRESULT hrInit = pCoInit(nullptr);
    IShellLinkW* psl = nullptr;
    if (SUCCEEDED(pCoCreate(kFrShellLinkClsid, nullptr, CLSCTX_INPROC_SERVER,
                            kFrShellLinkWIid, reinterpret_cast<void**>(&psl))) && psl) {
        std::wstring args = L"launch ";
        if (!extra_launch_args.empty()) args += extra_launch_args + L" ";
        args += L"\"" + target_exe + L"\"";

        psl->SetPath(cli_path.c_str());
        psl->SetArguments(args.c_str());
        psl->SetWorkingDirectory(get_directory_w(target_exe).c_str());
        psl->SetIconLocation(target_exe.c_str(), 0);
        psl->SetDescription(L"Modernized via FastRedirect");

        IPersistFile* ppf = nullptr;
        if (SUCCEEDED(psl->QueryInterface(kFrPersistFileIid, reinterpret_cast<void**>(&ppf))) && ppf) {
            if (SUCCEEDED(ppf->Save(lnk_path.c_str(), TRUE))) {
                ok = true;
            }
            ppf->Release();
        }
        psl->Release();
    }
    if (SUCCEEDED(hrInit)) pCoUninit();
    FreeLibrary(hOle);

    if (!ok) {
        out_msg = "Failed to save shortcut: " + wide_to_utf8(lnk_path);
        return false;
    }
    out_created_path = lnk_path;
    out_msg = "Created modernized shortcut: " + wide_to_utf8(lnk_path);
    return true;
}

} // namespace fr
