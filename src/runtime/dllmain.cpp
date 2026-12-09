#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/os_loader.h"

namespace fr {
void runtime_install_hooks(const AppProfile& profile);
void runtime_uninstall_hooks();
} // namespace fr

namespace {

volatile LONG g_bootstrapped = 0;
HMODULE g_self_module = nullptr;

void init_runtime(HMODULE self_mod) {
    if (InterlockedCompareExchange(&g_bootstrapped, 1, 0) != 0) return;

    std::wstring exe_path = fr::get_exe_path_w();
    if (fr::is_process_excluded(exe_path)) return;

    std::wstring rt_dir = fr::get_module_dir_w(self_mod);
    auto cfg = fr::GlobalConfig::load_for_current_process(rt_dir);

    if (cfg.allow_shift_bypass && fr::is_shift_bypass_held()) {
        return;
    }

    // Check extra user exclusions
    std::string fname = fr::to_lower_a(fr::wide_to_utf8(fr::get_filename_w(exe_path)));
    for (const auto& ex : cfg.extra_exclusions) {
        if (ex == fname) return;
    }

    // Optional log file path via FR_LOG_FILE or beside runtime in temp
    wchar_t log_env[MAX_PATH * 4] = {};
    if (GetEnvironmentVariableW(L"FR_LOG_FILE", log_env, static_cast<DWORD>(sizeof(log_env) / sizeof(wchar_t))) > 0) {
        fr::log_init(log_env, cfg.log_level);
    } else {
        fr::log_set_level(cfg.log_level);
    }

    auto prof = cfg.resolve_for_exe(exe_path);
    if (!prof.enabled) return;

    auto& os = fr::OsLoader::instance();
    fr::log_msg(fr::LogLevel::Info, "runtime", "FastRedirect attached to %s (%d-bit) on %s (build %lu)",
                fr::wide_to_utf8(exe_path).c_str(),
                static_cast<int>(sizeof(void*) * 8),
                os.tier_name(), static_cast<unsigned long>(os.version.build));

    fr::runtime_install_hooks(prof);
}

} // namespace

// Exported at ordinal #1 so static PE patcher (.fredir import) loads & binds cleanly
extern "C" __declspec(dllexport) void WINAPI FR_Bootstrap() {
    init_runtime(g_self_module);
}

extern "C" BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self_module = hinst;
        DisableThreadLibraryCalls(hinst);
        init_runtime(hinst);
    } else if (reason == DLL_PROCESS_DETACH) {
        fr::runtime_uninstall_hooks();
    }
    return TRUE;
}
