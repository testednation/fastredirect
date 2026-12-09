#include "fastredirect/pe_patcher.h"
#include "fastredirect/os_loader.h"
#include "fastredirect/pe_inspector.h"
#include <cstring>

namespace fr {

namespace {

uint32_t align_up(uint32_t val, uint32_t align) {
    if (align == 0) return val;
    return (val + align - 1) & ~(align - 1);
}

bool rva_to_off(uint32_t rva, const IMAGE_SECTION_HEADER* secs, uint16_t nsec,
                size_t fsz, size_t& out) {
    for (uint16_t i = 0; i < nsec; ++i) {
        uint32_t va = secs[i].VirtualAddress;
        uint32_t vsz = secs[i].Misc.VirtualSize ? secs[i].Misc.VirtualSize : secs[i].SizeOfRawData;
        uint32_t span = (vsz > secs[i].SizeOfRawData) ? vsz : secs[i].SizeOfRawData;
        if (rva >= va && rva < va + span) {
            uint32_t delta = rva - va;
            if (delta < secs[i].SizeOfRawData) {
                size_t off = static_cast<size_t>(secs[i].PointerToRawData) + delta;
                if (off < fsz) {
                    out = off;
                    return true;
                }
            }
        }
    }
    return false;
}

uint32_t compute_pe_checksum(const std::vector<uint8_t>& buf, size_t checksum_field_off) {
    auto& os = OsLoader::instance();
    os.ensure_shell_loaded();
    if (os.pCheckSumMappedFile) {
        DWORD hdr_sum = 0, check_sum = 0;
        std::vector<uint8_t> tmp = buf;
        if (os.pCheckSumMappedFile(tmp.data(), static_cast<DWORD>(tmp.size()), &hdr_sum, &check_sum)) {
            return check_sum;
        }
    }
    // Fallback RFC-1071 PE checksum
    uint64_t sum = 0;
    const size_t n = buf.size();
    for (size_t i = 0; i < n; i += 2) {
        if (i == checksum_field_off || i == checksum_field_off + 2) continue;
        uint16_t word = buf[i];
        if (i + 1 < n) word |= static_cast<uint16_t>(buf[i + 1]) << 8;
        sum += word;
        sum = (sum & 0xFFFFULL) + (sum >> 16);
    }
    sum = (sum & 0xFFFFULL) + (sum >> 16);
    return static_cast<uint32_t>(sum + n);
}

std::string build_modern_manifest(const std::string& existing_xml) {
    // Preserve requestedExecutionLevel if present
    std::string exec_level = "asInvoker";
    std::string low = to_lower_a(existing_xml);
    if (low.find("requireadministrator") != std::string::npos) {
        exec_level = "requireAdministrator";
    } else if (low.find("highestavailable") != std::string::npos) {
        exec_level = "highestAvailable";
    }

    return
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
        "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\" "
        "xmlns:asmv3=\"urn:schemas-microsoft-com:asm.v3\">\r\n"
        "  <dependency>\r\n"
        "    <dependentAssembly>\r\n"
        "      <assemblyIdentity type=\"win32\" name=\"Microsoft.Windows.Common-Controls\" "
        "version=\"6.0.0.0\" processorArchitecture=\"*\" publicKeyToken=\"6595b64144ccf1df\" language=\"*\"/>\r\n"
        "    </dependentAssembly>\r\n"
        "  </dependency>\r\n"
        "  <trustInfo xmlns=\"urn:schemas-microsoft-com:asm.v2\">\r\n"
        "    <security>\r\n"
        "      <requestedPrivileges>\r\n"
        "        <requestedExecutionLevel level=\"" + exec_level + "\" uiAccess=\"false\"/>\r\n"
        "      </requestedPrivileges>\r\n"
        "    </security>\r\n"
        "  </trustInfo>\r\n"
        "  <asmv3:application>\r\n"
        "    <asmv3:windowsSettings>\r\n"
        "      <dpiAware xmlns=\"http://schemas.microsoft.com/SMI/2005/WindowsSettings\">true/PM</dpiAware>\r\n"
        "      <dpiAwareness xmlns=\"http://schemas.microsoft.com/SMI/2016/WindowsSettings\">PerMonitorV2, PerMonitor</dpiAwareness>\r\n"
        "    </asmv3:windowsSettings>\r\n"
        "  </asmv3:application>\r\n"
        "  <compatibility xmlns=\"urn:schemas-microsoft-com:compatibility.v1\">\r\n"
        "    <application>\r\n"
        "      <supportedOS Id=\"{e2011457-1546-43c5-a5fe-008deee3d3f0}\"/>\r\n"
        "      <supportedOS Id=\"{35138b9a-5d96-4fbd-8e2d-a2440225f93a}\"/>\r\n"
        "      <supportedOS Id=\"{4a2f28e3-53b9-4441-ba9c-d69d4a4a6e38}\"/>\r\n"
        "      <supportedOS Id=\"{1f676c76-80e1-4239-95bb-83d0f6d0da78}\"/>\r\n"
        "      <supportedOS Id=\"{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}\"/>\r\n"
        "    </application>\r\n"
        "  </compatibility>\r\n"
        "</assembly>\r\n";
}

bool update_pe_manifest_resource(const std::wstring& exe_path, const std::string& xml) {
    HANDLE h = BeginUpdateResourceW(exe_path.c_str(), FALSE);
    if (!h) return false;
    BOOL ok = UpdateResourceW(h, MAKEINTRESOURCEW(24), MAKEINTRESOURCEW(1),
                              MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL),
                              const_cast<char*>(xml.data()), static_cast<DWORD>(xml.size()));
    if (!EndUpdateResourceW(h, !ok)) return false;
    return ok != FALSE;
}

} // namespace

PatchResult patch_executable(const std::wstring& exe_path, const PatchOptions& opts) {
    PatchResult res;
    auto info = inspect_binary(exe_path);
    if (!info.valid) {
        res.message = "File is not a valid executable.";
        return res;
    }
    if (info.bits != 32 && info.bits != 64) {
        res.message = "16-bit DOS/Win16 binaries cannot be statically PE-patched; use launch/delegation instead.";
        return res;
    }
    if (info.is_system_protected || info.is_excluded) {
        res.message = "Refusing to patch protected Windows system or excluded executable.";
        return res;
    }
    if (info.is_signed && !opts.force_signed) {
        res.message = "Executable is Authenticode-signed (patching invalidates signature). Use --force-signed or drop-in proxy/launch mode.";
        return res;
    }
    if (info.is_already_patched) {
        res.message = "Executable is already patched by FastRedirect.";
        return res;
    }

    // Step 1: Create .bak backup (preserve existing original .bak if already present)
    std::wstring bak_path = exe_path + L".bak";
    if (opts.create_backup && !file_exists_w(bak_path)) {
        if (!CopyFileW(exe_path.c_str(), bak_path.c_str(), TRUE)) {
            res.message = "Failed to create backup file (.bak). Check permissions.";
            return res;
        }
    }
    res.backup_path = bak_path;

    // Step 2: Update embedded manifest BEFORE adding our custom section so Windows resource
    // editor doesn't reorder/strip .fredir
    if (opts.inject_manifest) {
        std::string new_xml = build_modern_manifest(info.manifest_xml);
        if (!update_pe_manifest_resource(exe_path, new_xml)) {
            log_msg(LogLevel::Warn, "patcher", "Manifest resource update skipped/failed for %s",
                    wide_to_utf8(exe_path).c_str());
        }
    }

    // Step 3: Load PE bytes and append .fredir section with relocated Import Directory
    std::vector<uint8_t> buf;
    if (!read_file_bytes(exe_path, buf)) {
        res.message = "Failed to read executable bytes.";
        return res;
    }

    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(buf.data());
    uint32_t nt_off = static_cast<uint32_t>(dos->e_lfanew);
    auto* fh = reinterpret_cast<IMAGE_FILE_HEADER*>(buf.data() + nt_off + sizeof(DWORD));
    size_t opt_off = nt_off + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER);
    uint16_t magic = *reinterpret_cast<uint16_t*>(buf.data() + opt_off);
    bool is64 = (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC);

    uint32_t sec_align = 0, file_align = 0, size_of_headers = 0;
    IMAGE_DATA_DIRECTORY old_import = {};
    size_t checksum_off = 0;

    if (is64) {
        auto* opt = reinterpret_cast<IMAGE_OPTIONAL_HEADER64*>(buf.data() + opt_off);
        sec_align = opt->SectionAlignment;
        file_align = opt->FileAlignment;
        size_of_headers = opt->SizeOfHeaders;
        old_import = opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        checksum_off = opt_off + offsetof(IMAGE_OPTIONAL_HEADER64, CheckSum);
    } else {
        auto* opt = reinterpret_cast<IMAGE_OPTIONAL_HEADER32*>(buf.data() + opt_off);
        sec_align = opt->SectionAlignment;
        file_align = opt->FileAlignment;
        size_of_headers = opt->SizeOfHeaders;
        old_import = opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        checksum_off = opt_off + offsetof(IMAGE_OPTIONAL_HEADER32, CheckSum);
    }

    uint16_t num_secs = fh->NumberOfSections;
    size_t secs_off = opt_off + fh->SizeOfOptionalHeader;
    size_t new_sec_hdr_end = secs_off + (num_secs + 1) * sizeof(IMAGE_SECTION_HEADER);
    if (new_sec_hdr_end > size_of_headers) {
        res.message = "Insufficient PE header padding to add .fredir section header.";
        return res;
    }

    const auto* secs = reinterpret_cast<const IMAGE_SECTION_HEADER*>(buf.data() + secs_off);

    // Collect existing IMAGE_IMPORT_DESCRIPTOR entries
    std::vector<IMAGE_IMPORT_DESCRIPTOR> descriptors;
    if (old_import.VirtualAddress != 0) {
        size_t imp_off = 0;
        if (rva_to_off(old_import.VirtualAddress, secs, num_secs, buf.size(), imp_off)) {
            while (imp_off + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= buf.size()) {
                IMAGE_IMPORT_DESCRIPTOR d = {};
                std::memcpy(&d, buf.data() + imp_off, sizeof(d));
                if (d.Name == 0 && d.FirstThunk == 0 && d.OriginalFirstThunk == 0) break;
                descriptors.push_back(d);
                imp_off += sizeof(IMAGE_IMPORT_DESCRIPTOR);
            }
        }
    }

    // Compute new section VA and Raw Offset
    uint32_t max_va_end = 0;
    uint32_t max_raw_end = static_cast<uint32_t>(buf.size());
    for (uint16_t i = 0; i < num_secs; ++i) {
        uint32_t vsz = secs[i].Misc.VirtualSize ? secs[i].Misc.VirtualSize : secs[i].SizeOfRawData;
        uint32_t va_end = align_up(secs[i].VirtualAddress + vsz, sec_align);
        if (va_end > max_va_end) max_va_end = va_end;
        uint32_t r_end = secs[i].PointerToRawData + secs[i].SizeOfRawData;
        if (r_end > max_raw_end) max_raw_end = r_end;
    }

    uint32_t new_sec_va = align_up(max_va_end, sec_align);
    uint32_t new_sec_raw = align_up(max_raw_end, file_align);

    // Build .fredir section payload:
    // [descriptors (N + 1 + 1 null)] [dll_name_str] [ILT (2 entries)] [IAT (2 entries)]
    const std::string dll_name = is64 ? "fr_runtime64.dll" : "fr_runtime32.dll";
    size_t total_descs = descriptors.size() + 2; // existing + our new one + null terminator
    uint32_t desc_bytes = static_cast<uint32_t>(total_descs * sizeof(IMAGE_IMPORT_DESCRIPTOR));
    uint32_t dll_name_rel = align_up(desc_bytes, 16);
    uint32_t ilt_rel = align_up(dll_name_rel + static_cast<uint32_t>(dll_name.size() + 1), 16);
    uint32_t thunk_size = is64 ? 16u : 8u; // 1 entry + 1 null terminator
    uint32_t iat_rel = align_up(ilt_rel + thunk_size, 16);
    uint32_t payload_vsize = iat_rel + thunk_size;
    uint32_t payload_raw_size = align_up(payload_vsize, file_align);

    std::vector<uint8_t> sec_data(payload_raw_size, 0);

    IMAGE_IMPORT_DESCRIPTOR fr_desc = {};
    fr_desc.OriginalFirstThunk = new_sec_va + ilt_rel;
    fr_desc.Name = new_sec_va + dll_name_rel;
    fr_desc.FirstThunk = new_sec_va + iat_rel;
    descriptors.push_back(fr_desc);
    descriptors.push_back(IMAGE_IMPORT_DESCRIPTOR{}); // null terminator

    std::memcpy(sec_data.data(), descriptors.data(), descriptors.size() * sizeof(IMAGE_IMPORT_DESCRIPTOR));
    std::memcpy(sec_data.data() + dll_name_rel, dll_name.c_str(), dll_name.size() + 1);

    // Import ordinal #1 (FR_Bootstrap)
    if (is64) {
        uint64_t ord = IMAGE_ORDINAL_FLAG64 | 1ULL;
        std::memcpy(sec_data.data() + ilt_rel, &ord, sizeof(ord));
        std::memcpy(sec_data.data() + iat_rel, &ord, sizeof(ord));
    } else {
        uint32_t ord = IMAGE_ORDINAL_FLAG32 | 1u;
        std::memcpy(sec_data.data() + ilt_rel, &ord, sizeof(ord));
        std::memcpy(sec_data.data() + iat_rel, &ord, sizeof(ord));
    }

    // Resize file buffer and write new section header & data
    buf.resize(static_cast<size_t>(new_sec_raw) + payload_raw_size, 0);
    std::memcpy(buf.data() + new_sec_raw, sec_data.data(), sec_data.size());

    // Re-fetch header pointers after buf.resize()
    fh = reinterpret_cast<IMAGE_FILE_HEADER*>(buf.data() + nt_off + sizeof(DWORD));
    auto* new_sec_hdr = reinterpret_cast<IMAGE_SECTION_HEADER*>(
        buf.data() + secs_off + num_secs * sizeof(IMAGE_SECTION_HEADER));
    std::memset(new_sec_hdr, 0, sizeof(IMAGE_SECTION_HEADER));
    std::memcpy(new_sec_hdr->Name, ".fredir", 7);
    new_sec_hdr->Misc.VirtualSize = payload_vsize;
    new_sec_hdr->VirtualAddress = new_sec_va;
    new_sec_hdr->SizeOfRawData = payload_raw_size;
    new_sec_hdr->PointerToRawData = new_sec_raw;
    new_sec_hdr->Characteristics =
        IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE;

    fh->NumberOfSections = static_cast<uint16_t>(num_secs + 1);

    uint32_t new_size_of_image = align_up(new_sec_va + payload_vsize, sec_align);
    uint32_t new_import_size = static_cast<uint32_t>(descriptors.size() * sizeof(IMAGE_IMPORT_DESCRIPTOR));

    if (is64) {
        auto* opt = reinterpret_cast<IMAGE_OPTIONAL_HEADER64*>(buf.data() + opt_off);
        opt->SizeOfImage = new_size_of_image;
        opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = new_sec_va;
        opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size = new_import_size;
        opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_BOUND_IMPORT].VirtualAddress = 0;
        opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_BOUND_IMPORT].Size = 0;
        opt->CheckSum = 0;
        opt->CheckSum = compute_pe_checksum(buf, checksum_off);
    } else {
        auto* opt = reinterpret_cast<IMAGE_OPTIONAL_HEADER32*>(buf.data() + opt_off);
        opt->SizeOfImage = new_size_of_image;
        opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = new_sec_va;
        opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size = new_import_size;
        opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_BOUND_IMPORT].VirtualAddress = 0;
        opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_BOUND_IMPORT].Size = 0;
        opt->CheckSum = 0;
        opt->CheckSum = compute_pe_checksum(buf, checksum_off);
    }

    if (!write_file_bytes(exe_path, buf.data(), buf.size())) {
        res.message = "Failed to write patched PE executable back to disk.";
        return res;
    }

    // Step 4: Copy matching runtime DLL next to the patched EXE so loader resolves it directly
    if (opts.copy_runtime_beside_exe && !opts.runtime_dir.empty()) {
        std::wstring dll_w = utf8_to_wide(dll_name);
        std::wstring src_dll = opts.runtime_dir + L"\\" + dll_w;
        std::wstring dst_dll = get_directory_w(exe_path) + L"\\" + dll_w;
        if (file_exists_w(src_dll) && to_lower_w(src_dll) != to_lower_w(dst_dll)) {
            CopyFileW(src_dll.c_str(), dst_dll.c_str(), FALSE);
        }
    }

    res.ok = true;
    res.message = "Successfully patched PE import table (.fredir -> " + dll_name + "#1)" +
                  (opts.inject_manifest ? " and updated manifest." : ".");
    return res;
}

PatchResult unpatch_executable(const std::wstring& exe_path) {
    PatchResult res;
    std::wstring bak_path = exe_path + L".bak";
    if (!file_exists_w(bak_path)) {
        res.message = "Backup file (.bak) not found; cannot automatically unpatch.";
        return res;
    }
    if (!CopyFileW(bak_path.c_str(), exe_path.c_str(), FALSE)) {
        res.message = "Failed to restore backup file (is the target app currently running?).";
        return res;
    }
    DeleteFileW(bak_path.c_str());
    res.ok = true;
    res.message = "Successfully restored original executable from backup.";
    return res;
}

} // namespace fr
