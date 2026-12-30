#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#ifdef _WIN32
#include "fastredirect/common.h"
#endif

namespace fr {

// CPU ISA Redirect mode for running AVX/AVX2/FMA/BMI/F16C/SSE4 binaries on older SSE CPUs.
enum class CpuIsaRedirectMode {
    Off = 0,          // Disabled
    Auto,             // Automatically arm VEH redirect when host CPU lacks AVX/AVX2/FMA/BMI
    Emulate,          // Always arm VEH #UD instruction redirect + XGETBV emulation
    EmulateAndSpoof   // Emulate + hook IsProcessorFeaturePresent/GetEnabledXStateFeatures to report AVX/AVX2
};

const char* to_string(CpuIsaRedirectMode m);
CpuIsaRedirectMode parse_cpu_isa_redirect(const std::string& s);

// Host CPU hardware ISA capabilities probed via CPUID + guarded XGETBV
struct CpuIsaCapabilities {
    bool sse = false;
    bool sse2 = false;
    bool sse3 = false;
    bool ssse3 = false;
    bool sse4_1 = false;
    bool sse4_2 = false;
    bool popcnt = false;
    bool aes = false;
    bool pclmulqdq = false;
    bool osxsave = false;
    bool avx = false;
    bool f16c = false;
    bool fma = false;
    bool movbe = false;
    bool avx2 = false;
    bool bmi1 = false;
    bool bmi2 = false;
    bool lzcnt = false;
    bool avx512f = false;

    std::string vendor;
    std::string brand;

    bool needs_avx_redirect() const {
        return !avx || !avx2 || !fma || !bmi1 || !bmi2 || !f16c;
    }

    std::string summary() const;
};

// Static binary ISA detection result (from scanning PE executable sections)
struct BinaryIsaInfo {
    bool uses_avx = false;
    bool uses_avx2 = false;
    bool uses_fma = false;
    bool uses_bmi = false;
    bool uses_f16c = false;
    bool uses_sse4 = false;
    uint32_t vex_instruction_count = 0;
    uint32_t vex256_instruction_count = 0;
    uint32_t fma_instruction_count = 0;
    uint32_t bmi_instruction_count = 0;

    bool requires_newer_than_sse2() const {
        return uses_avx || uses_avx2 || uses_fma || uses_bmi || uses_f16c || uses_sse4;
    }

    std::string summary() const;
};

// 256-bit YMM register representation (compatible with both x86 [0..7] and x64 [0..15])
union alignas(32) YmmReg {
    uint8_t  u8[32];
    int8_t   i8[32];
    uint16_t u16[16];
    int16_t  i16[16];
    uint32_t u32[8];
    int32_t  i32[8];
    uint64_t u64[4];
    int64_t  i64[4];
    float    f32[8];
    double   f64[4];
};

// Portable CPU execution state snapshot for the instruction decoder & emulator.
// Mirrors Windows CONTEXT (x64 or x86) + thread-local upper 128-bit YMM lanes.
struct CpuExecState {
    // Standard x86/x64 GPR order:
    // 0:RAX, 1:RCX, 2:RDX, 3:RBX, 4:RSP, 5:RBP, 6:RSI, 7:RDI, 8..15:R8..R15
    uint64_t gpr[16] = {};
    uint64_t rip = 0;
    uint32_t eflags = 0;
    uint32_t mxcsr = 0x1F80;
    uint64_t fs_base = 0;
    uint64_t gs_base = 0;
    bool is_64bit = true;
    YmmReg ymm[16] = {};
};

enum class EmulateStatus {
    Ok = 0,
    Unsupported,
    MemoryFault,
    InvalidEncoding
};

enum class EmulateCategory : uint32_t {
    Unknown = 0,
    AvxFp,
    Avx2Int,
    Fma3,
    Bmi,
    F16c,
    Sse4,
    System
};

struct EmulateResult {
    EmulateStatus status = EmulateStatus::Unsupported;
    EmulateCategory category = EmulateCategory::Unknown;
    uint8_t length = 0;
    const char* mnemonic = "";
};

struct CpuIsaStats {
    uint64_t total_emulated = 0;
    uint64_t avx_fp = 0;
    uint64_t avx2_int = 0;
    uint64_t fma3 = 0;
    uint64_t bmi = 0;
    uint64_t f16c = 0;
    uint64_t sse4 = 0;
    uint64_t system = 0;
    uint64_t unsupported = 0;
};

// Probe host CPU hardware features safely (works on SSE-only XP CPUs through modern AVX-512 CPUs)
CpuIsaCapabilities detect_host_cpu_isa();

// Scan raw x86 or x64 machine code buffer (e.g. PE .text section) for AVX/AVX2/FMA/BMI/F16C/SSE4 usage
BinaryIsaInfo scan_code_isa(const uint8_t* code, size_t size, bool is_64bit);

// Standalone x86/x64 AVX/AVX2/FMA3/BMI1/BMI2/F16C/POPCNT/LZCNT/SSE4/XGETBV instruction emulator
class AvxEmulator {
public:
    // Decode and emulate a single instruction at state.rip (up to 15 bytes).
    // On EmulateStatus::Ok, advances state.rip by result.length and updates registers/memory.
    static EmulateResult emulate_at(CpuExecState& state, const uint8_t* code, size_t max_bytes = 15);

    // Convenience helper when state.rip points directly into readable process memory
    static EmulateResult emulate_live(CpuExecState& state);

    // Run built-in comprehensive self-test covering AVX, AVX2, FMA3, BMI1/2, F16C, SSE4, XGETBV
    static bool run_self_test(std::string* report_out = nullptr);
};

#ifdef _WIN32
// Runtime Windows VEH + API Hook controller installed by fr_runtime32.dll / fr_runtime64.dll
class CpuIsaRedirect {
public:
    static CpuIsaRedirect& instance();

    // Installs VEH #UD translator and optional IsProcessorFeaturePresent / GetEnabledXStateFeatures hooks.
    // Returns true if redirect is active.
    bool install(CpuIsaRedirectMode mode);
    void uninstall();

    bool is_active() const { return active_; }
    bool is_spoofing() const { return spoofing_; }
    CpuIsaRedirectMode mode() const { return mode_; }
    CpuIsaCapabilities host_caps() const { return host_caps_; }
    CpuIsaStats stats() const;

private:
    CpuIsaRedirect() = default;

    bool active_ = false;
    bool spoofing_ = false;
    CpuIsaRedirectMode mode_ = CpuIsaRedirectMode::Off;
    CpuIsaCapabilities host_caps_{};
    PVOID veh_handle_ = nullptr;
};
#endif

} // namespace fr
