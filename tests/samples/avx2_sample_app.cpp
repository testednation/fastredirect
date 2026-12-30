// Synthetic AVX/AVX2/FMA3/BMI2/F16C sample executable for testing FastRedirect's
// AVX/AVX2-to-SSE CPU ISA Redirect on older SSE-only x86/x64 processors.
// Compiled with -mavx2 -mfma -mbmi -mbmi2 -mf16c so it emits real modern VEX instructions.

#include <immintrin.h>
#include <cmath>
#include <cstdint>
#include <cstdio>

#if defined(__GNUC__)
#define FR_NOINLINE __attribute__((noinline))
#elif defined(_MSC_VER)
#define FR_NOINLINE __declspec(noinline)
#else
#define FR_NOINLINE
#endif

static FR_NOINLINE void run_avx_fma_f16c(const float* a, const float* b, const float* c, float* out) {
    __m256 va = _mm256_loadu_ps(a);
    __m256 vb = _mm256_loadu_ps(b);
    __m256 vc = _mm256_loadu_ps(c);
    __m256 vr = _mm256_fmadd_ps(va, vb, vc);
    __m128i vh = _mm256_cvtps_ph(vr, _MM_FROUND_TO_NEAREST_INT);
    __m256 vr2 = _mm256_cvtph_ps(vh);
    _mm256_storeu_ps(out, vr2);
}

static FR_NOINLINE void run_avx2_int(const int32_t* ia, const int32_t* ib, int32_t* out) {
    __m256i via = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(ia));
    __m256i vib = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(ib));
    __m256i vmul = _mm256_mullo_epi32(via, vib);
    __m256i vsum = _mm256_add_epi32(vmul, vib);
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), vsum);
}

static FR_NOINLINE uint32_t run_bmi2(uint32_t val, uint32_t mask) {
    uint32_t ex = _pext_u32(val, mask);
    return _pdep_u32(ex, mask);
}

int main() {
    volatile float a_in[8] = {1.f, 2.f, 3.f, 4.f, 5.f, 6.f, 7.f, 8.f};
    volatile float b_in[8] = {2.f, 2.f, 2.f, 2.f, 3.f, 3.f, 3.f, 3.f};
    volatile float c_in[8] = {0.5f, 0.5f, 0.5f, 0.5f, 1.5f, 1.5f, 1.5f, 1.5f};
    alignas(32) float a[8], b[8], c[8], out_f[8] = {};
    for (int i = 0; i < 8; ++i) { a[i] = a_in[i]; b[i] = b_in[i]; c[i] = c_in[i]; }
    run_avx_fma_f16c(a, b, c, out_f);

    volatile int32_t ia_in[8] = {10, 20, 30, 40, 50, 60, 70, 80};
    volatile int32_t ib_in[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    alignas(32) int32_t ia[8], ib[8], out_i[8] = {};
    for (int i = 0; i < 8; ++i) { ia[i] = ia_in[i]; ib[i] = ib_in[i]; }
    run_avx2_int(ia, ib, out_i);

    volatile uint32_t bv = 0x0F0F0F0Fu;
    volatile uint32_t bm = 0x00FF00FFu;
    uint32_t pdep_v = run_bmi2(bv, bm);

    bool ok = true;
    for (int i = 0; i < 8; ++i) {
        float exp_f = a[i] * b[i] + c[i];
        if (std::fabs(out_f[i] - exp_f) > 1e-2f) ok = false;
        int32_t exp_i = ia[i] * ib[i] + ib[i];
        if (out_i[i] != exp_i) ok = false;
    }
    if (pdep_v != 0x000F000Fu) ok = false;

    std::printf("AVX2/FMA3/F16C/BMI2 Sample: %s (f[7]=%.1f, i[7]=%d, pdep=0x%08X)\n",
                ok ? "PASS" : "FAIL",
                static_cast<double>(out_f[7]), out_i[7], pdep_v);
    return ok ? 0 : 1;
}
