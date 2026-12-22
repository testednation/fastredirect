#include "fastredirect/watcher.h"
#include "fastredirect/injector.h"
#include <tlhelp32.h>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace fr {

const char* to_string(WatchMode m) {
    switch (m) {
        case WatchMode::Notify: return "notify";
        case WatchMode::AutoAttach: return "auto_attach";
        case WatchMode::RulesOnly: return "rules_only";
    }
    return "notify";
}

WatchMode parse_watch_mode(const std::string& s) {
    std::string v = to_lower_a(s);
    if (v == "auto_attach" || v == "auto-attach" || v == "attach") return WatchMode::AutoAttach;
    if (v == "rules_only" || v == "rules-only" || v == "rules") return WatchMode::RulesOnly;
    return WatchMode::Notify;
}

namespace {

std::wstring query_process_exe_path(DWORD pid) {
    using PfnQueryFullName = BOOL(WINAPI*)(HANDLE, DWORD, LPWSTR, PDWORD);
    static PfnQueryFullName pQueryFull = []() -> PfnQueryFullName {
        HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
        return reinterpret_cast<PfnQueryFullName>(hK32 ? GetProcAddress(hK32, "QueryFullProcessImageNameW") : nullptr);
    }();

    if (pQueryFull) {
        ScopedHandle hp(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        if (!hp) hp.reset(OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid));
        if (hp) {
            wchar_t buf[MAX_PATH * 2] = {};
            DWORD len = static_cast<DWORD>(sizeof(buf) / sizeof(wchar_t));
            if (pQueryFull(hp.get(), 0, buf, &len) && len > 0) {
                return std::wstring(buf, len);
            }
        }
    }

    // XP fallback via Toolhelp32 module snapshot
    ScopedHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid));
    if (snap) {
        MODULEENTRY32W me = {};
        me.dwSize = sizeof(me);
        if (Module32FirstW(snap.get(), &me)) {
            return std::wstring(me.szExePath);
        }
    }
    return L"";
}

bool ends_with_exe(const std::wstring& path) {
    if (path.size() < 4) return false;
    std::wstring ext = to_lower_w(path.substr(path.size() - 4));
    return ext == L".exe" || ext == L".com";
}

bool contains_ci(const std::vector<std::string>& list, const std::string& lower_name) {
    for (const auto& s : list) {
        if (to_lower_a(s) == lower_name) return true;
    }
    return false;
}

} // namespace

struct ProgramWatcher::Impl {
    WatchOptions opts;
    WatchEventCallback callback;
    Mutex mutex;
    volatile LONG running = 0;
    HANDLE stop_event = nullptr;
    HANDLE proc_thread = nullptr;
    HANDLE fs_thread = nullptr;

    std::unordered_map<std::wstring, PeInspectionResult> inspect_cache;

    PeInspectionResult cached_inspect(const std::wstring& path) {
        std::wstring key = to_lower_w(path);
        {
            LockGuard lk(mutex);
            auto it = inspect_cache.find(key);
            if (it != inspect_cache.end()) return it->second;
        }
        auto info = inspect_binary(path);
        {
            LockGuard lk(mutex);
            if (inspect_cache.size() > 4096) inspect_cache.clear();
            inspect_cache[key] = info;
        }
        return info;
    }

    void emit(const WatchEvent& ev) {
        WatchEventCallback cb;
        {
            LockGuard lk(mutex);
            cb = callback;
        }
        if (cb) cb(ev);
    }

    static DWORD WINAPI proc_thread_fn(LPVOID param) {
        auto* self = reinterpret_cast<Impl*>(param);
        std::unordered_set<DWORD> known_pids;
        DWORD self_pid = GetCurrentProcessId();

        auto snapshot_pids = [&](std::vector<DWORD>& out) {
            out.clear();
            ScopedHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
            if (!snap) return;
            PROCESSENTRY32W pe = {};
            pe.dwSize = sizeof(pe);
            if (Process32FirstW(snap.get(), &pe)) {
                do {
                    if (pe.th32ProcessID > 4 && pe.th32ProcessID != self_pid) {
                        out.push_back(pe.th32ProcessID);
                    }
                } while (Process32NextW(snap.get(), &pe));
            }
        };

        // Baseline existing processes so we only react to newly launched programs
        std::vector<DWORD> current;
        snapshot_pids(current);
        for (DWORD p : current) known_pids.insert(p);

        DWORD poll_ms = static_cast<DWORD>(std::max(150, self->opts.poll_interval_ms));
        while (WaitForSingleObject(self->stop_event, poll_ms) == WAIT_TIMEOUT) {
            snapshot_pids(current);
            std::unordered_set<DWORD> alive(current.begin(), current.end());

            for (DWORD pid : current) {
                if (known_pids.find(pid) != known_pids.end()) continue;
                known_pids.insert(pid);

                std::wstring path = query_process_exe_path(pid);
                if (path.empty()) continue;
                if (is_process_excluded(path) || is_path_system_protected(path)) continue;

                std::string fname = to_lower_a(wide_to_utf8(get_filename_w(path)));
                if (fname.rfind("fastredirect", 0) == 0 || fname.rfind("fr_inject", 0) == 0) continue;
                if (contains_ci(self->opts.watch_ignore, fname)) continue;

                bool forced_always = contains_ci(self->opts.watch_always, fname);
                if (self->opts.mode == WatchMode::RulesOnly && !forced_always) continue;

                auto info = self->cached_inspect(path);
                if (!info.valid || info.is_dll) continue;
                if (!forced_always && info.legacy_score < self->opts.min_score) continue;

                WatchEvent ev;
                ev.kind = WatchEvent::Kind::ProcessLaunched;
                ev.pid = pid;
                ev.exe_path = path;
                ev.info = info;

                bool should_attach = (self->opts.mode == WatchMode::AutoAttach) || forced_always;
                if (should_attach) {
                    // Brief settle so initial window/message loop is ready for retro-attach
                    if (WaitForSingleObject(self->stop_event, 200) != WAIT_TIMEOUT) break;
                    std::string msg;
                    ev.auto_attached = attach_to_running_process(pid, self->opts.runtime_dir, msg);
                    ev.action_message = msg;
                } else {
                    ev.action_message = "Detected legacy process (" + std::string(to_string(info.kind)) +
                                        ", score " + std::to_string(info.legacy_score) + ")";
                }

                self->emit(ev);
            }

            // Prune exited PIDs to keep set compact
            for (auto it = known_pids.begin(); it != known_pids.end(); ) {
                if (alive.find(*it) == alive.end()) it = known_pids.erase(it);
                else ++it;
            }
        }
        return 0;
    }

    static DWORD WINAPI fs_thread_fn(LPVOID param) {
        auto* self = reinterpret_cast<Impl*>(param);

        std::vector<std::wstring> dirs = default_install_dirs();
        for (const auto& d : self->opts.extra_dirs) {
            if (!d.empty() && dir_exists_w(d)) dirs.push_back(d);
        }

        // Deduplicate watched directories
        std::vector<std::wstring> uniq;
        std::unordered_set<std::wstring> seen_dirs;
        for (const auto& d : dirs) {
            std::wstring low = to_lower_w(d);
            if (dir_exists_w(d) && seen_dirs.insert(low).second) {
                uniq.push_back(d);
            }
        }
        if (uniq.empty()) return 0;

        struct DirWatch {
            std::wstring root;
            HANDLE hDir = INVALID_HANDLE_VALUE;
            HANDLE hEv = nullptr;
            OVERLAPPED ov = {};
            std::vector<uint8_t> buf;
            bool pending = false;
        };

        std::vector<DirWatch> watches;
        watches.reserve(uniq.size());
        for (const auto& d : uniq) {
            HANDLE hd = CreateFileW(d.c_str(), FILE_LIST_DIRECTORY,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
            if (hd == INVALID_HANDLE_VALUE) continue;
            DirWatch w;
            w.root = d;
            w.hDir = hd;
            w.hEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            w.buf.resize(16384);
            watches.push_back(std::move(w));
            if (watches.size() >= 16) break; // Respect WaitForMultipleObjects cap
        }
        if (watches.empty()) return 0;

        auto arm_watch = [](DirWatch& w) {
            ResetEvent(w.hEv);
            w.ov = {};
            w.ov.hEvent = w.hEv;
            DWORD bytes = 0;
            w.pending = ReadDirectoryChangesW(
                w.hDir, w.buf.data(), static_cast<DWORD>(w.buf.size()), TRUE,
                FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_CREATION,
                &bytes, &w.ov, nullptr) != FALSE;
        };

        for (auto& w : watches) arm_watch(w);

        std::unordered_map<std::wstring, DWORD> recent_seen;
        std::vector<HANDLE> wait_handles;
        wait_handles.push_back(self->stop_event);
        for (auto& w : watches) wait_handles.push_back(w.hEv);

        while (true) {
            DWORD r = WaitForMultipleObjects(static_cast<DWORD>(wait_handles.size()),
                                             wait_handles.data(), FALSE, INFINITE);
            if (r == WAIT_OBJECT_0 || r == WAIT_FAILED) break;
            size_t idx = static_cast<size_t>(r - WAIT_OBJECT_0 - 1);
            if (idx >= watches.size()) continue;

            DirWatch& w = watches[idx];
            DWORD transferred = 0;
            if (GetOverlappedResult(w.hDir, &w.ov, &transferred, FALSE) && transferred > 0) {
                size_t off = 0;
                while (off + sizeof(FILE_NOTIFY_INFORMATION) <= transferred) {
                    const auto* fni = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(w.buf.data() + off);
                    if (fni->Action == FILE_ACTION_ADDED || fni->Action == FILE_ACTION_RENAMED_NEW_NAME) {
                        std::wstring rel(fni->FileName, fni->FileNameLength / sizeof(wchar_t));
                        std::wstring full = w.root;
                        if (!full.empty() && full.back() != L'\\') full += L'\\';
                        full += rel;

                        if (ends_with_exe(full) && !is_process_excluded(full) && !is_path_system_protected(full)) {
                            std::wstring key = to_lower_w(full);
                            DWORD now = GetTickCount();
                            if (recent_seen.find(key) == recent_seen.end() || (now - recent_seen[key]) > 3000) {
                                recent_seen[key] = now;
                                std::string fname = to_lower_a(wide_to_utf8(get_filename_w(full)));
                                if (!contains_ci(self->opts.watch_ignore, fname)) {
                                    // Brief debounce so installer finishes writing PE headers
                                    if (WaitForSingleObject(self->stop_event, 350) != WAIT_TIMEOUT) break;
                                    auto info = inspect_binary(full);
                                    bool forced = contains_ci(self->opts.watch_always, fname);
                                    if (info.valid && !info.is_dll &&
                                        (forced || info.legacy_score >= self->opts.min_score)) {
                                        WatchEvent ev;
                                        ev.kind = WatchEvent::Kind::NewProgramInstalled;
                                        ev.pid = 0;
                                        ev.exe_path = full;
                                        ev.info = info;
                                        ev.action_message = "New legacy program installed (" +
                                                            std::string(to_string(info.kind)) +
                                                            ", score " + std::to_string(info.legacy_score) + ")";
                                        self->emit(ev);
                                    }
                                }
                            }
                        }
                    }
                    if (fni->NextEntryOffset == 0) break;
                    off += fni->NextEntryOffset;
                }
            }
            arm_watch(w);
        }

        for (auto& w : watches) {
            CancelIo(w.hDir);
            CloseHandle(w.hDir);
            CloseHandle(w.hEv);
        }
        return 0;
    }
};

ProgramWatcher::ProgramWatcher() : impl_(new Impl()) {}

ProgramWatcher::~ProgramWatcher() {
    stop();
    delete impl_;
    impl_ = nullptr;
}

std::vector<std::wstring> ProgramWatcher::default_install_dirs() {
    std::vector<std::wstring> out;
    auto push_if_exists = [&](const std::wstring& p) {
        if (!p.empty() && dir_exists_w(p)) out.push_back(p);
    };
    push_if_exists(L"C:\\Program Files");
    push_if_exists(L"C:\\Program Files (x86)");
    wchar_t buf[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) > 0) {
        push_if_exists(std::wstring(buf) + L"\\Programs");
    }
    if (GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH) > 0) {
        push_if_exists(std::wstring(buf) + L"\\Desktop");
    }
    return out;
}

bool ProgramWatcher::start(const WatchOptions& opts, WatchEventCallback cb) {
    stop();
    impl_->opts = opts;
    if (impl_->opts.runtime_dir.empty()) impl_->opts.runtime_dir = get_module_dir_w();
    {
        LockGuard lk(impl_->mutex);
        impl_->callback = std::move(cb);
    }
    impl_->stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!impl_->stop_event) return false;

    InterlockedExchange(&impl_->running, 1);
    if (opts.watch_processes) {
        impl_->proc_thread = CreateThread(nullptr, 0, &Impl::proc_thread_fn, impl_, 0, nullptr);
    }
    if (opts.watch_install_dirs) {
        impl_->fs_thread = CreateThread(nullptr, 0, &Impl::fs_thread_fn, impl_, 0, nullptr);
    }
    return true;
}

void ProgramWatcher::stop() {
    if (!impl_) return;
    if (InterlockedExchange(&impl_->running, 0) == 0 && !impl_->stop_event) return;
    if (impl_->stop_event) SetEvent(impl_->stop_event);
    if (impl_->proc_thread) {
        WaitForSingleObject(impl_->proc_thread, 4000);
        CloseHandle(impl_->proc_thread);
        impl_->proc_thread = nullptr;
    }
    if (impl_->fs_thread) {
        WaitForSingleObject(impl_->fs_thread, 4000);
        CloseHandle(impl_->fs_thread);
        impl_->fs_thread = nullptr;
    }
    if (impl_->stop_event) {
        CloseHandle(impl_->stop_event);
        impl_->stop_event = nullptr;
    }
}

bool ProgramWatcher::is_running() const {
    return impl_ && InterlockedCompareExchange(&impl_->running, 0, 0) != 0;
}

WatchOptions ProgramWatcher::options() const {
    return impl_ ? impl_->opts : WatchOptions{};
}

} // namespace fr
