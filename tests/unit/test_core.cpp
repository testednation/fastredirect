#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/downloader.h"
#include "fastredirect/gdi_translator.h"
#include "fastredirect/injector.h"
#include "fastredirect/integrations.h"
#include "fastredirect/json.h"
#include "fastredirect/layout_engine.h"
#include "fastredirect/os_loader.h"
#include "fastredirect/pe_inspector.h"
#include "fastredirect/pe_patcher.h"
#include "fastredirect/shell_integration.h"
#include "fastredirect/ultrafind.h"
#include "fastredirect/ultrasearch.h"
#include "fastredirect/watchdog.h"
#include "fastredirect/watcher.h"
#include <MinHook.h>
#include <cstdio>

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        std::printf("[FAIL] %s (line %d)\n", msg, __LINE__); \
        ++g_failures; \
    } else { \
        std::printf("[PASS] %s\n", msg); \
    } \
} while (0)

#if defined(__GNUC__)
__attribute__((noinline))
#endif
static int WINAPI dummy_target(int x) {
    volatile int y = x + 1;
    return y;
}
static decltype(&dummy_target) g_orig_dummy = nullptr;
static int WINAPI dummy_detour(int x) { return g_orig_dummy(x) + 10; }

int main() {
    constexpr int kBits = static_cast<int>(sizeof(void*) * 8);
    std::printf("=== FastRedirect Core + PE + Patcher Unit Tests (%d-bit) ===\n", kBits);

    // 1. OS Loader test
    auto& os = fr::OsLoader::instance();
    os.ensure_graphics_loaded();
    std::printf("Detected OS: %s (%lu.%lu build %lu, 64-bit OS=%d, WoW64=%d)\n",
                os.tier_name(),
                static_cast<unsigned long>(os.version.major),
                static_cast<unsigned long>(os.version.minor),
                static_cast<unsigned long>(os.version.build),
                os.version.is_64bit_os ? 1 : 0,
                os.version.is_wow64 ? 1 : 0);
    CHECK(os.version.major >= 5, "OS version detected via RtlGetVersion");
    CHECK(os.has_d3d9(), "Direct3D 9 dynamically loaded");

    // 2. JSON parse & roundtrip test
    const char* sample_json = R"({
        // Comment allowed
        "version": 1,
        "allow_shift_bypass": true,
        "defaults": {
            "backend": "dcomp",
            "backdrop": "mica_alt",
            "smart_dark": "syscolor_and_shader",
            "dpi_mode": "virtual_dpi_gpu",
            "smart_dark_strength": 0.9
        },
        "apps": {
            "notepad.exe": {
                "backend": "d3d9",
                "force_xp_chrome": true
            }
        }
    })";
    fr::Json parsed;
    std::string err;
    CHECK(fr::Json::parse(sample_json, parsed, &err), "JSON parsed with comments");
    auto cfg = fr::GlobalConfig::from_json(parsed);
    CHECK(cfg.defaults.backend == fr::BackendPreference::DCompD2D, "Default backend parsed");
    CHECK(cfg.defaults.backdrop == fr::BackdropStyle::MicaAlt, "Default backdrop parsed");
    auto np = cfg.resolve_for_exe(L"C:\\Legacy\\Notepad.EXE");
    CHECK(np.backend == fr::BackendPreference::D3D9XP, "Per-app override resolved case-insensitively");
    CHECK(np.force_xp_chrome == true, "Per-app force_xp_chrome inherited");
    std::string dumped = cfg.to_json().dump(2);
    fr::Json reparsed;
    CHECK(fr::Json::parse(dumped, reparsed, &err), "JSON roundtrip re-parsed cleanly");

    // 3. Safety exclusions test
    CHECK(fr::is_process_excluded(L"C:\\Windows\\System32\\csrss.exe"), "csrss.exe excluded");
    CHECK(fr::is_process_excluded(L"C:\\Games\\EasyAntiCheat.exe"), "EasyAntiCheat excluded");
    CHECK(!fr::is_process_excluded(L"C:\\OldApps\\Winamp.exe"), "Legacy user app allowed");

    // 4. MinHook trampoline test (via volatile ptr to prevent inlining)
    using TargetFn = int(WINAPI*)(int);
    volatile TargetFn call_target = &dummy_target;
    CHECK(MH_Initialize() == MH_OK, "MH_Initialize succeeded");
    CHECK(MH_CreateHook(reinterpret_cast<void*>(&dummy_target),
                        reinterpret_cast<void*>(&dummy_detour),
                        reinterpret_cast<void**>(&g_orig_dummy)) == MH_OK,
          "MH_CreateHook succeeded");
    CHECK(MH_EnableHook(reinterpret_cast<void*>(&dummy_target)) == MH_OK, "MH_EnableHook succeeded");
    CHECK(call_target(5) == 16, "MinHook trampoline redirected call");
    CHECK(MH_Uninitialize() == MH_OK, "MH_Uninitialize succeeded");

    // 5. PE Inspector tests (Win32 Legacy GUI, Console, DOS16 MZ, Win16 NE)
    std::wstring self_dir = fr::get_module_dir_w();
    std::wstring gdi_sample = self_dir + (kBits == 64 ? L"\\legacy_gdi_app64.exe" : L"\\legacy_gdi_app32.exe");
    std::wstring con_sample = self_dir + (kBits == 64 ? L"\\legacy_console_app64.exe" : L"\\legacy_console_app32.exe");

    auto gdi_info = fr::inspect_binary(gdi_sample);
    CHECK(gdi_info.valid && gdi_info.bits == kBits, "PE inspector parsed legacy_gdi_app");
    CHECK(gdi_info.kind == fr::BinaryKind::Win32LegacyGui, "Classified as WIN32_LEGACY_GUI");
    CHECK(gdi_info.uses_gdi && !gdi_info.uses_modern_gpu, "Detected pure GDI without modern GPU imports");
    CHECK(!gdi_info.has_dpi_manifest && !gdi_info.has_comctl_v6, "Detected missing DPI & ComCtl32 v6 manifest");
    CHECK(gdi_info.legacy_score >= 70, "High legacy score computed for XP-era GDI app");

    auto con_info = fr::inspect_binary(con_sample);
    CHECK(con_info.valid && con_info.kind == fr::BinaryKind::Win32Console, "Classified console sample as WIN32_CONSOLE");

    // Create synthetic 16-bit DOS (MZ) and Win16 (NE) stubs in temp dir
    wchar_t tmp_dir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp_dir);
    std::wstring dos_stub = std::wstring(tmp_dir) + L"fr_test_dos16.exe";
    std::wstring ne_stub = std::wstring(tmp_dir) + L"fr_test_win16.exe";
    {
        std::vector<uint8_t> mz(128, 0);
        mz[0] = 'M'; mz[1] = 'Z';
        fr::write_file_bytes(dos_stub, mz.data(), mz.size());
        auto dinfo = fr::inspect_binary(dos_stub);
        CHECK(dinfo.valid && dinfo.kind == fr::BinaryKind::Dos16 && dinfo.bits == 16,
              "Detected 16-bit DOS MZ binary");

        std::vector<uint8_t> ne(256, 0);
        ne[0] = 'M'; ne[1] = 'Z';
        uint32_t lfanew = 0x80;
        std::memcpy(&ne[0x3C], &lfanew, 4);
        ne[0x80] = 'N'; ne[0x81] = 'E';
        fr::write_file_bytes(ne_stub, ne.data(), ne.size());
        auto ninfo = fr::inspect_binary(ne_stub);
        CHECK(ninfo.valid && ninfo.kind == fr::BinaryKind::Win16 && ninfo.bits == 16,
              "Detected 16-bit Win16 NE binary");
    }
    DeleteFileW(dos_stub.c_str());
    DeleteFileW(ne_stub.c_str());

    // 6. Static PE Patcher & Unpatcher roundtrip test
    std::wstring patch_copy = std::wstring(tmp_dir) + (kBits == 64 ? L"fr_patch_test64.exe" : L"fr_patch_test32.exe");
    std::wstring patch_bak = patch_copy + L".bak";
    DeleteFileW(patch_copy.c_str());
    DeleteFileW(patch_bak.c_str());
    CHECK(CopyFileW(gdi_sample.c_str(), patch_copy.c_str(), FALSE) != FALSE, "Copied sample EXE for patch test");

    std::vector<uint8_t> orig_bytes;
    fr::read_file_bytes(patch_copy, orig_bytes);

    fr::PatchOptions popts;
    popts.copy_runtime_beside_exe = false;
    popts.inject_manifest = true;
    auto pres = fr::patch_executable(patch_copy, popts);
    CHECK(pres.ok, "Static PE patcher succeeded");

    auto patched_info = fr::inspect_binary(patch_copy);
    CHECK(patched_info.valid && patched_info.is_already_patched, "Patched PE contains .fredir / fr_runtime import");
    CHECK(patched_info.has_dpi_manifest && patched_info.has_comctl_v6, "Patched PE has ComCtl32 v6 + DPI manifest");

    bool found_rt_import = false;
    std::string expected_dll = (kBits == 64) ? "fr_runtime64.dll" : "fr_runtime32.dll";
    for (const auto& imp : patched_info.imports) {
        if (fr::to_lower_a(imp) == expected_dll) found_rt_import = true;
    }
    CHECK(found_rt_import, "Patched PE import directory lists fr_runtimeXX.dll");

    auto ures = fr::unpatch_executable(patch_copy);
    CHECK(ures.ok, "Static PE unpatcher restored .bak cleanly");

    std::vector<uint8_t> restored_bytes;
    fr::read_file_bytes(patch_copy, restored_bytes);
    CHECK(restored_bytes == orig_bytes, "Unpatched PE matches original bytes 100%");
    DeleteFileW(patch_copy.c_str());

    // 7. UltraFind parallel scan + FRIDX001 binary cache + UltraSearch structured queries
    {
        fr::UltraFindOptions ufo;
        ufo.min_score = 0;
        fr::UltraFindStats uf_st;
        auto found = fr::UltraFindEngine::scan_directory_parallel(self_dir, ufo, &uf_st);
        CHECK(!found.empty(), "UltraFind parallel directory scan discovered binaries");

        std::wstring idx_file = std::wstring(tmp_dir) + L"fr_test_ultrafind.idx";
        DeleteFileW(idx_file.c_str());
        CHECK(fr::UltraFindEngine::save_index(idx_file, found), "UltraFind saved FRIDX001 binary index");

        std::vector<fr::UltraFindEntry> reloaded;
        fr::UltraFindStats load_st;
        CHECK(fr::UltraFindEngine::load_index(idx_file, reloaded, &load_st), "UltraFind loaded FRIDX001 binary index");
        CHECK(reloaded.size() == found.size(), "Reloaded UltraFind index entry count matches");
        DeleteFileW(idx_file.c_str());

        auto q_legacy = fr::UltraSearchEngine::query(reloaded, "kind:legacy score>=70 imports:gdi32 -signed");
        CHECK(!q_legacy.matched_indices.empty(), "UltraSearch matched kind:legacy score>=70 imports:gdi32 -signed");

        auto q_con = fr::UltraSearchEngine::query(reloaded, "kind:console *console*");
        CHECK(!q_con.matched_indices.empty(), "UltraSearch matched kind:console wildcard query");

        auto q_impossible = fr::UltraSearchEngine::query(reloaded, "bits:16 kind:modern");
        CHECK(q_impossible.matched_indices.empty(), "UltraSearch returned 0 for contradictory filter");

        fr::UltraFindStats proc_st;
        auto running = fr::UltraFindEngine::scan_running_processes(&proc_st);
        CHECK(proc_st.total_records > 0, "UltraFind enumerated live running processes");
        (void)running;

        // 8. Curated Framework Detection & framework: UltraSearch filter
        CHECK(fr::detect_framework_from_imports({"KERNEL32.dll", "MSVBVM60.DLL"}) == fr::LegacyFramework::VisualBasic,
              "Detected Visual Basic 6 framework from MSVBVM60.DLL");
        CHECK(fr::detect_framework_from_imports({"KERNEL32.dll", "DDRAW.dll"}) == fr::LegacyFramework::DirectDraw,
              "Detected DirectDraw framework from DDRAW.dll");
        CHECK(fr::detect_framework_from_imports({"MFC42.DLL", "USER32.dll"}) == fr::LegacyFramework::MfcClassic,
              "Detected Classic MFC framework from MFC42.DLL");
        CHECK(fr::detect_framework_from_imports({"borlndmm.dll", "GDI32.dll"}) == fr::LegacyFramework::DelphiVcl,
              "Detected Delphi/VCL framework from borlndmm.dll");

        fr::UltraFindEntry vb_mock;
        vb_mock.info.valid = true;
        vb_mock.info.path = L"C:\\Old\\CalcVB6.exe";
        vb_mock.info.framework = fr::LegacyFramework::VisualBasic;
        vb_mock.lower_name = "calcvb6.exe";
        vb_mock.lower_path = "c:\\old\\calcvb6.exe";
        std::vector<fr::UltraFindEntry> mock_vec = {vb_mock};
        auto q_fw = fr::UltraSearchEngine::query(mock_vec, "framework:vb6|ddraw");
        CHECK(q_fw.matched_indices.size() == 1, "UltraSearch framework:vb6|ddraw filter matched");

        // 9. v2.0.0: MSHTML/WebView2 detection, ThemePacks, CrashWatchdog, Duplicates, Profiles, URI, Shortcuts
        CHECK(fr::detect_framework_from_imports({"KERNEL32.dll", "MSHTML.DLL"}) == fr::LegacyFramework::MshtmlIe,
              "Detected MSHTML/IE framework from MSHTML.DLL");
        CHECK(fr::detect_framework_from_imports({"KERNEL32.dll", "WebView2Loader.dll"}) == fr::LegacyFramework::WebView2,
              "Detected WebView2 framework from WebView2Loader.dll");

        CHECK(fr::parse_theme_pack("midnight_oled") == fr::ThemePack::MidnightOled, "Parsed MidnightOled theme pack");
        CHECK(fr::parse_theme_pack("solarized_dark") == fr::ThemePack::SolarizedDark, "Parsed SolarizedDark theme pack");
        CHECK(fr::parse_theme_pack("xp_luna_dark") == fr::ThemePack::XpLunaDark, "Parsed XpLunaDark theme pack");

        // Crash-Watchdog startup/reset test
        std::wstring fake_app = L"C:\\Temp\\fr_watchdog_unit_test.exe";
        fr::CrashWatchdog::reset(fake_app);
        bool sm1 = fr::CrashWatchdog::on_startup(fake_app, true);
        CHECK(!sm1, "CrashWatchdog allows normal launch on first start");
        fr::CrashWatchdog::mark_healthy(fake_app);
        fr::CrashWatchdog::reset(fake_app);

        // Duplicate detector test
        fr::UltraFindEntry d1 = vb_mock; d1.file_size = 65536; d1.info.path = L"C:\\A\\CalcVB6.exe"; d1.lower_path = "c:\\a\\calcvb6.exe";
        fr::UltraFindEntry d2 = vb_mock; d2.file_size = 65536; d2.info.path = L"C:\\B\\CalcVB6.exe"; d2.lower_path = "c:\\b\\calcvb6.exe";
        auto dups = fr::UltraFindEngine::find_duplicates({d1, d2});
        CHECK(dups.size() == 1 && dups[0].entry_indices.size() == 2, "Duplicate detector grouped identical name+size copies");

        // Shareable .frprofile.json export/import roundtrip
        std::wstring prof_file = std::wstring(tmp_dir) + L"fr_test_app.frprofile.json";
        fr::AppProfile src_p;
        src_p.theme_pack = fr::ThemePack::SolarizedDark;
        src_p.fps_limit = 60;
        src_p.use_myterms_console = true;
        std::string pmsg;
        CHECK(fr::Integrations::export_app_profile("legacy.exe", src_p, prof_file, pmsg), "Exported .frprofile.json");
        std::string imp_exe;
        fr::AppProfile imp_p;
        CHECK(fr::Integrations::import_app_profile(prof_file, imp_exe, imp_p, pmsg) &&
              imp_exe == "legacy.exe" && imp_p.theme_pack == fr::ThemePack::SolarizedDark &&
              imp_p.fps_limit == 60 && imp_p.use_myterms_console,
              "Imported .frprofile.json roundtrip matched");
        DeleteFileW(prof_file.c_str());

        CHECK(fr::Integrations::community_presets().size() >= 6, "Community classic presets loaded");

        // StarLauncher/StarDesktop catalog JSON export
        std::wstring cat_file = std::wstring(tmp_dir) + L"fr_test_catalog.json";
        CHECK(fr::Integrations::export_launcher_catalog({d1}, self_dir + L"\\fastredirect.exe", cat_file, pmsg),
              "Exported StarLauncher/StarDesktop JSON catalog");
        DeleteFileW(cat_file.c_str());

        // fastredirect:// URI parser test
        auto uri = fr::ShellIntegration::parse_uri("fastredirect://launch?path=C%3A%5COld%5CApp.exe&theme=midnight_oled&hud=1&fps=60");
        CHECK(uri.valid && uri.action == "launch" && uri.params["path"] == "C:\\Old\\App.exe" &&
              uri.params["theme"] == "midnight_oled" && uri.params["hud"] == "1" && uri.params["fps"] == "60",
              "Parsed fastredirect:// URI with URL-decoded parameters");

        // Modernized Desktop Shortcut (.lnk) creator test
        std::wstring lnk_file = std::wstring(tmp_dir) + L"fr_test_shortcut.lnk";
        std::wstring created_lnk;
        DeleteFileW(lnk_file.c_str());
        CHECK(fr::ShellIntegration::create_modernized_shortcut(
                  gdi_sample, self_dir + L"\\fastredirect.exe", lnk_file, L"--hud", created_lnk, pmsg) &&
              fr::file_exists_w(lnk_file),
              "Created modernized .lnk shortcut inheriting target icon");
        DeleteFileW(lnk_file.c_str());

        // Companion auto-detection test
        auto comps = fr::Integrations::detect_companions(cfg, self_dir);
        CHECK(comps.size() >= 8, "Companion auto-discovery checked all 8 ecosystem integrations");

        // v2.0.2: FR_CONFIG_PATH precedence & per-user config loader test
        {
            std::wstring env_cfg_file = std::wstring(tmp_dir) + L"fr_test_env_cfg.json";
            fr::GlobalConfig test_cfg;
            test_cfg.defaults.fps_limit = 77;
            CHECK(test_cfg.save_to_file(env_cfg_file), "Saved temporary FR_CONFIG_PATH JSON");
            SetEnvironmentVariableW(L"FR_CONFIG_PATH", env_cfg_file.c_str());
            auto loaded_env = fr::GlobalConfig::load_for_current_process(self_dir);
            SetEnvironmentVariableW(L"FR_CONFIG_PATH", nullptr);
            DeleteFileW(env_cfg_file.c_str());
            CHECK(loaded_env.defaults.fps_limit == 77, "GlobalConfig::load_for_current_process honored FR_CONFIG_PATH");
        }

        // 10. v2.1.0: SemVer updater, Companion catalog, Legacy Font Modernizer, WatchMode & ProgramWatcher
        CHECK(fr::Updater::compare_semver("2.0.2", "v2.1.0") < 0, "Updater::compare_semver detected 2.0.2 < v2.1.0");
        CHECK(fr::Updater::compare_semver("v2.1.0", "2.1.0") == 0, "Updater::compare_semver matched equal versions");
        CHECK(fr::Updater::compare_semver("2.1.0", "v2.0.9") > 0, "Updater::compare_semver detected 2.1.0 > v2.0.9");
        CHECK(fr::CompanionManager::catalog().size() >= 6, "CompanionManager catalog lists all 6 inline companions");

        {
            LOGFONTW lf = {};
            wcscpy(lf.lfFaceName, L"MS Sans Serif");
            CHECK(fr::GdiTranslator::modernize_logfont(lf) && wcscmp(lf.lfFaceName, L"Segoe UI") == 0,
                  "Legacy font modernizer mapped MS Sans Serif -> Segoe UI");
            wcscpy(lf.lfFaceName, L"Fixedsys");
            CHECK(fr::GdiTranslator::modernize_logfont(lf) && wcscmp(lf.lfFaceName, L"Consolas") == 0,
                  "Legacy font modernizer mapped Fixedsys -> Consolas");
            wcscpy(lf.lfFaceName, L"Segoe UI");
            CHECK(!fr::GdiTranslator::modernize_logfont(lf),
                  "Legacy font modernizer left Segoe UI unchanged");
        }

        CHECK(fr::parse_watch_mode("auto-attach") == fr::WatchMode::AutoAttach, "Parsed watch mode auto-attach");
        CHECK(fr::parse_watch_mode("rules_only") == fr::WatchMode::RulesOnly, "Parsed watch mode rules_only");
        {
            // Live FS install-drop watcher test on a temp directory
            std::wstring watch_dir = std::wstring(tmp_dir) + L"fr_watch_unit_dir";
            CreateDirectoryW(watch_dir.c_str(), nullptr);
            std::wstring drop_exe = watch_dir + L"\\dropped_legacy.exe";
            DeleteFileW(drop_exe.c_str());

            fr::ProgramWatcher pw;
            fr::WatchOptions wo;
            wo.mode = fr::WatchMode::Notify;
            wo.min_score = 50;
            wo.watch_processes = false;
            wo.watch_install_dirs = true;
            wo.extra_dirs.push_back(watch_dir);
            volatile LONG seen_drop = 0;
            CHECK(pw.start(wo, [&](const fr::WatchEvent& ev) {
                      if (ev.kind == fr::WatchEvent::Kind::NewProgramInstalled &&
                          fr::to_lower_w(ev.exe_path) == fr::to_lower_w(drop_exe)) {
                          InterlockedIncrement(&seen_drop);
                      }
                  }),
                  "ProgramWatcher started FS install monitor");
            Sleep(250);
            CopyFileW(gdi_sample.c_str(), drop_exe.c_str(), FALSE);
            for (int w = 0; w < 25 && InterlockedCompareExchange(&seen_drop, 0, 0) == 0; ++w) {
                Sleep(100);
            }
            pw.stop();
            CHECK(InterlockedCompareExchange(&seen_drop, 0, 0) > 0,
                  "ProgramWatcher detected newly dropped legacy EXE in watched folder");
            DeleteFileW(drop_exe.c_str());
            RemoveDirectoryW(watch_dir.c_str());
        }

        // 11. v2.2.0: LayoutEngine (ui_scale mouse remap, font_scale, dialog reflow/proportional) & Lotus presets
        {
            LPARAM lp = MAKELPARAM(150, 300);
            CHECK(fr::LayoutEngine::remap_mouse_lparam(WM_LBUTTONDOWN, lp, 1.5f) &&
                  LOWORD(lp) == 100 && HIWORD(lp) == 200,
                  "LayoutEngine remapped mouse coordinates by 1 / ui_scale");

            LOGFONTW lf = {};
            lf.lfHeight = -12;
            CHECK(fr::LayoutEngine::scale_logfont(lf, 1.25f) && lf.lfHeight == -15,
                  "LayoutEngine scaled LOGFONTW height cleanly by font_scale");

            fr::ChildControlSnapshot ok_btn;
            ok_btn.orig_rc = {300, 260, 380, 286};
            ok_btn.pin_right = true;
            ok_btn.pin_bottom = true;
            RECT r_anchor = fr::LayoutEngine::compute_child_rect(ok_btn, 400, 300, 600, 450, false);
            CHECK(r_anchor.left == 500 && r_anchor.top == 410 && r_anchor.right == 580 && r_anchor.bottom == 436,
                  "LayoutEngine anchored bottom-right dialog button on resize");

            RECT r_prop = fr::LayoutEngine::compute_child_rect(ok_btn, 400, 300, 600, 450, true);
            CHECK(r_prop.left == 450 && r_prop.top == 390 && r_prop.right == 570 && r_prop.bottom == 429,
                  "LayoutEngine scaled child control proportionally");

            bool has_lotus = false;
            for (const auto& pr : fr::Integrations::community_presets()) {
                if (pr.id == "lotus123" && pr.profile.ui_scale > 1.2f && pr.profile.resizable_dialogs) {
                    has_lotus = true;
                }
            }
            CHECK(has_lotus, "Lotus 1-2-3 community preset present with ui_scale + resizable_dialogs");
        }

        // 12. CPU ISA Redirect (AVX/AVX2/FMA3/BMI1/BMI2/F16C/SSE4/XGETBV -> SSE)
        {
            auto host_isa = fr::detect_host_cpu_isa();
            CHECK(host_isa.sse && host_isa.sse2 && !host_isa.vendor.empty(),
                  "Host CPU ISA detected cleanly via CPUID");

            std::string emu_report;
            CHECK(fr::AvxEmulator::run_self_test(&emu_report),
                  "AvxEmulator self-test passed (AVX, AVX2, FMA3, BMI1/2, F16C, Gathers, SSE4, XGETBV)");

            // Config roundtrip for cpu_isa_redirect
            fr::AppProfile p_avx;
            p_avx.cpu_isa_redirect = fr::CpuIsaRedirectMode::EmulateAndSpoof;
            auto pj = p_avx.to_json();
            auto p_rt = fr::AppProfile::from_json(pj);
            CHECK(p_rt.cpu_isa_redirect == fr::CpuIsaRedirectMode::EmulateAndSpoof,
                  "AppProfile cpu_isa_redirect JSON roundtrip matched");

            // Static PE AVX2/FMA/BMI detection on avx2_sample_appXX.exe
            std::wstring avx_sample = self_dir + (kBits == 64 ? L"\\avx2_sample_app64.exe" : L"\\avx2_sample_app32.exe");
            if (fr::file_exists_w(avx_sample)) {
                auto avx_info = fr::inspect_binary(avx_sample);
                CHECK(avx_info.valid && avx_info.cpu_isa.uses_avx && avx_info.cpu_isa.uses_avx2,
                      "PE inspector detected AVX + AVX2 instructions in avx2_sample_app");
                CHECK(avx_info.cpu_isa.uses_fma && avx_info.cpu_isa.uses_bmi,
                      "PE inspector detected FMA3 + BMI instructions in avx2_sample_app");

                fr::UltraFindEntry ae;
                ae.info = avx_info;
                ae.lower_name = (kBits == 64) ? "avx2_sample_app64.exe" : "avx2_sample_app32.exe";
                ae.lower_path = ae.lower_name;
                std::vector<fr::UltraFindEntry> avec = {ae};
                auto q_avx = fr::UltraSearchEngine::query(avec, "isa:avx2");
                CHECK(q_avx.matched_indices.size() == 1, "UltraSearch isa:avx2 filter matched AVX2 binary");
            }
        }
    }

    std::printf("Total failures: %d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
