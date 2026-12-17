// AmpPedals2.h -- fourteen more stompboxes. The same conventions as AmpPedals.h: each pedal owns its knobs (plain floats the amp's
// screen points at) and its state, init() allocates everything once, process() never allocates, buffers are interleaved stereo.
//
//   Math pedals     FOLD (wavefolder), HARMONIC (Chebyshev), Z-PLANE (z^p, sin z, Moebius)
//   Chaos / texture LORENZ (a chaotic LFO), GLITCH (stutter / reverse / tape-stop), GRAIN (granular cloud / freeze),
//                   SPECTRA (spectral freeze / smear), STRING (Karplus-Strong and modal resonators), CORRUPT (bit flips)
//   Classic         HARM-TREM (the brownface tremolo), SWELL (auto volume swell), REVERSE (reverse delay), DROP (chord pitch shift)
//
// Every nonlinear shaper runs oversampled and, where the curve has an antiderivative, antiderivative-antialiased (ADAA).
// No FFT library is linked: the two spectral pedals use the small FFT at the top of this file.
#pragma once
#include "AmpPedals.h"
#include "AmpCircuit.h"
#include "AmpTube.h"   // the diode pair of DIST reuses the triode stage's table + ADAA evaluation
#include <complex>
#include <cstdint>

namespace pedals {

inline float hann(float t) { return 0.5f - 0.5f * std::cos(2.0f * kPi * t); }
// Fast trigonometry for the two spectral pedals, which need an angle and a sine and cosine for every bin of every frame (1000 to 4000 bins,
// every 512 to 2048 samples): the standard-library calls were half of their time. Errors: atan2 under 1e-5 rad (the minimax polynomial of
// Rajan et al. for atan on [0,1], with the usual quadrant folds), sin and cos under 4e-6 (Taylor to degree 9 / 10 after folding to +-pi/2).
inline float fatan2(float y, float x) {
    const float ax = std::fabs(x), ay = std::fabs(y), mx = std::max(ax, ay), mn = std::min(ax, ay);
    if (mx < 1e-30f) return 0.0f;
    const float a = mn / mx, a2 = a * a;
    float r = a * (0.9998660f + a2 * (-0.3302995f + a2 * (0.1801410f + a2 * (-0.0851330f + a2 * 0.0208351f))));
    if (ay > ax) r = 1.57079633f - r;
    if (x < 0.0f) r = 3.14159265f - r;
    return y < 0.0f ? -r : r;
}
inline void fsincos(float p, float& sn, float& cs) {
    p -= 6.28318531f * std::floor(p * 0.159154943f + 0.5f);          // to -pi..pi
    float sg = 1.0f;                                                  // fold to -pi/2..pi/2: cos changes sign, sin does not
    if (p > 1.57079633f) { p = 3.14159265f - p; sg = -1.0f; } else if (p < -1.57079633f) { p = -3.14159265f - p; sg = -1.0f; }
    const float x2 = p * p;
    sn = p * (1.0f + x2 * (-1.0f / 6.0f + x2 * (1.0f / 120.0f + x2 * (-1.0f / 5040.0f + x2 * (1.0f / 362880.0f)))));
    cs = sg * (1.0f + x2 * (-0.5f + x2 * (1.0f / 24.0f + x2 * (-1.0f / 720.0f + x2 * (1.0f / 40320.0f + x2 * (-1.0f / 3628800.0f))))));
}

struct Rng {   // xorshift32: no allocation, no locks, the same sequence on every machine
    uint32_t s = 0x9E3779B9u;
    inline uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    inline float uni() { return (float)(next() >> 8) * (1.0f / 16777216.0f); }          // [0, 1)
    inline float bi() { return 2.0f * uni() - 1.0f; }                                    // [-1, 1)
};
// sin(p) plus `shape` times the first odd harmonics of a square wave (sin3p/3 + sin5p/5 + sin7p/7), divided by its own peak: one LFO
// that goes from a sine to a choppy, squarer sweep without changing its depth. sin(kp) = sin(p) U_{k-1}(cos p): one sin and one cos.
struct LfoShape {
    float key = -1, peak = 1;
    static float raw(float p, float sh) {
        const float s = std::sin(p), c = std::cos(p), y = c * c;
        return s + sh * (s * (4.0f * y - 1.0f) * (1.0f / 3.0f) + s * (16.0f * y * y - 12.0f * y + 1.0f) * 0.2f + s * (64.0f * y * y * y - 80.0f * y * y + 24.0f * y - 1.0f) * (1.0f / 7.0f));
    }
    void update(float sh) { if (sh == key) return; key = sh; float pk = 0; for (int k = 0; k < 256; ++k) pk = std::max(pk, std::fabs(raw(2.0f * kPi * (float)k / 256.0f, sh))); peak = pk > 1e-6f ? 1.0f / pk : 1.0f; }
    float operator()(float p) const { return key < 0.001f ? std::sin(p) : raw(p, key) * peak; }
};

// ── a small complex FFT (radix 2, in place), and the short-time transform the two spectral pedals share ─────────────────────────────
struct Fft {
    int n = 0; std::vector<float> cr, ci; std::vector<int> rev;
    void init(int N) {
        n = N; cr.assign((size_t)N / 2, 0.f); ci = cr; rev.assign((size_t)N, 0);
        int lg = 0; while ((1 << lg) < N) ++lg;
        for (int i = 0; i < N / 2; ++i) { cr[(size_t)i] = (float)std::cos(2.0 * 3.14159265358979323846 * i / N); ci[(size_t)i] = (float)-std::sin(2.0 * 3.14159265358979323846 * i / N); }
        for (int i = 0; i < N; ++i) { int r = 0; for (int b = 0; b < lg; ++b) if (i & (1 << b)) r |= 1 << (lg - 1 - b); rev[(size_t)i] = r; }
    }
    void run(float* re, float* im, bool inverse) const {
        for (int i = 0; i < n; ++i) { const int j = rev[(size_t)i]; if (j > i) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); } }
        for (int len = 2; len <= n; len <<= 1) {
            const int half = len / 2, step = n / len;
            for (int i = 0; i < n; i += len) for (int k = 0; k < half; ++k) {
                const float wr = cr[(size_t)(k * step)], wi = inverse ? -ci[(size_t)(k * step)] : ci[(size_t)(k * step)];
                const int a = i + k, b = a + half;
                const float tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
            }
        }
        if (inverse) { const float s = 1.0f / (float)n; for (int i = 0; i < n; ++i) { re[i] *= s; im[i] *= s; } }
    }
};
// Hann-windowed frames of N samples every N/4 (the windows overlap-add to 1.5), a callback that edits bins 0..N/2 of each frame, and the
// frames added back. Latency: N samples, exactly (an overlap-add transform cannot answer sooner than one frame).
// The sound is real, so one frame is transformed as N/2 complex points (the even samples as the real part, the odd ones as the imaginary
// part) and split into the N/2+1 bins afterwards: half the work of a plain complex FFT, both ways.
struct Stft {
    int N = 0, H = 0, hop = 0, ip = 0, op = 0; Fft half; std::vector<float> win, inr, outr, tr, zr, zi, fr, fi, cs, sn;
    void init(int n) {
        N = n; H = n / 4; half.init(n / 2); win.assign((size_t)n, 0.f); cs.assign((size_t)n / 2 + 1, 0.f); sn = cs;
        for (int i = 0; i < n; ++i) win[(size_t)i] = hann((float)i / (float)n);
        for (int k = 0; k <= n / 2; ++k) { cs[(size_t)k] = (float)std::cos(2.0 * 3.14159265358979323846 * k / n); sn[(size_t)k] = (float)std::sin(2.0 * 3.14159265358979323846 * k / n); }
        inr.assign((size_t)n, 0.f); outr = inr; tr = inr; zr.assign((size_t)n / 2, 0.f); zi = zr; fr.assign((size_t)n / 2 + 1, 0.f); fi = fr; reset();
    }
    void reset() { std::fill(inr.begin(), inr.end(), 0.f); std::fill(outr.begin(), outr.end(), 0.f); ip = op = hop = 0; }
    static int sizeFor(double sr, double secs = 0.04) { int n = 256; while (n < sr * secs) n <<= 1; return n; }   // about 40 ms: 2048 at 48 kHz
    void forward() {   // tr (N real samples) -> fr, fi (bins 0..N/2)
        const int M = N / 2;
        for (int m = 0; m < M; ++m) { zr[(size_t)m] = tr[(size_t)(2 * m)]; zi[(size_t)m] = tr[(size_t)(2 * m + 1)]; }
        half.run(zr.data(), zi.data(), false);
        for (int k = 0; k <= M; ++k) {
            const int a = k == M ? 0 : k, b = k == 0 ? 0 : M - k;
            const float ar = 0.5f * (zr[(size_t)a] + zr[(size_t)b]), ai = 0.5f * (zi[(size_t)a] - zi[(size_t)b]);       // even samples' spectrum
            const float br = 0.5f * (zi[(size_t)a] + zi[(size_t)b]), bi = -0.5f * (zr[(size_t)a] - zr[(size_t)b]);     // odd samples' spectrum
            const float c = cs[(size_t)k], s = sn[(size_t)k];
            fr[(size_t)k] = ar + c * br + s * bi; fi[(size_t)k] = ai + c * bi - s * br;
        }
    }
    void inverse() {   // fr, fi (bins 0..N/2) -> tr
        const int M = N / 2;
        for (int k = 0; k < M; ++k) {
            const int b = M - k;
            const float er = 0.5f * (fr[(size_t)k] + fr[(size_t)b]), ei = 0.5f * (fi[(size_t)k] - fi[(size_t)b]);
            const float dr = 0.5f * (fr[(size_t)k] - fr[(size_t)b]), di = 0.5f * (fi[(size_t)k] + fi[(size_t)b]);
            const float c = cs[(size_t)k], s = sn[(size_t)k], orr = dr * c - di * s, oi = dr * s + di * c;
            zr[(size_t)k] = er - oi; zi[(size_t)k] = ei + orr;
        }
        half.run(zr.data(), zi.data(), true);
        for (int m = 0; m < M; ++m) { tr[(size_t)(2 * m)] = zr[(size_t)m]; tr[(size_t)(2 * m + 1)] = zi[(size_t)m]; }
    }
    template <class F> inline float process(float x, F&& fn) {
        inr[(size_t)ip] = x; if (++ip == N) ip = 0;
        const float y = outr[(size_t)op]; outr[(size_t)op] = 0.f; if (++op == N) op = 0;
        if (++hop >= H) {
            hop = 0;
            for (int i = 0; i < N; ++i) { int k = ip + i; if (k >= N) k -= N; tr[(size_t)i] = inr[(size_t)k] * win[(size_t)i]; }
            forward();
            fn(fr.data(), fi.data());
            fi[0] = 0.f; fi[(size_t)N / 2] = 0.f;   // DC and Nyquist of a real sound are real
            inverse();
            for (int i = 0; i < N; ++i) { int k = op + i; if (k >= N) k -= N; outr[(size_t)k] += tr[(size_t)i] * win[(size_t)i] * (1.0f / 1.5f); }
        }
        return y;
    }
};

// ── FOLD ─────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────
// A signal that grows past the threshold is not cut flat (clipping) but folded back down; with more drive it folds again and again.
//   SHAPE 0 sine fold:     y = sin(pi/2 * a * x).  For a note A cos(t) this is exactly sin(z cos t), z = pi/2 a A:
//                          sin(z cos t) = 2 sum_k (-1)^k J_{2k+1}(z) cos((2k+1) t): ODD harmonics sized by Bessel functions of the drive,
//                          so they move as you play harder (J_3 grows, then J_1 dies, then J_5 ...): the "blooming".
//         1 triangle fold: y = (2/pi) asin(sin(pi/2 * a * x)): the straight-line reflect of a Serge-style folding stage.
//   STAGES  fold the folded signal again (1..4), each with its own drive a.      SYMMETRY  a DC bias before the first stage: the even harmonics.
//   Each stage is first-order antiderivative-antialiased (F = -cos u for the sine, a piecewise parabola for the triangle) and the whole
//   thing runs oversampled. After it: a 15 Hz high-pass (the bias leaves DC) and the input's loudness.
// (The Lockhart / Serge circuits of Esqueda, Poentynen, Parker & Bilbao 2017 are solved there with the Lambert W function; this pedal
//  implements the folding transfer curves themselves, whose harmonic content is exact and checked below, not the circuit's constants.)
struct Fold {
    bool force = false;
    float on = 0, amount = 3.0f, sym = 0.0f, stages = 1.0f, shape = 0.0f, mix = 1.0f, level = 1.0f;
    aa::OversamplerN os; LevelMatch lm; double sr = 48000; int fac = 4;
    double x1[4] = {}, F1[4] = {}; float dcx = 0, dcy = 0;
    void init(double s) { sr = s; /* a pedal never converts its rate: the host runs it at the rate it needs (rateNeed) */ fac = 1; os.init(fac, 100.0, true); reset(); }
    void reset() { os.reset(); lm.init(sr, 1.0f); for (int i = 0; i < 4; ++i) { x1[i] = 0; F1[i] = 0; } dcx = dcy = 0; }
    static double triF(double u) {   // antiderivative of asin(sin u) (period 2 pi, mean zero: F is periodic)
        const double P = 3.14159265358979323846;
        double r = std::fmod(u + 0.5 * P, 2.0 * P); if (r < 0) r += 2.0 * P;
        const double v = r - 0.5 * P;
        return v <= 0.5 * P ? 0.5 * v * v : P * P / 8.0 + P * (v - 0.5 * P) - 0.5 * (v * v - P * P / 4.0);
    }
    double stage(int k, double u, bool tri) {   // one folding stage with first-order ADAA, in units of u
        const double d = u - x1[k];
        double y;
        if (tri) { const double F = triF(u); y = std::fabs(d) < 1e-6 ? std::asin(std::sin(0.5 * (u + x1[k]))) : (F - F1[k]) / d; F1[k] = F; y *= 2.0 / 3.14159265358979323846; }
        else     { const double F = -std::cos(u); y = std::fabs(d) < 1e-6 ? std::sin(0.5 * (u + x1[k])) : (F - F1[k]) / d; F1[k] = F; }
        x1[k] = u; return y;
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const int N = std::clamp((int)std::lround(stages), 1, 4); const bool tri = shape > 0.5f;
        const double g = 0.5 * 3.14159265358979323846 * std::max(0.1f, amount), bias = 0.6 * 0.5 * 3.14159265358979323846 * sym;
        const float R = 1.0f - 2.0f * kPi * 15.0f / (float)sr;
        float hs[16];
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            os.upBlock(x, hs);
            for (int j = 0; j < fac; ++j) {
                double y = hs[j];
                for (int k = 0; k < N; ++k) y = stage(k, g * y + (k == 0 ? bias : 0.0), tri);
                hs[j] = (float)y;
            }
            float y = os.downBlock(hs);
            const float hp = y - dcx + R * dcy; dcx = y; dcy = flush(hp);
            const float wet = lm.apply(x, hp) * level, o = x * (1.0f - mix) + wet * mix;
            b[2 * i] = o; b[2 * i + 1] = o;
        }
    }
};

// ── HARMONIC (Chebyshev) ─────────────────────────────────────────────────────────────────────────────────────────────────────────
// T_n(cos t) = cos(n t): feed a sine of full size through a sum of Chebyshev polynomials and it comes out as the same note with exactly the
// harmonics you asked for. Each knob is the size of one harmonic (H2..H5) relative to the note, so it is a harmonic EQ more than a drive.
// Chebyshev needs a full-scale input, so the input is divided by its own size first (a 12 Hz-smoothed RMS) and the size put back after:
// the harmonics stay the same at any playing level. On a chord it is "flavoured" rather than exact.
struct Cheb {
    bool force = false;
    float on = 0, h2 = 0.3f, h3 = 0.2f, h4 = 0.0f, h5 = 0.0f, level = 1.0f;
    aa::OversamplerN os; double sr = 48000; int fac = 2; float ms = 0, k12 = 0.001f; float dcx = 0, dcy = 0;
    void init(double s) { sr = s; /* a pedal never converts its rate: the host runs it at the rate it needs (rateNeed) */ fac = 1; os.init(fac, 100.0, true); k12 = (float)(1.0 - std::exp(-2.0 * 3.14159265 * 12.0 / s)); reset(); }
    void reset() { os.reset(); ms = 0; dcx = dcy = 0; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        // sum a_k T_k(x) with T1 = x kept at weight 1: the note itself, plus h2..h5. Horner in the monomial basis:
        // T2 = 2x^2 - 1, T3 = 4x^3 - 3x, T4 = 8x^4 - 8x^2 + 1, T5 = 16x^5 - 20x^3 + 5x
        const float c0 = -h2 + h4, c1 = 1.0f - 3.0f * h3 + 5.0f * h5, c2 = 2.0f * h2 - 8.0f * h4, c3 = 4.0f * h3 - 20.0f * h5, c4 = 8.0f * h4, c5 = 16.0f * h5;
        const float R = 1.0f - 2.0f * kPi * 15.0f / (float)sr;
        float hs[16];
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            ms += k12 * (x * x - ms);
            const float env = std::sqrt(2.0f * ms) + 1e-5f, inv = 1.0f / env;
            os.upBlock(x * inv, hs);
            for (int j = 0; j < fac; ++j) { const float u = std::clamp(hs[j], -1.3f, 1.3f); hs[j] = (((((c5 * u + c4) * u + c3) * u + c2) * u + c1) * u + c0); }
            const float y = os.downBlock(hs) * env;
            const float hp = y - dcx + R * dcy; dcx = y; dcy = flush(hp);   // the even terms bring a constant: out
            const float o = hp * level; b[2 * i] = o; b[2 * i + 1] = o;
        }
    }
};

// ── Z-PLANE ──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────
// The guitar as a turning number z = re + i im (the same phase splitter as sinh(z): a note A cos(t) becomes A e^(it)), mapped through a
// function of a complex variable; the real part is the sound. Nothing here makes a difference tone, and every term is a sum tone.
//   0 z^p      |z|^p e^(i p theta).  p = 2 doubles every frequency: a clean octave up. p = 0.5 halves them. p = 1.5 gives a fifth above.
//              The angle is followed sample to sample (z * conj(z_previous)) and unwrapped, so there is no branch cut: no click when the
//              angle crosses +-pi. Quiet noise is not blown up (|z|^p with p < 1 would): a 0.003 knee.
//              On a chord the louder note leads: z = a1 e^(i w1 t)(1 + r e^(i D t)) gives z^p = a1^p e^(i p w1 t) sum C(p,k) r^k e^(i k D t),
//              lines at p w1 + k D with binomial sizes (checked). Two notes of EXACTLY equal size make z pass through zero, where the angle
//              is undefined: z^p is then not a musical thing, by the maths and not by a bug.
//   1 sin z    = z - z^3/3! + z^5/5! - ...: odd harmonics, each of size A^n/n!, alternating in sign: hollower and more vocal than sinh.
//   2 Moebius  1/(1 - r z) - 1 = sum r^n z^n: a geometric series of harmonics, h_n = r^n. Near r = 1 it screams; |z| is kept <= 1 so it never blows up.
//   P (z^p), R (Moebius), A (the size of z for sin z) are separate knobs.
struct Zpl {
    bool force = false;
    float on = 0, shape = 0, p = 2.0f, r = 0.5f, drive = 1.0f, mix = 1.0f;
    // DYN (2026-12-15), the z^p map only: 0 z^p, the loudness |z|^p (P 2: the level SQUARED, so a note fades twice as fast in dB, the level
    // match turns its gain up as it fades and the next pick bursts through it: peaks 2.5-6x the dry, 8-15 dB over); 1 Even, the loudness |z| as
    // played and only the angle times P (the peaks stay near the dry). A preset without the key is 0, as it always sounded.
    float dyn = 1.0f;
    Hilbert hb; aa::OversamplerN osRe, osIm; LevelMatch lm; double sr = 48000; int fac = 2;
    double phi = 0; float pre = 1, pim = 0; float dcx = 0, dcy = 0;
    void init(double s) { sr = s; /* a pedal never converts its rate: the host runs it at the rate it needs (rateNeed) */ fac = 1; osRe.init(fac, 100.0, true); osIm.init(fac, 100.0, true); hb.init(s); reset(); }
    void reset() { osRe.reset(); osIm.reset(); hb.reset(); lm.init(sr, 1.0f); phi = 0; pre = 1; pim = 0; dcx = dcy = 0; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const int sh = std::clamp((int)std::lround(shape), 0, 2);
        const float R = 1.0f - 2.0f * kPi * 15.0f / (float)sr;
        float ur[16], ui[16], yo[16];
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            float re, im; hb.process(x, re, im);
            float y;
            if (sh == 0) {
                const float mag = std::sqrt(re * re + im * im);
                const double cr = (double)re * pre + (double)im * pim, ci = (double)im * pre - (double)re * pim;   // z * conj(z previous)
                if (mag > 1e-7f && (pre * pre + pim * pim) > 1e-14f) { phi += (double)p * (double)fatan2((float)ci, (float)cr); phi -= 6.283185307179586 * std::floor(phi / 6.283185307179586 + 0.5); }
                pre = re; pim = im;
                // R: in this map, how hard it is hit (an input gain 0.5 + R: 1 at its default 0.5); in the Moebius map it is the pole's radius
                float sphi, cphi; fsincos((float)phi, sphi, cphi); const float m1 = mag * drive * (0.5f + r); y = (dyn > 0.5f ? m1 : std::pow(m1, p)) * cphi * (mag / (mag + 0.003f)); (void)sphi;
            } else {
                osRe.upBlock(re, ur); osIm.upBlock(im, ui);
                for (int j = 0; j < fac; ++j) {
                    const float rg = sh == 1 ? 0.5f + r : 1.0f;   // R in the sin map: how hard it is hit (1 at its default 0.5, as before)
                    float zr = ur[j] * drive * rg, zi = ui[j] * drive * rg; const float e = std::sqrt(zr * zr + zi * zi);
                    if (sh == 1) { const float lim = e > 2.0f ? 2.0f / e : 1.0f; zr *= lim; zi *= lim; yo[j] = std::sin(zr) * std::cosh(zi); }               // Re sin(zr + i zi)
                    else { const float lim = e > 1.0f ? 1.0f / e : 1.0f; zr *= lim; zi *= lim; const float dr = 1.0f - r * zr, di = r * zi; yo[j] = dr / (dr * dr + di * di) - 1.0f; }   // Re 1/(1 - r z) - 1
                }
                y = osRe.downBlock(yo);
            }
            const float hp = y - dcx + R * dcy; dcx = y; dcy = flush(hp);
            const float wet = lm.apply(x, hp), o = x * (1.0f - mix) + wet * mix; b[2 * i] = o; b[2 * i + 1] = o;
        }
    }
};

// ── LORENZ: a chaotic LFO ────────────────────────────────────────────────────────────────────────────────────────────────────────
// Instead of a sine, the Lorenz system  x' = s (y - x),  y' = x (rho - z) - y,  z' = x y - b z  (s = 10, b = 8/3) is integrated live (4th-order
// Runge-Kutta, 1 kHz control rate, linear interpolation between steps); the x coordinate, scaled to -1..1 (by 2.2 sqrt(b (rho - 1)), the size of the wings), moves one thing. It never repeats.
//   SPEED  how fast time runs in the system (1 = the textbook speed: the butterfly's wings are swapped every second or two)
//   CHAOS  rho from 14 (the orbit spirals into a still point: calm) through 24.7 (chaos starts) to 50 (wide, nervous)
//   DEPTH  how far it moves the target.    TARGET  0 filter cutoff (200 Hz..4 kHz, a resonant low-pass)  1 pitch (vibrato)  2 volume  3 pan
struct Lorenz {
    bool force = false;
    float on = 0, target = 0, speed = 1.0f, chaos = 0.6f, depth = 0.5f;
    double X = 1, Y = 1, Z = 1; float cur = 0, nxt = 0, ph = 1.0f; double sr = 48000; float lfo = 0; long steps = 0;
    std::vector<float> L, R; int w = 0; float s1L = 0, s2L = 0, s1R = 0, s2R = 0;
    void init(double s) { sr = s; X = 1.0; Y = 1.0; Z = 1.0; steps = 0; cur = nxt = 0; ph = 1; L.assign((size_t)(s * 0.04) + 8, 0.f); R = L; w = 0; reset(); }
    void reset() { std::fill(L.begin(), L.end(), 0.f); std::fill(R.begin(), R.end(), 0.f); s1L = s2L = s1R = s2R = 0; }
    static void deriv(double rho, double x, double y, double z, double& dx, double& dy, double& dz) { dx = 10.0 * (y - x); dy = x * (rho - z) - y; dz = x * y - (8.0 / 3.0) * z; }
    void step(double h, double rho) {   // one RK4 step of h system-time units
        double k1x, k1y, k1z, k2x, k2y, k2z, k3x, k3y, k3z, k4x, k4y, k4z;
        deriv(rho, X, Y, Z, k1x, k1y, k1z);
        deriv(rho, X + 0.5 * h * k1x, Y + 0.5 * h * k1y, Z + 0.5 * h * k1z, k2x, k2y, k2z);
        deriv(rho, X + 0.5 * h * k2x, Y + 0.5 * h * k2y, Z + 0.5 * h * k2z, k3x, k3y, k3z);
        deriv(rho, X + h * k3x, Y + h * k3y, Z + h * k3z, k4x, k4y, k4z);
        X += h / 6.0 * (k1x + 2 * k2x + 2 * k3x + k4x); Y += h / 6.0 * (k1y + 2 * k2y + 2 * k3y + k4y); Z += h / 6.0 * (k1z + 2 * k2z + 2 * k3z + k4z);
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const double rho = 14.0 + 36.0 * std::clamp((double)chaos, 0.0, 1.0), ctrl = std::max(250.0, std::min(1000.0, sr / 48.0));   // control rate (Hz)
        const double h = (double)speed / ctrl, stepS = ctrl / sr;
        const double scale = 1.0 / (2.2 * std::sqrt((8.0 / 3.0) * (rho - 1.0)));   // the wings reach about twice the fixed point sqrt(b (rho - 1)): x is scaled to stay inside -1..1   // system time per control step; control steps per sample
        const int tg = std::clamp((int)std::lround(target), 0, 3);
        for (size_t i = 0; i < n; ++i) {
            ph += (float)stepS; while (ph >= 1.0f) { ph -= 1.0f; cur = nxt; step(h, rho); ++steps; nxt = (float)std::clamp(X * scale, -1.2, 1.2); }
            lfo = cur + (nxt - cur) * ph;
            float l = b[2 * i], r = b[2 * i + 1];
            if (tg == 0) {          // resonant low-pass (state-variable), cutoff 200 Hz..4 kHz on a log scale
                const float fc = 800.0f * std::exp2(2.2f * depth * lfo * 0.9f + 0.0f), f = 2.0f * std::sin(kPi * std::clamp(fc, 100.0f, 8000.0f) / (float)sr), q = 0.35f;
                float* s1[2] = { &s1L, &s1R }; float* s2[2] = { &s2L, &s2R }; float in[2] = { l, r };
                for (int c = 0; c < 2; ++c) { const float hp = in[c] - *s2[c] - q * *s1[c]; *s1[c] += f * hp; *s2[c] += f * *s1[c]; in[c] = *s2[c]; }
                l = in[0]; r = in[1];
            } else if (tg == 1) {   // vibrato: a delay moved by the LFO (+-6 ms at full depth, 40 ms ring)
                L[(size_t)w] = l; R[(size_t)w] = r;
                const float d = (0.0075f + 0.006f * depth * lfo) * (float)sr;
                l = readRing(L, w, d); r = readRing(R, w, d); if (++w >= (int)L.size()) w = 0;
            } else if (tg == 2) { const float g = 1.0f - depth * (0.5f - 0.5f * lfo); l *= g; r *= g; }   // volume
            else { const float a = std::clamp(depth * lfo, -1.0f, 1.0f) * 0.78539816f; const float gl = std::cos(a + 0.78539816f) * 1.4142136f, gr = std::sin(a + 0.78539816f) * 1.4142136f; const float m = 0.5f * (l + r); l = m * gl; r = m * gr; }   // pan
            b[2 * i] = l; b[2 * i + 1] = r;
        }
    }
};

// ── GLITCH: stutter, reverse, tape-stop ──────────────────────────────────────────────────────────────────────────────────────────
// A ring buffer records all the time; the pedal cuts the sound into slices of SIZE ms and, on each slice, with probability CHANCE, replaces
// what you play by one of three things (all spliced with 3 ms raised-cosine fades, so there are no clicks):
//   0 Stutter    the last quarter-slice, looped four times        1 Reverse   the slice just played, backwards
//   2 Tape-stop  the sound slows to a halt like a tape machine losing power: read speed falls linearly from 1 to 0 over the slice, pitch with it
// The random numbers come from a fixed-seed generator: the same pattern every run.
struct Glitch {
    bool force = false;
    float on = 0, mode = 0, sizeMs = 150, chance = 0.5f, mix = 1.0f;
    std::vector<float> L; int w = 0, cap = 0; double sr = 48000; Rng rng; long pos = 0, sliceLen = 0, sliceStart = 0; bool active = false; int mAct = 0;
    float head = 0; long trigW = 0; float fade = 0;
    void init(double s) { sr = s; cap = (int)(s * 1.0) + 8; L.assign((size_t)cap, 0.f); reset(); }
    void reset() { std::fill(L.begin(), L.end(), 0.f); w = 0; pos = 0; sliceLen = 0; sliceStart = 0; active = false; head = 0; fade = 0; rng = Rng{}; }
    inline int wrap(long i) const { long m = i % cap; if (m < 0) m += cap; return (int)m; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const long len = std::clamp((long)(sizeMs * 0.001 * sr), 256L, (long)cap - 64);
        const int xf = std::max(8, (int)(0.003 * sr)); const long quarter = std::max(64L, len / 4);
        for (size_t i = 0; i < n; ++i) {
            const float inL = b[2 * i], inR = b[2 * i + 1];
            L[(size_t)w] = 0.5f * (inL + inR);   // one ring, the two sides summed
            if (pos >= sliceLen) {   // a new slice
                pos = 0; sliceLen = len;
                active = rng.uni() < chance; mAct = std::clamp((int)std::lround(mode), 0, 2); trigW = w; head = 0;
            }
            float gl = inL, gr = inR;
            if (active) {
                float a = 0, c = 0;
                if (mAct == 0) {            // stutter: loop the quarter-slice that ended where the slice began
                    const long k = pos % quarter; a = c = L[(size_t)wrap(trigW - quarter + k)];
                    const float f = std::min(1.0f, std::min((float)k, (float)(quarter - k)) / (float)xf); a *= f; c *= f;   // each repeat fades in and out
                } else if (mAct == 1) {     // reverse: the slice before this one, from its end to its start
                    a = c = L[(size_t)wrap(trigW - pos)];
                } else {                    // tape stop: head speed 1 -> 0 across the slice
                    const float speed = 1.0f - (float)pos / (float)sliceLen; head += speed;
                    const double rp = (double)trigW + (double)head - 1.0; const int i0 = wrap((long)std::floor(rp)); const float fr = (float)(rp - std::floor(rp)); const int i1 = i0 + 1 == cap ? 0 : i0 + 1;
                    a = c = L[(size_t)i0] * (1 - fr) + L[(size_t)i1] * fr;
                    a *= std::min(1.0f, speed * 4.0f + 0.0f); c *= std::min(1.0f, speed * 4.0f);   // the last stretch fades with the speed
                }
                const float e = std::min(1.0f, std::min((float)pos, (float)(sliceLen - pos)) / (float)xf);   // the splice at each slice edge
                gl = inL * (1.0f - e) + a * e; gr = inR * (1.0f - e) + c * e;
            }
            b[2 * i] = inL * (1.0f - mix) + gl * mix; b[2 * i + 1] = inR * (1.0f - mix) + gr * mix;
            if (++w >= cap) w = 0; ++pos;
        }
    }
};

// ── GRAIN: a cloud ───────────────────────────────────────────────────────────────────────────────────────────────────────────────
// The last 1.5 s of sound is cut into small windowed (Hann) grains of SIZE ms. Each grain starts at a random place in the past (SPREAD
// widens how far back), plays at a random pitch (SPREAD: up to +-12 semitones), at a random place in the stereo field, and DENSITY says how
// many start per second. FREEZE stops recording: the cloud keeps playing the moment you froze. The grain count is capped at 48 and the
// loudness is divided by sqrt(grains playing at once) (random-phase grains add in power).
struct Grain {
    bool force = false;
    float on = 0, sizeMs = 80, dens = 20, spread = 0.3f, freeze = 0, mix = 0.5f;
    struct G { float pos = 0, rate = 1, len = 0, age = 1e9f, gl = 0.7f, gr = 0.7f; bool live = false; };
    static constexpr int kG = 48; G g[kG]; std::vector<float> buf; int w = 0, cap = 0; double sr = 48000; Rng rng; float wait = 0; float pw = 0;
    void init(double s) { sr = s; cap = (int)(s * 1.5) + 8; buf.assign((size_t)cap, 0.f); reset(); }
    void reset() { std::fill(buf.begin(), buf.end(), 0.f); w = 0; for (auto& q : g) q = G{}; wait = 0; rng = Rng{}; pw = 0; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float len = std::max(16.0f, sizeMs * 0.001f * (float)sr), meanGap = (float)sr / std::max(1.0f, dens);
        const float norm = 1.63f / std::sqrt(std::max(1.0f, dens * sizeMs * 0.001f));   // 1.63 = 1/sqrt(mean of Hann^2): a cloud of random-phase grains is as loud as what went in
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            if (freeze < 0.5f) { buf[(size_t)w] = x; if (++w >= cap) w = 0; }
            if (--wait <= 0.0f) {   // a grain starts: jittered spacing
                wait = meanGap * (0.5f + rng.uni());
                for (auto& q : g) if (!q.live) {
                    const float back = len + spread * rng.uni() * 0.9f * (float)cap * 0.9f;          // how far in the past it starts (at least its own length)
                    const float st = spread * 12.0f * rng.bi(); const float pan = spread * 0.9f * rng.bi();
                    q.rate = std::exp2(st / 12.0f); q.len = len; q.age = 0; q.live = true; q.pos = (float)w - std::min(back, (float)cap - 4.0f - len * q.rate);
                    const float a = (pan + 1.0f) * 0.78539816f; q.gl = std::cos(a); q.gr = std::sin(a); break;   // equal power across the picture
                }
            }
            float oL = 0, oR = 0;
            for (auto& q : g) if (q.live) {
                const float e = hann(q.age / q.len);
                float p = q.pos; while (p < 0) p += (float)cap; while (p >= (float)cap) p -= (float)cap;
                const int i0 = (int)p; const float fr = p - (float)i0; const int i1 = i0 + 1 == cap ? 0 : i0 + 1;
                const float v = (buf[(size_t)i0] * (1 - fr) + buf[(size_t)i1] * fr) * e; oL += v * q.gl; oR += v * q.gr;
                q.pos += q.rate; q.age += 1.0f; if (q.age >= q.len) q.live = false;
            }
            oL *= norm; oR *= norm;
            b[2 * i] += oL * mix; b[2 * i + 1] += oR * mix;   // the cloud is added to the playing
        }
    }
};

// ── SPECTRA: spectral freeze and smear ───────────────────────────────────────────────────────────────────────────────────────────
// A short-time Fourier transform (frames of about 40 ms, a quarter-frame hop, Hann windows). FREEZE holds the magnitude of every frequency
// at the moment you pressed it and keeps turning each one at its OWN measured frequency (from the phase change between two frames: the phase
// vocoder of Flanagan and Golden, as refined by Dolson 1986 and Laroche & Dolson 1999), so a frozen chord is an endless, perfectly still pad.
// SMEAR averages the magnitudes over time (the sound hangs and runs together, glassy and smooth); BLUR adds a random shift to each phase
// every frame (the pad turns into wind). The pad is ADDED to what you play (MIX); live, it is as loud as SMEAR says. Latency of the pad: one frame.
struct Spectra {
    bool force = false;
    float on = 0, freeze = 0, smear = 0.5f, blur = 0.2f, mix = 0.5f;
    Stft st; int N = 2048, K = 1025; std::vector<float> prevPh, freqRad, avg, fMag, fFreq, synPh; Rng rng; double sr = 48000;
    void init(double s) { sr = s; N = Stft::sizeFor(s); K = N / 2 + 1; st.init(N); prevPh.assign((size_t)K, 0.f); freqRad = avg = fMag = fFreq = synPh = prevPh; reset(); }
    void reset() { st.reset(); for (auto* v : { &prevPh, &freqRad, &avg, &fMag, &fFreq, &synPh }) std::fill(v->begin(), v->end(), 0.f); rng = Rng{}; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const bool fr = freeze > 0.5f; const float sm = std::clamp(smear, 0.0f, 1.0f) * 0.97f, bl = std::clamp(blur, 0.0f, 1.0f) * kPi;
        const float wet = fr ? 1.0f : std::clamp(smear, 0.0f, 1.0f);
        const float hopF = (float)(N / 4), twoPi = 2.0f * kPi;
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            const float y = st.process(x, [&](float* re, float* im) {
                for (int k = 0; k < K; ++k) {
                    const size_t q = (size_t)k;
                    const float m = std::sqrt(re[k] * re[k] + im[k] * im[k]), ph = fatan2(im[k], re[k]);
                    const float om = twoPi * (float)k / (float)N; float dev = ph - prevPh[q] - om * hopF; dev -= twoPi * std::floor(dev / twoPi + 0.5f);
                    freqRad[q] = om + dev / hopF; prevPh[q] = ph;   // this bin's own frequency, from the phase change between two frames
                    float mag;
                    if (!fr) { avg[q] += (1.0f - sm) * (m - avg[q]); synPh[q] = ph; fMag[q] = avg[q]; fFreq[q] = freqRad[q]; mag = avg[q]; }   // live: follow, and keep the last state ready
                    else { synPh[q] += fFreq[q] * hopF; synPh[q] -= twoPi * std::floor(synPh[q] / twoPi + 0.5f); mag = fMag[q]; }            // frozen: every bin turns at its own frequency
                    const float p = synPh[q] + bl * rng.bi();   // BLUR is added to what is heard, not to the state
                    float sn, cs; fsincos(p, sn, cs); re[k] = mag * cs; im[k] = mag * sn;
                }
            });
            const float o = x + y * wet * mix; b[2 * i] = o; b[2 * i + 1] = o;
        }
    }
};

// ── STRING: a resonator ──────────────────────────────────────────────────────────────────────────────────────────────────────────
// What you play excites a virtual instrument tuned to PITCH (a MIDI note: 52 = E3), ringing for DECAY seconds (T60: the time to fall 60 dB).
//   0 String  Karplus-Strong (1983): a delay line of fs/f0 samples with a loss filter in its loop, tuned with a first-order all-pass
//             (Jaffe & Smith 1983). The loop gain is 10^(-3 L / (T60 fs)) per round trip, which is exactly T60; MATERIAL is the loss filter:
//             0 bright (steel) to 1 dark (nylon, wood). The filter has unity gain at DC, so it can only make the ring shorter: always stable.
//   1 Bar     six 2-pole resonators at the free-bar partials 1 : 2.756 : 5.404 : 8.933 : 13.34 : 18.64 (Rossing), higher partials dying faster
//   2 Bell    six resonators at the partials of a church bell (hum 0.5, prime 1, tierce 1.183, quint 1.506, nominal 2, 2.514 x the prime)
//   MATERIAL in the two modal modes squeezes the decay of the upper partials (0 = glass, long; 1 = wood, damped).
struct StringR {
    bool force = false;
    float on = 0, mode = 0, pitch = 52, decay = 2.5f, material = 0.5f, mix = 0.4f;
    std::vector<float> dl[2]; int wp = 0, cap = 0; float lpz[2] = { 0, 0 }, apx[2] = { 0, 0 }, apy[2] = { 0, 0 }; double sr = 48000;
    struct Mode { double b0 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0; } mo[2][6]; float keyP = -1, keyD = -1, keyM = -1, keyMode = -1;
    float gLoop = 0, sL = 0.3f, apA = 0, inGain = 1; int intD = 1;
    void init(double s) { sr = s; cap = (int)(s / 27.0) + 8; for (auto& d : dl) d.assign((size_t)cap, 0.f); reset(); }
    void reset() { for (auto& d : dl) std::fill(d.begin(), d.end(), 0.f); wp = 0; lpz[0] = lpz[1] = apx[0] = apx[1] = apy[0] = apy[1] = 0; for (auto& r : mo) for (auto& m : r) m.z1 = m.z2 = 0; keyP = -1; }
    static double hz(float midi) { return 440.0 * std::pow(2.0, ((double)midi - 69.0) / 12.0); }
    void design(int md) {
        const double f0 = hz(pitch), T = std::max(0.05f, decay);
        if (md == 0) {
            sL = 0.5f * std::clamp(material, 0.0f, 1.0f) * 0.9f + 0.02f;            // loss filter H(z) = (1 - s) + s z^-1: gain 1 at DC, group delay s samples
            const double L = sr / f0, total = L - (double)sL;                            // one round trip is L samples; the loss filter's own delay comes out of the line
            const int ip = (int)std::floor(total - 0.5); const double d = total - ip;      // the rest, d in [0.5, 1.5), is made by a first-order all-pass
            intD = std::max(1, ip); apA = (float)((1.0 - d) / (1.0 + d));
            gLoop = (float)std::pow(10.0, -3.0 * L / (T * sr)); inGain = std::min(1.0f, 4.0f * (1.0f - gLoop));
        } else {
            static const double bar[6] = { 1, 2.756, 5.404, 8.933, 13.344, 18.638 }, bell[6] = { 0.5, 1.0, 1.183, 1.506, 2.0, 2.514 };
            for (int k = 0; k < 6; ++k) {
                const double f = f0 * (md == 1 ? bar[k] : bell[k]);
                const double t60 = T / (1.0 + (0.6 + 2.5 * material) * k);                // the upper partials die sooner
                const double r = std::pow(10.0, -3.0 / (t60 * sr)), w = 2.0 * 3.14159265358979323846 * std::min(f, sr * 0.45) / sr;
                Mode& m = mo[0][k]; m.a1 = -2.0 * r * std::cos(w); m.a2 = r * r; m.b0 = f < sr * 0.45 ? (1.0 - r * r) * std::sin(w) : 0.0;   // unit gain at the peak
                mo[1][k].b0 = m.b0; mo[1][k].a1 = m.a1; mo[1][k].a2 = m.a2;
            }
        }
        keyP = pitch; keyD = decay; keyM = material; keyMode = (float)md;
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const int md = std::clamp((int)std::lround(mode), 0, 2);
        if (keyP != pitch || keyD != decay || keyM != material || keyMode != (float)md) design(md);
        for (size_t i = 0; i < n; ++i) {
            float o[2];
            for (int c = 0; c < 2; ++c) {
                const float x = b[2 * i + c]; float y;
                if (md == 0) {
                    int ri = wp - intD; if (ri < 0) ri += cap;
                    const float del = dl[c][(size_t)ri];
                    const float ap = apA * (del - apy[c]) + apx[c]; apx[c] = del; apy[c] = flush(ap);    // all-pass: y = a (x - y1) + x1
                    const float lp = (1.0f - sL) * ap + sL * lpz[c]; lpz[c] = ap;                          // the loss filter
                    y = lp * gLoop; dl[c][(size_t)wp] = flush(x * inGain + y);
                } else {
                    double s2 = 0; for (int k = 0; k < 6; ++k) { Mode& m = mo[c][k]; const double yy = m.b0 * x - m.a1 * m.z1 - m.a2 * m.z2; m.z2 = m.z1; m.z1 = std::fabs(yy) < 1e-30 ? 0.0 : yy; s2 += yy; }
                    y = (float)s2 * 0.5f;
                }
                o[c] = y / (1.0f + std::fabs(y));   // a soft ceiling: a note that matches the pitch builds the ring up a long way
            }
            if (md == 0) { if (++wp >= cap) wp = 0; }
            b[2 * i] += o[0] * mix * 2.0f; b[2 * i + 1] += o[1] * mix * 2.0f;   // the guitar stays; the instrument rings with it
        }
    }
};

// ── CORRUPT: bit flips ───────────────────────────────────────────────────────────────────────────────────────────────────────────
// The sound is turned into 16-bit whole numbers (first rounded to BITS bits), and at random moments one bit of the number is flipped (an XOR
// with 1 << b). A low bit is a click of noise a few steps big; the top bit turns the sample over by half the range. CHANCE is how often (flips
// per second = 4000 CHANCE^2); WHICH is which bit, from the lowest (0) to the sign bit (1), picked within +-1 of that place.
struct Corrupt {
    bool force = false;
    float on = 0, bits = 12, chance = 0.2f, which = 0.6f, mix = 1.0f;   // WHICH 0.6: bits you hear (the old 0.3 flipped bits ~66 dB down)
    Rng rng; double sr = 48000; long lastFlip = 0;
    void init(double s) { sr = s; envRel = (float)std::exp(-1.0 / (0.060 * s)); reset(); }
    void reset() { rng = Rng{}; env = 0; flip = false; hold = 0; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const int nb = std::clamp((int)std::lround(bits), 4, 16); const int sh = 16 - nb;   // zero the lowest (16 - bits) bits: a coarser word
        // WHICH spans the bits that are kept (the lowest kept one .. the sign's neighbour): every position of the knob is heard
        const float p = 4000.0f * chance * chance / (float)sr; const int centre = sh + (int)std::lround(std::clamp(which, 0.0f, 1.0f) * (float)(14 - sh));
        for (size_t i = 0; i < n; ++i) for (int c = 0; c < 2; ++c) {
            int v = (int)std::lround(std::clamp(b[2 * i + c], -1.0f, 32767.0f / 32768.0f) * 32768.0f);
            v = std::clamp(v, -32768, 32767); v = (v >> sh) << sh;
            if (c == 0) {   // an event corrupts a short run of words (1-8 samples), like a damaged stretch of a stream, not a single sample
                // (2026-12-11) only while something is playing: a stream of silence carries no data to damage (it clicked forever with no guitar)
                const float a = std::max(std::fabs(b[2 * i]), std::fabs(b[2 * i + 1])); env = a > env ? a : env * envRel;
                if (env < 0.001f) { flip = false; hold = 0; }   // below -60 dBFS (with a 60 ms release): quiet
                else if (hold > 0) --hold; else { flip = rng.uni() < p; if (flip) { bit = std::clamp(centre + (int)(rng.next() % 3) - 1, sh, 15); hold = 1 + (int)(rng.next() % 8); if (sr != 48000.0) hold = std::max(1, (int)std::lround(hold * sr / 48000.0)); } }   // (2026-12-15) the run lasts the same TIME at every rate (was 4x shorter, -6 dB, at 192 kHz); 48 kHz unchanged
            }
            if (flip) v = (int)(int16_t)((uint16_t)v ^ (uint16_t)(1u << bit));
            b[2 * i + c] = b[2 * i + c] * (1.0f - mix) + ((float)v / 32768.0f) * mix;
        }
    }
    bool flip = false; int bit = 0, hold = 0; float env = 0, envRel = 0.9997f;
};

// ── HARM-TREM: the brownface tremolo ─────────────────────────────────────────────────────────────────────────────────────────────
// Fender's harmonic tremolo splits the sound into lows and highs and swells one while the other fades: the two bands throb in OPPOSITE phase,
// which is a softer, swirling, almost phaser-like pulse. The split is a 4th-order Linkwitz-Riley crossover (two Butterworth stages each):
// its low and high outputs add up to a flat magnitude (an all-pass) when nothing moves, so DEPTH 0 is exactly the plain guitar.
//   gain_low = 1 - D/2 (1 + s),  gain_high = 1 - D/2 (1 - s),  s = the LFO (-1..1);  SHAPE squares the LFO (sine -> a lamp-like choppy sweep)
struct HarmTrem {
    bool force = false;
    float on = 0, rate = 4.5f, depth = 0.6f, xover = 700, shape = 0;
    Bq lp[2][2], hp[2][2]; float keyX = -1; double sr = 48000; float phase = 0; LfoShape lfo;
    void init(double s) { sr = s; keyX = -1; reset(); }
    void reset() { for (auto& a : lp) for (auto& q : a) q.reset(); for (auto& a : hp) for (auto& q : a) q.reset(); phase = 0; }
    void design() {
        const double w = 2 * kPi * xover / sr, al = std::sin(w) / (2 * 0.70710678), c = std::cos(w);   // Butterworth Q = 1/sqrt(2)
        for (int ch = 0; ch < 2; ++ch) for (int k = 0; k < 2; ++k) {
            lp[ch][k].set((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
            hp[ch][k].set((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
        }
        keyX = xover;
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        if (keyX != xover) design();
        lfo.update(shape); const float dp = 2.0f * kPi * rate / (float)sr;
        for (size_t i = 0; i < n; ++i) {
            phase += dp; if (phase > 2 * kPi) phase -= 2 * kPi;
            const float s = lfo(phase), gl = 1.0f - 0.5f * depth * (1.0f + s), gh = 1.0f - 0.5f * depth * (1.0f - s);
            for (int c = 0; c < 2; ++c) {
                const float x = b[2 * i + c];
                const float lo = lp[c][1].process(lp[c][0].process(x)), hi = hp[c][1].process(hp[c][0].process(x));
                b[2 * i + c] = lo * gl + hi * gh;
            }
        }
    }
};

// ── SWELL: an automatic volume swell ─────────────────────────────────────────────────────────────────────────────────────────────
// Takes the pick attack off every note and fades it in, like rolling a volume pedal. A new note is found when a fast envelope (2 ms) jumps
// above a slow one (40 ms) by SENSITIVITY, with a re-arm time of 90 ms so that a long note does not trigger twice. The sound is delayed
// 5 ms (the pedal's only latency) so the gain is already at zero when the attack arrives; then the gain rises 0 -> 1 over RISE ms.
// CURVE 0 linear, 1 ear-like (a squared swell: slow start, quick finish, the way loudness is heard).
struct Swell {
    bool force = false;
    float on = 0, sens = 0.5f, riseMs = 400, curve = 0.5f;
    std::vector<float> L, R; int w = 0, dly = 0; double sr = 48000; float fast = 0, slow = 0, gain = 1, t = 1; int hold = 0; float kf = 0, ks = 0;
    void init(double s) { sr = s; dly = std::max(4, (int)(0.003 * s)); L.assign((size_t)dly + 4, 0.f); R = L; kf = (float)(1.0 - std::exp(-1.0 / (0.002 * s))); ks = (float)(1.0 - std::exp(-1.0 / (0.040 * s))); reset(); }
    void reset() { std::fill(L.begin(), L.end(), 0.f); std::fill(R.begin(), R.end(), 0.f); w = 0; fast = slow = 0; gain = 1; t = 1; hold = 0; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float thr = 1.15f + 3.0f * (1.0f - std::clamp(sens, 0.0f, 1.0f)), rise = std::max(1.0f, riseMs * 0.001f * (float)sr), pw = 1.0f + std::clamp(curve, 0.0f, 1.0f);
        const int rearm = (int)(0.09 * sr); const float down = 1.0f / (0.0015f * (float)sr);
        for (size_t i = 0; i < n; ++i) {
            const float l = b[2 * i], r = b[2 * i + 1], a = std::fabs(0.5f * (l + r));
            fast += kf * (a - fast); slow += ks * (a - slow);
            if (hold > 0) --hold;
            else if (fast > thr * slow + 0.004f && fast > 0.008f) { t = 0; hold = rearm; }
            if (t < 1.0f) { t += 1.0f / rise; if (t > 1.0f) t = 1.0f; }
            const float target = std::pow(t, pw);
            gain = target < gain ? std::max(target, gain - down) : target;    // down in 1.5 ms (no click on the old note), up along the curve
            int ri = w - dly; if (ri < 0) ri += (int)L.size();
            const float dl = L[(size_t)ri], dr = R[(size_t)ri];
            L[(size_t)w] = l; R[(size_t)w] = r; if (++w >= (int)L.size()) w = 0;
            b[2 * i] = dl * gain; b[2 * i + 1] = dr * gain;
        }
    }
};

// ── REVERSE: a reverse delay ─────────────────────────────────────────────────────────────────────────────────────────────────────
// Every phrase comes back backwards, swelling toward the note: the sound of a tape turned over. Two reading heads run backwards through the
// last TIME ms, started half a slice apart, each under a Hann window, so the two windows add to exactly 1 and the level never ripples. The
// reversed sound is added to what you play (MIX); FEEDBACK sends it back into the recording (the echo of an echo is forwards again).
// Latency: none for the dry sound; the reversed sound is by nature a slice behind the notes it mirrors.
struct RevDly {
    bool force = false;
    float on = 0, timeMs = 400, fb = 0.3f, mix = 0.5f;
    std::vector<float> L; int w = 0, cap = 0; double sr = 48000; long long cnt = 0; long T = 1; struct H { long age = 0; long start = 0; bool live = false; } h[2]; int nextH = 0;
    void init(double s) { sr = s; cap = (int)(s * 1.0) + (int)(s * 0.1) + 16; L.assign((size_t)cap, 0.f); reset(); }
    void reset() { std::fill(L.begin(), L.end(), 0.f); w = 0; cnt = 0; h[0] = h[1] = H{}; nextH = 0; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        T = std::clamp((long)(timeMs * 0.001 * sr), 256L, (long)(sr * 1.0)); const long hopS = T / 2;
        for (size_t i = 0; i < n; ++i) {
            if (cnt % hopS == 0) { H& q = h[nextH]; q.live = true; q.age = 0; q.start = w - 1; nextH ^= 1; }   // a head starts at the newest sample and runs back
            float rl = 0, rr = 0;
            for (auto& q : h) if (q.live) {
                const float e = hann((float)q.age / (float)T);
                long ri = (long)q.start - q.age; ri %= cap; if (ri < 0) ri += cap;
                rl += L[(size_t)ri] * e;
                if (++q.age >= T) q.live = false;
            }
            const float l = b[2 * i], r = b[2 * i + 1];
            L[(size_t)w] = flush(0.5f * (l + r) + rl * fb); if (++w >= cap) w = 0; ++cnt;   // one ring, the two sides summed
            b[2 * i] = l + rl * mix; b[2 * i + 1] = r + rl * mix;
        }
    }
};

// ── DROP: the whole chord, tuned down or up ──────────────────────────────────────────────────────────────────────────────────────
// A phase-locked vocoder pitch shift (Laroche & Dolson 1999, "New phase-vocoder techniques for pitch-shifting, harmonizing and other exotic
// effects"): the spectrum of each frame is cut into regions around its peaks (a note's partials); each region is moved, as a whole, to the shifted
// frequency; its inner phases are kept in step with its peak (identity phase locking), and the peak itself turns at ratio x its measured
// frequency, so every partial of every note lands on the new pitch whatever the other notes do. Chords stay chords; -12 or +12 is a clean octave.
// TIGHT resets the phases on a detected pick attack (a rise of the spectrum by half its size) so the transient is not smeared.
// Latency: one frame (about 43 ms: a shorter frame cannot separate the notes of a chord). The time-domain WHAMMY pedal is faster for single notes; this one is for chords.
// (Polyphonic pitch shifting is a patented field: the method here is the published academic one; check freedom to operate before selling.)
struct Drop {
    bool force = false;
    float on = 0, semi = -2, mix = 1.0f, tight = 0.5f;
    Stft st; int N = 2048, K = 1025; std::vector<float> prevPh, freqRad, mag, ph, magPrev, outMag, outPh, synPrev; std::vector<int> peaks; Rng rng; double sr = 48000;
    void init(double s) { sr = s; N = Stft::sizeFor(s); K = N / 2 + 1; st.init(N); prevPh.assign((size_t)K, 0.f); freqRad = mag = ph = magPrev = outMag = outPh = synPrev = prevPh; peaks.assign((size_t)K, 0); reset(); }
    void reset() { st.reset(); for (auto* v : { &prevPh, &freqRad, &mag, &ph, &magPrev, &outMag, &outPh, &synPrev }) std::fill(v->begin(), v->end(), 0.f); }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float ratio = std::exp2(std::clamp(semi, -24.0f, 24.0f) / 12.0f); const float hopF = (float)(N / 4), twoPi = 2.0f * kPi;
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            const float y = st.process(x, [&](float* re, float* im) {
                float tot = 0, rise = 0;
                for (int k = 0; k < K; ++k) {
                    mag[(size_t)k] = std::sqrt(re[k] * re[k] + im[k] * im[k]); ph[(size_t)k] = fatan2(im[k], re[k]);
                    const float om = twoPi * (float)k / (float)N; float dev = ph[(size_t)k] - prevPh[(size_t)k] - om * hopF; dev -= twoPi * std::floor(dev / twoPi + 0.5f);
                    freqRad[(size_t)k] = om + dev / hopF; prevPh[(size_t)k] = ph[(size_t)k];
                    tot += mag[(size_t)k]; rise += std::max(0.0f, mag[(size_t)k] - magPrev[(size_t)k]);
                }
                const bool attack = tight > 0.01f && tot > 1e-3f && rise > 0.5f * tot;
                std::copy(mag.begin(), mag.end(), magPrev.begin());
                // the peaks: bigger than the two bins on each side and than a thousandth of the biggest
                float big = 0; for (int k = 0; k < K; ++k) big = std::max(big, mag[(size_t)k]);
                int np = 0; for (int k = 2; k < K - 2; ++k) if (mag[(size_t)k] > 1e-3f * big && mag[(size_t)k] > mag[(size_t)k - 1] && mag[(size_t)k] >= mag[(size_t)k + 1] && mag[(size_t)k] > mag[(size_t)k - 2] && mag[(size_t)k] >= mag[(size_t)k + 2]) peaks[(size_t)np++] = k;
                std::fill(outMag.begin(), outMag.end(), 0.f);
                for (int q = 0; q < np; ++q) {
                    const int kp = peaks[(size_t)q], lo = q == 0 ? 0 : (peaks[(size_t)q - 1] + kp) / 2 + 1, hi = q + 1 == np ? K - 1 : (kp + peaks[(size_t)q + 1]) / 2;
                    const int kt = (int)std::lround((double)kp * ratio);
                    float pk = synPrev[(size_t)std::min(std::max(kt, 0), K - 1)] + hopF * ratio * freqRad[(size_t)kp];   // the peak turns at ratio x its own frequency
                    if (attack) pk = ph[(size_t)kp] * (1.0f - 0.0f) + (ratio - 1.0f) * 0.0f;                              // a pick attack: start again from the analysis phase
                    const int d = kt - kp;
                    for (int k = lo; k <= hi; ++k) {
                        const int kk = k + d; if (kk < 0 || kk >= K) continue;
                        if (mag[(size_t)k] > outMag[(size_t)kk]) { outMag[(size_t)kk] = mag[(size_t)k]; outPh[(size_t)kk] = pk + (ph[(size_t)k] - ph[(size_t)kp]); }   // identity phase locking
                    }
                }
                for (int k = 0; k < K; ++k) { outPh[(size_t)k] -= 6.28318531f * std::floor(outPh[(size_t)k] * 0.159154943f + 0.5f); synPrev[(size_t)k] = outPh[(size_t)k]; float sn, cs; fsincos(outPh[(size_t)k], sn, cs); re[k] = outMag[(size_t)k] * cs; im[k] = outMag[(size_t)k] * sn; }
            });
            const float o = x * (1.0f - mix) + y * mix; b[2 * i] = o; b[2 * i + 1] = o;
        }
    }
};

// ── DIST (metal distortion) ────────────────────────────────────────────────────────────────────────────────────────────────────────
// A high-gain distortion pedal built the way a real one is, stage by stage, every part a circuit equation (nothing fitted):
//   1. GAIN STAGE   the non-inverting op-amp stage of the Tube Screamer family: H(s) = 1 + Zf / Zg with Zf = Rf / (1 + s Rf Cf) (the feedback resistor,
//                   51 k plus the GAIN pot of 500 k, in parallel with Cf = 51 pF) and Zg = Rg + 1 / (s Cg) (4.7 k in series with a capacitor).
//                   So the low end passes at gain 1 and everything above the corner 1 / (2 pi Rg Cg) is boosted by 1 + Rf / Rg (22 dB with the pot at 0,
//                   41 dB at 10), and Cf brings the gain back down above its own corner. THAT is the tightening: the bass of a low string is not
//                   amplified into the clipper, so it does not turn to mush. TIGHT moves the corner (Cg): the Tube Screamer has 720 Hz.
//                   The polynomial in s is turned into a biquad by the bilinear transform: N = 1 + s (tf + tg + tx) + s^2 tf tg,  D = 1 + s (tf + tg) + s^2 tf tg,
//                   tf = Rf Cf, tg = Rg Cg, tx = Rf Cg.
//   2. CLIPPER      two diodes in anti-parallel to ground behind a 1 k resistor (the clipper of the ProCo RAT and the Boss DS-1). Each diode follows
//                   Shockley, I = Is (e^(v / n Vt) - 1); the pair gives i = 2 Is sinh(v / n Vt) and the node obeys vin = vo + R i. This is solved for
//                   vo at every input voltage once (a table), and the table's antiderivative makes the stage first-order ADAA (Parker, Zavalishin &
//                   Le Bivic 2016), run at 4x oversampling. The DIODE switch picks the silicon 1N4148 (Is 2.52 nA, n 1.752: the clip sits at about
//                   +-0.6 V) or germanium (Is 200 nA, n 1.3: about +-0.25 V, softer, sooner). The input is read as volts: 1.0 full scale = 1 V.
//   3. MID          one peaking band after the clipper (RBJ biquad): the mid scoop that metal sits in, or a mid push. Boost it for a lead, scoop it for rhythm.
//   4. HI CUT       a 2-pole low-pass that takes the fizz off the top (what the clipper's RC and the cabinet do in a real rig).
//   LEVEL scales the output; the clipped signal is divided by the clipper's saturation voltage first, so 1.0 is a full-scale clipped wave.
struct Dist {
    bool force = false;
    float on = 0, gain = 6.0f, tight = 720.0f, mid = 0.0f, midf = 800.0f, hicut = 6500.0f, diode = 0.0f, level = 0.4f;
    float cap = 1.0f;   // (2026-12-15) OUT CAP: 1 On (a fresh pedal: the output coupling cap the RAT and DS-1 have, 10 Hz; a clipped guitar is lopsided and
                        // carried 26 % DC), 0 Off (saved presets, as they were made)
    double dcX = 0.0, dcY = 0.0;
    aa::OversamplerN os; double sr = 48000; int fac = 4;
    ::Biquad gainStage, midF, lpF; float kTight = -1, kGain = -1, kMid = -1, kMidf = -1, kHi = -1; bool midOn = false;
    struct Curve : TriodeCurve {   // the diode pair's transfer curve vo(vin) with its antiderivative, in the same table layout the triode uses
        void build(double Is, double n, double Rs) {
            const double nVt = n * 0.02585; T.assign((size_t)N + 1, 0.0); F.assign((size_t)N + 1, 0.0);
            for (int i = 0; i <= N; ++i) {
                const double vin = -R + 2.0 * R * i / N; double lo = std::min(0.0, vin), hi = std::max(0.0, vin);   // vo lies between 0 and vin; the function is increasing
                for (int it = 0; it < 70; ++it) { const double m = 0.5 * (lo + hi); (m + Rs * 2.0 * Is * std::sinh(m / nVt) - vin) > 0 ? hi = m : lo = m; }
                T[(size_t)i] = 0.5 * (lo + hi);
            }
            const double vref = T[(size_t)N]; for (auto& t : T) t /= vref;   // saturation = 1
            double acc = 0; for (int i = 1; i <= N; ++i) { acc += 0.5 * (T[(size_t)i] + T[(size_t)i - 1]) * (2.0 * R / N); F[(size_t)i] = acc; }
            F2.assign((size_t)N + 1, 0.0); { const double hh = 2.0 * R / N; for (int i = 1; i <= N; ++i) F2[(size_t)i] = F2[(size_t)i - 1] + 0.5 * (F[(size_t)i] + F[(size_t)i - 1]) * hh; }   // (resetAt reads it)
            gain0 = vref;
        }
    };
    static const Curve& curve(int which) {
        static const Curve si = [] { Curve c; c.build(2.52e-9, 1.752, 1000.0); return c; }();
        static const Curve ge = [] { Curve c; c.build(2.0e-7, 1.3, 1000.0); return c; }();
        return which ? ge : si;
    }
    TubeAdaa adaa; int adaaCurve = 0;
    void init(double s) { sr = s; /* a pedal never converts its rate: the host runs it at the rate it needs (rateNeed) */ fac = 1; os.init(fac, 100.0, true); curve(0); curve(1); reset(); }
    // the ADAA starts AT REST on the curve in use (its antiderivative at 0 is not 0: a blank state made a +39 dB click on the first sample)
    void reset() { os.reset(); gainStage = ::Biquad(); midF = ::Biquad(); lpF = ::Biquad(); adaa = TubeAdaa(); adaaCurve = diode > 0.5f ? 1 : 0; adaa.resetAt(curve(adaaCurve), 0.0); kTight = kGain = kMid = kMidf = kHi = -1; dcX = dcY = 0.0; }
    static void bilinear(double n0, double n1, double n2, double d0, double d1, double d2, double fs, ::Biquad& q) {   // H(s) = N(s)/D(s), s = 2 fs (1 - z^-1) / (1 + z^-1)
        const double c = 2.0 * fs, c2 = c * c, a0 = d0 + d1 * c + d2 * c2;
        q.b0 = (n0 + n1 * c + n2 * c2) / a0; q.b1 = (2.0 * n0 - 2.0 * n2 * c2) / a0; q.b2 = (n0 - n1 * c + n2 * c2) / a0;
        q.a1 = (2.0 * d0 - 2.0 * d2 * c2) / a0; q.a2 = (d0 - d1 * c + d2 * c2) / a0;
    }
    void design() {
        if (gain != kGain || tight != kTight) {
            const double Rg = 4700.0, Cf = 51e-12, g = std::clamp((double)gain, 0.0, 10.0) / 10.0, Rf = 51000.0 + 500000.0 * g * g;   // an audio-taper pot
            const double tg = 1.0 / (2.0 * 3.14159265358979 * std::clamp((double)tight, 20.0, 5000.0)), Cg = tg / Rg, tf = Rf * Cf, tx = Rf * Cg;
            ::Biquad q; bilinear(1.0, tf + tg + tx, tf * tg, 1.0, tf + tg, tf * tg, sr, q); gainStage.setCoefs(q); kGain = gain; kTight = tight;
        }
        if (mid != kMid || midf != kMidf) { midOn = std::fabs(mid) > 0.05f; if (midOn) midF.setCoefs(::Biquad::peaking(sr, std::clamp((double)midf, 100.0, 5000.0), mid, 0.9)); kMid = mid; kMidf = midf; }
        if (hicut != kHi) { lpF.setCoefs(::Biquad::lowpass(sr, std::min((double)std::max(500.0f, hicut), 0.45 * sr), 0.7071)); kHi = hicut; }
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        design();
        const int ci = diode > 0.5f ? 1 : 0; const TriodeCurve& cv = curve(ci); const float lv = level;
        if (ci != adaaCurve) { adaaCurve = ci; adaa.resetAt(cv, adaa.x1); }   // DIODE switched: the other curve's antiderivative, from where the signal is
        float hs[16]; const double dcR = 1.0 - 2.0 * 3.14159265358979 * 10.0 / sr;
        for (size_t i = 0; i < n; ++i) {
            double v = gainStage.processD(0.5 * ((double)b[2 * i] + (double)b[2 * i + 1]));   // volts out of the gain stage
            os.upBlock((float)v, hs);
            for (int j = 0; j < fac; ++j) hs[j] = (float)adaa(cv, (double)hs[j]);
            double y = os.downBlock(hs);
            if (midOn) y = midF.processD(y);
            y = lpF.processD(y);
            if (cap > 0.5f) { const double d = y - dcX + dcR * dcY; dcX = y; dcY = std::fabs(d) < 1e-20 ? 0.0 : d; y = d; }
            const float o = flush((float)y) * lv; b[2 * i] = o; b[2 * i + 1] = o;
        }
    }
};

// ── CHORUS ─────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────
// One player becomes several: the same voice, a few milliseconds late, each copy a little different in time, so each is slightly out of tune and out of step
// with the dry sound and with the others (a delay that moves makes a Doppler pitch change: pitch ratio = 1 - d(delay)/dt), and each copy sits at its own angle
// in the stereo picture. The ear hears an ensemble: a thicker, wider, shimmering sound (Dattorro 1997, "Effect Design, Part 2: Delay-Line Modulation and Chorus").
//   Path    mono in -> one delay line -> per voice and per side a TAP at  d = D + S lfo(phase)  samples, read with 3rd-order Lagrange interpolation (4 points:
//           flat to about a quarter of the sample rate; linear interpolation, in the MOD pedal, loses the top) -> sum of the voices (1/sqrt(V): incoherent copies keep their
//           power) -> 2-pole low-pass (TONE) -> equal-power mix with the dry sound.
//   DELAY   the middle delay D, 5 to 30 ms.   DEPTH  the swing S = depth * D / 2, so the delay never reaches zero.   RATE  the LFO, 0.05 to 10 Hz.
//   VOICES  1 to 4 copies, their LFOs 360/V degrees apart (the string-ensemble arrangement: three voices 120 degrees apart).
//   WIDTH   the right side's LFO is `width` x 180 degrees behind the left: 0 = both sides alike (mono), 1 = opposite (what the Dimension D and the Juno-60 do:
//           the left delay grows as the right one shrinks, the two sides are never in tune, which is the width).
//   SHAPE   Sine, or Triangle (a constant pitch change on each half, as the BBD-clocked hardware sweeps).
//   MODE    Hi-Fi: the line is clean.  BBD LITE (was "BBD"): a second 2-pole low-pass before the line as well (a bucket-brigade device is always preceded by an anti-alias filter
//           and followed by a reconstruction filter: Raffel & Smith 2010; their noise, clock leakage and companding are not modelled).
//   TONE  a 2-pole low-pass on the copies, 2 to 16 kHz; at the top it is open (no filter).
//   The sine LFOs are rotating phasors (4 multiplications each), the right side's value by the angle-addition formula: a sine per voice and side would cost ten times as much.
// Maximum pitch swing of a sine: 2 pi RATE S: with RATE 0.8 Hz and S 3 ms it is 1.5 % (26 cents).
struct Chorus {
    bool force = false;
    float on = 0, rate = 0.8f, depth = 0.5f, delay = 12.0f, voices = 2.0f, width = 1.0f, shape = 0.0f, mode = 0.0f, tone = 12000.0f, mix = 0.5f, level = 1.0f;
    // SPACE (off at 0): the copies leave the dry sound's place and sit round the listener. ANGLE 0..1 is the half-width of the arc they fill, 0 to 90 degrees from straight ahead
    // (never behind): 1 copy sits on the right edge of the arc, 2 on both edges, 3 on both edges and the middle, 4 at -1, -1/3, +1/3, +1 of it: one knob, any number of copies, always
    // mirror-symmetric. DIST 0..1 is how far they are, 1 m to 10 m from the head. Each copy is a point in the complex plane z = r (sin a + j cos a); the head is two ears at +-8.75 cm,
    // so the way to each ear is |z -+ 0.0875|: its length is the copy's DELAY at that ear (the interaural time difference comes out of the geometry, no formula) and 1/r its level.
    // The pan between the two loudspeakers is a softmax over the loudspeaker directions, g_i = exp(k cos(a - a_i)) / sum, equal power; the copies keep their own LFO (the tiny pitch shift).
    float angle = 0.0f, dist = 0.0f;
    double sr = 48000;
    float gL[4] = {}, gR[4] = {}, dL[4] = {}, dR[4] = {}, kAng = -1, kDist = -1; int kV = -1; double kSr = -1; bool spatial = false;
    std::vector<float> buf; int w = 0, mask = 0;
    ::Biquad inLp, outLpL, outLpR; float kTone = -1;
    float s[4] = {}, c[4] = {}; double p[4] = {};     // per voice: the sine phasor (float) and the triangle's phase, 0..1 (double: a float sum of 1e-5 steps drifts)
    float cw = 1, sw = 0, cth = -1, sth = 0, wid2 = 0, d0 = 0, sd = 0, d0t = 0, sdt = 0, ks = 0, dryG = 1, wetG = 0; double inc = 0; int V = 2, lastV = 0;
    void init(double fs) {
        sr = fs; int n = 1; while (n < (int)(0.06 * fs) + 16) n <<= 1; buf.assign((size_t)n, 0.0f); mask = n - 1;
        ks = (float)(1.0 - std::exp(-1.0 / (0.02 * fs))); reset();
    }
    void reset() { std::fill(buf.begin(), buf.end(), 0.0f); w = 0; inLp = outLpL = outLpR = ::Biquad(); kTone = -1; lastV = 0; d0 = sd = -1.0f; }
    static inline float lagrange(const float* b, int mk, int pos, float d) {   // 3rd-order Lagrange on the four taps around delay d (>= 1)
        const int i0 = (int)d; const float f = d - (float)i0;
        const float x0 = b[(pos - i0 + 1) & mk], x1 = b[(pos - i0) & mk], x2 = b[(pos - i0 - 1) & mk], x3 = b[(pos - i0 - 2) & mk];   // delays i0-1, i0, i0+1, i0+2
        const float c0 = -f * (f - 1.0f) * (f - 2.0f) * (1.0f / 6.0f), c1 = (f + 1.0f) * (f - 1.0f) * (f - 2.0f) * 0.5f, c2 = -(f + 1.0f) * f * (f - 2.0f) * 0.5f, c3 = (f + 1.0f) * f * (f - 1.0f) * (1.0f / 6.0f);
        return c0 * x0 + c1 * x1 + c2 * x2 + c3 * x3;
    }
    static inline float tri(double q) { q -= std::floor(q); return (float)(q < 0.25 ? 4.0 * q : (q < 0.75 ? 2.0 - 4.0 * q : 4.0 * q - 4.0)); }   // starts at 0 and rises, like a sine
    void place() {   // the copies' places: gains and delays at each ear (recomputed only when ANGLE, DIST, the voice count or the rate changes)
        const float an = std::clamp(angle, 0.0f, 1.0f), di = std::clamp(dist, 0.0f, 1.0f); spatial = an > 0.001f || di > 0.001f;
        if (!spatial || (an == kAng && di == kDist && V == kV && sr == kSr)) return;
        kAng = an; kDist = di; kV = V; kSr = sr;
        const double Theta = (double)an * 1.5707963267948966, R = 1.0 + 9.0 * (double)di, a = 0.0875, c = 343.0, kap = 3.0, spk = 0.7853981633974483;
        for (int v = 0; v < V; ++v) {
            const double sv = V == 1 ? 1.0 : 2.0 * v / (V - 1.0) - 1.0, th = Theta * sv;
            const std::complex<double> z = R * std::complex<double>(std::sin(th), std::cos(th));   // the copy, in the plane: x to the right, y straight ahead
            const double dRe = std::abs(z - a), dLe = std::abs(z + a), dmin = 1.0 - a;               // the ways to the two ears
            dL[v] = (float)((dLe - dmin) / c * sr); dR[v] = (float)((dRe - dmin) / c * sr);
            const double wr = std::exp(kap * std::cos(th - spk)), wl = std::exp(kap * std::cos(th + spk)), nrm = 1.0 / std::sqrt(wr * wr + wl * wl);
            gR[v] = (float)(wr * nrm / R); gL[v] = (float)(wl * nrm / R);
        }
    }
    void design() {
        V = std::clamp((int)std::lround(voices), 1, 4);
        place();
        if (V != lastV) { for (int v = 0; v < 4; ++v) { const float a = 6.2831853f * (float)v / (float)V; s[v] = std::sin(a); c[v] = std::cos(a); p[v] = (double)v / (double)V; } lastV = V; }
        const float wr = 6.2831853f * std::clamp(rate, 0.01f, 20.0f) / (float)sr; cw = std::cos(wr); sw = std::sin(wr); inc = (double)std::clamp(rate, 0.01f, 20.0f) / sr;
        // WIDTH: the right side's LFO is offset by up to half the spacing of the voices (90 degrees for two): beyond that the voices only swap
        // places and the two sides sound alike again (180 degrees with two voices was exactly the same as 0)
        const float th = 3.14159265f / (float)V * std::clamp(width, 0.0f, 1.0f); cth = std::cos(th); sth = std::sin(th); wid2 = 0.5 / (double)V * (double)std::clamp(width, 0.0f, 1.0f);
        d0t = std::clamp(delay, 5.0f, 30.0f) * 0.001f * (float)sr; sdt = std::clamp(depth, 0.0f, 1.0f) * 0.5f * d0t;
        if (d0 < 0.0f) { d0 = d0t; sd = sdt; }
        const float m = std::clamp(mix, 0.0f, 1.0f); dryG = std::cos(m * 1.5707963f); wetG = std::sin(m * 1.5707963f);
        // (2026-12-15) MODE VINTAGE: the bucket-brigade chorus pedals' filters sit near 4.5 kHz (the line's clock; Raffel & Smith 2010), so the wet
        // sound is under min(TONE, 4.5 kHz) on both sides of the line, and the compander's soft limit rounds what goes in. Hi-Fi and BBD LITE as before.
        const float fcT = mode > 1.5f ? std::min(tone, kVintageHz) : tone;
        if (fcT != kTone) { const ::Biquad q = ::Biquad::lowpass(sr, std::min((double)std::max(1000.0f, fcT), 0.45 * sr), 0.7071); outLpL.setCoefs(q); outLpR.setCoefs(q); inLp.setCoefs(q); kTone = fcT; }
    }
    static constexpr float kVintageHz = 4500.0f;
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        design();
        const bool vint = mode > 1.5f, lp = tone < 15999.0f || vint, bbd = mode > 0.5f && lp, trian = shape > 0.5f, sp = spatial;   /* TONE at its top is "open": no filter at all */ const float vNorm = 1.0f / std::sqrt((float)V), maxD = (float)mask - 4.0f;
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            d0 += ks * (d0t - d0); sd += ks * (sdt - sd);   // the middle delay and the swing glide: a knob move is not a pitch jump
            if (!bbd) buf[(size_t)w] = x;
            else { float u = (float)inLp.processD((double)x); if (vint) { u *= 1.4f; const float u2 = std::min(u * u, 9.0f); u = u * (27.0f + u2) / (27.0f + 9.0f * u2) * (1.0f / 1.4f); } buf[(size_t)w] = u; }
            float sl = 0.0f, sr_ = 0.0f;
            for (int v = 0; v < V; ++v) {
                float lL, lR;
                if (trian) { lL = tri(p[v]); lR = tri(p[v] + wid2); p[v] += inc; if (p[v] >= 1.0) p[v] -= 1.0; }
                else { lL = s[v]; lR = s[v] * cth + c[v] * sth; }
                const float s2 = s[v] * cw + c[v] * sw, c2 = c[v] * cw - s[v] * sw; s[v] = s2; c[v] = c2;   // the phasor turns by one sample's angle
                if (sp) {   // SPACE: one LFO per copy, its own place: a delay and a gain at each ear
                    const float tp = d0 + sd * lL;
                    sl += gL[v] * lagrange(buf.data(), mask, w, std::clamp(tp + dL[v], 2.0f, maxD));
                    sr_ += gR[v] * lagrange(buf.data(), mask, w, std::clamp(tp + dR[v], 2.0f, maxD));
                    continue;
                }
                sl += lagrange(buf.data(), mask, w, std::clamp(d0 + sd * lL, 2.0f, maxD));
                sr_ += lagrange(buf.data(), mask, w, std::clamp(d0 + sd * lR, 2.0f, maxD));
            }
            w = (w + 1) & mask;
            const float wl = lp ? (float)outLpL.processD((double)(sl * vNorm)) : sl * vNorm, wr = lp ? (float)outLpR.processD((double)(sr_ * vNorm)) : sr_ * vNorm;
            b[2 * i] = flush((x * dryG + wl * wetG) * level); b[2 * i + 1] = flush((x * dryG + wr * wetG) * level);
        }
        for (int v = 0; v < 4; ++v) { const float r = 1.0f / std::sqrt(s[v] * s[v] + c[v] * c[v] + 1e-20f); s[v] *= r; c[v] *= r; }   // the phasors keep their length
    }
};

// ── FREQUENCY SHIFTER ─────────────────────────────────────────────────────────────────────────────────────────────────────────────────
// Every frequency moves by the same number of Hz: f -> f + d (not f x ratio like a pitch shifter), so a note's harmonics stop being harmonic: 100 Hz up turns a
// 220 Hz note with its 440 and 660 into 320, 540 and 760. Small shifts (a few Hz) make the barber-pole, endlessly rising and falling phase; large ones are metallic.
// The maths is complex from the first line (Bode 1965; Wardle, DAFx-98): the 90-degree splitter gives the analytic signal z = x + i H{x}, which holds only the
// positive frequencies; multiplying by the turning number e^(i d t) adds d to every one of them, and the real part is the shifted sound:
//     up   = Re{z e^(+i d t)}          down = Re{z e^(-i d t)}          (re cos(d t) -+ im sin(d t); with this splitter, whose im lags re, the signs are +,-)
// (the two are complex conjugates of each other: MODE Both puts up on the left and down on the right).
//   SHIFT     -1..1, the shift in Hz = 1000 Hz x knob^3 (a cubic taper: the middle of the travel is the fine region, 0.1 = 1 Hz, 0.5 = 125 Hz, 1 = 1 kHz)
//   FEEDBACK  0..0.9: the shifted sound goes round again, each pass shifting by another d: a spiral of tones d apart, each FEEDBACK times the last
//   MODE      Up, Down, Both (up left, down right)        MIX, LEVEL.   The dry sound is taken from the same all-pass chain as `re`, so at SHIFT 0 the pedal is the input.
// The image (the negative frequencies that leak when the 90-degree split is not perfect) is as far down as the splitter is exact: -41 dB at 1 degree of error.
struct FreqShift {
    bool force = false;
    float on = 0, shift = 0.1f, feedback = 0.0f, mode = 0.0f, mix = 0.5f, level = 1.0f;
    Hilbert hb; double sr = 48000, c = 1.0, s = 0.0, incS = 0.0, cd = 1.0, sd = 0.0; float yPrev = 0.0f, dryG = 1, wetG = 0;
    static double hz(float k) { const double a = std::clamp((double)k, -1.0, 1.0); return 1000.0 * a * a * a; }
    void init(double fs) { sr = fs; hb.init(fs); reset(); }
    void reset() { hb.reset(); c = 1.0; s = 0.0; incS = 0.0; yPrev = 0.0f; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float m = std::clamp(mix, 0.0f, 1.0f); dryG = 1.0f - m; wetG = m;   // a straight cross-fade: at SHIFT 0 the two are the same signal and must add to 1
        const float fb = std::clamp(feedback, 0.0f, 0.9f); const int md = (int)std::lround(std::clamp(mode, 0.0f, 2.0f));
        size_t i = 0;
        while (i < n) {
            const size_t len = std::min<size_t>(32, n - i);   // the rotation is refreshed every 32 samples; the shift glides (no click when it is moved)
            incS += 0.05 * (2.0 * 3.14159265358979 * hz(shift) / sr - incS); cd = std::cos(incS); sd = std::sin(incS);
            for (size_t j = 0; j < len; ++j, ++i) {
                float re, im; hb.process(0.5f * (b[2 * i] + b[2 * i + 1]) + fb * yPrev, re, im);
                const double c2 = c * cd - s * sd, s2 = s * cd + c * sd; c = c2; s = s2;                 // the turning number e^(i d t), one step
                const float up = (float)(re * c + im * s), dn = (float)(re * c - im * s);   // (the splitter's `im` lags `re`: its sign is the other way round to the textbook)
                const float yl = md == 1 ? dn : up, yr = md == 2 ? dn : yl; yPrev = flush(yl);
                b[2 * i] = flush((re * dryG + yl * wetG) * level); b[2 * i + 1] = flush((re * dryG + yr * wetG) * level);
            }
            const double r = 1.0 / std::sqrt(c * c + s * s); c *= r; s *= r;                              // the turning number keeps its length
        }
    }
};

// ── THROUGH-ZERO FLANGER ────────────────────────────────────────────────────────────────────────────────────────────────────────────────
// A flanger adds a copy of the sound that is a few milliseconds late: the two cancel at f = (2k+1)/(2 tau) (a comb). On tape the copy could come EARLIER than the
// original too, so the delay passed through zero, the comb opened up to nothing and came back inverted: the "jet" sound. A digital delay cannot be negative, so both
// paths are delayed: the dry sound by D, the copy by D + tau(t), with the relative delay tau(t) = MANUAL + DEPTH lfo(t) free to cross zero. D follows
// D = DEPTH + |MANUAL| + 0.5 ms (the least that keeps the copy causal), gliding when the knobs move. THE DRY SOUND IS THEREFORE DELAYED BY D: 2.5 ms at the defaults.
//   RATE 0.05..10 Hz   DEPTH 0.1..4 ms (the swing)   MANUAL -4..+4 ms (the middle of the sweep: 0 = it sweeps through zero symmetrically)
//   FEEDBACK -0.95..0.95 (negative sharpens the notches: the metallic jet)   WIDTH 0..1 (the right side's LFO is WIDTH x 180 degrees behind the left)
//   SHAPE Sine/Triangle   POLARITY In-phase (a peak at tau = 0) or Inverted (a deep null at tau = 0, the classic through-zero "whoosh")   BLEND 0..1 (the copy's level)
// The delay lines are read with 3rd-order Lagrange interpolation; the sine LFOs are rotating phasors (as in CHORUS). Dattorro 1997 (delay-line modulation, flanging).
struct ThroughZero {
    bool force = false;
    float on = 0, rate = 0.3f, depth = 2.0f, manual = 0.0f, feedback = 0.0f, width = 0.5f, shape = 0.0f, polarity = 0.0f, blend = 1.0f, level = 1.0f;
    double sr = 48000; std::vector<float> dryBuf, fbBuf; int w = 0, mask = 0;
    float s = 0, c = 1, cw = 1, sw = 0, cth = -1, sth = 0, dD = -1, dDt = 0, dS = 0, dSt = 0, dM = 0, dMt = 0, ks = 0, fbS = 0, fbV = 0; double p = 0, inc = 0, wid2 = 0;
    void init(double fs) { sr = fs; int n = 1; while (n < (int)(0.02 * fs) + 16) n <<= 1; dryBuf.assign((size_t)n, 0.0f); fbBuf.assign((size_t)n, 0.0f); mask = n - 1; ks = (float)(1.0 - std::exp(-1.0 / (0.02 * fs))); reset(); }
    void reset() { std::fill(dryBuf.begin(), dryBuf.end(), 0.0f); std::fill(fbBuf.begin(), fbBuf.end(), 0.0f); w = 0; s = 0; c = 1; p = 0; dD = -1; fbV = 0; }
    void design() {
        const float wr = 6.2831853f * std::clamp(rate, 0.01f, 20.0f) / (float)sr; cw = std::cos(wr); sw = std::sin(wr); inc = (double)std::clamp(rate, 0.01f, 20.0f) / sr;
        const float th = 3.14159265f * std::clamp(width, 0.0f, 1.0f); cth = std::cos(th); sth = std::sin(th); wid2 = 0.5 * (double)std::clamp(width, 0.0f, 1.0f);
        const float S = std::clamp(depth, 0.0f, 4.0f), M = std::clamp(manual, -4.0f, 4.0f); dSt = S * 0.001f * (float)sr; dMt = M * 0.001f * (float)sr; dDt = (S + std::fabs(M) + 0.5f) * 0.001f * (float)sr;
        if (dD < 0.0f) { dD = dDt; dS = dSt; dM = dMt; }
        fbS = std::clamp(feedback, -0.95f, 0.95f);
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        design();
        const bool tr = shape > 0.5f; const float pol = polarity > 0.5f ? -1.0f : 1.0f, g = std::clamp(blend, 0.0f, 1.0f), norm = 1.0f / std::sqrt(1.0f + g * g);
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            dD += ks * (dDt - dD); dS += ks * (dSt - dS); dM += ks * (dMt - dM);
            dryBuf[(size_t)w] = x; fbBuf[(size_t)w] = x + fbS * fbV;
            float lL, lR; if (tr) { lL = Chorus::tri(p); lR = Chorus::tri(p + wid2); p += inc; if (p >= 1.0) p -= 1.0; } else { lL = s; lR = s * cth + c * sth; }
            const float s2 = s * cw + c * sw, c2 = c * cw - s * sw; s = s2; c = c2;
            const float dry = Chorus::lagrange(dryBuf.data(), mask, w, std::max(2.0f, dD));
            const float wl = Chorus::lagrange(fbBuf.data(), mask, w, std::clamp(dD + dM + dS * lL, 2.0f, (float)mask - 4.0f));
            const float wr = Chorus::lagrange(fbBuf.data(), mask, w, std::clamp(dD + dM + dS * lR, 2.0f, (float)mask - 4.0f));
            fbV = flush(0.5f * (wl + wr)); w = (w + 1) & mask;
            b[2 * i] = flush((dry + pol * g * wl) * norm * level); b[2 * i + 1] = flush((dry + pol * g * wr) * norm * level);
        }
        const float r = 1.0f / std::sqrt(s * s + c * c + 1e-20f); s *= r; c *= r;
    }
};

// ── LADDER FILTER ─────────────────────────────────────────────────────────────────────────────────────────────────────────────────────
// Four identical one-pole low-passes in a row, each stage a transistor pair, with the output fed back to the input: a 24 dB/octave low-pass whose resonance rises as the
// feedback k goes up to 4, where it sings by itself at the cutoff. The circuit's own equations (Stilson & Smith 1996; Huovilainen 2004), with tanh the transistor pair's law:
//     dy1/dt = wc (tanh(u) - tanh(y1)),  u = x - k y4        dy_i/dt = wc (tanh(y_{i-1}) - tanh(y_i)),  i = 2..4
// Discretised by the TRAPEZOIDAL rule with the cutoff pre-warped (a = tan(pi fc / fs)): y_i[n] = y_i[n-1] + a (f_i[n] + f_i[n-1]),  f_i = tanh(y_{i-1}) - tanh(y_i).
// That is an implicit system, four unknowns at the new sample (the feedback closes through y4 with NO unit delay: this is what D'Angelo & Valimaki 2013/2014 solve and
// what Huovilainen's half-sample-delay model approximates). It is solved by Newton's method. Its 4x4 Jacobian is lower bidiagonal plus one entry (the feedback), so each
// step costs a forward sweep and one division: with y_i = p_i + q_i dy4 down the chain, dy4 = p4 / (1 - q4). Five tanh values per step come from ONE AVX2 vector call
// (a rational minimax, 1e-7). In the linear regime the system is linear and ONE step is exact: the response is H1^4/(1 + k H1^4), H1 = G(1+z^-1)/(1-(1-2G)z^-1),
// G = a/(1+a), which the audit checks. One step from the state extrapolated along its own path is used (the audit compares it with six).
//   CUTOFF 0..10 on an exponential scale: fc = 20 Hz x 600^(knob/10) (20 Hz to 12 kHz)   RESONANCE 0..1: k = 4.2 x resonance (above 0.95 it self-oscillates)
//   DRIVE 0..10: pre-gain 1 to 10 (20 dB) into the stages: the signal is in units of the transistor pair's linear range, so a loud input saturates every stage
//   MODE LP 24, LP 12, BP, HP 24 (the stage outputs mixed in the ladder's own proportions: BP = y2 - 2 y3 + y4, HP = u - 4 y1 + 6 y2 - 4 y3 + y4)   MIX, LEVEL.
//   As on the real ladder, more resonance takes the low end out of the passband (not compensated). Runs 2x oversampled below 88.2 kHz.
inline __m256 tanh8(__m256 x) {   // tanh of eight floats: the odd rational minimax x P(x^2) / Q(x^2) on |x| <= 7.9 (the form Eigen uses for float: error ~1e-7, ONE division), |x| clamped
    x = _mm256_max_ps(_mm256_set1_ps(-7.9f), _mm256_min_ps(_mm256_set1_ps(7.9f), x));
    const __m256 z = _mm256_mul_ps(x, x);
    __m256 p = _mm256_set1_ps(-2.76076847742355e-16f);
    p = _mm256_fmadd_ps(p, z, _mm256_set1_ps(2.00018790482477e-13f)); p = _mm256_fmadd_ps(p, z, _mm256_set1_ps(-8.60467152213735e-11f)); p = _mm256_fmadd_ps(p, z, _mm256_set1_ps(5.12229709037114e-08f));
    p = _mm256_fmadd_ps(p, z, _mm256_set1_ps(1.48572235717979e-05f)); p = _mm256_fmadd_ps(p, z, _mm256_set1_ps(6.37261928875436e-04f)); p = _mm256_fmadd_ps(p, z, _mm256_set1_ps(4.89352455891786e-03f));
    __m256 q = _mm256_set1_ps(1.19825839466702e-06f);
    q = _mm256_fmadd_ps(q, z, _mm256_set1_ps(1.18534705686654e-04f)); q = _mm256_fmadd_ps(q, z, _mm256_set1_ps(2.26843463243900e-03f)); q = _mm256_fmadd_ps(q, z, _mm256_set1_ps(4.89352518554385e-03f));
    return _mm256_div_ps(_mm256_mul_ps(x, p), q);
}
struct Ladder {
    bool force = false;
    float on = 0, cutoff = 6.0f, resonance = 0.3f, drive = 1.0f, mode = 0.0f, mix = 1.0f, level = 1.0f;
    int iters = 1;   // Newton steps per sample (the audit sets 6 to measure the difference)
    aa::OversamplerN os; double sr = 48000; int fac = 2; float y[4] = {}, yp[4] = {}, fo[4] = {}, cutK = -1, a = 0.03f;
    void init(double fs) { sr = fs; /* a pedal never converts its rate: the host runs it at the rate it needs (rateNeed) */ fac = 1; os.init(fac, 100.0, true); reset(); }
    void reset() { os.reset(); for (int i = 0; i < 4; ++i) y[i] = yp[i] = fo[i] = 0.0f; cutK = -1; }
    static double hz(float k) { return 20.0 * std::pow(600.0, std::clamp((double)k, 0.0, 10.0) / 10.0); }
    void design() { if (cutoff != cutK) { a = (float)std::tan(3.14159265358979 * std::min(hz(cutoff), 0.45 * sr * fac) / (sr * fac)); cutK = cutoff; } }
    inline float tick(float x, float k, float gain, int md) {   // one sample at the (oversampled) rate
        const float xin = x * gain, ak = a * k;
        float yc[4] = { 2.0f * y[0] - yp[0], 2.0f * y[1] - yp[1], 2.0f * y[2] - yp[2], 2.0f * y[3] - yp[3] }, tt[8];   // the start of Newton's method: the state extrapolated one step along its own path
        for (int it = 0; it < iters; ++it) {
            _mm256_storeu_ps(tt, tanh8(_mm256_set_ps(0.0f, 0.0f, 0.0f, yc[3], yc[2], yc[1], yc[0], xin - k * yc[3])));   // tanh of the stage 1 input and of y1..y4, in lanes 0..4
            const float s0 = 1.0f - tt[0] * tt[0];
            const __m128 sv = _mm_sub_ps(_mm_set1_ps(1.0f), _mm_mul_ps(_mm_loadu_ps(tt + 1), _mm_loadu_ps(tt + 1)));          // 1 - tanh^2 of y1..y4
            float s[4], dv[4]; _mm_storeu_ps(s, sv); _mm_storeu_ps(dv, _mm_div_ps(_mm_set1_ps(1.0f), _mm_add_ps(_mm_set1_ps(1.0f), _mm_mul_ps(_mm_set1_ps(a), sv))));   // d_i = 1 / (1 + a s_i): one division for four
            const float F1 = yc[0] - y[0] - a * (tt[0] - tt[1] + fo[0]), F2 = yc[1] - y[1] - a * (tt[1] - tt[2] + fo[1]), F3 = yc[2] - y[2] - a * (tt[2] - tt[3] + fo[2]), F4 = yc[3] - y[3] - a * (tt[3] - tt[4] + fo[3]);
            const float p1 = -F1 * dv[0], q1 = -ak * s0 * dv[0];                                                      // dy_i = p_i + q_i dy4
            const float p2 = (-F2 + a * s[0] * p1) * dv[1], q2 = a * s[0] * q1 * dv[1];
            const float p3 = (-F3 + a * s[1] * p2) * dv[2], q3 = a * s[1] * q2 * dv[2];
            const float p4 = (-F4 + a * s[2] * p3) * dv[3], q4 = a * s[2] * q3 * dv[3];
            const float d4y = p4 / (1.0f - q4);
            yc[0] += p1 + q1 * d4y; yc[1] += p2 + q2 * d4y; yc[2] += p3 + q3 * d4y; yc[3] += d4y;
        }
        const float u = xin - k * yc[3];
        _mm256_storeu_ps(tt, tanh8(_mm256_set_ps(0.0f, 0.0f, 0.0f, yc[3], yc[2], yc[1], yc[0], u)));
        for (int i = 0; i < 4; ++i) { fo[i] = flush(tt[i] - tt[i + 1]); yp[i] = y[i]; y[i] = flush(yc[i]); }
        switch (md) { case 1: return yc[1]; case 2: return yc[1] - 2.0f * yc[2] + yc[3]; case 3: return u - 4.0f * yc[0] + 6.0f * yc[1] - 4.0f * yc[2] + yc[3]; default: return yc[3]; }
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        design();
        const float k = 4.2f * std::clamp(resonance, 0.0f, 1.0f), gain = 1.0f + 9.0f * std::clamp(drive, 0.0f, 10.0f) / 10.0f; const int md = (int)std::lround(std::clamp(mode, 0.0f, 3.0f)); const float m = std::clamp(mix, 0.0f, 1.0f);
        float hs[16];
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            os.upBlock(x, hs); for (int j = 0; j < fac; ++j) hs[j] = tick(hs[j], k, gain, md);
            const float yo = os.downBlock(hs), o = flush((x * (1.0f - m) + yo * m) * level);
            b[2 * i] = o; b[2 * i + 1] = o;
        }
    }
};

// ── TUBE SCREAMER clipping stage (the circuit, not a tanh) ──────────────────────────────────────────────────────────────────────────
// The op-amp is a non-inverting amplifier. Its ground leg is Rg = 4.7 k in series with Cg = 47 nF; its feedback is Rf = 51 k + the DRIVE pot (500 k) in parallel with
// Cf = 51 pF AND two diodes (anti-parallel, 1N914). With v+ the input, the current in the ground leg is i = v+ / Zg (a first-order HIGH-PASS of v+ at 1/(2 pi Rg Cg) = 720 Hz,
// divided by Rg), and it all flows through the feedback network, whose voltage Vf therefore obeys
//        Cf dVf/dt + Vf / Rf + Id(Vf) = i      i.e.   tau dVf/dt = u - Vf - Rf Id(Vf),   tau = Rf Cf,  u = Rf i = (Rf/Rg) HP(v+),  output  Vo = v+ + Vf.
// This is the clipping INSIDE the feedback loop (Yeh, Abel & Smith, DAFx-07; Yeh's thesis, 2009): the diodes limit the voltage added to the input, so the input still passes
// (a soft limiter, not a hard one), and the high-pass in the ground leg is the Tube Screamer's mid-hump: the low string is boosted far less than the 720 Hz-and-up.
// Shockley diodes: Id(V) = Is (e^(V/(n Vt)) - e^(-V/(m n Vt))), Is 2.52 nA, n 1.752, Vt 25.85 mV; m = 1 is the stock symmetric pair, m = 2 puts a second diode in series
// against the stroke (the well-known asymmetric mod: even harmonics). Trapezoidal rule: Vf[n] solves (1 + a) V + a Rf Id(V) = c, a = h/(2 tau), where c = a u + Vf[n-1] + (h/2) g[n-1]
// is all that the past and the input contribute. That scalar function V = PHI(c) is monotone and depends only on the DRIVE and ASYM settings, so its inverse is tabulated (a cubic
// Hermite table on the warped axis s = c/(c0 + |c|), rebuilt in about 0.2 ms when a knob moves): a sample costs one lookup and no iteration. The audit compares it with Newton's method run to convergence.
// 1.0 full scale is read as 1 V. The output is divided by the gain at 1 kHz, so a quiet note at 1 kHz leaves at the level it came in (the BOOST knob adds loudness).
struct TsCore {
    static constexpr int N = 4096; static constexpr double Vm = 1.0;
    static constexpr double Rg = 4700.0, Cg = 47e-9, Cf = 51e-12, Is = 2.52e-9, nVt = 1.752 * 0.02585;
    double ih2 = 384000.0, aRg = 0.0, hpA = 0.0, hpB = 1.0, fs = 192000.0, a = 0.0, tau = 1e-5, Rf = 51000.0, hc = 0.0, gnorm = 1.0, gk = 1.0;   // a = h / (2 tau): the trapezoid's weight
    double x1 = 0.0, hp = 0.0, Vf = 0.0, gPrev = 0.0, asymK = -1.0, driveK = -1.0;
    double outK = 0.0;   // (2026-12-15) > 0: volts out x this, whatever the DRIVE (LEVEL Matched); 0: divided by the 1 kHz gain (Vintage: a clipped
                         // note came out quieter the more DRIVE: -13 dB at 0, -21 at 5, -30 at 10 against bypass)
    std::vector<double> Id, dId;   // the diode's current and slope on [-Vm, Vm] (for the reference solver)
    static constexpr int NP = 1024; static constexpr double c0 = 0.5, sm = 0.999;
    std::vector<double> phiV, phiM;   // PHI(c) at NP + 1 points uniform in s = c / (c0 + |c|), and its slope with respect to s
    void init(double fsOs) { fs = fsOs; const double w = std::tan(3.14159265358979 * (1.0 / (2.0 * 3.14159265358979 * Rg * Cg)) / fs); hc = w; hpA = (1.0 - w) / (1.0 + w); hpB = 1.0 / (1.0 + w); ih2 = 2.0 * fs; reset(); asymK = driveK = -1.0; }
    void reset() { x1 = hp = Vf = gPrev = 0.0; }
    void setup(double drive01, double asym) {   // drive 0..1 (the pot's travel, audio taper), asym 0..1 (the second diode: m = 1 + asym)
        bool rebuild = false;
        if (asym != asymK) {
            rebuild = true; asymK = asym; const double m = 1.0 + asym; Id.assign((size_t)N + 1, 0.0); dId.assign((size_t)N + 1, 0.0);
            for (int i = 0; i <= N; ++i) { const double v = -Vm + 2.0 * Vm * i / N; Id[(size_t)i] = Is * (std::exp(v / nVt) - std::exp(-v / (m * nVt))); dId[(size_t)i] = Is * (std::exp(v / nVt) / nVt + std::exp(-v / (m * nVt)) / (m * nVt)); }
        }
        if (drive01 != driveK) {
            rebuild = true; driveK = drive01; const double g = std::clamp(drive01, 0.0, 2.0); Rf = 51000.0 + 500000.0 * g * g;   /* (2026-12-16) 0..2: DRIVE 10..20 continues the law (a gain mod) */ tau = Rf * Cf; a = 0.5 / fs / tau; aRg = a * Rf / Rg;
            const double w = 2.0 * 3.14159265358979 * 1000.0, cg = w * Cg * Rg;   // the small-signal gain at 1 kHz: 1 + (Rf/Rg) (j w Cg Rg / (1 + j w Cg Rg)) / (1 + j w Rf Cf)
            const std::complex<double> j(0, 1); const double g0 = (Is / nVt) * (1.0 + 1.0 / (1.0 + asym)), Rfe = 1.0 / (1.0 / Rf + g0);   // the diodes' small-signal conductance sits in parallel with Rf
            const std::complex<double> H = 1.0 + (Rfe / Rg) * (j * cg / (1.0 + j * cg)) / (1.0 + j * w * Rfe * Cf); gnorm = 1.0 / std::abs(H);
        }
        if (phiV.empty() || rebuild) buildPhi();
    }
    static inline double ln1p(double x) {   // ln(1 + x), x >= 0, to about 1e-5 (a Newton START only: no libm call): 2 atanh((m-1)/(m+1)) on the mantissa, plus e ln 2 (+0.1 % margin: the start must stay on the safe side)
        float y = (float)(1.0 + x); int32_t bits; std::memcpy(&bits, &y, 4); const int e = (bits >> 23) - 127; bits = (bits & 0x7FFFFF) | 0x3F800000; float m; std::memcpy(&m, &bits, 4);
        const double z = (double)(m - 1.0f) / (double)(m + 1.0f), z2 = z * z; return ((double)e * 0.69314718055994531 + 2.0 * z * (1.0 + z2 * (1.0 / 3.0 + z2 * (0.2 + z2 * (1.0 / 7.0 + z2 * (1.0 / 9.0)))))) * 1.001 + 1e-4;
    }
    void buildPhi() {   // V = PHI(c): solve (1 + a) V + a Rf Id(V) = c on the warped grid, by Newton's method to convergence, with the exact exponentials
        phiV.assign((size_t)NP + 1, 0.0); phiM.assign((size_t)NP + 1, 0.0); const double m = 1.0 + asymK, aR = a * Rf * Is;
        for (int k = 0; k <= NP; ++k) {
            const double s = -sm + 2.0 * sm * k / NP, c = c0 * s / (1.0 - std::fabs(s));
            double V = c >= 0.0 ? std::min(c / (1.0 + a), nVt * std::log(1.0 + c / aR)) : std::max(c / (1.0 + a), -m * nVt * std::log(1.0 - c / aR)), di = 0.0;
            for (int it = 0; it < 60; ++it) {
                const double ep = std::exp(V / nVt), en = std::exp(-V / (m * nVt)), id = Is * (ep - en); di = Is * (ep / nVt + en / (m * nVt));
                const double F = (1.0 + a) * V + a * Rf * id - c, dV = F / (1.0 + a + a * Rf * di); V -= dV; if (std::fabs(dV) < 1e-14) break;
            }
            phiV[(size_t)k] = V; phiM[(size_t)k] = (1.0 / (1.0 + a + a * Rf * di)) * c0 / ((1.0 - std::fabs(s)) * (1.0 - std::fabs(s)));
        }
    }
    inline double phi(double c) const {   // cubic Hermite on the warped axis
        double s = c / (c0 + std::fabs(c)); s = std::clamp(s, -sm, sm); const double D = 2.0 * sm / NP, p = (s + sm) / D; const int i = std::min(NP - 1, (int)p); const double u = p - i, u2 = u * u, u3 = u2 * u;
        return (2.0 * u3 - 3.0 * u2 + 1.0) * phiV[(size_t)i] + (u3 - 2.0 * u2 + u) * D * phiM[(size_t)i] + (-2.0 * u3 + 3.0 * u2) * phiV[(size_t)i + 1] + (u3 - u2) * D * phiM[(size_t)i + 1];
    }
    inline void lookup(double V, double& id, double& di) const {
        const double p = (std::clamp(V, -Vm, Vm) + Vm) * (N / (2.0 * Vm)); const int i = std::min(N - 1, (int)p); const double f = p - i;
        id = Id[(size_t)i] + f * (Id[(size_t)i + 1] - Id[(size_t)i]); di = dId[(size_t)i] + f * (dId[(size_t)i + 1] - dId[(size_t)i]);
    }
    int iters = 4;   // Newton steps, started on the correct side of the root so the convergence is monotone (the diode's exponential must not be overshot)
    inline float tick(float vplus) {   // one sample at the (oversampled) rate: volts in, volts out (divided by the 1 kHz gain)
        const double v = (double)vplus, h2 = 0.5 / fs;
        hp = hpA * hp + (v - x1) * hpB; x1 = v;       // the ground leg: a first-order high-pass at 720 Hz (bilinear, pre-warped)
        const double c = aRg * hp + Vf + h2 * gPrev, V = phi(c);
        gPrev = (V - Vf) * ih2 - gPrev; Vf = V;                                  // the trapezoid's own identity V = Vf + h2 (g + gPrev), solved for g
        return (float)((v + V) * (outK > 0.0 ? outK : gnorm));
    }
    inline float tickNewton(float vplus) {   // the reference: Newton's method on the table of Id (the audit sets iters high)
        const double v = (double)vplus, h2 = 0.5 / fs;
        hp = ((1.0 - hc) / (1.0 + hc)) * hp + (v - x1) / (1.0 + hc); x1 = v;       // the ground leg: a first-order high-pass at 720 Hz (bilinear, pre-warped)
        const double u = (Rf / Rg) * hp, c = a * u + Vf + h2 * gPrev, aR = a * Rf * Is, m = 1.0 + asymK; double id, di;
        // F(V) = (1 + a) V + a Rf Id(V) - c is increasing, convex for V > 0 and concave for V < 0. Two upper bounds on the root for c > 0 (c/(1+a), and the diode alone:
        // nVt ln(1 + c/(a Rf Is))) and two lower bounds for c < 0: starting at the smaller one, Newton's method approaches the root from the safe side.
        double V = c >= 0.0 ? std::min(c / (1.0 + a), nVt * ln1p(c / aR)) : std::max(c / (1.0 + a), -m * nVt * ln1p(-c / aR));
        for (int it = 0; it < iters; ++it) {
            lookup(V, id, di);
            const double F = (1.0 + a) * V + a * Rf * id - c, Fp = 1.0 + a + a * Rf * di;
            V -= F / Fp;
        }
        lookup(V, id, di); gPrev = (u - V - Rf * id) / tau; Vf = V;
        return (float)((v + V) * gnorm);
    }
};

// ── CRY BABY WAH: the circuit, not a band-pass ─────────────────────────────────────────────────────────────────────────────────────────
// The Dunlop Crybaby of Holters & Zoelzer, DAFx-11 (Physical modelling of a wah-wah effect pedal as a case study for application of the nodal DK method to circuits with variable
// parts). Netlist, read off the paper's incidence matrices, with Table 1's values (nodes numbered as in its Figure 1; 13 = Vcc, an AC ground):
//   R1 68k 1-2, C1 10n 2-3, R6 1.5k 3-7, Q1 (base 3, collector 4, emitter 5), R3 390 5-0, R2 22k 13-4, R4 470k 4-6, R7 33k 6-7 in parallel with L1 500 mH 6-7, R8 82k 6-0,
//   C2 4.7u 6-0, C3 10n 7-12, C4 220n 4-8, VR1 100k: alpha VR1 from 8 to 9 and (1 - alpha) VR1 from 9 to 0, C5 220n 9-10, R5 470k 4-10, Q2 (base 10, collector 11, emitter 12),
//   R10 1k 13-11, R9 10k 12-0; the output is node 8. Ebers-Moll transistors: Is 20.3 fA, betaF 1430, betaR 4, Vt 26 mV; Vcc 8.15 V.
// The paper's input stage (an AC-coupled emitter follower) is "well approximated by a linear high-pass": the corner is not given; a 16 Hz one-pole is used (it only blocks DC).
// WHAT IS SOLVED, AND HOW. The nodal DK method: each capacitor and the inductor becomes its trapezoidal companion (conductance G = 2C/T, G = T/2L, plus a history current h that is
// the whole state), the nodes' KCL equations Y phi = (history, input) are solved, and the states update by h' = -(h + 2 G v) for a capacitor, h' = h + 2 G v for the inductor. The matrix
// is inverted ONCE; the potentiometer is the only part that moves, and it enters as a rank-2 change of Y (Woodbury: Y^-1 = Y0^-1 - Y0^-1 U (Rv + Q)^-1 U^T Y0^-1, a 2x2 inverse): this
// is the paper's efficient handling of variable parts, and a sample costs one 6x6 product. The paper solves the transistors' non-linear equations by damped Newton iteration; here the
// transistors are LINEARISED at their DC operating point (found once, exactly: Q1 Ic 0.159 mA, gm 6.13 mS; Q2 Ic 0.372 mA, gm 14.3 mS), so nothing iterates. The small-signal model
// is exact for the signal sizes where the circuit is linear; the paper's Figure 5 shows the real circuit saturating smoothly above about 0 dB of output, which this does not model.
// The output is scaled by 1/16 (the resonant peak's gain is at most +24 dB): a full-scale tone at the peak comes out at full scale.
// The peak runs from 413 Hz (heel, Q 17) to 2.2 kHz (toe, Q 2.7) at +24 to +19 dB: measured from this netlist, it is the Cry Baby's known sweep.
struct CryBaby {
    static constexpr int NN = 11, NS = 6;   // unknown nodes 2..12; states: C1 C2 C3 C4 C5 L1
    bool force = false;
    double sr = 48000, T = 1.0 / 48000, alpha = 0.5, alphaSet = -1.0;
    double Y0i[NN][NN] = {}, Lm[NN][2] = {}, Rm[2][NN] = {}, Q2[2][2] = {};
    double W[NS][NS] = {}, w[NS] = {}, o[NS] = {}, ou = 0.0, Gs[NS] = {}, h[NS] = {}, hpX = 0.0, hpY = 0.0, hpA = 0.999;
    int ea[NS] = {}, eb[NS] = {}; double sg[NS] = {};
    static void ebersMoll(double vbe, double vbc, double J[2][2]) {   // d(iB, iC) / d(vbe, vbc)
        const double Vt = 26e-3, Is = 20.3e-15, bF = 1430.0, bR = 4.0, ef = std::exp(vbe / Vt), er = std::exp(vbc / Vt);
        J[0][0] = Is / bF * ef / Vt; J[0][1] = Is / bR * er / Vt; J[1][0] = Is * ef / Vt; J[1][1] = -Is * er / Vt - Is / bR * er / Vt;
    }
    // the DC operating point (nodes 3, 4, 5, 6, 10, 11, 12), solved once offline from the same netlist and Table 1
    static constexpr double Vb[7] = { 0.654580252694, 4.45994945055, 0.0621990179225, 0.654747427384, 4.33766279882, 7.7779363502, 3.72323834162 };
    static void invert(double a[NN][NN], double out[NN][NN]) {   // Gauss-Jordan with partial pivoting (once, at start-up)
        double m[NN][2 * NN]; for (int i = 0; i < NN; ++i) for (int j = 0; j < NN; ++j) { m[i][j] = a[i][j]; m[i][NN + j] = i == j ? 1.0 : 0.0; }
        for (int c = 0; c < NN; ++c) { int p = c; for (int r = c + 1; r < NN; ++r) if (std::fabs(m[r][c]) > std::fabs(m[p][c])) p = r;
            if (p != c) for (int j = 0; j < 2 * NN; ++j) std::swap(m[p][j], m[c][j]);
            const double d = 1.0 / m[c][c]; for (int j = 0; j < 2 * NN; ++j) m[c][j] *= d;
            for (int r = 0; r < NN; ++r) if (r != c) { const double f = m[r][c]; if (f != 0.0) for (int j = 0; j < 2 * NN; ++j) m[r][j] -= f * m[c][j]; } }
        for (int i = 0; i < NN; ++i) for (int j = 0; j < NN; ++j) out[i][j] = m[i][NN + j];
    }
    void init(double fs) {
        sr = fs; T = 1.0 / fs; hpA = 1.0 - 2.0 * 3.14159265358979 * 16.0 / fs;
        double Y[NN + 1][NN + 1] = {};   // index 0 = node 1 (the input), 1..11 = nodes 2..12
        auto st = [&](int a, int b, double g) { a = a == 13 ? 0 : a; b = b == 13 ? 0 : b;   // node numbers: 0 = ground
            if (a) Y[a - 1][a - 1] += g; if (b) Y[b - 1][b - 1] += g; if (a && b) { Y[a - 1][b - 1] -= g; Y[b - 1][a - 1] -= g; } };
        static const int res[10][2] = { {1,2}, {13,4}, {5,0}, {4,6}, {4,10}, {3,7}, {6,7}, {6,0}, {12,0}, {13,11} };
        static const double Rv[10] = { 68e3, 22e3, 390.0, 470e3, 470e3, 1.5e3, 33e3, 82e3, 10e3, 1e3 };
        for (int k = 0; k < 10; ++k) st(res[k][0], res[k][1], 1.0 / Rv[k]);
        static const int el[NS][2] = { {2,3}, {6,0}, {7,12}, {4,8}, {9,10}, {6,7} };
        static const double Cv[5] = { 10e-9, 4.7e-6, 10e-9, 220e-9, 220e-9 };
        for (int k = 0; k < NS; ++k) { ea[k] = el[k][0]; eb[k] = el[k][1]; Gs[k] = k < 5 ? 2.0 * Cv[k] / T : T / (2.0 * 0.5); sg[k] = k < 5 ? -1.0 : 1.0; st(ea[k], eb[k], Gs[k]); }
        // the transistors, linearised: iB, iC as functions of (vbe, vbc); the emitter current is -(iB + iC)
        const int tr[2][3] = { {3,4,5}, {10,11,12} }; const double bias[2][3] = { { Vb[0], Vb[1], Vb[2] }, { Vb[4], Vb[5], Vb[6] } };
        for (int q = 0; q < 2; ++q) { double J[2][2]; ebersMoll(bias[q][0] - bias[q][2], bias[q][0] - bias[q][1], J);
            const int nb = tr[q][0], nc = tr[q][1], ne = tr[q][2]; const double rows[3][2] = { { J[0][0], J[0][1] }, { J[1][0], J[1][1] }, { -(J[0][0] + J[1][0]), -(J[0][1] + J[1][1]) } }; const int rn[3] = { nb, nc, ne };
            for (int r = 0; r < 3; ++r) { const double a0 = rows[r][0], a1 = rows[r][1];   // current = a0 (vb - ve) + a1 (vb - vc)
                if (rn[r] > 1) { const int i = rn[r] - 1; Y[i][nb - 1] += a0 + a1; Y[i][ne - 1] -= a0; Y[i][nc - 1] -= a1; } } }
        double Yu[NN][NN]; for (int i = 0; i < NN; ++i) for (int j = 0; j < NN; ++j) Yu[i][j] = Y[i + 1][j + 1];
        double yin[NN]; for (int i = 0; i < NN; ++i) yin[i] = Y[i + 1][0];
        invert(Yu, Y0i);
        // the pot's two columns: u1 = e8 - e9 (node 8 is index 6, node 9 index 7), u2 = e9
        double U[NN][2] = {}; U[6][0] = 1.0; U[7][0] = -1.0; U[7][1] = 1.0;
        for (int i = 0; i < NN; ++i) for (int c = 0; c < 2; ++c) { double s = 0; for (int k = 0; k < NN; ++k) s += Y0i[i][k] * U[k][c]; Lm[i][c] = s; }
        for (int c = 0; c < 2; ++c) for (int j = 0; j < NN; ++j) { double s = 0; for (int k = 0; k < NN; ++k) s += U[k][c] * Y0i[k][j]; Rm[c][j] = s; }
        for (int a = 0; a < 2; ++a) for (int b = 0; b < 2; ++b) { double s = 0; for (int k = 0; k < NN; ++k) s += U[k][a] * Lm[k][b]; Q2[a][b] = s; }
        for (int i = 0; i < NN; ++i) yinv[i] = yin[i];
        reset(); alphaSet = -1.0; setAlpha(alpha);
    }
    double yinv[NN] = {};
    void reset() { for (int k = 0; k < NS; ++k) h[k] = 0.0; hpX = hpY = 0.0; }
    // the potentiometer moved: the rank-2 update of the inverse, then the 6x6 state matrices
    void setAlpha(double a) {
        a = std::clamp(a, 0.002, 0.998); if (a == alphaSet) return; alphaSet = alpha = a;
        const double VR = 100e3, r1 = a * VR, r2 = (1.0 - a) * VR;
        const double m00 = r1 + Q2[0][0], m01 = Q2[0][1], m10 = Q2[1][0], m11 = r2 + Q2[1][1], det = m00 * m11 - m01 * m10;
        const double i00 = m11 / det, i01 = -m01 / det, i10 = -m10 / det, i11 = m00 / det;   // (Rv + Q)^-1
        double Yi[NN][NN]; double Z[NN][2];
        for (int i = 0; i < NN; ++i) { Z[i][0] = Lm[i][0] * i00 + Lm[i][1] * i10; Z[i][1] = Lm[i][0] * i01 + Lm[i][1] * i11; }
        for (int i = 0; i < NN; ++i) for (int j = 0; j < NN; ++j) Yi[i][j] = Y0i[i][j] - (Z[i][0] * Rm[0][j] + Z[i][1] * Rm[1][j]);
        // phi = Yi (rhs): rhs = -yin Vi + Bh h; Bh[a][k] = -1, Bh[b][k] = +1 (history current k leaves node a and enters node b)
        auto idx = [](int n) { return n <= 1 ? -1 : n - 2; };
        double P[NN][NS], q[NN];
        for (int i = 0; i < NN; ++i) { double s = 0; for (int k = 0; k < NN; ++k) s -= Yi[i][k] * yinv[k]; q[i] = s;
            for (int e = 0; e < NS; ++e) { double t = 0; const int ia = idx(ea[e]), ib = idx(eb[e]); if (ia >= 0) t -= Yi[i][ia]; if (ib >= 0) t += Yi[i][ib]; P[i][e] = t; } }
        for (int e = 0; e < NS; ++e) { const int ia = idx(ea[e]), ib = idx(eb[e]); const bool aIn = ea[e] == 1, bIn = eb[e] == 1;   // (no energy-storing element touches the input node)
            (void)aIn; (void)bIn;
            for (int j = 0; j < NS; ++j) W[e][j] = (ia >= 0 ? P[ia][j] : 0.0) - (ib >= 0 ? P[ib][j] : 0.0);
            w[e] = (ia >= 0 ? q[ia] : 0.0) - (ib >= 0 ? q[ib] : 0.0); }
        for (int j = 0; j < NS; ++j) o[j] = P[6][j]; ou = q[6];   // the output: node 8
    }
    // peak frequency (Hz) of the response as a function of the pot position, from this netlist's small-signal solution (used to map the sweep knobs)
    static double alphaOf(double fPeak) {
        static const double A[25] = { 0.002, 0.05, 0.1, 0.15, 0.2, 0.25, 0.3, 0.35, 0.4, 0.45, 0.5, 0.55, 0.6, 0.65, 0.7, 0.75, 0.8, 0.85, 0.9, 0.95, 0.97, 0.98, 0.99, 0.995, 0.998 };
        static const double F[25] = { 412.73, 422.02, 432.30, 443.29, 455.12, 467.93, 481.90, 497.26, 514.32, 533.45, 555.15, 580.11, 609.30, 644.10, 686.65, 740.36, 811.17, 910.55, 1064.55, 1351.64, 1561.97, 1714.16, 1923.72, 2063.10, 2163.22 };
        if (fPeak <= F[0]) return A[0]; if (fPeak >= F[24]) return A[24];
        int i = 0; while (F[i + 1] < fPeak) ++i; const double t = std::log(fPeak / F[i]) / std::log(F[i + 1] / F[i]); return A[i] + t * (A[i + 1] - A[i]);
    }
    inline float process(float x) {
        const double vi = (double)x - hpX + hpA * hpY; hpX = (double)x; hpY = vi;   // the input stage's high-pass
        double v[NS], out = ou * vi;
        for (int e = 0; e < NS; ++e) { double s = w[e] * vi; for (int j = 0; j < NS; ++j) s += W[e][j] * h[j]; v[e] = s; }
        for (int j = 0; j < NS; ++j) out += o[j] * h[j];
        for (int e = 0; e < NS; ++e) { const double nh = sg[e] * (h[e] + 2.0 * Gs[e] * v[e]); h[e] = std::fabs(nh) < 1e-30 ? 0.0 : nh; }
        return (float)(out * (1.0 / 16.0));
    }
};

// ── FDN REVERB (Hall and Room) ─────────────────────────────────────────────────────────────────────────────────────────────────────────
// A feedback delay network, as Jot & Chaigne (AES 90th Convention, 1991) and Jot (1992) design it: N delay lines whose outputs are mixed by an orthogonal matrix and fed back,
//     x_i(n) = sum_j A_ij f_j(n) + b_i u(n),   y_i(n) = x_i(n - M_i),   f_i = H_i y_i,        A = I - (2/N) u u^T  (the Householder matrix, u = [1 ... 1]; N = 8).
// An orthogonal A with unit-gain lines is lossless (all eigenvalues on the unit circle), so ALL the decay comes from the loop filters, and it is set exactly:
//   * delay lengths M_i mutually prime (the pseudo-random, dense echo pattern; no two lines repeat at a common period), their sum above 0.15 T60 fs (Schroeder's modal density);
//   * the reverberation time T60 at DC: each line's gain g_i = 10^(-3 M_i T_s / T60(0)), so every line falls 60 dB in T60;
//   * the reverberation time at the Nyquist rate, T60(pi) = alpha T60(0): the first-order loop filter H_i(z) = g_i (1 - a_i) / (1 - a_i z^-1) must have |H_i(-1)| = g_i^(1/alpha), which
//     fixes a_i = (1 - r) / (1 + r) with r = g_i^(1/alpha - 1) EXACTLY (Jot's published a_i = (ln 10 / 4) log10(g_i)(1 - 1/alpha^2) is the first-order approximation of this);
//   * the tone-correction filter E(z) = (1 - b z^-1) / (1 - b), b = (1 - alpha)/(1 + alpha), on the output: it restores the initial level the loop filters took out at high frequencies.
// The two outputs take alternate lines with signs (decorrelated left and right). DECAY is T60(0); TONE moves alpha around the type's own value.
// (The values of the Hall and Room line lengths and alphas are design choices: the paper gives the method, not the room.)
struct FdnReverb {
    static constexpr int N = 8;
    double sr = 48000; std::vector<float> line[N]; int len[N] = {}, pos[N] = {}; float g[N] = {}, a[N] = {}, f[N] = {}; float eb = 0, ex = 0, ez[2] = {}, ey[2] = {}; float outGain = 1.0f;
    static bool isPrime(int n) { if (n < 2) return false; for (int d = 2; d * d <= n; ++d) if (n % d == 0) return false; return true; }
    void init(double fs, const double* ms) {
        sr = fs; int last = 0;
        for (int i = 0; i < N; ++i) { int m = std::max(last + 1, (int)std::lround(ms[i] * 0.001 * fs)); while (!isPrime(m)) ++m; len[i] = m; last = m; line[i].assign((size_t)m, 0.0f); }   // primes, so mutually prime
        reset(); set(2.0f, 0.3f);
    }
    void reset() { for (int i = 0; i < N; ++i) { std::fill(line[i].begin(), line[i].end(), 0.0f); pos[i] = 0; f[i] = 0; } ez[0] = ez[1] = ey[0] = ey[1] = 0; }
    int totalLength() const { int s = 0; for (int i = 0; i < N; ++i) s += len[i]; return s; }
    // flat (2026-12-15): NO tone corrector (E = 1), as a real room: the damping that shortens the highs' decay also takes their energy, so a
    // dark alpha is a dark reverb, start and tail. The corrector (|E(-1)| = 1/alpha) lifted the first reflections' highs, more the darker the
    // alpha: a bright splash over a dark tail, and TONE up made the reverb DARKER overall (Hall -9 dB at 12.8 kHz from TONE 0 to 1). An energy
    // corrector (1/sqrt(alpha)) was tried: it holds the whole spectrum still, so TONE did almost nothing. Saved presets keep the old corrector.
    void set(float t60, float alpha, bool flat = false) {
        t60 = std::max(0.05f, t60); alpha = std::clamp(alpha, 0.05f, 1.0f);
        for (int i = 0; i < N; ++i) { const double gi = std::pow(10.0, -3.0 * len[i] / (sr * t60)), r = std::pow(gi, 1.0 / alpha - 1.0); g[i] = (float)gi; a[i] = (float)((1.0 - r) / (1.0 + r)); }
        eb = flat ? 0.0f : (1.0f - alpha) / (1.0f + alpha);
    }
    // one mono sample in, a stereo pair out
    inline void process(float in, float& L, float& R) {
        static const float bIn[N] = { 1, -1, 1, 1, -1, 1, -1, -1 }, cL[N] = { 1, 0, -1, 0, 1, 0, -1, 0 }, cR[N] = { 0, 1, 0, 1, 0, -1, 0, -1 };
        float y[N], s = 0.0f;
        for (int i = 0; i < N; ++i) { y[i] = line[i][(size_t)pos[i]]; f[i] = flush(a[i] * f[i] + g[i] * (1.0f - a[i]) * y[i]); s += f[i]; }
        const float m = (2.0f / (float)N) * s, u = in * 0.35355339f;   // 1 / sqrt(8)
        for (int i = 0; i < N; ++i) { line[i][(size_t)pos[i]] = flush(f[i] - m + bIn[i] * u); if (++pos[i] >= len[i]) pos[i] = 0; }
        float l = 0, r = 0; for (int i = 0; i < N; ++i) { l += cL[i] * y[i]; r += cR[i] * y[i]; }
        const float k = 1.0f / (1.0f - eb);
        const float el = (l - eb * ez[0]) * k, er = (r - eb * ez[1]) * k; ez[0] = l; ez[1] = r;   // E(z) = (1 - b z^-1) / (1 - b)
        L = el * outGain; R = er * outGain;
    }
};

// ── ROOM: an empty room, and the sound bouncing in it ──
// A rectangular room W x D x H (metres), you 2.5 m in front of the listener's spot, the walls one absorption coefficient. The method is Allen & Berkley's image sources (1979): a wall is
// a mirror, so every echo is the sound of a MIRRORED copy of the source, straight from there to you; a copy mirrored n times arrives after n bounces. All copies up to 3 bounces (62
// of them) are placed once, when a knob moves. For each one, with the vector v from the listener (x to the right, y ahead, z up):
//   * the way: r = |v|; the delay is r / c after the direct sound, its level r0 / r relative to it (r0 = the direct distance);
//   * the ANGLE of every bounce: a ray meeting a wall at angle t from its normal (cos t = |v_axis| / r) is reflected with the plane-wave coefficient of a wall of specific impedance zeta,
//         R(t) = (zeta cos t - 1) / (zeta cos t + 1)          zeta = (1 + sqrt(1 - alpha)) / (1 - sqrt(1 - alpha))   so that R(0) = sqrt(1 - alpha) (the absorption alpha),
//     computed in complex numbers (a wall with a reactance would simply give zeta an imaginary part); at grazing angles |R| -> 1: low echoes along the floor stay strong, as in a real room;
//   * the DIRECTION it arrives from: z = v_x + j v_y in the complex plane, the head two ears at +-8.75 cm, so the way to each ear is |z -+ 0.0875| (the interaural delay comes from
//     the geometry) and the pan between the two loudspeakers is a softmax over their directions, equal power (as CHORUS SPACE);
//   * a wall also takes the highs: the copies of n bounces go through n one-pole low-passes, which close as ABSORB opens.
// After the echoes, the diffuse tail: a feedback delay network whose decay is Sabine's, RT60 = 0.161 V / (alpha S), at the level the room's critical distance sets
// (the reverberant-to-direct amplitude ratio is r0 / r_c with r_c = sqrt(alpha S / 16 pi)). SIZE, DEPTH and HEIGHT are the room, ABSORB the walls, MIX the room's level against the dry.
// A knob move crossfades the old and the new echo patterns over 40 ms: no click.
struct Room {
    static constexpr int M = 64;
    bool force = false;
    float on = 0, w = 8.0f, d = 10.0f, h = 3.2f, absorb = 0.3f, mix = 0.5f, level = 1.0f;
    double sr = 48000;
    struct Set { int n = 0; int dl[M] = {}, dr[M] = {}; float gl[M] = {}, gr[M] = {}; unsigned char ord[M] = {}; float tail = 0, t60 = 1; int pre = 0; };
    std::vector<float> buf; int mask = 0, pos = 0;
    Set cur, old; int fade = 0, fadeLen = 1; float kW = -1, kD = -1, kH = -1, kA = -1, apole = 0;
    struct Chan { float l[4][3] = {}, r[4][3] = {}; } chNew, chOld;   // the low-pass states: group n, stage k, per ear (the old pattern keeps its own while it fades out)
    FdnReverb fdn; float tl = 0, tr = 0;
    void init(double fs) {
        sr = fs; int n = 1; while (n < (int)(0.6 * fs) + 16) n <<= 1; buf.assign((size_t)n, 0.0f); mask = n - 1;
        static const double ms[8] = { 29, 31, 37, 41, 43, 47, 53, 59 }; fdn.init(fs, ms); fadeLen = std::max(1, (int)(0.04 * fs)); reset();
    }
    void reset() { std::fill(buf.begin(), buf.end(), 0.0f); pos = 0; fade = 0; fdn.reset(); chNew = Chan(); chOld = Chan(); tl = tr = 0; kW = kD = kH = kA = -1; cur = Set(); old = Set(); }
    // the reflection coefficient of a wall at incidence cos t, for the absorption alpha (complex arithmetic; zeta real here)
    static double refl(double cosT, double alpha) {
        const double r0 = std::sqrt(std::max(0.0, 1.0 - alpha)); const std::complex<double> zeta((1.0 + r0) / std::max(1e-6, 1.0 - r0), 0.0);
        const std::complex<double> R = (zeta * cosT - 1.0) / (zeta * cosT + 1.0); return std::abs(R);
    }
    void build(Set& s) {
        const double W = std::clamp((double)w, 2.0, 60.0), D = std::clamp((double)d, 2.0, 60.0), H = std::clamp((double)h, 2.0, 30.0), c = 343.0, a = 0.0875, alpha = 0.02 + 0.9 * std::clamp((double)absorb, 0.0, 1.0);
        const double xl = 0.5 * W, yl = 0.3 * D, zl = std::min(1.6, 0.5 * H), xs = xl, ys = std::min(D - 0.3, yl + 2.5), zs = std::min(1.4, 0.45 * H);
        const double r0 = std::sqrt((xs - xl) * (xs - xl) + (ys - yl) * (ys - yl) + (zs - zl) * (zs - zl));
        s.n = 0;
        for (int nx = -3; nx <= 3; ++nx) for (int ny = -3; ny <= 3; ++ny) for (int nz = -3; nz <= 3; ++nz) {
            const int ord = std::abs(nx) + std::abs(ny) + std::abs(nz); if (ord < 1 || ord > 3 || s.n >= M) continue;
            const double ix = nx * W + ((nx & 1) ? W - xs : xs), iy = ny * D + ((ny & 1) ? D - ys : ys), iz = nz * H + ((nz & 1) ? H - zs : zs);
            const double vx = ix - xl, vy = iy - yl, vz = iz - zl, r = std::sqrt(vx * vx + vy * vy + vz * vz);
            const double g = (r0 / r) * std::pow(refl(std::fabs(vx) / r, alpha), std::abs(nx)) * std::pow(refl(std::fabs(vy) / r, alpha), std::abs(ny)) * std::pow(refl(std::fabs(vz) / r, alpha), std::abs(nz));
            const std::complex<double> z(vx, vy);   // where it comes from, in the horizontal plane
            const double eR = std::sqrt(std::norm(z - a) + vz * vz), eL = std::sqrt(std::norm(z + a) + vz * vz);
            const double az = std::atan2(vx, vy), wr = std::exp(3.0 * std::cos(az - 0.7853981633974483)), wl = std::exp(3.0 * std::cos(az + 0.7853981633974483)), nrm = 1.0 / std::sqrt(wr * wr + wl * wl);
            const int i = s.n++; s.ord[i] = (unsigned char)ord; s.gl[i] = (float)(g * wl * nrm); s.gr[i] = (float)(g * wr * nrm);
            s.dl[i] = std::clamp((int)std::lround((eL - r0) / c * sr), 1, mask - 2); s.dr[i] = std::clamp((int)std::lround((eR - r0) / c * sr), 1, mask - 2);
        }
        const double S = 2.0 * (W * D + W * H + D * H), V = W * D * H, A = alpha * S, t60 = std::clamp(0.161 * V / A, 0.15, 8.0), rc = std::sqrt(A / (16.0 * 3.14159265358979));
        s.t60 = (float)t60; s.tail = (float)std::min(1.5, r0 / rc) * 0.53f * (float)std::pow(t60, -0.272); s.pre = std::clamp((int)std::lround(0.03 * sr), 1, mask - 2);
        apole = (float)std::exp(-2.0 * 3.14159265358979 * (1500.0 + 9000.0 * (1.0 - std::clamp((double)absorb, 0.0, 1.0)) * 0.9) / sr);
    }
    inline void wet(const Set& st, Chan& ch, float ap, float& wL, float& wR) const {   // the echoes of one pattern at this sample, grouped by bounces, each group through its low-passes
        float aL[4] = {}, aR[4] = {};
        for (int k = 0; k < st.n; ++k) { const int o = st.ord[k]; aL[o] += st.gl[k] * buf[(size_t)((pos - st.dl[k]) & mask)]; aR[o] += st.gr[k] * buf[(size_t)((pos - st.dr[k]) & mask)]; }
        const float bp = 1.0f - ap; wL = wR = 0;
        for (int o = 1; o <= 3; ++o) { float yl = aL[o], yr = aR[o]; for (int s = 0; s < o; ++s) { ch.l[o][s] = flush(ap * ch.l[o][s] + bp * yl); yl = ch.l[o][s]; ch.r[o][s] = flush(ap * ch.r[o][s] + bp * yr); yr = ch.r[o][s]; } wL += yl; wR += yr; }
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        if (w != kW || d != kD || h != kH || absorb != kA) {
            old = cur; chOld = chNew; build(cur); fade = old.n > 0 ? fadeLen : 0; kW = w; kD = d; kH = h; kA = absorb; fdn.set(cur.t60, 1.0f);   // alpha 1: no damping inside the network, so its RT60 is Sabine's exactly; the walls' darkening is the one-pole on its output
        }
        const float m = std::clamp(mix, 0.0f, 1.0f), ap = apole;
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]); buf[(size_t)pos] = x;
            float wL, wR; wet(cur, chNew, ap, wL, wR);
            if (fade > 0) { float oL, oR; wet(old, chOld, ap, oL, oR); const float t = 1.0f - (float)fade / (float)fadeLen; wL = wL * t + oL * (1.0f - t); wR = wR * t + oR * (1.0f - t); --fade; }
            fdn.outGain = cur.tail; float fL, fR; fdn.process(buf[(size_t)((pos - cur.pre) & mask)], fL, fR); tl = flush(ap * tl + (1.0f - ap) * fL); tr = flush(ap * tr + (1.0f - ap) * fR); fL = tl; fR = tr;
            pos = (pos + 1) & mask;
            b[2 * i]     = flush((b[2 * i]     + (wL + fL) * m) * level);
            b[2 * i + 1] = flush((b[2 * i + 1] + (wR + fR) * m) * level);
        }
    }
};

// ── CIRCUIT PEDALS: the transistor pedals as their schematics, on the nodal DK solver of AmpCircuit.h ──
// RANGEMASTER and FUZZ FACE: Holmes, Holters & van Walstijn, DAFx-17 (Figs. 8 and 9, the germanium Ebers-Moll parameters of its Tables: OC44 for the booster, AC128 for the fuzz;
// PNP, Vt 25.5 mV). BIG MUFF: Kimmo Kuusela's "re-engineering the Big Muff" schematic (four BC549C stages, the clipping diodes in the feedback of stages 2 and 3, the passive tone
// stack); the paper gives no transistor model, so the BC549C is frozen to a small-signal SPICE class (Is 7.59 fA, BF 486, BR 2.5, 1N914 diodes: Is 2.52 nA, N 1.752).
struct CircuitFx {
    enum Kind { Treble = 0, Muff = 1, Face = 2, FaceStd = 3 };   // (2026-12-17) FaceStd: the stock Fuzz Face (b >= 0.5: silicon)
    NlDk c; int kind = -1; double fs = 96000.0, ka = -1.0, kb = -1.0, outScale = 1.0, bias = 0.0, kbias = -1.0;   /* (12-17) bias: FaceStd only (Q2 starved: 0 stock .. 1) */ bool ready = false, fullPorts = false;   // fullPorts: every transistor with both junctions and separate diodes (the audit's reference)
    void init(double fsOs, int k) { fs = fsOs; kind = k; ka = kb = kbias = -1.0; ready = false; c.clear(); }
    void reset() { ready = false; ka = kb = kbias = -1.0; }   // the next setup() re-solves the operating point and charges the capacitors to it
    // a, b are the knob positions 0..1 (Treble: a = volume; Face: a = fuzz, b unused; Muff: a = sustain, b = tone)
    void setup(double a, double b) {
        if (kind < 0) return;
        a = std::clamp(a, 0.0, 1.0); b = std::clamp(b, 0.0, 1.0); if (ready && a == ka && b == kb && bias == kbias) return; ka = a; kb = b; kbias = bias;
        c.clear();
        if (kind == Treble) {                                   // Fig. 8, with the paper's negative supply (a positive-ground PNP circuit): Vcc = -9 V
            c.nU = 6; c.Vcc = -9.0; const double x = std::max(0.002, a * a);   // 1 in, 2 base, 3 collector, 4 emitter, 5 wiper, 6 out
            c.resistor(NlDk::kIn, 1, 1e3); c.capacitor(1, 2, 4.7e-9); c.resistor(NlDk::kVcc, 2, 470e3); c.resistor(2, 0, 68e3);
            c.transistor(2, 3, 4, true, 2.029e-6, 108.1, 8.602, 1.062, 1.105);                       // OC44: full Ebers-Moll (it saturates when pushed)
            c.resistor(4, 0, 3.9e3); c.capacitor(4, 0, 47e-6);
            c.resistor(3, 5, std::max(1.0, (1.0 - x) * 10e3)); c.resistor(5, NlDk::kVcc, std::max(1.0, x * 10e3)); c.capacitor(5, 6, 10e-9); c.resistor(6, 0, 1e6); c.out = 6; outScale = 0.15;
        } else if (kind == FaceStd) {                           // (2026-12-17) the Dallas-Arbiter Fuzz Face: 1 in, 2 Q1 base, 3 Q1 c = Q2 b, 4 Q2 e, 5 Q2 c, 6 c-load tap, 7 out, 8 wiper
            c.nU = 8; c.Vcc = 9.0; const bool si = b >= 0.5;
            const double Is = si ? 1.8e-14 : 23.75e-6, bF = si ? 500.0 : 44.90, bR = si ? 6.0 : 4.568, nF = si ? 1.0 : 1.168, nR = si ? 1.0 : 1.171;   // Ge: AC128 class (leakier, hFE 70); Si: BC108 class
            c.resistor(NlDk::kIn, 1, 1e3); c.capacitor(1, 0, 470e-12);                                   // the guitar cable
            c.capacitor(1, 2, 2.2e-6); c.resistor(2, 4, 100e3);                                           // input cap; the 100k DC feedback from Q2's emitter
            c.transistor(2, 3, NlDk::kVcc, true, Is, bF, bR, nF, nR); c.resistor(3, 0, 33e3);             // Q1, its 33k collector load
            c.transistor(3, 5, 4, true, Is, bF, bR, nF, nR);                                              // Q2
            c.resistor(4, 8, std::max(0.5, (1.0 - a) * 1000.0)); c.resistor(8, NlDk::kVcc, std::max(0.5, a * 1000.0)); c.capacitor(8, NlDk::kVcc, 20e-6);   // FUZZ: 1k pot, wiper bypassed by 20 uF (a = 1: all bypassed, full fuzz)
            c.resistor(5, 6, 470.0); c.resistor(6, 0, 8.2e3 * std::pow(8.0, std::clamp(bias, 0.0, 1.0)));   // Q2's collector load 470 + 8k2; (12-17) BIAS starves Q2 (8k2 .. 66k: the gated, sputtering Fuzz Face)
            c.capacitor(5, 7, 10e-9); c.resistor(7, 0, 500e3); c.out = 7; outScale = 0.008;               // 10 nF out, the 500k volume (full); (12-17) 0.8 was 40 dB over the real pedal (FuzzyLogic fit: ours / real = 100)
        } else if (kind == Face) {                              // Fig. 9: 1 a, 2 b(Q1 base), 3 c1 (Q2 base), 4 e2, 5 c2, 6 M, 7 vol, 8 wiper
            c.nU = 8; c.Vcc = 9.0; const double f = 1.0 - a;   // the paper sets every pot to maximum: the wiper at the supply end of the 1 k pot, which is a = 1
            c.resistor(NlDk::kIn, 1, 1e3); c.capacitor(1, 0, 6.8e-9); c.capacitor(1, 2, 2.2e-6); c.resistor(2, 4, 62e3);
            c.transistor(2, 3, NlDk::kVcc, true, 23.75e-6, 44.90, 4.568, 1.168, 1.171); c.resistor(3, 0, 36e3);
            c.transistor(3, 5, 4, true, 23.75e-6, 44.90, 4.568, 1.168, 1.171);                       // AC128
            c.resistor(NlDk::kVcc, 8, std::max(0.5, f * 1000.0)); c.resistor(8, 4, std::max(0.5, (1.0 - f) * 1000.0)); c.capacitor(8, 0, 22e-6);
            c.resistor(5, 6, 11e3); c.resistor(6, 0, 680e3); c.capacitor(6, 7, 0.1e-6); c.resistor(7, 0, 500e3); c.out = 7; outScale = 0.8;
        } else {                                                // Fig. 1; 1 n0, 2 b1, 3 c1, 4 e1, 5 s1, 6 w1, 7 n2, 8 b2, 9 c2, 10 e2, 11 f2, 12 n3, 13 b3, 14 c3, 15 e3, 16 f3, 17 tl, 18 th, 19 tw, 20 b4, 21 c4, 22 e4, 23 out
            c.nU = 23; c.Vcc = 9.0; const double Is = 7.59e-15, bF = 486.0, bR = 2.5, dIs = 2.52e-9, dN = 1.752; const double sus = std::max(0.002, a), tone = b;
            c.capacitor(NlDk::kIn, 1, 1e-6); c.resistor(1, 2, 39e3); c.resistor(2, 3, 470e3); c.capacitor(2, 3, 470e-12); c.resistor(2, 0, 100e3);
            c.resistor(NlDk::kVcc, 3, 47e3); c.transistor(2, 3, 4, false, Is, bF, bR, 1.0, 1.0, false); c.resistor(4, 0, 100);   // Q1 keeps its base-collector junction: it saturates on a loud input
            c.capacitor(3, 5, 1e-6); c.resistor(5, 6, std::max(10.0, (1.0 - sus) * 100e3)); c.resistor(6, 0, std::max(10.0, sus * 100e3)); c.capacitor(6, 7, 1e-6); c.resistor(7, 8, 10e3);
            c.resistor(8, 9, 470e3); c.capacitor(8, 9, 470e-12); c.resistor(8, 0, 100e3); c.resistor(NlDk::kVcc, 9, 47e3); c.transistor(8, 9, 10, false, Is, bF, bR, 1.0, 1.0, !fullPorts); c.resistor(10, 0, 100);
            c.capacitor(9, 11, 1e-6); if (fullPorts) { c.diode(11, 8, dIs, dN); c.diode(8, 11, dIs, dN); } else c.diodePair(11, 8, dIs, dN); c.capacitor(9, 12, 1e-6); c.resistor(12, 13, 10e3);
            c.resistor(13, 14, 470e3); c.capacitor(13, 14, 470e-12); c.resistor(13, 0, 100e3); c.resistor(NlDk::kVcc, 14, 47e3); c.transistor(13, 14, 15, false, Is, bF, bR, 1.0, 1.0, !fullPorts); c.resistor(15, 0, 100);
            c.capacitor(14, 16, 1e-6); if (fullPorts) { c.diode(16, 13, dIs, dN); c.diode(13, 16, dIs, dN); } else c.diodePair(16, 13, dIs, dN);
            c.resistor(14, 17, 27e3); c.capacitor(17, 0, 10e-9); c.capacitor(14, 18, 4.7e-9); c.resistor(18, 0, 27e3);                         // the tone stack: low-pass leg, high-pass leg
            c.resistor(17, 19, std::max(10.0, tone * 100e3)); c.resistor(19, 18, std::max(10.0, (1.0 - tone) * 100e3));
            c.capacitor(19, 20, 1e-6); c.resistor(NlDk::kVcc, 20, 470e3); c.resistor(20, 0, 100e3); c.resistor(NlDk::kVcc, 21, 10e3); c.transistor(20, 21, 22, false, Is, bF, bR, 1.0, 1.0, !fullPorts); c.resistor(22, 0, 2.2e3);
            c.capacitor(21, 23, 1e-6); c.resistor(23, 0, 500e3); c.out = 23; outScale = 1.6;
        }
        c.build(1.0 / fs);
        if (!ready) { c.dcSolve(); ready = true; }
    }
    inline float tick(float x) { return (float)(c.tick((double)x) * outScale); }
};

} // namespace pedals
