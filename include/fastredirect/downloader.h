#pragma once

#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include <functional>
#include <string>
#include <vector>

namespace fr {

struct DownloadProgress {
    std::string stage;       // "resolving", "downloading", "extracting", "done"
    uint64_t bytes_done = 0;
    uint64_t bytes_total = 0;
};

using DownloadProgressCallback = std::function<void(const DownloadProgress&)>;

struct InstallableCompanion {
    std::string id;          // "otvdm", "dosbox", "dgvoodoo2", "everything", "myterms", "ultraview2"
    std::string name;
    std::string description;
    std::string source_url;
    bool is_zip = true;
};

struct UpdateCheckResult {
    bool ok = false;
    bool update_available = false;
    std::string current_version;
    std::string latest_version;
    std::string release_url;
    std::string released_at;
    std::string portable_url;
    std::string portable_name;
    std::string installer_url;
    std::string installer_name;
    std::string message;
};

// XP-safe dynamic HTTP/HTTPS downloader & ZIP extractor (zero static winhttp/urlmon imports)
class NetClient {
public:
    static bool http_get_string(const std::string& url, std::string& out_body, std::string& out_err);
    static bool download_file(const std::string& url,
                              const std::wstring& dest_path,
                              const DownloadProgressCallback& cb,
                              std::string& out_err);
    static bool extract_zip(const std::wstring& zip_path,
                            const std::wstring& dest_dir,
                            std::string& out_err);
};

// Inline companion installer & manager (%LOCALAPPDATA%\FastRedirect\companions\<id>)
class CompanionManager {
public:
    static std::wstring companions_root_dir();
    static std::wstring companion_dir(const std::string& id);
    static const std::vector<InstallableCompanion>& catalog();

    static bool install_companion(const std::string& id,
                                  GlobalConfig& cfg,
                                  const std::wstring& config_save_path,
                                  const DownloadProgressCallback& cb,
                                  std::string& out_msg);

    static bool remove_companion(const std::string& id,
                                 GlobalConfig& cfg,
                                 const std::wstring& config_save_path,
                                 std::string& out_msg);
};

// SemVer helper and GitLab Releases self-updater
class Updater {
public:
    // Returns <0 if a < b, 0 if equal, >0 if a > b (strips leading 'v')
    static int compare_semver(const std::string& a, const std::string& b);

    static UpdateCheckResult check_for_update();

    static bool download_update(const UpdateCheckResult& info,
                                bool prefer_installer,
                                std::wstring& out_saved_path,
                                const DownloadProgressCallback& cb,
                                std::string& out_msg);
};

} // namespace fr
