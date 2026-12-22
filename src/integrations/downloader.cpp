#include "fastredirect/downloader.h"
#include "fastredirect/json.h"
#include "fastredirect/os_loader.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fr {

namespace {

// Minimal WinHTTP definitions (loaded dynamically from winhttp.dll — zero static imports!)
using HINTERNET = LPVOID;
using INTERNET_PORT = WORD;

struct FrUrlComponents {
    DWORD dwStructSize;
    LPWSTR lpszScheme;
    DWORD dwSchemeLength;
    int nScheme;
    LPWSTR lpszHostName;
    DWORD dwHostNameLength;
    INTERNET_PORT nPort;
    LPWSTR lpszUserName;
    DWORD dwUserNameLength;
    LPWSTR lpszPassword;
    DWORD dwPasswordLength;
    LPWSTR lpszUrlPath;
    DWORD dwUrlPathLength;
    LPWSTR lpszExtraInfo;
    DWORD dwExtraInfoLength;
};

static constexpr DWORD kWinHttpAccessDefaultProxy = 0;
static constexpr DWORD kWinHttpFlagSecure = 0x00800000;
static constexpr DWORD kWinHttpOptionRedirectPolicy = 88;
static constexpr DWORD kWinHttpOptionRedirectPolicyAlways = 2;
static constexpr DWORD kWinHttpOptionSecureProtocols = 84;
static constexpr DWORD kWinHttpFlagSecureTls10 = 0x00000080;
static constexpr DWORD kWinHttpFlagSecureTls11 = 0x00000200;
static constexpr DWORD kWinHttpFlagSecureTls12 = 0x00000800;
static constexpr DWORD kWinHttpQueryStatusCode = 19;
static constexpr DWORD kWinHttpQueryContentLength = 5;
static constexpr DWORD kWinHttpQueryFlagNumber = 0x20000000;
static constexpr DWORD kWinHttpAddReqReplace = 0x80000000;

using PfnWinHttpOpen = HINTERNET(WINAPI*)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
using PfnWinHttpCloseHandle = BOOL(WINAPI*)(HINTERNET);
using PfnWinHttpSetOption = BOOL(WINAPI*)(HINTERNET, DWORD, LPVOID, DWORD);
using PfnWinHttpCrackUrl = BOOL(WINAPI*)(LPCWSTR, DWORD, DWORD, FrUrlComponents*);
using PfnWinHttpConnect = HINTERNET(WINAPI*)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
using PfnWinHttpOpenRequest = HINTERNET(WINAPI*)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR*, DWORD);
using PfnWinHttpAddRequestHeaders = BOOL(WINAPI*)(HINTERNET, LPCWSTR, DWORD, DWORD);
using PfnWinHttpSendRequest = BOOL(WINAPI*)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
using PfnWinHttpReceiveResponse = BOOL(WINAPI*)(HINTERNET, LPVOID);
using PfnWinHttpQueryHeaders = BOOL(WINAPI*)(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
using PfnWinHttpQueryDataAvailable = BOOL(WINAPI*)(HINTERNET, LPDWORD);
using PfnWinHttpReadData = BOOL(WINAPI*)(HINTERNET, LPVOID, DWORD, LPDWORD);
using PfnURLDownloadToFileW = HRESULT(WINAPI*)(LPVOID, LPCWSTR, LPCWSTR, DWORD, LPVOID);

struct WinHttpApi {
    HMODULE mod = nullptr;
    PfnWinHttpOpen Open = nullptr;
    PfnWinHttpCloseHandle CloseHandle = nullptr;
    PfnWinHttpSetOption SetOption = nullptr;
    PfnWinHttpCrackUrl CrackUrl = nullptr;
    PfnWinHttpConnect Connect = nullptr;
    PfnWinHttpOpenRequest OpenRequest = nullptr;
    PfnWinHttpAddRequestHeaders AddRequestHeaders = nullptr;
    PfnWinHttpSendRequest SendRequest = nullptr;
    PfnWinHttpReceiveResponse ReceiveResponse = nullptr;
    PfnWinHttpQueryHeaders QueryHeaders = nullptr;
    PfnWinHttpQueryDataAvailable QueryDataAvailable = nullptr;
    PfnWinHttpReadData ReadData = nullptr;

    ~WinHttpApi() {
        if (mod) FreeLibrary(mod);
    }

    bool load() {
        mod = LoadLibraryW(L"winhttp.dll");
        if (!mod) return false;
        Open = reinterpret_cast<PfnWinHttpOpen>(GetProcAddress(mod, "WinHttpOpen"));
        CloseHandle = reinterpret_cast<PfnWinHttpCloseHandle>(GetProcAddress(mod, "WinHttpCloseHandle"));
        SetOption = reinterpret_cast<PfnWinHttpSetOption>(GetProcAddress(mod, "WinHttpSetOption"));
        CrackUrl = reinterpret_cast<PfnWinHttpCrackUrl>(GetProcAddress(mod, "WinHttpCrackUrl"));
        Connect = reinterpret_cast<PfnWinHttpConnect>(GetProcAddress(mod, "WinHttpConnect"));
        OpenRequest = reinterpret_cast<PfnWinHttpOpenRequest>(GetProcAddress(mod, "WinHttpOpenRequest"));
        AddRequestHeaders = reinterpret_cast<PfnWinHttpAddRequestHeaders>(GetProcAddress(mod, "WinHttpAddRequestHeaders"));
        SendRequest = reinterpret_cast<PfnWinHttpSendRequest>(GetProcAddress(mod, "WinHttpSendRequest"));
        ReceiveResponse = reinterpret_cast<PfnWinHttpReceiveResponse>(GetProcAddress(mod, "WinHttpReceiveResponse"));
        QueryHeaders = reinterpret_cast<PfnWinHttpQueryHeaders>(GetProcAddress(mod, "WinHttpQueryHeaders"));
        QueryDataAvailable = reinterpret_cast<PfnWinHttpQueryDataAvailable>(GetProcAddress(mod, "WinHttpQueryDataAvailable"));
        ReadData = reinterpret_cast<PfnWinHttpReadData>(GetProcAddress(mod, "WinHttpReadData"));
        return Open && CloseHandle && CrackUrl && Connect && OpenRequest &&
               SendRequest && ReceiveResponse && QueryHeaders && QueryDataAvailable && ReadData;
    }
};

void ensure_dir_recursive(const std::wstring& dir) {
    if (dir.empty() || dir_exists_w(dir)) return;
    size_t pos = dir.find_last_of(L"\\/");
    if (pos != std::wstring::npos && pos > 2) {
        ensure_dir_recursive(dir.substr(0, pos));
    }
    CreateDirectoryW(dir.c_str(), nullptr);
}

void remove_dir_recursive(const std::wstring& dir) {
    if (!dir_exists_w(dir)) return;
    WIN32_FIND_DATAW fd = {};
    HANDLE hf = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring full = dir + L"\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                remove_dir_recursive(full);
            } else {
                SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(full.c_str());
            }
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    RemoveDirectoryW(dir.c_str());
}

// Recursively locate a file by lowercase filename (up to depth 4)
std::wstring find_file_recursive(const std::wstring& root, const std::wstring& lower_target, int depth = 0) {
    if (depth > 4 || !dir_exists_w(root)) return L"";
    WIN32_FIND_DATAW fd = {};
    HANDLE hf = FindFirstFileW((root + L"\\*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return L"";
    std::vector<std::wstring> subdirs;
    std::wstring found;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring full = root + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            subdirs.push_back(full);
        } else if (to_lower_w(fd.cFileName) == lower_target) {
            found = full;
            break;
        }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    if (!found.empty()) return found;
    for (const auto& sd : subdirs) {
        found = find_file_recursive(sd, lower_target, depth + 1);
        if (!found.empty()) return found;
    }
    return L"";
}

bool run_hidden_process(const std::wstring& cmdline, DWORD timeout_ms, DWORD& out_exit) {
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> mut(cmdline.begin(), cmdline.end());
    mut.push_back(L'\0');
    if (!CreateProcessW(nullptr, mut.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    DWORD w = WaitForSingleObject(pi.hProcess, timeout_ms);
    out_exit = 1;
    if (w == WAIT_OBJECT_0) {
        GetExitCodeProcess(pi.hProcess, &out_exit);
    } else {
        TerminateProcess(pi.hProcess, 1);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return w == WAIT_OBJECT_0;
}

bool winhttp_fetch(const std::string& url,
                   std::string* out_mem,
                   const std::wstring* out_file_path,
                   const DownloadProgressCallback& cb,
                   std::string& out_err) {
    WinHttpApi api;
    if (!api.load()) {
        out_err = "Failed to load winhttp.dll";
        return false;
    }

    std::wstring wurl = utf8_to_wide(url);
    wchar_t host[256] = {};
    wchar_t path[2048] = {};
    wchar_t extra[1024] = {};
    FrUrlComponents uc = {};
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = 1024;
    if (!api.CrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        out_err = "Invalid URL: " + url;
        return false;
    }

    bool is_https = (uc.nScheme == 2); // INTERNET_SCHEME_HTTPS
    std::wstring full_path = std::wstring(path) + std::wstring(extra);
    if (full_path.empty()) full_path = L"/";

    HINTERNET hSess = api.Open(L"FastRedirect/" FR_VERSION_STRING L" (Windows)",
                               kWinHttpAccessDefaultProxy, nullptr, nullptr, 0);
    if (!hSess) {
        out_err = "WinHttpOpen failed (err=" + std::to_string(GetLastError()) + ")";
        return false;
    }

    if (api.SetOption) {
        DWORD protos = kWinHttpFlagSecureTls12 | kWinHttpFlagSecureTls11 | kWinHttpFlagSecureTls10;
        api.SetOption(hSess, kWinHttpOptionSecureProtocols, &protos, sizeof(protos));
        DWORD redir = kWinHttpOptionRedirectPolicyAlways;
        api.SetOption(hSess, kWinHttpOptionRedirectPolicy, &redir, sizeof(redir));
    }

    HINTERNET hConn = api.Connect(hSess, host, uc.nPort, 0);
    if (!hConn) {
        api.CloseHandle(hSess);
        out_err = "WinHttpConnect failed for " + wide_to_utf8(host);
        return false;
    }

    HINTERNET hReq = api.OpenRequest(hConn, L"GET", full_path.c_str(), nullptr, nullptr, nullptr,
                                     is_https ? kWinHttpFlagSecure : 0);
    if (!hReq) {
        api.CloseHandle(hConn);
        api.CloseHandle(hSess);
        out_err = "WinHttpOpenRequest failed";
        return false;
    }

    if (api.SetOption) {
        DWORD redir = kWinHttpOptionRedirectPolicyAlways;
        api.SetOption(hReq, kWinHttpOptionRedirectPolicy, &redir, sizeof(redir));
    }
    if (api.AddRequestHeaders) {
        api.AddRequestHeaders(hReq, L"Accept: application/vnd.github+json, application/json, */*\r\n",
                              static_cast<DWORD>(-1L), kWinHttpAddReqReplace);
    }

    bool ok = false;
    if (api.SendRequest(hReq, nullptr, 0, nullptr, 0, 0, 0) &&
        api.ReceiveResponse(hReq, nullptr)) {
        DWORD status = 0;
        DWORD sz = sizeof(status);
        api.QueryHeaders(hReq, kWinHttpQueryStatusCode | kWinHttpQueryFlagNumber,
                         nullptr, &status, &sz, nullptr);

        uint64_t content_len = 0;
        wchar_t cl_buf[64] = {};
        DWORD cl_sz = sizeof(cl_buf);
        if (api.QueryHeaders(hReq, kWinHttpQueryContentLength, nullptr, cl_buf, &cl_sz, nullptr)) {
            content_len = static_cast<uint64_t>(_wcstoui64(cl_buf, nullptr, 10));
        }

        if (status >= 200 && status < 300) {
            ScopedHandle hf;
            if (out_file_path) {
                ensure_dir_recursive(get_directory_w(*out_file_path));
                hf.reset(CreateFileW(out_file_path->c_str(), GENERIC_WRITE, 0, nullptr,
                                     CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
                if (!hf) {
                    out_err = "Failed to create output file: " + wide_to_utf8(*out_file_path);
                }
            }
            if (!out_file_path || hf.valid()) {
                uint64_t total_read = 0;
                std::vector<char> chunk(65536);
                ok = true;
                while (true) {
                    DWORD avail = 0;
                    if (!api.QueryDataAvailable(hReq, &avail)) {
                        ok = false;
                        out_err = "WinHttpQueryDataAvailable failed";
                        break;
                    }
                    if (avail == 0) break;
                    DWORD to_read = (avail > chunk.size()) ? static_cast<DWORD>(chunk.size()) : avail;
                    DWORD got = 0;
                    if (!api.ReadData(hReq, chunk.data(), to_read, &got)) {
                        ok = false;
                        out_err = "WinHttpReadData failed";
                        break;
                    }
                    if (got == 0) break;
                    if (out_mem) {
                        if (out_mem->size() + got > 8 * 1024 * 1024) {
                            ok = false;
                            out_err = "HTTP response exceeded 8 MB memory cap";
                            break;
                        }
                        out_mem->append(chunk.data(), got);
                    }
                    if (hf.valid()) {
                        DWORD written = 0;
                        if (!WriteFile(hf.get(), chunk.data(), got, &written, nullptr) || written != got) {
                            ok = false;
                            out_err = "Disk write failed while downloading";
                            break;
                        }
                    }
                    total_read += got;
                    if (cb) {
                        cb(DownloadProgress{"downloading", total_read, content_len});
                    }
                }
            }
        } else {
            out_err = "HTTP status " + std::to_string(status) + " for " + url;
        }
    } else {
        out_err = "HTTP request failed (err=" + std::to_string(GetLastError()) + ")";
    }

    api.CloseHandle(hReq);
    api.CloseHandle(hConn);
    api.CloseHandle(hSess);
    return ok;
}

bool resolve_github_asset(const std::string& repo,
                          const std::function<bool(const std::string& lower_name)>& match_fn,
                          std::string& out_url,
                          std::string& out_name,
                          std::string& out_tag,
                          std::string& out_err) {
    std::string body;
    std::string api_url = "https://api.github.com/repos/" + repo + "/releases/latest";
    if (!NetClient::http_get_string(api_url, body, out_err)) {
        return false;
    }
    Json root;
    std::string perr;
    if (!Json::parse(body, root, &perr) || !root.is_object()) {
        out_err = "Failed to parse GitHub release JSON for " + repo;
        return false;
    }
    out_tag = root.get("tag_name").as_string("");
    if (root.has("assets") && root.get("assets").is_array()) {
        for (const auto& a : root.get("assets").as_array()) {
            if (!a.is_object()) continue;
            std::string name = a.get("name").as_string("");
            std::string dl = a.get("browser_download_url").as_string("");
            if (!name.empty() && !dl.empty() && match_fn(to_lower_a(name))) {
                out_name = name;
                out_url = dl;
                return true;
            }
        }
    }
    out_err = "No matching release asset found in " + repo + " (" + out_tag + ")";
    return false;
}

bool resolve_gitlab_asset(const std::string& encoded_project,
                          const std::function<bool(const std::string& lower_name)>& match_fn,
                          std::string& out_url,
                          std::string& out_name,
                          std::string& out_tag,
                          std::string& out_err) {
    std::string body;
    std::string api_url = "https://gitlab.com/api/v4/projects/" + encoded_project + "/releases?per_page=1";
    if (!NetClient::http_get_string(api_url, body, out_err)) {
        return false;
    }
    Json arr;
    std::string perr;
    if (!Json::parse(body, arr, &perr) || !arr.is_array() || arr.as_array().empty()) {
        out_err = "No releases published for GitLab project " + encoded_project;
        return false;
    }
    const Json& rel = arr.as_array()[0];
    out_tag = rel.get("tag_name").as_string("");
    if (rel.has("assets") && rel.get("assets").is_object() &&
        rel.get("assets").has("links") && rel.get("assets").get("links").is_array()) {
        for (const auto& lk : rel.get("assets").get("links").as_array()) {
            if (!lk.is_object()) continue;
            std::string name = lk.get("name").as_string("");
            std::string dl = lk.get("direct_asset_url").as_string("");
            if (dl.empty()) dl = lk.get("url").as_string("");
            if (!name.empty() && !dl.empty() && match_fn(to_lower_a(name))) {
                out_name = name;
                out_url = dl;
                return true;
            }
        }
    }
    out_err = "No matching GitLab release asset found for " + encoded_project + " (" + out_tag + ")";
    return false;
}

std::string sanitize_filename(const std::string& s, const std::string& fallback_ext) {
    std::string out;
    for (char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_') {
            out.push_back(c);
        } else if (c == ' ') {
            out.push_back('_');
        }
    }
    if (out.empty()) out = "download" + fallback_ext;
    if (to_lower_a(out).find(fallback_ext) == std::string::npos && !fallback_ext.empty()) {
        out += fallback_ext;
    }
    return out;
}

} // namespace

bool NetClient::http_get_string(const std::string& url, std::string& out_body, std::string& out_err) {
    out_body.clear();
    return winhttp_fetch(url, &out_body, nullptr, nullptr, out_err);
}

bool NetClient::download_file(const std::string& url,
                              const std::wstring& dest_path,
                              const DownloadProgressCallback& cb,
                              std::string& out_err) {
    if (winhttp_fetch(url, nullptr, &dest_path, cb, out_err)) {
        return true;
    }
    // XP fallback via dynamic urlmon.dll!URLDownloadToFileW
    HMODULE hUrl = LoadLibraryW(L"urlmon.dll");
    if (hUrl) {
        auto pDl = reinterpret_cast<PfnURLDownloadToFileW>(GetProcAddress(hUrl, "URLDownloadToFileW"));
        if (pDl) {
            ensure_dir_recursive(get_directory_w(dest_path));
            HRESULT hr = pDl(nullptr, utf8_to_wide(url).c_str(), dest_path.c_str(), 0, nullptr);
            FreeLibrary(hUrl);
            if (SUCCEEDED(hr) && file_exists_w(dest_path)) {
                out_err.clear();
                return true;
            }
        } else {
            FreeLibrary(hUrl);
        }
    }
    return false;
}

bool NetClient::extract_zip(const std::wstring& zip_path,
                            const std::wstring& dest_dir,
                            std::string& out_err) {
    if (!file_exists_w(zip_path)) {
        out_err = "Archive not found: " + wide_to_utf8(zip_path);
        return false;
    }
    ensure_dir_recursive(dest_dir);

    // 1. Native Windows 10/11 tar.exe (handles .zip rapidly without PowerShell overhead)
    DWORD exit_code = 1;
    std::wstring tar_cmd = L"tar.exe -xf \"" + zip_path + L"\" -C \"" + dest_dir + L"\"";
    if (run_hidden_process(tar_cmd, 180000, exit_code) && exit_code == 0) {
        return true;
    }

    // 2. Fallback: PowerShell Expand-Archive (Windows 7/8/10/11)
    std::wstring ps_cmd =
        L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "
        L"\"Expand-Archive -LiteralPath '" + zip_path + L"' -DestinationPath '" + dest_dir + L"' -Force\"";
    if (run_hidden_process(ps_cmd, 180000, exit_code) && exit_code == 0) {
        return true;
    }

    out_err = "Failed to extract ZIP archive (neither tar.exe nor Expand-Archive succeeded).";
    return false;
}

std::wstring CompanionManager::companions_root_dir() {
    wchar_t appdata[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", appdata, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 48) {
        std::wstring dir = std::wstring(appdata, n) + L"\\FastRedirect\\companions";
        ensure_dir_recursive(dir);
        return dir;
    }
    std::wstring dir = get_module_dir_w() + L"\\companions";
    ensure_dir_recursive(dir);
    return dir;
}

std::wstring CompanionManager::companion_dir(const std::string& id) {
    return companions_root_dir() + L"\\" + utf8_to_wide(to_lower_a(id));
}

const std::vector<InstallableCompanion>& CompanionManager::catalog() {
    static std::vector<InstallableCompanion> items = {
        {"otvdm",      "otvdm (WineVDM)",   "16-bit Win16 (NE) emulator for 64-bit Windows",
         "https://github.com/otya128/winevdm/releases", true},
        {"dosbox",     "DOSBox-X",          "16-bit DOS (MZ) emulator with modern GPU output",
         "https://github.com/joncampbell123/dosbox-x/releases", true},
        {"dgvoodoo2",  "dgVoodoo2",         "DirectDraw / Direct3D 1-8 wrapper to D3D11/12",
         "https://github.com/dege-diosg/dgVoodoo2/releases", true},
        {"everything", "Everything Portable","VoidTools Everything instant NTFS file search service",
         "https://www.voidtools.com/", true},
        {"myterms",    "MyTerms",           "Native XP-to-Win11 GPU terminal companion",
         "https://gitlab.com/ibay770/myterms/-/releases", true},
        {"ultraview2", "UltraView2",        "Modern Chromium/CEF WebView2 & MSHTML bridge",
         "https://gitlab.com/ibay770/ultraview2/-/releases", false}
    };
    return items;
}

bool CompanionManager::install_companion(const std::string& raw_id,
                                         GlobalConfig& cfg,
                                         const std::wstring& config_save_path,
                                         const DownloadProgressCallback& cb,
                                         std::string& out_msg) {
    std::string id = to_lower_a(raw_id);
    if (id == "winevdm") id = "otvdm";
    if (id == "dosbox-x") id = "dosbox";
    if (id == "dgvoodoo") id = "dgvoodoo2";

    auto& os = OsLoader::instance();
    bool os64 = os.version.is_64bit_os;

    std::string dl_url, asset_name, tag, err;
    bool is_zip = true;

    if (cb) cb(DownloadProgress{"resolving", 0, 0});

    if (id == "otvdm") {
        if (!resolve_github_asset("otya128/winevdm",
                                  [](const std::string& n) {
                                      return n.find(".zip") != std::string::npos && n.find("otvdm") != std::string::npos;
                                  },
                                  dl_url, asset_name, tag, err)) {
            out_msg = "Failed to resolve otvdm release: " + err;
            return false;
        }
    } else if (id == "dosbox") {
        bool ok = resolve_github_asset("joncampbell123/dosbox-x",
                                       [os64](const std::string& n) {
                                           if (n.find(".zip") == std::string::npos) return false;
                                           if (n.find("portable") == std::string::npos) return false;
                                           if (os64) return n.find("mingw64") != std::string::npos;
                                           return n.find("mingw32-") != std::string::npos;
                                       },
                                       dl_url, asset_name, tag, err);
        if (!ok) {
            ok = resolve_github_asset("joncampbell123/dosbox-x",
                                      [os64](const std::string& n) {
                                          if (n.find(".zip") == std::string::npos) return false;
                                          return os64 ? (n.find("win64") != std::string::npos)
                                                      : (n.find("win32") != std::string::npos);
                                      },
                                      dl_url, asset_name, tag, err);
        }
        if (!ok) {
            out_msg = "Failed to resolve DOSBox-X release: " + err;
            return false;
        }
    } else if (id == "dgvoodoo2") {
        if (!resolve_github_asset("dege-diosg/dgVoodoo2",
                                  [](const std::string& n) {
                                      return n.find("dgvoodoo2_") != std::string::npos &&
                                             n.find(".zip") != std::string::npos &&
                                             n.find("_dbg") == std::string::npos &&
                                             n.find("_dev") == std::string::npos;
                                  },
                                  dl_url, asset_name, tag, err)) {
            out_msg = "Failed to resolve dgVoodoo2 release: " + err;
            return false;
        }
    } else if (id == "everything") {
        tag = "1.4.1.1026";
        asset_name = os64 ? "Everything-1.4.1.1026.x64.zip" : "Everything-1.4.1.1026.x86.zip";
        dl_url = "https://www.voidtools.com/" + asset_name;
    } else if (id == "myterms") {
        if (!resolve_gitlab_asset("ibay770%2Fmyterms",
                                  [os64](const std::string& n) {
                                      bool has_zip = n.find("zip") != std::string::npos;
                                      bool has_port = n.find("portable") != std::string::npos;
                                      bool arch_ok = os64 ? (n.find("x64") != std::string::npos || n.find("64-bit") != std::string::npos)
                                                          : (n.find("x86") != std::string::npos || n.find("32-bit") != std::string::npos);
                                      return has_zip && has_port && arch_ok;
                                  },
                                  dl_url, asset_name, tag, err)) {
            out_msg = "Failed to resolve MyTerms release: " + err;
            return false;
        }
    } else if (id == "ultraview2") {
        is_zip = false;
        if (!resolve_gitlab_asset("ibay770%2Fultraview2",
                                  [os64](const std::string& n) {
                                      if (n.find("setup.exe") == std::string::npos) return false;
                                      return os64 ? (n.find("x64") != std::string::npos)
                                                  : (n.find("x86") != std::string::npos);
                                  },
                                  dl_url, asset_name, tag, err)) {
            out_msg = "Failed to resolve UltraView2 release: " + err;
            return false;
        }
    } else {
        out_msg = "Unknown companion id '" + raw_id + "'. Supported: otvdm, dosbox, dgvoodoo2, everything, myterms, ultraview2.";
        return false;
    }

    std::wstring tmp_dir = companions_root_dir() + L"\\.tmp";
    ensure_dir_recursive(tmp_dir);
    std::wstring dl_file = tmp_dir + L"\\" + utf8_to_wide(sanitize_filename(asset_name, is_zip ? ".zip" : ".exe"));

    if (!NetClient::download_file(dl_url, dl_file, cb, err)) {
        out_msg = "Download failed for " + id + " (" + dl_url + "): " + err;
        return false;
    }

    std::wstring dst_dir = companion_dir(id);
    if (is_zip) {
        if (cb) cb(DownloadProgress{"extracting", 0, 0});
        remove_dir_recursive(dst_dir);
        if (!NetClient::extract_zip(dl_file, dst_dir, err)) {
            DeleteFileW(dl_file.c_str());
            out_msg = "Extraction failed for " + id + ": " + err;
            return false;
        }
        DeleteFileW(dl_file.c_str());
    } else {
        ensure_dir_recursive(dst_dir);
        std::wstring dst_exe = dst_dir + L"\\" + get_filename_w(dl_file);
        MoveFileExW(dl_file.c_str(), dst_exe.c_str(), MOVEFILE_REPLACE_EXISTING);
        // Run Inno Setup silently for current user if applicable
        if (cb) cb(DownloadProgress{"extracting", 0, 0});
        DWORD exit_code = 1;
        std::wstring inst_cmd = L"\"" + dst_exe + L"\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART";
        run_hidden_process(inst_cmd, 180000, exit_code);
    }

    // Wire discovered executable / directory directly into GlobalConfig
    std::wstring resolved_path = dst_dir;
    if (id == "otvdm") {
        std::wstring exe = find_file_recursive(dst_dir, L"otvdmw.exe");
        if (exe.empty()) exe = find_file_recursive(dst_dir, L"otvdm.exe");
        if (!exe.empty()) {
            cfg.otvdm_path = wide_to_utf8(exe);
            resolved_path = exe;
        }
    } else if (id == "dosbox") {
        std::wstring exe = find_file_recursive(dst_dir, L"dosbox-x.exe");
        if (exe.empty()) exe = find_file_recursive(dst_dir, L"dosbox.exe");
        if (!exe.empty()) {
            cfg.dosbox_path = wide_to_utf8(exe);
            resolved_path = exe;
        }
    } else if (id == "dgvoodoo2") {
        std::wstring cpl = find_file_recursive(dst_dir, L"dgvoodoocpl.exe");
        if (!cpl.empty()) {
            resolved_path = get_directory_w(cpl);
        }
        cfg.dgvoodoo_path = wide_to_utf8(resolved_path);
    } else if (id == "myterms") {
        std::wstring exe = find_file_recursive(dst_dir, L"myterms.exe");
        if (!exe.empty()) {
            cfg.myterms_path = wide_to_utf8(exe);
            resolved_path = exe;
        }
    } else if (id == "ultraview2") {
        if (dir_exists_w(L"C:\\Program Files\\UltraView2")) {
            resolved_path = L"C:\\Program Files\\UltraView2";
        }
        cfg.ultraview2_path = wide_to_utf8(resolved_path);
    }

    std::wstring save_to = config_save_path.empty() ? GlobalConfig::default_user_config_path() : config_save_path;
    cfg.save_to_file(save_to);

    if (cb) cb(DownloadProgress{"done", 1, 1});
    out_msg = "Installed " + id + (tag.empty() ? "" : (" " + tag)) + " -> " + wide_to_utf8(resolved_path);
    return true;
}

bool CompanionManager::remove_companion(const std::string& raw_id,
                                        GlobalConfig& cfg,
                                        const std::wstring& config_save_path,
                                        std::string& out_msg) {
    std::string id = to_lower_a(raw_id);
    if (id == "winevdm") id = "otvdm";
    if (id == "dosbox-x") id = "dosbox";
    if (id == "dgvoodoo") id = "dgvoodoo2";

    std::wstring dir = companion_dir(id);
    if (!dir_exists_w(dir)) {
        out_msg = "Inline companion '" + id + "' is not installed in " + wide_to_utf8(dir);
        return false;
    }
    remove_dir_recursive(dir);

    std::string low_dir = to_lower_a(wide_to_utf8(dir));
    auto clear_if_inside = [&](std::string& field) {
        if (!field.empty() && to_lower_a(field).find(low_dir) == 0) {
            field.clear();
        }
    };
    clear_if_inside(cfg.otvdm_path);
    clear_if_inside(cfg.dosbox_path);
    clear_if_inside(cfg.dgvoodoo_path);
    clear_if_inside(cfg.myterms_path);
    clear_if_inside(cfg.ultraview2_path);

    std::wstring save_to = config_save_path.empty() ? GlobalConfig::default_user_config_path() : config_save_path;
    cfg.save_to_file(save_to);

    out_msg = "Removed inline companion '" + id + "' from " + wide_to_utf8(dir);
    return true;
}

int Updater::compare_semver(const std::string& a, const std::string& b) {
    auto parse = [](const std::string& s, int out[3]) {
        out[0] = out[1] = out[2] = 0;
        size_t i = 0;
        while (i < s.size() && (s[i] == 'v' || s[i] == 'V' || s[i] == ' ')) ++i;
        for (int part = 0; part < 3 && i < s.size(); ++part) {
            int val = 0;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
                val = val * 10 + (s[i] - '0');
                ++i;
            }
            out[part] = val;
            if (i < s.size() && s[i] == '.') ++i;
            else break;
        }
    };
    int va[3], vb[3];
    parse(a, va);
    parse(b, vb);
    for (int k = 0; k < 3; ++k) {
        if (va[k] < vb[k]) return -1;
        if (va[k] > vb[k]) return 1;
    }
    return 0;
}

UpdateCheckResult Updater::check_for_update() {
    UpdateCheckResult res;
    res.current_version = FR_VERSION_STRING;

    std::string body, err;
    if (!NetClient::http_get_string(
            "https://gitlab.com/api/v4/projects/ibay770%2Ffastredirect/releases?per_page=1",
            body, err)) {
        res.message = "Update check failed: " + err;
        return res;
    }

    Json arr;
    std::string perr;
    if (!Json::parse(body, arr, &perr) || !arr.is_array() || arr.as_array().empty()) {
        res.message = "No GitLab releases found.";
        return res;
    }

    const Json& rel = arr.as_array()[0];
    res.latest_version = rel.get("tag_name").as_string("");
    res.released_at = rel.get("released_at").as_string("");
    if (rel.has("_links") && rel.get("_links").is_object()) {
        res.release_url = rel.get("_links").get("self").as_string("");
    }
    if (res.release_url.empty() && !res.latest_version.empty()) {
        res.release_url = "https://gitlab.com/ibay770/fastredirect/-/releases/" + res.latest_version;
    }

    bool os64 = OsLoader::instance().version.is_64bit_os;
    if (rel.has("assets") && rel.get("assets").is_object() &&
        rel.get("assets").has("links") && rel.get("assets").get("links").is_array()) {
        for (const auto& lk : rel.get("assets").get("links").as_array()) {
            if (!lk.is_object()) continue;
            std::string name = lk.get("name").as_string("");
            std::string low = to_lower_a(name);
            std::string url = lk.get("direct_asset_url").as_string("");
            if (url.empty()) url = lk.get("url").as_string("");
            if (url.empty()) continue;

            if (low.find("setup") != std::string::npos && low.find(".exe") != std::string::npos) {
                bool match_arch = os64 ? (low.find("x86") == std::string::npos || low.find("x64") != std::string::npos)
                                       : (low.find("x86") != std::string::npos);
                if (res.installer_url.empty() || match_arch) {
                    res.installer_url = url;
                    res.installer_name = name;
                }
            } else if (low.find("portable") != std::string::npos && low.find(".zip") != std::string::npos) {
                bool match_arch = os64 ? (low.find("x86") == std::string::npos)
                                       : (low.find("x86") != std::string::npos);
                if (res.portable_url.empty() || match_arch) {
                    res.portable_url = url;
                    res.portable_name = name;
                }
            }
        }
    }

    res.ok = true;
    res.update_available = (compare_semver(res.current_version, res.latest_version) < 0);
    if (res.update_available) {
        res.message = "Update available: v" + res.current_version + " -> " + res.latest_version;
    } else {
        res.message = "FastRedirect v" + res.current_version + " is up to date (latest published: " +
                      (res.latest_version.empty() ? "none" : res.latest_version) + ").";
    }
    return res;
}

bool Updater::download_update(const UpdateCheckResult& info,
                              bool prefer_installer,
                              std::wstring& out_saved_path,
                              const DownloadProgressCallback& cb,
                              std::string& out_msg) {
    std::string url = prefer_installer ? info.installer_url : info.portable_url;
    std::string fname = prefer_installer ? info.installer_name : info.portable_name;
    std::string ext = prefer_installer ? ".exe" : ".zip";
    if (url.empty()) {
        url = prefer_installer ? info.portable_url : info.installer_url;
        fname = prefer_installer ? info.portable_name : info.installer_name;
        ext = prefer_installer ? ".zip" : ".exe";
    }
    if (url.empty()) {
        out_msg = "No downloadable release artifact found for " + info.latest_version;
        return false;
    }

    wchar_t appdata[MAX_PATH] = {};
    std::wstring upd_dir;
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", appdata, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 48) {
        upd_dir = std::wstring(appdata, n) + L"\\FastRedirect\\updates";
    } else {
        upd_dir = get_module_dir_w() + L"\\updates";
    }
    ensure_dir_recursive(upd_dir);

    out_saved_path = upd_dir + L"\\" + utf8_to_wide(sanitize_filename(fname, ext));
    std::string err;
    if (!NetClient::download_file(url, out_saved_path, cb, err)) {
        out_msg = "Failed to download update: " + err;
        return false;
    }
    out_msg = "Downloaded FastRedirect " + info.latest_version + " to " + wide_to_utf8(out_saved_path);
    return true;
}

} // namespace fr
