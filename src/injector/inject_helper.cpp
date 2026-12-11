#include "fastredirect/injector.h"
#include <cstdio>

int wmain(int argc, wchar_t** argv) {
    fr::LaunchOptions opts;
    bool after_sep = false;
    DWORD attach_pid = 0;

    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (!after_sep) {
            if (a == L"--ifeo") {
                opts.ifeo_mode = true;
            } else if (a == L"--wait") {
                opts.wait_for_exit = true;
            } else if (a == L"--attach-pid" && i + 1 < argc) {
                attach_pid = static_cast<DWORD>(_wtoi(argv[++i]));
            } else if (a == L"--runtime-dir" && i + 1 < argc) {
                opts.runtime_dir = argv[++i];
            } else if (a == L"--") {
                after_sep = true;
            } else if (opts.exe_path.empty()) {
                opts.exe_path = a;
            } else {
                if (!opts.arguments.empty()) opts.arguments += L" ";
                opts.arguments += a;
            }
        } else {
            if (opts.exe_path.empty()) {
                opts.exe_path = a;
            } else {
                if (!opts.arguments.empty()) opts.arguments += L" ";
                opts.arguments += a;
            }
        }
    }

    if (attach_pid != 0) {
        std::string msg;
        bool ok = fr::attach_to_running_process(attach_pid, opts.runtime_dir, msg);
        if (!ok) std::fprintf(stderr, "fr_inject attach error: %s\n", msg.c_str());
        return ok ? 0 : 1;
    }

    if (opts.exe_path.empty()) {
        std::fprintf(stderr, "Usage: fr_inject [--ifeo] [--wait] [--attach-pid PID] [--runtime-dir DIR] -- <exe> [args...]\n");
        return 2;
    }

    auto res = fr::launch_and_inject(opts);
    if (!res.ok) {
        std::fprintf(stderr, "fr_inject error: %s\n", res.message.c_str());
        return 1;
    }
    return opts.wait_for_exit ? static_cast<int>(res.exit_code) : 0;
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
