// SimdCompat.h -- lets the AVX2 code run on a CPU without AVX2.
// Built with /arch:AVX2 (__AVX2__ defined) this file does nothing: the real intrinsics are used.
// Built without it (the "any x64 CPU" copy of the DSP), every 256-bit intrinsic the DSP uses becomes the same operation
// done as two SSE2 operations (every x64 CPU has SSE2), so ONE source gives both builds and they compute the same maths.
// Only the intrinsics the DSP actually uses are here; a new one fails to compile in the plain build, so none slips through.
// FMA is a*b+c here (not fused): the plain build may differ from the AVX2 build in the last bit only
// (tests/pedal_dll_bench.cpp measures that; BENCH_NUDGE shows the AVX2 build moves as much from a last-bit input change).
// tests/tools/isa_scan.sh proves the plain build holds no instruction beyond SSE2 that is not behind a CPU check.
#pragma once
#include <immintrin.h>
#if !defined(__AVX2__)
#include <cmath>
#include <cstdint>
#include <cstdlib>
namespace leppsimd {
// A 256-bit register is two SSE2 registers. Plain SSE arithmetic rounds exactly like AVX (IEEE), and minps/maxps keep
// AVX's rule (the second operand when unordered).
struct d4 { __m128d lo, hi; };
struct f8 { __m128 lo, hi; };
struct i4 { __m128i lo, hi; };   // 256 integer bits: 4 x int64 or 8 x int32
#define LEPP_D2(op) { d4 r; r.lo = op(a.lo, b.lo); r.hi = op(a.hi, b.hi); return r; }
#define LEPP_F2(op) { f8 r; r.lo = op(a.lo, b.lo); r.hi = op(a.hi, b.hi); return r; }
#if defined(LEPP_EXACT_FMA)   // fused like the AVX2 build (software fma: slow, for tests only)
inline __m128d fmaPd(__m128d a, __m128d b, __m128d c) { alignas(16) double x[2], y[2], z[2]; _mm_store_pd(x, a); _mm_store_pd(y, b); _mm_store_pd(z, c); return _mm_set_pd(std::fma(x[1], y[1], z[1]), std::fma(x[0], y[0], z[0])); }
inline __m128 fmaPs(__m128 a, __m128 b, __m128 c) { alignas(16) float x[4], y[4], z[4]; _mm_store_ps(x, a); _mm_store_ps(y, b); _mm_store_ps(z, c); return _mm_set_ps(std::fma(x[3], y[3], z[3]), std::fma(x[2], y[2], z[2]), std::fma(x[1], y[1], z[1]), std::fma(x[0], y[0], z[0])); }
#else         // a*b+c, rounded twice
inline __m128d fmaPd(__m128d a, __m128d b, __m128d c) { return _mm_add_pd(_mm_mul_pd(a, b), c); }
inline __m128 fmaPs(__m128 a, __m128 b, __m128 c) { return _mm_add_ps(_mm_mul_ps(a, b), c); }
#endif
inline __m128d negPd(__m128d a) { return _mm_xor_pd(a, _mm_set1_pd(-0.0)); }
inline __m128 negPs(__m128 a) { return _mm_xor_ps(a, _mm_set1_ps(-0.0f)); }
// blendv: a lane takes b where the mask's sign bit is set (the 64-bit lane's sign bit spread over both halves)
inline __m128d selPd(__m128d a, __m128d b, __m128d m) { const __m128d s = _mm_castsi128_pd(_mm_shuffle_epi32(_mm_srai_epi32(_mm_castpd_si128(m), 31), _MM_SHUFFLE(3, 3, 1, 1))); return _mm_or_pd(_mm_and_pd(s, b), _mm_andnot_pd(s, a)); }
inline __m128 selPs(__m128 a, __m128 b, __m128 m) { const __m128 s = _mm_castsi128_ps(_mm_srai_epi32(_mm_castps_si128(m), 31)); return _mm_or_ps(_mm_and_ps(s, b), _mm_andnot_ps(s, a)); }
// doubles
inline d4 set1_pd(double v) { d4 r; r.lo = r.hi = _mm_set1_pd(v); return r; }
inline d4 setzero_pd() { d4 r; r.lo = r.hi = _mm_setzero_pd(); return r; }
inline d4 loadu_pd(const double* p) { d4 r; r.lo = _mm_loadu_pd(p); r.hi = _mm_loadu_pd(p + 2); return r; }
inline void storeu_pd(double* p, d4 a) { _mm_storeu_pd(p, a.lo); _mm_storeu_pd(p + 2, a.hi); }
inline d4 add_pd(d4 a, d4 b) LEPP_D2(_mm_add_pd)
inline d4 sub_pd(d4 a, d4 b) LEPP_D2(_mm_sub_pd)
inline d4 mul_pd(d4 a, d4 b) LEPP_D2(_mm_mul_pd)
inline d4 div_pd(d4 a, d4 b) LEPP_D2(_mm_div_pd)
inline d4 min_pd(d4 a, d4 b) LEPP_D2(_mm_min_pd)
inline d4 max_pd(d4 a, d4 b) LEPP_D2(_mm_max_pd)
inline d4 and_pd(d4 a, d4 b) LEPP_D2(_mm_and_pd)
inline d4 andnot_pd(d4 a, d4 b) LEPP_D2(_mm_andnot_pd)
inline d4 xor_pd(d4 a, d4 b) LEPP_D2(_mm_xor_pd)
inline d4 fmadd_pd(d4 a, d4 b, d4 c) { d4 r; r.lo = fmaPd(a.lo, b.lo, c.lo); r.hi = fmaPd(a.hi, b.hi, c.hi); return r; }
inline d4 fnmadd_pd(d4 a, d4 b, d4 c) { d4 r; r.lo = fmaPd(negPd(a.lo), b.lo, c.lo); r.hi = fmaPd(negPd(a.hi), b.hi, c.hi); return r; }
inline d4 blendv_pd(d4 a, d4 b, d4 m) { d4 r; r.lo = selPd(a.lo, b.lo, m.lo); r.hi = selPd(a.hi, b.hi, m.hi); return r; }
inline __m128d cmpPd(__m128d a, __m128d b, int op) { return op == _CMP_LT_OQ ? _mm_cmplt_pd(a, b) : op == _CMP_GT_OQ ? _mm_cmpgt_pd(a, b) : op == _CMP_GE_OQ ? _mm_cmpge_pd(a, b) : (std::abort(), a); }
inline d4 cmp_pd(d4 a, d4 b, int op) { d4 r; r.lo = cmpPd(a.lo, b.lo, op); r.hi = cmpPd(a.hi, b.hi, op); return r; }
inline d4 floor_pd(d4 a) { alignas(16) double t[4]; storeu_pd(t, a); for (double& x : t) x = std::floor(x); return loadu_pd(t); }
inline __m128d castpd256_pd128(d4 a) { return a.lo; }
inline __m128d extractf128_pd(d4 a, int hi) { return hi ? a.hi : a.lo; }
inline __m128i cvtpd_epi32(d4 a) { return _mm_unpacklo_epi64(_mm_cvtpd_epi32(a.lo), _mm_cvtpd_epi32(a.hi)); }   // cvtpd2dq: the AVX form's rounding
inline i4 cvtepi32_epi64(__m128i a) { const __m128i sg = _mm_srai_epi32(a, 31); i4 r; r.lo = _mm_unpacklo_epi32(a, sg); r.hi = _mm_unpackhi_epi32(a, sg); return r; }
inline i4 slli_epi64(i4 a, int s) { i4 r; r.lo = _mm_slli_epi64(a.lo, s); r.hi = _mm_slli_epi64(a.hi, s); return r; }
inline d4 castsi256_pd(i4 a) { d4 r; r.lo = _mm_castsi128_pd(a.lo); r.hi = _mm_castsi128_pd(a.hi); return r; }
inline i4 set_epi32(int e7, int e6, int e5, int e4, int e3, int e2, int e1, int e0) { i4 r; r.lo = _mm_set_epi32(e3, e2, e1, e0); r.hi = _mm_set_epi32(e7, e6, e5, e4); return r; }
// floats
inline f8 set1_ps(float v) { f8 r; r.lo = r.hi = _mm_set1_ps(v); return r; }
inline f8 setzero_ps() { f8 r; r.lo = r.hi = _mm_setzero_ps(); return r; }
inline f8 set_ps(float e7, float e6, float e5, float e4, float e3, float e2, float e1, float e0) { f8 r; r.lo = _mm_set_ps(e3, e2, e1, e0); r.hi = _mm_set_ps(e7, e6, e5, e4); return r; }
inline f8 loadu_ps(const float* p) { f8 r; r.lo = _mm_loadu_ps(p); r.hi = _mm_loadu_ps(p + 4); return r; }
inline void storeu_ps(float* p, f8 a) { _mm_storeu_ps(p, a.lo); _mm_storeu_ps(p + 4, a.hi); }
inline f8 add_ps(f8 a, f8 b) LEPP_F2(_mm_add_ps)
inline f8 sub_ps(f8 a, f8 b) LEPP_F2(_mm_sub_ps)
inline f8 mul_ps(f8 a, f8 b) LEPP_F2(_mm_mul_ps)
inline f8 div_ps(f8 a, f8 b) LEPP_F2(_mm_div_ps)
inline f8 min_ps(f8 a, f8 b) LEPP_F2(_mm_min_ps)
inline f8 max_ps(f8 a, f8 b) LEPP_F2(_mm_max_ps)
inline f8 sqrt_ps(f8 a) { f8 r; r.lo = _mm_sqrt_ps(a.lo); r.hi = _mm_sqrt_ps(a.hi); return r; }
inline f8 fmadd_ps(f8 a, f8 b, f8 c) { f8 r; r.lo = fmaPs(a.lo, b.lo, c.lo); r.hi = fmaPs(a.hi, b.hi, c.hi); return r; }
inline f8 fmsub_ps(f8 a, f8 b, f8 c) { f8 r; r.lo = fmaPs(a.lo, b.lo, negPs(c.lo)); r.hi = fmaPs(a.hi, b.hi, negPs(c.hi)); return r; }
inline f8 fnmadd_ps(f8 a, f8 b, f8 c) { f8 r; r.lo = fmaPs(negPs(a.lo), b.lo, c.lo); r.hi = fmaPs(negPs(a.hi), b.hi, c.hi); return r; }
inline f8 blendv_ps(f8 a, f8 b, f8 m) { f8 r; r.lo = selPs(a.lo, b.lo, m.lo); r.hi = selPs(a.hi, b.hi, m.hi); return r; }
inline __m128 cmpPs(__m128 a, __m128 b, int op) { return op == _CMP_LT_OQ ? _mm_cmplt_ps(a, b) : op == _CMP_GT_OQ ? _mm_cmpgt_ps(a, b) : op == _CMP_GE_OQ ? _mm_cmpge_ps(a, b) : (std::abort(), a); }
inline f8 cmp_ps(f8 a, f8 b, int op) { f8 r; r.lo = cmpPs(a.lo, b.lo, op); r.hi = cmpPs(a.hi, b.hi, op); return r; }
inline f8 permutevar8x32_ps(f8 a, i4 idx) {
    alignas(16) float v[8]; alignas(16) int32_t t[8]; storeu_ps(v, a);
    _mm_store_si128((__m128i*)t, idx.lo); _mm_store_si128((__m128i*)(t + 4), idx.hi);
    return set_ps(v[t[7] & 7], v[t[6] & 7], v[t[5] & 7], v[t[4] & 7], v[t[3] & 7], v[t[2] & 7], v[t[1] & 7], v[t[0] & 7]);
}
inline __m128 castps256_ps128(f8 a) { return a.lo; }
inline __m128 extractf128_ps(f8 a, int hi) { return hi ? a.hi : a.lo; }
// 128-bit FMA / SSE4.1 forms (the oversampler's allpass sections)
inline __m128 fmadd128_ps(__m128 a, __m128 b, __m128 c) { return fmaPs(a, b, c); }
inline __m128 fnmadd128_ps(__m128 a, __m128 b, __m128 c) { return fmaPs(negPs(a), b, c); }
inline __m128 blendv128_ps(__m128 a, __m128 b, __m128 m) { return selPs(a, b, m); }
#undef LEPP_D2
#undef LEPP_F2
} // namespace leppsimd
#define __m256d leppsimd::d4
#define __m256 leppsimd::f8
#define __m256i leppsimd::i4
#define _mm256_set1_pd leppsimd::set1_pd
#define _mm256_setzero_pd leppsimd::setzero_pd
#define _mm256_load_pd leppsimd::loadu_pd
#define _mm256_loadu_pd leppsimd::loadu_pd
#define _mm256_store_pd leppsimd::storeu_pd
#define _mm256_storeu_pd leppsimd::storeu_pd
#define _mm256_add_pd leppsimd::add_pd
#define _mm256_sub_pd leppsimd::sub_pd
#define _mm256_mul_pd leppsimd::mul_pd
#define _mm256_div_pd leppsimd::div_pd
#define _mm256_min_pd leppsimd::min_pd
#define _mm256_max_pd leppsimd::max_pd
#define _mm256_fmadd_pd leppsimd::fmadd_pd
#define _mm256_fnmadd_pd leppsimd::fnmadd_pd
#define _mm256_floor_pd leppsimd::floor_pd
#define _mm256_and_pd leppsimd::and_pd
#define _mm256_andnot_pd leppsimd::andnot_pd
#define _mm256_xor_pd leppsimd::xor_pd
#define _mm256_blendv_pd leppsimd::blendv_pd
#define _mm256_cmp_pd leppsimd::cmp_pd
#define _mm256_castpd256_pd128 leppsimd::castpd256_pd128
#define _mm256_extractf128_pd leppsimd::extractf128_pd
#define _mm256_cvtpd_epi32 leppsimd::cvtpd_epi32
#define _mm256_cvtepi32_epi64 leppsimd::cvtepi32_epi64
#define _mm256_slli_epi64 leppsimd::slli_epi64
#define _mm256_castsi256_pd leppsimd::castsi256_pd
#define _mm256_set_epi32 leppsimd::set_epi32
#define _mm256_permutevar8x32_ps leppsimd::permutevar8x32_ps
#define _mm256_set1_ps leppsimd::set1_ps
#define _mm256_setzero_ps leppsimd::setzero_ps
#define _mm256_set_ps leppsimd::set_ps
#define _mm256_load_ps leppsimd::loadu_ps
#define _mm256_loadu_ps leppsimd::loadu_ps
#define _mm256_store_ps leppsimd::storeu_ps
#define _mm256_storeu_ps leppsimd::storeu_ps
#define _mm256_add_ps leppsimd::add_ps
#define _mm256_sub_ps leppsimd::sub_ps
#define _mm256_mul_ps leppsimd::mul_ps
#define _mm256_div_ps leppsimd::div_ps
#define _mm256_min_ps leppsimd::min_ps
#define _mm256_max_ps leppsimd::max_ps
#define _mm256_sqrt_ps leppsimd::sqrt_ps
#define _mm256_fmadd_ps leppsimd::fmadd_ps
#define _mm256_fmsub_ps leppsimd::fmsub_ps
#define _mm256_fnmadd_ps leppsimd::fnmadd_ps
#define _mm256_blendv_ps leppsimd::blendv_ps
#define _mm256_cmp_ps leppsimd::cmp_ps
#define _mm256_castps256_ps128 leppsimd::castps256_ps128
#define _mm256_extractf128_ps leppsimd::extractf128_ps
#define _mm_fmadd_ps leppsimd::fmadd128_ps
#define _mm_fnmadd_ps leppsimd::fnmadd128_ps
#define _mm_blendv_ps leppsimd::blendv128_ps
#endif
