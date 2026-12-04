// AntiAlias.h
// Alias-free building blocks for nonlinear stages:
//   * HalfBandFIR  -- linear-phase half-band lowpass (Kaiser-windowed sinc),
//                     designed once at init for a given stopband, run polyphase
//                     so only the non-zero taps cost anything.
//   * OversamplerN -- 1x / 2x / 4x up/down conversion built from cascaded
//                     half-band stages (the standard design: every stage only
//                     has to separate its own band from its own images).
//   * ADAA         -- first-order antiderivative antialiasing for tanh and a
//                     hard clipper (Parker, Zavalishin & Le Bivic, DAFx 2016):
//                         y[n] = (F(x[n]) - F(x[n-1])) / (x[n] - x[n-1])
//                     with F' = f. It suppresses the aliases a memoryless
//                     nonlinearity creates, so oversampling can stay moderate.
//
// Why this replaced Oversampler2x: that one used a 4th-order Butterworth at
// 0.45*fs for both directions, which only attenuates ~5 dB at Nyquist and
// ~21 dB at 40 kHz -- images and aliases came through almost untouched.
// These filters reach the requested stopband (default 100 dB) right at the
// band edge. No allocation after init(); header-only.
#pragma once
#include "SimdCompat.h"   // SSE/AVX intrinsics; plain stand-ins for the FMA/SSE4.1 ones when built without AVX2
#include <cstring>
#include <cstdint>
#include <cmath>
#include <vector>
#include <algorithm>

namespace aa {

// The smallest oversampling (1, 2, 4, 8, 16) that takes a pedal running at s up to the rate one of its parts needs: a pedal declares the
// rate most of it needs (its constant rateNeed) and runs only the part that needs more (a clipper, the tape's bias) faster, inside.
inline int osFor(double s, double need) { int f = 1; while (f < 16 && s * f < need * 0.999) f *= 2; return f; }

// Zeroth-order modified Bessel function (Kaiser window), series expansion.
inline double besselI0(double x) {
    double sum = 1.0, term = 1.0;
    const double q = x * x / 4.0;
    for (int k = 1; k < 64; ++k) {
        term *= q / ((double)k * (double)k);
        sum += term;
        if (term < sum * 1e-17) break;
    }
    return sum;
}

// Half-band lowpass at the doubled rate. Its centre tap is 0.5, every other
// even-distance tap is exactly 0, so a polyphase implementation only runs the
// odd-distance taps. `pass` is the passband edge as a fraction of the LOWER
// rate's Nyquist (e.g. 0.9 = flat to 0.45 * lower fs); the stopband begins at
// the mirror image (1 - pass of that Nyquist, past the half-band point).
class HalfBandFIR {
public:
    void design(double pass, double stopDb) {
        // Normalised to the HIGH rate (Nyquist = 0.5): passband edge fp,
        // stopband edge fs = 0.5 - fp, cutoff 0.25 (the half-band point).
        const double fp = 0.25 * pass, fsb = 0.5 - fp;
        const double dw = 2.0 * 3.14159265358979323846 * (fsb - fp);
        // Kaiser's formulas: tap count and window shape for the attenuation.
        int n = (int)std::ceil((stopDb - 7.95) / (2.285 * dw)) + 1;
        n = std::max(n, 7);
        // Half-band length must be 4K+3 so that the centre is odd-indexed
        // relative to the outer non-zero taps (centre ± 1, ± 3, ...).
        while ((n - 3) % 4 != 0) ++n;
        const double beta = stopDb > 50.0 ? 0.1102 * (stopDb - 8.7)
                          : stopDb >= 21.0 ? 0.5842 * std::pow(stopDb - 21.0, 0.4) + 0.07886 * (stopDb - 21.0)
                          : 0.0;
        const int c = (n - 1) / 2;
        const double i0b = besselI0(beta);
        m_taps.clear();
        for (int k = 1; k <= c; k += 2) {                  // odd distances from the centre
            const double x = 3.14159265358979323846 * 0.5 * k;
            const double sinc = std::sin(x) / x * 0.5;     // ideal half-band: 0.5*sinc(k/2)
            const double r = (double)k / (double)c;
            const double w = besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0b;
            m_taps.push_back((float)(sinc * w));
        }
        m_half = (int)m_taps.size();         // pairs of symmetric taps
        m_len  = 2 * m_half;                 // history length at the LOW rate
        m_hist.assign((size_t)m_len * 2, 0.0f);
        m_dhist.assign((size_t)(2 * m_len + 1) * 2, 0.0f);
        reset();
    }

    void reset() {
        std::fill(m_hist.begin(), m_hist.end(), 0.0f);
        std::fill(m_dhist.begin(), m_dhist.end(), 0.0f);
        m_pos = 0; m_dpos = 0;
    }

    // Latency in samples at the HIGH rate.
    int latencyHigh() const { return 2 * m_half - 1; }

    // One low-rate sample in, two high-rate samples out (gain-corrected for
    // zero stuffing). Phase 0 is the FIR of the odd taps, phase 1 is the
    // centre tap: a pure delay.
    inline void up(float x, float& out0, float& out1) {
        // Mirrored history: newest at m_pos, readable as a contiguous window.
        m_pos = (m_pos == 0) ? m_len - 1 : m_pos - 1;
        m_hist[(size_t)m_pos] = x;
        m_hist[(size_t)(m_pos + m_len)] = x;
        const float* h = &m_hist[(size_t)m_pos];          // h[i] = x[m - i]
        // Taps at distance k = 2j+1 from the centre sit at low-rate offsets
        // (m_half - 1 - j) and (m_half + j) behind the newest sample.
        float acc = 0.0f;
        for (int j = 0; j < m_half; ++j)
            acc += m_taps[(size_t)j] * (h[m_half - 1 - j] + h[m_half + j]);
        out0 = 2.0f * acc;
        out1 = h[m_half - 1];                              // centre tap: 2 * 0.5 * x[m - (c-1)/2]
    }

    // Two high-rate samples in (s0 first, then s1), one low-rate sample out.
    inline float down(float s0, float s1) {
        push(s0); push(s1);
        // v[i] = high-rate sample i steps back from s0 (s1 is v[-1]). Centring
        // on s0's side keeps the up+down round trip an exact whole number of
        // base-rate samples (centring on s1 left it half a sample off).
        const float* v = &m_dhist[(size_t)m_dpos] + 1;
        const int C = 2 * m_half - 1;
        float acc = 0.5f * v[C];
        for (int j = 0; j < m_half; ++j) {
            const int k = 2 * j + 1;
            acc += m_taps[(size_t)j] * (v[C - k] + v[C + k]);
        }
        return acc;
    }

private:
    inline void push(float s) {
        const int L = 2 * m_len + 1;
        m_dpos = (m_dpos == 0) ? L - 1 : m_dpos - 1;
        m_dhist[(size_t)m_dpos] = s;
        m_dhist[(size_t)(m_dpos + L)] = s;
    }
    std::vector<float> m_taps;   // odd-distance taps, j = 0 is distance 1
    std::vector<float> m_hist;   // low-rate history (mirrored)
    std::vector<float> m_dhist;  // high-rate history (mirrored)
    int m_half = 0, m_len = 0, m_pos = 0, m_dpos = 0;
};

// Minimum-phase half-band: two parallel chains of first-order allpasses in
// z^2 (polyphase IIR, Valenzuela & Constantinides 1983; the design used by
// de Soras' HIIR). Same image rejection as the FIR for a fraction of its
// delay: a few samples instead of ~65. Its phase is not linear, but the
// non-linear part sits near the band edge, far above the guitar's range.
// Coefficients come from the elliptic-filter design for the requested
// stopband and transition width.
class HalfBandIIR {
public:
    // transition: normalised transition width relative to the LOW rate:
    // passband to (0.5 - transition) * fs, stopband from (0.5 + transition) * fs.
    void design(double stopDb, double transition) {
        const double pi = 3.14159265358979323846;
        // Transition parameter k and the elliptic nome q.
        double k = std::tan((1.0 - transition * 2.0) * pi / 4.0);
        k *= k;
        const double kksqrt = std::pow(1.0 - k * k, 0.25);
        const double e = 0.5 * (1.0 - kksqrt) / (1.0 + kksqrt);
        const double e2 = e * e, e4 = e2 * e2;
        const double q = e * (1.0 + e4 * (2.0 + e4 * (15.0 + 150.0 * e4)));
        // Filter order for the attenuation (odd).
        const double ap2 = std::pow(10.0, -stopDb / 10.0);
        const double a = ap2 / (1.0 - ap2);
        int order = (int)std::ceil(std::log(a * a / 16.0) / std::log(q));
        if ((order & 1) == 0) ++order;
        if (order < 3) order = 3;
        const int n = (order - 1) / 2;
        m_c.assign((size_t)n, 0.0f);
        for (int i = 0; i < n; ++i) {
            const double c = i + 1;
            double num = 0.0, den = 0.0, term;
            int j = 0; double sgn = 1.0;
            do { term = std::pow(q, (double)j * (j + 1)) * std::sin((2 * j + 1) * c * pi / order) * sgn;
                 num += term; sgn = -sgn; ++j; } while (std::fabs(term) > 1e-100 && j < 200);
            num *= std::pow(q, 0.25);
            j = 1; sgn = -1.0;
            do { term = std::pow(q, (double)j * j) * std::cos(2 * j * c * pi / order) * sgn;
                 den += term; sgn = -sgn; ++j; } while (std::fabs(term) > 1e-100 && j < 200);
            den = den * 2.0 + 1.0;
            const double ww = num / den * 2.0, wwsq = ww * ww;
            const double x = std::sqrt((1.0 - wwsq * k) * (1.0 - wwsq / k)) / (1.0 + wwsq);
            m_c[(size_t)i] = (float)((1.0 - x) / (1.0 + x));
        }
        // Path A (the even-indexed coefficients) and path B (the odd ones) never meet until the end, so they run side by side as the two lanes of one SSE register:
        // section s of A in lane 0, section s of B in lane 1. B has one section less when n is odd: that lane passes the signal through (the mask).
        m_np = std::min((n + 1) / 2, kMaxPairs);
        for (int q = 0; q < kMaxPairs; ++q) {
            m_cv[q][0] = (2 * q < n) ? m_c[(size_t)(2 * q)] : 0.0f;     m_cv[q][1] = (2 * q + 1 < n) ? m_c[(size_t)(2 * q + 1)] : 0.0f;
            m_mk[q][0] = (2 * q < n) ? -1 : 0;                        m_mk[q][1] = (2 * q + 1 < n) ? -1 : 0;
        }
        reset();
    }
    void reset() { std::memset(m_up, 0, sizeof m_up); std::memset(m_dn, 0, sizeof m_dn); }
    int coefCount() const { return (int)m_c.size(); }

    inline void up(float x, float& out0, float& out1) {
        const __m128 v = run(_mm_set1_ps(x), m_up);
        out0 = _mm_cvtss_f32(v); out1 = _mm_cvtss_f32(_mm_shuffle_ps(v, v, 1));
    }
    // H(z) = 1/2 [A0(z^2) + z^-1 A1(z^2)]. With (s0, s1) = (x[2n-1], x[2n]):
    // y[n] = 1/2 (A0 applied to the even samples + A1 applied to the odd ones).
    inline float down(float s0, float s1) {
        const __m128 v = run(_mm_set_ps(0.0f, 0.0f, s0, s1), m_dn);    // lane 0: path A takes s1; lane 1: path B takes s0
        return 0.5f * (_mm_cvtss_f32(v) + _mm_cvtss_f32(_mm_shuffle_ps(v, v, 1)));
    }

private:
    static constexpr int kMaxPairs = 12;          // up to 24 sections: an order-49 half-band
    // Each section is A(z) = (c + z^-1) / (1 + c z^-1) at the LOW rate (= z^-2 at the high rate), in its transposed form:
    //   y = c x + s,   s' = x - c y        (one fused multiply-add from the input to the output: half the latency of y = c (x - y1) + x1)
    inline __m128 run(__m128 v, float (*st)[4]) const {
        for (int q = 0; q < m_np; ++q) {
            const __m128 c = _mm_loadu_ps(m_cv[q]), s = _mm_loadu_ps(st[q]);
            const __m128 y = _mm_fmadd_ps(c, v, s);
            _mm_storeu_ps(st[q], _mm_fnmadd_ps(c, y, v));
            v = _mm_blendv_ps(v, y, _mm_castsi128_ps(_mm_loadu_si128((const __m128i*)m_mk[q])));
        }
        return v;
    }
    std::vector<float> m_c;
    int m_np = 0;
    alignas(16) float m_cv[kMaxPairs][4] = {};      // [pair][lane]; lanes 2 and 3 unused, the 4-float load keeps the layout simple
    alignas(16) int   m_mk[kMaxPairs][4] = {};
    float m_up[kMaxPairs][4] = {}, m_dn[kMaxPairs][4] = {};
};

// 1x, 2x, 4x, 8x or 16x around a per-sample nonlinear function: a cascade
// of half-band stages. Stage 1 (base <-> 2x) carries the real transition
// band; every later stage only has to reject images above the previous
// stage's passband, so it is far shorter.
class OversamplerN {
public:
    static constexpr int kMaxStages = 4;                 // 16x
    // minPhase: polyphase IIR stages (a few samples of delay) instead of
    // linear-phase FIR stages (~65 samples at the first stage).
    void init(int factor, double stopDb = 100.0, bool minPhase = false) {
        m_stages = 0;
        m_min = minPhase;
        while ((1 << m_stages) < factor && m_stages < kMaxStages) ++m_stages;
        for (int i = 0; i < m_stages; ++i) {
            if (m_min) m_i[i].design(stopDb, i == 0 ? 0.05 : 0.25);   // 0.45..0.55 fs, then wide
            else       m_s[i].design(i == 0 ? 0.90 : 0.45, stopDb);
        }
        reset();
    }
    void reset() { for (auto& s : m_s) s.reset(); for (auto& s : m_i) s.reset(); }
    bool minPhase() const { return m_min; }
    int factor() const { return 1 << m_stages; }
    // Total up+down latency, in base-rate samples (rounded).
    // Linear-phase only (an IIR stage's delay depends on frequency).
    int latency() const {
        if (m_min) return 0;
        double l = 0.0;
        for (int i = 0; i < m_stages; ++i) l += 2.0 * m_s[i].latencyHigh() / (double)(2 << i);
        return (int)std::lround(l);
    }

    template <class F>
    inline float process(float x, F&& f) { return run(0, x, f); }
    // The same filtering as process(), split in two so the nonlinear part can
    // work on all the high-rate samples of one base sample at once (AVX):
    // upBlock writes factor() samples, in the order process() would visit them;
    // downBlock takes them back. Each filter sees the same sequence as before.
    inline void upBlock(float x, float* out) { int k = 0; upRec(0, x, out, k); }
    inline float downBlock(const float* in) { int k = 0; return downRec(0, in, k); }

private:
    inline void upRec(int lvl, float x, float* out, int& k) {
        if (lvl == m_stages) { out[k++] = x; return; }
        float a, b;
        if (m_min) m_i[lvl].up(x, a, b); else m_s[lvl].up(x, a, b);
        upRec(lvl + 1, a, out, k);
        upRec(lvl + 1, b, out, k);
    }
    inline float downRec(int lvl, const float* in, int& k) {
        if (lvl == m_stages) return in[k++];
        const float ya = downRec(lvl + 1, in, k);
        const float yb = downRec(lvl + 1, in, k);
        return m_min ? m_i[lvl].down(ya, yb) : m_s[lvl].down(ya, yb);
    }
    template <class F>
    inline float run(int lvl, float x, F& f) {
        if (lvl == m_stages) return f(x);
        float a, b;
        if (m_min) m_i[lvl].up(x, a, b); else m_s[lvl].up(x, a, b);
        const float ya = run(lvl + 1, a, f);
        const float yb = run(lvl + 1, b, f);
        return m_min ? m_i[lvl].down(ya, yb) : m_s[lvl].down(ya, yb);
    }
    int m_stages = 0;
    bool m_min = false;
    HalfBandFIR m_s[kMaxStages];
    HalfBandIIR m_i[kMaxStages];
};

// ── First-order ADAA ─────────────────────────────────────────────────────────
// Each instance holds one stage's previous input. Computed in double: F is a
// large number whose DIFFERENCE is wanted, so float would cancel badly.

// tanh, antiderivative F(x) = log(cosh(x)), evaluated without overflow.
// Same result as a + log1p(exp(-2a)) - ln2 to ~1e-15, without the C library's
// general-purpose exp/log1p (this runs for every stage, 8x per sample): exp by
// 2^k times a short Taylor polynomial, log1p(t) on t in [0, 1] by its atanh series.
inline double expNonPositive(double x) {          // e^x for x <= 0
    if (x < -700.0) return 0.0;
    const double k = std::floor(x * 1.4426950408889634 + 0.5);
    const double r = (x - k * 0.693145751953125) - k * 1.4286068203094172321e-6;   // ln2 split: r exact to ~1e-17
    // |r| <= 0.347: Taylor to r^12, error < 3e-16
    double p = 1.0 / 479001600.0;
    p = p * r + 1.0 / 39916800.0; p = p * r + 1.0 / 3628800.0; p = p * r + 1.0 / 362880.0; p = p * r + 1.0 / 40320.0;
    p = p * r + 1.0 / 5040.0;     p = p * r + 1.0 / 720.0;     p = p * r + 1.0 / 120.0;    p = p * r + 1.0 / 24.0;
    p = p * r + 1.0 / 6.0;        p = p * r + 0.5;             p = p * r + 1.0;            p = p * r + 1.0;
    // scale by 2^k straight into the exponent bits (k >= -1010 here)
    const int64_t bits = (int64_t)(k + 1023.0) << 52;
    double s; std::memcpy(&s, &bits, sizeof s);
    return p * s;
}
inline double log1pUnit(double t) {               // log(1 + t) for t in [0, 1]
    const double z = t / (2.0 + t), z2 = z * z;   // z <= 1/3: each term is 9x smaller
    double s = 0.037037037037037035;
    s = s * z2 + 0.040000000000000001;
    s = s * z2 + 0.043478260869565216;
    s = s * z2 + 0.047619047619047616;
    s = s * z2 + 0.052631578947368418;
    s = s * z2 + 0.058823529411764705;
    s = s * z2 + 0.066666666666666666;
    s = s * z2 + 0.076923076923076927;
    s = s * z2 + 0.090909090909090912;
    s = s * z2 + 0.1111111111111111;
    s = s * z2 + 0.14285714285714285;
    s = s * z2 + 0.20000000000000001;
    s = s * z2 + 0.33333333333333331;
    s = s * z2 + 1.0;
    return 2.0 * z * s;
}
inline double logCosh(double x) {
    const double a = std::fabs(x);
    return a + (a > 20.0 ? expNonPositive(-2.0 * a) : log1pUnit(expNonPositive(-2.0 * a))) - 0.69314718055994530942;
}

// logCosh of four values in one AVX2 register: the same algorithm as the scalar one above (results agree to ~1e-15).
#if defined(__AVX2__)
inline __m256d logCosh4(__m256d xin) {
    const __m256d sign = _mm256_set1_pd(-0.0), ln2 = _mm256_set1_pd(0.69314718055994530942);
    const __m256d a = _mm256_andnot_pd(sign, xin);
    __m256d e = _mm256_max_pd(_mm256_mul_pd(a, _mm256_set1_pd(-2.0)), _mm256_set1_pd(-700.0));
    // exp(e), e <= 0
    const __m256d k = _mm256_floor_pd(_mm256_fmadd_pd(e, _mm256_set1_pd(1.4426950408889634), _mm256_set1_pd(0.5)));
    const __m256d r = _mm256_fnmadd_pd(k, _mm256_set1_pd(1.4286068203094172321e-6), _mm256_fnmadd_pd(k, _mm256_set1_pd(0.693145751953125), e));
    __m256d p = _mm256_set1_pd(1.0 / 479001600.0);
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 39916800.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 3628800.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 362880.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 40320.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 5040.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 720.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 120.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 24.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 6.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(0.5)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0));
    const __m128i ki = _mm_add_epi32(_mm256_cvtpd_epi32(k), _mm_set1_epi32(1023));
    const __m256d scale = _mm256_castsi256_pd(_mm256_slli_epi64(_mm256_cvtepi32_epi64(ki), 52));
    const __m256d t = _mm256_mul_pd(p, scale);
    // log1p(t), t in [0, 1]
    const __m256d z = _mm256_div_pd(t, _mm256_add_pd(_mm256_set1_pd(2.0), t)), z2 = _mm256_mul_pd(z, z);
    __m256d s = _mm256_set1_pd(1.0 / 27.0);
    for (int kk = 25; kk >= 3; kk -= 2) s = _mm256_fmadd_pd(s, z2, _mm256_set1_pd(1.0 / kk));
    s = _mm256_fmadd_pd(s, z2, _mm256_set1_pd(1.0));
    const __m256d l = _mm256_mul_pd(_mm256_mul_pd(_mm256_set1_pd(2.0), z), s);
    const __m256d big = _mm256_cmp_pd(a, _mm256_set1_pd(20.0), _CMP_GT_OQ);
    return _mm256_sub_pd(_mm256_add_pd(a, _mm256_blendv_pd(l, t, big)), ln2);
}
#endif
inline void logCoshBatch(const double* x, double* F, int n) {
    int i = 0;
#if defined(__AVX2__)
    for (; i + 4 <= n; i += 4) _mm256_storeu_pd(F + i, logCosh4(_mm256_loadu_pd(x + i)));
#endif
    for (; i < n; ++i) F[i] = logCosh(x[i]);
}

struct AdaaTanh {
    double x1 = 0.0, F1 = 0.0;          // previous input and logCosh(previous input)
    void reset() { x1 = 0.0; F1 = 0.0; }
    // Start at a resting input (e.g. a tube stage's bias): no jump on the first sample.
    void resetAt(double x) { x1 = x; F1 = logCosh(x); }
    inline float operator()(float xf) {
        const double x = xf, d = x - x1, F = logCosh(x);
        double y;
        // Close inputs: the quotient is 0/0-ish; its limit is tanh at the midpoint.
        if (std::fabs(d) < 1e-5) y = std::tanh(0.5 * (x + x1));
        else                     y = (F - F1) / d;
        x1 = x; F1 = F;
        return (float)y;
    }
};

// n consecutive inputs through one ADAA-tanh stage at once; the state moves exactly as n single calls would move it, so the result is the same as calling st(x) in order.
// Four values per AVX2 step: logCosh of all four, the "previous" vector built by shifting the lanes by one (lane 0 takes the state), and ONE vector division
// instead of four scalar ones; only a lane whose input barely moved (|d| < 1e-5: the limit is tanh at the midpoint) is finished by hand.
inline void adaaTanhBatch(AdaaTanh& st, const float* in, float* out, int n) {
    int i = 0;
#if defined(__AVX2__)
    for (; i + 4 <= n; i += 4) {
        const __m256d u = _mm256_cvtps_pd(_mm_loadu_ps(in + i)), F = logCosh4(u);
        const __m256d up = _mm256_blend_pd(_mm256_permute4x64_pd(u, _MM_SHUFFLE(2, 1, 0, 3)), _mm256_set1_pd(st.x1), 1);   // [x1, u0, u1, u2]
        const __m256d Fp = _mm256_blend_pd(_mm256_permute4x64_pd(F, _MM_SHUFFLE(2, 1, 0, 3)), _mm256_set1_pd(st.F1), 1);
        const __m256d d = _mm256_sub_pd(u, up);
        __m128 y = _mm256_cvtpd_ps(_mm256_div_pd(_mm256_sub_pd(F, Fp), d));
        const int nearZero = _mm256_movemask_pd(_mm256_cmp_pd(_mm256_andnot_pd(_mm256_set1_pd(-0.0), d), _mm256_set1_pd(1e-5), _CMP_LT_OQ));
        if (nearZero) {
            double uv[4], pv[4]; float yf[4]; _mm256_storeu_pd(uv, u); _mm256_storeu_pd(pv, up); _mm_storeu_ps(yf, y);
            for (int k = 0; k < 4; ++k) if (nearZero & (1 << k)) yf[k] = (float)std::tanh(0.5 * (uv[k] + pv[k]));
            y = _mm_loadu_ps(yf);
        }
        _mm_storeu_ps(out + i, y);
        const __m128d uh = _mm256_extractf128_pd(u, 1), Fh = _mm256_extractf128_pd(F, 1);
        st.x1 = _mm_cvtsd_f64(_mm_unpackhi_pd(uh, uh)); st.F1 = _mm_cvtsd_f64(_mm_unpackhi_pd(Fh, Fh));
    }
#endif
    for (; i < n; ++i) {
        const double u = (double)in[i], F = logCosh(u), d = u - st.x1;
        out[i] = (float)(std::fabs(d) < 1e-5 ? std::tanh(0.5 * (u + st.x1)) : (F - st.F1) / d);
        st.x1 = u; st.F1 = F;
    }
}

// Hard clip to [-L, L]. F(x) = x^2/2 inside, L|x| - L^2/2 outside.
struct AdaaHardClip {
    double x1 = 0.0;
    void reset() { x1 = 0.0; }
    static inline double F(double x, double L) {
        const double a = std::fabs(x);
        return a <= L ? 0.5 * x * x : L * a - 0.5 * L * L;
    }
    inline float operator()(float xf, float Lf) {
        const double x = xf, L = std::max(1e-6f, Lf), d = x - x1;
        double y;
        if (std::fabs(d) < 1e-5) y = std::clamp(0.5 * (x + x1), -L, L);
        else                     y = (F(x, L) - F(x1, L)) / d;
        x1 = x;
        return (float)y;
    }
};

} // namespace aa
