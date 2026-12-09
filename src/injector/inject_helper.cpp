#include "fastredirect/injector.h"
#include <cstdio>

int wmain(int argc, wchar_t** argv) {
    fr::LaunchOptions opts;
    bool after_sep = false;

    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (!after_sep) {
            if (a == L"--ifeo") {
                opts.ifeo_mode = true;
            } else if (a == L"--wait") {
                opts.wait_for_exit = true;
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

    if (opts.exe_path.empty()) {
        std::fprintf(stderr, "Usage: fr_inject [--ifeo] [--wait] [--runtime-dir DIR] -- <exe> [args...]\n");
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
