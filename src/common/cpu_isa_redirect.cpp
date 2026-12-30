// FastRedirect CPU ISA Redirect Engine
// Emulates AVX / AVX2 / FMA3 / BMI1 / BMI2 / F16C / POPCNT / LZCNT / MOVBE / SSE4.1 / SSE4.2 / XGETBV
// instructions in software/SSE via Windows Vectored Exception Handling (#UD -> EXCEPTION_CONTINUE_EXECUTION)
// so binaries compiled for newer CPUs run cleanly on older SSE-only x86/x64 processors.
// Zero Vista+ static imports (XP SP3 through Windows 11 compatible).

#include "fastredirect/cpu_isa_redirect.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <sstream>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace fr {

// ============================================================================
// Mode parsing & string conversion
// ============================================================================

const char* to_string(CpuIsaRedirectMode m) {
    switch (m) {
        case CpuIsaRedirectMode::Off: return "off";
        case CpuIsaRedirectMode::Auto: return "auto";
        case CpuIsaRedirectMode::Emulate: return "emulate";
        case CpuIsaRedirectMode::EmulateAndSpoof: return "spoof";
    }
    return "auto";
}

CpuIsaRedirectMode parse_cpu_isa_redirect(const std::string& s) {
    std::string v;
    v.reserve(s.size());
    for (char c : s) {
        if (c >= 'A' && c <= 'Z') v.push_back(static_cast<char>(c - 'A' + 'a'));
        else v.push_back(c);
    }
    if (v == "off" || v == "0" || v == "false" || v == "disabled" || v == "none")
        return CpuIsaRedirectMode::Off;
    if (v == "emulate" || v == "on" || v == "1" || v == "true" || v == "force")
        return CpuIsaRedirectMode::Emulate;
    if (v == "spoof" || v == "emulate_spoof" || v == "full" || v == "avx2")
        return CpuIsaRedirectMode::EmulateAndSpoof;
    return CpuIsaRedirectMode::Auto;
}

// ============================================================================
// Host CPUID / XGETBV Probing
// ============================================================================

namespace {

inline void cpuid_ex(uint32_t leaf, uint32_t subleaf, uint32_t regs[4]) {
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
    int out[4] = {};
    __cpuidex(out, static_cast<int>(leaf), static_cast<int>(subleaf));
    regs[0] = static_cast<uint32_t>(out[0]);
    regs[1] = static_cast<uint32_t>(out[1]);
    regs[2] = static_cast<uint32_t>(out[2]);
    regs[3] = static_cast<uint32_t>(out[3]);
#elif defined(__i386__) || defined(__x86_64__)
    uint32_t a = 0, b = 0, c = 0, d = 0;
#if defined(__i386__) && defined(__PIC__)
    __asm__ __volatile__(
        "xchgl %%ebx, %1\n\t"
        "cpuid\n\t"
        "xchgl %%ebx, %1\n\t"
        : "=a"(a), "=&r"(b), "=c"(c), "=d"(d)
        : "0"(leaf), "2"(subleaf));
#else
    __asm__ __volatile__(
        "cpuid"
        : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
        : "0"(leaf), "2"(subleaf));
#endif
    regs[0] = a; regs[1] = b; regs[2] = c; regs[3] = d;
#else
    (void)leaf; (void)subleaf;
    regs[0] = regs[1] = regs[2] = regs[3] = 0;
#endif
}

inline uint64_t read_xcr0_safe() {
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
    return _xgetbv(0);
#elif defined(__i386__) || defined(__x86_64__)
    uint32_t eax = 0, edx = 0;
    // Raw opcode bytes for xgetbv (0F 01 D0) so builds with -mno-xsave still assemble cleanly
    __asm__ __volatile__(".byte 0x0f, 0x01, 0xd0" : "=a"(eax), "=d"(edx) : "c"(0));
    return (static_cast<uint64_t>(edx) << 32) | eax;
#else
    return 0;
#endif
}

} // namespace

CpuIsaCapabilities detect_host_cpu_isa() {
    CpuIsaCapabilities cap;
    uint32_t r[4] = {};

    cpuid_ex(0, 0, r);
    uint32_t max_basic = r[0];
    char vendor_buf[13] = {};
    std::memcpy(vendor_buf + 0, &r[1], 4);
    std::memcpy(vendor_buf + 4, &r[3], 4);
    std::memcpy(vendor_buf + 8, &r[2], 4);
    cap.vendor = vendor_buf;

    uint64_t xcr0 = 0;
    if (max_basic >= 1) {
        cpuid_ex(1, 0, r);
        uint32_t ecx = r[2];
        uint32_t edx = r[3];
        cap.sse       = (edx & (1u << 25)) != 0;
        cap.sse2      = (edx & (1u << 26)) != 0;
        cap.sse3      = (ecx & (1u << 0))  != 0;
        cap.pclmulqdq = (ecx & (1u << 1))  != 0;
        cap.ssse3     = (ecx & (1u << 9))  != 0;
        cap.fma       = (ecx & (1u << 12)) != 0;
        cap.sse4_1    = (ecx & (1u << 19)) != 0;
        cap.sse4_2    = (ecx & (1u << 20)) != 0;
        cap.movbe     = (ecx & (1u << 22)) != 0;
        cap.popcnt    = (ecx & (1u << 23)) != 0;
        cap.aes       = (ecx & (1u << 25)) != 0;
        cap.osxsave   = (ecx & (1u << 27)) != 0;
        bool hw_avx   = (ecx & (1u << 28)) != 0;
        bool hw_f16c  = (ecx & (1u << 29)) != 0;

        if (cap.osxsave) {
            xcr0 = read_xcr0_safe();
        }
        bool os_avx = cap.osxsave && ((xcr0 & 0x06u) == 0x06u);
        cap.avx  = hw_avx && os_avx;
        cap.f16c = hw_f16c && os_avx;
        cap.fma  = cap.fma && os_avx;
    }

    if (max_basic >= 7) {
        cpuid_ex(7, 0, r);
        uint32_t ebx = r[1];
        bool os_avx = cap.osxsave && ((xcr0 & 0x06u) == 0x06u);
        bool os_avx512 = cap.osxsave && ((xcr0 & 0xE6u) == 0xE6u);
        cap.bmi1    = (ebx & (1u << 3))  != 0;
        cap.avx2    = ((ebx & (1u << 5)) != 0) && os_avx;
        cap.bmi2    = (ebx & (1u << 8))  != 0;
        cap.avx512f = ((ebx & (1u << 16)) != 0) && os_avx512;
    }

    cpuid_ex(0x80000000u, 0, r);
    uint32_t max_ext = r[0];
    if (max_ext >= 0x80000001u) {
        cpuid_ex(0x80000001u, 0, r);
        cap.lzcnt = (r[2] & (1u << 5)) != 0;
    }
    if (max_ext >= 0x80000004u) {
        char brand_buf[49] = {};
        for (uint32_t i = 0; i < 3; ++i) {
            cpuid_ex(0x80000002u + i, 0, r);
            std::memcpy(brand_buf + i * 16, r, 16);
        }
        std::string b(brand_buf);
        size_t first = b.find_first_not_of(" \t");
        if (first != std::string::npos) b = b.substr(first);
        while (!b.empty() && (b.back() == ' ' || b.back() == '\t')) b.pop_back();
        cap.brand = b;
    }

    return cap;
}

std::string CpuIsaCapabilities::summary() const {
    std::string out;
    auto add = [&](const char* name) {
        if (!out.empty()) out += " ";
        out += name;
    };
    if (sse) add("SSE");
    if (sse2) add("SSE2");
    if (sse3) add("SSE3");
    if (ssse3) add("SSSE3");
    if (sse4_1) add("SSE4.1");
    if (sse4_2) add("SSE4.2");
    if (popcnt) add("POPCNT");
    if (avx) add("AVX");
    if (f16c) add("F16C");
    if (fma) add("FMA3");
    if (avx2) add("AVX2");
    if (bmi1) add("BMI1");
    if (bmi2) add("BMI2");
    if (avx512f) add("AVX-512F");
    if (out.empty()) out = "Baseline x86";
    return out;
}

std::string BinaryIsaInfo::summary() const {
    std::string out;
    auto add = [&](const char* name) {
        if (!out.empty()) out += ", ";
        out += name;
    };
    if (uses_avx2) add("AVX2");
    else if (uses_avx) add("AVX");
    if (uses_fma) add("FMA3");
    if (uses_bmi) add("BMI1/2");
    if (uses_f16c) add("F16C");
    if (uses_sse4 && !uses_avx && !uses_avx2) add("SSE4");
    if (out.empty()) out = "Baseline SSE2";
    return out;
}

// ============================================================================
// Low-level Instruction Decoding & Emulation Helpers
// ============================================================================

namespace {

static constexpr uint32_t FLAG_CF = 0x0001u;
static constexpr uint32_t FLAG_PF = 0x0004u;
static constexpr uint32_t FLAG_ZF = 0x0040u;
static constexpr uint32_t FLAG_SF = 0x0080u;
static constexpr uint32_t FLAG_OF = 0x0800u;

inline uint8_t reg_mask_limit(const CpuExecState& s) {
    return s.is_64bit ? 0x0Fu : 0x07u;
}

inline uint64_t read_gpr(const CpuExecState& s, uint8_t idx, bool is64) {
    uint64_t v = s.gpr[idx & reg_mask_limit(s)];
    return (is64 && s.is_64bit) ? v : static_cast<uint32_t>(v);
}

inline void write_gpr(CpuExecState& s, uint8_t idx, uint64_t val, bool is64) {
    uint8_t r = idx & reg_mask_limit(s);
    // In x86-64, writing a 32-bit GPR zero-extends to 64 bits
    s.gpr[r] = (is64 && s.is_64bit) ? val : static_cast<uint32_t>(val);
}

inline void zero_ymm_hi(YmmReg& r) {
    r.u64[2] = 0;
    r.u64[3] = 0;
}

inline uint8_t sat_u8(int32_t v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return static_cast<uint8_t>(v);
}

inline int8_t sat_i8(int32_t v) {
    if (v < -128) return -128;
    if (v > 127) return 127;
    return static_cast<int8_t>(v);
}

inline uint16_t sat_u16(int32_t v) {
    if (v < 0) return 0;
    if (v > 65535) return 65535;
    return static_cast<uint16_t>(v);
}

inline int16_t sat_i16(int32_t v) {
    if (v < -32768) return -32768;
    if (v > 32767) return 32767;
    return static_cast<int16_t>(v);
}

inline bool calc_parity_even(uint8_t v) {
    v ^= static_cast<uint8_t>(v >> 4);
    v ^= static_cast<uint8_t>(v >> 2);
    v ^= static_cast<uint8_t>(v >> 1);
    return (v & 1u) == 0;
}

// IEEE 754 binary16 (FP16) -> binary32 (FP32)
inline float fp16_to_fp32(uint16_t h) {
    uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp  = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            // Subnormal -> normalize
            exp = 1;
            while ((mant & 0x0400u) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            bits = sign | ((exp + 112u) << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
        if (mant != 0) bits |= 0x00400000u; // Quiet NaN
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, 4);
    return out;
}

// IEEE 754 binary32 (FP32) -> binary16 (FP16)
inline uint16_t fp32_to_fp16(float f, uint8_t round_ctrl) {
    uint32_t bits = 0;
    std::memcpy(&bits, &f, 4);
    uint16_t sign = static_cast<uint16_t>((bits >> 16) & 0x8000u);
    int32_t exp   = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127;
    uint32_t mant = bits & 0x007FFFFFu;

    if (exp == 128) {
        // Inf or NaN
        if (mant == 0) return static_cast<uint16_t>(sign | 0x7C00u);
        uint16_t q = static_cast<uint16_t>((mant >> 13) | 0x0200u);
        return static_cast<uint16_t>(sign | 0x7C00u | (q & 0x03FFu));
    }

    int rc = round_ctrl & 0x03;
    if (exp > 15) {
        // Overflow -> Inf (or max finite for truncate/directed toward 0)
        if (rc == 3 || (rc == 1 && !sign) || (rc == 2 && sign))
            return static_cast<uint16_t>(sign | 0x7BFFu);
        return static_cast<uint16_t>(sign | 0x7C00u);
    }
    if (exp < -24) {
        // Underflow to zero
        if ((rc == 2 && !sign && (mant || exp > -127)) || (rc == 1 && sign && (mant || exp > -127)))
            return static_cast<uint16_t>(sign | 0x0001u);
        return sign;
    }

    uint32_t full_mant = mant | 0x00800000u;
    int shift = 13;
    uint32_t out_exp = 0;
    if (exp < -14) {
        shift += (-14 - exp);
        out_exp = 0;
    } else {
        out_exp = static_cast<uint32_t>(exp + 15);
    }

    uint32_t res_mant = full_mant >> shift;
    uint32_t rem_mask = (1u << shift) - 1u;
    uint32_t rem = full_mant & rem_mask;
    uint32_t half = 1u << (shift - 1);

    bool inc = false;
    if (rc == 0) { // Nearest even
        inc = (rem > half) || (rem == half && (res_mant & 1u) != 0);
    } else if (rc == 1) { // Down (-inf)
        inc = (sign != 0) && (rem != 0);
    } else if (rc == 2) { // Up (+inf)
        inc = (sign == 0) && (rem != 0);
    } // rc == 3: truncate

    if (inc) {
        ++res_mant;
        if (out_exp == 0) {
            if (res_mant == 0x0400u) { out_exp = 1; res_mant = 0; }
        } else if (res_mant == 0x0800u) {
            res_mant = 0;
            ++out_exp;
            if (out_exp >= 31) return static_cast<uint16_t>(sign | 0x7C00u);
        }
    }
    return static_cast<uint16_t>(sign | (out_exp << 10) | (res_mant & 0x03FFu));
}

template <typename T>
inline T apply_round_fp(T v, uint8_t imm8, uint32_t mxcsr) {
    if (std::isnan(v) || std::isinf(v)) return v;
    int rc = (imm8 & 4) ? static_cast<int>((mxcsr >> 13) & 3u) : static_cast<int>(imm8 & 3u);
    switch (rc) {
        case 0: return std::nearbyint(v);
        case 1: return std::floor(v);
        case 2: return std::ceil(v);
        case 3: return std::trunc(v);
    }
    return v;
}

template <typename T>
inline bool eval_vcmp_pred(T a, T b, uint8_t imm8) {
    bool unord = std::isnan(a) || std::isnan(b);
    uint8_t p = imm8 & 0x1Fu;
    switch (p & 0x0Fu) {
        case 0x00: return !unord && (a == b);            // EQ_OQ / EQ_OS
        case 0x01: return !unord && (a < b);             // LT_OS / LT_OQ
        case 0x02: return !unord && (a <= b);            // LE_OS / LE_OQ
        case 0x03: return unord;                         // UNORD_Q / UNORD_S
        case 0x04: return unord || (a != b);             // NEQ_UQ / NEQ_US
        case 0x05: return unord || !(a < b);             // NLT_US / NLT_UQ
        case 0x06: return unord || !(a <= b);            // NLE_US / NLE_UQ
        case 0x07: return !unord;                        // ORD_Q / ORD_S
        case 0x08: return unord || (a == b);             // EQ_UQ / EQ_US
        case 0x09: return unord || !(a >= b);            // NGE_US / NGE_UQ
        case 0x0A: return unord || !(a > b);             // NGT_US / NGT_UQ
        case 0x0B: return false;                         // FALSE_OQ / FALSE_OS
        case 0x0C: return !unord && (a != b);            // NEQ_OQ / NEQ_OS
        case 0x0D: return !unord && (a >= b);            // GE_OS / GE_OQ
        case 0x0E: return !unord && (a > b);             // GT_OS / GT_OQ
        case 0x0F: return true;                          // TRUE_UQ / TRUE_US
    }
    return false;
}

// Castagnoli CRC32C step (used by SSE4.2 CRC32 instruction)
inline uint32_t crc32c_u8(uint32_t crc, uint8_t data) {
    crc ^= data;
    for (int i = 0; i < 8; ++i) {
        crc = (crc >> 1) ^ ((crc & 1u) ? 0x82F63B78u : 0u);
    }
    return crc;
}

inline uint32_t crc32c_bytes(uint32_t crc, uint64_t val, int nbytes) {
    for (int i = 0; i < nbytes; ++i) {
        crc = crc32c_u8(crc, static_cast<uint8_t>((val >> (i * 8)) & 0xFFu));
    }
    return crc;
}

inline uint64_t bswap64(uint64_t v) {
    return ((v & 0x00000000000000FFull) << 56) |
           ((v & 0x000000000000FF00ull) << 40) |
           ((v & 0x0000000000FF0000ull) << 24) |
           ((v & 0x00000000FF000000ull) << 8)  |
           ((v & 0x000000FF00000000ull) >> 8)  |
           ((v & 0x0000FF0000000000ull) >> 24) |
           ((v & 0x00FF000000000000ull) >> 40) |
           ((v & 0xFF00000000000000ull) >> 56);
}

inline uint32_t bswap32(uint32_t v) {
    return ((v & 0x000000FFu) << 24) |
           ((v & 0x0000FF00u) << 8)  |
           ((v & 0x00FF0000u) >> 8)  |
           ((v & 0xFF000000u) >> 24);
}

inline uint16_t bswap16(uint16_t v) {
    return static_cast<uint16_t>((v << 8) | (v >> 8));
}

// Memory operand descriptor decoded from ModRM + optional SIB + displacement
struct DecodedModRM {
    bool valid = false;
    bool is_mem = false;
    bool is_rip_rel = false;
    uint8_t mod = 0;
    uint8_t reg = 0; // Includes R bit
    uint8_t rm = 0;  // Includes B bit (register index when !is_mem)
    int32_t rip_disp = 0;
    uint64_t addr = 0; // Effective address (for !is_rip_rel; RIP-rel finalized once total len known)
    // VSIB fields (for AVX2 gather instructions)
    bool has_sib = false;
    uint8_t vsib_scale = 1;
    uint8_t vsib_index_reg = 0;
    uint64_t vsib_base = 0;
    size_t next_off = 0;
};

DecodedModRM decode_modrm(const CpuExecState& state,
                          const uint8_t* code, size_t max_bytes, size_t off,
                          uint8_t R, uint8_t X, uint8_t B,
                          uint8_t seg_override, bool addr_override) {
    DecodedModRM m;
    if (off >= max_bytes) return m;
    uint8_t modrm = code[off++];
    m.mod = (modrm >> 6) & 3u;
    uint8_t reg_low = (modrm >> 3) & 7u;
    uint8_t rm_low  = modrm & 7u;
    m.reg = static_cast<uint8_t>(reg_low | (state.is_64bit ? (R << 3) : 0));

    if (m.mod == 3) {
        m.is_mem = false;
        m.rm = static_cast<uint8_t>(rm_low | (state.is_64bit ? (B << 3) : 0));
        m.next_off = off;
        m.valid = true;
        return m;
    }

    m.is_mem = true;
    uint64_t ea = 0;
    bool use_32_addr = !state.is_64bit || addr_override;

    if (rm_low == 4) {
        // SIB byte present
        if (off >= max_bytes) return m;
        uint8_t sib = code[off++];
        m.has_sib = true;
        uint8_t scale_bits = (sib >> 6) & 3u;
        uint8_t idx_low = (sib >> 3) & 7u;
        uint8_t base_low = sib & 7u;
        uint8_t scale = static_cast<uint8_t>(1u << scale_bits);
        uint8_t idx_reg = static_cast<uint8_t>(idx_low | (state.is_64bit ? (X << 3) : 0));
        uint8_t base_reg = static_cast<uint8_t>(base_low | (state.is_64bit ? (B << 3) : 0));

        m.vsib_scale = scale;
        m.vsib_index_reg = idx_reg;

        uint64_t base_val = 0;
        if (m.mod == 0 && base_low == 5) {
            if (off + 4 > max_bytes) return m;
            int32_t d32 = 0;
            std::memcpy(&d32, code + off, 4);
            off += 4;
            base_val = static_cast<uint64_t>(static_cast<int64_t>(d32));
        } else {
            base_val = read_gpr(state, base_reg, !use_32_addr);
        }

        uint64_t idx_val = 0;
        if (idx_reg != 4) {
            idx_val = read_gpr(state, idx_reg, !use_32_addr) * scale;
        }

        int64_t disp = 0;
        if (m.mod == 1) {
            if (off + 1 > max_bytes) return m;
            disp = static_cast<int8_t>(code[off++]);
        } else if (m.mod == 2) {
            if (off + 4 > max_bytes) return m;
            int32_t d32 = 0;
            std::memcpy(&d32, code + off, 4);
            off += 4;
            disp = d32;
        }

        m.vsib_base = base_val + static_cast<uint64_t>(disp);
        ea = m.vsib_base + idx_val;
    } else if (m.mod == 0 && rm_low == 5) {
        if (off + 4 > max_bytes) return m;
        int32_t d32 = 0;
        std::memcpy(&d32, code + off, 4);
        off += 4;
        if (state.is_64bit) {
            m.is_rip_rel = true;
            m.rip_disp = d32;
            ea = 0; // Finalized once full instruction length is known
        } else {
            ea = static_cast<uint32_t>(d32);
        }
    } else {
        uint8_t base_reg = static_cast<uint8_t>(rm_low | (state.is_64bit ? (B << 3) : 0));
        uint64_t base_val = read_gpr(state, base_reg, !use_32_addr);
        int64_t disp = 0;
        if (m.mod == 1) {
            if (off + 1 > max_bytes) return m;
            disp = static_cast<int8_t>(code[off++]);
        } else if (m.mod == 2) {
            if (off + 4 > max_bytes) return m;
            int32_t d32 = 0;
            std::memcpy(&d32, code + off, 4);
            off += 4;
            disp = d32;
        }
        ea = base_val + static_cast<uint64_t>(disp);
    }

    if (use_32_addr && !m.is_rip_rel) {
        ea = static_cast<uint32_t>(ea);
        m.vsib_base = static_cast<uint32_t>(m.vsib_base);
    }

    // Apply FS/GS segment base override if present
    if (seg_override == 0x64) {
        ea += state.fs_base;
        m.vsib_base += state.fs_base;
    } else if (seg_override == 0x65) {
        ea += state.gs_base;
        m.vsib_base += state.gs_base;
    }

    m.addr = ea;
    m.next_off = off;
    m.valid = true;
    return m;
}

inline uint64_t finalize_addr(const CpuExecState& state, const DecodedModRM& m, size_t instr_len, uint8_t seg_override) {
    if (!m.is_rip_rel) return m.addr;
    uint64_t ea = state.rip + instr_len + static_cast<uint64_t>(static_cast<int64_t>(m.rip_disp));
    if (seg_override == 0x64) ea += state.fs_base;
    else if (seg_override == 0x65) ea += state.gs_base;
    return ea;
}

inline bool mem_read(uint64_t addr, void* dst, size_t len) {
    if (addr == 0) return false;
    std::memcpy(dst, reinterpret_cast<const void*>(static_cast<uintptr_t>(addr)), len);
    return true;
}

inline bool mem_write(uint64_t addr, const void* src, size_t len) {
    if (addr == 0) return false;
    std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(addr)), src, len);
    return true;
}

inline bool read_vec_rm(const CpuExecState& state, const DecodedModRM& m, size_t instr_len,
                        uint8_t seg_override, size_t bytes, YmmReg& out) {
    std::memset(&out, 0, sizeof(out));
    if (!m.is_mem) {
        out = state.ymm[m.rm & reg_mask_limit(state)];
        if (bytes < 32) {
            std::memset(out.u8 + bytes, 0, 32 - bytes);
        }
        return true;
    }
    uint64_t ea = finalize_addr(state, m, instr_len, seg_override);
    return mem_read(ea, out.u8, bytes);
}

inline bool write_vec_rm(CpuExecState& state, const DecodedModRM& m, size_t instr_len,
                         uint8_t seg_override, size_t bytes, const YmmReg& val, bool zero_upper) {
    if (!m.is_mem) {
        YmmReg& dst = state.ymm[m.rm & reg_mask_limit(state)];
        std::memcpy(dst.u8, val.u8, bytes);
        if (zero_upper && bytes <= 16) zero_ymm_hi(dst);
        return true;
    }
    uint64_t ea = finalize_addr(state, m, instr_len, seg_override);
    return mem_write(ea, val.u8, bytes);
}

inline bool read_gpr_rm(const CpuExecState& state, const DecodedModRM& m, size_t instr_len,
                        uint8_t seg_override, size_t bytes, uint64_t& out) {
    out = 0;
    if (!m.is_mem) {
        uint64_t v = read_gpr(state, m.rm, bytes == 8);
        if (bytes == 1) out = v & 0xFFu;
        else if (bytes == 2) out = v & 0xFFFFu;
        else if (bytes == 4) out = v & 0xFFFFFFFFu;
        else out = v;
        return true;
    }
    uint64_t ea = finalize_addr(state, m, instr_len, seg_override);
    return mem_read(ea, &out, bytes);
}

inline bool write_gpr_rm(CpuExecState& state, const DecodedModRM& m, size_t instr_len,
                         uint8_t seg_override, size_t bytes, uint64_t val) {
    if (!m.is_mem) {
        uint8_t r = m.rm & reg_mask_limit(state);
        if (bytes == 1) state.gpr[r] = (state.gpr[r] & ~0xFFull) | (val & 0xFFu);
        else if (bytes == 2) state.gpr[r] = (state.gpr[r] & ~0xFFFFull) | (val & 0xFFFFu);
        else write_gpr(state, r, val, bytes == 8);
        return true;
    }
    uint64_t ea = finalize_addr(state, m, instr_len, seg_override);
    return mem_write(ea, &val, bytes);
}

// ============================================================================
// VEX Decoded Prefix
// ============================================================================

struct VexPrefix {
    uint8_t R = 0;
    uint8_t X = 0;
    uint8_t B = 0;
    uint8_t mmmmm = 0; // 1=0F, 2=0F38, 3=0F3A
    uint8_t W = 0;
    uint8_t vvvv = 0;
    uint8_t L = 0;     // 0=128-bit, 1=256-bit
    uint8_t pp = 0;    // 0=none, 1=66, 2=F3, 3=F2
};

inline EmulateResult ok_res(CpuExecState& s, size_t len, EmulateCategory cat, const char* mnem) {
    s.rip += len;
    EmulateResult r;
    r.status = EmulateStatus::Ok;
    r.category = cat;
    r.length = static_cast<uint8_t>(len);
    r.mnemonic = mnem;
    return r;
}

inline EmulateResult fault_res() {
    EmulateResult r;
    r.status = EmulateStatus::MemoryFault;
    return r;
}

// ============================================================================
// VEX Map 1 (0F) Execution
// ============================================================================

EmulateResult exec_vex_0f(CpuExecState& state, const VexPrefix& v, uint8_t op,
                          const uint8_t* code, size_t max_bytes, size_t off,
                          uint8_t seg_override, bool addr_override) {
    const size_t vbytes = v.L ? 32 : 16;
    const int lanes32 = v.L ? 8 : 4;
    const int lanes64 = v.L ? 4 : 2;
    const int lanes16 = v.L ? 16 : 8;
    const int lanes8  = v.L ? 32 : 16;
    const int half128 = v.L ? 2 : 1;

    // Zero-ModRM instructions: VZEROUPPER / VZEROALL
    if (op == 0x77 && v.pp == 0) {
        int nregs = state.is_64bit ? 16 : 8;
        if (v.L == 0) {
            for (int i = 0; i < nregs; ++i) zero_ymm_hi(state.ymm[i]);
            return ok_res(state, off, EmulateCategory::System, "vzeroupper");
        } else {
            for (int i = 0; i < nregs; ++i) std::memset(&state.ymm[i], 0, sizeof(YmmReg));
            return ok_res(state, off, EmulateCategory::System, "vzeroall");
        }
    }

    DecodedModRM m = decode_modrm(state, code, max_bytes, off, v.R, v.X, v.B, seg_override, addr_override);
    if (!m.valid) return {};
    size_t len = m.next_off;

    // Helper for instructions with trailing imm8
    auto read_imm8 = [&](uint8_t& imm) -> bool {
        if (len >= max_bytes) return false;
        imm = code[len++];
        return true;
    };

    const YmmReg& src1 = state.ymm[v.vvvv & reg_mask_limit(state)];
    YmmReg& dst_reg = state.ymm[m.reg & reg_mask_limit(state)];
    YmmReg src2 = {};
    YmmReg out = {};

    switch (op) {
        // VLDMXCSR / VSTMXCSR (0F AE /2, /3)
        case 0xAE: {
            uint8_t ext = m.reg & 7u;
            if (v.pp == 0 && m.is_mem && ext == 2) {
                uint32_t val = 0;
                if (!mem_read(finalize_addr(state, m, len, seg_override), &val, 4)) return fault_res();
                state.mxcsr = val;
                return ok_res(state, len, EmulateCategory::System, "vldmxcsr");
            }
            if (v.pp == 0 && m.is_mem && ext == 3) {
                if (!mem_write(finalize_addr(state, m, len, seg_override), &state.mxcsr, 4)) return fault_res();
                return ok_res(state, len, EmulateCategory::System, "vstmxcsr");
            }
            return {};
        }

        // VMOVUPS / VMOVUPD / VMOVSS / VMOVSD (load/reg)
        case 0x10: {
            if (v.pp == 0 || v.pp == 1) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, out)) return fault_res();
                dst_reg = out;
                return ok_res(state, len, EmulateCategory::AvxFp, v.pp ? "vmovupd" : "vmovups");
            } else if (v.pp == 2) { // VMOVSS
                if (m.is_mem) {
                    if (!read_vec_rm(state, m, len, seg_override, 4, out)) return fault_res();
                    dst_reg = out;
                } else {
                    out = src1;
                    out.u32[0] = state.ymm[m.rm & reg_mask_limit(state)].u32[0];
                    zero_ymm_hi(out);
                    dst_reg = out;
                }
                return ok_res(state, len, EmulateCategory::AvxFp, "vmovss");
            } else { // VMOVSD
                if (m.is_mem) {
                    if (!read_vec_rm(state, m, len, seg_override, 8, out)) return fault_res();
                    dst_reg = out;
                } else {
                    out = src1;
                    out.u64[0] = state.ymm[m.rm & reg_mask_limit(state)].u64[0];
                    zero_ymm_hi(out);
                    dst_reg = out;
                }
                return ok_res(state, len, EmulateCategory::AvxFp, "vmovsd");
            }
        }

        // VMOVUPS / VMOVUPD / VMOVSS / VMOVSD (store/reg)
        case 0x11: {
            if (v.pp == 0 || v.pp == 1) {
                if (!write_vec_rm(state, m, len, seg_override, vbytes, dst_reg, !v.L)) return fault_res();
                return ok_res(state, len, EmulateCategory::AvxFp, v.pp ? "vmovupd" : "vmovups");
            } else if (v.pp == 2) {
                if (m.is_mem) {
                    if (!write_vec_rm(state, m, len, seg_override, 4, dst_reg, false)) return fault_res();
                } else {
                    out = src1;
                    out.u32[0] = dst_reg.u32[0];
                    zero_ymm_hi(out);
                    state.ymm[m.rm & reg_mask_limit(state)] = out;
                }
                return ok_res(state, len, EmulateCategory::AvxFp, "vmovss");
            } else {
                if (m.is_mem) {
                    if (!write_vec_rm(state, m, len, seg_override, 8, dst_reg, false)) return fault_res();
                } else {
                    out = src1;
                    out.u64[0] = dst_reg.u64[0];
                    zero_ymm_hi(out);
                    state.ymm[m.rm & reg_mask_limit(state)] = out;
                }
                return ok_res(state, len, EmulateCategory::AvxFp, "vmovsd");
            }
        }

        // VMOVLPS/VMOVHLPS (pp=0), VMOVLPD (pp=1), VMOVSLDUP (pp=2), VMOVDDUP (pp=3)
        case 0x12: {
            if (v.pp == 0 || v.pp == 1) {
                out = src1;
                if (m.is_mem) {
                    uint64_t q = 0;
                    if (!mem_read(finalize_addr(state, m, len, seg_override), &q, 8)) return fault_res();
                    out.u64[0] = q;
                } else {
                    out.u64[0] = state.ymm[m.rm & reg_mask_limit(state)].u64[1]; // VMOVHLPS
                }
                zero_ymm_hi(out);
                dst_reg = out;
                return ok_res(state, len, EmulateCategory::AvxFp, "vmovlp");
            } else if (v.pp == 2) { // VMOVSLDUP
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes32; i += 2) { out.u32[i] = src2.u32[i]; out.u32[i + 1] = src2.u32[i]; }
                dst_reg = out;
                return ok_res(state, len, EmulateCategory::AvxFp, "vmovsldup");
            } else { // VMOVDDUP
                size_t rbytes = v.L ? 32 : 8;
                if (!read_vec_rm(state, m, len, seg_override, rbytes, src2)) return fault_res();
                for (int i = 0; i < lanes64; i += 2) { out.u64[i] = src2.u64[i]; out.u64[i + 1] = src2.u64[i]; }
                dst_reg = out;
                return ok_res(state, len, EmulateCategory::AvxFp, "vmovddup");
            }
        }

        // VMOVLPS / VMOVLPD store (m64 <- low 64)
        case 0x13: {
            if ((v.pp == 0 || v.pp == 1) && m.is_mem) {
                if (!mem_write(finalize_addr(state, m, len, seg_override), &dst_reg.u64[0], 8)) return fault_res();
                return ok_res(state, len, EmulateCategory::AvxFp, "vmovlp_st");
            }
            return {};
        }

        // VUNPCKLPS / VUNPCKLPD
        case 0x14: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                if (v.pp == 0) {
                    int b = h * 4;
                    out.u32[b + 0] = src1.u32[b + 0]; out.u32[b + 1] = src2.u32[b + 0];
                    out.u32[b + 2] = src1.u32[b + 1]; out.u32[b + 3] = src2.u32[b + 1];
                } else {
                    int b = h * 2;
                    out.u64[b + 0] = src1.u64[b + 0]; out.u64[b + 1] = src2.u64[b + 0];
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, v.pp ? "vunpcklpd" : "vunpcklps");
        }

        // VUNPCKHPS / VUNPCKHPD
        case 0x15: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                if (v.pp == 0) {
                    int b = h * 4;
                    out.u32[b + 0] = src1.u32[b + 2]; out.u32[b + 1] = src2.u32[b + 2];
                    out.u32[b + 2] = src1.u32[b + 3]; out.u32[b + 3] = src2.u32[b + 3];
                } else {
                    int b = h * 2;
                    out.u64[b + 0] = src1.u64[b + 1]; out.u64[b + 1] = src2.u64[b + 1];
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, v.pp ? "vunpckhpd" : "vunpckhps");
        }

        // VMOVHPS/VMOVLHPS (pp=0), VMOVHPD (pp=1), VMOVSHDUP (pp=2)
        case 0x16: {
            if (v.pp == 0 || v.pp == 1) {
                out = src1;
                if (m.is_mem) {
                    uint64_t q = 0;
                    if (!mem_read(finalize_addr(state, m, len, seg_override), &q, 8)) return fault_res();
                    out.u64[1] = q;
                } else {
                    out.u64[1] = state.ymm[m.rm & reg_mask_limit(state)].u64[0]; // VMOVLHPS
                }
                zero_ymm_hi(out);
                dst_reg = out;
                return ok_res(state, len, EmulateCategory::AvxFp, "vmovhp");
            } else if (v.pp == 2) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes32; i += 2) { out.u32[i] = src2.u32[i + 1]; out.u32[i + 1] = src2.u32[i + 1]; }
                dst_reg = out;
                return ok_res(state, len, EmulateCategory::AvxFp, "vmovshdup");
            }
            return {};
        }

        // VMOVHPS / VMOVHPD store
        case 0x17: {
            if ((v.pp == 0 || v.pp == 1) && m.is_mem) {
                if (!mem_write(finalize_addr(state, m, len, seg_override), &dst_reg.u64[1], 8)) return fault_res();
                return ok_res(state, len, EmulateCategory::AvxFp, "vmovhp_st");
            }
            return {};
        }

        // VMOVAPS / VMOVAPD load
        case 0x28: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, out)) return fault_res();
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, v.pp ? "vmovapd" : "vmovaps");
        }
        // VMOVAPS / VMOVAPD store, VMOVNTPS / VMOVNTPD (0x2B)
        case 0x29:
        case 0x2B: {
            if (!write_vec_rm(state, m, len, seg_override, vbytes, dst_reg, !v.L)) return fault_res();
            return ok_res(state, len, EmulateCategory::AvxFp, "vmovap_st");
        }

        // VCVTSI2SS (pp=2), VCVTSI2SD (pp=3)
        case 0x2A: {
            bool is64 = (v.W != 0 && state.is_64bit);
            uint64_t iv = 0;
            if (!read_gpr_rm(state, m, len, seg_override, is64 ? 8 : 4, iv)) return fault_res();
            int64_t sv = is64 ? static_cast<int64_t>(iv) : static_cast<int64_t>(static_cast<int32_t>(iv));
            out = src1;
            if (v.pp == 2) out.f32[0] = static_cast<float>(sv);
            else if (v.pp == 3) out.f64[0] = static_cast<double>(sv);
            else return {};
            zero_ymm_hi(out);
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, v.pp == 2 ? "vcvtsi2ss" : "vcvtsi2sd");
        }

        // VCVTTSS2SI / VCVTTSD2SI (0x2C), VCVTSS2SI / VCVTSD2SI (0x2D)
        case 0x2C:
        case 0x2D: {
            bool is64 = (v.W != 0 && state.is_64bit);
            bool trunc = (op == 0x2C);
            double dv = 0.0;
            if (v.pp == 2) {
                if (!read_vec_rm(state, m, len, seg_override, 4, src2)) return fault_res();
                dv = static_cast<double>(src2.f32[0]);
            } else if (v.pp == 3) {
                if (!read_vec_rm(state, m, len, seg_override, 8, src2)) return fault_res();
                dv = src2.f64[0];
            } else {
                return {};
            }
            int64_t res = 0;
            if (std::isnan(dv) || std::isinf(dv)) {
                res = is64 ? std::numeric_limits<int64_t>::min() : static_cast<int64_t>(std::numeric_limits<int32_t>::min());
            } else {
                double rv = trunc ? std::trunc(dv) : apply_round_fp(dv, 4, state.mxcsr);
                if (is64) {
                    if (rv >= 9223372036854775808.0 || rv < -9223372036854775808.0)
                        res = std::numeric_limits<int64_t>::min();
                    else
                        res = static_cast<int64_t>(rv);
                } else {
                    if (rv >= 2147483648.0 || rv < -2147483648.0)
                        res = std::numeric_limits<int32_t>::min();
                    else
                        res = static_cast<int32_t>(rv);
                }
            }
            write_gpr(state, m.reg, static_cast<uint64_t>(res), is64);
            return ok_res(state, len, EmulateCategory::AvxFp, trunc ? "vcvtt2si" : "vcvt2si");
        }

        // VUCOMISS/VUCOMISD (0x2E), VCOMISS/VCOMISD (0x2F)
        case 0x2E:
        case 0x2F: {
            bool is_sd = (v.pp == 1);
            if (!read_vec_rm(state, m, len, seg_override, is_sd ? 8 : 4, src2)) return fault_res();
            double a = is_sd ? dst_reg.f64[0] : static_cast<double>(dst_reg.f32[0]);
            double b = is_sd ? src2.f64[0] : static_cast<double>(src2.f32[0]);
            state.eflags &= ~(FLAG_ZF | FLAG_PF | FLAG_CF | FLAG_OF | FLAG_SF | 0x10u);
            if (std::isnan(a) || std::isnan(b)) {
                state.eflags |= (FLAG_ZF | FLAG_PF | FLAG_CF);
            } else if (a == b) {
                state.eflags |= FLAG_ZF;
            } else if (a < b) {
                state.eflags |= FLAG_CF;
            }
            return ok_res(state, len, EmulateCategory::AvxFp, is_sd ? "vucomisd" : "vucomiss");
        }

        // VMOVMSKPS / VMOVMSKPD
        case 0x50: {
            if (m.is_mem) return {};
            const YmmReg& s = state.ymm[m.rm & reg_mask_limit(state)];
            uint32_t mask = 0;
            if (v.pp == 0) {
                for (int i = 0; i < lanes32; ++i)
                    if (s.u32[i] & 0x80000000u) mask |= (1u << i);
            } else {
                for (int i = 0; i < lanes64; ++i)
                    if (s.u64[i] & 0x8000000000000000ull) mask |= (1u << i);
            }
            write_gpr(state, m.reg, mask, false);
            return ok_res(state, len, EmulateCategory::AvxFp, v.pp ? "vmovmskpd" : "vmovmskps");
        }

        // VSQRTPS / VSQRTPD / VSQRTSS / VSQRTSD
        case 0x51: {
            if (v.pp == 0) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes32; ++i) out.f32[i] = std::sqrt(src2.f32[i]);
            } else if (v.pp == 1) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes64; ++i) out.f64[i] = std::sqrt(src2.f64[i]);
            } else if (v.pp == 2) {
                if (!read_vec_rm(state, m, len, seg_override, 4, src2)) return fault_res();
                out = src1; out.f32[0] = std::sqrt(src2.f32[0]); zero_ymm_hi(out);
            } else {
                if (!read_vec_rm(state, m, len, seg_override, 8, src2)) return fault_res();
                out = src1; out.f64[0] = std::sqrt(src2.f64[0]); zero_ymm_hi(out);
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "vsqrt");
        }

        // VRSQRTPS / VRSQRTSS (0x52), VRCPPS / VRCPSS (0x53)
        case 0x52:
        case 0x53: {
            bool is_rsqrt = (op == 0x52);
            if (v.pp == 0) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes32; ++i)
                    out.f32[i] = is_rsqrt ? (1.0f / std::sqrt(src2.f32[i])) : (1.0f / src2.f32[i]);
            } else if (v.pp == 2) {
                if (!read_vec_rm(state, m, len, seg_override, 4, src2)) return fault_res();
                out = src1;
                out.f32[0] = is_rsqrt ? (1.0f / std::sqrt(src2.f32[0])) : (1.0f / src2.f32[0]);
                zero_ymm_hi(out);
            } else return {};
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, is_rsqrt ? "vrsqrt" : "vrcp");
        }

        // VANDPS/PD (0x54), VANDNPS/PD (0x55), VORPS/PD (0x56), VXORPS/PD (0x57)
        case 0x54: case 0x55: case 0x56: case 0x57: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int i = 0; i < lanes64; ++i) {
                if (op == 0x54) out.u64[i] = src1.u64[i] & src2.u64[i];
                else if (op == 0x55) out.u64[i] = (~src1.u64[i]) & src2.u64[i];
                else if (op == 0x56) out.u64[i] = src1.u64[i] | src2.u64[i];
                else out.u64[i] = src1.u64[i] ^ src2.u64[i];
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "vlogicfp");
        }

        // VADD/VMUL/VSUB/VMIN/VDIV/VMAX (PS/PD/SS/SD)
        case 0x58: case 0x59: case 0x5C: case 0x5D: case 0x5E: case 0x5F: {
            auto binf = [op](float a, float b) -> float {
                switch (op) {
                    case 0x58: return a + b;
                    case 0x59: return a * b;
                    case 0x5C: return a - b;
                    case 0x5D: return (a < b) ? a : b;
                    case 0x5E: return a / b;
                    case 0x5F: return (a > b) ? a : b;
                }
                return 0.0f;
            };
            auto bind = [op](double a, double b) -> double {
                switch (op) {
                    case 0x58: return a + b;
                    case 0x59: return a * b;
                    case 0x5C: return a - b;
                    case 0x5D: return (a < b) ? a : b;
                    case 0x5E: return a / b;
                    case 0x5F: return (a > b) ? a : b;
                }
                return 0.0;
            };
            if (v.pp == 0) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes32; ++i) out.f32[i] = binf(src1.f32[i], src2.f32[i]);
            } else if (v.pp == 1) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes64; ++i) out.f64[i] = bind(src1.f64[i], src2.f64[i]);
            } else if (v.pp == 2) {
                if (!read_vec_rm(state, m, len, seg_override, 4, src2)) return fault_res();
                out = src1; out.f32[0] = binf(src1.f32[0], src2.f32[0]); zero_ymm_hi(out);
            } else {
                if (!read_vec_rm(state, m, len, seg_override, 8, src2)) return fault_res();
                out = src1; out.f64[0] = bind(src1.f64[0], src2.f64[0]); zero_ymm_hi(out);
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "varithfp");
        }

        // VCVTPS2PD (pp=0), VCVTPD2PS (pp=1), VCVTSS2SD (pp=2), VCVTSD2SS (pp=3)
        case 0x5A: {
            if (v.pp == 0) {
                size_t rb = v.L ? 16 : 8;
                if (!read_vec_rm(state, m, len, seg_override, rb, src2)) return fault_res();
                for (int i = 0; i < lanes64; ++i) out.f64[i] = static_cast<double>(src2.f32[i]);
            } else if (v.pp == 1) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes64; ++i) out.f32[i] = static_cast<float>(src2.f64[i]);
                zero_ymm_hi(out);
            } else if (v.pp == 2) {
                if (!read_vec_rm(state, m, len, seg_override, 4, src2)) return fault_res();
                out = src1; out.f64[0] = static_cast<double>(src2.f32[0]); zero_ymm_hi(out);
            } else {
                if (!read_vec_rm(state, m, len, seg_override, 8, src2)) return fault_res();
                out = src1; out.f32[0] = static_cast<float>(src2.f64[0]); zero_ymm_hi(out);
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "vcvtfp");
        }

        // VCVTDQ2PS (pp=0), VCVTPS2DQ (pp=1), VCVTTPS2DQ (pp=2)
        case 0x5B: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            if (v.pp == 0) {
                for (int i = 0; i < lanes32; ++i) out.f32[i] = static_cast<float>(src2.i32[i]);
            } else if (v.pp == 1 || v.pp == 2) {
                for (int i = 0; i < lanes32; ++i) {
                    float fv = src2.f32[i];
                    if (std::isnan(fv) || std::isinf(fv)) {
                        out.i32[i] = std::numeric_limits<int32_t>::min();
                    } else {
                        float rv = (v.pp == 2) ? std::trunc(fv) : apply_round_fp(fv, 4, state.mxcsr);
                        if (rv >= 2147483648.0f || rv < -2147483648.0f)
                            out.i32[i] = std::numeric_limits<int32_t>::min();
                        else
                            out.i32[i] = static_cast<int32_t>(rv);
                    }
                }
            } else return {};
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "vcvtdqps");
        }

        // VCVTDQ2PD (pp=2), VCVTTPD2DQ (pp=1), VCVTPD2DQ (pp=3)
        case 0xE6: {
            if (v.pp == 2) {
                size_t rb = v.L ? 16 : 8;
                if (!read_vec_rm(state, m, len, seg_override, rb, src2)) return fault_res();
                for (int i = 0; i < lanes64; ++i) out.f64[i] = static_cast<double>(src2.i32[i]);
            } else if (v.pp == 1 || v.pp == 3) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes64; ++i) {
                    double dv = src2.f64[i];
                    if (std::isnan(dv) || std::isinf(dv)) {
                        out.i32[i] = std::numeric_limits<int32_t>::min();
                    } else {
                        double rv = (v.pp == 1) ? std::trunc(dv) : apply_round_fp(dv, 4, state.mxcsr);
                        if (rv >= 2147483648.0 || rv < -2147483648.0)
                            out.i32[i] = std::numeric_limits<int32_t>::min();
                        else
                            out.i32[i] = static_cast<int32_t>(rv);
                    }
                }
                zero_ymm_hi(out);
            } else return {};
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "vcvtpd2dq");
        }

        // VHADDPS (pp=3), VHADDPD (pp=1), VHSUBPS (0x7D pp=3), VHSUBPD (0x7D pp=1)
        case 0x7C:
        case 0x7D: {
            bool sub = (op == 0x7D);
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                if (v.pp == 3) {
                    int b = h * 4;
                    out.f32[b + 0] = sub ? (src1.f32[b + 0] - src1.f32[b + 1]) : (src1.f32[b + 0] + src1.f32[b + 1]);
                    out.f32[b + 1] = sub ? (src1.f32[b + 2] - src1.f32[b + 3]) : (src1.f32[b + 2] + src1.f32[b + 3]);
                    out.f32[b + 2] = sub ? (src2.f32[b + 0] - src2.f32[b + 1]) : (src2.f32[b + 0] + src2.f32[b + 1]);
                    out.f32[b + 3] = sub ? (src2.f32[b + 2] - src2.f32[b + 3]) : (src2.f32[b + 2] + src2.f32[b + 3]);
                } else if (v.pp == 1) {
                    int b = h * 2;
                    out.f64[b + 0] = sub ? (src1.f64[b + 0] - src1.f64[b + 1]) : (src1.f64[b + 0] + src1.f64[b + 1]);
                    out.f64[b + 1] = sub ? (src2.f64[b + 0] - src2.f64[b + 1]) : (src2.f64[b + 0] + src2.f64[b + 1]);
                } else return {};
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, sub ? "vhsub" : "vhadd");
        }

        // VADDSUBPS (pp=3), VADDSUBPD (pp=1)
        case 0xD0: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            if (v.pp == 3) {
                for (int i = 0; i < lanes32; ++i)
                    out.f32[i] = (i & 1) ? (src1.f32[i] + src2.f32[i]) : (src1.f32[i] - src2.f32[i]);
            } else if (v.pp == 1) {
                for (int i = 0; i < lanes64; ++i)
                    out.f64[i] = (i & 1) ? (src1.f64[i] + src2.f64[i]) : (src1.f64[i] - src2.f64[i]);
            } else return {};
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "vaddsub");
        }

        // VCMPPS / VCMPPD / VCMPSS / VCMPSD
        case 0xC2: {
            uint8_t imm = 0;
            if (!read_imm8(imm)) return {};
            if (v.pp == 0) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes32; ++i) out.u32[i] = eval_vcmp_pred(src1.f32[i], src2.f32[i], imm) ? 0xFFFFFFFFu : 0u;
            } else if (v.pp == 1) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes64; ++i) out.u64[i] = eval_vcmp_pred(src1.f64[i], src2.f64[i], imm) ? ~0ull : 0ull;
            } else if (v.pp == 2) {
                if (!read_vec_rm(state, m, len, seg_override, 4, src2)) return fault_res();
                out = src1; out.u32[0] = eval_vcmp_pred(src1.f32[0], src2.f32[0], imm) ? 0xFFFFFFFFu : 0u; zero_ymm_hi(out);
            } else {
                if (!read_vec_rm(state, m, len, seg_override, 8, src2)) return fault_res();
                out = src1; out.u64[0] = eval_vcmp_pred(src1.f64[0], src2.f64[0], imm) ? ~0ull : 0ull; zero_ymm_hi(out);
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "vcmp");
        }

        // VSHUFPS / VSHUFPD
        case 0xC6: {
            uint8_t imm = 0;
            if (!read_imm8(imm)) return {};
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                if (v.pp == 0) {
                    int b = h * 4;
                    out.u32[b + 0] = src1.u32[b + ((imm >> 0) & 3)];
                    out.u32[b + 1] = src1.u32[b + ((imm >> 2) & 3)];
                    out.u32[b + 2] = src2.u32[b + ((imm >> 4) & 3)];
                    out.u32[b + 3] = src2.u32[b + ((imm >> 6) & 3)];
                } else {
                    int b = h * 2;
                    int s = h * 2;
                    out.u64[b + 0] = src1.u64[b + ((imm >> (s + 0)) & 1)];
                    out.u64[b + 1] = src2.u64[b + ((imm >> (s + 1)) & 1)];
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, v.pp ? "vshufpd" : "vshufps");
        }

        // ---- AVX / AVX2 Integer Move & Shuffle & Bitwise & Arith ----

        // VMOVD / VMOVQ (66 0F 6E: r/m -> xmm)
        case 0x6E: {
            if (v.pp != 1) return {};
            bool is64 = (v.W != 0 && state.is_64bit);
            uint64_t val = 0;
            if (!read_gpr_rm(state, m, len, seg_override, is64 ? 8 : 4, val)) return fault_res();
            std::memset(&dst_reg, 0, sizeof(dst_reg));
            if (is64) dst_reg.u64[0] = val;
            else dst_reg.u32[0] = static_cast<uint32_t>(val);
            return ok_res(state, len, EmulateCategory::Avx2Int, is64 ? "vmovq" : "vmovd");
        }

        // VMOVDQA (pp=1), VMOVDQU (pp=2) load
        case 0x6F: {
            if (v.pp != 1 && v.pp != 2) return {};
            if (!read_vec_rm(state, m, len, seg_override, vbytes, out)) return fault_res();
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, v.pp == 1 ? "vmovdqa" : "vmovdqu");
        }

        // VMOVDQA (pp=1), VMOVDQU (pp=2) store; VMOVNTDQ (0xE7 pp=1)
        case 0x7F:
        case 0xE7: {
            if (v.pp != 1 && v.pp != 2) return {};
            if (!write_vec_rm(state, m, len, seg_override, vbytes, dst_reg, !v.L)) return fault_res();
            return ok_res(state, len, EmulateCategory::Avx2Int, "vmovdq_st");
        }

        // VLDDQU (F2 0F F0)
        case 0xF0: {
            if (v.pp != 3 || !m.is_mem) return {};
            if (!read_vec_rm(state, m, len, seg_override, vbytes, out)) return fault_res();
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vlddqu");
        }

        // VMOVD / VMOVQ (66 0F 7E: xmm -> r/m; F3 0F 7E: xmm/m64 -> xmm)
        case 0x7E: {
            if (v.pp == 1) {
                bool is64 = (v.W != 0 && state.is_64bit);
                uint64_t val = is64 ? dst_reg.u64[0] : dst_reg.u32[0];
                if (!write_gpr_rm(state, m, len, seg_override, is64 ? 8 : 4, val)) return fault_res();
                return ok_res(state, len, EmulateCategory::Avx2Int, is64 ? "vmovq_st" : "vmovd_st");
            } else if (v.pp == 2) {
                if (!read_vec_rm(state, m, len, seg_override, 8, out)) return fault_res();
                dst_reg = out;
                return ok_res(state, len, EmulateCategory::Avx2Int, "vmovq");
            }
            return {};
        }

        // VMOVQ (66 0F D6: xmm -> xmm/m64)
        case 0xD6: {
            if (v.pp != 1) return {};
            if (m.is_mem) {
                if (!mem_write(finalize_addr(state, m, len, seg_override), &dst_reg.u64[0], 8)) return fault_res();
            } else {
                YmmReg& r = state.ymm[m.rm & reg_mask_limit(state)];
                std::memset(&r, 0, sizeof(r));
                r.u64[0] = dst_reg.u64[0];
            }
            return ok_res(state, len, EmulateCategory::Avx2Int, "vmovq_st");
        }

        // VPSHUFD (pp=1), VPSHUFHW (pp=2), VPSHUFLW (pp=3)
        case 0x70: {
            uint8_t imm = 0;
            if (!read_imm8(imm)) return {};
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                if (v.pp == 1) {
                    int b = h * 4;
                    for (int k = 0; k < 4; ++k) out.u32[b + k] = src2.u32[b + ((imm >> (k * 2)) & 3)];
                } else if (v.pp == 2) {
                    int b = h * 8;
                    for (int k = 0; k < 4; ++k) out.u16[b + k] = src2.u16[b + k];
                    for (int k = 0; k < 4; ++k) out.u16[b + 4 + k] = src2.u16[b + 4 + ((imm >> (k * 2)) & 3)];
                } else if (v.pp == 3) {
                    int b = h * 8;
                    for (int k = 0; k < 4; ++k) out.u16[b + k] = src2.u16[b + ((imm >> (k * 2)) & 3)];
                    for (int k = 0; k < 4; ++k) out.u16[b + 4 + k] = src2.u16[b + 4 + k];
                } else return {};
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpshuf");
        }

        // Immediate integer shifts: 0x71 (W), 0x72 (D), 0x73 (Q / DQ)
        case 0x71: case 0x72: case 0x73: {
            if (v.pp != 1 || m.is_mem) return {};
            uint8_t imm = 0;
            if (!read_imm8(imm)) return {};
            uint8_t ext = m.reg & 7u;
            const YmmReg& s = state.ymm[m.rm & reg_mask_limit(state)];
            if (op == 0x71) {
                if (ext == 2) { for (int i = 0; i < lanes16; ++i) out.u16[i] = (imm >= 16) ? 0 : static_cast<uint16_t>(s.u16[i] >> imm); }
                else if (ext == 4) { uint8_t sh = imm >= 16 ? 15 : imm; for (int i = 0; i < lanes16; ++i) out.i16[i] = static_cast<int16_t>(s.i16[i] >> sh); }
                else if (ext == 6) { for (int i = 0; i < lanes16; ++i) out.u16[i] = (imm >= 16) ? 0 : static_cast<uint16_t>(s.u16[i] << imm); }
                else return {};
            } else if (op == 0x72) {
                if (ext == 2) { for (int i = 0; i < lanes32; ++i) out.u32[i] = (imm >= 32) ? 0 : (s.u32[i] >> imm); }
                else if (ext == 4) { uint8_t sh = imm >= 32 ? 31 : imm; for (int i = 0; i < lanes32; ++i) out.i32[i] = (s.i32[i] >> sh); }
                else if (ext == 6) { for (int i = 0; i < lanes32; ++i) out.u32[i] = (imm >= 32) ? 0 : (s.u32[i] << imm); }
                else return {};
            } else { // 0x73
                if (ext == 2) { for (int i = 0; i < lanes64; ++i) out.u64[i] = (imm >= 64) ? 0 : (s.u64[i] >> imm); }
                else if (ext == 6) { for (int i = 0; i < lanes64; ++i) out.u64[i] = (imm >= 64) ? 0 : (s.u64[i] << imm); }
                else if (ext == 3) { // VPSRLDQ (in-lane byte shift right)
                    uint8_t sh = (imm > 16) ? 16 : imm;
                    for (int h = 0; h < half128; ++h)
                        for (int k = 0; k < 16; ++k)
                            out.u8[h * 16 + k] = (k + sh < 16) ? s.u8[h * 16 + k + sh] : 0;
                } else if (ext == 7) { // VPSLLDQ (in-lane byte shift left)
                    uint8_t sh = (imm > 16) ? 16 : imm;
                    for (int h = 0; h < half128; ++h)
                        for (int k = 0; k < 16; ++k)
                            out.u8[h * 16 + k] = (k >= sh) ? s.u8[h * 16 + k - sh] : 0;
                } else return {};
            }
            state.ymm[v.vvvv & reg_mask_limit(state)] = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpshift_imm");
        }

        // Register-count integer shifts: D1/D2/D3 (SRL), E1/E2 (SRA), F1/F2/F3 (SLL)
        case 0xD1: case 0xD2: case 0xD3:
        case 0xE1: case 0xE2:
        case 0xF1: case 0xF2: case 0xF3: {
            if (v.pp != 1) return {};
            if (!read_vec_rm(state, m, len, seg_override, 16, src2)) return fault_res();
            uint64_t cnt = src2.u64[0];
            if (op == 0xD1) { for (int i = 0; i < lanes16; ++i) out.u16[i] = (cnt >= 16) ? 0 : static_cast<uint16_t>(src1.u16[i] >> cnt); }
            else if (op == 0xD2) { for (int i = 0; i < lanes32; ++i) out.u32[i] = (cnt >= 32) ? 0 : (src1.u32[i] >> cnt); }
            else if (op == 0xD3) { for (int i = 0; i < lanes64; ++i) out.u64[i] = (cnt >= 64) ? 0 : (src1.u64[i] >> cnt); }
            else if (op == 0xE1) { uint64_t sh = cnt >= 16 ? 15 : cnt; for (int i = 0; i < lanes16; ++i) out.i16[i] = static_cast<int16_t>(src1.i16[i] >> sh); }
            else if (op == 0xE2) { uint64_t sh = cnt >= 32 ? 31 : cnt; for (int i = 0; i < lanes32; ++i) out.i32[i] = (src1.i32[i] >> sh); }
            else if (op == 0xF1) { for (int i = 0; i < lanes16; ++i) out.u16[i] = (cnt >= 16) ? 0 : static_cast<uint16_t>(src1.u16[i] << cnt); }
            else if (op == 0xF2) { for (int i = 0; i < lanes32; ++i) out.u32[i] = (cnt >= 32) ? 0 : (src1.u32[i] << cnt); }
            else if (op == 0xF3) { for (int i = 0; i < lanes64; ++i) out.u64[i] = (cnt >= 64) ? 0 : (src1.u64[i] << cnt); }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpshift");
        }

        // VPUNPCKLBW/WD/DQ/QDQ (60/61/62/6C) & VPUNPCKHBW/WD/DQ/QDQ (68/69/6A/6D)
        case 0x60: case 0x61: case 0x62: case 0x6C:
        case 0x68: case 0x69: case 0x6A: case 0x6D: {
            if (v.pp != 1) return {};
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            bool hi = (op == 0x68 || op == 0x69 || op == 0x6A || op == 0x6D);
            for (int h = 0; h < half128; ++h) {
                if (op == 0x60 || op == 0x68) {
                    int b = h * 16, o = hi ? 8 : 0;
                    for (int k = 0; k < 8; ++k) { out.u8[b + 2 * k] = src1.u8[b + o + k]; out.u8[b + 2 * k + 1] = src2.u8[b + o + k]; }
                } else if (op == 0x61 || op == 0x69) {
                    int b = h * 8, o = hi ? 4 : 0;
                    for (int k = 0; k < 4; ++k) { out.u16[b + 2 * k] = src1.u16[b + o + k]; out.u16[b + 2 * k + 1] = src2.u16[b + o + k]; }
                } else if (op == 0x62 || op == 0x6A) {
                    int b = h * 4, o = hi ? 2 : 0;
                    for (int k = 0; k < 2; ++k) { out.u32[b + 2 * k] = src1.u32[b + o + k]; out.u32[b + 2 * k + 1] = src2.u32[b + o + k]; }
                } else {
                    int b = h * 2, o = hi ? 1 : 0;
                    out.u64[b + 0] = src1.u64[b + o]; out.u64[b + 1] = src2.u64[b + o];
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpunpck");
        }

        // VPACKSSWB (63), VPACKUSWB (67), VPACKSSDW (6B)
        case 0x63: case 0x67: case 0x6B: {
            if (v.pp != 1) return {};
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                if (op == 0x63) {
                    int b8 = h * 16, b16 = h * 8;
                    for (int k = 0; k < 8; ++k) { out.i8[b8 + k] = sat_i8(src1.i16[b16 + k]); out.i8[b8 + 8 + k] = sat_i8(src2.i16[b16 + k]); }
                } else if (op == 0x67) {
                    int b8 = h * 16, b16 = h * 8;
                    for (int k = 0; k < 8; ++k) { out.u8[b8 + k] = sat_u8(src1.i16[b16 + k]); out.u8[b8 + 8 + k] = sat_u8(src2.i16[b16 + k]); }
                } else {
                    int b16 = h * 8, b32 = h * 4;
                    for (int k = 0; k < 4; ++k) { out.i16[b16 + k] = sat_i16(src1.i32[b32 + k]); out.i16[b16 + 4 + k] = sat_i16(src2.i32[b32 + k]); }
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpack");
        }

        // VPCMPGTB/W/D (64/65/66), VPCMPEQB/W/D (74/75/76)
        case 0x64: case 0x65: case 0x66:
        case 0x74: case 0x75: case 0x76: {
            if (v.pp != 1) return {};
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            if (op == 0x64) { for (int i = 0; i < lanes8; ++i) out.u8[i] = (src1.i8[i] > src2.i8[i]) ? 0xFFu : 0u; }
            else if (op == 0x65) { for (int i = 0; i < lanes16; ++i) out.u16[i] = (src1.i16[i] > src2.i16[i]) ? 0xFFFFu : 0u; }
            else if (op == 0x66) { for (int i = 0; i < lanes32; ++i) out.u32[i] = (src1.i32[i] > src2.i32[i]) ? 0xFFFFFFFFu : 0u; }
            else if (op == 0x74) { for (int i = 0; i < lanes8; ++i) out.u8[i] = (src1.u8[i] == src2.u8[i]) ? 0xFFu : 0u; }
            else if (op == 0x75) { for (int i = 0; i < lanes16; ++i) out.u16[i] = (src1.u16[i] == src2.u16[i]) ? 0xFFFFu : 0u; }
            else { for (int i = 0; i < lanes32; ++i) out.u32[i] = (src1.u32[i] == src2.u32[i]) ? 0xFFFFFFFFu : 0u; }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpcmp");
        }

        // VPINSRW (0xC4), VPEXTRW (0xC5)
        case 0xC4: {
            if (v.pp != 1) return {};
            uint8_t imm = 0;
            if (!read_imm8(imm)) return {};
            uint64_t val = 0;
            if (!read_gpr_rm(state, m, len, seg_override, m.is_mem ? 2 : 4, val)) return fault_res();
            out = src1;
            out.u16[imm & 7] = static_cast<uint16_t>(val);
            zero_ymm_hi(out);
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpinsrw");
        }
        case 0xC5: {
            if (v.pp != 1 || m.is_mem) return {};
            uint8_t imm = 0;
            if (!read_imm8(imm)) return {};
            uint16_t val = state.ymm[m.rm & reg_mask_limit(state)].u16[imm & 7];
            write_gpr(state, m.reg, val, false);
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpextrw");
        }

        // VPMOVMSKB (0xD7)
        case 0xD7: {
            if (v.pp != 1 || m.is_mem) return {};
            const YmmReg& s = state.ymm[m.rm & reg_mask_limit(state)];
            uint32_t mask = 0;
            for (int i = 0; i < lanes8; ++i)
                if (s.u8[i] & 0x80u) mask |= (1u << i);
            write_gpr(state, m.reg, mask, false);
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpmovmskb");
        }

        // Integer bitwise: VPAND (DB), VPANDN (DF), VPOR (EB), VPXOR (EF)
        case 0xDB: case 0xDF: case 0xEB: case 0xEF: {
            if (v.pp != 1) return {};
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int i = 0; i < lanes64; ++i) {
                if (op == 0xDB) out.u64[i] = src1.u64[i] & src2.u64[i];
                else if (op == 0xDF) out.u64[i] = (~src1.u64[i]) & src2.u64[i];
                else if (op == 0xEB) out.u64[i] = src1.u64[i] | src2.u64[i];
                else out.u64[i] = src1.u64[i] ^ src2.u64[i];
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpbit");
        }

        // Integer Add / Sub / Sat / Avg / Min / Max / Mul / Sadd
        case 0xD4: case 0xD5: case 0xD8: case 0xD9: case 0xDA: case 0xDC: case 0xDD: case 0xDE:
        case 0xE0: case 0xE3: case 0xE4: case 0xE5: case 0xE8: case 0xE9: case 0xEA: case 0xEC: case 0xED: case 0xEE:
        case 0xF4: case 0xF5: case 0xF6: case 0xF8: case 0xF9: case 0xFA: case 0xFB: case 0xFC: case 0xFD: case 0xFE: {
            if (v.pp != 1) return {};
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            switch (op) {
                case 0xD4: for (int i = 0; i < lanes64; ++i) out.u64[i] = src1.u64[i] + src2.u64[i]; break; // VPADDQ
                case 0xD5: for (int i = 0; i < lanes16; ++i) out.i16[i] = static_cast<int16_t>(src1.i16[i] * src2.i16[i]); break; // VPMULLW
                case 0xD8: for (int i = 0; i < lanes8; ++i) out.u8[i] = sat_u8(static_cast<int32_t>(src1.u8[i]) - src2.u8[i]); break; // VPSUBUSB
                case 0xD9: for (int i = 0; i < lanes16; ++i) out.u16[i] = sat_u16(static_cast<int32_t>(src1.u16[i]) - src2.u16[i]); break; // VPSUBUSW
                case 0xDA: for (int i = 0; i < lanes8; ++i) out.u8[i] = std::min(src1.u8[i], src2.u8[i]); break; // VPMINUB
                case 0xDC: for (int i = 0; i < lanes8; ++i) out.u8[i] = sat_u8(static_cast<int32_t>(src1.u8[i]) + src2.u8[i]); break; // VPADDUSB
                case 0xDD: for (int i = 0; i < lanes16; ++i) out.u16[i] = sat_u16(static_cast<int32_t>(src1.u16[i]) + src2.u16[i]); break; // VPADDUSW
                case 0xDE: for (int i = 0; i < lanes8; ++i) out.u8[i] = std::max(src1.u8[i], src2.u8[i]); break; // VPMAXUB
                case 0xE0: for (int i = 0; i < lanes8; ++i) out.u8[i] = static_cast<uint8_t>((static_cast<uint32_t>(src1.u8[i]) + src2.u8[i] + 1u) >> 1); break; // VPAVGB
                case 0xE3: for (int i = 0; i < lanes16; ++i) out.u16[i] = static_cast<uint16_t>((static_cast<uint32_t>(src1.u16[i]) + src2.u16[i] + 1u) >> 1); break; // VPAVGW
                case 0xE4: for (int i = 0; i < lanes16; ++i) out.u16[i] = static_cast<uint16_t>((static_cast<uint32_t>(src1.u16[i]) * src2.u16[i]) >> 16); break; // VPMULHUW
                case 0xE5: for (int i = 0; i < lanes16; ++i) out.i16[i] = static_cast<int16_t>((static_cast<int32_t>(src1.i16[i]) * src2.i16[i]) >> 16); break; // VPMULHW
                case 0xE8: for (int i = 0; i < lanes8; ++i) out.i8[i] = sat_i8(static_cast<int32_t>(src1.i8[i]) - src2.i8[i]); break; // VPSUBSB
                case 0xE9: for (int i = 0; i < lanes16; ++i) out.i16[i] = sat_i16(static_cast<int32_t>(src1.i16[i]) - src2.i16[i]); break; // VPSUBSW
                case 0xEA: for (int i = 0; i < lanes16; ++i) out.i16[i] = std::min(src1.i16[i], src2.i16[i]); break; // VPMINSW
                case 0xEC: for (int i = 0; i < lanes8; ++i) out.i8[i] = sat_i8(static_cast<int32_t>(src1.i8[i]) + src2.i8[i]); break; // VPADDSB
                case 0xED: for (int i = 0; i < lanes16; ++i) out.i16[i] = sat_i16(static_cast<int32_t>(src1.i16[i]) + src2.i16[i]); break; // VPADDSW
                case 0xEE: for (int i = 0; i < lanes16; ++i) out.i16[i] = std::max(src1.i16[i], src2.i16[i]); break; // VPMAXSW
                case 0xF4: for (int i = 0; i < lanes64; ++i) out.u64[i] = static_cast<uint64_t>(src1.u32[2 * i]) * static_cast<uint64_t>(src2.u32[2 * i]); break; // VPMULUDQ
                case 0xF5: for (int i = 0; i < lanes32; ++i) out.i32[i] = static_cast<int32_t>(src1.i16[2 * i]) * src2.i16[2 * i] + static_cast<int32_t>(src1.i16[2 * i + 1]) * src2.i16[2 * i + 1]; break; // VPMADDWD
                case 0xF6: // VPSADBW
                    for (int q = 0; q < lanes64; ++q) {
                        uint16_t sum = 0;
                        for (int k = 0; k < 8; ++k) {
                            int d = static_cast<int>(src1.u8[q * 8 + k]) - static_cast<int>(src2.u8[q * 8 + k]);
                            sum = static_cast<uint16_t>(sum + (d < 0 ? -d : d));
                        }
                        out.u64[q] = sum;
                    }
                    break;
                case 0xF8: for (int i = 0; i < lanes8; ++i) out.u8[i] = static_cast<uint8_t>(src1.u8[i] - src2.u8[i]); break; // VPSUBB
                case 0xF9: for (int i = 0; i < lanes16; ++i) out.u16[i] = static_cast<uint16_t>(src1.u16[i] - src2.u16[i]); break; // VPSUBW
                case 0xFA: for (int i = 0; i < lanes32; ++i) out.u32[i] = src1.u32[i] - src2.u32[i]; break; // VPSUBD
                case 0xFB: for (int i = 0; i < lanes64; ++i) out.u64[i] = src1.u64[i] - src2.u64[i]; break; // VPSUBQ
                case 0xFC: for (int i = 0; i < lanes8; ++i) out.u8[i] = static_cast<uint8_t>(src1.u8[i] + src2.u8[i]); break; // VPADDB
                case 0xFD: for (int i = 0; i < lanes16; ++i) out.u16[i] = static_cast<uint16_t>(src1.u16[i] + src2.u16[i]); break; // VPADDW
                case 0xFE: for (int i = 0; i < lanes32; ++i) out.u32[i] = src1.u32[i] + src2.u32[i]; break; // VPADDD
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vparith");
        }

        default:
            return {};
    }
}

// ============================================================================
// VEX Map 2 (0F 38) Execution: AVX2, FMA3, F16C, BMI1/BMI2, Gathers
// ============================================================================

EmulateResult exec_vex_0f38(CpuExecState& state, const VexPrefix& v, uint8_t op,
                            const uint8_t* code, size_t max_bytes, size_t off,
                            uint8_t seg_override, bool addr_override) {
    const size_t vbytes = v.L ? 32 : 16;
    const int lanes32 = v.L ? 8 : 4;
    const int lanes64 = v.L ? 4 : 2;
    const int lanes16 = v.L ? 16 : 8;
    const int lanes8  = v.L ? 32 : 16;
    const int half128 = v.L ? 2 : 1;

    DecodedModRM m = decode_modrm(state, code, max_bytes, off, v.R, v.X, v.B, seg_override, addr_override);
    if (!m.valid) return {};
    size_t len = m.next_off;

    const YmmReg& src1 = state.ymm[v.vvvv & reg_mask_limit(state)];
    YmmReg& dst_reg = state.ymm[m.reg & reg_mask_limit(state)];
    YmmReg src2 = {};
    YmmReg out = {};

    // ---- BMI1 / BMI2 (pp=0/1/2/3, opcodes F2, F3, F5, F6, F7) ----
    if (op == 0xF2 || op == 0xF3 || op == 0xF5 || op == 0xF6 || op == 0xF7) {
        bool is64 = (v.W != 0 && state.is_64bit);
        size_t gbytes = is64 ? 8 : 4;
        uint64_t mask_all = is64 ? ~0ull : 0xFFFFFFFFull;
        uint64_t sign_bit = is64 ? (1ull << 63) : (1ull << 31);
        uint64_t rm_val = 0;
        if (!read_gpr_rm(state, m, len, seg_override, gbytes, rm_val)) return fault_res();
        uint64_t v_val = read_gpr(state, v.vvvv, is64);

        auto set_szf = [&](uint64_t r, bool cf) {
            state.eflags &= ~(FLAG_SF | FLAG_ZF | FLAG_CF | FLAG_OF);
            if ((r & mask_all) == 0) state.eflags |= FLAG_ZF;
            if (r & sign_bit) state.eflags |= FLAG_SF;
            if (cf) state.eflags |= FLAG_CF;
        };

        if (op == 0xF2 && v.pp == 0) { // ANDN
            uint64_t r = (~v_val) & rm_val & mask_all;
            write_gpr(state, m.reg, r, is64);
            set_szf(r, false);
            return ok_res(state, len, EmulateCategory::Bmi, "andn");
        }
        if (op == 0xF3 && v.pp == 0) { // BLSR (/1), BLSMSK (/2), BLSI (/3)
            uint8_t ext = m.reg & 7u;
            uint64_t r = 0;
            bool cf = false;
            if (ext == 1) { r = (rm_val - 1) & rm_val; cf = (rm_val == 0); }
            else if (ext == 2) { r = (rm_val - 1) ^ rm_val; cf = (rm_val == 0); }
            else if (ext == 3) { r = (0 - rm_val) & rm_val; cf = (rm_val != 0); }
            else return {};
            r &= mask_all;
            write_gpr(state, v.vvvv, r, is64);
            set_szf(r, cf);
            return ok_res(state, len, EmulateCategory::Bmi, ext == 1 ? "blsr" : (ext == 2 ? "blsmsk" : "blsi"));
        }
        if (op == 0xF5) {
            if (v.pp == 0) { // BZHI
                uint32_t idx = static_cast<uint32_t>(v_val & 0xFFu);
                uint32_t bits = is64 ? 64u : 32u;
                uint64_t r = (idx >= bits) ? rm_val : (rm_val & ((1ull << idx) - 1ull));
                r &= mask_all;
                write_gpr(state, m.reg, r, is64);
                set_szf(r, idx >= bits);
                return ok_res(state, len, EmulateCategory::Bmi, "bzhi");
            } else if (v.pp == 3) { // PDEP (F2)
                uint64_t r = 0, src = v_val, mask = rm_val;
                uint64_t k = 0;
                uint32_t bits = is64 ? 64u : 32u;
                for (uint32_t i = 0; i < bits; ++i) {
                    if ((mask >> i) & 1ull) {
                        if ((src >> k) & 1ull) r |= (1ull << i);
                        ++k;
                    }
                }
                write_gpr(state, m.reg, r & mask_all, is64);
                return ok_res(state, len, EmulateCategory::Bmi, "pdep");
            } else if (v.pp == 2) { // PEXT (F3)
                uint64_t r = 0, src = v_val, mask = rm_val;
                uint64_t k = 0;
                uint32_t bits = is64 ? 64u : 32u;
                for (uint32_t i = 0; i < bits; ++i) {
                    if ((mask >> i) & 1ull) {
                        if ((src >> i) & 1ull) r |= (1ull << k);
                        ++k;
                    }
                }
                write_gpr(state, m.reg, r & mask_all, is64);
                return ok_res(state, len, EmulateCategory::Bmi, "pext");
            }
            return {};
        }
        if (op == 0xF6 && v.pp == 3) { // MULX (F2)
            uint64_t a = read_gpr(state, 2, is64); // RDX / EDX
            uint64_t lo = 0, hi = 0;
            if (is64) {
#if defined(__SIZEOF_INT128__)
                unsigned __int128 prod = static_cast<unsigned __int128>(a) * static_cast<unsigned __int128>(rm_val);
                lo = static_cast<uint64_t>(prod);
                hi = static_cast<uint64_t>(prod >> 64);
#else
                uint64_t a0 = a & 0xFFFFFFFFull, a1 = a >> 32;
                uint64_t b0 = rm_val & 0xFFFFFFFFull, b1 = rm_val >> 32;
                uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
                uint64_t mid = (p00 >> 32) + (p01 & 0xFFFFFFFFull) + (p10 & 0xFFFFFFFFull);
                lo = (p00 & 0xFFFFFFFFull) | (mid << 32);
                hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
#endif
            } else {
                uint64_t prod = (a & 0xFFFFFFFFull) * (rm_val & 0xFFFFFFFFull);
                lo = prod & 0xFFFFFFFFull;
                hi = (prod >> 32) & 0xFFFFFFFFull;
            }
            write_gpr(state, v.vvvv, lo, is64);
            write_gpr(state, m.reg, hi, is64);
            return ok_res(state, len, EmulateCategory::Bmi, "mulx");
        }
        if (op == 0xF7) {
            if (v.pp == 0) { // BEXTR
                uint32_t start = static_cast<uint32_t>(v_val & 0xFFu);
                uint32_t blen  = static_cast<uint32_t>((v_val >> 8) & 0xFFu);
                uint32_t bits  = is64 ? 64u : 32u;
                uint64_t r = 0;
                if (start < bits && blen > 0) {
                    uint64_t shifted = rm_val >> start;
                    if (blen >= bits) r = shifted;
                    else r = shifted & ((1ull << blen) - 1ull);
                }
                r &= mask_all;
                write_gpr(state, m.reg, r, is64);
                state.eflags &= ~(FLAG_ZF | FLAG_CF | FLAG_OF);
                if (r == 0) state.eflags |= FLAG_ZF;
                return ok_res(state, len, EmulateCategory::Bmi, "bextr");
            } else if (v.pp == 1) { // SHLX (66)
                uint32_t cnt = static_cast<uint32_t>(v_val & (is64 ? 63u : 31u));
                write_gpr(state, m.reg, (rm_val << cnt) & mask_all, is64);
                return ok_res(state, len, EmulateCategory::Bmi, "shlx");
            } else if (v.pp == 2) { // SARX (F3)
                uint32_t cnt = static_cast<uint32_t>(v_val & (is64 ? 63u : 31u));
                uint64_t r = is64 ? static_cast<uint64_t>(static_cast<int64_t>(rm_val) >> cnt)
                                  : static_cast<uint32_t>(static_cast<int32_t>(rm_val) >> cnt);
                write_gpr(state, m.reg, r, is64);
                return ok_res(state, len, EmulateCategory::Bmi, "sarx");
            } else if (v.pp == 3) { // SHRX (F2)
                uint32_t cnt = static_cast<uint32_t>(v_val & (is64 ? 63u : 31u));
                write_gpr(state, m.reg, (rm_val >> cnt) & mask_all, is64);
                return ok_res(state, len, EmulateCategory::Bmi, "shrx");
            }
        }
        return {};
    }

    // ---- FMA3 (pp == 1, opcodes 96..9F, A6..AF, B6..BF) ----
    if (v.pp == 1 && ((op >= 0x96 && op <= 0x9F) || (op >= 0xA6 && op <= 0xAF) || (op >= 0xB6 && op <= 0xBF))) {
        uint8_t low = op & 0x0Fu;
        bool is_scalar = (low == 0x9 || low == 0xB || low == 0xD || low == 0xF);
        bool is_f64 = (v.W != 0);
        size_t rbytes = is_scalar ? (is_f64 ? 8 : 4) : vbytes;
        if (!read_vec_rm(state, m, len, seg_override, rbytes, src2)) return fault_res();

        auto do_fma_lane = [&](auto a, auto b, auto c, int lane) {
            using T = decltype(a);
            switch (low) {
                case 0x6: return (lane & 1) ? std::fma(a, b, c) : std::fma(a, b, -c);   // VFMADDSUB
                case 0x7: return (lane & 1) ? std::fma(a, b, -c) : std::fma(a, b, c);   // VFMSUBADD
                case 0x8: case 0x9: return std::fma(a, b, c);                           // VFMADD
                case 0xA: case 0xB: return std::fma(a, b, -c);                          // VFMSUB
                case 0xC: case 0xD: return std::fma(static_cast<T>(-a), b, c);          // VFNMADD
                case 0xE: case 0xF: return std::fma(static_cast<T>(-a), b, -c);         // VFNMSUB
            }
            return static_cast<T>(0);
        };

        auto order_pick = [&](const YmmReg& d, const YmmReg& vv, const YmmReg& r,
                              const YmmReg*& A, const YmmReg*& B, const YmmReg*& C) {
            uint8_t grp = op & 0xF0u;
            if (grp == 0x90) { A = &d;  B = &r;  C = &vv; }      // 132: dst*rm +/- vvvv
            else if (grp == 0xA0) { A = &vv; B = &d;  C = &r; }  // 213: vvvv*dst +/- rm
            else { A = &vv; B = &r;  C = &d; }                   // 231: vvvv*rm +/- dst
        };

        const YmmReg *A = nullptr, *B = nullptr, *C = nullptr;
        order_pick(dst_reg, src1, src2, A, B, C);

        if (is_scalar) {
            out = dst_reg;
            if (is_f64) out.f64[0] = do_fma_lane(A->f64[0], B->f64[0], C->f64[0], 0);
            else        out.f32[0] = do_fma_lane(A->f32[0], B->f32[0], C->f32[0], 0);
            zero_ymm_hi(out);
        } else if (is_f64) {
            for (int i = 0; i < lanes64; ++i)
                out.f64[i] = do_fma_lane(A->f64[i], B->f64[i], C->f64[i], i);
        } else {
            for (int i = 0; i < lanes32; ++i)
                out.f32[i] = do_fma_lane(A->f32[i], B->f32[i], C->f32[i], i);
        }
        dst_reg = out;
        return ok_res(state, len, EmulateCategory::Fma3, is_f64 ? "vfma_pd" : "vfma_ps");
    }

    // ---- AVX2 Gathers (pp == 1, opcodes 0x90..0x93, VSIB required) ----
    if (v.pp == 1 && op >= 0x90 && op <= 0x93) {
        if (!m.is_mem || !m.has_sib) return {};
        bool elem64 = (v.W != 0);
        bool idx64  = (op == 0x91 || op == 0x93);
        const YmmReg& idx_vec = state.ymm[m.vsib_index_reg & reg_mask_limit(state)];
        YmmReg& mask_vec = state.ymm[v.vvvv & reg_mask_limit(state)];
        out = dst_reg;

        int n_elems = 0;
        if (!elem64 && !idx64) n_elems = v.L ? 8 : 4;      // DD / DPS
        else if (!elem64 && idx64) n_elems = v.L ? 4 : 2;  // QD / QPS (result always <= 128-bit)
        else if (elem64 && !idx64) n_elems = v.L ? 4 : 2;  // DQ / DPD
        else n_elems = v.L ? 4 : 2;                        // QQ / QPD

        for (int i = 0; i < n_elems; ++i) {
            bool active = elem64 ? ((mask_vec.u64[i] & (1ull << 63)) != 0)
                                 : ((mask_vec.u32[i] & (1u << 31)) != 0);
            if (!active) continue;
            int64_t idx_off = idx64 ? idx_vec.i64[i] : static_cast<int64_t>(idx_vec.i32[i]);
            uint64_t ea = m.vsib_base + static_cast<uint64_t>(idx_off * m.vsib_scale);
            if (!state.is_64bit) ea = static_cast<uint32_t>(ea);
            if (elem64) {
                uint64_t val = 0;
                if (!mem_read(ea, &val, 8)) return fault_res();
                out.u64[i] = val;
            } else {
                uint32_t val = 0;
                if (!mem_read(ea, &val, 4)) return fault_res();
                out.u32[i] = val;
            }
        }
        if (!elem64 && idx64) {
            // QD/QPS zero upper elements above n_elems
            for (int i = n_elems; i < 8; ++i) out.u32[i] = 0;
        }
        if (!v.L) zero_ymm_hi(out);
        dst_reg = out;
        std::memset(&mask_vec, 0, sizeof(mask_vec)); // Architectural: mask register is zeroed on completion
        return ok_res(state, len, EmulateCategory::Avx2Int, "vgather");
    }

    if (v.pp != 1) return {};

    switch (op) {
        // VPSHUFB
        case 0x00: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                int b = h * 16;
                for (int k = 0; k < 16; ++k) {
                    uint8_t ctrl = src2.u8[b + k];
                    out.u8[b + k] = (ctrl & 0x80u) ? 0u : src1.u8[b + (ctrl & 0x0Fu)];
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpshufb");
        }

        // VPHADDW (01), VPHADDD (02), VPHADDSW (03), VPHSUBW (05), VPHSUBD (06), VPHSUBSW (07)
        case 0x01: case 0x02: case 0x03: case 0x05: case 0x06: case 0x07: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                if (op == 0x01 || op == 0x03 || op == 0x05 || op == 0x07) {
                    int b = h * 8;
                    for (int k = 0; k < 4; ++k) {
                        int32_t v1 = (op == 0x01 || op == 0x03) ? (src1.i16[b + 2 * k] + src1.i16[b + 2 * k + 1])
                                                                : (src1.i16[b + 2 * k] - src1.i16[b + 2 * k + 1]);
                        int32_t v2 = (op == 0x01 || op == 0x03) ? (src2.i16[b + 2 * k] + src2.i16[b + 2 * k + 1])
                                                                : (src2.i16[b + 2 * k] - src2.i16[b + 2 * k + 1]);
                        out.i16[b + k]     = (op == 0x03 || op == 0x07) ? sat_i16(v1) : static_cast<int16_t>(v1);
                        out.i16[b + 4 + k] = (op == 0x03 || op == 0x07) ? sat_i16(v2) : static_cast<int16_t>(v2);
                    }
                } else {
                    int b = h * 4;
                    for (int k = 0; k < 2; ++k) {
                        out.i32[b + k]     = (op == 0x02) ? (src1.i32[b + 2 * k] + src1.i32[b + 2 * k + 1])
                                                          : (src1.i32[b + 2 * k] - src1.i32[b + 2 * k + 1]);
                        out.i32[b + 2 + k] = (op == 0x02) ? (src2.i32[b + 2 * k] + src2.i32[b + 2 * k + 1])
                                                          : (src2.i32[b + 2 * k] - src2.i32[b + 2 * k + 1]);
                    }
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpharith");
        }

        // VPMADDUBSW (0x04)
        case 0x04: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int i = 0; i < lanes16; ++i) {
                int32_t p = static_cast<int32_t>(src1.u8[2 * i]) * src2.i8[2 * i] +
                            static_cast<int32_t>(src1.u8[2 * i + 1]) * src2.i8[2 * i + 1];
                out.i16[i] = sat_i16(p);
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpmaddubsw");
        }

        // VPSIGNB/W/D (08/09/0A)
        case 0x08: case 0x09: case 0x0A: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            if (op == 0x08) {
                for (int i = 0; i < lanes8; ++i) out.i8[i] = (src2.i8[i] < 0) ? static_cast<int8_t>(-src1.i8[i]) : (src2.i8[i] == 0 ? 0 : src1.i8[i]);
            } else if (op == 0x09) {
                for (int i = 0; i < lanes16; ++i) out.i16[i] = (src2.i16[i] < 0) ? static_cast<int16_t>(-src1.i16[i]) : (src2.i16[i] == 0 ? 0 : src1.i16[i]);
            } else {
                for (int i = 0; i < lanes32; ++i) out.i32[i] = (src2.i32[i] < 0) ? (-src1.i32[i]) : (src2.i32[i] == 0 ? 0 : src1.i32[i]);
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpsign");
        }

        // VPMULHRSW (0x0B)
        case 0x0B: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int i = 0; i < lanes16; ++i) {
                int32_t t = ((static_cast<int32_t>(src1.i16[i]) * src2.i16[i]) >> 14) + 1;
                out.i16[i] = static_cast<int16_t>(t >> 1);
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpmulhrsw");
        }

        // VPERMILPS (0x0C), VPERMILPD (0x0D) variable
        case 0x0C: case 0x0D: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                if (op == 0x0C) {
                    int b = h * 4;
                    for (int k = 0; k < 4; ++k) out.u32[b + k] = src1.u32[b + (src2.u32[b + k] & 3u)];
                } else {
                    int b = h * 2;
                    for (int k = 0; k < 2; ++k) out.u64[b + k] = src1.u64[b + ((src2.u64[b + k] >> 1) & 1u)];
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "vpermil_var");
        }

        // VTESTPS (0x0E), VTESTPD (0x0F), VPTEST (0x17)
        case 0x0E: case 0x0F: case 0x17: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            bool zf = true, cf = true;
            if (op == 0x17) {
                for (int i = 0; i < lanes64; ++i) {
                    if ((dst_reg.u64[i] & src2.u64[i]) != 0) zf = false;
                    if (((~dst_reg.u64[i]) & src2.u64[i]) != 0) cf = false;
                }
            } else if (op == 0x0E) {
                for (int i = 0; i < lanes32; ++i) {
                    uint32_t a = dst_reg.u32[i] >> 31, b = src2.u32[i] >> 31;
                    if (a & b) zf = false;
                    if ((~a & 1u) & b) cf = false;
                }
            } else {
                for (int i = 0; i < lanes64; ++i) {
                    uint64_t a = dst_reg.u64[i] >> 63, b = src2.u64[i] >> 63;
                    if (a & b) zf = false;
                    if ((~a & 1u) & b) cf = false;
                }
            }
            state.eflags &= ~(FLAG_ZF | FLAG_CF | FLAG_OF | FLAG_SF | FLAG_PF | 0x10u);
            if (zf) state.eflags |= FLAG_ZF;
            if (cf) state.eflags |= FLAG_CF;
            return ok_res(state, len, op == 0x17 ? EmulateCategory::Avx2Int : EmulateCategory::AvxFp, "vptest");
        }

        // F16C: VCVTPH2PS (0x13)
        case 0x13: {
            size_t rb = v.L ? 16 : 8;
            if (!read_vec_rm(state, m, len, seg_override, rb, src2)) return fault_res();
            for (int i = 0; i < lanes32; ++i) out.f32[i] = fp16_to_fp32(src2.u16[i]);
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::F16c, "vcvtph2ps");
        }

        // VPERMPS (0x16), VPERMD (0x36) — 256-bit cross-lane permute
        case 0x16: case 0x36: {
            if (!v.L) return {};
            if (!read_vec_rm(state, m, len, seg_override, 32, src2)) return fault_res();
            for (int i = 0; i < 8; ++i) out.u32[i] = src2.u32[src1.u32[i] & 7u];
            dst_reg = out;
            return ok_res(state, len, op == 0x16 ? EmulateCategory::AvxFp : EmulateCategory::Avx2Int, op == 0x16 ? "vpermps" : "vpermd");
        }

        // Broadcasts: VBROADCASTSS (18), VBROADCASTSD (19), VBROADCASTF128 (1A), VBROADCASTI128 (5A),
        // VPBROADCASTD (58), VPBROADCASTQ (59), VPBROADCASTB (78), VPBROADCASTW (79)
        case 0x18: case 0x58: {
            if (!read_vec_rm(state, m, len, seg_override, 4, src2)) return fault_res();
            for (int i = 0; i < lanes32; ++i) out.u32[i] = src2.u32[0];
            dst_reg = out;
            return ok_res(state, len, op == 0x18 ? EmulateCategory::AvxFp : EmulateCategory::Avx2Int, "vbroadcastd");
        }
        case 0x19: case 0x59: {
            if (!read_vec_rm(state, m, len, seg_override, 8, src2)) return fault_res();
            for (int i = 0; i < lanes64; ++i) out.u64[i] = src2.u64[0];
            dst_reg = out;
            return ok_res(state, len, op == 0x19 ? EmulateCategory::AvxFp : EmulateCategory::Avx2Int, "vbroadcastq");
        }
        case 0x1A: case 0x5A: {
            if (!v.L || !m.is_mem) return {};
            if (!read_vec_rm(state, m, len, seg_override, 16, src2)) return fault_res();
            out.u64[0] = src2.u64[0]; out.u64[1] = src2.u64[1];
            out.u64[2] = src2.u64[0]; out.u64[3] = src2.u64[1];
            dst_reg = out;
            return ok_res(state, len, op == 0x1A ? EmulateCategory::AvxFp : EmulateCategory::Avx2Int, "vbroadcast128");
        }
        case 0x78: {
            if (!read_vec_rm(state, m, len, seg_override, 1, src2)) return fault_res();
            for (int i = 0; i < lanes8; ++i) out.u8[i] = src2.u8[0];
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpbroadcastb");
        }
        case 0x79: {
            if (!read_vec_rm(state, m, len, seg_override, 2, src2)) return fault_res();
            for (int i = 0; i < lanes16; ++i) out.u16[i] = src2.u16[0];
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpbroadcastw");
        }

        // VPABSB/W/D (1C/1D/1E)
        case 0x1C: case 0x1D: case 0x1E: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            if (op == 0x1C) { for (int i = 0; i < lanes8; ++i) out.u8[i] = static_cast<uint8_t>(src2.i8[i] < 0 ? -src2.i8[i] : src2.i8[i]); }
            else if (op == 0x1D) { for (int i = 0; i < lanes16; ++i) out.u16[i] = static_cast<uint16_t>(src2.i16[i] < 0 ? -src2.i16[i] : src2.i16[i]); }
            else { for (int i = 0; i < lanes32; ++i) out.u32[i] = (src2.i32[i] < 0) ? (0u - src2.u32[i]) : src2.u32[i]; }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpabs");
        }

        // VPMOVSX* (20..25) & VPMOVZX* (30..35)
        case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25:
        case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: {
            bool sx = (op < 0x30);
            uint8_t kind = op & 0x0Fu;
            size_t rb = 0;
            if (kind == 0) rb = v.L ? 16 : 8;      // BW
            else if (kind == 1) rb = v.L ? 8 : 4;  // BD
            else if (kind == 2) rb = v.L ? 4 : 2;  // BQ
            else if (kind == 3) rb = v.L ? 16 : 8; // WD
            else if (kind == 4) rb = v.L ? 8 : 4;  // WQ
            else rb = v.L ? 16 : 8;                // DQ
            if (!read_vec_rm(state, m, len, seg_override, rb, src2)) return fault_res();
            if (kind == 0) { for (int i = 0; i < lanes16; ++i) out.u16[i] = sx ? static_cast<uint16_t>(static_cast<int16_t>(src2.i8[i])) : src2.u8[i]; }
            else if (kind == 1) { for (int i = 0; i < lanes32; ++i) out.u32[i] = sx ? static_cast<uint32_t>(static_cast<int32_t>(src2.i8[i])) : src2.u8[i]; }
            else if (kind == 2) { for (int i = 0; i < lanes64; ++i) out.u64[i] = sx ? static_cast<uint64_t>(static_cast<int64_t>(src2.i8[i])) : src2.u8[i]; }
            else if (kind == 3) { for (int i = 0; i < lanes32; ++i) out.u32[i] = sx ? static_cast<uint32_t>(static_cast<int32_t>(src2.i16[i])) : src2.u16[i]; }
            else if (kind == 4) { for (int i = 0; i < lanes64; ++i) out.u64[i] = sx ? static_cast<uint64_t>(static_cast<int64_t>(src2.i16[i])) : src2.u16[i]; }
            else { for (int i = 0; i < lanes64; ++i) out.u64[i] = sx ? static_cast<uint64_t>(static_cast<int64_t>(src2.i32[i])) : src2.u32[i]; }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, sx ? "vpmovsx" : "vpmovzx");
        }

        // VPMULDQ (28), VPCMPEQQ (29), VMOVNTDQA (2A), VPACKUSDW (2B)
        case 0x28: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int i = 0; i < lanes64; ++i) out.i64[i] = static_cast<int64_t>(src1.i32[2 * i]) * static_cast<int64_t>(src2.i32[2 * i]);
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpmuldq");
        }
        case 0x29: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int i = 0; i < lanes64; ++i) out.u64[i] = (src1.u64[i] == src2.u64[i]) ? ~0ull : 0ull;
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpcmpeqq");
        }
        case 0x2A: {
            if (!m.is_mem) return {};
            if (!read_vec_rm(state, m, len, seg_override, vbytes, out)) return fault_res();
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vmovntdqa");
        }
        case 0x2B: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                int b16 = h * 8, b32 = h * 4;
                for (int k = 0; k < 4; ++k) {
                    out.u16[b16 + k] = sat_u16(src1.i32[b32 + k]);
                    out.u16[b16 + 4 + k] = sat_u16(src2.i32[b32 + k]);
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpackusdw");
        }

        // VMASKMOVPS/PD (2C/2D load, 2E/2F store), VPMASKMOVD/Q (8C load, 8E store)
        case 0x2C: case 0x2D: case 0x8C: {
            if (!m.is_mem) return {};
            uint64_t ea = finalize_addr(state, m, len, seg_override);
            bool is64 = (op == 0x2D) || (op == 0x8C && v.W != 0);
            if (is64) {
                for (int i = 0; i < lanes64; ++i) {
                    if (src1.u64[i] & (1ull << 63)) {
                        if (!mem_read(ea + static_cast<uint64_t>(i * 8), &out.u64[i], 8)) return fault_res();
                    }
                }
            } else {
                for (int i = 0; i < lanes32; ++i) {
                    if (src1.u32[i] & (1u << 31)) {
                        if (!mem_read(ea + static_cast<uint64_t>(i * 4), &out.u32[i], 4)) return fault_res();
                    }
                }
            }
            dst_reg = out;
            return ok_res(state, len, op == 0x8C ? EmulateCategory::Avx2Int : EmulateCategory::AvxFp, "vmaskmov_ld");
        }
        case 0x2E: case 0x2F: case 0x8E: {
            if (!m.is_mem) return {};
            uint64_t ea = finalize_addr(state, m, len, seg_override);
            bool is64 = (op == 0x2F) || (op == 0x8E && v.W != 0);
            if (is64) {
                for (int i = 0; i < lanes64; ++i) {
                    if (src1.u64[i] & (1ull << 63)) {
                        if (!mem_write(ea + static_cast<uint64_t>(i * 8), &dst_reg.u64[i], 8)) return fault_res();
                    }
                }
            } else {
                for (int i = 0; i < lanes32; ++i) {
                    if (src1.u32[i] & (1u << 31)) {
                        if (!mem_write(ea + static_cast<uint64_t>(i * 4), &dst_reg.u32[i], 4)) return fault_res();
                    }
                }
            }
            return ok_res(state, len, op == 0x8E ? EmulateCategory::Avx2Int : EmulateCategory::AvxFp, "vmaskmov_st");
        }

        // VPCMPGTQ (37), VPMINSB/SD/UW/UD (38..3B), VPMAXSB/SD/UW/UD (3C..3F), VPMULLD (40)
        case 0x37: case 0x38: case 0x39: case 0x3A: case 0x3B:
        case 0x3C: case 0x3D: case 0x3E: case 0x3F: case 0x40: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            switch (op) {
                case 0x37: for (int i = 0; i < lanes64; ++i) out.u64[i] = (src1.i64[i] > src2.i64[i]) ? ~0ull : 0ull; break;
                case 0x38: for (int i = 0; i < lanes8; ++i)  out.i8[i]  = std::min(src1.i8[i], src2.i8[i]); break;
                case 0x39: for (int i = 0; i < lanes32; ++i) out.i32[i] = std::min(src1.i32[i], src2.i32[i]); break;
                case 0x3A: for (int i = 0; i < lanes16; ++i) out.u16[i] = std::min(src1.u16[i], src2.u16[i]); break;
                case 0x3B: for (int i = 0; i < lanes32; ++i) out.u32[i] = std::min(src1.u32[i], src2.u32[i]); break;
                case 0x3C: for (int i = 0; i < lanes8; ++i)  out.i8[i]  = std::max(src1.i8[i], src2.i8[i]); break;
                case 0x3D: for (int i = 0; i < lanes32; ++i) out.i32[i] = std::max(src1.i32[i], src2.i32[i]); break;
                case 0x3E: for (int i = 0; i < lanes16; ++i) out.u16[i] = std::max(src1.u16[i], src2.u16[i]); break;
                case 0x3F: for (int i = 0; i < lanes32; ++i) out.u32[i] = std::max(src1.u32[i], src2.u32[i]); break;
                case 0x40: for (int i = 0; i < lanes32; ++i) out.u32[i] = src1.u32[i] * src2.u32[i]; break;
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, op == 0x40 ? "vpmulld" : "vpminmax");
        }

        // AVX2 Variable Shifts: VPSRLVD/Q (45), VPSRAVD (46), VPSLLVD/Q (47)
        case 0x45: case 0x46: case 0x47: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            if (op == 0x45) {
                if (v.W == 0) { for (int i = 0; i < lanes32; ++i) out.u32[i] = (src2.u32[i] >= 32) ? 0 : (src1.u32[i] >> src2.u32[i]); }
                else { for (int i = 0; i < lanes64; ++i) out.u64[i] = (src2.u64[i] >= 64) ? 0 : (src1.u64[i] >> src2.u64[i]); }
            } else if (op == 0x46) {
                for (int i = 0; i < lanes32; ++i) {
                    uint32_t sh = src2.u32[i] >= 32 ? 31 : src2.u32[i];
                    out.i32[i] = (src1.i32[i] >> sh);
                }
            } else {
                if (v.W == 0) { for (int i = 0; i < lanes32; ++i) out.u32[i] = (src2.u32[i] >= 32) ? 0 : (src1.u32[i] << src2.u32[i]); }
                else { for (int i = 0; i < lanes64; ++i) out.u64[i] = (src2.u64[i] >= 64) ? 0 : (src1.u64[i] << src2.u64[i]); }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpshiftv");
        }

        default:
            return {};
    }
}

// ============================================================================
// VEX Map 3 (0F 3A) Execution: Permutes, Blends, Rounds, Inserts, Extracts, F16C, RORX
// ============================================================================

EmulateResult exec_vex_0f3a(CpuExecState& state, const VexPrefix& v, uint8_t op,
                            const uint8_t* code, size_t max_bytes, size_t off,
                            uint8_t seg_override, bool addr_override) {
    const size_t vbytes = v.L ? 32 : 16;
    const int lanes32 = v.L ? 8 : 4;
    const int lanes64 = v.L ? 4 : 2;
    const int half128 = v.L ? 2 : 1;

    DecodedModRM m = decode_modrm(state, code, max_bytes, off, v.R, v.X, v.B, seg_override, addr_override);
    if (!m.valid) return {};
    size_t len = m.next_off;
    if (len >= max_bytes) return {};
    uint8_t imm = code[len++];

    const YmmReg& src1 = state.ymm[v.vvvv & reg_mask_limit(state)];
    YmmReg& dst_reg = state.ymm[m.reg & reg_mask_limit(state)];
    YmmReg src2 = {};
    YmmReg out = {};

    // BMI2 RORX (F2 0F 3A F0 /r ib)
    if (op == 0xF0 && v.pp == 3) {
        bool is64 = (v.W != 0 && state.is_64bit);
        uint64_t val = 0;
        if (!read_gpr_rm(state, m, len, seg_override, is64 ? 8 : 4, val)) return fault_res();
        uint64_t r = 0;
        if (is64) {
            uint32_t c = imm & 63u;
            r = (c == 0) ? val : ((val >> c) | (val << (64u - c)));
        } else {
            uint32_t v32 = static_cast<uint32_t>(val);
            uint32_t c = imm & 31u;
            r = (c == 0) ? v32 : ((v32 >> c) | (v32 << (32u - c)));
        }
        write_gpr(state, m.reg, r, is64);
        return ok_res(state, len, EmulateCategory::Bmi, "rorx");
    }

    if (v.pp != 1) return {};

    switch (op) {
        // VPERMQ (00), VPERMPD (01)
        case 0x00: case 0x01: {
            if (!v.L || !v.W) return {};
            if (!read_vec_rm(state, m, len, seg_override, 32, src2)) return fault_res();
            for (int i = 0; i < 4; ++i) out.u64[i] = src2.u64[(imm >> (i * 2)) & 3u];
            dst_reg = out;
            return ok_res(state, len, op == 0x00 ? EmulateCategory::Avx2Int : EmulateCategory::AvxFp, op == 0x00 ? "vpermq" : "vpermpd");
        }

        // VPBLENDD (02)
        case 0x02: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int i = 0; i < lanes32; ++i) out.u32[i] = ((imm >> i) & 1u) ? src2.u32[i] : src1.u32[i];
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpblendd");
        }

        // VPERMILPS (04), VPERMILPD (05) imm8
        case 0x04: case 0x05: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                if (op == 0x04) {
                    int b = h * 4;
                    for (int k = 0; k < 4; ++k) out.u32[b + k] = src2.u32[b + ((imm >> (k * 2)) & 3u)];
                } else {
                    int b = h * 2;
                    out.u64[b + 0] = src2.u64[b + ((imm >> (h * 2 + 0)) & 1u)];
                    out.u64[b + 1] = src2.u64[b + ((imm >> (h * 2 + 1)) & 1u)];
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "vpermil_imm");
        }

        // VPERM2F128 (06), VPERM2I128 (46)
        case 0x06: case 0x46: {
            if (!v.L) return {};
            if (!read_vec_rm(state, m, len, seg_override, 32, src2)) return fault_res();
            auto select_lane = [&](uint8_t sel, uint64_t& lo, uint64_t& hi) {
                if (sel & 0x08u) { lo = 0; hi = 0; return; }
                switch (sel & 3u) {
                    case 0: lo = src1.u64[0]; hi = src1.u64[1]; break;
                    case 1: lo = src1.u64[2]; hi = src1.u64[3]; break;
                    case 2: lo = src2.u64[0]; hi = src2.u64[1]; break;
                    case 3: lo = src2.u64[2]; hi = src2.u64[3]; break;
                }
            };
            select_lane(imm & 0x0Fu, out.u64[0], out.u64[1]);
            select_lane((imm >> 4) & 0x0Fu, out.u64[2], out.u64[3]);
            dst_reg = out;
            return ok_res(state, len, op == 0x06 ? EmulateCategory::AvxFp : EmulateCategory::Avx2Int, "vperm2x128");
        }

        // VROUNDPS (08), VROUNDPD (09), VROUNDSS (0A), VROUNDSD (0B)
        case 0x08: case 0x09: case 0x0A: case 0x0B: {
            if (op == 0x08) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes32; ++i) out.f32[i] = apply_round_fp(src2.f32[i], imm, state.mxcsr);
            } else if (op == 0x09) {
                if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
                for (int i = 0; i < lanes64; ++i) out.f64[i] = apply_round_fp(src2.f64[i], imm, state.mxcsr);
            } else if (op == 0x0A) {
                if (!read_vec_rm(state, m, len, seg_override, 4, src2)) return fault_res();
                out = src1; out.f32[0] = apply_round_fp(src2.f32[0], imm, state.mxcsr); zero_ymm_hi(out);
            } else {
                if (!read_vec_rm(state, m, len, seg_override, 8, src2)) return fault_res();
                out = src1; out.f64[0] = apply_round_fp(src2.f64[0], imm, state.mxcsr); zero_ymm_hi(out);
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "vround");
        }

        // VBLENDPS (0C), VBLENDPD (0D), VPBLENDW (0E)
        case 0x0C: case 0x0D: case 0x0E: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            if (op == 0x0C) {
                for (int i = 0; i < lanes32; ++i) out.u32[i] = ((imm >> i) & 1u) ? src2.u32[i] : src1.u32[i];
            } else if (op == 0x0D) {
                for (int i = 0; i < lanes64; ++i) out.u64[i] = ((imm >> i) & 1u) ? src2.u64[i] : src1.u64[i];
            } else {
                for (int h = 0; h < half128; ++h)
                    for (int k = 0; k < 8; ++k)
                        out.u16[h * 8 + k] = ((imm >> k) & 1u) ? src2.u16[h * 8 + k] : src1.u16[h * 8 + k];
            }
            dst_reg = out;
            return ok_res(state, len, op == 0x0E ? EmulateCategory::Avx2Int : EmulateCategory::AvxFp, "vblend");
        }

        // VPALIGNR (0F)
        case 0x0F: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                uint8_t tmp[32];
                std::memcpy(tmp,      src2.u8 + h * 16, 16);
                std::memcpy(tmp + 16, src1.u8 + h * 16, 16);
                for (int k = 0; k < 16; ++k) {
                    int idx = k + static_cast<int>(imm);
                    out.u8[h * 16 + k] = (idx < 32) ? tmp[idx] : 0u;
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpalignr");
        }

        // VPEXTRB (14), VPEXTRW (15), VPEXTRD/Q (16), VEXTRACTPS (17)
        case 0x14: case 0x15: case 0x16: case 0x17: {
            uint64_t val = 0;
            size_t wb = 4;
            if (op == 0x14) { val = dst_reg.u8[imm & 15u]; wb = m.is_mem ? 1 : 4; }
            else if (op == 0x15) { val = dst_reg.u16[imm & 7u]; wb = m.is_mem ? 2 : 4; }
            else if (op == 0x16) {
                if (v.W && state.is_64bit) { val = dst_reg.u64[imm & 1u]; wb = 8; }
                else { val = dst_reg.u32[imm & 3u]; wb = 4; }
            } else { val = dst_reg.u32[imm & 3u]; wb = 4; }
            if (!write_gpr_rm(state, m, len, seg_override, wb, val)) return fault_res();
            return ok_res(state, len, op == 0x17 ? EmulateCategory::AvxFp : EmulateCategory::Avx2Int, "vpextr");
        }

        // VINSERTF128 (18), VINSERTI128 (38)
        case 0x18: case 0x38: {
            if (!v.L) return {};
            if (!read_vec_rm(state, m, len, seg_override, 16, src2)) return fault_res();
            out = src1;
            if (imm & 1u) { out.u64[2] = src2.u64[0]; out.u64[3] = src2.u64[1]; }
            else          { out.u64[0] = src2.u64[0]; out.u64[1] = src2.u64[1]; }
            dst_reg = out;
            return ok_res(state, len, op == 0x18 ? EmulateCategory::AvxFp : EmulateCategory::Avx2Int, "vinsert128");
        }

        // VEXTRACTF128 (19), VEXTRACTI128 (39)
        case 0x19: case 0x39: {
            if (!v.L) return {};
            if (imm & 1u) { out.u64[0] = dst_reg.u64[2]; out.u64[1] = dst_reg.u64[3]; }
            else          { out.u64[0] = dst_reg.u64[0]; out.u64[1] = dst_reg.u64[1]; }
            zero_ymm_hi(out);
            if (!write_vec_rm(state, m, len, seg_override, 16, out, true)) return fault_res();
            return ok_res(state, len, op == 0x19 ? EmulateCategory::AvxFp : EmulateCategory::Avx2Int, "vextract128");
        }

        // F16C: VCVTPS2PH (1D)
        case 0x1D: {
            uint8_t rc = (imm & 4u) ? static_cast<uint8_t>((state.mxcsr >> 13) & 3u) : static_cast<uint8_t>(imm & 3u);
            for (int i = 0; i < lanes32; ++i) out.u16[i] = fp32_to_fp16(dst_reg.f32[i], rc);
            size_t wb = v.L ? 16 : 8;
            if (!write_vec_rm(state, m, len, seg_override, wb, out, true)) return fault_res();
            if (!m.is_mem) {
                YmmReg& r = state.ymm[m.rm & reg_mask_limit(state)];
                if (wb == 8) r.u64[1] = 0;
                zero_ymm_hi(r);
            }
            return ok_res(state, len, EmulateCategory::F16c, "vcvtps2ph");
        }

        // VPINSRB (20), VINSERTPS (21), VPINSRD/Q (22)
        case 0x20: {
            uint64_t val = 0;
            if (!read_gpr_rm(state, m, len, seg_override, m.is_mem ? 1 : 4, val)) return fault_res();
            out = src1; out.u8[imm & 15u] = static_cast<uint8_t>(val); zero_ymm_hi(out);
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, "vpinsrb");
        }
        case 0x21: {
            float fv = 0.0f;
            if (m.is_mem) {
                if (!mem_read(finalize_addr(state, m, len, seg_override), &fv, 4)) return fault_res();
            } else {
                fv = state.ymm[m.rm & reg_mask_limit(state)].f32[(imm >> 6) & 3u];
            }
            out = src1;
            out.f32[(imm >> 4) & 3u] = fv;
            for (int i = 0; i < 4; ++i) if ((imm >> i) & 1u) out.u32[i] = 0;
            zero_ymm_hi(out);
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, "vinsertps");
        }
        case 0x22: {
            bool is64 = (v.W && state.is_64bit);
            uint64_t val = 0;
            if (!read_gpr_rm(state, m, len, seg_override, is64 ? 8 : 4, val)) return fault_res();
            out = src1;
            if (is64) out.u64[imm & 1u] = val;
            else out.u32[imm & 3u] = static_cast<uint32_t>(val);
            zero_ymm_hi(out);
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::Avx2Int, is64 ? "vpinsrq" : "vpinsrd");
        }

        // VDPPS (40), VDPPD (41)
        case 0x40: case 0x41: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            for (int h = 0; h < half128; ++h) {
                if (op == 0x40) {
                    int b = h * 4;
                    float sum = 0.0f;
                    for (int k = 0; k < 4; ++k) if ((imm >> (4 + k)) & 1u) sum += src1.f32[b + k] * src2.f32[b + k];
                    for (int k = 0; k < 4; ++k) out.f32[b + k] = ((imm >> k) & 1u) ? sum : 0.0f;
                } else {
                    int b = h * 2;
                    double sum = 0.0;
                    for (int k = 0; k < 2; ++k) if ((imm >> (4 + k)) & 1u) sum += src1.f64[b + k] * src2.f64[b + k];
                    for (int k = 0; k < 2; ++k) out.f64[b + k] = ((imm >> k) & 1u) ? sum : 0.0;
                }
            }
            dst_reg = out;
            return ok_res(state, len, EmulateCategory::AvxFp, op == 0x40 ? "vdpps" : "vdppd");
        }

        // VBLENDVPS (4A), VBLENDVPD (4B), VPBLENDVB (4C)
        case 0x4A: case 0x4B: case 0x4C: {
            if (!read_vec_rm(state, m, len, seg_override, vbytes, src2)) return fault_res();
            const YmmReg& mvec = state.ymm[(imm >> 4) & reg_mask_limit(state)];
            if (op == 0x4A) {
                for (int i = 0; i < lanes32; ++i) out.u32[i] = (mvec.u32[i] & 0x80000000u) ? src2.u32[i] : src1.u32[i];
            } else if (op == 0x4B) {
                for (int i = 0; i < lanes64; ++i) out.u64[i] = (mvec.u64[i] & (1ull << 63)) ? src2.u64[i] : src1.u64[i];
            } else {
                for (int i = 0; i < (v.L ? 32 : 16); ++i) out.u8[i] = (mvec.u8[i] & 0x80u) ? src2.u8[i] : src1.u8[i];
            }
            dst_reg = out;
            return ok_res(state, len, op == 0x4C ? EmulateCategory::Avx2Int : EmulateCategory::AvxFp, "vblendv");
        }

        default:
            return {};
    }
}

// ============================================================================
// Non-VEX Modern Instructions: XGETBV, POPCNT, LZCNT, TZCNT, MOVBE, CRC32, SSE4.1/4.2/SSSE3
// ============================================================================

EmulateResult exec_legacy_modern(CpuExecState& state, const uint8_t* code, size_t max_bytes) {
    size_t off = 0;
    uint8_t seg_override = 0;
    bool has_66 = false, has_f2 = false, has_f3 = false, addr_override = false;
    uint8_t rex = 0;

    while (off < max_bytes) {
        uint8_t b = code[off];
        if (b == 0x66) { has_66 = true; ++off; }
        else if (b == 0xF2) { has_f2 = true; ++off; }
        else if (b == 0xF3) { has_f3 = true; ++off; }
        else if (b == 0x67) { addr_override = true; ++off; }
        else if (b == 0x26 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x64 || b == 0x65) { seg_override = b; ++off; }
        else break;
    }
    if (state.is_64bit && off < max_bytes && (code[off] & 0xF0u) == 0x40u) {
        rex = code[off++];
    }

    if (off >= max_bytes || code[off] != 0x0F) return {};
    ++off;
    if (off >= max_bytes) return {};

    uint8_t R = (rex >> 2) & 1u;
    uint8_t X = (rex >> 1) & 1u;
    uint8_t B = (rex >> 0) & 1u;
    uint8_t W = (rex >> 3) & 1u;

    uint8_t op2 = code[off++];

    // XGETBV: 0F 01 D0 -> report XCR0 = 0x7 (x87 + SSE + AVX) when ECX == 0
    if (op2 == 0x01 && off < max_bytes && code[off] == 0xD0) {
        ++off;
        uint32_t xcr = static_cast<uint32_t>(state.gpr[1]); // ECX
        if (xcr == 0) {
            state.gpr[0] = 0x07u; // EAX = x87 | SSE | AVX
            state.gpr[2] = 0x00u; // EDX = 0
        } else {
            state.gpr[0] = 0;
            state.gpr[2] = 0;
        }
        return ok_res(state, off, EmulateCategory::System, "xgetbv");
    }

    // POPCNT (F3 0F B8), TZCNT (F3 0F BC), LZCNT (F3 0F BD)
    if (has_f3 && (op2 == 0xB8 || op2 == 0xBC || op2 == 0xBD)) {
        DecodedModRM m = decode_modrm(state, code, max_bytes, off, R, X, B, seg_override, addr_override);
        if (!m.valid) return {};
        size_t len = m.next_off;
        bool is64 = (W != 0 && state.is_64bit);
        bool is16 = (!is64 && has_66);
        size_t gb = is64 ? 8 : (is16 ? 2 : 4);
        uint32_t bits = static_cast<uint32_t>(gb * 8);
        uint64_t val = 0;
        if (!read_gpr_rm(state, m, len, seg_override, gb, val)) return fault_res();

        uint64_t res = 0;
        state.eflags &= ~(FLAG_CF | FLAG_OF | FLAG_SF | FLAG_ZF | FLAG_PF | 0x10u);
        if (op2 == 0xB8) { // POPCNT
            uint64_t tmp = val;
            while (tmp) { tmp &= (tmp - 1); ++res; }
            if (val == 0) state.eflags |= FLAG_ZF;
        } else if (op2 == 0xBC) { // TZCNT
            if (val == 0) { res = bits; state.eflags |= FLAG_CF; }
            else {
                while (((val >> res) & 1ull) == 0) ++res;
                if (res == 0) state.eflags |= FLAG_ZF;
            }
        } else { // LZCNT
            if (val == 0) { res = bits; state.eflags |= FLAG_CF; }
            else {
                uint64_t msb = 1ull << (bits - 1);
                while ((val & msb) == 0) { ++res; msb >>= 1; }
                if (res == 0) state.eflags |= FLAG_ZF;
            }
        }

        if (is16) {
            uint8_t r = m.reg & reg_mask_limit(state);
            state.gpr[r] = (state.gpr[r] & ~0xFFFFull) | (res & 0xFFFFu);
        } else {
            write_gpr(state, m.reg, res, is64);
        }
        return ok_res(state, len, EmulateCategory::Bmi, op2 == 0xB8 ? "popcnt" : (op2 == 0xBC ? "tzcnt" : "lzcnt"));
    }

    // 3-byte opcode map: 0F 38 xx (MOVBE, CRC32, SSE4.1, SSSE3)
    if (op2 == 0x38) {
        if (off >= max_bytes) return {};
        uint8_t op3 = code[off++];
        DecodedModRM m = decode_modrm(state, code, max_bytes, off, R, X, B, seg_override, addr_override);
        if (!m.valid) return {};
        size_t len = m.next_off;

        // CRC32 (F2 0F 38 F0 / F1)
        if (has_f2 && (op3 == 0xF0 || op3 == 0xF1)) {
            int nb = (op3 == 0xF0) ? 1 : ((W && state.is_64bit) ? 8 : (has_66 ? 2 : 4));
            uint64_t val = 0;
            if (!read_gpr_rm(state, m, len, seg_override, static_cast<size_t>(nb), val)) return fault_res();
            uint32_t crc = static_cast<uint32_t>(read_gpr(state, m.reg, false));
            crc = crc32c_bytes(crc, val, nb);
            write_gpr(state, m.reg, crc, W && state.is_64bit);
            return ok_res(state, len, EmulateCategory::Sse4, "crc32");
        }

        // MOVBE (0F 38 F0 load, F1 store, no F2/F3)
        if (!has_f2 && !has_f3 && (op3 == 0xF0 || op3 == 0xF1) && m.is_mem) {
            bool is64 = (W && state.is_64bit);
            bool is16 = (!is64 && has_66);
            size_t gb = is64 ? 8 : (is16 ? 2 : 4);
            if (op3 == 0xF0) {
                uint64_t val = 0;
                if (!read_gpr_rm(state, m, len, seg_override, gb, val)) return fault_res();
                if (is64) val = bswap64(val);
                else if (is16) val = bswap16(static_cast<uint16_t>(val));
                else val = bswap32(static_cast<uint32_t>(val));
                if (is16) {
                    uint8_t r = m.reg & reg_mask_limit(state);
                    state.gpr[r] = (state.gpr[r] & ~0xFFFFull) | (val & 0xFFFFu);
                } else {
                    write_gpr(state, m.reg, val, is64);
                }
            } else {
                uint64_t val = read_gpr(state, m.reg, is64);
                if (is64) val = bswap64(val);
                else if (is16) val = bswap16(static_cast<uint16_t>(val));
                else val = bswap32(static_cast<uint32_t>(val));
                if (!write_gpr_rm(state, m, len, seg_override, gb, val)) return fault_res();
            }
            return ok_res(state, len, EmulateCategory::Bmi, "movbe");
        }

        // Legacy 128-bit SSE4.1/4.2/SSSE3 (66 0F 38 xx) — preserves upper 128 bits of YMM!
        if (has_66 && !has_f2 && !has_f3) {
            // Special implicit-XMM0 blends: PBLENDVB (10), BLENDVPS (14), BLENDVPD (15)
            if (op3 == 0x10 || op3 == 0x14 || op3 == 0x15) {
                YmmReg src2 = {};
                if (!read_vec_rm(state, m, len, seg_override, 16, src2)) return fault_res();
                YmmReg& dst = state.ymm[m.reg & reg_mask_limit(state)];
                const YmmReg& mask = state.ymm[0]; // Implicit XMM0
                if (op3 == 0x10) {
                    for (int i = 0; i < 16; ++i) if (mask.u8[i] & 0x80u) dst.u8[i] = src2.u8[i];
                } else if (op3 == 0x14) {
                    for (int i = 0; i < 4; ++i) if (mask.u32[i] & 0x80000000u) dst.u32[i] = src2.u32[i];
                } else {
                    for (int i = 0; i < 2; ++i) if (mask.u64[i] & (1ull << 63)) dst.u64[i] = src2.u64[i];
                }
                return ok_res(state, len, EmulateCategory::Sse4, "blendv_sse4");
            }

            // Delegate matching 128-bit 0F 38 opcodes (PMULLD, PTEST, PSHUFB, PABSB/W/D, PMOVSX/ZX, PMIN/MAX, PCMPEQQ, PCMPGTQ, etc.)
            // while preserving destination's upper 128 bits (non-VEX SSE rule).
            uint8_t dst_idx = m.reg & reg_mask_limit(state);
            uint64_t saved_hi0 = state.ymm[dst_idx].u64[2];
            uint64_t saved_hi1 = state.ymm[dst_idx].u64[3];
            VexPrefix vp;
            vp.R = R; vp.X = X; vp.B = B; vp.W = W; vp.L = 0; vp.pp = 1; vp.mmmmm = 2; vp.vvvv = dst_idx;
            auto r = exec_vex_0f38(state, vp, op3, code, max_bytes, off, seg_override, addr_override);
            if (r.status == EmulateStatus::Ok) {
                state.ymm[dst_idx].u64[2] = saved_hi0;
                state.ymm[dst_idx].u64[3] = saved_hi1;
                r.category = EmulateCategory::Sse4;
                return r;
            }
        }
        return {};
    }

    // 3-byte opcode map: 0F 3A xx (SSE4.1 ROUNDPS/PD/SS/SD, BLENDPS/PD, PBLENDW, PALIGNR, PEXTR/PINSR, DPPS/DPPD)
    if (op2 == 0x3A && has_66 && !has_f2 && !has_f3) {
        if (off >= max_bytes) return {};
        uint8_t op3 = code[off++];
        DecodedModRM m = decode_modrm(state, code, max_bytes, off, R, X, B, seg_override, addr_override);
        if (!m.valid) return {};
        uint8_t dst_idx = m.reg & reg_mask_limit(state);
        uint64_t saved_hi0 = state.ymm[dst_idx].u64[2];
        uint64_t saved_hi1 = state.ymm[dst_idx].u64[3];
        VexPrefix vp;
        vp.R = R; vp.X = X; vp.B = B; vp.W = W; vp.L = 0; vp.pp = 1; vp.mmmmm = 3; vp.vvvv = dst_idx;
        auto r = exec_vex_0f3a(state, vp, op3, code, max_bytes, off, seg_override, addr_override);
        if (r.status == EmulateStatus::Ok) {
            state.ymm[dst_idx].u64[2] = saved_hi0;
            state.ymm[dst_idx].u64[3] = saved_hi1;
            r.category = EmulateCategory::Sse4;
            return r;
        }
    }

    return {};
}

} // namespace

// ============================================================================
// Public AvxEmulator Entry Points
// ============================================================================

EmulateResult AvxEmulator::emulate_at(CpuExecState& state, const uint8_t* code, size_t max_bytes) {
    if (!code || max_bytes < 2) return {};
    if (max_bytes > 15) max_bytes = 15;

    size_t off = 0;
    uint8_t seg_override = 0;
    bool addr_override = false;

    // Optional segment / address-size prefixes preceding VEX
    while (off < max_bytes) {
        uint8_t b = code[off];
        if (b == 0x26 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x64 || b == 0x65) {
            seg_override = b;
            ++off;
        } else if (b == 0x67) {
            addr_override = true;
            ++off;
        } else {
            break;
        }
    }

    if (off + 2 <= max_bytes) {
        uint8_t lead = code[off];
        // VEX2 (C5 b1 op)
        if (lead == 0xC5 && off + 3 <= max_bytes) {
            uint8_t b1 = code[off + 1];
            if (state.is_64bit || (b1 & 0xC0u) == 0xC0u) {
                VexPrefix v;
                v.R = state.is_64bit ? ((~b1 >> 7) & 1u) : 0u;
                v.X = 0;
                v.B = 0;
                v.W = 0;
                v.mmmmm = 1;
                v.vvvv = static_cast<uint8_t>((~b1 >> 3) & (state.is_64bit ? 0x0Fu : 0x07u));
                v.L = (b1 >> 2) & 1u;
                v.pp = b1 & 3u;
                uint8_t op = code[off + 2];
                return exec_vex_0f(state, v, op, code, max_bytes, off + 3, seg_override, addr_override);
            }
        }
        // VEX3 (C4 b1 b2 op)
        if (lead == 0xC4 && off + 4 <= max_bytes) {
            uint8_t b1 = code[off + 1];
            if (state.is_64bit || (b1 & 0xC0u) == 0xC0u) {
                uint8_t b2 = code[off + 2];
                VexPrefix v;
                v.R = state.is_64bit ? ((~b1 >> 7) & 1u) : 0u;
                v.X = state.is_64bit ? ((~b1 >> 6) & 1u) : 0u;
                v.B = state.is_64bit ? ((~b1 >> 5) & 1u) : 0u;
                v.mmmmm = b1 & 0x1Fu;
                v.W = (b2 >> 7) & 1u;
                v.vvvv = static_cast<uint8_t>((~b2 >> 3) & (state.is_64bit ? 0x0Fu : 0x07u));
                v.L = (b2 >> 2) & 1u;
                v.pp = b2 & 3u;
                uint8_t op = code[off + 3];
                if (v.mmmmm == 1) return exec_vex_0f(state, v, op, code, max_bytes, off + 4, seg_override, addr_override);
                if (v.mmmmm == 2) return exec_vex_0f38(state, v, op, code, max_bytes, off + 4, seg_override, addr_override);
                if (v.mmmmm == 3) return exec_vex_0f3a(state, v, op, code, max_bytes, off + 4, seg_override, addr_override);
                return {};
            }
        }
    }

    // Fallback: Non-VEX modern instructions (XGETBV, POPCNT, LZCNT, TZCNT, MOVBE, CRC32, SSE4.1/4.2/SSSE3)
    return exec_legacy_modern(state, code, max_bytes);
}

EmulateResult AvxEmulator::emulate_live(CpuExecState& state) {
    if (state.rip == 0) return {};
    return emulate_at(state, reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(state.rip)), 15);
}

// ============================================================================
// Static Binary Code ISA Scanner (scans PE executable sections for VEX/FMA/BMI/SSE4)
// ============================================================================

BinaryIsaInfo scan_code_isa(const uint8_t* code, size_t size, bool is_64bit) {
    BinaryIsaInfo info;
    if (!code || size < 4) return info;

    uint32_t vzeroupper_hits = 0;
    uint32_t vex128_hits = 0;
    uint32_t vex256_hits = 0;
    uint32_t avx2_hits = 0;
    uint32_t fma_hits = 0;
    uint32_t bmi_hits = 0;
    uint32_t f16c_hits = 0;
    uint32_t sse4_hits = 0;

    // Limit scan to first 8 MB of executable code per binary to keep scans sub-millisecond
    const size_t limit = std::min(size, static_cast<size_t>(8 * 1024 * 1024));

    auto is_valid_vex_opcode = [](uint8_t map, uint8_t pp, uint8_t op, bool L,
                                  bool& is_avx2, bool& is_fma, bool& is_bmi, bool& is_f16c) -> bool {
        is_avx2 = is_fma = is_bmi = is_f16c = false;
        if (map == 1) {
            if (op == 0x77 && pp == 0) return true; // vzeroupper / vzeroall
            if (op == 0x10 || op == 0x11 || op == 0x28 || op == 0x29 ||
                op == 0x51 || op == 0x54 || op == 0x55 || op == 0x56 || op == 0x57 ||
                op == 0x58 || op == 0x59 || op == 0x5A || op == 0x5B || op == 0x5C ||
                op == 0x5D || op == 0x5E || op == 0x5F || op == 0xC2 || op == 0xC6 ||
                op == 0x2E || op == 0x2F) {
                return true;
            }
            if ((pp == 1 || pp == 2) && (op == 0x6F || op == 0x7F)) return true;
            if (pp == 1 && (op == 0xDB || op == 0xDF || op == 0xEB || op == 0xEF ||
                            op == 0xFE || op == 0xFA || op == 0x74 || op == 0x75 || op == 0x76 ||
                            op == 0xD4 || op == 0xFC || op == 0xFD || op == 0x70)) {
                if (L) is_avx2 = true;
                return true;
            }
            return false;
        }
        if (map == 2) {
            if (pp == 1 && ((op >= 0x96 && op <= 0x9F) || (op >= 0xA6 && op <= 0xAF) || (op >= 0xB6 && op <= 0xBF))) {
                is_fma = true;
                return true;
            }
            if (op == 0xF2 || op == 0xF3 || op == 0xF5 || op == 0xF6 || op == 0xF7) {
                is_bmi = true;
                return true;
            }
            if (pp == 1 && op == 0x13) { is_f16c = true; return true; }
            if (pp == 1 && (op == 0x16 || op == 0x36 || op == 0x45 || op == 0x46 || op == 0x47 ||
                            op == 0x58 || op == 0x59 || op == 0x5A || op == 0x78 || op == 0x79 ||
                            (op >= 0x90 && op <= 0x93))) {
                is_avx2 = true;
                return true;
            }
            if (pp == 1 && (op == 0x18 || op == 0x19 || op == 0x1A || op == 0x00 || op == 0x40 || op == 0x17)) {
                if (L && (op == 0x00 || op == 0x40)) is_avx2 = true;
                return true;
            }
            return false;
        }
        if (map == 3) {
            if (op == 0xF0 && pp == 3) { is_bmi = true; return true; }
            if (pp == 1 && op == 0x1D) { is_f16c = true; return true; }
            if (pp == 1 && (op == 0x00 || op == 0x01 || op == 0x02 || op == 0x38 || op == 0x39 || op == 0x46)) {
                is_avx2 = true;
                return true;
            }
            if (pp == 1 && (op == 0x06 || op == 0x18 || op == 0x19 || op == 0x0C || op == 0x0D || op == 0x0F)) {
                return true;
            }
            return false;
        }
        return false;
    };

    for (size_t i = 0; i + 4 <= limit; ++i) {
        uint8_t b = code[i];
        if (b == 0xC5) {
            uint8_t b1 = code[i + 1];
            uint8_t op = code[i + 2];
            // Exact VZEROUPPER (C5 F8 77) / VZEROALL (C5 FC 77)
            if ((b1 == 0xF8 || b1 == 0xFC) && op == 0x77) {
                ++vzeroupper_hits;
                ++vex128_hits;
                i += 2;
                continue;
            }
            if (!is_64bit && (b1 & 0xC0u) != 0xC0u) continue;
            bool L = ((b1 >> 2) & 1u) != 0;
            uint8_t pp = b1 & 3u;
            bool is_a2 = false, is_fma = false, is_bmi = false, is_f16 = false;
            if (is_valid_vex_opcode(1, pp, op, L, is_a2, is_fma, is_bmi, is_f16)) {
                // Validate plausible ModRM byte follows
                uint8_t modrm = code[i + 3];
                if (modrm != 0x00 || op == 0x10 || op == 0x11) {
                    if (L) ++vex256_hits; else ++vex128_hits;
                    if (is_a2) ++avx2_hits;
                    i += 3;
                }
            }
        } else if (b == 0xC4 && i + 5 <= limit) {
            uint8_t b1 = code[i + 1];
            uint8_t b2 = code[i + 2];
            uint8_t map = b1 & 0x1Fu;
            if (map < 1 || map > 3) continue;
            if (!is_64bit && (b1 & 0xE0u) != 0xE0u) continue;
            uint8_t op = code[i + 3];
            bool L = ((b2 >> 2) & 1u) != 0;
            uint8_t pp = b2 & 3u;
            bool is_a2 = false, is_fma = false, is_bmi = false, is_f16 = false;
            if (is_valid_vex_opcode(map, pp, op, L, is_a2, is_fma, is_bmi, is_f16)) {
                if (L) ++vex256_hits; else ++vex128_hits;
                if (is_a2) ++avx2_hits;
                if (is_fma) ++fma_hits;
                if (is_bmi) ++bmi_hits;
                if (is_f16) ++f16c_hits;
                i += 4;
            }
        } else if (b == 0x66 && i + 5 <= limit && code[i + 1] == 0x0F &&
                   (code[i + 2] == 0x38 || code[i + 2] == 0x3A)) {
            uint8_t op3 = code[i + 3];
            if ((code[i + 2] == 0x38 && (op3 == 0x40 || op3 == 0x17 || op3 == 0x29 || op3 == 0x39 || op3 == 0x3D)) ||
                (code[i + 2] == 0x3A && (op3 == 0x08 || op3 == 0x09 || op3 == 0x0C || op3 == 0x0D || op3 == 0x40))) {
                ++sse4_hits;
                i += 4;
            }
        }
    }

    // Require strong signal (VZEROUPPER signature or multiple valid VEX instructions) to eliminate false positives
    uint32_t total_vex = vex128_hits + vex256_hits;
    info.vex_instruction_count = total_vex;
    info.vex256_instruction_count = vex256_hits;
    info.fma_instruction_count = fma_hits;
    info.bmi_instruction_count = bmi_hits;

    bool strong_avx = (vzeroupper_hits >= 1) || (total_vex >= 8 && vex256_hits >= 2) || (total_vex >= 16);
    if (strong_avx) {
        info.uses_avx = true;
        if (avx2_hits >= 1) info.uses_avx2 = true;
        if (fma_hits >= 1) info.uses_fma = true;
        if (f16c_hits >= 1) info.uses_f16c = true;
    }
    if (bmi_hits >= 4 || (strong_avx && bmi_hits >= 1)) {
        info.uses_bmi = true;
    }
    if (sse4_hits >= 4) {
        info.uses_sse4 = true;
    }
    return info;
}

// ============================================================================
// Built-in Comprehensive Self-Test (runs identically on SSE or AVX2 CPUs!)
// ============================================================================

bool AvxEmulator::run_self_test(std::string* report_out) {
    std::ostringstream oss;
    int passed = 0, failed = 0;
    auto check = [&](bool cond, const char* name) {
        if (cond) { ++passed; oss << "  [PASS] " << name << "\n"; }
        else      { ++failed; oss << "  [FAIL] " << name << "\n"; }
    };

    // 1. AVX 256-bit VADDPS ymm0, ymm1, ymm2  (C5 F4 58 C2)
    {
        CpuExecState s; s.is_64bit = true;
        for (int i = 0; i < 8; ++i) { s.ymm[1].f32[i] = static_cast<float>(i + 1); s.ymm[2].f32[i] = 10.0f * (i + 1); }
        const uint8_t insn[] = {0xC5, 0xF4, 0x58, 0xC2};
        auto r = emulate_at(s, insn, sizeof(insn));
        bool ok = (r.status == EmulateStatus::Ok && r.length == 4 && s.rip == 4);
        for (int i = 0; i < 8; ++i) ok = ok && (std::fabs(s.ymm[0].f32[i] - 11.0f * (i + 1)) < 1e-5f);
        check(ok, "AVX 256-bit VADDPS ymm0, ymm1, ymm2");
    }

    // 2. AVX 128-bit VSUBPS xmm0, xmm1, xmm2 zeroes upper 128 bits! (C5 F0 5C C2)
    {
        CpuExecState s; s.is_64bit = true;
        s.ymm[0].u64[2] = 0xDEADBEEFCAFEBABEull; s.ymm[0].u64[3] = 0x1122334455667788ull;
        for (int i = 0; i < 4; ++i) { s.ymm[1].f32[i] = 20.0f + i; s.ymm[2].f32[i] = 5.0f; }
        const uint8_t insn[] = {0xC5, 0xF0, 0x5C, 0xC2};
        auto r = emulate_at(s, insn, sizeof(insn));
        bool ok = (r.status == EmulateStatus::Ok && s.ymm[0].f32[0] == 15.0f && s.ymm[0].f32[3] == 18.0f &&
                   s.ymm[0].u64[2] == 0 && s.ymm[0].u64[3] == 0);
        check(ok, "AVX 128-bit VSUBPS + upper-128 YMM zeroing invariant");
    }

    // 3. FMA3 256-bit VFMADD213PS ymm0, ymm1, ymm2 (C4 E2 75 A8 C2) -> ymm0 = ymm1 * ymm0 + ymm2
    {
        CpuExecState s; s.is_64bit = true;
        for (int i = 0; i < 8; ++i) { s.ymm[0].f32[i] = 2.0f; s.ymm[1].f32[i] = static_cast<float>(i + 1); s.ymm[2].f32[i] = 0.5f; }
        const uint8_t insn[] = {0xC4, 0xE2, 0x75, 0xA8, 0xC2};
        auto r = emulate_at(s, insn, sizeof(insn));
        bool ok = (r.status == EmulateStatus::Ok && r.category == EmulateCategory::Fma3);
        for (int i = 0; i < 8; ++i) ok = ok && (std::fabs(s.ymm[0].f32[i] - (2.0f * (i + 1) + 0.5f)) < 1e-5f);
        check(ok, "FMA3 256-bit VFMADD213PS ymm0, ymm1, ymm2");
    }

    // 4. AVX2 256-bit integer VPADDD ymm3, ymm1, ymm2 (C5 F5 FE DA) & VPMULLD ymm4, ymm1, ymm2 (C4 E2 75 40 E2)
    {
        CpuExecState s; s.is_64bit = true;
        for (int i = 0; i < 8; ++i) { s.ymm[1].i32[i] = (i + 1) * 3; s.ymm[2].i32[i] = 100 + i; }
        const uint8_t i_add[] = {0xC5, 0xF5, 0xFE, 0xDA};
        const uint8_t i_mul[] = {0xC4, 0xE2, 0x75, 0x40, 0xE2};
        auto r1 = emulate_at(s, i_add, sizeof(i_add));
        auto r2 = emulate_at(s, i_mul, sizeof(i_mul));
        bool ok = (r1.status == EmulateStatus::Ok && r2.status == EmulateStatus::Ok);
        for (int i = 0; i < 8; ++i) {
            ok = ok && (s.ymm[3].i32[i] == (i + 1) * 3 + 100 + i);
            ok = ok && (s.ymm[4].i32[i] == (i + 1) * 3 * (100 + i));
        }
        check(ok, "AVX2 256-bit VPADDD & VPMULLD");
    }

    // 5. AVX2 Variable Shift VPSLLVD ymm0, ymm1, ymm2 (C4 E2 75 47 C2) & Cross-lane VPERMD ymm3, ymm1, ymm2 (C4 E2 75 36 DA)
    {
        CpuExecState s; s.is_64bit = true;
        for (int i = 0; i < 8; ++i) { s.ymm[1].u32[i] = 1u; s.ymm[2].u32[i] = static_cast<uint32_t>(i); }
        const uint8_t i_shl[] = {0xC4, 0xE2, 0x75, 0x47, 0xC2};
        auto r1 = emulate_at(s, i_shl, sizeof(i_shl));
        bool ok = (r1.status == EmulateStatus::Ok);
        for (int i = 0; i < 8; ++i) ok = ok && (s.ymm[0].u32[i] == (1u << i));

        // VPERMD reverse 8 lanes: ymm1 = {7,6,5,4,3,2,1,0}, ymm2 = {10..80}
        for (int i = 0; i < 8; ++i) { s.ymm[1].u32[i] = static_cast<uint32_t>(7 - i); s.ymm[2].u32[i] = static_cast<uint32_t>((i + 1) * 10); }
        const uint8_t i_perm[] = {0xC4, 0xE2, 0x75, 0x36, 0xDA};
        auto r2 = emulate_at(s, i_perm, sizeof(i_perm));
        ok = ok && (r2.status == EmulateStatus::Ok);
        for (int i = 0; i < 8; ++i) ok = ok && (s.ymm[3].u32[i] == static_cast<uint32_t>((8 - i) * 10));
        check(ok, "AVX2 256-bit VPSLLVD & cross-lane VPERMD");
    }

    // 6. AVX2 VPGATHERDD ymm0, [rax + ymm1*4], ymm2 (C4 E2 6D 90 04 88)
    {
        uint32_t table[16];
        for (int i = 0; i < 16; ++i) table[i] = 0xA000u + static_cast<uint32_t>(i * 17);
        CpuExecState s; s.is_64bit = true;
        s.gpr[0] = reinterpret_cast<uintptr_t>(table); // RAX
        for (int i = 0; i < 8; ++i) {
            s.ymm[0].u32[i] = 0x7777u;
            s.ymm[1].u32[i] = static_cast<uint32_t>(15 - i * 2); // indices 15,13,11,9,7,5,3,1
            s.ymm[2].u32[i] = (i & 1) ? 0x80000000u : 0x00000000u; // gather odd lanes only
        }
        const uint8_t insn[] = {0xC4, 0xE2, 0x6D, 0x90, 0x04, 0x88};
        auto r = emulate_at(s, insn, sizeof(insn));
        bool ok = (r.status == EmulateStatus::Ok && r.length == 6);
        for (int i = 0; i < 8; ++i) {
            uint32_t exp = (i & 1) ? table[15 - i * 2] : 0x7777u;
            ok = ok && (s.ymm[0].u32[i] == exp) && (s.ymm[2].u32[i] == 0);
        }
        check(ok, "AVX2 VPGATHERDD with VSIB scale*4 & lane mask");
    }

    // 7. F16C VCVTPS2PH -> VCVTPH2PS roundtrip (256-bit)
    {
        CpuExecState s; s.is_64bit = true;
        const float vals[8] = {0.0f, 1.0f, -2.5f, 3.25f, 100.0f, -0.125f, 65504.0f, 0.5f};
        for (int i = 0; i < 8; ++i) s.ymm[0].f32[i] = vals[i];
        // VCVTPS2PH xmm1, ymm0, 0 (C4 E3 7D 1D C1 00)
        const uint8_t i_to16[] = {0xC4, 0xE3, 0x7D, 0x1D, 0xC1, 0x00};
        // VCVTPH2PS ymm2, xmm1 (C4 E2 7D 13 D1)
        const uint8_t i_to32[] = {0xC4, 0xE2, 0x7D, 0x13, 0xD1};
        auto r1 = emulate_at(s, i_to16, sizeof(i_to16));
        auto r2 = emulate_at(s, i_to32, sizeof(i_to32));
        bool ok = (r1.status == EmulateStatus::Ok && r2.status == EmulateStatus::Ok);
        for (int i = 0; i < 8; ++i) ok = ok && (std::fabs(s.ymm[2].f32[i] - vals[i]) < 1e-3f);
        check(ok, "F16C 256-bit VCVTPS2PH <-> VCVTPH2PS roundtrip");
    }

    // 8. BMI1/BMI2: ANDN, BLSR, PDEP, PEXT, SHLX, RORX, POPCNT, LZCNT, TZCNT
    {
        CpuExecState s; s.is_64bit = true;
        s.gpr[1] = 0x0F0F0F0Full; // RCX
        s.gpr[2] = 0xFFFFFFFFull; // RDX
        // ANDN eax, ecx, edx (C4 E2 70 F2 C2)
        const uint8_t i_andn[] = {0xC4, 0xE2, 0x70, 0xF2, 0xC2};
        auto r1 = emulate_at(s, i_andn, sizeof(i_andn));
        bool ok = (r1.status == EmulateStatus::Ok && s.gpr[0] == 0xF0F0F0F0ull);

        // PEXT eax, ecx, edx (C4 E2 72 F5 C2): src=0x0F0F0F0F, mask=0x00FF00FF -> 0x0F0F
        s.gpr[2] = 0x00FF00FFull;
        const uint8_t i_pext[] = {0xC4, 0xE2, 0x72, 0xF5, 0xC2};
        auto r2 = emulate_at(s, i_pext, sizeof(i_pext));
        ok = ok && (r2.status == EmulateStatus::Ok && s.gpr[0] == 0x0F0Full);

        // PDEP ebx, eax, edx (C4 E2 7B F5 DA): src=0x0F0F, mask=0x00FF00FF -> 0x000F000F
        const uint8_t i_pdep[] = {0xC4, 0xE2, 0x7B, 0xF5, 0xDA};
        auto r3 = emulate_at(s, i_pdep, sizeof(i_pdep));
        ok = ok && (r3.status == EmulateStatus::Ok && s.gpr[3] == 0x000F000Full);

        // RORX eax, ecx, 4 (C4 E3 7B F0 C1 04)
        const uint8_t i_rorx[] = {0xC4, 0xE3, 0x7B, 0xF0, 0xC1, 0x04};
        auto r4 = emulate_at(s, i_rorx, sizeof(i_rorx));
        ok = ok && (r4.status == EmulateStatus::Ok && s.gpr[0] == 0xF0F0F0F0ull);

        // POPCNT eax, ecx (F3 0F B8 C1) -> 16 bits set in 0x0F0F0F0F
        const uint8_t i_pop[] = {0xF3, 0x0F, 0xB8, 0xC1};
        auto r5 = emulate_at(s, i_pop, sizeof(i_pop));
        ok = ok && (r5.status == EmulateStatus::Ok && s.gpr[0] == 16);

        // TZCNT eax, ebx (F3 0F BC C3) -> ebx=0x000F000F -> 0
        s.gpr[3] = 0x00100000ull;
        const uint8_t i_tz[] = {0xF3, 0x0F, 0xBC, 0xC3};
        auto r6 = emulate_at(s, i_tz, sizeof(i_tz));
        ok = ok && (r6.status == EmulateStatus::Ok && s.gpr[0] == 20);
        check(ok, "BMI1/BMI2 (ANDN, PEXT, PDEP, RORX) + POPCNT + TZCNT");
    }

    // 9. XGETBV (0F 01 D0) + VZEROUPPER (C5 F8 77) + SSE4.2 CRC32 (F2 0F 38 F1 C1)
    {
        CpuExecState s; s.is_64bit = true;
        s.gpr[1] = 0; // ECX = 0
        const uint8_t i_xgetbv[] = {0x0F, 0x01, 0xD0};
        auto r1 = emulate_at(s, i_xgetbv, sizeof(i_xgetbv));
        bool ok = (r1.status == EmulateStatus::Ok && s.gpr[0] == 0x07u && s.gpr[2] == 0);

        s.ymm[3].u64[2] = 0x123456789ABCDEF0ull;
        const uint8_t i_vzu[] = {0xC5, 0xF8, 0x77};
        auto r2 = emulate_at(s, i_vzu, sizeof(i_vzu));
        ok = ok && (r2.status == EmulateStatus::Ok && s.ymm[3].u64[2] == 0);

        s.gpr[0] = 0; s.gpr[1] = 0x34333231u; // "1234"
        const uint8_t i_crc[] = {0xF2, 0x0F, 0x38, 0xF1, 0xC1};
        auto r3 = emulate_at(s, i_crc, sizeof(i_crc));
        ok = ok && (r3.status == EmulateStatus::Ok && s.gpr[0] != 0);
        check(ok, "XGETBV (OSXSAVE AVX state) + VZEROUPPER + SSE4.2 CRC32");
    }

    // 10. Memory addressing: VMOVUPS ymm0, [rax + rcx*4 + 16] + 32-bit x86 VADDPS
    {
        alignas(32) float buf[16] = {};
        for (int i = 0; i < 16; ++i) buf[i] = static_cast<float>(i * 2 + 1);
        CpuExecState s; s.is_64bit = true;
        s.gpr[0] = reinterpret_cast<uintptr_t>(buf); // RAX
        s.gpr[1] = 2; // RCX -> offset = 2*4 + 16 = 24 bytes = buf[6..13]
        // VMOVUPS ymm0, [rax + rcx*4 + 16] -> C5 FC 10 44 88 10
        const uint8_t i_ld[] = {0xC5, 0xFC, 0x10, 0x44, 0x88, 0x10};
        auto r1 = emulate_at(s, i_ld, sizeof(i_ld));
        bool ok = (r1.status == EmulateStatus::Ok && r1.length == 6);
        for (int i = 0; i < 8; ++i) ok = ok && (s.ymm[0].f32[i] == buf[6 + i]);

        // 32-bit mode VADDPS ymm0, ymm1, ymm2
        CpuExecState s32; s32.is_64bit = false;
        for (int i = 0; i < 8; ++i) { s32.ymm[1].f32[i] = 1.5f; s32.ymm[2].f32[i] = 2.5f; }
        const uint8_t i_32[] = {0xC5, 0xF4, 0x58, 0xC2};
        auto r2 = emulate_at(s32, i_32, sizeof(i_32));
        ok = ok && (r2.status == EmulateStatus::Ok && s32.ymm[0].f32[7] == 4.0f);
        check(ok, "Memory SIB+disp8 VMOVUPS load & 32-bit x86 AVX decode");
    }

    oss << "Self-test summary: " << passed << " passed, " << failed << " failed\n";
    if (report_out) *report_out = oss.str();
    return failed == 0;
}

// ============================================================================
// Windows Vectored Exception Handler (VEH) Runtime Controller
// ============================================================================

#ifdef _WIN32

namespace {

// Per-thread upper 128-bit YMM register lanes (bits [255:128] of YMM0..YMM15)
thread_local uint8_t t_ymm_hi[16][16] = {};
thread_local int t_veh_depth = 0;

std::atomic<uint64_t> g_st_total{0};
std::atomic<uint64_t> g_st_avxfp{0};
std::atomic<uint64_t> g_st_avx2{0};
std::atomic<uint64_t> g_st_fma{0};
std::atomic<uint64_t> g_st_bmi{0};
std::atomic<uint64_t> g_st_f16c{0};
std::atomic<uint64_t> g_st_sse4{0};
std::atomic<uint64_t> g_st_sys{0};
std::atomic<uint64_t> g_st_unsup{0};

using PfnAddVectoredExceptionHandler = PVOID(WINAPI*)(ULONG, PVECTORED_EXCEPTION_HANDLER);
using PfnRemoveVectoredExceptionHandler = ULONG(WINAPI*)(PVOID);

void context_to_state(const CONTEXT* ctx, CpuExecState& s) {
    s = CpuExecState{};
#if defined(_WIN64)
    s.is_64bit = true;
    s.gpr[0]  = ctx->Rax; s.gpr[1]  = ctx->Rcx; s.gpr[2]  = ctx->Rdx; s.gpr[3]  = ctx->Rbx;
    s.gpr[4]  = ctx->Rsp; s.gpr[5]  = ctx->Rbp; s.gpr[6]  = ctx->Rsi; s.gpr[7]  = ctx->Rdi;
    s.gpr[8]  = ctx->R8;  s.gpr[9]  = ctx->R9;  s.gpr[10] = ctx->R10; s.gpr[11] = ctx->R11;
    s.gpr[12] = ctx->R12; s.gpr[13] = ctx->R13; s.gpr[14] = ctx->R14; s.gpr[15] = ctx->R15;
    s.rip     = ctx->Rip;
    s.eflags  = ctx->EFlags;
    s.mxcsr   = ctx->MxCsr;
    s.gs_base = reinterpret_cast<uintptr_t>(NtCurrentTeb());
    for (int i = 0; i < 16; ++i) {
        std::memcpy(s.ymm[i].u8,      &ctx->FltSave.XmmRegisters[i], 16);
        std::memcpy(s.ymm[i].u8 + 16, t_ymm_hi[i], 16);
    }
#else
    s.is_64bit = false;
    s.gpr[0] = ctx->Eax; s.gpr[1] = ctx->Ecx; s.gpr[2] = ctx->Edx; s.gpr[3] = ctx->Ebx;
    s.gpr[4] = ctx->Esp; s.gpr[5] = ctx->Ebp; s.gpr[6] = ctx->Esi; s.gpr[7] = ctx->Edi;
    s.rip    = ctx->Eip;
    s.eflags = ctx->EFlags;
    s.fs_base = reinterpret_cast<uintptr_t>(NtCurrentTeb());
    // FXSAVE area in x86 CONTEXT::ExtendedRegisters: MXCSR at offset 24, XMM0..7 at offset 160 (0xA0)
    if ((ctx->ContextFlags & CONTEXT_EXTENDED_REGISTERS) == CONTEXT_EXTENDED_REGISTERS) {
        std::memcpy(&s.mxcsr, ctx->ExtendedRegisters + 24, 4);
        for (int i = 0; i < 8; ++i) {
            std::memcpy(s.ymm[i].u8,      ctx->ExtendedRegisters + 160 + i * 16, 16);
            std::memcpy(s.ymm[i].u8 + 16, t_ymm_hi[i], 16);
        }
    }
#endif
}

void state_to_context(const CpuExecState& s, CONTEXT* ctx) {
#if defined(_WIN64)
    ctx->Rax = s.gpr[0];  ctx->Rcx = s.gpr[1];  ctx->Rdx = s.gpr[2];  ctx->Rbx = s.gpr[3];
    ctx->Rsp = s.gpr[4];  ctx->Rbp = s.gpr[5];  ctx->Rsi = s.gpr[6];  ctx->Rdi = s.gpr[7];
    ctx->R8  = s.gpr[8];  ctx->R9  = s.gpr[9];  ctx->R10 = s.gpr[10]; ctx->R11 = s.gpr[11];
    ctx->R12 = s.gpr[12]; ctx->R13 = s.gpr[13]; ctx->R14 = s.gpr[14]; ctx->R15 = s.gpr[15];
    ctx->Rip    = s.rip;
    ctx->EFlags = s.eflags;
    ctx->MxCsr  = s.mxcsr;
    for (int i = 0; i < 16; ++i) {
        std::memcpy(&ctx->FltSave.XmmRegisters[i], s.ymm[i].u8, 16);
        std::memcpy(t_ymm_hi[i], s.ymm[i].u8 + 16, 16);
    }
#else
    ctx->Eax = static_cast<DWORD>(s.gpr[0]); ctx->Ecx = static_cast<DWORD>(s.gpr[1]);
    ctx->Edx = static_cast<DWORD>(s.gpr[2]); ctx->Ebx = static_cast<DWORD>(s.gpr[3]);
    ctx->Esp = static_cast<DWORD>(s.gpr[4]); ctx->Ebp = static_cast<DWORD>(s.gpr[5]);
    ctx->Esi = static_cast<DWORD>(s.gpr[6]); ctx->Edi = static_cast<DWORD>(s.gpr[7]);
    ctx->Eip    = static_cast<DWORD>(s.rip);
    ctx->EFlags = s.eflags;
    if ((ctx->ContextFlags & CONTEXT_EXTENDED_REGISTERS) == CONTEXT_EXTENDED_REGISTERS) {
        std::memcpy(ctx->ExtendedRegisters + 24, &s.mxcsr, 4);
        for (int i = 0; i < 8; ++i) {
            std::memcpy(ctx->ExtendedRegisters + 160 + i * 16, s.ymm[i].u8, 16);
            std::memcpy(t_ymm_hi[i], s.ymm[i].u8 + 16, 16);
        }
    }
#endif
}

LONG CALLBACK fr_avx_veh_handler(EXCEPTION_POINTERS* ep) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_ILLEGAL_INSTRUCTION) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (t_veh_depth > 0) return EXCEPTION_CONTINUE_SEARCH;

    ++t_veh_depth;
    CpuExecState state;
    context_to_state(ep->ContextRecord, state);
    EmulateResult res = AvxEmulator::emulate_live(state);
    if (res.status == EmulateStatus::Ok) {
        state_to_context(state, ep->ContextRecord);
        g_st_total.fetch_add(1, std::memory_order_relaxed);
        switch (res.category) {
            case EmulateCategory::AvxFp:   g_st_avxfp.fetch_add(1, std::memory_order_relaxed); break;
            case EmulateCategory::Avx2Int: g_st_avx2.fetch_add(1, std::memory_order_relaxed); break;
            case EmulateCategory::Fma3:    g_st_fma.fetch_add(1, std::memory_order_relaxed); break;
            case EmulateCategory::Bmi:     g_st_bmi.fetch_add(1, std::memory_order_relaxed); break;
            case EmulateCategory::F16c:    g_st_f16c.fetch_add(1, std::memory_order_relaxed); break;
            case EmulateCategory::Sse4:    g_st_sse4.fetch_add(1, std::memory_order_relaxed); break;
            case EmulateCategory::System:  g_st_sys.fetch_add(1, std::memory_order_relaxed); break;
            default: break;
        }
        --t_veh_depth;
        return EXCEPTION_CONTINUE_EXECUTION;
    }

    uint64_t unsup = g_st_unsup.fetch_add(1, std::memory_order_relaxed) + 1;
    if (unsup <= 8) {
        const auto* ip = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(state.rip));
        log_msg(LogLevel::Warn, "cpu_isa",
                "Unsupported #UD at 0x%llX: %02X %02X %02X %02X %02X %02X",
                static_cast<unsigned long long>(state.rip),
                ip[0], ip[1], ip[2], ip[3], ip[4], ip[5]);
    }
    --t_veh_depth;
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

CpuIsaRedirect& CpuIsaRedirect::instance() {
    static CpuIsaRedirect inst;
    return inst;
}

bool CpuIsaRedirect::install(CpuIsaRedirectMode mode) {
    if (active_) return true;
    mode_ = mode;
    host_caps_ = detect_host_cpu_isa();

    if (mode == CpuIsaRedirectMode::Off) {
        return false;
    }
    if (mode == CpuIsaRedirectMode::Auto && !host_caps_.needs_avx_redirect()) {
        log_msg(LogLevel::Debug, "cpu_isa",
                "Host CPU already supports AVX/AVX2/FMA/BMI (%s); AVX-to-SSE redirect idle",
                host_caps_.summary().c_str());
        return false;
    }

    HMODULE hk32 = GetModuleHandleW(L"kernel32.dll");
    if (!hk32) return false;
    auto pAddVeh = reinterpret_cast<PfnAddVectoredExceptionHandler>(
        GetProcAddress(hk32, "AddVectoredExceptionHandler"));
    if (!pAddVeh) {
        log_msg(LogLevel::Warn, "cpu_isa", "AddVectoredExceptionHandler unavailable on this OS");
        return false;
    }

    veh_handle_ = pAddVeh(1, &fr_avx_veh_handler);
    if (!veh_handle_) {
        log_msg(LogLevel::Error, "cpu_isa", "Failed to register AVX-to-SSE VEH handler");
        return false;
    }

    active_ = true;
    spoofing_ = (mode == CpuIsaRedirectMode::EmulateAndSpoof);
    log_msg(LogLevel::Info, "cpu_isa",
            "AVX/AVX2-to-SSE Redirect armed (mode=%s, host_cpu=\"%s\", host_isa=[%s])",
            to_string(mode), host_caps_.brand.c_str(), host_caps_.summary().c_str());
    return true;
}

void CpuIsaRedirect::uninstall() {
    if (!active_) return;
    active_ = false;
    spoofing_ = false;

    if (veh_handle_) {
        HMODULE hk32 = GetModuleHandleW(L"kernel32.dll");
        if (hk32) {
            auto pRemVeh = reinterpret_cast<PfnRemoveVectoredExceptionHandler>(
                GetProcAddress(hk32, "RemoveVectoredExceptionHandler"));
            if (pRemVeh) pRemVeh(veh_handle_);
        }
        veh_handle_ = nullptr;
    }

    auto st = stats();
    if (st.total_emulated > 0 || st.unsupported > 0) {
        log_msg(LogLevel::Info, "cpu_isa",
                "AVX/AVX2-to-SSE Redirect stats: total=%llu (avx_fp=%llu, avx2_int=%llu, fma3=%llu, bmi=%llu, f16c=%llu, sse4=%llu, sys=%llu, unsupported=%llu)",
                static_cast<unsigned long long>(st.total_emulated),
                static_cast<unsigned long long>(st.avx_fp),
                static_cast<unsigned long long>(st.avx2_int),
                static_cast<unsigned long long>(st.fma3),
                static_cast<unsigned long long>(st.bmi),
                static_cast<unsigned long long>(st.f16c),
                static_cast<unsigned long long>(st.sse4),
                static_cast<unsigned long long>(st.system),
                static_cast<unsigned long long>(st.unsupported));
    }
}

CpuIsaStats CpuIsaRedirect::stats() const {
    CpuIsaStats st;
    st.total_emulated = g_st_total.load(std::memory_order_relaxed);
    st.avx_fp         = g_st_avxfp.load(std::memory_order_relaxed);
    st.avx2_int       = g_st_avx2.load(std::memory_order_relaxed);
    st.fma3           = g_st_fma.load(std::memory_order_relaxed);
    st.bmi            = g_st_bmi.load(std::memory_order_relaxed);
    st.f16c           = g_st_f16c.load(std::memory_order_relaxed);
    st.sse4           = g_st_sse4.load(std::memory_order_relaxed);
    st.system         = g_st_sys.load(std::memory_order_relaxed);
    st.unsupported    = g_st_unsup.load(std::memory_order_relaxed);
    return st;
}

#endif // _WIN32

} // namespace fr
