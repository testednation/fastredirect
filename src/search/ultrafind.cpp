#include "fastredirect/ultrafind.h"
#include <winioctl.h>
#include <tlhelp32.h>
#include <shlobj.h>
#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <unordered_map>

namespace fr {

namespace {

static const CLSID kFrClsidShellLink = {0x00021401, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const IID kFrIidShellLinkW = {0x000214F9, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const IID kFrIidPersistFile = {0x0000010B, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

struct FrReadUsnJournalDataV0 {
    USN StartUsn;
    DWORD ReasonMask;
    DWORD ReturnOnlyOnClose;
    DWORDLONG Timeout;
    DWORDLONG BytesToWaitFor;
    DWORDLONG UsnJournalID;
};

struct EverythingApi {
    HMODULE mod = nullptr;
    void (WINAPI* SetSearchW)(LPCWSTR) = nullptr;
    void (WINAPI* SetRequestFlags)(DWORD) = nullptr;
    void (WINAPI* SetMax)(DWORD) = nullptr;
    BOOL (WINAPI* IsDBLoaded)() = nullptr;
    BOOL (WINAPI* QueryW)(BOOL) = nullptr;
    DWORD (WINAPI* GetNumResults)() = nullptr;
    DWORD (WINAPI* GetResultFullPathNameW)(DWORD, LPWSTR, DWORD) = nullptr;
    void (WINAPI* Reset)() = nullptr;

    ~EverythingApi() {
        if (mod) FreeLibrary(mod);
    }

    bool load(std::wstring* out_path = nullptr) {
        const wchar_t* dll_name = (sizeof(void*) == 8) ? L"Everything64.dll" : L"Everything32.dll";
        std::wstring mod_dir = get_module_dir_w();
        std::vector<std::wstring> candidates = {
            mod_dir + L"\\" + dll_name,
            mod_dir + L"\\third_party\\everything\\" + dll_name,
            get_directory_w(mod_dir) + L"\\third_party\\everything\\" + dll_name,
            L"C:\\Program Files\\Everything\\" + std::wstring(dll_name),
            dll_name
        };
        for (const auto& p : candidates) {
            if (p != dll_name && !file_exists_w(p)) continue;
            HMODULE h = LoadLibraryW(p.c_str());
            if (!h) continue;
            auto pSetSearch = reinterpret_cast<void(WINAPI*)(LPCWSTR)>(GetProcAddress(h, "Everything_SetSearchW"));
            auto pSetFlags = reinterpret_cast<void(WINAPI*)(DWORD)>(GetProcAddress(h, "Everything_SetRequestFlags"));
            auto pSetMax = reinterpret_cast<void(WINAPI*)(DWORD)>(GetProcAddress(h, "Everything_SetMax"));
            auto pIsDB = reinterpret_cast<BOOL(WINAPI*)()>(GetProcAddress(h, "Everything_IsDBLoaded"));
            auto pQuery = reinterpret_cast<BOOL(WINAPI*)(BOOL)>(GetProcAddress(h, "Everything_QueryW"));
            auto pNum = reinterpret_cast<DWORD(WINAPI*)()>(GetProcAddress(h, "Everything_GetNumResults"));
            auto pPath = reinterpret_cast<DWORD(WINAPI*)(DWORD, LPWSTR, DWORD)>(GetProcAddress(h, "Everything_GetResultFullPathNameW"));
            auto pReset = reinterpret_cast<void(WINAPI*)()>(GetProcAddress(h, "Everything_Reset"));
            if (pSetSearch && pIsDB && pQuery && pNum && pPath) {
                mod = h;
                SetSearchW = pSetSearch;
                SetRequestFlags = pSetFlags;
                SetMax = pSetMax;
                IsDBLoaded = pIsDB;
                QueryW = pQuery;
                GetNumResults = pNum;
                GetResultFullPathNameW = pPath;
                Reset = pReset;
                if (out_path) *out_path = p;
                return true;
            }
            FreeLibrary(h);
        }
        return false;
    }
};

// XP-safe MFT_ENUM_DATA_V0 layout (identical from Windows 2000/XP through Windows 11)
struct FrMftEnumDataV0 {
    DWORDLONG StartFileReferenceNumber;
    USN LowUsn;
    USN HighUsn;
};

struct FrUsnJournalDataV0 {
    DWORDLONG UsnJournalID;
    USN FirstUsn;
    USN NextUsn;
    USN LowestValidUsn;
    USN MaxUsn;
    DWORDLONG MaximumSize;
    DWORDLONG AllocationDelta;
};

struct FrUsnRecordV2 {
    DWORD RecordLength;
    WORD MajorVersion;
    WORD MinorVersion;
    DWORDLONG FileReferenceNumber;
    DWORDLONG ParentFileReferenceNumber;
    USN Usn;
    LARGE_INTEGER TimeStamp;
    DWORD Reason;
    DWORD SourceInfo;
    DWORD SecurityId;
    DWORD FileAttributes;
    WORD FileNameLength;
    WORD FileNameOffset;
    WCHAR FileName[1];
};

inline double qpc_ms(LARGE_INTEGER t0, LARGE_INTEGER t1, LARGE_INTEGER freq) {
    if (freq.QuadPart <= 0) return 0.0;
    return static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
}

bool has_exe_or_com_ext(const std::wstring& name, bool include_dlls) {
    if (name.size() < 4) return false;
    std::wstring ext = to_lower_w(name.substr(name.size() - 4));
    if (ext == L".exe" || ext == L".com") return true;
    if (include_dlls && ext == L".dll") return true;
    return false;
}

bool is_fast_skip_dir_name(const std::wstring& lower_name) {
    return lower_name == L"winsxs" || lower_name == L"windowsapps" ||
           lower_name == L"$recycle.bin" || lower_name == L"system volume information" ||
           lower_name == L"node_modules" || lower_name == L".git" ||
           lower_name == L"servicing" || lower_name == L"assembly";
}

struct InspectWorkContext {
    const std::vector<std::wstring>* paths = nullptr;
    const UltraFindOptions* opts = nullptr;
    volatile LONG next_idx = 0;
    Mutex out_mutex;
    std::vector<UltraFindEntry> results;
};

DWORD WINAPI inspect_worker_proc(LPVOID param) {
    auto* ctx = reinterpret_cast<InspectWorkContext*>(param);
    const size_t n = ctx->paths->size();
    std::vector<UltraFindEntry> local;
    local.reserve(64);

    while (true) {
        LONG i = InterlockedIncrement(&ctx->next_idx) - 1;
        if (i < 0 || static_cast<size_t>(i) >= n) break;

        const std::wstring& p = (*ctx->paths)[static_cast<size_t>(i)];
        if (ctx->opts->skip_system_dirs && is_path_system_protected(p)) continue;
        if (is_process_excluded(p)) continue;

        auto info = inspect_binary(p);
        if (!info.valid) continue;
        if (!ctx->opts->include_dlls && info.is_dll) continue;
        if (info.legacy_score < ctx->opts->min_score) continue;

        UltraFindEntry e;
        e.info = std::move(info);
        WIN32_FILE_ATTRIBUTE_DATA fad = {};
        if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) {
            e.file_size = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            e.mtime_utc = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) |
                          fad.ftLastWriteTime.dwLowDateTime;
        }
        e.lower_name = to_lower_a(wide_to_utf8(get_filename_w(p)));
        e.lower_path = to_lower_a(wide_to_utf8(p));
        local.push_back(std::move(e));
    }

    if (!local.empty()) {
        LockGuard lk(ctx->out_mutex);
        ctx->results.insert(ctx->results.end(),
                            std::make_move_iterator(local.begin()),
                            std::make_move_iterator(local.end()));
    }
    return 0;
}

std::vector<UltraFindEntry> inspect_paths_parallel(const std::vector<std::wstring>& paths,
                                                   const UltraFindOptions& opts) {
    if (paths.empty()) return {};

    int workers = opts.worker_threads;
    if (workers <= 0) {
        SYSTEM_INFO si = {};
        GetSystemInfo(&si);
        workers = static_cast<int>(si.dwNumberOfProcessors);
        if (workers < 2) workers = 2;
        if (workers > 8) workers = 8;
    }
    if (paths.size() < 16) workers = 1;

    InspectWorkContext ctx;
    ctx.paths = &paths;
    ctx.opts = &opts;

    if (workers == 1) {
        inspect_worker_proc(&ctx);
    } else {
        std::vector<HANDLE> threads;
        threads.reserve(static_cast<size_t>(workers));
        for (int t = 0; t < workers; ++t) {
            HANDLE h = CreateThread(nullptr, 0, inspect_worker_proc, &ctx, 0, nullptr);
            if (h) threads.push_back(h);
        }
        if (!threads.empty()) {
            WaitForMultipleObjects(static_cast<DWORD>(threads.size()), threads.data(), TRUE, INFINITE);
            for (HANDLE h : threads) CloseHandle(h);
        }
    }

    std::sort(ctx.results.begin(), ctx.results.end(), [](const UltraFindEntry& a, const UltraFindEntry& b) {
        if (a.info.legacy_score != b.info.legacy_score) return a.info.legacy_score > b.info.legacy_score;
        return a.lower_name < b.lower_name;
    });
    if (opts.max_results > 0 && static_cast<int>(ctx.results.size()) > opts.max_results) {
        ctx.results.resize(static_cast<size_t>(opts.max_results));
    }
    return ctx.results;
}

// Direct NTFS Master File Table enumeration via FSCTL_ENUM_USN_DATA
bool enumerate_volume_mft_paths(wchar_t drive_letter, const UltraFindOptions& opts,
                                std::vector<std::wstring>& out_paths,
                                uint64_t& out_total_records) {
    wchar_t vol_path[16];
    swprintf(vol_path, 16, L"\\\\.\\%c:", drive_letter);

    ScopedHandle hVol(CreateFileW(vol_path, GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, 0, nullptr));
    if (!hVol) return false;

    FrUsnJournalDataV0 jdata = {};
    DWORD bytes = 0;
    if (!DeviceIoControl(hVol.get(), FSCTL_QUERY_USN_JOURNAL, nullptr, 0,
                         &jdata, sizeof(jdata), &bytes, nullptr)) {
        return false;
    }

    struct DirNode {
        DWORDLONG parent;
        std::wstring name;
    };
    struct FileNode {
        DWORDLONG parent;
        std::wstring name;
    };

    std::unordered_map<DWORDLONG, DirNode> dirs;
    dirs.reserve(32768);
    std::vector<FileNode> files;
    files.reserve(8192);

    FrMftEnumDataV0 med = {};
    med.StartFileReferenceNumber = 0;
    med.LowUsn = 0;
    med.HighUsn = jdata.NextUsn;

    std::vector<uint8_t> buf(256 * 1024);
    uint64_t records = 0;

    while (DeviceIoControl(hVol.get(), FSCTL_ENUM_USN_DATA, &med, sizeof(med),
                           buf.data(), static_cast<DWORD>(buf.size()), &bytes, nullptr)) {
        if (bytes <= sizeof(USN)) break;
        med.StartFileReferenceNumber = *reinterpret_cast<DWORDLONG*>(buf.data());

        DWORD offset = sizeof(USN);
        while (offset + sizeof(FrUsnRecordV2) <= bytes) {
            const auto* rec = reinterpret_cast<const FrUsnRecordV2*>(buf.data() + offset);
            if (rec->RecordLength == 0 || offset + rec->RecordLength > bytes) break;
            ++records;

            if (rec->FileNameLength > 0 &&
                rec->FileNameOffset + rec->FileNameLength <= rec->RecordLength) {
                const wchar_t* name_ptr = reinterpret_cast<const wchar_t*>(
                    reinterpret_cast<const uint8_t*>(rec) + rec->FileNameOffset);
                std::wstring name(name_ptr, rec->FileNameLength / sizeof(wchar_t));
                if (rec->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    dirs[rec->FileReferenceNumber] = {rec->ParentFileReferenceNumber, std::move(name)};
                } else if (has_exe_or_com_ext(name, opts.include_dlls)) {
                    files.push_back({rec->ParentFileReferenceNumber, std::move(name)});
                }
            }
            offset += rec->RecordLength;
        }
        if (opts.on_progress && (records % 50000 < 4096)) {
            opts.on_progress(records, files.size(), "NTFS MFT enumeration");
        }
    }

    out_total_records = records;
    wchar_t root_prefix[4] = {drive_letter, L':', L'\\', L'\0'};
    std::wstring root_str(root_prefix);

    // Reconstruct full paths from parent directory references (with memoized cache)
    std::unordered_map<DWORDLONG, std::wstring> path_cache;
    path_cache.reserve(dirs.size());

    auto resolve_dir = [&](DWORDLONG ref) -> std::wstring {
        std::vector<DWORDLONG> chain;
        DWORDLONG cur = ref;
        int guard = 0;
        while (guard++ < 64) {
            auto cit = path_cache.find(cur);
            if (cit != path_cache.end()) {
                std::wstring base = cit->second;
                for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                    auto dit = dirs.find(*it);
                    if (dit != dirs.end()) {
                        if (!base.empty() && base.back() != L'\\') base.push_back(L'\\');
                        base += dit->second.name;
                    }
                    path_cache[*it] = base;
                }
                return base;
            }
            auto dit = dirs.find(cur);
            if (dit == dirs.end()) break;
            chain.push_back(cur);
            if (dit->second.parent == cur) break;
            cur = dit->second.parent;
        }
        std::wstring built = root_str;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            auto dit = dirs.find(*it);
            if (dit != dirs.end()) {
                if (!built.empty() && built.back() != L'\\') built.push_back(L'\\');
                built += dit->second.name;
            }
            path_cache[*it] = built;
        }
        return built;
    };

    out_paths.reserve(files.size());
    for (const auto& f : files) {
        std::wstring parent_path = resolve_dir(f.parent);
        if (opts.skip_system_dirs) {
            std::wstring lp = to_lower_w(parent_path);
            if (lp.find(L"\\winsxs") != std::wstring::npos ||
                lp.find(L"\\windowsapps") != std::wstring::npos ||
                lp.find(L"\\$recycle.bin") != std::wstring::npos ||
                lp.find(L"\\windows\\system32") != std::wstring::npos ||
                lp.find(L"\\windows\\syswow64") != std::wstring::npos ||
                lp.find(L"\\windows\\servicing") != std::wstring::npos) {
                continue;
            }
        }
        if (!parent_path.empty() && parent_path.back() != L'\\') parent_path.push_back(L'\\');
        out_paths.push_back(parent_path + f.name);
    }
    return true;
}

struct DirWalkContext {
    Mutex q_mutex;
    std::vector<std::pair<std::wstring, int>> queue;
    Mutex res_mutex;
    std::vector<std::wstring> found_paths;
    volatile LONG active_workers = 0;
    volatile LONG total_visited = 0;
    const UltraFindOptions* opts = nullptr;
};

void walk_subtree(const std::wstring& dir, int depth, int max_depth,
                  const UltraFindOptions& opts,
                  std::vector<std::wstring>& local_found,
                  LONG& local_visited) {
    if (depth > max_depth) return;
    if (opts.skip_system_dirs && is_path_system_protected(dir + L"\\x.exe")) return;

    std::wstring pat = dir;
    if (!pat.empty() && pat.back() != L'\\') pat.push_back(L'\\');
    pat.push_back(L'*');

    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        ++local_visited;
        std::wstring full = dir;
        if (!full.empty() && full.back() != L'\\') full.push_back(L'\\');
        full += fd.cFileName;

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                if (opts.skip_system_dirs && is_fast_skip_dir_name(to_lower_w(fd.cFileName))) continue;
                walk_subtree(full, depth + 1, max_depth, opts, local_found, local_visited);
            }
        } else {
            if (has_exe_or_com_ext(fd.cFileName, opts.include_dlls)) {
                local_found.push_back(std::move(full));
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

DWORD WINAPI dir_walk_worker(LPVOID param) {
    auto* ctx = reinterpret_cast<DirWalkContext*>(param);
    std::vector<std::wstring> local_found;
    LONG local_visited = 0;

    while (true) {
        std::pair<std::wstring, int> job;
        {
            LockGuard lk(ctx->q_mutex);
            if (ctx->queue.empty()) break;
            job = std::move(ctx->queue.back());
            ctx->queue.pop_back();
        }
        walk_subtree(job.first, job.second, ctx->opts->max_depth, *ctx->opts, local_found, local_visited);
    }

    InterlockedExchangeAdd(&ctx->total_visited, local_visited);
    if (!local_found.empty()) {
        LockGuard lk(ctx->res_mutex);
        ctx->found_paths.insert(ctx->found_paths.end(),
                                std::make_move_iterator(local_found.begin()),
                                std::make_move_iterator(local_found.end()));
    }
    return 0;
}

// Binary serialization helpers for FRIDX1 index cache
void write_u32(std::vector<uint8_t>& b, uint32_t v) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
    b.insert(b.end(), p, p + 4);
}
void write_u64(std::vector<uint8_t>& b, uint64_t v) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
    b.insert(b.end(), p, p + 8);
}
void write_str(std::vector<uint8_t>& b, const std::string& s) {
    write_u32(b, static_cast<uint32_t>(s.size()));
    b.insert(b.end(), s.begin(), s.end());
}

bool read_u32(const std::vector<uint8_t>& b, size_t& off, uint32_t& v) {
    if (off + 4 > b.size()) return false;
    std::memcpy(&v, b.data() + off, 4);
    off += 4;
    return true;
}
bool read_u64(const std::vector<uint8_t>& b, size_t& off, uint64_t& v) {
    if (off + 8 > b.size()) return false;
    std::memcpy(&v, b.data() + off, 8);
    off += 8;
    return true;
}
bool read_str(const std::vector<uint8_t>& b, size_t& off, std::string& s) {
    uint32_t len = 0;
    if (!read_u32(b, off, len) || off + len > b.size() || len > 1024 * 1024) return false;
    s.assign(reinterpret_cast<const char*>(b.data() + off), len);
    off += len;
    return true;
}

} // namespace

std::vector<UltraFindEntry> UltraFindEngine::scan_directory_parallel(const std::wstring& root_dir,
                                                                     const UltraFindOptions& opts,
                                                                     UltraFindStats* out_stats) {
    LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    DirWalkContext ctx;
    ctx.opts = &opts;

    // Seed top-level subdirectories into the parallel work queue
    std::wstring pat = root_dir;
    if (!pat.empty() && pat.back() != L'\\') pat.push_back(L'\\');
    pat.push_back(L'*');

    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            InterlockedIncrement(&ctx.total_visited);
            std::wstring full = root_dir;
            if (!full.empty() && full.back() != L'\\') full.push_back(L'\\');
            full += fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                    if (opts.skip_system_dirs && is_fast_skip_dir_name(to_lower_w(fd.cFileName))) continue;
                    ctx.queue.push_back({std::move(full), 1});
                }
            } else if (has_exe_or_com_ext(fd.cFileName, opts.include_dlls)) {
                ctx.found_paths.push_back(std::move(full));
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    int nthreads = opts.worker_threads > 0 ? opts.worker_threads : 4;
    if (ctx.queue.size() < 2) nthreads = 1;
    if (nthreads > 8) nthreads = 8;

    if (nthreads == 1) {
        dir_walk_worker(&ctx);
    } else {
        std::vector<HANDLE> th;
        for (int i = 0; i < nthreads; ++i) {
            HANDLE t = CreateThread(nullptr, 0, dir_walk_worker, &ctx, 0, nullptr);
            if (t) th.push_back(t);
        }
        if (!th.empty()) {
            WaitForMultipleObjects(static_cast<DWORD>(th.size()), th.data(), TRUE, INFINITE);
            for (HANDLE t : th) CloseHandle(t);
        }
    }

    if (opts.on_progress) {
        opts.on_progress(static_cast<uint64_t>(ctx.total_visited), ctx.found_paths.size(), "Inspecting PE headers");
    }

    auto entries = inspect_paths_parallel(ctx.found_paths, opts);
    QueryPerformanceCounter(&t1);

    if (out_stats) {
        out_stats->method = "Parallel Directory";
        out_stats->total_records = static_cast<uint64_t>(ctx.total_visited);
        out_stats->exes_found = ctx.found_paths.size();
        out_stats->exes_indexed = entries.size();
        out_stats->elapsed_ms = qpc_ms(t0, t1, freq);
        out_stats->used_mft = false;
    }
    return entries;
}

std::vector<UltraFindEntry> UltraFindEngine::scan_volume(const std::wstring& root_or_drive,
                                                         const UltraFindOptions& opts,
                                                         UltraFindStats* out_stats) {
    // Check if target is a drive root like "C:", "C:\", "D:\"
    bool is_drive_root = (root_or_drive.size() == 2 && root_or_drive[1] == L':') ||
                         (root_or_drive.size() == 3 && root_or_drive[1] == L':' &&
                          (root_or_drive[2] == L'\\' || root_or_drive[2] == L'/'));
    if (!is_drive_root) {
        return scan_directory_parallel(root_or_drive, opts, out_stats);
    }

    wchar_t drive = static_cast<wchar_t>(towupper(root_or_drive[0]));
    LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    std::vector<std::wstring> mft_paths;
    uint64_t total_records = 0;
    if (enumerate_volume_mft_paths(drive, opts, mft_paths, total_records)) {
        if (opts.on_progress) {
            opts.on_progress(total_records, mft_paths.size(), "Inspecting MFT executables");
        }
        auto entries = inspect_paths_parallel(mft_paths, opts);
        QueryPerformanceCounter(&t1);
        if (out_stats) {
            out_stats->method = "NTFS MFT";
            out_stats->total_records = total_records;
            out_stats->exes_found = mft_paths.size();
            out_stats->exes_indexed = entries.size();
            out_stats->elapsed_ms = qpc_ms(t0, t1, freq);
            out_stats->used_mft = true;
        }
        return entries;
    }

    // Graceful fallback to parallel directory scan when non-admin or non-NTFS
    wchar_t root_str[4] = {drive, L':', L'\\', L'\0'};
    return scan_directory_parallel(root_str, opts, out_stats);
}

std::vector<UltraFindEntry> UltraFindEngine::scan_all_fixed_drives(const UltraFindOptions& opts,
                                                                   UltraFindStats* out_stats) {
    LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    std::vector<UltraFindEntry> all;
    uint64_t tot_rec = 0, tot_exes = 0;
    bool any_mft = false;

    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[4] = {static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0'};
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        UltraFindStats st;
        auto part = scan_volume(root, opts, &st);
        tot_rec += st.total_records;
        tot_exes += st.exes_found;
        if (st.used_mft) any_mft = true;
        all.insert(all.end(), std::make_move_iterator(part.begin()), std::make_move_iterator(part.end()));
    }

    std::sort(all.begin(), all.end(), [](const UltraFindEntry& a, const UltraFindEntry& b) {
        if (a.info.legacy_score != b.info.legacy_score) return a.info.legacy_score > b.info.legacy_score;
        return a.lower_name < b.lower_name;
    });
    QueryPerformanceCounter(&t1);

    if (out_stats) {
        out_stats->method = any_mft ? "NTFS MFT (All Fixed Drives)" : "Parallel Directory (All Fixed Drives)";
        out_stats->total_records = tot_rec;
        out_stats->exes_found = tot_exes;
        out_stats->exes_indexed = all.size();
        out_stats->elapsed_ms = qpc_ms(t0, t1, freq);
        out_stats->used_mft = any_mft;
    }
    return all;
}

std::vector<UltraFindEntry> UltraFindEngine::scan_running_processes(UltraFindStats* out_stats) {
    LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    using PfnQueryFullName = BOOL(WINAPI*)(HANDLE, DWORD, LPWSTR, PDWORD);
    HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
    auto pQueryFull = reinterpret_cast<PfnQueryFullName>(
        hK32 ? GetProcAddress(hK32, "QueryFullProcessImageNameW") : nullptr);

    std::vector<std::wstring> paths;
    std::unordered_map<std::wstring, DWORD> path_to_pid;
    std::set<std::wstring> seen;
    uint64_t proc_count = 0;

    ScopedHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (snap) {
        PROCESSENTRY32W pe = {};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap.get(), &pe)) {
            do {
                ++proc_count;
                if (pe.th32ProcessID == 0 || pe.th32ProcessID == 4) continue;
                std::wstring path;

                // Try QueryFullProcessImageNameW (Vista+), fallback to TH32CS_SNAPMODULE (XP+)
                if (pQueryFull) {
                    ScopedHandle hp(OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */,
                                                FALSE, pe.th32ProcessID));
                    if (hp) {
                        wchar_t buf[MAX_PATH * 2] = {};
                        DWORD len = static_cast<DWORD>(sizeof(buf) / sizeof(wchar_t));
                        if (pQueryFull(hp.get(), 0, buf, &len) && len > 0) {
                            path.assign(buf, len);
                        }
                    }
                }
                if (path.empty()) {
                    ScopedHandle msnap(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pe.th32ProcessID));
                    if (msnap) {
                        MODULEENTRY32W me = {};
                        me.dwSize = sizeof(me);
                        if (Module32FirstW(msnap.get(), &me)) {
                            path = me.szExePath;
                        }
                    }
                }
                if (!path.empty() && file_exists_w(path)) {
                    std::wstring key = to_lower_w(path);
                    if (seen.insert(key).second) {
                        path_to_pid[key] = pe.th32ProcessID;
                        paths.push_back(std::move(path));
                    }
                }
            } while (Process32NextW(snap.get(), &pe));
        }
    }

    UltraFindOptions opts;
    opts.skip_system_dirs = true;
    opts.min_score = 0;
    auto entries = inspect_paths_parallel(paths, opts);
    for (auto& e : entries) {
        auto it = path_to_pid.find(to_lower_w(e.info.path));
        if (it != path_to_pid.end()) e.running_pid = it->second;
    }
    QueryPerformanceCounter(&t1);

    if (out_stats) {
        out_stats->method = "Running Processes";
        out_stats->total_records = proc_count;
        out_stats->exes_found = paths.size();
        out_stats->exes_indexed = entries.size();
        out_stats->elapsed_ms = qpc_ms(t0, t1, freq);
        out_stats->used_mft = false;
    }
    return entries;
}

std::wstring UltraFindEngine::default_index_path() {
    wchar_t appdata[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", appdata, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 32) {
        std::wstring dir = std::wstring(appdata, n) + L"\\FastRedirect";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\ultrafind.idx";
    }
    return get_module_dir_w() + L"\\ultrafind.idx";
}

bool UltraFindEngine::is_everything_available(std::wstring* out_dll_path) {
    EverythingApi api;
    if (!api.load(out_dll_path)) return false;
    return api.IsDBLoaded && api.IsDBLoaded() != FALSE;
}

std::vector<UltraFindEntry> UltraFindEngine::scan_via_everything(const UltraFindOptions& opts,
                                                                 UltraFindStats* out_stats) {
    LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    EverythingApi api;
    if (!api.load() || !api.IsDBLoaded()) {
        if (out_stats) {
            out_stats->method = "Everything SDK (unavailable)";
            out_stats->used_everything = false;
        }
        return {};
    }

    if (api.Reset) api.Reset();
    if (api.SetRequestFlags) api.SetRequestFlags(0x00000001 /* FILE_NAME */ | 0x00000002 /* PATH */);
    if (api.SetMax && opts.max_results > 0) api.SetMax(static_cast<DWORD>(opts.max_results * 2));
    api.SetSearchW(opts.include_dlls ? L"ext:exe;com;dll" : L"ext:exe;com");

    if (!api.QueryW(TRUE)) {
        if (out_stats) {
            out_stats->method = "Everything SDK (query failed)";
            out_stats->used_everything = false;
        }
        return {};
    }

    DWORD count = api.GetNumResults();
    std::vector<std::wstring> paths;
    paths.reserve(count);
    wchar_t buf[MAX_PATH * 4];
    for (DWORD i = 0; i < count; ++i) {
        DWORD len = api.GetResultFullPathNameW(i, buf, static_cast<DWORD>(sizeof(buf) / sizeof(wchar_t)));
        if (len == 0) continue;
        std::wstring full(buf, len);
        if (opts.skip_system_dirs) {
            std::wstring lp = to_lower_w(full);
            if (lp.find(L"\\winsxs\\") != std::wstring::npos ||
                lp.find(L"\\windowsapps\\") != std::wstring::npos ||
                lp.find(L"\\$recycle.bin\\") != std::wstring::npos ||
                lp.find(L"\\windows\\system32\\") != std::wstring::npos ||
                lp.find(L"\\windows\\syswow64\\") != std::wstring::npos ||
                lp.find(L"\\windows\\servicing\\") != std::wstring::npos) {
                continue;
            }
        }
        paths.push_back(std::move(full));
    }

    if (opts.on_progress) {
        opts.on_progress(count, paths.size(), "Inspecting Everything results");
    }
    auto entries = inspect_paths_parallel(paths, opts);
    QueryPerformanceCounter(&t1);

    if (out_stats) {
        out_stats->method = "Everything SDK";
        out_stats->total_records = count;
        out_stats->exes_found = paths.size();
        out_stats->exes_indexed = entries.size();
        out_stats->elapsed_ms = qpc_ms(t0, t1, freq);
        out_stats->used_mft = false;
        out_stats->used_everything = true;
    }
    return entries;
}

std::vector<UltraFindEntry> UltraFindEngine::scan_best_available(const UltraFindOptions& opts,
                                                                 UltraFindStats* out_stats) {
    if (is_everything_available()) {
        UltraFindStats ev_st;
        auto res = scan_via_everything(opts, &ev_st);
        if (ev_st.used_everything && !res.empty()) {
            if (out_stats) *out_stats = ev_st;
            return res;
        }
    }
    return scan_all_fixed_drives(opts, out_stats);
}

std::vector<UsnVolumeCheckpoint> UltraFindEngine::capture_current_usn_checkpoints() {
    std::vector<UsnVolumeCheckpoint> out;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        wchar_t drv = static_cast<wchar_t>(L'A' + i);
        wchar_t root[4] = {drv, L':', L'\\', L'\0'};
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        wchar_t vol[16];
        swprintf(vol, 16, L"\\\\.\\%c:", drv);
        ScopedHandle hVol(CreateFileW(vol, GENERIC_READ,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, 0, nullptr));
        if (!hVol) continue;
        FrUsnJournalDataV0 jdata = {};
        DWORD bytes = 0;
        if (DeviceIoControl(hVol.get(), FSCTL_QUERY_USN_JOURNAL, nullptr, 0,
                            &jdata, sizeof(jdata), &bytes, nullptr)) {
            UsnVolumeCheckpoint cp;
            cp.drive_letter = drv;
            cp.journal_id = jdata.UsnJournalID;
            cp.next_usn = jdata.NextUsn;
            out.push_back(cp);
        }
    }
    return out;
}

bool UltraFindEngine::sync_usn_deltas(std::vector<UltraFindEntry>& entries,
                                      const std::wstring& index_path,
                                      const UltraFindOptions& opts,
                                      UltraFindStats* out_stats) {
    LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    std::vector<UsnVolumeCheckpoint> saved_cps;
    if (entries.empty()) {
        load_index(index_path, entries, nullptr, &saved_cps);
    } else {
        std::vector<UltraFindEntry> dummy;
        load_index(index_path, dummy, nullptr, &saved_cps);
    }
    if (saved_cps.empty()) {
        saved_cps = capture_current_usn_checkpoints();
        save_index(index_path, entries, &saved_cps);
        QueryPerformanceCounter(&t1);
        if (out_stats) {
            out_stats->method = "USN Delta Sync (initialized)";
            out_stats->exes_indexed = entries.size();
            out_stats->elapsed_ms = qpc_ms(t0, t1, freq);
        }
        return true;
    }

    // Dynamic Vista+ OpenFileById + GetFinalPathNameByHandleW for resolving FRNs cleanly (XP-safe!)
    HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
    struct FrFileIdDesc {
        DWORD dwSize;
        DWORD Type; // 0 = FileIdType
        LARGE_INTEGER FileId;
    };
    using PfnOpenFileById = HANDLE(WINAPI*)(HANDLE, const FrFileIdDesc*, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD);
    using PfnGetFinalPath = DWORD(WINAPI*)(HANDLE, LPWSTR, DWORD, DWORD);
    auto pOpenById = reinterpret_cast<PfnOpenFileById>(hK32 ? GetProcAddress(hK32, "OpenFileById") : nullptr);
    auto pGetFinal = reinterpret_cast<PfnGetFinalPath>(hK32 ? GetProcAddress(hK32, "GetFinalPathNameByHandleW") : nullptr);

    std::set<std::wstring> changed_paths;
    std::set<std::string> deleted_lower_names;
    uint64_t records_seen = 0;

    for (auto& cp : saved_cps) {
        wchar_t vol[16];
        swprintf(vol, 16, L"\\\\.\\%c:", cp.drive_letter);
        ScopedHandle hVol(CreateFileW(vol, GENERIC_READ,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, 0, nullptr));
        if (!hVol) continue;

        FrUsnJournalDataV0 jdata = {};
        DWORD bytes = 0;
        if (!DeviceIoControl(hVol.get(), FSCTL_QUERY_USN_JOURNAL, nullptr, 0,
                             &jdata, sizeof(jdata), &bytes, nullptr)) {
            continue;
        }
        if (jdata.UsnJournalID != cp.journal_id || cp.next_usn < jdata.FirstUsn) {
            cp.journal_id = jdata.UsnJournalID;
            cp.next_usn = jdata.NextUsn;
            continue;
        }
        if (cp.next_usn >= jdata.NextUsn) continue;

        FrReadUsnJournalDataV0 rdata = {};
        rdata.StartUsn = cp.next_usn;
        rdata.ReasonMask = 0xFFFFFFFF;
        rdata.ReturnOnlyOnClose = 0;
        rdata.UsnJournalID = cp.journal_id;

        std::vector<uint8_t> buf(64 * 1024);
        while (DeviceIoControl(hVol.get(), FSCTL_READ_USN_JOURNAL, &rdata, sizeof(rdata),
                               buf.data(), static_cast<DWORD>(buf.size()), &bytes, nullptr)) {
            if (bytes <= sizeof(USN)) break;
            USN next_u = *reinterpret_cast<USN*>(buf.data());
            if (next_u <= rdata.StartUsn) break;
            rdata.StartUsn = next_u;

            DWORD offset = sizeof(USN);
            while (offset + sizeof(FrUsnRecordV2) <= bytes) {
                const auto* rec = reinterpret_cast<const FrUsnRecordV2*>(buf.data() + offset);
                if (rec->RecordLength == 0 || offset + rec->RecordLength > bytes) break;
                ++records_seen;
                if (!(rec->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                    rec->FileNameLength > 0 &&
                    rec->FileNameOffset + rec->FileNameLength <= rec->RecordLength) {
                    const wchar_t* np = reinterpret_cast<const wchar_t*>(
                        reinterpret_cast<const uint8_t*>(rec) + rec->FileNameOffset);
                    std::wstring name(np, rec->FileNameLength / sizeof(wchar_t));
                    if (has_exe_or_com_ext(name, opts.include_dlls)) {
                        if (rec->Reason & 0x00000200 /* USN_REASON_FILE_DELETE */) {
                            deleted_lower_names.insert(to_lower_a(wide_to_utf8(name)));
                        } else if (pOpenById && pGetFinal) {
                            FrFileIdDesc fid = {};
                            fid.dwSize = sizeof(fid);
                            fid.Type = 0;
                            fid.FileId.QuadPart = static_cast<LONGLONG>(rec->FileReferenceNumber);
                            ScopedHandle hf(pOpenById(hVol.get(), &fid, 0,
                                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                                      nullptr, 0));
                            if (hf) {
                                wchar_t path_buf[MAX_PATH * 4] = {};
                                DWORD plen = pGetFinal(hf.get(), path_buf,
                                                       static_cast<DWORD>(sizeof(path_buf) / sizeof(wchar_t)), 0);
                                if (plen > 0) {
                                    std::wstring fp(path_buf, plen);
                                    if (fp.rfind(L"\\\\?\\", 0) == 0) fp = fp.substr(4);
                                    changed_paths.insert(std::move(fp));
                                }
                            }
                        }
                    }
                }
                offset += rec->RecordLength;
            }
            if (rdata.StartUsn >= jdata.NextUsn) break;
        }
        cp.next_usn = jdata.NextUsn;
    }

    uint64_t removed = 0;
    uint64_t added = 0;

    // Remove deleted files or files that no longer exist on disk (only checking entries whose filename had a delete event)
    if (!deleted_lower_names.empty()) {
        auto it = std::remove_if(entries.begin(), entries.end(), [&](const UltraFindEntry& e) {
            if (deleted_lower_names.count(e.lower_name) && !file_exists_w(e.info.path)) {
                ++removed;
                return true;
            }
            return false;
        });
        entries.erase(it, entries.end());
    }

    if (!changed_paths.empty()) {
        std::vector<std::wstring> to_inspect(changed_paths.begin(), changed_paths.end());
        auto fresh = inspect_paths_parallel(to_inspect, opts);
        std::unordered_map<std::string, size_t> existing_map;
        existing_map.reserve(entries.size());
        for (size_t i = 0; i < entries.size(); ++i) existing_map[entries[i].lower_path] = i;

        for (auto& fe : fresh) {
            auto it = existing_map.find(fe.lower_path);
            if (it != existing_map.end()) {
                entries[it->second] = std::move(fe);
            } else {
                existing_map[fe.lower_path] = entries.size();
                entries.push_back(std::move(fe));
                ++added;
            }
        }
    }

    save_index(index_path, entries, &saved_cps);
    QueryPerformanceCounter(&t1);
    if (out_stats) {
        out_stats->method = "USN Delta Sync";
        out_stats->total_records = records_seen;
        out_stats->exes_found = changed_paths.size();
        out_stats->exes_indexed = entries.size();
        out_stats->deltas_added = added;
        out_stats->deltas_removed = removed;
        out_stats->elapsed_ms = qpc_ms(t0, t1, freq);
        out_stats->used_mft = true;
    }
    return true;
}

std::vector<DuplicateGroup> UltraFindEngine::find_duplicates(const std::vector<UltraFindEntry>& entries) {
    struct Key {
        std::string name;
        uint64_t size;
        bool operator<(const Key& o) const {
            if (name != o.name) return name < o.name;
            return size < o.size;
        }
    };
    std::map<Key, std::vector<size_t>> buckets;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].file_size == 0) continue;
        buckets[{entries[i].lower_name, entries[i].file_size}].push_back(i);
    }

    std::vector<DuplicateGroup> groups;
    for (auto& kv : buckets) {
        if (kv.second.size() >= 2) {
            DuplicateGroup g;
            g.filename = kv.first.name;
            g.file_size = kv.first.size;
            g.entry_indices = std::move(kv.second);
            groups.push_back(std::move(g));
        }
    }
    std::sort(groups.begin(), groups.end(), [](const DuplicateGroup& a, const DuplicateGroup& b) {
        uint64_t wa = a.file_size * (a.entry_indices.size() - 1);
        uint64_t wb = b.file_size * (b.entry_indices.size() - 1);
        if (wa != wb) return wa > wb;
        return a.filename < b.filename;
    });
    return groups;
}

namespace {

void collect_lnk_files(const std::wstring& dir, int depth, std::vector<std::wstring>& out) {
    if (depth > 4) return;
    std::wstring pat = dir + L"\\*";
    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring full = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                collect_lnk_files(full, depth + 1, out);
            }
        } else {
            std::wstring low = to_lower_w(fd.cFileName);
            if (low.size() > 4 && low.compare(low.size() - 4, 4, L".lnk") == 0) {
                out.push_back(std::move(full));
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

} // namespace

std::vector<UltraFindEntry> UltraFindEngine::scan_shortcuts(const UltraFindOptions& opts,
                                                            UltraFindStats* out_stats) {
    LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    std::vector<std::wstring> roots;
    auto add_env_dir = [&](const wchar_t* var, const wchar_t* suffix) {
        wchar_t buf[MAX_PATH] = {};
        DWORD n = GetEnvironmentVariableW(var, buf, MAX_PATH);
        if (n > 0 && n < MAX_PATH) roots.push_back(std::wstring(buf, n) + suffix);
    };
    add_env_dir(L"USERPROFILE", L"\\Desktop");
    add_env_dir(L"PUBLIC", L"\\Desktop");
    add_env_dir(L"APPDATA", L"\\Microsoft\\Windows\\Start Menu\\Programs");
    add_env_dir(L"ProgramData", L"\\Microsoft\\Windows\\Start Menu\\Programs");

    std::vector<std::wstring> lnks;
    for (const auto& r : roots) collect_lnk_files(r, 0, lnks);

    // Dynamically load ole32.dll for COM IShellLinkW resolution (100% XP-safe, zero static deps)
    std::vector<std::wstring> targets;
    std::set<std::wstring> seen;
    HMODULE hOle = LoadLibraryW(L"ole32.dll");
    if (hOle) {
        using PfnCoInit = HRESULT(WINAPI*)(LPVOID);
        using PfnCoUninit = void(WINAPI*)();
        using PfnCoCreate = HRESULT(WINAPI*)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*);
        auto pCoInit = reinterpret_cast<PfnCoInit>(GetProcAddress(hOle, "CoInitialize"));
        auto pCoUninit = reinterpret_cast<PfnCoUninit>(GetProcAddress(hOle, "CoUninitialize"));
        auto pCoCreate = reinterpret_cast<PfnCoCreate>(GetProcAddress(hOle, "CoCreateInstance"));
        if (pCoInit && pCoUninit && pCoCreate) {
            HRESULT hrInit = pCoInit(nullptr);
            IShellLinkW* psl = nullptr;
            if (SUCCEEDED(pCoCreate(kFrClsidShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                    kFrIidShellLinkW, reinterpret_cast<void**>(&psl))) && psl) {
                IPersistFile* ppf = nullptr;
                if (SUCCEEDED(psl->QueryInterface(kFrIidPersistFile, reinterpret_cast<void**>(&ppf))) && ppf) {
                    for (const auto& lnk : lnks) {
                        if (SUCCEEDED(ppf->Load(lnk.c_str(), STGM_READ))) {
                            wchar_t target[MAX_PATH * 2] = {};
                            WIN32_FIND_DATAW wfd = {};
                            if (SUCCEEDED(psl->GetPath(target, MAX_PATH * 2, &wfd, 0)) && target[0]) {
                                std::wstring tp(target);
                                if (has_exe_or_com_ext(tp, false) && file_exists_w(tp)) {
                                    if (seen.insert(to_lower_w(tp)).second) {
                                        targets.push_back(std::move(tp));
                                    }
                                }
                            }
                        }
                    }
                    ppf->Release();
                }
                psl->Release();
            }
            if (SUCCEEDED(hrInit)) pCoUninit();
        }
        FreeLibrary(hOle);
    }

    auto entries = inspect_paths_parallel(targets, opts);
    QueryPerformanceCounter(&t1);
    if (out_stats) {
        out_stats->method = "Shortcuts (Desktop & Start Menu)";
        out_stats->total_records = lnks.size();
        out_stats->exes_found = targets.size();
        out_stats->exes_indexed = entries.size();
        out_stats->elapsed_ms = qpc_ms(t0, t1, freq);
    }
    return entries;
}

bool UltraFindEngine::save_index(const std::wstring& path, const std::vector<UltraFindEntry>& entries,
                                 const std::vector<UsnVolumeCheckpoint>* checkpoints) {
    std::vector<uint8_t> buf;
    buf.reserve(entries.size() * 192 + 64);
    const char magic[8] = {'F','R','I','D','X','0','0','2'};
    buf.insert(buf.end(), magic, magic + 8);
    std::vector<UsnVolumeCheckpoint> local_cps;
    const auto* cps = checkpoints;
    if (!cps) {
        local_cps = capture_current_usn_checkpoints();
        cps = &local_cps;
    }
    write_u32(buf, static_cast<uint32_t>(cps->size()));
    for (const auto& cp : *cps) {
        write_u32(buf, static_cast<uint32_t>(cp.drive_letter));
        write_u64(buf, cp.journal_id);
        write_u64(buf, static_cast<uint64_t>(cp.next_usn));
    }
    write_u32(buf, static_cast<uint32_t>(entries.size()));

    for (const auto& e : entries) {
        const auto& r = e.info;
        write_str(buf, wide_to_utf8(r.path));
        write_u32(buf, static_cast<uint32_t>(r.kind));
        write_u32(buf, static_cast<uint32_t>(r.bits));
        write_u32(buf, static_cast<uint32_t>(r.major_subsys_ver));
        write_u32(buf, static_cast<uint32_t>(r.minor_subsys_ver));
        write_u32(buf, static_cast<uint32_t>(r.legacy_score));
        uint32_t flags = (r.is_signed ? 1u : 0u) |
                         (r.is_already_patched ? 2u : 0u) |
                         (r.has_proxy_deployed ? 4u : 0u) |
                         (r.has_manifest ? 8u : 0u) |
                         (r.has_dpi_manifest ? 16u : 0u) |
                         (r.has_comctl_v6 ? 32u : 0u) |
                         (r.uses_gdi ? 64u : 0u) |
                         (r.uses_modern_gpu ? 128u : 0u);
        write_u32(buf, flags);
        write_u64(buf, e.file_size);
        write_u64(buf, e.mtime_utc);

        write_u32(buf, static_cast<uint32_t>(r.imports.size()));
        for (const auto& imp : r.imports) write_str(buf, imp);
        write_u32(buf, static_cast<uint32_t>(r.reasons.size()));
        for (const auto& rsn : r.reasons) write_str(buf, rsn);
    }

    return write_file_bytes(path, buf.data(), buf.size());
}

bool UltraFindEngine::load_index(const std::wstring& path, std::vector<UltraFindEntry>& out_entries,
                                 UltraFindStats* out_stats,
                                 std::vector<UsnVolumeCheckpoint>* out_checkpoints) {
    LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    std::vector<uint8_t> buf;
    if (!read_file_bytes(path, buf) || buf.size() < 12) return false;
    bool is_v1 = (std::memcmp(buf.data(), "FRIDX001", 8) == 0);
    bool is_v2 = (std::memcmp(buf.data(), "FRIDX002", 8) == 0);
    if (!is_v1 && !is_v2) return false;

    size_t off = 8;
    if (out_checkpoints) out_checkpoints->clear();
    if (is_v2) {
        uint32_t cp_count = 0;
        if (!read_u32(buf, off, cp_count) || cp_count > 32) return false;
        for (uint32_t c = 0; c < cp_count; ++c) {
            uint32_t drv = 0;
            uint64_t jid = 0, usn = 0;
            if (!read_u32(buf, off, drv) || !read_u64(buf, off, jid) || !read_u64(buf, off, usn)) {
                return false;
            }
            if (out_checkpoints) {
                UsnVolumeCheckpoint cp;
                cp.drive_letter = static_cast<wchar_t>(drv);
                cp.journal_id = jid;
                cp.next_usn = static_cast<int64_t>(usn);
                out_checkpoints->push_back(cp);
            }
        }
    }
    uint32_t count = 0;
    if (!read_u32(buf, off, count) || count > 500000) return false;

    std::vector<UltraFindEntry> loaded;
    loaded.reserve(count);

    for (uint32_t i = 0; i < count; ++i) {
        UltraFindEntry e;
        std::string p8;
        uint32_t kind = 0, bits = 0, maj = 0, minv = 0, score = 0, flags = 0;
        if (!read_str(buf, off, p8) ||
            !read_u32(buf, off, kind) || !read_u32(buf, off, bits) ||
            !read_u32(buf, off, maj) || !read_u32(buf, off, minv) ||
            !read_u32(buf, off, score) || !read_u32(buf, off, flags) ||
            !read_u64(buf, off, e.file_size) || !read_u64(buf, off, e.mtime_utc)) {
            return false;
        }
        e.info.path = utf8_to_wide(p8);
        e.info.valid = true;
        e.info.kind = static_cast<BinaryKind>(kind);
        e.info.bits = static_cast<int>(bits);
        e.info.major_subsys_ver = static_cast<uint16_t>(maj);
        e.info.minor_subsys_ver = static_cast<uint16_t>(minv);
        e.info.legacy_score = static_cast<int>(score);
        e.info.is_signed = (flags & 1u) != 0;
        e.info.is_already_patched = (flags & 2u) != 0;
        e.info.has_proxy_deployed = (flags & 4u) != 0;
        e.info.has_manifest = (flags & 8u) != 0;
        e.info.has_dpi_manifest = (flags & 16u) != 0;
        e.info.has_comctl_v6 = (flags & 32u) != 0;
        e.info.uses_gdi = (flags & 64u) != 0;
        e.info.uses_modern_gpu = (flags & 128u) != 0;
        e.lower_path = to_lower_a(p8);
        e.lower_name = to_lower_a(wide_to_utf8(get_filename_w(e.info.path)));

        uint32_t imp_n = 0;
        if (!read_u32(buf, off, imp_n) || imp_n > 2048) return false;
        e.info.imports.reserve(imp_n);
        for (uint32_t j = 0; j < imp_n; ++j) {
            std::string s;
            if (!read_str(buf, off, s)) return false;
            e.info.imports.push_back(std::move(s));
        }
        e.info.framework = detect_framework_from_imports(e.info.imports);

        uint32_t rsn_n = 0;
        if (!read_u32(buf, off, rsn_n) || rsn_n > 64) return false;
        e.info.reasons.reserve(rsn_n);
        for (uint32_t j = 0; j < rsn_n; ++j) {
            std::string s;
            if (!read_str(buf, off, s)) return false;
            e.info.reasons.push_back(std::move(s));
        }

        loaded.push_back(std::move(e));
    }

    out_entries = std::move(loaded);
    QueryPerformanceCounter(&t1);
    if (out_stats) {
        out_stats->method = "Index Cache";
        out_stats->total_records = out_entries.size();
        out_stats->exes_found = out_entries.size();
        out_stats->exes_indexed = out_entries.size();
        out_stats->elapsed_ms = qpc_ms(t0, t1, freq);
        out_stats->used_mft = false;
    }
    return true;
}

} // namespace fr
