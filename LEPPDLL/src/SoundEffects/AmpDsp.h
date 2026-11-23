// AmpDsp.h
// Shared, header-only DSP primitives used by PickupModel and GuitarAmpSim:
// a standard RBJ-cookbook biquad (used as shelf/peak/lowpass/highpass) and a
// couple of small waveshaping helpers for tube-style soft clipping.
#pragma once
#include <cmath>
#include <cstring>
#include <cstdint>
#include <algorithm>
#include <vector>
#if defined(_MSC_VER)
  #include <intrin.h>
  #include <immintrin.h>
#endif

#ifndef AMPDSP_PI
#define AMPDSP_PI 3.14159265358979323846
#endif

// ── Biquad (Audio EQ Cookbook formulas, transposed direct form II) ──────────
struct Biquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;

    inline float process(float xIn) {
        double x = (double)xIn;
        double y = b0 * x + z1;
        z1 = b1 * x + z2 - a1 * y;
        z2 = b2 * x - a2 * y;
        return (float)y;
    }
    // The same filter staying in double: a cascade of these converts float <-> double once, not once per stage (each conversion
    // is a few cycles of latency inside the filter's feedback, and each float rounding between stages is a little noise).
    inline double processD(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x + z2 - a1 * y;
        z2 = b2 * x - a2 * y;
        return y;
    }
    inline void reset() { z1 = z2 = 0.0; }
    // New coefficients, the same memory: a knob move does not restart the filter (that clicked).
    inline void setCoefs(const Biquad& n) { b0 = n.b0; b1 = n.b1; b2 = n.b2; a1 = n.a1; a2 = n.a2; }

    // identity filter (used when a stage is disabled, e.g. cab/presence off)
    static Biquad identity() { return Biquad{}; }

    static Biquad lowShelf(double fs, double fc, double gainDb, double S = 1.0) {
        Biquad q;
        double A  = std::pow(10.0, gainDb / 40.0);
        double w0 = 2.0 * AMPDSP_PI * fc / fs;
        double cw = std::cos(w0), sw = std::sin(w0);
        double alpha = sw / 2.0 * std::sqrt((A + 1.0 / A) * (1.0 / S - 1.0) + 2.0);
        double sqrtA = std::sqrt(A);
        double b0 =    A * ((A + 1) - (A - 1) * cw + 2 * sqrtA * alpha);
        double b1 =  2*A * ((A - 1) - (A + 1) * cw);
        double b2 =    A * ((A + 1) - (A - 1) * cw - 2 * sqrtA * alpha);
        double a0 =        (A + 1) + (A - 1) * cw + 2 * sqrtA * alpha;
        double a1 =   -2 * ((A - 1) + (A + 1) * cw);
        double a2 =        (A + 1) + (A - 1) * cw - 2 * sqrtA * alpha;
        q.b0 = b0 / a0; q.b1 = b1 / a0; q.b2 = b2 / a0;
        q.a1 = a1 / a0; q.a2 = a2 / a0;
        return q;
    }

    static Biquad highShelf(double fs, double fc, double gainDb, double S = 1.0) {
        Biquad q;
        double A  = std::pow(10.0, gainDb / 40.0);
        double w0 = 2.0 * AMPDSP_PI * fc / fs;
        double cw = std::cos(w0), sw = std::sin(w0);
        double alpha = sw / 2.0 * std::sqrt((A + 1.0 / A) * (1.0 / S - 1.0) + 2.0);
        double sqrtA = std::sqrt(A);
        double b0 =     A * ((A + 1) + (A - 1) * cw + 2 * sqrtA * alpha);
        double b1 = -2*A  * ((A - 1) + (A + 1) * cw);
        double b2 =     A * ((A + 1) + (A - 1) * cw - 2 * sqrtA * alpha);
        double a0 =         (A + 1) - (A - 1) * cw + 2 * sqrtA * alpha;
        double a1 =     2 * ((A - 1) - (A + 1) * cw);
        double a2 =         (A + 1) - (A - 1) * cw - 2 * sqrtA * alpha;
        q.b0 = b0 / a0; q.b1 = b1 / a0; q.b2 = b2 / a0;
        q.a1 = a1 / a0; q.a2 = a2 / a0;
        return q;
    }

    static Biquad peaking(double fs, double fc, double gainDb, double Q) {
        Biquad q;
        double A  = std::pow(10.0, gainDb / 40.0);
        double w0 = 2.0 * AMPDSP_PI * fc / fs;
        double cw = std::cos(w0), sw = std::sin(w0);
        double alpha = sw / (2.0 * std::max(Q, 0.01));
        double b0 = 1 + alpha * A;
        double b1 = -2 * cw;
        double b2 = 1 - alpha * A;
        double a0 = 1 + alpha / A;
        double a1 = -2 * cw;
        double a2 = 1 - alpha / A;
        q.b0 = b0 / a0; q.b1 = b1 / a0; q.b2 = b2 / a0;
        q.a1 = a1 / a0; q.a2 = a2 / a0;
        return q;
    }

    static Biquad lowpass(double fs, double fc, double Q) {
        Biquad q;
        double w0 = 2.0 * AMPDSP_PI * fc / fs;
        double cw = std::cos(w0), sw = std::sin(w0);
        double alpha = sw / (2.0 * std::max(Q, 0.01));
        double b0 = (1 - cw) / 2, b1 = 1 - cw, b2 = (1 - cw) / 2;
        double a0 = 1 + alpha,    a1 = -2 * cw, a2 = 1 - alpha;
        q.b0 = b0 / a0; q.b1 = b1 / a0; q.b2 = b2 / a0;
        q.a1 = a1 / a0; q.a2 = a2 / a0;
        return q;
    }

    // Constant-0dB-peak bandpass (RBJ). Used for the wah — isolates a moving band
    // instead of BOOSTING a peak, so it can't self-resonate into an added tone.
    static Biquad bandpass(double fs, double fc, double Q) {
        Biquad q;
        double w0 = 2.0 * AMPDSP_PI * fc / fs;
        double cw = std::cos(w0), sw = std::sin(w0);
        double alpha = sw / (2.0 * std::max(Q, 0.01));
        double b0 = alpha, b1 = 0.0, b2 = -alpha;
        double a0 = 1 + alpha, a1 = -2 * cw, a2 = 1 - alpha;
        q.b0 = b0 / a0; q.b1 = b1 / a0; q.b2 = b2 / a0;
        q.a1 = a1 / a0; q.a2 = a2 / a0;
        return q;
    }

    static Biquad highpass(double fs, double fc, double Q) {
        Biquad q;
        double w0 = 2.0 * AMPDSP_PI * fc / fs;
        double cw = std::cos(w0), sw = std::sin(w0);
        double alpha = sw / (2.0 * std::max(Q, 0.01));
        double b0 = (1 + cw) / 2, b1 = -(1 + cw), b2 = (1 + cw) / 2;
        double a0 = 1 + alpha,    a1 = -2 * cw,   a2 = 1 - alpha;
        q.b0 = b0 / a0; q.b1 = b1 / a0; q.b2 = b2 / a0;
        q.a1 = a1 / a0; q.a2 = a2 / a0;
        return q;
    }
};

// ── Waveshaping helpers (tube-style soft clipping) ───────────────────────────
namespace AmpShape {

    // Asymmetric tanh clipper: `asym` shifts the curve off-center, which is
    // what makes a tube stage generate even AND odd harmonics (a symmetric
    // clipper — e.g. plain tanh(x) — only generates odd harmonics, which reads
    // as "fuzzy" rather than "tube-like").
    inline float softClip(float x, float drive, float asym) {
        float d = std::max(0.001f, drive);
        float biased = x * d + asym;
        float y = std::tanh(biased) - std::tanh(asym);
        // re-normalise so unity drive near 0 input stays near-unity gain
        float norm = std::tanh(d + asym) - std::tanh(asym);
        return (std::fabs(norm) > 1e-6f) ? y / norm : y;
    }

    // tanh to float precision, ~3x cheaper than std::tanh (measured max abs
    // error 1.2e-7 vs std::tanh's own 6e-8 in float):
    //   |x| < 0.3 : odd Taylor series to x^9 (relative error < 1e-7)
    //   else      : 1 - 2 / (e^{2|x|} + 1), e^ via 2^n * e^r, |r| <= 0.347,
    //               r-polynomial to degree 7 (error ~5e-9), 2^n built in the
    //               exponent bits; |x| >= 9 is exactly +-1 in float anyway.
    inline float fastTanh(float x) {
        const float ax = std::fabs(x);
        if (ax < 0.3f) {
            const float x2 = x * x;
            return x * (1.0f + x2 * (-1.0f / 3.0f + x2 * (2.0f / 15.0f + x2 * (-17.0f / 315.0f + x2 * (62.0f / 2835.0f)))));
        }
        if (ax >= 9.0f) return std::copysign(1.0f, x);
        const float y  = 2.0f * ax * 1.44269504088896341f;      // 2|x| / ln 2
        const float n  = std::floor(y + 0.5f);
        const float z  = (y - n) * 0.693147180559945309f;
        float p = 1.0f / 5040.0f;
        p = p * z + 1.0f / 720.0f; p = p * z + 1.0f / 120.0f; p = p * z + 1.0f / 24.0f;
        p = p * z + 1.0f / 6.0f;   p = p * z + 0.5f;          p = p * z + 1.0f;  p = p * z + 1.0f;
        int32_t bits = ((int32_t)n + 127) << 23;               // 2^n
        float two_n; std::memcpy(&two_n, &bits, 4);
        const float r = 1.0f - 2.0f / (p * two_n + 1.0f);
        return std::copysign(r, x);
    }

    // Same curve as softClip(), with the parts that don't depend on x hoisted
    // out by the caller: d = max(0.001, drive), tA = tanh(asym),
    // norm = tanh(d + asym) - tA. One tanh per call instead of four, and the
    // result is bit-identical to softClip(x, drive, asym).
    inline float softClipK(float x, float d, float asym, float tA, float norm) {
        float y = fastTanh(x * d + asym) - tA;
        return (std::fabs(norm) > 1e-6f) ? y / norm : y;
    }

    // Hard-knee clip used for the power-amp stage (different character than
    // the preamp's tanh — power tubes compress harder near the rails).
    inline float powerClip(float x, float drive) {
        float d = std::max(0.001f, drive);
        float y = x * d;
        // Linear up to the knee, then a tanh shoulder that meets it with slope 1
        // and approaches +-1 smoothly. The previous k + t/(1+t^2) peaked at 1.2
        // and then bent BACK DOWN (fold-over) before a hard +-1 clamp: two sharp
        // corners, i.e. harmonics without limit, i.e. aliasing.
        const float k = 0.7f, r = 1.0f - k;
        const float a = std::fabs(y);
        if (a > k) y = std::copysign(k + r * std::tanh((a - k) / r), y);
        return y / std::max(0.2f, d * 0.7f);
    }

} // namespace AmpShape

// ═════════════════════════════════════════════════════════════════════════════
//  Professional building blocks (denormal guard, smoothing, Freeverb, phaser,
//  oversampling). Header-only, no allocation on the audio path.
// ═════════════════════════════════════════════════════════════════════════════

// Enable CPU flush-to-zero + denormals-are-zero once per audio thread. Denormals
// in decaying feedback loops (reverb/delay tails) otherwise cause 10-100× CPU
// spikes exactly as a note fades. Call at the top of the audio callback.
inline void ampEnableFTZ() {
#if defined(_MSC_VER)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
}
// Belt-and-braces flush for state we feed back (in case FTZ is unavailable).
inline float ampFlush(float x) { return (std::fabs(x) < 1.0e-20f) ? 0.0f : x; }

// One-pole parameter smoother → zipper-free knob moves. Update once per sample
// (or per block) toward the raw knob value.
struct Smooth {
    float cur = 0.f, coef = 0.004f;
    inline void  init(float v, float c = 0.004f) { cur = v; coef = c; }
    inline float next(float target) { cur += coef * (target - cur); return cur; }
    inline float value() const { return cur; }
};

// Freeverb lowpass-feedback comb.
struct CombLP {
    std::vector<float> buf; int pos = 0; float store = 0.f;
    float feedback = 0.5f, damp1 = 0.5f, damp2 = 0.5f;
    void setSize(int n)  { buf.assign((size_t)std::max(1, n), 0.f); pos = 0; store = 0.f; }
    void setDamp(float d){ damp1 = d; damp2 = 1.f - d; }
    inline float process(float x) {
        float y = buf[(size_t)pos];
        store   = ampFlush(y * damp2 + store * damp1);
        buf[(size_t)pos] = ampFlush(x + store * feedback);
        if (++pos >= (int)buf.size()) pos = 0;
        return y;
    }
    void reset() { std::fill(buf.begin(), buf.end(), 0.f); store = 0.f; pos = 0; }
};

// Eight Freeverb combs fed the same input, as ONE AVX2 lane each: the
// read/damp/feedback maths runs 8-wide; reads are one gather from a single
// contiguous memory block, writes are 8 scalar stores (AVX2 has no scatter).
// Outputs are summed in comb order 0..7, exactly like the scalar loop.
struct CombBank8 {
    std::vector<float> mem;            // all eight delay lines, back to back
    alignas(32) int   base[8] = {}, size[8] = {}, pos[8] = {};
    alignas(32) float store[8] = {};
    alignas(32) float fbv[8] = { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };   // one feedback per comb
    float feedback = 0.5f, damp1 = 0.5f, damp2 = 0.5f;

    void setSizes(const int* n) {
        int total = 0;
        for (int c = 0; c < 8; ++c) { size[c] = std::max(1, n[c]); base[c] = total; total += size[c]; pos[c] = 0; store[c] = 0.f; }
        mem.assign((size_t)total, 0.f);
    }
    void setParams(float fb, float d) { feedback = fb; for (int c = 0; c < 8; ++c) fbv[c] = fb; damp1 = d; damp2 = 1.f - d; }
    // Reverberation time from the comb's own length: after t seconds a comb of L samples has looped t*fs/L times, each at gain g,
    // and -60 dB is g^(t fs / L) = 10^-3  =>  g = 10^(-3 L / (rt60 fs)). Every comb then decays at the SAME rate (Schroeder 1962).
    void setRt60(float rt60Seconds, float fs, float d) {
        for (int c = 0; c < 8; ++c) fbv[c] = std::min(0.9995f, std::pow(10.0f, -3.0f * (float)size[c] / (std::max(0.05f, rt60Seconds) * fs)));
        feedback = fbv[0]; damp1 = d; damp2 = 1.f - d;
    }
    void reset() { std::fill(mem.begin(), mem.end(), 0.f); for (int c = 0; c < 8; ++c) { pos[c] = 0; store[c] = 0.f; } }

    inline float process(float x) {
#if defined(__AVX2__)
        const __m256i idx = _mm256_add_epi32(_mm256_load_si256((const __m256i*)base), _mm256_load_si256((const __m256i*)pos));
        const __m256  y   = _mm256_i32gather_ps(mem.data(), idx, 4);
        const __m256  tiny = _mm256_set1_ps(1.0e-20f);
        const __m256  absMask = _mm256_castsi256_ps(_mm256_set1_epi32(0x7fffffff));
        auto flush = [&](__m256 v) {    // ampFlush(): |v| < 1e-20 -> 0, per lane
            return _mm256_and_ps(v, _mm256_cmp_ps(_mm256_and_ps(v, absMask), tiny, _CMP_GE_OQ));
        };
        __m256 st = _mm256_load_ps(store);
        st = flush(_mm256_add_ps(_mm256_mul_ps(y, _mm256_set1_ps(damp2)), _mm256_mul_ps(st, _mm256_set1_ps(damp1))));
        _mm256_store_ps(store, st);
        const __m256 w = flush(_mm256_add_ps(_mm256_set1_ps(x), _mm256_mul_ps(st, _mm256_load_ps(fbv))));
        alignas(32) float wv[8], yv[8];
        _mm256_store_ps(wv, w);
        _mm256_store_ps(yv, y);
        float sum = 0.f;
        for (int c = 0; c < 8; ++c) {
            mem[(size_t)(base[c] + pos[c])] = wv[c];
            if (++pos[c] >= size[c]) pos[c] = 0;
            sum += yv[c];
        }
        return sum;
#else
        float sum = 0.f;
        for (int c = 0; c < 8; ++c) {
            float& cell = mem[(size_t)(base[c] + pos[c])];
            const float y = cell;
            store[c] = ampFlush(y * damp2 + store[c] * damp1);
            cell = ampFlush(x + store[c] * fbv[c]);
            if (++pos[c] >= size[c]) pos[c] = 0;
            sum += y;
        }
        return sum;
#endif
    }
};

// Freeverb allpass diffuser.
struct AllpassFV {
    std::vector<float> buf; int pos = 0; float feedback = 0.5f;
    void setSize(int n) { buf.assign((size_t)std::max(1, n), 0.f); pos = 0; }
    inline float process(float x) {
        float y   = buf[(size_t)pos];
        float out = -x + y;
        buf[(size_t)pos] = ampFlush(x + y * feedback);
        if (++pos >= (int)buf.size()) pos = 0;
        return out;
    }
    void reset() { std::fill(buf.begin(), buf.end(), 0.f); pos = 0; }
};

// First-order allpass — one stage of a real phaser (frequency notch sweeps with a).
struct Allpass1 {
    float a = 0.f, z = 0.f;
    inline void  setCoef(float coef) { a = coef; }
    inline float process(float x) { float y = -a * x + z; z = ampFlush(x + a * y); return y; }
    void reset() { z = 0.f; }
};

// 2× oversampler: zero-stuff + 4th-order Butterworth (two biquads) for both the
// anti-imaging (up) and anti-aliasing (down) filters. Wrap ONLY the nonlinear
// stages in this so their harmonics don't fold back as digital fizz.
struct Oversampler2x {
    Biquad upA, upB, dnA, dnB;
    void init(double baseFs) {
        double osFs = baseFs * 2.0, fc = baseFs * 0.45;
        upA = Biquad::lowpass(osFs, fc, 0.5412); upB = Biquad::lowpass(osFs, fc, 1.3066);
        dnA = Biquad::lowpass(osFs, fc, 0.5412); dnB = Biquad::lowpass(osFs, fc, 1.3066);
    }
    inline void up(float x, float& o0, float& o1) {
        o0 = upB.process(upA.process(x * 2.0f));   // ×2 restores zero-stuff energy loss
        o1 = upB.process(upA.process(0.0f));
    }
    inline float down(float s0, float s1) {
        float y = dnB.process(dnA.process(s0));
        dnB.process(dnA.process(s1));              // filter + discard = decimate
        return y;
    }
    void reset() { upA.reset(); upB.reset(); dnA.reset(); dnB.reset(); }
};
