#pragma once

#include "fastredirect/ultrafind.h"
#include <string>
#include <vector>

namespace fr {

struct UltraSearchPreset {
    const char* label;
    const char* query;
    const char* description;
};

struct UltraSearchResult {
    std::vector<size_t> matched_indices;
    double elapsed_ms = 0.0;
    size_t total_scanned = 0;
};

class UltraSearchEngine {
public:
    // Parse and execute an Everything/UltraSearch-style query against an UltraFind index.
    // Supported syntax:
    //   free text, wildcards (* ?), "quoted phrases", -negation, | OR values
    //   bits:16|32|64, kind:dos16|win16|console|legacy|modern
    //   score>=70, score>50, score<40, size>100k, size<10m
    //   status:patched|wrapped|signed|unsigned|clean
    //   manifest:dpi|nodpi|comctl|nocomctl
    //   imports:gdi32|ddraw|msvbvm60, path:games, name:*setup*, ext:exe
    static UltraSearchResult query(const std::vector<UltraFindEntry>& entries,
                                   const std::string& query_utf8,
                                   size_t limit = 0);

    // Evaluate a query directly against a single PeInspectionResult (for instant list filtering)
    static bool matches_single(const PeInspectionResult& info,
                               uint64_t file_size,
                               const std::string& query_utf8);

    // Built-in smart presets for common legacy app discovery workflows
    static const std::vector<UltraSearchPreset>& builtin_presets();
};

} // namespace fr
