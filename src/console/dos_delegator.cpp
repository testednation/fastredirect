#include "fastredirect/console_renderer.h"
#include "fastredirect/downloader.h"
#include "fastredirect/injector.h"
#include "fastredirect/os_loader.h"

namespace fr {

namespace {

std::wstring find_emulator(const std::string& configured, const std::vector<std::wstring>& candidates) {
    if (!configured.empty()) {
        std::wstring p = utf8_to_wide(configured);
        if (file_exists_w(p)) return p;
    }
    for (const auto& c : candidates) {
        if (file_exists_w(c)) return c;
    }
    return L"";
}

} // namespace

DosDelegateResult launch_legacy_16bit(const std::wstring& exe_path,
                                      const std::wstring& args,
                                      const GlobalConfig& cfg,
                                      const std::wstring& runtime_dir) {
    DosDelegateResult res;
    auto info = inspect_binary(exe_path);
    if (!info.valid || (info.kind != BinaryKind::Dos16 && info.kind != BinaryKind::Win16)) {
        res.message = "Target is not a 16-bit DOS (MZ) or Win16 (NE) binary.";
        return res;
    }

    auto& os = OsLoader::instance();

    // On 32-bit Windows (XP/7/10 x86), NTVDM can execute DOS/Win16 natively
    if (!os.version.is_64bit_os) {
        if (info.kind == BinaryKind::Dos16) {
            ConsoleRunOptions copts;
            copts.exe_path = exe_path;
            copts.arguments = args;
            copts.profile = cfg.resolve_for_exe(exe_path);
            int rc = run_gpu_console(copts);
            res.ok = (rc == 0);
            res.message = res.ok ? "Executed 16-bit DOS app via native NTVDM + GPU Console Renderer."
                                 : "Failed to run 16-bit DOS app via NTVDM.";
            return res;
        }
        // Win16 on 32-bit OS: launch directly (NTVDM/wowexec hosts it)
        STARTUPINFOW si = {sizeof(si)};
        PROCESS_INFORMATION pi = {};
        std::wstring cmd = L"\"" + exe_path + L"\" " + args;
        std::vector<wchar_t> buf(cmd.begin(), cmd.end());
        buf.push_back(L'\0');
        if (CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0, nullptr,
                           get_directory_w(exe_path).c_str(), &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            res.ok = true;
            res.message = "Launched 16-bit Win16 app on native 32-bit NTVDM.";
            return res;
        }
        res.message = "Failed to launch Win16 app on 32-bit OS.";
        return res;
    }

    // 64-bit Windows: delegate to DOSBox-X / DOSBox (for DOS16) or otvdm (for Win16)
    // and inject FastRedirect into the emulator host window!
    if (info.kind == BinaryKind::Dos16) {
        std::vector<std::wstring> db_cands = {
            L"C:\\DOSBox-X\\dosbox-x.exe",
            L"C:\\Program Files\\DOSBox-X\\dosbox-x.exe",
            L"C:\\Program Files (x86)\\DOSBox-0.74-3\\DOSBox.exe",
            L"C:\\Program Files\\DOSBox\\dosbox.exe",
            CompanionManager::companion_dir("dosbox") + L"\\dosbox-x.exe",
            CompanionManager::companion_dir("dosbox") + L"\\mingw-build\\mingw\\dosbox-x.exe",
            runtime_dir + L"\\dosbox-x.exe"
        };
        std::wstring dosbox = find_emulator(cfg.dosbox_path, db_cands);
        if (dosbox.empty()) {
            res.message = "16-bit DOS (MZ) binary detected on 64-bit Windows. Run 'fastredirect companions install dosbox' to download DOSBox-X inline, or set \"dosbox_path\" in fastredirect.json.";
            return res;
        }
        LaunchOptions lopts;
        lopts.exe_path = dosbox;
        lopts.arguments = L"\"" + exe_path + L"\"" + (args.empty() ? L"" : L" " + args);
        lopts.runtime_dir = runtime_dir;
        auto lr = launch_and_inject(lopts);
        res.ok = lr.ok;
        res.message = lr.ok ? "Delegated 16-bit DOS app to DOSBox with FastRedirect modern chrome." : lr.message;
        return res;
    }

    // Win16 (NE) on 64-bit Windows -> otvdm / winevdm
    std::wstring otvdm = find_emulator(cfg.otvdm_path, {
        CompanionManager::companion_dir("otvdm") + L"\\otvdmw.exe",
        CompanionManager::companion_dir("otvdm") + L"\\otvdm.exe",
        L"C:\\otvdm\\otvdmw.exe",
        L"C:\\otvdm\\otvdm.exe",
        L"C:\\Program Files\\otvdm\\otvdmw.exe",
        L"C:\\Program Files\\otvdm\\otvdm.exe",
        L"C:\\Program Files\\StarInstaller\\WineVDM\\otvdmw.exe",
        L"C:\\Program Files\\StarInstaller\\WineVDM\\otvdm.exe",
        L"C:\\Program Files (x86)\\StarInstaller\\WineVDM\\otvdmw.exe",
        L"C:\\Program Files (x86)\\StarInstaller\\WineVDM\\otvdm.exe",
        runtime_dir + L"\\otvdmw.exe"
    });
    if (otvdm.empty()) {
        res.message = "16-bit Win16 (NE) binary detected on 64-bit Windows. Run 'fastredirect companions install otvdm' to download otvdm inline, or set \"otvdm_path\" in fastredirect.json.";
        return res;
    }

    LaunchOptions lopts;
    lopts.exe_path = otvdm;
    lopts.arguments = L"\"" + exe_path + L"\"" + (args.empty() ? L"" : L" " + args);
    lopts.runtime_dir = runtime_dir;
    auto lr = launch_and_inject(lopts);
    res.ok = lr.ok;
    res.message = lr.ok ? "Delegated 16-bit Win16 app to otvdm with FastRedirect modern styling." : lr.message;
    return res;
}

} // namespace fr
