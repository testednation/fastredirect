#include "fastredirect/pe_inspector.h"
#include <algorithm>
#include <set>

namespace fr {

const char* to_string(BinaryKind k) {
    switch (k) {
        case BinaryKind::Unknown: return "UNKNOWN";
        case BinaryKind::Dos16: return "DOS16";
        case BinaryKind::Win16: return "WIN16";
        case BinaryKind::Win32Console: return "WIN32_CONSOLE";
        case BinaryKind::Win32LegacyGui: return "WIN32_LEGACY_GUI";
        case BinaryKind::Win32Modern: return "WIN32_MODERN";
    }
    return "UNKNOWN";
}

const char* to_string(LegacyFramework f) {
    switch (f) {
        case LegacyFramework::None: return "None";
        case LegacyFramework::VisualBasic: return "VB6";
        case LegacyFramework::MfcClassic: return "MFC";
        case LegacyFramework::DirectDraw: return "DirectDraw";
        case LegacyFramework::DelphiVcl: return "Delphi/VCL";
        case LegacyFramework::LegacyQt: return "LegacyQt";
        case LegacyFramework::TclTk: return "Tcl/Tk";
        case LegacyFramework::DotNetWinForms: return "WinForms/.NET";
        case LegacyFramework::MshtmlIe: return "MSHTML/IE";
        case LegacyFramework::WebView2: return "WebView2";
    }
    return "None";
}

LegacyFramework detect_framework_from_imports(const std::vector<std::string>& imports) {
    for (const auto& imp : imports) {
        std::string low = to_lower_a(imp);
        if (low.find("msvbvm60") != std::string::npos || low.find("msvbvm50") != std::string::npos)
            return LegacyFramework::VisualBasic;
        if (low.find("ddraw") != std::string::npos || low.find("d3d8") != std::string::npos ||
            low.find("d3dim") != std::string::npos)
            return LegacyFramework::DirectDraw;
        if (low.find("webview2loader") != std::string::npos)
            return LegacyFramework::WebView2;
        if (low.find("mshtml") != std::string::npos || low.find("shdocvw") != std::string::npos ||
            low.find("ieframe") != std::string::npos)
            return LegacyFramework::MshtmlIe;
        if (low.rfind("mfc", 0) == 0 && low.find(".dll") != std::string::npos)
            return LegacyFramework::MfcClassic;
        if (low.find("borlndmm") != std::string::npos || low.rfind("vcl", 0) == 0 ||
            low.rfind("rtl", 0) == 0)
            return LegacyFramework::DelphiVcl;
        if (low.find("qtgui4") != std::string::npos || low.find("qtcore4") != std::string::npos ||
            low.find("qt5widgets") != std::string::npos)
            return LegacyFramework::LegacyQt;
        if (low.rfind("tk8", 0) == 0 || low.rfind("tcl8", 0) == 0)
            return LegacyFramework::TclTk;
        if (low == "mscoree.dll")
            return LegacyFramework::DotNetWinForms;
    }
    return LegacyFramework::None;
}

Json PeInspectionResult::to_json() const {
    Json j = Json::object();
    j["path"] = wide_to_utf8(path);
    j["valid"] = valid;
    j["kind"] = to_string(kind);
    j["framework"] = to_string(framework);
    j["bits"] = bits;
    j["subsystem"] = static_cast<int>(subsystem);
    j["subsystem_version"] = std::to_string(major_subsys_ver) + "." + std::to_string(minor_subsys_ver);
    j["is_dll"] = is_dll;
    j["is_signed"] = is_signed;
    j["is_already_patched"] = is_already_patched;
    j["has_proxy_deployed"] = has_proxy_deployed;
    j["is_system_protected"] = is_system_protected;
    j["is_excluded"] = is_excluded;
    j["has_manifest"] = has_manifest;
    j["has_dpi_manifest"] = has_dpi_manifest;
    j["has_comctl_v6"] = has_comctl_v6;
    j["uses_gdi"] = uses_gdi;
    j["uses_modern_gpu"] = uses_modern_gpu;
    j["legacy_score"] = legacy_score;
    Json isa = Json::object();
    isa["summary"] = cpu_isa.summary();
    isa["avx"] = cpu_isa.uses_avx;
    isa["avx2"] = cpu_isa.uses_avx2;
    isa["fma"] = cpu_isa.uses_fma;
    isa["bmi"] = cpu_isa.uses_bmi;
    isa["f16c"] = cpu_isa.uses_f16c;
    isa["sse4"] = cpu_isa.uses_sse4;
    isa["vex_count"] = static_cast<int>(cpu_isa.vex_instruction_count);
    j["cpu_isa"] = std::move(isa);
    Json imp = Json::array();
    for (const auto& s : imports) imp.push_back(s);
    j["imports"] = std::move(imp);
    Json rsn = Json::array();
    for (const auto& s : reasons) rsn.push_back(s);
    j["reasons"] = std::move(rsn);
    return j;
}

namespace {

bool rva_to_offset(uint32_t rva, const IMAGE_SECTION_HEADER* secs, uint16_t num_secs,
                   size_t file_size, size_t& out_off) {
    for (uint16_t i = 0; i < num_secs; ++i) {
        uint32_t va = secs[i].VirtualAddress;
        uint32_t vsz = secs[i].Misc.VirtualSize ? secs[i].Misc.VirtualSize : secs[i].SizeOfRawData;
        uint32_t span = (vsz > secs[i].SizeOfRawData) ? vsz : secs[i].SizeOfRawData;
        if (rva >= va && rva < va + span) {
            uint32_t delta = rva - va;
            if (delta < secs[i].SizeOfRawData) {
                size_t off = static_cast<size_t>(secs[i].PointerToRawData) + delta;
                if (off < file_size) {
                    out_off = off;
                    return true;
                }
            }
        }
    }
    return false;
}

// Parse RT_MANIFEST (type 24) directly from the PE .rsrc directory without loading the binary
std::string extract_manifest_from_rsrc(const std::vector<uint8_t>& data,
                                       uint32_t rsrc_rva,
                                       const IMAGE_SECTION_HEADER* secs,
                                       uint16_t num_secs) {
    size_t rsrc_base = 0;
    if (!rsrc_rva || !rva_to_offset(rsrc_rva, secs, num_secs, data.size(), rsrc_base)) {
        return "";
    }

    auto read_dir = [&](size_t dir_off, const IMAGE_RESOURCE_DIRECTORY*& dir,
                        const IMAGE_RESOURCE_DIRECTORY_ENTRY*& entries, uint32_t& count) -> bool {
        if (dir_off + sizeof(IMAGE_RESOURCE_DIRECTORY) > data.size()) return false;
        dir = reinterpret_cast<const IMAGE_RESOURCE_DIRECTORY*>(data.data() + dir_off);
        count = static_cast<uint32_t>(dir->NumberOfNamedEntries) + dir->NumberOfIdEntries;
        size_t ent_off = dir_off + sizeof(IMAGE_RESOURCE_DIRECTORY);
        if (ent_off + count * sizeof(IMAGE_RESOURCE_DIRECTORY_ENTRY) > data.size()) return false;
        entries = reinterpret_cast<const IMAGE_RESOURCE_DIRECTORY_ENTRY*>(data.data() + ent_off);
        return true;
    };

    const IMAGE_RESOURCE_DIRECTORY* root_dir = nullptr;
    const IMAGE_RESOURCE_DIRECTORY_ENTRY* root_ents = nullptr;
    uint32_t root_count = 0;
    if (!read_dir(rsrc_base, root_dir, root_ents, root_count)) return "";

    for (uint32_t i = 0; i < root_count; ++i) {
        if (root_ents[i].NameIsString) continue;
        if (root_ents[i].Id != 24) continue; // RT_MANIFEST = 24
        if (!root_ents[i].DataIsDirectory) continue;

        const IMAGE_RESOURCE_DIRECTORY* id_dir = nullptr;
        const IMAGE_RESOURCE_DIRECTORY_ENTRY* id_ents = nullptr;
        uint32_t id_count = 0;
        if (!read_dir(rsrc_base + root_ents[i].OffsetToDirectory, id_dir, id_ents, id_count)) continue;

        for (uint32_t j = 0; j < id_count; ++j) {
            if (!id_ents[j].DataIsDirectory) continue;
            const IMAGE_RESOURCE_DIRECTORY* lang_dir = nullptr;
            const IMAGE_RESOURCE_DIRECTORY_ENTRY* lang_ents = nullptr;
            uint32_t lang_count = 0;
            if (!read_dir(rsrc_base + id_ents[j].OffsetToDirectory, lang_dir, lang_ents, lang_count)) continue;

            for (uint32_t k = 0; k < lang_count; ++k) {
                if (lang_ents[k].DataIsDirectory) continue;
                size_t data_ent_off = rsrc_base + lang_ents[k].OffsetToData;
                if (data_ent_off + sizeof(IMAGE_RESOURCE_DATA_ENTRY) > data.size()) continue;
                const auto* de = reinterpret_cast<const IMAGE_RESOURCE_DATA_ENTRY*>(data.data() + data_ent_off);
                size_t xml_off = 0;
                if (de->Size > 0 && de->Size < 1024 * 1024 &&
                    rva_to_offset(de->OffsetToData, secs, num_secs, data.size(), xml_off) &&
                    xml_off + de->Size <= data.size()) {
                    return std::string(reinterpret_cast<const char*>(data.data() + xml_off), de->Size);
                }
            }
        }
    }
    return "";
}

bool read_cstr(const std::vector<uint8_t>& data, size_t off, std::string& out, size_t max_len = 256) {
    if (off >= data.size()) return false;
    size_t end = off;
    while (end < data.size() && end - off < max_len && data[end] != 0) ++end;
    if (end == off || end >= data.size()) return false;
    out.assign(reinterpret_cast<const char*>(data.data() + off), end - off);
    return true;
}

} // namespace

PeInspectionResult inspect_binary(const std::wstring& path) {
    PeInspectionResult res;
    res.path = path;
    res.is_system_protected = is_path_system_protected(path);
    res.is_excluded = is_process_excluded(path);
    res.has_proxy_deployed = file_exists_w(get_directory_w(path) + L"\\version.dll") &&
                             (file_exists_w(get_directory_w(path) + L"\\fr_runtime32.dll") ||
                              file_exists_w(get_directory_w(path) + L"\\fr_runtime64.dll"));

    std::vector<uint8_t> data;
    if (!read_file_bytes(path, data) || data.size() < sizeof(IMAGE_DOS_HEADER)) {
        return res;
    }

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(data.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return res;
    }

    res.valid = true;

    // Check if e_lfanew points to a valid extended header (PE, NE, LE/LX)
    bool has_ext = (dos->e_lfanew >= static_cast<LONG>(sizeof(IMAGE_DOS_HEADER)) &&
                    static_cast<size_t>(dos->e_lfanew) + 4 <= data.size());

    if (!has_ext) {
        res.kind = BinaryKind::Dos16;
        res.bits = 16;
        res.legacy_score = 100;
        res.reasons.push_back("16-bit DOS MZ executable (requires DOSBox/NTVDM)");
        return res;
    }

    uint32_t ext_off = static_cast<uint32_t>(dos->e_lfanew);
    uint16_t sig16 = *reinterpret_cast<const uint16_t*>(data.data() + ext_off);
    uint32_t sig32 = *reinterpret_cast<const uint32_t*>(data.data() + ext_off);

    if (sig16 == IMAGE_OS2_SIGNATURE) { // 'NE' -> Win16 / OS2 16-bit
        res.kind = BinaryKind::Win16;
        res.bits = 16;
        res.legacy_score = 98;
        res.reasons.push_back("16-bit Windows NE executable (requires otvdm/NTVDM)");
        return res;
    }

    if (sig32 != IMAGE_NT_SIGNATURE) {
        res.kind = BinaryKind::Dos16;
        res.bits = 16;
        res.legacy_score = 100;
        res.reasons.push_back("16-bit DOS executable (no PE header)");
        return res;
    }

    // Parse PE32 / PE32+
    if (ext_off + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) > data.size()) {
        res.valid = false;
        return res;
    }

    const auto* fh = reinterpret_cast<const IMAGE_FILE_HEADER*>(data.data() + ext_off + sizeof(DWORD));
    res.machine = fh->Machine;
    res.is_dll = (fh->Characteristics & IMAGE_FILE_DLL) != 0;

    size_t opt_off = ext_off + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER);
    if (opt_off + fh->SizeOfOptionalHeader > data.size() || fh->SizeOfOptionalHeader < 96) {
        res.valid = false;
        return res;
    }

    uint16_t magic = *reinterpret_cast<const uint16_t*>(data.data() + opt_off);
    IMAGE_DATA_DIRECTORY import_dir = {};
    IMAGE_DATA_DIRECTORY rsrc_dir = {};
    IMAGE_DATA_DIRECTORY sec_dir = {};

    if (magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        res.bits = 32;
        const auto* opt = reinterpret_cast<const IMAGE_OPTIONAL_HEADER32*>(data.data() + opt_off);
        res.subsystem = opt->Subsystem;
        res.major_os_ver = opt->MajorOperatingSystemVersion;
        res.minor_os_ver = opt->MinorOperatingSystemVersion;
        res.major_subsys_ver = opt->MajorSubsystemVersion;
        res.minor_subsys_ver = opt->MinorSubsystemVersion;
        res.checksum = opt->CheckSum;
        if (opt->NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_IMPORT)
            import_dir = opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (opt->NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_RESOURCE)
            rsrc_dir = opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE];
        if (opt->NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_SECURITY)
            sec_dir = opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY];
    } else if (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        res.bits = 64;
        const auto* opt = reinterpret_cast<const IMAGE_OPTIONAL_HEADER64*>(data.data() + opt_off);
        res.subsystem = opt->Subsystem;
        res.major_os_ver = opt->MajorOperatingSystemVersion;
        res.minor_os_ver = opt->MinorOperatingSystemVersion;
        res.major_subsys_ver = opt->MajorSubsystemVersion;
        res.minor_subsys_ver = opt->MinorSubsystemVersion;
        res.checksum = opt->CheckSum;
        if (opt->NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_IMPORT)
            import_dir = opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (opt->NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_RESOURCE)
            rsrc_dir = opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE];
        if (opt->NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_SECURITY)
            sec_dir = opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY];
    } else {
        res.valid = false;
        return res;
    }

    res.is_signed = (sec_dir.VirtualAddress != 0 && sec_dir.Size > 0);

    size_t secs_off = opt_off + fh->SizeOfOptionalHeader;
    if (secs_off + fh->NumberOfSections * sizeof(IMAGE_SECTION_HEADER) > data.size()) {
        res.valid = false;
        return res;
    }
    const auto* secs = reinterpret_cast<const IMAGE_SECTION_HEADER*>(data.data() + secs_off);

    for (uint16_t i = 0; i < fh->NumberOfSections; ++i) {
        if (std::memcmp(secs[i].Name, ".fredir", 7) == 0) {
            res.is_already_patched = true;
        }
        bool is_exec = (secs[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0 ||
                       (std::memcmp(secs[i].Name, ".text", 5) == 0);
        if (is_exec && secs[i].SizeOfRawData >= 16 &&
            static_cast<size_t>(secs[i].PointerToRawData) + secs[i].SizeOfRawData <= data.size()) {
            auto sec_isa = scan_code_isa(data.data() + secs[i].PointerToRawData,
                                         secs[i].SizeOfRawData, res.bits == 64);
            res.cpu_isa.uses_avx  |= sec_isa.uses_avx;
            res.cpu_isa.uses_avx2 |= sec_isa.uses_avx2;
            res.cpu_isa.uses_fma  |= sec_isa.uses_fma;
            res.cpu_isa.uses_bmi  |= sec_isa.uses_bmi;
            res.cpu_isa.uses_f16c |= sec_isa.uses_f16c;
            res.cpu_isa.uses_sse4 |= sec_isa.uses_sse4;
            res.cpu_isa.vex_instruction_count += sec_isa.vex_instruction_count;
            res.cpu_isa.vex256_instruction_count += sec_isa.vex256_instruction_count;
            res.cpu_isa.fma_instruction_count += sec_isa.fma_instruction_count;
            res.cpu_isa.bmi_instruction_count += sec_isa.bmi_instruction_count;
        }
    }
    if (res.cpu_isa.uses_avx || res.cpu_isa.uses_avx2 || res.cpu_isa.uses_fma || res.cpu_isa.uses_bmi) {
        res.reasons.push_back("Uses newer CPU instructions: " + res.cpu_isa.summary() +
                              " (redirectable to SSE via --avx-redirect)");
    }

    // Parse imported DLLs
    if (import_dir.VirtualAddress != 0) {
        size_t imp_off = 0;
        if (rva_to_offset(import_dir.VirtualAddress, secs, fh->NumberOfSections, data.size(), imp_off)) {
            while (imp_off + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= data.size()) {
                const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(data.data() + imp_off);
                if (desc->Name == 0 && desc->FirstThunk == 0 && desc->OriginalFirstThunk == 0) break;
                size_t name_off = 0;
                if (desc->Name && rva_to_offset(desc->Name, secs, fh->NumberOfSections, data.size(), name_off)) {
                    std::string dll_name;
                    if (read_cstr(data, name_off, dll_name)) {
                        res.imports.push_back(dll_name);
                        std::string low = to_lower_a(dll_name);
                        if (low == "fr_runtime32.dll" || low == "fr_runtime64.dll") {
                            res.is_already_patched = true;
                        }
                        if (low == "gdi32.dll" || low == "user32.dll") {
                            res.uses_gdi = true;
                        }
                        if (low == "d2d1.dll" || low == "d3d11.dll" || low == "d3d12.dll" ||
                            low == "dcomp.dll" || low == "vulkan-1.dll" || low == "dxgi.dll") {
                            res.uses_modern_gpu = true;
                        }
                    }
                }
                imp_off += sizeof(IMAGE_IMPORT_DESCRIPTOR);
            }
        }
    }

    // Detect classic runtime framework from imports
    res.framework = detect_framework_from_imports(res.imports);
    if (res.framework != LegacyFramework::None) {
        res.reasons.push_back(std::string("Detected framework: ") + to_string(res.framework));
    }

    // Parse embedded manifest
    if (rsrc_dir.VirtualAddress != 0) {
        res.manifest_xml = extract_manifest_from_rsrc(data, rsrc_dir.VirtualAddress, secs, fh->NumberOfSections);
        if (!res.manifest_xml.empty()) {
            res.has_manifest = true;
            std::string low_xml = to_lower_a(res.manifest_xml);
            if (low_xml.find("dpiaware") != std::string::npos ||
                low_xml.find("dpiawareness") != std::string::npos) {
                res.has_dpi_manifest = true;
            }
            if (low_xml.find("microsoft.windows.common-controls") != std::string::npos &&
                low_xml.find("6.0.0.0") != std::string::npos) {
                res.has_comctl_v6 = true;
            }
        }
    }

    // Compute legacy score & classification
    int score = 0;
    if (res.subsystem == IMAGE_SUBSYSTEM_WINDOWS_CUI) {
        res.kind = BinaryKind::Win32Console;
        score += 45;
        res.reasons.push_back("Win32 Console (CUI) subsystem");
    } else if (res.subsystem == IMAGE_SUBSYSTEM_WINDOWS_GUI) {
        if (res.major_subsys_ver <= 4) {
            score += 40;
            res.reasons.push_back("Win9x/NT4 subsystem version (" +
                                  std::to_string(res.major_subsys_ver) + "." +
                                  std::to_string(res.minor_subsys_ver) + ")");
        } else if (res.major_subsys_ver == 5) {
            score += 35;
            res.reasons.push_back("Windows 2000/XP subsystem version (" +
                                  std::to_string(res.major_subsys_ver) + "." +
                                  std::to_string(res.minor_subsys_ver) + ")");
        } else if (res.major_subsys_ver == 6 && res.minor_subsys_ver <= 1) {
            score += 20;
            res.reasons.push_back("Windows Vista/7 subsystem version");
        }

        if (!res.has_dpi_manifest) {
            score += 25;
            res.reasons.push_back("Missing DPI awareness manifest");
        }
        if (!res.has_comctl_v6) {
            score += 15;
            res.reasons.push_back("Missing ComCtl32 v6 visual styles manifest");
        }
        if (res.uses_gdi && !res.uses_modern_gpu) {
            score += 20;
            res.reasons.push_back("Pure GDI/USER32 rendering (no D2D/D3D11/DComp imports)");
        } else if (res.uses_modern_gpu) {
            score -= 30;
            res.reasons.push_back("Already imports modern GPU APIs");
        }

        if (score < 0) score = 0;
        if (score > 100) score = 100;
        res.kind = (score >= 30) ? BinaryKind::Win32LegacyGui : BinaryKind::Win32Modern;
    } else {
        res.kind = BinaryKind::Unknown;
    }

    if (res.subsystem == IMAGE_SUBSYSTEM_WINDOWS_CUI) {
        if (res.major_subsys_ver <= 5) {
            score += 25;
            res.reasons.push_back("XP/2000-era console subsystem");
        }
        if (score > 100) score = 100;
    }

    res.legacy_score = score;
    return res;
}

namespace {

void scan_dir_impl(const std::wstring& dir, bool recursive, int depth, int max_depth,
                   int min_score, std::vector<PeInspectionResult>& out,
                   std::set<std::wstring>& seen) {
    if (depth > max_depth) return;
    if (is_path_system_protected(dir + L"\\dummy.exe")) return;

    std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (std::wcscmp(fd.cFileName, L".") == 0 || std::wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring full = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (recursive && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                scan_dir_impl(full, recursive, depth + 1, max_depth, min_score, out, seen);
            }
        } else {
            std::wstring low = to_lower_w(fd.cFileName);
            bool is_exe = (low.size() > 4 && low.compare(low.size() - 4, 4, L".exe") == 0);
            bool is_com = (low.size() > 4 && low.compare(low.size() - 4, 4, L".com") == 0);
            if (!is_exe && !is_com) continue;

            std::wstring key = to_lower_w(full);
            if (!seen.insert(key).second) continue;

            auto r = inspect_binary(full);
            if (r.valid && !r.is_dll && !r.is_excluded && !r.is_system_protected &&
                r.legacy_score >= min_score) {
                out.push_back(std::move(r));
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

void collect_uninstall_exes(HKEY root, const wchar_t* subkey, std::vector<std::wstring>& paths) {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hkey) != ERROR_SUCCESS) return;
    wchar_t name[256];
    DWORD idx = 0;
    while (true) {
        DWORD nlen = 256;
        if (RegEnumKeyExW(hkey, idx++, name, &nlen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        HKEY appk = nullptr;
        if (RegOpenKeyExW(hkey, name, 0, KEY_READ, &appk) == ERROR_SUCCESS) {
            wchar_t val[MAX_PATH * 2] = {};
            DWORD type = 0, sz = sizeof(val);
            if (RegQueryValueExW(appk, L"DisplayIcon", nullptr, &type, reinterpret_cast<BYTE*>(val), &sz) == ERROR_SUCCESS &&
                (type == REG_SZ || type == REG_EXPAND_SZ)) {
                std::wstring s(val);
                if (!s.empty() && s.front() == L'"') {
                    size_t endq = s.find(L'"', 1);
                    if (endq != std::wstring::npos) s = s.substr(1, endq - 1);
                } else {
                    size_t comma = s.find(L',');
                    if (comma != std::wstring::npos) s = s.substr(0, comma);
                }
                if (file_exists_w(s)) paths.push_back(s);
            }
            RegCloseKey(appk);
        }
    }
    RegCloseKey(hkey);
}

} // namespace

std::vector<PeInspectionResult> scan_directory(const std::wstring& root_dir,
                                               bool recursive,
                                               int max_depth,
                                               int min_score) {
    std::vector<PeInspectionResult> out;
    std::set<std::wstring> seen;
    scan_dir_impl(root_dir, recursive, 0, max_depth, min_score, out, seen);
    std::sort(out.begin(), out.end(), [](const PeInspectionResult& a, const PeInspectionResult& b) {
        return a.legacy_score > b.legacy_score;
    });
    return out;
}

std::vector<PeInspectionResult> scan_installed_apps(int min_score) {
    std::vector<std::wstring> candidates;
    collect_uninstall_exes(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", candidates);
    collect_uninstall_exes(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", candidates);
    collect_uninstall_exes(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", candidates);

    std::vector<PeInspectionResult> out;
    std::set<std::wstring> seen;
    for (const auto& p : candidates) {
        std::wstring low = to_lower_w(p);
        if (low.size() <= 4 || low.compare(low.size() - 4, 4, L".exe") != 0) continue;
        if (!seen.insert(low).second) continue;
        auto r = inspect_binary(p);
        if (r.valid && !r.is_dll && !r.is_excluded && !r.is_system_protected &&
            r.legacy_score >= min_score) {
            out.push_back(std::move(r));
        }
    }
    std::sort(out.begin(), out.end(), [](const PeInspectionResult& a, const PeInspectionResult& b) {
        return a.legacy_score > b.legacy_score;
    });
    return out;
}

} // namespace fr
