#pragma once

#include "fastredirect/common.h"
#include <string>

namespace fr {

struct PatchOptions {
    std::wstring runtime_dir;          // Directory containing fr_runtime32.dll / fr_runtime64.dll
    bool copy_runtime_beside_exe = true;
    bool inject_manifest = true;       // Add ComCtl32 v6 + DPI awareness manifest
    bool force_signed = false;         // Refuse signed executables by default
    bool create_backup = true;         // Always write .exe.bak unless disabled
};

struct PatchResult {
    bool ok = false;
    std::string message;
    std::wstring backup_path;
};

// Statically patches a PE32 or PE32+ executable to import fr_runtimeXX.dll (#1 FR_Bootstrap)
// and optionally updates its embedded RT_MANIFEST for ComCtl32 v6 + Per-Monitor V2 DPI.
PatchResult patch_executable(const std::wstring& exe_path, const PatchOptions& opts);

// Restores <exe_path>.bak atomically and cleans up sidecar runtime markers.
PatchResult unpatch_executable(const std::wstring& exe_path);

} // namespace fr
