#pragma once

#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/pe_inspector.h"
#include <functional>
#include <string>
#include <vector>

namespace fr {

enum class WatchMode {
    Notify = 0,     // Alert/report newly launched or installed legacy apps
    AutoAttach,     // Automatically hot-attach fr_runtime32/64.dll to matching new processes
    RulesOnly       // Only auto-attach executables explicitly listed in watch_always
};

const char* to_string(WatchMode m);
WatchMode parse_watch_mode(const std::string& s);

struct WatchEvent {
    enum class Kind {
        ProcessLaunched = 0,
        NewProgramInstalled
    } kind = Kind::ProcessLaunched;

    DWORD pid = 0;
    std::wstring exe_path;
    PeInspectionResult info;
    bool auto_attached = false;
    std::string action_message;
};

struct WatchOptions {
    WatchMode mode = WatchMode::Notify;
    int min_score = 60;
    int poll_interval_ms = 750;
    bool watch_processes = true;
    bool watch_install_dirs = true;
    std::vector<std::wstring> extra_dirs;
    std::wstring runtime_dir;
    std::vector<std::string> watch_always; // lowercase exe filenames
    std::vector<std::string> watch_ignore; // lowercase exe filenames
};

using WatchEventCallback = std::function<void(const WatchEvent&)>;

// Lightweight background scanner & watcher for newly launched processes and newly installed EXEs.
// 100% XP-safe (Toolhelp32 + ReadDirectoryChangesW, zero Vista+ static imports).
class ProgramWatcher {
public:
    ProgramWatcher();
    ~ProgramWatcher();

    ProgramWatcher(const ProgramWatcher&) = delete;
    ProgramWatcher& operator=(const ProgramWatcher&) = delete;

    bool start(const WatchOptions& opts, WatchEventCallback cb);
    void stop();
    bool is_running() const;
    WatchOptions options() const;

    // Default user/system program install directories monitored for new .exe drops
    static std::vector<std::wstring> default_install_dirs();

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace fr
