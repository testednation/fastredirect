#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/console_renderer.h"
#include "fastredirect/downloader.h"
#include "fastredirect/injector.h"
#include "fastredirect/integrations.h"
#include "fastredirect/json.h"
#include "fastredirect/os_loader.h"
#include "fastredirect/pe_inspector.h"
#include "fastredirect/pe_patcher.h"
#include "fastredirect/shell_integration.h"
#include "fastredirect/ultrafind.h"
#include "fastredirect/ultrasearch.h"
#include "fastredirect/watchdog.h"
#include "fastredirect/watcher.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

void print_usage() {
    std::printf(
        "FastRedirect v" FR_VERSION_STRING " — Legacy Win32/DOS/Console GPU & Modern Styling Patcher/Wrapper\n"
        "Usage:\n"
        "  fastredirect info\n"
        "  fastredirect inspect <exe> [--json]\n"
        "  fastredirect scan <dir | --installed> [--min-score N] [--max-depth N] [--json]\n"
        "  fastredirect ultrafind [C:\\ | --all-drives | --everything | --best | --running | --shortcuts | --sync | --duplicates | <dir>]\n"
        "               [--min-score N] [--index FILE] [--no-save] [--json]\n"
        "  fastredirect ultrasearch \"<query>\" [--index FILE] [--limit N] [--stdout | --json]\n"
        "  fastredirect launch <exe> [args...] [--backend auto|dcomp|d2d7|d3d9|gdi_only]\n"
        "               [--theme win11_dark|mica_light|midnight_oled|solarized_dark|retro_aero|xp_luna_dark]\n"
        "               [--backdrop mica|mica_alt|acrylic|dark_solid|none]\n"
        "               [--smart-dark off|chrome_only|syscolor_only|syscolor_and_shader]\n"
        "               [--avx-redirect off|auto|emulate|spoof] [--avx-spoof]\n"
        "               [--fps N] [--ui-scale N] [--font-scale N] [--resizable-dialogs] [--modern-fonts]\n"
        "               [--force-xp-chrome] [--auto-install-companion] [--hud] [--wait]\n"
        "  fastredirect cpu-test              (verify AVX/AVX2/FMA/BMI/F16C/SSE4-to-SSE emulator)\n"
        "  fastredirect attach <pid | app.exe>  (hot-attach to already-running legacy app)\n"
        "  fastredirect try <pid | app.exe | --active> [--ui-scale N] [--font-scale N] [--modern-fonts] [--resizable-dialogs]\n"
        "  fastredirect make-permanent <exe> [--method proxy|patch|ifeo|watch]\n"
        "  fastredirect watch [--mode notify|auto-attach|rules-only] [--min-score N] [--dir <path>] [--duration-ms N] [--no-fs]\n"
        "  fastredirect watch always <app.exe> | ignore <app.exe> | list\n"
        "  fastredirect console <exe> [args...] [--backend ...] [--myterms] [--auto-exit-ms N]\n"
        "  fastredirect wrap <exe> | unwrap <exe>\n"
        "  fastredirect patch <exe> [--no-manifest] [--force-signed] | unpatch <exe>\n"
        "  fastredirect companions list | install <otvdm|dosbox|dgvoodoo2|everything|myterms|ultraview2|all> | remove <id>\n"
        "  fastredirect ultraview <exe>         (deploy bitness-matched UltraView2 bridge DLLs)\n"
        "  fastredirect dgvoodoo <exe> | undgvoodoo <exe>  (deploy/remove bitness-matched dgVoodoo2 DLLs)\n"
        "  fastredirect update [--download] [--installer]  (check/download latest GitLab release)\n"
        "  fastredirect shortcut <exe> [out.lnk] (create modernized Desktop shortcut)\n"
        "  fastredirect export-catalog <out.json> [--index FILE]\n"
        "  fastredirect profile export <app.exe> <out.frprofile.json> | import <in.frprofile.json> | presets\n"
        "  fastredirect shell register-menu | unregister-menu | register-uri | unregister-uri | status\n"
        "  fastredirect --uri \"fastredirect://launch?path=...\"\n"
        "  fastredirect watchdog reset [app.exe]\n"
        "  fastredirect ifeo add <app.exe> | remove <app.exe> | list\n"
        "  fastredirect init-config [path]\n"
    );
}

int cmd_info() {
    auto& os = fr::OsLoader::instance();
    os.ensure_shell_loaded();
    os.ensure_graphics_loaded();
    auto cpu = fr::detect_host_cpu_isa();

    std::printf("FastRedirect CLI v" FR_VERSION_STRING " (%d-bit)\n", static_cast<int>(sizeof(void*) * 8));
    std::printf("  Host OS          : %s (%lu.%lu build %lu, %s)\n",
                os.tier_name(),
                static_cast<unsigned long>(os.version.major),
                static_cast<unsigned long>(os.version.minor),
                static_cast<unsigned long>(os.version.build),
                os.version.is_64bit_os ? "64-bit OS" : "32-bit OS");
    std::printf("  Host CPU         : %s (%s)\n",
                cpu.brand.empty() ? "Unknown x86/x64" : cpu.brand.c_str(),
                cpu.vendor.c_str());
    std::printf("  Host CPU ISA     : %s\n", cpu.summary().c_str());
    std::printf("  AVX/AVX2->SSE    : %s\n",
                cpu.needs_avx_redirect()
                    ? "Recommended (host CPU lacks AVX/AVX2/FMA/BMI; VEH emulator ready)"
                    : "Standby (host CPU supports AVX2/FMA/BMI natively; --avx-redirect emulate/spoof available)");
    std::printf("  DComp + D2D 1.1  : %s\n", os.has_dcomp_d2d() ? "Available" : "Unavailable");
    std::printf("  Direct2D (Win7)  : %s\n", os.has_d2d_win7() ? "Available" : "Unavailable");
    std::printf("  Direct3D 9 (XP+) : %s\n", os.has_d3d9() ? "Available" : "Unavailable");
    std::printf("  DWM Mica (Win11) : %s\n", os.has_dwm_mica() ? "Available" : "Unavailable");
    std::printf("  HLSL Compiler    : %s\n", os.pD3DCompile ? "Available" : "CPU Fallback");
    std::printf("  ConPTY           : %s\n", os.has_conpty() ? "Available" : "Pipe Fallback");
    std::printf("  Explorer Submenu : %s\n", fr::ShellIntegration::is_explorer_context_menu_registered() ? "Registered" : "Not Registered");
    std::printf("  URI Protocol     : %s\n", fr::ShellIntegration::is_uri_protocol_registered() ? "Registered (fastredirect://)" : "Not Registered");

    auto cfg = fr::GlobalConfig::load_for_current_process(fr::get_module_dir_w());
    auto comps = fr::Integrations::detect_companions(cfg, fr::get_module_dir_w());
    std::printf("\nCompanion Integrations:\n");
    for (const auto& c : comps) {
        std::printf("  %-15s : [%s] %s\n", c.name.c_str(),
                    c.live_running ? "LIVE" : (c.available ? "READY" : "NONE"),
                    c.detail.c_str());
    }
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
    std::printf("Framework         : %s\n", fr::to_string(r.framework));
    std::printf("CPU ISA Detected  : %s", r.cpu_isa.summary().c_str());
    if (r.cpu_isa.vex_instruction_count > 0) {
        std::printf(" (%u VEX, %u 256-bit, %u FMA, %u BMI)",
                    r.cpu_isa.vex_instruction_count,
                    r.cpu_isa.vex256_instruction_count,
                    r.cpu_isa.fma_instruction_count,
                    r.cpu_isa.bmi_instruction_count);
    }
    std::printf("\n");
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
    bool auto_install_comp = false;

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
        } else if (a == L"--theme" && i + 1 < argc) {
            opts.env_theme = fr::wide_to_utf8(argv[++i]);
        } else if (a == L"--fps" && i + 1 < argc) {
            opts.env_fps_limit = _wtoi(argv[++i]);
        } else if (a == L"--force-xp-chrome") {
            opts.env_force_xp_chrome = true;
        } else if (a == L"--modern-fonts") {
            opts.env_modernize_fonts = true;
        } else if (a == L"--resizable-dialogs") {
            opts.env_resizable_dialogs = true;
        } else if (a == L"--ui-scale" && i + 1 < argc) {
            opts.env_ui_scale = static_cast<float>(_wtof(argv[++i]));
        } else if (a == L"--font-scale" && i + 1 < argc) {
            opts.env_font_scale = static_cast<float>(_wtof(argv[++i]));
        } else if (a == L"--avx-redirect" && i + 1 < argc) {
            opts.env_cpu_isa_redirect = fr::wide_to_utf8(argv[++i]);
        } else if (a == L"--avx-spoof") {
            opts.env_cpu_isa_redirect = "spoof";
        } else if (a == L"--auto-install-companion") {
            auto_install_comp = true;
        } else if (a == L"--hud") {
            opts.env_show_hud = true;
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
        if (!dr.ok && auto_install_comp) {
            std::string cid = (info.kind == fr::BinaryKind::Dos16) ? "dosbox" : "otvdm";
            std::printf("Companion missing; downloading %s inline...\n", cid.c_str());
            std::string imsg;
            if (fr::CompanionManager::install_companion(cid, cfg, fr::GlobalConfig::default_user_config_path(), nullptr, imsg)) {
                std::printf("%s\n", imsg.c_str());
                dr = fr::launch_legacy_16bit(opts.exe_path, opts.arguments, cfg, opts.runtime_dir);
            } else {
                std::fprintf(stderr, "%s\n", imsg.c_str());
            }
        }
        std::printf("%s\n", dr.message.c_str());
        return dr.ok ? 0 : 1;
    }

    // If launching a console app with AVX/AVX2-to-SSE redirect explicitly enabled (or on an SSE-only CPU
    // targeting an AVX binary), inject fr_runtime directly instead of diverting to the GPU console wrapper.
    bool want_direct_avx_inject = false;
    if (!opts.env_cpu_isa_redirect.empty()) {
        auto m = fr::parse_cpu_isa_redirect(opts.env_cpu_isa_redirect);
        if (m == fr::CpuIsaRedirectMode::Emulate || m == fr::CpuIsaRedirectMode::EmulateAndSpoof) {
            want_direct_avx_inject = true;
        }
    } else if (info.valid && info.cpu_isa.requires_newer_than_sse2() && fr::detect_host_cpu_isa().needs_avx_redirect()) {
        want_direct_avx_inject = true;
    }

    if (info.valid && info.kind == fr::BinaryKind::Win32Console && !ifeo_mode && !want_direct_avx_inject) {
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

int cmd_ultrafind(int argc, wchar_t** argv) {
    std::wstring target = L"C:\\";
    bool target_set = false;
    bool all_drives = false;
    bool running = false;
    bool use_everything = false;
    bool use_best = false;
    bool do_shortcuts = false;
    bool do_sync = false;
    bool do_dups = false;
    bool save_idx = true;
    bool as_json = false;
    std::wstring idx_path = fr::UltraFindEngine::default_index_path();
    fr::UltraFindOptions opts;

    for (int i = 2; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--all-drives") all_drives = true;
        else if (a == L"--running") running = true;
        else if (a == L"--everything") use_everything = true;
        else if (a == L"--best") use_best = true;
        else if (a == L"--shortcuts") do_shortcuts = true;
        else if (a == L"--sync") do_sync = true;
        else if (a == L"--duplicates") do_dups = true;
        else if (a == L"--no-save") save_idx = false;
        else if (a == L"--json") as_json = true;
        else if (a == L"--min-score" && i + 1 < argc) opts.min_score = _wtoi(argv[++i]);
        else if (a == L"--max-depth" && i + 1 < argc) opts.max_depth = _wtoi(argv[++i]);
        else if (a == L"--index" && i + 1 < argc) idx_path = argv[++i];
        else if (!target_set && a.rfind(L"--", 0) != 0) { target = a; target_set = true; }
    }

    if (do_dups) {
        std::vector<fr::UltraFindEntry> entries;
        if (!fr::UltraFindEngine::load_index(idx_path, entries)) {
            std::fprintf(stderr, "Index not found at %s.\n", fr::wide_to_utf8(idx_path).c_str());
            return 1;
        }
        auto groups = fr::UltraFindEngine::find_duplicates(entries);
        std::printf("Found %zu duplicate executable group(s) across %zu indexed apps:\n",
                    groups.size(), entries.size());
        size_t shown = groups.size() > 30 ? 30 : groups.size();
        for (size_t i = 0; i < shown; ++i) {
            const auto& g = groups[i];
            std::printf("  [%zu copies, %llu KB each] %s\n",
                        g.entry_indices.size(),
                        static_cast<unsigned long long>(g.file_size / 1024),
                        g.filename.c_str());
            for (size_t idx : g.entry_indices) {
                std::printf("      - %s\n", fr::wide_to_utf8(entries[idx].info.path).c_str());
            }
        }
        return 0;
    }

    fr::UltraFindStats st;
    std::vector<fr::UltraFindEntry> entries;
    if (do_sync) {
        fr::UltraFindEngine::load_index(idx_path, entries);
        fr::UltraFindEngine::sync_usn_deltas(entries, idx_path, opts, &st);
        std::printf("USN Delta Sync [%s]: +%llu added, -%llu removed, %zu total in %.1f ms\n",
                    st.method.c_str(), static_cast<unsigned long long>(st.deltas_added),
                    static_cast<unsigned long long>(st.deltas_removed),
                    entries.size(), st.elapsed_ms);
        return 0;
    } else if (running) {
        entries = fr::UltraFindEngine::scan_running_processes(&st);
    } else if (do_shortcuts) {
        entries = fr::UltraFindEngine::scan_shortcuts(opts, &st);
    } else if (use_everything) {
        entries = fr::UltraFindEngine::scan_via_everything(opts, &st);
    } else if (use_best) {
        entries = fr::UltraFindEngine::scan_best_available(opts, &st);
    } else if (all_drives) {
        entries = fr::UltraFindEngine::scan_all_fixed_drives(opts, &st);
    } else {
        entries = fr::UltraFindEngine::scan_volume(target, opts, &st);
    }

    if (save_idx && !entries.empty()) {
        fr::UltraFindEngine::save_index(idx_path, entries);
    }

    if (as_json) {
        fr::Json root = fr::Json::object();
        root["method"] = st.method;
        root["used_mft"] = st.used_mft;
        root["total_records"] = static_cast<int64_t>(st.total_records);
        root["exes_found"] = static_cast<int64_t>(st.exes_found);
        root["exes_indexed"] = static_cast<int64_t>(st.exes_indexed);
        root["elapsed_ms"] = st.elapsed_ms;
        root["index_path"] = fr::wide_to_utf8(idx_path);
        fr::Json arr = fr::Json::array();
        for (const auto& e : entries) arr.push_back(e.info.to_json());
        root["results"] = std::move(arr);
        std::printf("%s\n", root.dump(2).c_str());
        return 0;
    }

    std::printf("UltraFind [%s] scanned %llu records -> %zu indexed in %.1f ms\n",
                st.method.c_str(), static_cast<unsigned long long>(st.total_records),
                entries.size(), st.elapsed_ms);
    if (save_idx && !entries.empty()) {
        std::printf("Index saved: %s\n", fr::wide_to_utf8(idx_path).c_str());
    }
    std::printf("%-5s %-17s %-4s %-8s %s\n", "SCORE", "TYPE", "BITS", "STATUS", "PATH");
    std::printf("--------------------------------------------------------------------------------\n");
    size_t shown = entries.size() > 50 ? 50 : entries.size();
    for (size_t i = 0; i < shown; ++i) {
        const auto& r = entries[i].info;
        const char* status = r.is_already_patched ? "PATCHED"
                           : r.has_proxy_deployed ? "WRAPPED"
                           : r.is_signed ? "SIGNED" : "CLEAN";
        std::printf("%-5d %-17s %-4d %-8s %s\n",
                    r.legacy_score, fr::to_string(r.kind), r.bits, status,
                    fr::wide_to_utf8(r.path).c_str());
    }
    if (entries.size() > shown) {
        std::printf("... and %zu more (use 'fastredirect ultrasearch \"<query>\"' to filter)\n",
                    entries.size() - shown);
    }
    return 0;
}

int cmd_ultrasearch(int argc, wchar_t** argv) {
    std::wstring query_w;
    std::wstring idx_path = fr::UltraFindEngine::default_index_path();
    size_t limit = 100;
    bool as_json = false;
    bool as_stdout = false;

    for (int i = 2; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--index" && i + 1 < argc) idx_path = argv[++i];
        else if (a == L"--limit" && i + 1 < argc) limit = static_cast<size_t>(_wtoi(argv[++i]));
        else if (a == L"--json") as_json = true;
        else if (a == L"--stdout") as_stdout = true;
        else {
            if (!query_w.empty()) query_w += L" ";
            query_w += a;
        }
    }

    std::vector<fr::UltraFindEntry> entries;
    fr::UltraFindStats load_st;
    if (!fr::UltraFindEngine::load_index(idx_path, entries, &load_st)) {
        std::fprintf(stderr, "Index not found at %s. Run 'fastredirect ultrafind C:\\' first.\n",
                     fr::wide_to_utf8(idx_path).c_str());
        return 1;
    }

    auto res = fr::UltraSearchEngine::query(entries, fr::wide_to_utf8(query_w), limit);
    if (as_stdout) {
        for (size_t idx : res.matched_indices) {
            std::printf("%s\n", fr::wide_to_utf8(entries[idx].info.path).c_str());
        }
        return 0;
    }
    if (as_json) {
        fr::Json root = fr::Json::object();
        root["query"] = fr::wide_to_utf8(query_w);
        root["elapsed_ms"] = res.elapsed_ms;
        root["total_indexed"] = static_cast<int64_t>(res.total_scanned);
        fr::Json arr = fr::Json::array();
        for (size_t idx : res.matched_indices) arr.push_back(entries[idx].info.to_json());
        root["matches"] = std::move(arr);
        std::printf("%s\n", root.dump(2).c_str());
        return 0;
    }

    std::printf("UltraSearch: %zu match(es) across %zu indexed apps in %.3f ms (index loaded in %.1f ms)\n",
                res.matched_indices.size(), res.total_scanned, res.elapsed_ms, load_st.elapsed_ms);
    std::printf("%-5s %-17s %-4s %-8s %s\n", "SCORE", "TYPE", "BITS", "STATUS", "PATH");
    std::printf("--------------------------------------------------------------------------------\n");
    for (size_t idx : res.matched_indices) {
        const auto& r = entries[idx].info;
        const char* status = r.is_already_patched ? "PATCHED"
                           : r.has_proxy_deployed ? "WRAPPED"
                           : r.is_signed ? "SIGNED" : "CLEAN";
        std::printf("%-5d %-17s %-4d %-8s %s\n",
                    r.legacy_score, fr::to_string(r.kind), r.bits, status,
                    fr::wide_to_utf8(r.path).c_str());
    }
    return 0;
}

int cmd_console(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "Usage: fastredirect console <exe> [args...] [--backend ...] [--myterms] [--auto-exit-ms N]\n");
        return 2;
    }
    std::wstring rt_dir = fr::get_module_dir_w();
    auto cfg = fr::GlobalConfig::load_for_current_process(rt_dir);
    fr::ConsoleRunOptions copts;
    copts.exe_path = argv[2];
    copts.profile = cfg.resolve_for_exe(copts.exe_path);
    bool force_myterms = copts.profile.use_myterms_console;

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
        } else if (a == L"--myterms") {
            force_myterms = true;
        } else if (a == L"--auto-exit-ms" && i + 1 < argc) {
            copts.auto_exit_ms = _wtoi(argv[++i]);
        } else if (a.rfind(L"--auto-exit-ms=", 0) == 0) {
            copts.auto_exit_ms = _wtoi(a.c_str() + 15);
        } else {
            if (!copts.arguments.empty()) copts.arguments += L" ";
            copts.arguments += a;
        }
    }
    if (force_myterms && copts.auto_exit_ms == 0) {
        std::string msg;
        if (fr::Integrations::launch_in_myterms(copts.exe_path, copts.arguments, cfg, rt_dir, msg)) {
            std::printf("%s\n", msg.c_str());
            return 0;
        }
    }
    return fr::run_gpu_console(copts);
}

int cmd_uri(const std::wstring& uri_w) {
    auto parsed = fr::ShellIntegration::parse_uri(fr::wide_to_utf8(uri_w));
    if (!parsed.valid) {
        std::fprintf(stderr, "Invalid fastredirect:// URI: %s\n", fr::wide_to_utf8(uri_w).c_str());
        return 2;
    }
    if (parsed.action == "launch") {
        auto it = parsed.params.find("path");
        if (it == parsed.params.end() || it->second.empty()) {
            std::fprintf(stderr, "URI missing 'path' parameter.\n");
            return 2;
        }
        fr::LaunchOptions opts;
        opts.exe_path = fr::utf8_to_wide(it->second);
        opts.runtime_dir = fr::get_module_dir_w();
        if (parsed.params.count("backend")) opts.env_backend = parsed.params["backend"];
        if (parsed.params.count("backdrop")) opts.env_backdrop = parsed.params["backdrop"];
        if (parsed.params.count("theme")) opts.env_theme = parsed.params["theme"];
        if (parsed.params.count("smart_dark")) opts.env_smart_dark = parsed.params["smart_dark"];
        if (parsed.params.count("hud") && parsed.params["hud"] == "1") opts.env_show_hud = true;
        if (parsed.params.count("fps")) opts.env_fps_limit = std::atoi(parsed.params["fps"].c_str());
        auto lr = fr::launch_and_inject(opts);
        std::printf("%s\n", lr.message.c_str());
        return lr.ok ? 0 : 1;
    }
    if (parsed.action == "inspect") {
        auto it = parsed.params.find("path");
        if (it == parsed.params.end()) return 2;
        auto r = fr::inspect_binary(fr::utf8_to_wide(it->second));
        std::printf("%s\n", r.to_json().dump(2).c_str());
        return r.valid ? 0 : 1;
    }
    if (parsed.action == "search") {
        std::string q = parsed.params.count("q") ? parsed.params["q"] : "";
        std::vector<fr::UltraFindEntry> entries;
        if (!fr::UltraFindEngine::load_index(fr::UltraFindEngine::default_index_path(), entries)) return 1;
        auto res = fr::UltraSearchEngine::query(entries, q, 100);
        for (size_t idx : res.matched_indices) {
            std::printf("%s\n", fr::wide_to_utf8(entries[idx].info.path).c_str());
        }
        return 0;
    }
    std::fprintf(stderr, "Unsupported URI action: %s\n", parsed.action.c_str());
    return 2;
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
    if (cmd == L"ultrafind" || cmd == L"ufind") return cmd_ultrafind(argc, argv);
    if (cmd == L"ultrasearch" || cmd == L"usearch" || cmd == L"search") return cmd_ultrasearch(argc, argv);
    if (cmd == L"launch") return cmd_launch(argc, argv, false);
    if (cmd == L"attach" && argc >= 3) {
        std::wstring target = argv[2];
        DWORD pid = static_cast<DWORD>(_wtoi(target.c_str()));
        if (pid == 0) pid = fr::find_running_pid_by_name(target);
        if (pid == 0) {
            std::fprintf(stderr, "No running process found matching '%s'.\n", fr::wide_to_utf8(target).c_str());
            return 1;
        }
        std::string msg;
        bool ok = fr::attach_to_running_process(pid, fr::get_module_dir_w(), msg);
        std::printf("%s\n", msg.c_str());
        return ok ? 0 : 1;
    }
    if (cmd == L"try" && argc >= 3) {
        std::wstring rt_dir = fr::get_module_dir_w();
        DWORD pid = 0;
        std::wstring target_exe;
        fr::AppProfile try_prof = fr::GlobalConfig::load_for_current_process(rt_dir).defaults;
        bool any_override = false;

        std::wstring first = argv[2];
        if (first == L"--active") {
            fr::ActiveWindowTarget fg;
            if (!fr::get_foreground_window_target(fg)) {
                std::fprintf(stderr, "No hookable active foreground window found.\n");
                return 1;
            }
            pid = fg.pid;
            target_exe = fg.exe_path;
        } else {
            pid = static_cast<DWORD>(_wtoi(first.c_str()));
            if (pid == 0) pid = fr::find_running_pid_by_name(first);
            if (pid == 0) {
                std::fprintf(stderr, "No running process found matching '%s'.\n", fr::wide_to_utf8(first).c_str());
                return 1;
            }
            for (const auto& w : fr::enumerate_hookable_windows()) {
                if (w.pid == pid) { target_exe = w.exe_path; break; }
            }
        }

        for (int i = 3; i < argc; ++i) {
            std::wstring a = argv[i];
            if (a == L"--ui-scale" && i + 1 < argc) { try_prof.ui_scale = static_cast<float>(_wtof(argv[++i])); any_override = true; }
            else if (a == L"--font-scale" && i + 1 < argc) { try_prof.font_scale = static_cast<float>(_wtof(argv[++i])); any_override = true; }
            else if (a == L"--modern-fonts") { try_prof.modernize_fonts = true; any_override = true; }
            else if (a == L"--resizable-dialogs") { try_prof.resizable_dialogs = true; any_override = true; }
            else if (a == L"--hud") { try_prof.show_hud = true; any_override = true; }
            else if (a == L"--theme" && i + 1 < argc) { try_prof.theme_pack = fr::parse_theme_pack(fr::wide_to_utf8(argv[++i])); any_override = true; }
        }
        if (any_override && !target_exe.empty()) {
            auto cfg = fr::GlobalConfig::load_for_current_process(rt_dir);
            cfg.apps[fr::to_lower_a(fr::wide_to_utf8(fr::get_filename_w(target_exe)))] = try_prof;
            cfg.save_to_file(fr::GlobalConfig::default_user_config_path());
        }
        std::string msg;
        bool ok = fr::attach_to_running_process(pid, rt_dir, msg);
        std::printf("%s\n", msg.c_str());
        if (ok && !target_exe.empty()) {
            std::printf("Tip: Press Ctrl+Shift+F12 (Tweaker, [P]=Make Permanent) or run:\n  fastredirect make-permanent \"%s\"\n",
                        fr::wide_to_utf8(target_exe).c_str());
        }
        return ok ? 0 : 1;
    }
    if (cmd == L"make-permanent" && argc >= 3) {
        std::wstring target = argv[2];
        std::string method = "proxy";
        for (int i = 3; i < argc; ++i) {
            if (std::wstring(argv[i]) == L"--method" && i + 1 < argc) {
                method = fr::wide_to_utf8(argv[++i]);
            }
        }
        std::string msg;
        bool ok = fr::make_app_permanent(target, method, fr::get_module_dir_w(), fr::get_exe_path_w(), msg);
        std::printf("%s\n", msg.c_str());
        return ok ? 0 : 1;
    }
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
    if (cmd == L"ultraview" && argc >= 3) {
        std::wstring rt_dir = fr::get_module_dir_w();
        auto cfg = fr::GlobalConfig::load_for_current_process(rt_dir);
        std::string msg;
        bool ok = fr::Integrations::deploy_ultraview2_bridge(argv[2], rt_dir, cfg, msg);
        std::printf("%s\n", msg.c_str());
        return ok ? 0 : 1;
    }
    if (cmd == L"dgvoodoo" && argc >= 3) {
        std::wstring rt_dir = fr::get_module_dir_w();
        auto cfg = fr::GlobalConfig::load_for_current_process(rt_dir);
        std::string msg;
        bool ok = fr::Integrations::deploy_dgvoodoo2_bridge(argv[2], rt_dir, cfg, msg);
        std::printf("%s\n", msg.c_str());
        return ok ? 0 : 1;
    }
    if (cmd == L"undgvoodoo" && argc >= 3) {
        std::string msg;
        bool ok = fr::Integrations::remove_dgvoodoo2_bridge(argv[2], msg);
        std::printf("%s\n", msg.c_str());
        return ok ? 0 : 1;
    }
    if (cmd == L"companions") {
        std::wstring sub = (argc >= 3) ? fr::to_lower_w(argv[2]) : L"list";
        std::wstring rt_dir = fr::get_module_dir_w();
        auto cfg = fr::GlobalConfig::load_for_current_process(rt_dir);
        if (sub == L"list") {
            auto detected = fr::Integrations::detect_companions(cfg, rt_dir);
            std::printf("Installable Companions (stored in %s):\n",
                        fr::wide_to_utf8(fr::CompanionManager::companions_root_dir()).c_str());
            std::printf("  %-12s %-18s %-8s %s\n", "ID", "NAME", "STATUS", "DESCRIPTION / PATH");
            std::printf("  ----------------------------------------------------------------------------\n");
            for (const auto& item : fr::CompanionManager::catalog()) {
                std::string st = "MISSING";
                std::string extra = item.description;
                for (const auto& d : detected) {
                    if (d.id == item.id && d.available) {
                        st = d.live_running ? "LIVE" : "READY";
                        extra = fr::wide_to_utf8(d.path);
                        break;
                    }
                }
                std::printf("  %-12s %-18s %-8s %s\n", item.id.c_str(), item.name.c_str(), st.c_str(), extra.c_str());
            }
            return 0;
        }
        if (sub == L"install" && argc >= 4) {
            std::string target = fr::to_lower_a(fr::wide_to_utf8(argv[3]));
            std::vector<std::string> ids;
            if (target == "all") {
                for (const auto& c : fr::CompanionManager::catalog()) ids.push_back(c.id);
            } else {
                ids.push_back(target);
            }
            int errs = 0;
            for (const auto& cid : ids) {
                std::printf("Installing companion '%s'...\n", cid.c_str());
                std::string msg;
                uint64_t last_mb = 0;
                auto cb = [&](const fr::DownloadProgress& p) {
                    if (p.stage == "downloading" && p.bytes_done / (1024 * 1024) > last_mb) {
                        last_mb = p.bytes_done / (1024 * 1024);
                        if (p.bytes_total > 0) {
                            std::printf("  downloading %.1f / %.1f MB...\n",
                                        p.bytes_done / 1048576.0, p.bytes_total / 1048576.0);
                        } else {
                            std::printf("  downloading %.1f MB...\n", p.bytes_done / 1048576.0);
                        }
                        std::fflush(stdout);
                    }
                };
                if (fr::CompanionManager::install_companion(cid, cfg, fr::GlobalConfig::default_user_config_path(), cb, msg)) {
                    std::printf("[OK] %s\n", msg.c_str());
                } else {
                    std::fprintf(stderr, "[ERR] %s\n", msg.c_str());
                    ++errs;
                }
            }
            return errs == 0 ? 0 : 1;
        }
        if (sub == L"remove" && argc >= 4) {
            std::string msg;
            bool ok = fr::CompanionManager::remove_companion(
                fr::wide_to_utf8(argv[3]), cfg, fr::GlobalConfig::default_user_config_path(), msg);
            std::printf("%s\n", msg.c_str());
            return ok ? 0 : 1;
        }
    }
    if (cmd == L"watch") {
        std::wstring rt_dir = fr::get_module_dir_w();
        auto cfg = fr::GlobalConfig::load_for_current_process(rt_dir);
        std::wstring sub = (argc >= 3) ? fr::to_lower_w(argv[2]) : L"";
        if (sub == L"list") {
            std::printf("Watch Mode      : %s (min-score=%d)\n", cfg.watch_mode.c_str(), cfg.watch_min_score);
            std::printf("Always Attach   : %zu rule(s)\n", cfg.watch_always.size());
            for (const auto& s : cfg.watch_always) std::printf("  + %s\n", s.c_str());
            std::printf("Ignored Apps    : %zu rule(s)\n", cfg.watch_ignore.size());
            for (const auto& s : cfg.watch_ignore) std::printf("  - %s\n", s.c_str());
            return 0;
        }
        if ((sub == L"always" || sub == L"ignore") && argc >= 4) {
            std::string app = fr::to_lower_a(fr::wide_to_utf8(fr::get_filename_w(argv[3])));
            auto& target_vec = (sub == L"always") ? cfg.watch_always : cfg.watch_ignore;
            auto& other_vec = (sub == L"always") ? cfg.watch_ignore : cfg.watch_always;
            other_vec.erase(std::remove(other_vec.begin(), other_vec.end(), app), other_vec.end());
            if (std::find(target_vec.begin(), target_vec.end(), app) == target_vec.end()) {
                target_vec.push_back(app);
            }
            cfg.save_to_file(fr::GlobalConfig::default_user_config_path());
            std::printf("Added '%s' to watch_%s rules (%s)\n", app.c_str(),
                        sub == L"always" ? "always" : "ignore",
                        fr::wide_to_utf8(fr::GlobalConfig::default_user_config_path()).c_str());
            return 0;
        }

        fr::WatchOptions wopts;
        wopts.mode = fr::parse_watch_mode(cfg.watch_mode);
        wopts.min_score = cfg.watch_min_score;
        wopts.runtime_dir = rt_dir;
        wopts.watch_always = cfg.watch_always;
        wopts.watch_ignore = cfg.watch_ignore;
        int duration_ms = 0; // 0 = run until Ctrl+C
        for (int i = 2; i < argc; ++i) {
            std::wstring a = argv[i];
            if (a == L"--mode" && i + 1 < argc) wopts.mode = fr::parse_watch_mode(fr::wide_to_utf8(argv[++i]));
            else if (a == L"--min-score" && i + 1 < argc) wopts.min_score = _wtoi(argv[++i]);
            else if (a == L"--dir" && i + 1 < argc) wopts.extra_dirs.push_back(argv[++i]);
            else if (a == L"--duration-ms" && i + 1 < argc) duration_ms = _wtoi(argv[++i]);
            else if (a == L"--no-fs") wopts.watch_install_dirs = false;
            else if (a == L"--no-proc") wopts.watch_processes = false;
        }

        std::printf("FastRedirect Live Watcher started (mode=%s, min-score=%d, proc=%d, fs=%d)...\n",
                    fr::to_string(wopts.mode), wopts.min_score,
                    wopts.watch_processes ? 1 : 0, wopts.watch_install_dirs ? 1 : 0);
        std::fflush(stdout);

        fr::ProgramWatcher watcher;
        watcher.start(wopts, [](const fr::WatchEvent& ev) {
            const char* tag = (ev.kind == fr::WatchEvent::Kind::ProcessLaunched) ? "PROC" : "INSTALL";
            std::printf("[%s] pid=%lu score=%d bits=%d %s | %s\n",
                        tag, static_cast<unsigned long>(ev.pid), ev.info.legacy_score, ev.info.bits,
                        fr::wide_to_utf8(ev.exe_path).c_str(), ev.action_message.c_str());
            std::fflush(stdout);
        });
        if (duration_ms > 0) {
            Sleep(static_cast<DWORD>(duration_ms));
        } else {
            while (watcher.is_running()) Sleep(500);
        }
        watcher.stop();
        return 0;
    }
    if (cmd == L"update") {
        bool do_download = false;
        bool prefer_installer = false;
        for (int i = 2; i < argc; ++i) {
            std::wstring a = argv[i];
            if (a == L"--download") do_download = true;
            else if (a == L"--installer") { do_download = true; prefer_installer = true; }
        }
        auto res = fr::Updater::check_for_update();
        std::printf("%s\n", res.message.c_str());
        if (!res.ok) return 1;
        if (!res.release_url.empty()) std::printf("  Release URL : %s\n", res.release_url.c_str());
        if (!res.portable_url.empty()) std::printf("  Portable    : %s\n", res.portable_url.c_str());
        if (!res.installer_url.empty()) std::printf("  Installer   : %s\n", res.installer_url.c_str());
        if (do_download) {
            std::wstring saved;
            std::string msg;
            bool ok = fr::Updater::download_update(res, prefer_installer, saved, nullptr, msg);
            std::printf("%s\n", msg.c_str());
            return ok ? 0 : 1;
        }
        return 0;
    }
    if (cmd == L"shortcut" && argc >= 3) {
        std::wstring out_lnk = (argc >= 4 && std::wstring(argv[3]).rfind(L"--", 0) != 0) ? argv[3] : L"";
        std::wstring extra;
        for (int i = (out_lnk.empty() ? 3 : 4); i < argc; ++i) {
            if (!extra.empty()) extra += L" ";
            extra += argv[i];
        }
        std::wstring created;
        std::string msg;
        bool ok = fr::ShellIntegration::create_modernized_shortcut(
            argv[2], fr::get_exe_path_w(), out_lnk, extra, created, msg);
        std::printf("%s\n", msg.c_str());
        return ok ? 0 : 1;
    }
    if (cmd == L"export-catalog" && argc >= 3) {
        std::wstring out_json = argv[2];
        std::wstring idx_path = fr::UltraFindEngine::default_index_path();
        for (int i = 3; i < argc; ++i) {
            if (std::wstring(argv[i]) == L"--index" && i + 1 < argc) idx_path = argv[++i];
        }
        std::vector<fr::UltraFindEntry> entries;
        if (!fr::UltraFindEngine::load_index(idx_path, entries)) {
            std::fprintf(stderr, "Index not found at %s.\n", fr::wide_to_utf8(idx_path).c_str());
            return 1;
        }
        std::string msg;
        bool ok = fr::Integrations::export_launcher_catalog(entries, fr::get_exe_path_w(), out_json, msg);
        std::printf("%s\n", msg.c_str());
        return ok ? 0 : 1;
    }
    if (cmd == L"profile" && argc >= 3) {
        std::wstring sub = fr::to_lower_w(argv[2]);
        std::wstring rt_dir = fr::get_module_dir_w();
        auto cfg = fr::GlobalConfig::load_for_current_process(rt_dir);
        if (sub == L"export" && argc >= 5) {
            std::string app = fr::to_lower_a(fr::wide_to_utf8(argv[3]));
            auto prof = cfg.resolve_for_exe(argv[3]);
            std::string msg;
            bool ok = fr::Integrations::export_app_profile(app, prof, argv[4], msg);
            std::printf("%s\n", msg.c_str());
            return ok ? 0 : 1;
        }
        if (sub == L"import" && argc >= 4) {
            std::string app;
            fr::AppProfile prof;
            std::string msg;
            if (!fr::Integrations::import_app_profile(argv[3], app, prof, msg)) {
                std::fprintf(stderr, "%s\n", msg.c_str());
                return 1;
            }
            cfg.apps[app] = prof;
            cfg.save_to_file(fr::GlobalConfig::default_user_config_path());
            std::printf("%s (saved to %s)\n", msg.c_str(),
                        fr::wide_to_utf8(fr::GlobalConfig::default_user_config_path()).c_str());
            return 0;
        }
        if (sub == L"presets") {
            const auto& ps = fr::Integrations::community_presets();
            std::printf("Community Classic App Presets (%zu):\n", ps.size());
            for (const auto& p : ps) {
                std::printf("  %-12s | %-44s | %s\n", p.id.c_str(), p.name.c_str(), p.description.c_str());
            }
            return 0;
        }
    }
    if (cmd == L"shell" && argc >= 3) {
        std::wstring sub = fr::to_lower_w(argv[2]);
        std::wstring rt_dir = fr::get_module_dir_w();
        std::wstring cli = fr::get_exe_path_w();
        std::wstring gui = rt_dir + (sizeof(void*) == 8 ? L"\\fastredirect_ui.exe" : L"\\fastredirect_ui32.exe");
        std::wstring ico = fr::file_exists_w(rt_dir + L"\\fastredirect.ico") ? (rt_dir + L"\\fastredirect.ico") : cli;
        std::string msg;
        if (sub == L"register-menu") {
            bool ok = fr::ShellIntegration::register_explorer_context_menu(cli, gui, ico, msg);
            std::printf("%s\n", msg.c_str());
            return ok ? 0 : 1;
        }
        if (sub == L"unregister-menu") {
            bool ok = fr::ShellIntegration::unregister_explorer_context_menu(msg);
            std::printf("%s\n", msg.c_str());
            return ok ? 0 : 1;
        }
        if (sub == L"register-uri") {
            bool ok = fr::ShellIntegration::register_uri_protocol(cli, ico, msg);
            std::printf("%s\n", msg.c_str());
            return ok ? 0 : 1;
        }
        if (sub == L"unregister-uri") {
            bool ok = fr::ShellIntegration::unregister_uri_protocol(msg);
            std::printf("%s\n", msg.c_str());
            return ok ? 0 : 1;
        }
        if (sub == L"status") {
            std::printf("Explorer Context Submenu : %s\n",
                        fr::ShellIntegration::is_explorer_context_menu_registered() ? "Registered" : "Not Registered");
            std::printf("fastredirect:// Protocol : %s\n",
                        fr::ShellIntegration::is_uri_protocol_registered() ? "Registered" : "Not Registered");
            return 0;
        }
    }
    if (cmd == L"--uri" && argc >= 3) {
        return cmd_uri(argv[2]);
    }
    if (cmd == L"watchdog" && argc >= 3 && fr::to_lower_w(argv[2]) == L"reset") {
        std::wstring target = (argc >= 4) ? argv[3] : L"";
        fr::CrashWatchdog::reset(target);
        std::printf("Crash-Watchdog state cleared%s.\n",
                    target.empty() ? " for all apps" : (" for " + fr::wide_to_utf8(target)).c_str());
        return 0;
    }
    if (cmd == L"cpu-test") {
        auto cpu = fr::detect_host_cpu_isa();
        std::printf("FastRedirect CPU ISA Redirect Self-Test (%d-bit)\n", static_cast<int>(sizeof(void*) * 8));
        std::printf("  Host CPU : %s (%s)\n",
                    cpu.brand.empty() ? "Unknown" : cpu.brand.c_str(), cpu.vendor.c_str());
        std::printf("  Host ISA : %s\n\n", cpu.summary().c_str());
        std::string report;
        bool ok = fr::AvxEmulator::run_self_test(&report);
        std::printf("%s", report.c_str());
        return ok ? 0 : 1;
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
