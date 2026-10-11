// AmpDsp.h
// Shared, header-only DSP primitives used by PickupModel and GuitarAmpSim:
// a standard RBJ-cookbook biquad (used as shelf/peak/lowpass/highpass) and a
// couple of small waveshaping helpers for tube-style soft clipping.
#pragma once
#include <cmath>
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
    inline void reset() { z1 = z2 = 0.0; }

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

    // Same curve as softClip(), with the parts that don't depend on x hoisted
    // out by the caller: d = max(0.001, drive), tA = tanh(asym),
    // norm = tanh(d + asym) - tA. One tanh per call instead of four, and the
    // result is bit-identical to softClip(x, drive, asym).
    inline float softClipK(float x, float d, float asym, float tA, float norm) {
        float y = std::tanh(x * d + asym) - tA;
        return (std::fabs(norm) > 1e-6f) ? y / norm : y;
    }

    // Hard-knee clip used for the power-amp stage (different character than
    // the preamp's tanh — power tubes compress harder near the rails).
    inline float powerClip(float x, float drive) {
        float d = std::max(0.001f, drive);
        float y = x * d;
        const float k = 0.7f;
        if (y > k)  y = k + (y - k) / (1.0f + (y - k) * (y - k));
        if (y < -k) y = -k + (y + k) / (1.0f + (y + k) * (y + k));
        return std::clamp(y, -1.0f, 1.0f) / std::max(0.2f, d * 0.7f);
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
