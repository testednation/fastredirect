#pragma once

#include "fastredirect/common.h"
#include <string>

namespace fr {

// Automatic Crash-Watchdog ("Safe Mode")
// Tracks rapid startup crashes (<4s) per executable in %LOCALAPPDATA%\FastRedirect\watchdog.json.
// If an app crashes >= 2 times quickly, the next launch automatically falls back to Safe Mode
// (chrome-only styling, GDI translation disabled).
class CrashWatchdog {
public:
    // Called during runtime bootstrap; returns true if Safe Mode should be forced for this launch.
    static bool on_startup(const std::wstring& exe_path, bool enable_watchdog);

    // Called once the app has presented several GPU frames cleanly, clearing crash counters.
    static void mark_healthy(const std::wstring& exe_path);

    // Clear crash history for a specific app (or all apps if exe_name_or_path is empty).
    static bool reset(const std::wstring& exe_name_or_path = L"");

    // Path to persistent watchdog state JSON
    static std::wstring state_file_path();
};

} // namespace fr
