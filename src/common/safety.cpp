#include "fastredirect/common.h"

namespace fr {

namespace {
const wchar_t* kExcludedNames[] = {
    // Core Windows critical system processes
    L"csrss.exe", L"smss.exe", L"wininit.exe", L"winlogon.exe", L"services.exe",
    L"lsass.exe", L"lsaiso.exe", L"svchost.exe", L"dwm.exe", L"explorer.exe",
    L"taskmgr.exe", L"conhost.exe", L"fontdrvhost.exe", L"sihost.exe",
    L"ctfmon.exe", L"rundll32.exe", L"dllhost.exe", L"spoolsv.exe",
    L"searchindexer.exe", L"audiodg.exe", L"runtimebroker.exe",
    // Security & Defender
    L"msmpeng.exe", L"mpcmdrun.exe", L"nissrv.exe", L"securityhealthservice.exe",
    // Anti-cheat & protected runtimes
    L"easyanticheat.exe", L"easyanticheat_eos.exe", L"beservice.exe",
    L"bedaisy.exe", L"vgc.exe", L"vgtray.exe", L"faceitclient.exe",
    L"punkbuster.exe", L"pnkbstra.exe", L"pnkbstrb.exe",
    // Our own tools
    L"fastredirect.exe", L"fastredirect32.exe",
    L"fastredirect_ui.exe", L"fastredirect_ui32.exe",
    L"fr_inject32.exe", L"fr_inject64.exe"
};
} // namespace

bool is_path_system_protected(const std::wstring& exe_path) {
    std::wstring low = to_lower_w(exe_path);
    wchar_t win_dir[MAX_PATH] = {};
    UINT n = GetWindowsDirectoryW(win_dir, MAX_PATH);
    if (n > 0) {
        std::wstring wd = to_lower_w(std::wstring(win_dir, n));
        if (low.find(wd + L"\\system32\\") == 0 ||
            low.find(wd + L"\\syswow64\\") == 0 ||
            low.find(wd + L"\\winsxs\\") == 0 ||
            low.find(wd + L"\\servicing\\") == 0) {
            return true;
        }
    }
    if (low.find(L"\\windowsapps\\") != std::wstring::npos) {
        return true;
    }
    return false;
}

bool is_process_excluded(const std::wstring& exe_path) {
    std::wstring fname = to_lower_w(get_filename_w(exe_path));
    for (const wchar_t* ex : kExcludedNames) {
        if (fname == ex) return true;
    }
    return false;
}

bool is_shift_bypass_held() {
    return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
}

} // namespace fr
