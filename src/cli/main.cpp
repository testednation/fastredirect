#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/console_renderer.h"
#include "fastredirect/injector.h"
#include "fastredirect/json.h"
#include "fastredirect/os_loader.h"
#include "fastredirect/pe_inspector.h"
#include "fastredirect/pe_patcher.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

void print_usage() {
    std::printf(
        "FastRedirect — Legacy Win32/DOS/Console GPU & Modern Styling Patcher/Wrapper\n"
        "Usage:\n"
        "  fastredirect info\n"
        "  fastredirect inspect <exe> [--json]\n"
        "  fastredirect scan <dir | --installed> [--min-score N] [--max-depth N] [--json]\n"
        "  fastredirect launch <exe> [args...] [--backend auto|dcomp|d2d7|d3d9|gdi_only]\n"
        "               [--backdrop mica|mica_alt|acrylic|dark_solid|none]\n"
        "               [--smart-dark off|chrome_only|syscolor_only|syscolor_and_shader]\n"
        "               [--force-xp-chrome] [--wait]\n"
        "  fastredirect console <exe> [args...] [--backend ...] [--auto-exit-ms N]\n"
        "  fastredirect wrap <exe>       (deploy drop-in version.dll proxy + runtime DLL)\n"
        "  fastredirect unwrap <exe>     (remove drop-in proxy files)\n"
        "  fastredirect patch <exe> [--no-manifest] [--force-signed]\n"
        "  fastredirect unpatch <exe>    (restore .exe.bak)\n"
        "  fastredirect ifeo add <app.exe> | remove <app.exe> | list\n"
        "  fastredirect init-config [path]\n"
    );
}

int cmd_info() {
    auto& os = fr::OsLoader::instance();
    os.ensure_shell_loaded();
    os.ensure_graphics_loaded();

    std::printf("FastRedirect CLI (%d-bit)\n", static_cast<int>(sizeof(void*) * 8));
    std::printf("  Host OS          : %s (%lu.%lu build %lu, %s)\n",
                os.tier_name(),
                static_cast<unsigned long>(os.version.major),
                static_cast<unsigned long>(os.version.minor),
                static_cast<unsigned long>(os.version.build),
                os.version.is_64bit_os ? "64-bit OS" : "32-bit OS");
    std::printf("  DComp + D2D 1.1  : %s\n", os.has_dcomp_d2d() ? "Available" : "Unavailable");
    std::printf("  Direct2D (Win7)  : %s\n", os.has_d2d_win7() ? "Available" : "Unavailable");
    std::printf("  Direct3D 9 (XP+) : %s\n", os.has_d3d9() ? "Available" : "Unavailable");
    std::printf("  DWM Mica (Win11) : %s\n", os.has_dwm_mica() ? "Available" : "Unavailable");
    std::printf("  HLSL Compiler    : %s\n", os.pD3DCompile ? "Available" : "CPU Fallback");
    std::printf("  ConPTY           : %s\n", os.has_conpty() ? "Available" : "Pipe Fallback");
    return 0;
}

int cmd_inspect(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "Usage: fastredirect inspect <exe> [--json]\n");
        return 2;
    }
    std::wstring path = argv[2];
    bool as_json = false;
    for (int i = 3; i < argc; ++i) {
        if (std::wstring(argv[i]) == L"--json") as_json = true;
    }

    auto r = fr::inspect_binary(path);
    if (as_json) {
        std::printf("%s\n", r.to_json().dump(2).c_str());
        return r.valid ? 0 : 1;
    }

    if (!r.valid) {
        std::fprintf(stderr, "Not a valid DOS/Win16/PE executable: %s\n", fr::wide_to_utf8(path).c_str());
        return 1;
    }

    std::printf("File              : %s\n", fr::wide_to_utf8(r.path).c_str());
    std::printf("Classification    : %s (%d-bit)\n", fr::to_string(r.kind), r.bits);
    std::printf("Legacy Score      : %d / 100\n", r.legacy_score);
    std::printf("Subsystem Version : %u.%u\n", r.major_subsys_ver, r.minor_subsys_ver);
    std::printf("Manifest          : %s (DPI=%s, ComCtl32v6=%s)\n",
                r.has_manifest ? "Yes" : "No",
                r.has_dpi_manifest ? "Yes" : "No",
                r.has_comctl_v6 ? "Yes" : "No");
    std::printf("Signed            : %s\n", r.is_signed ? "Yes" : "No");
    std::printf("Status            : Patched=%s, Proxy=%s\n",
                r.is_already_patched ? "Yes" : "No",
                r.has_proxy_deployed ? "Yes" : "No");
    if (!r.reasons.empty()) {
        std::printf("Reasons:\n");
        for (const auto& s : r.reasons) std::printf("  - %s\n", s.c_str());
    }
    return 0;
}

int cmd_scan(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "Usage: fastredirect scan <dir | --installed> [--min-score N] [--max-depth N] [--json]\n");
        return 2;
    }

    bool installed = false;
    std::wstring dir;
    int min_score = 20;
    int max_depth = 5;
    bool as_json = false;

    for (int i = 2; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--installed") installed = true;
        else if (a == L"--json") as_json = true;
        else if (a == L"--min-score" && i + 1 < argc) min_score = _wtoi(argv[++i]);
        else if (a == L"--max-depth" && i + 1 < argc) max_depth = _wtoi(argv[++i]);
        else if (dir.empty()) dir = a;
    }

    auto results = installed ? fr::scan_installed_apps(min_score)
                             : fr::scan_directory(dir, true, max_depth, min_score);

    if (as_json) {
        fr::Json arr = fr::Json::array();
        for (const auto& r : results) arr.push_back(r.to_json());
        std::printf("%s\n", arr.dump(2).c_str());
        return 0;
    }

    std::printf("Found %zu legacy candidate(s):\n", results.size());
    std::printf("%-5s %-17s %-4s %-8s %s\n", "SCORE", "TYPE", "BITS", "STATUS", "PATH");
    std::printf("--------------------------------------------------------------------------------\n");
    for (const auto& r : results) {
        const char* status = r.is_already_patched ? "PATCHED"
                           : r.has_proxy_deployed ? "WRAPPED"
                           : r.is_signed ? "SIGNED" : "CLEAN";
        std::printf("%-5d %-17s %-4d %-8s %s\n",
                    r.legacy_score, fr::to_string(r.kind), r.bits, status,
                    fr::wide_to_utf8(r.path).c_str());
    }
    return 0;
}

int cmd_launch(int argc, wchar_t** argv, bool ifeo_mode) {
    if (argc < 3) {
        std::fprintf(stderr, "Usage: fastredirect launch <exe> [options/args...]\n");
        return 2;
    }

    fr::LaunchOptions opts;
    opts.ifeo_mode = ifeo_mode;
    opts.runtime_dir = fr::get_module_dir_w();

    for (int i = 2; i < argc; ++i) {
        std::wstring a = argv[i];
        if (opts.exe_path.empty() && a.rfind(L"--", 0) != 0) {
            opts.exe_path = a;
        } else if (a == L"--backend" && i + 1 < argc) {
            opts.env_backend = fr::wide_to_utf8(argv[++i]);
        } else if (a == L"--backdrop" && i + 1 < argc) {
            opts.env_backdrop = fr::wide_to_utf8(argv[++i]);
        } else if (a == L"--smart-dark" && i + 1 < argc) {
            opts.env_smart_dark = fr::wide_to_utf8(argv[++i]);
        } else if (a == L"--force-xp-chrome") {
            opts.env_force_xp_chrome = true;
        } else if (a == L"--wait") {
            opts.wait_for_exit = true;
        } else {
            if (!opts.arguments.empty()) opts.arguments += L" ";
            opts.arguments += a;
        }
    }

    auto info = fr::inspect_binary(opts.exe_path);
    if (info.valid && (info.kind == fr::BinaryKind::Dos16 || info.kind == fr::BinaryKind::Win16)) {
        auto cfg = fr::GlobalConfig::load_for_current_process(opts.runtime_dir);
        auto dr = fr::launch_legacy_16bit(opts.exe_path, opts.arguments, cfg, opts.runtime_dir);
        std::printf("%s\n", dr.message.c_str());
        return dr.ok ? 0 : 1;
    }

    if (info.valid && info.kind == fr::BinaryKind::Win32Console && !ifeo_mode) {
        auto cfg = fr::GlobalConfig::load_for_current_process(opts.runtime_dir);
        fr::ConsoleRunOptions copts;
        copts.exe_path = opts.exe_path;
        copts.arguments = opts.arguments;
        copts.profile = cfg.resolve_for_exe(opts.exe_path);
        if (!opts.env_backend.empty()) copts.profile.backend = fr::parse_backend(opts.env_backend);
        if (!opts.env_backdrop.empty()) copts.profile.backdrop = fr::parse_backdrop(opts.env_backdrop);
        if (opts.env_force_xp_chrome) copts.profile.force_xp_chrome = true;
        return fr::run_gpu_console(copts);
    }

    auto lr = fr::launch_and_inject(opts);
    if (!ifeo_mode) {
        std::printf("%s\n", lr.message.c_str());
    }
    if (!lr.ok) return 1;
    return opts.wait_for_exit ? static_cast<int>(lr.exit_code) : 0;
}

int cmd_console(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "Usage: fastredirect console <exe> [args...] [--backend ...] [--auto-exit-ms N]\n");
        return 2;
    }
    auto cfg = fr::GlobalConfig::load_for_current_process(fr::get_module_dir_w());
    fr::ConsoleRunOptions copts;
    copts.exe_path = argv[2];
    copts.profile = cfg.resolve_for_exe(copts.exe_path);

    for (int i = 3; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--backend" && i + 1 < argc) {
            copts.profile.backend = fr::parse_backend(fr::wide_to_utf8(argv[++i]));
        } else if (a == L"--backdrop" && i + 1 < argc) {
            copts.profile.backdrop = fr::parse_backdrop(fr::wide_to_utf8(argv[++i]));
        } else if (a == L"--force-xp-chrome") {
            copts.profile.force_xp_chrome = true;
        } else if (a == L"--crt") {
            copts.profile.console_crt_shader = true;
        } else if (a == L"--auto-exit-ms" && i + 1 < argc) {
            copts.auto_exit_ms = _wtoi(argv[++i]);
        } else if (a.rfind(L"--auto-exit-ms=", 0) == 0) {
            copts.auto_exit_ms = _wtoi(a.c_str() + 15);
        } else {
            if (!copts.arguments.empty()) copts.arguments += L" ";
            copts.arguments += a;
        }
    }
    return fr::run_gpu_console(copts);
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        print_usage();
        return 0;
    }

    std::wstring cmd = fr::to_lower_w(argv[1]);
    if (cmd == L"info") return cmd_info();
    if (cmd == L"inspect") return cmd_inspect(argc, argv);
    if (cmd == L"scan") return cmd_scan(argc, argv);
    if (cmd == L"launch") return cmd_launch(argc, argv, false);
    if (cmd == L"--ifeo-launch") return cmd_launch(argc, argv, true);
    if (cmd == L"console") return cmd_console(argc, argv);

    if (cmd == L"wrap" && argc >= 3) {
        std::string msg;
        bool ok = fr::deploy_proxy_wrapper(argv[2], fr::get_module_dir_w(), msg);
        std::printf("%s\n", msg.c_str());
        return ok ? 0 : 1;
    }
    if (cmd == L"unwrap" && argc >= 3) {
        std::string msg;
        bool ok = fr::remove_proxy_wrapper(argv[2], msg);
        std::printf("%s\n", msg.c_str());
        return ok ? 0 : 1;
    }
    if (cmd == L"patch" && argc >= 3) {
        fr::PatchOptions popts;
        popts.runtime_dir = fr::get_module_dir_w();
        for (int i = 3; i < argc; ++i) {
            std::wstring a = argv[i];
            if (a == L"--no-manifest") popts.inject_manifest = false;
            else if (a == L"--force-signed") popts.force_signed = true;
        }
        auto pr = fr::patch_executable(argv[2], popts);
        std::printf("%s\n", pr.message.c_str());
        return pr.ok ? 0 : 1;
    }
    if (cmd == L"unpatch" && argc >= 3) {
        auto pr = fr::unpatch_executable(argv[2]);
        std::printf("%s\n", pr.message.c_str());
        return pr.ok ? 0 : 1;
    }
    if (cmd == L"ifeo" && argc >= 3) {
        std::wstring sub = fr::to_lower_w(argv[2]);
        std::string msg;
        if (sub == L"add" && argc >= 4) {
            bool ok = fr::ifeo_register(argv[3], fr::get_exe_path_w(), msg);
            std::printf("%s\n", msg.c_str());
            return ok ? 0 : 1;
        }
        if (sub == L"remove" && argc >= 4) {
            bool ok = fr::ifeo_unregister(argv[3], msg);
            std::printf("%s\n", msg.c_str());
            return ok ? 0 : 1;
        }
        if (sub == L"list") {
            auto items = fr::ifeo_list_registered();
            std::printf("IFEO registered applications (%zu):\n", items.size());
            for (const auto& s : items) std::printf("  - %s\n", fr::wide_to_utf8(s).c_str());
            return 0;
        }
    }
    if (cmd == L"init-config") {
        std::wstring dst = (argc >= 3) ? argv[2] : (fr::get_module_dir_w() + L"\\fastredirect.json");
        fr::GlobalConfig cfg;
        if (cfg.save_to_file(dst)) {
            std::printf("Wrote default configuration to %s\n", fr::wide_to_utf8(dst).c_str());
            return 0;
        }
        std::fprintf(stderr, "Failed to write configuration file.\n");
        return 1;
    }

    print_usage();
    return 2;
}

#ifdef __MINGW32__
#include <shellapi.h>
int main() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int rc = wmain(argc, argv);
    if (argv) LocalFree(argv);
    return rc;
}
#endif
