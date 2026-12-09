#pragma once

#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/pe_inspector.h"
#include <string>

namespace fr {

struct ConsoleRunOptions {
    std::wstring exe_path;
    std::wstring arguments;
    AppProfile profile;
    int auto_exit_ms = 0; // Optional timeout for automated testing
};

// Launches a legacy Win32 Console application and renders its stdout/stderr into a modern
// GPU-accelerated window (DirectComposition+DirectWrite on Win8-11, D2D1 on Win7, D3D9 on XP)
// with Mica/Dark styling and keyboard stdin forwarding.
int run_gpu_console(const ConsoleRunOptions& opts);

struct DosDelegateResult {
    bool ok = false;
    std::string message;
};

// Detects 16-bit DOS (MZ) or Win16 (NE) executables and launches them through DOSBox-X / otvdm
// (on 64-bit Windows, injecting FastRedirect styling into the emulator host) or native NTVDM on x86 XP.
DosDelegateResult launch_legacy_16bit(const std::wstring& exe_path,
                                      const std::wstring& args,
                                      const GlobalConfig& cfg,
                                      const std::wstring& runtime_dir);

} // namespace fr
