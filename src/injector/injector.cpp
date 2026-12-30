#include "fastredirect/injector.h"
#include "fastredirect/config.h"
#include "fastredirect/pe_inspector.h"
#include "fastredirect/pe_patcher.h"
#include <tlhelp32.h>
#include <algorithm>
#include <cstdio>
#include <unordered_set>

namespace fr {

namespace {

bool set_optional_env_vars(const LaunchOptions& opts) {
    if (!opts.env_backend.empty()) SetEnvironmentVariableA("FR_BACKEND", opts.env_backend.c_str());
    if (!opts.env_backdrop.empty()) SetEnvironmentVariableA("FR_BACKDROP", opts.env_backdrop.c_str());
    if (!opts.env_smart_dark.empty()) SetEnvironmentVariableA("FR_SMART_DARK", opts.env_smart_dark.c_str());
    if (!opts.env_theme.empty()) SetEnvironmentVariableA("FR_THEME", opts.env_theme.c_str());
    if (opts.env_fps_limit > 0) {
        std::string fps = std::to_string(opts.env_fps_limit);
        SetEnvironmentVariableA("FR_FPS_LIMIT", fps.c_str());
    }
    if (opts.env_force_xp_chrome) SetEnvironmentVariableA("FR_FORCE_XP_CHROME", "1");
    if (opts.env_show_hud) SetEnvironmentVariableA("FR_HUD", "1");
    if (opts.env_modernize_fonts) SetEnvironmentVariableA("FR_MODERNIZE_FONTS", "1");
    if (opts.env_resizable_dialogs) SetEnvironmentVariableA("FR_RESIZABLE_DIALOGS", "1");
    if (opts.env_ui_scale >= 0.5f && opts.env_ui_scale <= 3.0f) {
        char sbuf[32];
        std::snprintf(sbuf, sizeof(sbuf), "%.2f", static_cast<double>(opts.env_ui_scale));
        SetEnvironmentVariableA("FR_UI_SCALE", sbuf);
    }
    if (opts.env_font_scale >= 0.5f && opts.env_font_scale <= 2.5f) {
        char fbuf[32];
        std::snprintf(fbuf, sizeof(fbuf), "%.2f", static_cast<double>(opts.env_font_scale));
        SetEnvironmentVariableA("FR_FONT_SCALE", fbuf);
    }
    if (!opts.env_cpu_isa_redirect.empty()) {
        SetEnvironmentVariableA("FR_CPU_ISA_REDIRECT", opts.env_cpu_isa_redirect.c_str());
    }
    return true;
}

std::wstring build_cmd_line(const std::wstring& exe, const std::wstring& args) {
    std::wstring cmd = L"\"" + exe + L"\"";
    if (!args.empty()) {
        cmd += L" ";
        cmd += args;
    }
    return cmd;
}

} // namespace

bool inject_dll_into_process(HANDLE hProcess, const std::wstring& dll_path, std::string& err) {
    if (!file_exists_w(dll_path)) {
        err = "Runtime DLL not found: " + wide_to_utf8(dll_path);
        return false;
    }

    size_t bytes = (dll_path.size() + 1) * sizeof(wchar_t);
    void* remote_mem = VirtualAllocEx(hProcess, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote_mem) {
        err = "VirtualAllocEx failed (err=" + std::to_string(GetLastError()) + ")";
        return false;
    }

    SIZE_T written = 0;
    if (!WriteProcessMemory(hProcess, remote_mem, dll_path.c_str(), bytes, &written) || written != bytes) {
        VirtualFreeEx(hProcess, remote_mem, 0, MEM_RELEASE);
        err = "WriteProcessMemory failed (err=" + std::to_string(GetLastError()) + ")";
        return false;
    }

    HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
    auto pLoadLib = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(hK32, "LoadLibraryW"));
    if (!pLoadLib) {
        VirtualFreeEx(hProcess, remote_mem, 0, MEM_RELEASE);
        err = "Failed to locate kernel32!LoadLibraryW";
        return false;
    }

    HANDLE hThread = CreateRemoteThread(hProcess, nullptr, 0, pLoadLib, remote_mem, 0, nullptr);
    if (!hThread) {
        VirtualFreeEx(hProcess, remote_mem, 0, MEM_RELEASE);
        err = "CreateRemoteThread failed (err=" + std::to_string(GetLastError()) + ")";
        return false;
    }

    DWORD wait = WaitForSingleObject(hThread, 10000);
    DWORD remote_mod = 0;
    GetExitCodeThread(hThread, &remote_mod);
    CloseHandle(hThread);
    VirtualFreeEx(hProcess, remote_mem, 0, MEM_RELEASE);

    if (wait != WAIT_OBJECT_0) {
        err = "Timed out waiting for LoadLibraryW in target process.";
        return false;
    }
    if (remote_mod == 0) {
        err = "Remote LoadLibraryW returned NULL (failed to load runtime DLL).";
        return false;
    }
    return true;
}

LaunchResult launch_and_inject(const LaunchOptions& opts) {
    LaunchResult res;
    auto info = inspect_binary(opts.exe_path);
    if (!info.valid) {
        res.message = "Invalid executable: " + wide_to_utf8(opts.exe_path);
        return res;
    }
    if (info.is_excluded) {
        res.message = "Target process is on the safety exclusion list.";
        return res;
    }

    std::wstring rt_dir = opts.runtime_dir.empty() ? get_module_dir_w() : opts.runtime_dir;

    // Cross-bitness routing: delegate to fr_inject32.exe or fr_inject64.exe
    constexpr int kSelfBits = static_cast<int>(sizeof(void*) * 8);
    if (info.bits != kSelfBits && (info.bits == 32 || info.bits == 64)) {
        std::wstring helper = rt_dir + (info.bits == 32 ? L"\\fr_inject32.exe" : L"\\fr_inject64.exe");
        if (!file_exists_w(helper)) {
            res.message = "Cross-bitness helper not found: " + wide_to_utf8(helper);
            return res;
        }
        set_optional_env_vars(opts);
        std::wstring cmd = L"\"" + helper + L"\"";
        if (opts.ifeo_mode) cmd += L" --ifeo";
        if (opts.wait_for_exit) cmd += L" --wait";
        cmd += L" --runtime-dir \"" + rt_dir + L"\" -- \"" + opts.exe_path + L"\"";
        if (!opts.arguments.empty()) cmd += L" " + opts.arguments;

        STARTUPINFOW si = {};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi = {};
        std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
        cmd_buf.push_back(L'\0');
        if (!CreateProcessW(helper.c_str(), cmd_buf.data(), nullptr, nullptr, FALSE,
                            0, nullptr, opts.working_dir.empty() ? nullptr : opts.working_dir.c_str(),
                            &si, &pi)) {
            res.message = "Failed to spawn cross-bitness helper (err=" + std::to_string(GetLastError()) + ")";
            return res;
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        res.ok = (code == 0);
        res.exit_code = code;
        res.message = res.ok ? "Launched via cross-bitness injector." : "Cross-bitness injector returned error.";
        return res;
    }

    // Same-bitness suspended launch + injection
    set_optional_env_vars(opts);
    std::wstring dll_path = rt_dir + (info.bits == 64 ? L"\\fr_runtime64.dll" : L"\\fr_runtime32.dll");
    std::wstring cmd = build_cmd_line(opts.exe_path, opts.arguments);
    std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
    cmd_buf.push_back(L'\0');

    std::wstring work_dir = opts.working_dir.empty() ? get_directory_w(opts.exe_path) : opts.working_dir;
    DWORD flags = CREATE_SUSPENDED;
    if (opts.ifeo_mode) {
        // DEBUG_ONLY_THIS_PROCESS prevents the Windows loader from re-entering the IFEO Debugger!
        flags |= DEBUG_ONLY_THIS_PROCESS;
    }

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(opts.exe_path.c_str(), cmd_buf.data(), nullptr, nullptr, FALSE,
                        flags, nullptr, work_dir.c_str(), &si, &pi)) {
        res.message = "CreateProcessW failed (err=" + std::to_string(GetLastError()) + ")";
        return res;
    }

    if (opts.ifeo_mode) {
        // Detach debugger cleanly before remote thread injection so no debug events block WaitForSingleObject
        DebugSetProcessKillOnExit(FALSE);
        DebugActiveProcessStop(pi.dwProcessId);
    }

    std::string inj_err;
    bool injected = inject_dll_into_process(pi.hProcess, dll_path, inj_err);
    if (!injected) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        res.message = inj_err;
        return res;
    }

    ResumeThread(pi.hThread);
    res.ok = true;
    res.pid = pi.dwProcessId;
    res.message = "Launched and injected " + wide_to_utf8(get_filename_w(dll_path));

    if (opts.wait_for_exit) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &res.exit_code);
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return res;
}

DWORD find_running_pid_by_name(const std::wstring& exe_name_or_path) {
    std::wstring target = to_lower_w(get_filename_w(exe_name_or_path));
    if (target.empty()) return 0;
    ScopedHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) return 0;
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    DWORD self_pid = GetCurrentProcessId();
    if (Process32FirstW(snap.get(), &pe)) {
        do {
            if (pe.th32ProcessID != self_pid && to_lower_w(pe.szExeFile) == target) {
                return pe.th32ProcessID;
            }
        } while (Process32NextW(snap.get(), &pe));
    }
    return 0;
}

bool attach_to_running_process(DWORD pid, const std::wstring& runtime_dir, std::string& msg) {
    if (pid == 0 || pid == 4 || pid == GetCurrentProcessId()) {
        msg = "Invalid or protected target PID.";
        return false;
    }

    ScopedHandle hp(OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                                FALSE, pid));
    if (!hp) {
        msg = "OpenProcess failed for PID " + std::to_string(pid) +
              " (err=" + std::to_string(GetLastError()) + "). Try running as Administrator.";
        return false;
    }

    // Query target executable path to verify safety exclusions
    using PfnQueryFullName = BOOL(WINAPI*)(HANDLE, DWORD, LPWSTR, PDWORD);
    HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
    auto pQueryFull = reinterpret_cast<PfnQueryFullName>(
        hK32 ? GetProcAddress(hK32, "QueryFullProcessImageNameW") : nullptr);
    std::wstring exe_path;
    if (pQueryFull) {
        wchar_t buf[MAX_PATH * 2] = {};
        DWORD len = static_cast<DWORD>(sizeof(buf) / sizeof(wchar_t));
        if (pQueryFull(hp.get(), 0, buf, &len) && len > 0) exe_path.assign(buf, len);
    }
    if (!exe_path.empty() && is_process_excluded(exe_path)) {
        msg = "Refusing to attach to excluded/system process: " + wide_to_utf8(get_filename_w(exe_path));
        return false;
    }

    // Determine target process bitness via IsWow64Process
    using PfnIsWow64 = BOOL(WINAPI*)(HANDLE, PBOOL);
    auto pIsWow64 = reinterpret_cast<PfnIsWow64>(hK32 ? GetProcAddress(hK32, "IsWow64Process") : nullptr);
    SYSTEM_INFO sysi = {};
    GetNativeSystemInfo(&sysi);
    bool os_is_64 = (sysi.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ||
                     sysi.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64);
    int target_bits = 32;
    if (os_is_64) {
        BOOL is_wow64 = FALSE;
        if (pIsWow64 && pIsWow64(hp.get(), &is_wow64)) {
            target_bits = is_wow64 ? 32 : 64;
        } else {
            target_bits = 64;
        }
    }

    std::wstring rt_dir = runtime_dir.empty() ? get_module_dir_w() : runtime_dir;
    constexpr int kSelfBits = static_cast<int>(sizeof(void*) * 8);

    // Cross-bitness routing via fr_inject32.exe / fr_inject64.exe --attach-pid
    if (target_bits != kSelfBits) {
        std::wstring helper = rt_dir + (target_bits == 32 ? L"\\fr_inject32.exe" : L"\\fr_inject64.exe");
        if (!file_exists_w(helper)) {
            msg = "Cross-bitness attach helper missing: " + wide_to_utf8(helper);
            return false;
        }
        std::wstring cmd = L"\"" + helper + L"\" --attach-pid " + std::to_wstring(pid) +
                           L" --runtime-dir \"" + rt_dir + L"\"";
        std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
        cmd_buf.push_back(L'\0');
        STARTUPINFOW si = {sizeof(si)};
        PROCESS_INFORMATION pi = {};
        if (!CreateProcessW(helper.c_str(), cmd_buf.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            msg = "Failed to launch cross-bitness attach helper.";
            return false;
        }
        WaitForSingleObject(pi.hProcess, 15000);
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        msg = (code == 0)
                  ? ("Hot-attached " + std::to_string(target_bits) + "-bit runtime to PID " + std::to_string(pid))
                  : ("Cross-bitness hot-attach failed for PID " + std::to_string(pid));
        return code == 0;
    }

    std::wstring dll_path = rt_dir + (target_bits == 64 ? L"\\fr_runtime64.dll" : L"\\fr_runtime32.dll");
    std::string err;
    if (!inject_dll_into_process(hp.get(), dll_path, err)) {
        msg = err;
        return false;
    }
    msg = "Hot-attached " + wide_to_utf8(get_filename_w(dll_path)) + " to live PID " + std::to_string(pid);
    return true;
}

bool deploy_proxy_wrapper(const std::wstring& exe_path, const std::wstring& runtime_dir, std::string& msg) {
    auto info = inspect_binary(exe_path);
    if (!info.valid || (info.bits != 32 && info.bits != 64)) {
        msg = "Target must be a valid 32-bit or 64-bit Win32 PE executable.";
        return false;
    }
    if (info.is_system_protected || info.is_excluded) {
        msg = "Refusing to wrap system-protected or excluded executable.";
        return false;
    }

    std::wstring dst_dir = get_directory_w(exe_path);
    std::wstring rt_name = (info.bits == 64) ? L"fr_runtime64.dll" : L"fr_runtime32.dll";
    std::wstring proxy_src = runtime_dir + (info.bits == 64 ? L"\\proxy\\x64\\version.dll" : L"\\proxy\\x86\\version.dll");
    std::wstring rt_src = runtime_dir + L"\\" + rt_name;

    if (!file_exists_w(proxy_src)) {
        msg = "Proxy DLL not found: " + wide_to_utf8(proxy_src);
        return false;
    }
    if (!file_exists_w(rt_src)) {
        msg = "Runtime DLL not found: " + wide_to_utf8(rt_src);
        return false;
    }

    if (!CopyFileW(proxy_src.c_str(), (dst_dir + L"\\version.dll").c_str(), FALSE)) {
        msg = "Failed to copy version.dll proxy to target directory.";
        return false;
    }
    if (!CopyFileW(rt_src.c_str(), (dst_dir + L"\\" + rt_name).c_str(), FALSE)) {
        msg = "Failed to copy runtime DLL to target directory.";
        return false;
    }

    std::wstring cfg_path = dst_dir + L"\\fastredirect.json";
    if (!file_exists_w(cfg_path)) {
        GlobalConfig def_cfg;
        def_cfg.save_to_file(cfg_path);
    }

    msg = "Deployed drop-in version.dll proxy + " + wide_to_utf8(rt_name) + " beside target EXE.";
    return true;
}

bool remove_proxy_wrapper(const std::wstring& exe_path, std::string& msg) {
    std::wstring dst_dir = get_directory_w(exe_path);
    bool removed_any = false;
    if (DeleteFileW((dst_dir + L"\\version.dll").c_str())) removed_any = true;
    if (DeleteFileW((dst_dir + L"\\fr_runtime32.dll").c_str())) removed_any = true;
    if (DeleteFileW((dst_dir + L"\\fr_runtime64.dll").c_str())) removed_any = true;
    msg = removed_any ? "Removed drop-in proxy wrapper files." : "No proxy wrapper files found beside target EXE.";
    return removed_any;
}

namespace {
const wchar_t* kIfeoRoot = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options";
}

bool ifeo_register(const std::wstring& exe_name, const std::wstring& launcher_exe_path, std::string& msg) {
    std::wstring fname = get_filename_w(exe_name);
    if (is_process_excluded(fname)) {
        msg = "Refusing to register IFEO for excluded/system process.";
        return false;
    }
    std::wstring subkey = std::wstring(kIfeoRoot) + L"\\" + fname;
    HKEY hkey = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, subkey.c_str(), 0, nullptr, 0,
                              KEY_SET_VALUE, nullptr, &hkey, nullptr);
    if (rc != ERROR_SUCCESS) {
        msg = "RegCreateKeyExW failed (err=" + std::to_string(rc) + "). Run as Administrator for IFEO.";
        return false;
    }
    std::wstring val = L"\"" + launcher_exe_path + L"\" --ifeo-launch";
    rc = RegSetValueExW(hkey, L"Debugger", 0, REG_SZ,
                        reinterpret_cast<const BYTE*>(val.c_str()),
                        static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(hkey);
    if (rc != ERROR_SUCCESS) {
        msg = "RegSetValueExW failed (err=" + std::to_string(rc) + ").";
        return false;
    }
    msg = "Registered IFEO Debugger for " + wide_to_utf8(fname);
    return true;
}

bool ifeo_unregister(const std::wstring& exe_name, std::string& msg) {
    std::wstring fname = get_filename_w(exe_name);
    std::wstring subkey = std::wstring(kIfeoRoot) + L"\\" + fname;
    HKEY hkey = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, subkey.c_str(), 0, KEY_SET_VALUE, &hkey);
    if (rc != ERROR_SUCCESS) {
        msg = "IFEO key not found or access denied.";
        return false;
    }
    rc = RegDeleteValueW(hkey, L"Debugger");
    RegCloseKey(hkey);
    if (rc != ERROR_SUCCESS) {
        msg = "Failed to delete IFEO Debugger value (err=" + std::to_string(rc) + ").";
        return false;
    }
    msg = "Removed IFEO Debugger for " + wide_to_utf8(fname);
    return true;
}

std::vector<std::wstring> ifeo_list_registered() {
    std::vector<std::wstring> out;
    HKEY root = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoRoot, 0, KEY_READ, &root) != ERROR_SUCCESS) {
        return out;
    }
    wchar_t name[256];
    DWORD idx = 0;
    while (true) {
        DWORD nlen = 256;
        if (RegEnumKeyExW(root, idx++, name, &nlen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        HKEY sub = nullptr;
        if (RegOpenKeyExW(root, name, 0, KEY_READ, &sub) == ERROR_SUCCESS) {
            wchar_t val[MAX_PATH * 2] = {};
            DWORD type = 0, sz = sizeof(val);
            if (RegQueryValueExW(sub, L"Debugger", nullptr, &type, reinterpret_cast<BYTE*>(val), &sz) == ERROR_SUCCESS &&
                type == REG_SZ) {
                std::wstring s(val);
                if (to_lower_w(s).find(L"fastredirect") != std::wstring::npos) {
                    out.push_back(name);
                }
            }
            RegCloseKey(sub);
        }
    }
    RegCloseKey(root);
    return out;
}

namespace {

std::wstring query_pid_exe_path_safe(DWORD pid) {
    using PfnQueryFull = BOOL(WINAPI*)(HANDLE, DWORD, LPWSTR, PDWORD);
    static PfnQueryFull pQuery = []() -> PfnQueryFull {
        HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
        return reinterpret_cast<PfnQueryFull>(hK32 ? GetProcAddress(hK32, "QueryFullProcessImageNameW") : nullptr);
    }();
    if (pQuery) {
        ScopedHandle hp(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        if (!hp) hp.reset(OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid));
        if (hp) {
            wchar_t buf[MAX_PATH * 2] = {};
            DWORD len = static_cast<DWORD>(sizeof(buf) / sizeof(wchar_t));
            if (pQuery(hp.get(), 0, buf, &len) && len > 0) return std::wstring(buf, len);
        }
    }
    ScopedHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid));
    if (snap) {
        MODULEENTRY32W me = {};
        me.dwSize = sizeof(me);
        if (Module32FirstW(snap.get(), &me)) return std::wstring(me.szExePath);
    }
    return L"";
}

struct EnumWinTargetCtx {
    DWORD self_pid;
    std::unordered_set<DWORD> seen_pids;
    std::vector<ActiveWindowTarget>* out;
};

BOOL CALLBACK enum_hookable_win_cb(HWND hwnd, LPARAM lp) {
    auto* c = reinterpret_cast<EnumWinTargetCtx*>(lp);
    if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid <= 4 || pid == c->self_pid || c->seen_pids.count(pid)) return TRUE;

    wchar_t title[256] = {};
    if (GetWindowTextW(hwnd, title, 256) <= 0) return TRUE;

    std::wstring path = query_pid_exe_path_safe(pid);
    if (path.empty() || is_process_excluded(path) || is_path_system_protected(path)) return TRUE;
    std::string fname = to_lower_a(wide_to_utf8(get_filename_w(path)));
    if (fname.rfind("fastredirect", 0) == 0 || fname.rfind("fr_inject", 0) == 0) return TRUE;

    c->seen_pids.insert(pid);
    ActiveWindowTarget t;
    t.hwnd = hwnd;
    t.pid = pid;
    t.title = title;
    t.exe_path = path;
    c->out->push_back(std::move(t));
    return TRUE;
}

} // namespace

std::vector<ActiveWindowTarget> enumerate_hookable_windows() {
    std::vector<ActiveWindowTarget> out;
    EnumWinTargetCtx ctx{GetCurrentProcessId(), {}, &out};
    EnumWindows(&enum_hookable_win_cb, reinterpret_cast<LPARAM>(&ctx));
    return out;
}

bool get_foreground_window_target(ActiveWindowTarget& out) {
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindow(fg)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid <= 4 || pid == GetCurrentProcessId()) return false;
    std::wstring path = query_pid_exe_path_safe(pid);
    if (path.empty() || is_process_excluded(path) || is_path_system_protected(path)) return false;
    wchar_t title[256] = {};
    GetWindowTextW(fg, title, 256);
    out.hwnd = fg;
    out.pid = pid;
    out.title = title;
    out.exe_path = path;
    return true;
}

bool make_app_permanent(const std::wstring& exe_path,
                        const std::string& raw_method,
                        const std::wstring& runtime_dir,
                        const std::wstring& cli_path,
                        std::string& out_msg) {
    if (!file_exists_w(exe_path)) {
        out_msg = "Executable not found: " + wide_to_utf8(exe_path);
        return false;
    }
    std::string method = to_lower_a(raw_method);
    if (method.empty()) method = "proxy";

    std::string fname = to_lower_a(wide_to_utf8(get_filename_w(exe_path)));
    auto cfg = GlobalConfig::load_for_current_process(runtime_dir);
    if (cfg.apps.find(fname) == cfg.apps.end()) {
        cfg.apps[fname] = cfg.resolve_for_exe(exe_path);
    }

    if (method == "watch" || method == "auto_hook") {
        cfg.watch_enabled = true;
        if (std::find(cfg.watch_always.begin(), cfg.watch_always.end(), fname) == cfg.watch_always.end()) {
            cfg.watch_always.push_back(fname);
        }
        cfg.save_to_file(GlobalConfig::default_user_config_path());
        out_msg = "Saved permanent Watch Auto-Hook rule + profile for " + fname;
        return true;
    }

    if (method == "patch") {
        PatchOptions popts;
        popts.runtime_dir = runtime_dir;
        auto pr = patch_executable(exe_path, popts);
        if (pr.ok) {
            cfg.save_to_file(GlobalConfig::default_user_config_path());
            out_msg = "Made permanent via Static PE Patch (.fredir + .bak): " + fname;
            return true;
        }
        out_msg = pr.message;
        return false;
    }

    if (method == "ifeo") {
        std::wstring cli = cli_path.empty() ? (runtime_dir + L"\\fastredirect.exe") : cli_path;
        std::string imsg;
        if (ifeo_register(exe_path, cli, imsg)) {
            cfg.save_to_file(GlobalConfig::default_user_config_path());
            out_msg = "Made permanent via IFEO Auto-Hook: " + imsg;
            return true;
        }
        out_msg = imsg;
        return false;
    }

    // Default: non-destructive version.dll proxy (falls back to Watch Auto-Hook if folder is read-only)
    std::string pmsg;
    if (deploy_proxy_wrapper(exe_path, runtime_dir, pmsg)) {
        cfg.save_to_file(GlobalConfig::default_user_config_path());
        out_msg = "Made permanent via drop-in version.dll proxy + saved profile for " + fname;
        return true;
    }

    cfg.watch_enabled = true;
    if (std::find(cfg.watch_always.begin(), cfg.watch_always.end(), fname) == cfg.watch_always.end()) {
        cfg.watch_always.push_back(fname);
    }
    cfg.save_to_file(GlobalConfig::default_user_config_path());
    out_msg = "App folder not writable for proxy (" + pmsg + "); saved permanent Watch Auto-Hook rule for " + fname;
    return true;
}

} // namespace fr
