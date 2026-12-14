#pragma once

#include "fastredirect/common.h"
#include "fastredirect/pe_inspector.h"
#include <functional>
#include <string>
#include <vector>

namespace fr {

struct UltraFindEntry {
    PeInspectionResult info;
    uint64_t file_size = 0;
    uint64_t mtime_utc = 0; // FILETIME as 64-bit
    DWORD running_pid = 0;  // Non-zero when discovered via scan_running_processes
    std::string lower_name;
    std::string lower_path;
};

struct UltraFindStats {
    std::string method;           // "Everything SDK", "NTFS MFT", "USN Delta Sync", "Parallel Directory", "Running Processes", "Shortcuts", "Index Cache"
    uint64_t total_records = 0;   // MFT records or files visited
    uint64_t exes_found = 0;
    uint64_t exes_indexed = 0;
    uint64_t deltas_added = 0;
    uint64_t deltas_removed = 0;
    double elapsed_ms = 0.0;
    bool used_mft = false;
    bool used_everything = false;
};

struct UsnVolumeCheckpoint {
    wchar_t drive_letter = L'C';
    uint64_t journal_id = 0;
    int64_t next_usn = 0;
};

struct DuplicateGroup {
    std::string filename;
    uint64_t file_size = 0;
    std::vector<size_t> entry_indices;
};

struct UltraFindOptions {
    int min_score = 0;
    int max_depth = 8;
    int max_results = 25000;
    int worker_threads = 0; // 0 = auto (up to 8)
    bool include_dlls = false;
    bool skip_system_dirs = true;
    std::function<void(uint64_t visited, uint64_t found, const char* stage)> on_progress;
};

class UltraFindEngine {
public:
    // Scan an entire NTFS drive (e.g. L"C:") using direct NTFS MFT (FSCTL_ENUM_USN_DATA),
    // automatically falling back to parallel Win32 directory traversal if non-admin or non-NTFS.
    static std::vector<UltraFindEntry> scan_volume(const std::wstring& root_or_drive,
                                                   const UltraFindOptions& opts,
                                                   UltraFindStats* out_stats = nullptr);

    // Scan all local fixed drives (C:\, D:\, ...)
    static std::vector<UltraFindEntry> scan_all_fixed_drives(const UltraFindOptions& opts,
                                                             UltraFindStats* out_stats = nullptr);

    // Sub-50ms discovery via running VoidTools Everything service (dynamic Everything64/32.dll bridge)
    static bool is_everything_available(std::wstring* out_dll_path = nullptr);
    static std::vector<UltraFindEntry> scan_via_everything(const UltraFindOptions& opts,
                                                           UltraFindStats* out_stats = nullptr);

    // Best-available full machine scan: Everything SDK -> NTFS MFT -> Parallel Directory
    static std::vector<UltraFindEntry> scan_best_available(const UltraFindOptions& opts,
                                                           UltraFindStats* out_stats = nullptr);

    // Parallel multi-threaded directory scan for any folder path
    static std::vector<UltraFindEntry> scan_directory_parallel(const std::wstring& root_dir,
                                                               const UltraFindOptions& opts,
                                                               UltraFindStats* out_stats = nullptr);

    // Discover currently running non-system processes and inspect their PE headers live
    static std::vector<UltraFindEntry> scan_running_processes(UltraFindStats* out_stats = nullptr);

    // Discover & resolve Desktop + Start Menu .lnk shortcuts to legacy executables
    static std::vector<UltraFindEntry> scan_shortcuts(const UltraFindOptions& opts,
                                                      UltraFindStats* out_stats = nullptr);

    // Incrementally sync existing index against NTFS USN Journal deltas since last scan
    static bool sync_usn_deltas(std::vector<UltraFindEntry>& entries,
                                const std::wstring& index_path,
                                const UltraFindOptions& opts,
                                UltraFindStats* out_stats = nullptr);

    // Detect duplicate executables (same filename + exact byte size across multiple folders)
    static std::vector<DuplicateGroup> find_duplicates(const std::vector<UltraFindEntry>& entries);

    // Fast binary index cache persistence (FRIDX002 with USN checkpoints, reads FRIDX001 too)
    static std::wstring default_index_path();
    static bool save_index(const std::wstring& path, const std::vector<UltraFindEntry>& entries,
                           const std::vector<UsnVolumeCheckpoint>* checkpoints = nullptr);
    static bool load_index(const std::wstring& path, std::vector<UltraFindEntry>& out_entries,
                           UltraFindStats* out_stats = nullptr,
                           std::vector<UsnVolumeCheckpoint>* out_checkpoints = nullptr);
    static std::vector<UsnVolumeCheckpoint> capture_current_usn_checkpoints();
};

} // namespace fr
