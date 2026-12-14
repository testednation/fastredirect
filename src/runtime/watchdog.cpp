#include "fastredirect/watchdog.h"
#include "fastredirect/json.h"
#include <ctime>

namespace fr {

namespace {

std::wstring g_watched_exe;
DWORD g_start_tick = 0;
bool g_healthy_marked = false;
PVOID g_veh_handle = nullptr;

std::string exe_key(const std::wstring& exe_path) {
    return to_lower_a(wide_to_utf8(get_filename_w(exe_path)));
}

void record_crash_now() {
    if (g_watched_exe.empty() || g_healthy_marked) return;
    DWORD elapsed = GetTickCount() - g_start_tick;
    if (elapsed > 5000) return; // Only count rapid startup crashes (< 5s)

    std::wstring path = CrashWatchdog::state_file_path();
    Json root = Json::object();
    std::vector<uint8_t> bytes;
    if (read_file_bytes(path, bytes)) {
        std::string txt(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        Json parsed;
        if (Json::parse(txt, parsed) && parsed.is_object()) root = std::move(parsed);
    }

    std::string k = exe_key(g_watched_exe);
    int64_t now_ts = static_cast<int64_t>(std::time(nullptr));
    int count = 0;
    if (root.has(k) && root.get(k).is_object()) {
        int64_t last_ts = static_cast<int64_t>(root.get(k).get("last_ts").as_double(0));
        if (now_ts - last_ts < 600) {
            count = root.get(k).get("crashes").as_int(0);
        }
    }
    Json entry = Json::object();
    entry["crashes"] = count + 1;
    entry["last_ts"] = static_cast<double>(now_ts);
    root[k] = std::move(entry);

    std::string dumped = root.dump(2);
    write_file_bytes(path, dumped.data(), dumped.size());
}

LONG WINAPI watchdog_veh(PEXCEPTION_POINTERS ep) {
    if (ep && ep->ExceptionRecord) {
        DWORD code = ep->ExceptionRecord->ExceptionCode;
        if (code == EXCEPTION_ACCESS_VIOLATION ||
            code == EXCEPTION_ILLEGAL_INSTRUCTION ||
            code == EXCEPTION_STACK_OVERFLOW ||
            code == EXCEPTION_PRIV_INSTRUCTION) {
            record_crash_now();
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

std::wstring CrashWatchdog::state_file_path() {
    wchar_t appdata[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", appdata, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 32) {
        std::wstring dir = std::wstring(appdata, n) + L"\\FastRedirect";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\watchdog.json";
    }
    return get_module_dir_w() + L"\\watchdog.json";
}

bool CrashWatchdog::on_startup(const std::wstring& exe_path, bool enable_watchdog) {
    if (!enable_watchdog) return false;
    g_watched_exe = exe_path;
    g_start_tick = GetTickCount();
    g_healthy_marked = false;

    bool force_safe = false;
    std::vector<uint8_t> bytes;
    if (read_file_bytes(state_file_path(), bytes)) {
        std::string txt(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        Json root;
        if (Json::parse(txt, root) && root.is_object()) {
            std::string k = exe_key(exe_path);
            if (root.has(k) && root.get(k).is_object()) {
                int crashes = root.get(k).get("crashes").as_int(0);
                int64_t last_ts = static_cast<int64_t>(root.get(k).get("last_ts").as_double(0));
                int64_t now_ts = static_cast<int64_t>(std::time(nullptr));
                if (crashes >= 2 && (now_ts - last_ts) < 600) {
                    force_safe = true;
                }
            }
        }
    }

    if (!g_veh_handle) {
        // AddVectoredExceptionHandler is XP SP1+ (100% XP-safe)
        g_veh_handle = AddVectoredExceptionHandler(0, &watchdog_veh);
    }
    return force_safe;
}

void CrashWatchdog::mark_healthy(const std::wstring& exe_path) {
    if (g_healthy_marked) return;
    g_healthy_marked = true;
    reset(exe_path);
}

bool CrashWatchdog::reset(const std::wstring& exe_name_or_path) {
    std::wstring path = state_file_path();
    if (exe_name_or_path.empty()) {
        return DeleteFileW(path.c_str()) != FALSE || !file_exists_w(path);
    }
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path, bytes)) return true;
    std::string txt(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    Json root;
    if (!Json::parse(txt, root) || !root.is_object()) return false;
    std::string k = exe_key(exe_name_or_path);
    auto& obj = root.as_object();
    if (obj.erase(k) == 0) return true;
    std::string dumped = root.dump(2);
    return write_file_bytes(path, dumped.data(), dumped.size());
}

} // namespace fr
