// AmpCorePedals.h -- the eight pedals that used to live inside AmpEffect itself (compressor, wah, overdrive, fuzz, octave,
// modulation, delay, reverb), each now a self-contained struct like the rest of AmpPedals*.h: its knobs, its state,
// init(sr) / reset() / process(stereo, frames). The maths are the very same lines as before, moved; the amp's golden test
// (tests/amp_bench.cpp golden / goldencheck) holds them to the old output.
//
// What the amp used to do for them from the outside, they now do themselves:
//   - filter coefficients that follow a knob are worked out again when that knob has moved (before: on every screen change);
//   - the overdrive's BOOST smoother starts at the knob's value on the first block (before: seeded at init).
#pragma once
#include "AmpPedals3.h"
#include "AmpPlate.h"

namespace pedals {

// Fractional read `d` samples behind `pos` (3rd-order Lagrange; linear under 2 samples). Was AmpEffect::readFrac.
inline float coreReadFrac(const std::vector<float>& buf, int pos, float d) {
    const int   n  = (int)buf.size();
    const int   di = (int)d;
    const float fr = d - (float)di;
    int i0 = pos - di; while (i0 < 0) i0 += n;
    int i1 = i0 - 1;   if (i1 < 0) i1 += n;
    if (d < 2.0f) return buf[(size_t)i0] + fr * (buf[(size_t)i1] - buf[(size_t)i0]);
    const int ip = i0 + 1 >= n ? i0 + 1 - n : i0 + 1, i2 = i1 == 0 ? n - 1 : i1 - 1;
    const float c0 = -fr * (fr - 1.0f) * (fr - 2.0f) * (1.0f / 6.0f), c1 = (fr + 1.0f) * (fr - 1.0f) * (fr - 2.0f) * 0.5f, c2 = -(fr + 1.0f) * fr * (fr - 2.0f) * 0.5f, c3 = (fr + 1.0f) * fr * (fr - 1.0f) * (1.0f / 6.0f);
    return c0 * buf[(size_t)ip] + c1 * buf[(size_t)i0] + c2 * buf[(size_t)i1] + c3 * buf[(size_t)i2];
}
struct CoreDc1 { float x1 = 0, y1 = 0; inline float process(float x, float R) { const float y = x - x1 + R * y1; x1 = x; y1 = std::fabs(y) < 1e-20f ? 0.0f : y; return y; } void reset() { x1 = y1 = 0; } };
inline void coreKeep(Biquad& q, const Biquad& n) { q.b0 = n.b0; q.b1 = n.b1; q.b2 = n.b2; q.a1 = n.a1; q.a2 = n.a2; }   // new coefficients, the state kept

// ── COMPRESSOR (Giannoulis, Massberg & Reiss, JAES 2012) ────────────────────
struct Compressor {
    bool force = false;
    float on = 0, threshold = 0.55f, ratio = 4.0f, attack = 5.0f, release = 80.0f, mix = 0.8f, makeup = 6.0f, autoMk = 0.0f, knee = 6.0f;   // (2026-12-11) -27 dB, mostly wet, +6 dB made up: it squeezes a guitar out of the box at about the level it came in (at -14 dB and half dry it was ~inaudible; AUTO makeup jumped +20 dB)
    float gr = 0.0f; double sr = 48000;
    void init(double s) { sr = s; reset(); }
    void reset() { gr = 0.0f; }
    static inline float fastLog2(float x) {
        union { float f; uint32_t i; } v{ x };
        const float e = (float)((int)((v.i >> 23) & 255) - 127); v.i = (v.i & 0x007FFFFFu) | 0x3F800000u;
        const float t = (v.f - 1.0f) / (v.f + 1.0f), t2 = t * t;
        return e + 2.8853901f * t * (1.0f + t2 * (0.33333333f + t2 * (0.2f + t2 * 0.14285714f)));
    }
    static inline float fastExp2(float x) {
        x = std::max(x, -126.0f); const float fi = std::floor(x), f = x - fi;
        const float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * (0.00961813f + f * (0.00133336f + f * 0.00015404f)))));
        union { float f; uint32_t i; } v{ p }; v.i += (uint32_t)((int)fi) << 23; return v.f;
    }
    void process(float* buf, size_t n) {
        if ((on < 0.5f && !force) || mix < 0.001f || ratio < 1.01f) return;
        const float aa = std::exp(-1.0f / (std::max(0.1f, attack)  * 0.001f * (float)sr));
        const float ar = std::exp(-1.0f / (std::max(0.1f, release) * 0.001f * (float)sr));
        const float slope = 1.0f / ratio - 1.0f;
        const float T = -60.0f + 60.0f * std::clamp(threshold, 0.0f, 1.0f), W = std::max(0.0f, knee);   // THRESH in dB along the knob: 0 = -60 dB .. 1 = 0 dB (0.77 = -14 dB, the old default; it was a linear level: four fifths of its travel sat above the guitar)
        const float mkDb = makeup + (autoMk > 0.5f ? -T * (1.0f - 1.0f / ratio) : 0.0f);
        const float mk = std::pow(10.0f, mkDb / 20.0f);
        const float k20 = 6.0205999f;
        for (size_t i = 0; i < n; ++i) {
            const float s = std::max(std::fabs(buf[2*i]), std::fabs(buf[2*i+1]));
            const float x = k20 * fastLog2(std::max(s, 1e-6f));
            const float d = x - T;
            float gc = 0.0f;
            if (2.0f * d > W) gc = slope * d;
            else if (W > 0.0f && 2.0f * std::fabs(d) <= W) { const float u = d + 0.5f * W; gc = slope * u * u / (2.0f * W); }
            gr = (gc < gr) ? aa * gr + (1.0f - aa) * gc : ar * gr + (1.0f - ar) * gc;
            if (gr > -1e-5f && gc == 0.0f) gr = 0.0f;
            const float gain = gr == 0.0f ? 1.0f : fastExp2(gr * 0.16609640f);
            const float g = (gain * mix + (1.0f - mix)) * mk;
            buf[2*i]   = buf[2*i]   * g;
            buf[2*i+1] = buf[2*i+1] * g;
        }
    }
};

// ── WAH: the Cry Baby circuit (Holters & Zoelzer 2011), swept by an LFO or by the picking ──
struct Wah {
    bool force = false;
    float on = 0, depth = 0.8f, rate = 2.0f, autoMode = 0.0f, wMin = 400.0f, wMax = 1800.0f;
    float lvl = 1.0f;   // (2026-12-15) LEVEL: 1 Matched (x19: a guitar through the sweep sits ~2 dB under bypass), 0 Vintage (the circuit / 16: -27 dB)
    float phase = 0.0f, env = 0.0f; double sr = 48000, blockRs = 1.0;
    CryBaby cry;
    void init(double s) { sr = s; blockRs = 44100.0 / std::max(8000.0, s); cry.init(s); reset(); phase = 0.0f; }
    void reset() { cry.reset(); env = 0.0f; }
    void update(const float* buffer, size_t start, size_t len) {
        float pos;
        if (autoMode > 0.5f) {
            float pk = 0.f;
            for (size_t i = start; i < start + len; ++i) pk = std::max(pk, std::fabs(0.5f * (buffer[2*i] + buffer[2*i+1])));
            const double blocks = (double)len * blockRs / 256.0;
            const float k = (float)(1.0 - std::pow(0.6, blocks));
            env += k * (pk - env);
            pos = std::clamp(env * 4.0f, 0.f, 1.f) * depth;
        } else {
            phase += 2.0f * (float)AMPDSP_PI * rate * (float)len / (float)sr;
            if (phase > 2.0f * (float)AMPDSP_PI) phase -= 2.0f * (float)AMPDSP_PI;
            pos = (0.5f + 0.5f * std::sin(phase)) * depth;
        }
        const float lo = std::clamp(wMin, 80.0f, 8000.0f), hi = std::clamp(wMax, lo, 10000.0f);
        const float peak = std::clamp(lo + (hi - lo) * pos, 413.0f, 2160.0f);
        cry.setAlpha(CryBaby::alphaOf((double)peak));
    }
    void process(float* buf, size_t n) {
        if (!((on > 0.5f || force) && depth > 0.001f)) return;
        constexpr size_t kWahStep = 32;
        for (size_t i = 0; i < n; ++i) {
            if (i % kWahStep == 0) update(buf, i, std::min(kWahStep, n - i));
            const float mono = 0.5f * (buf[2*i] + buf[2*i+1]);
            const float y = lvl > 0.5f ? cry.process(mono) * 19.0f : cry.process(mono);
            buf[2*i] = y; buf[2*i+1] = y;
        }
    }
};

// ── OVERDRIVE: Tube Screamer circuit / Blues Breaker / distortion / treble booster circuit; TYPE Off is its bypass ──
struct Overdrive {
    bool force = false;
    float type = 0, gain = 1.0f, drive = 5.0f, asym = 0.0f;
    static constexpr float kDistMk = 1.35f;   // Matched DISTORT: at DRIVE 5 on the test take, at the dry level (-2.6 dB without it)
    float lvl = 1.0f;   // (2026-12-15) LEVEL: 1 Matched (a fresh pedal: at DRIVE 5 and BOOST 1 the Tube Screamer sits at bypass level and grows a little
                        // with DRIVE, the treble booster +6 dB), 0 Vintage (saved presets: as they were made)
    double sr = 48000; float smoothCoef = 0.004f; bool seeded = false;
    aa::OversamplerN odOs, tsOs, cirOs; aa::AdaaTanh adaa; aa::AdaaHardClip clip;
    TsCore ts; int tsFac = 0; CircuitFx cir; CoreDc1 dc; Smooth sBoost;
    int typeI() const { return std::clamp((int)std::lround(type), 0, 4); }
    int fac() const { const int t = typeI(); return t == 1 ? tsOs.factor() : t == 4 ? cirOs.factor() : t > 0 ? odOs.factor() : 1; }
    void init(double s) {
        sr = s; const double rs = 44100.0 / std::max(8000.0, s);
        smoothCoef = rs == 1.0 ? 0.004f : (float)(1.0 - std::pow(1.0 - 0.004, rs));
        // the pedal runs at its rateNeed (88.2 kHz and up); only the Tube Screamer's clipper needs 176.4 kHz: it alone is oversampled, inside
        { const int f = aa::osFor(s, 88200.0); odOs.init(f, 100.0, true); cirOs.init(f, 100.0, true); tsOs.init(aa::osFor(s, 176400.0), 100.0, true); }
        cir.init(s * (double)cirOs.factor(), CircuitFx::Treble); cir.setup(drive / 10.0, 0.0); tsFac = 0; seeded = false;
    }
    void reset() { adaa.reset(); clip.reset(); odOs.reset(); tsOs.reset(); ts.reset(); cir.reset(); }
    void boostBlock(float* v, int n) {
        const int bt = typeI();
        if (bt == 1) { for (int i = 0; i < n; ++i) v[i] = ts.tick(v[i]); return; }
        if (bt == 4) { for (int i = 0; i < n; ++i) v[i] = cir.tick(v[i]); return; }
        const float dr = 1.0f + drive * 0.5f, g = 1.0f + drive * 0.2f;
        if (bt == 3 && lvl > 0.5f) {   // Matched: the clip level stays put and DRIVE raises the gain into it (Vintage raised the clip level WITH the gain, so a guitar never reached it)
            const float k = g * dr, bias = asym; for (int i = 0; i < n; ++i) v[i] = (clip(v[i] * k + bias, 1.0f) - bias) * (kDistMk / k); return; }
        if (bt == 3) { const float bias = asym * dr; for (int i = 0; i < n; ++i) v[i] = (clip(v[i] * g + bias, dr) - bias) / g; return; }
        const float as = ((bt == 2) ? 0.15f : 0.0f) + 0.6f * asym;
        const float d = std::max(0.001f, dr), tA = std::tanh(as), norm = std::tanh(d + as) - tA;
        const float quietGain = g * d * (1.0f - tA * tA) / std::max(1e-6f, std::fabs(norm));
        float u[16], t[16];
        for (int i = 0; i < n; ++i) u[i] = v[i] * g * d + as;
        aa::adaaTanhBatch(adaa, u, t, n);
        for (int i = 0; i < n; ++i) { const float q = t[i] - tA; v[i] = (std::fabs(norm) > 1e-6f ? q / norm : q) / quietGain; }
    }
    void process(float* buf, size_t n) {
        const int bt = typeI();
        if (!seeded) { sBoost.init(gain, smoothCoef); seeded = true; }
        if (bt == 0 && !force) return;
        aa::OversamplerN& os = bt == 1 ? tsOs : odOs;
        const int f = os.factor();
        if (bt == 1) { if (tsFac != f) { ts.init(sr * (double)f); tsFac = f; } ts.setup(drive / 10.0, asym); ts.outK = lvl > 0.5f ? 0.38 : 0.0; }
        if (bt == 4) cir.setup(drive / 10.0, 0.0);
        const float dcR = 1.0f - 2.0f * 3.14159265f * 15.0f / (float)sr;
        for (size_t i = 0; i < n; ++i) {
            const float b = sBoost.next(gain);
            float y = 0.5f * (buf[2*i] + buf[2*i+1]);
            if (bt > 0) { float hs[16]; os.upBlock(y, hs); boostBlock(hs, f); y = os.downBlock(hs); if (bt == 4 && lvl > 0.5f) y *= 2.0f; }
            if (asym > 0.0f || (lvl > 0.5f && bt > 0)) y = dc.process(y, dcR);   // Matched: the output coupling cap every one of these circuits has (a clipped guitar is lopsided: it carried DC)
            y *= b;
            buf[2*i] = y; buf[2*i+1] = y;
        }
    }
};

// ── (2026-12-16) The TS808 TONE stage: what comes after the clipper in the real pedal (the clipper alone is TsCore) ──
// Netlist (cushychicken.github.io, tube_screamer.asc, traced): Vclip -R8 1k- P; C3 0.22u P-gnd; R9 10k P-Vref; P = op-amp IN+;
// IN- = N; R10 1k OUT-N; TONE pot 20k linear, t = TONE/10: Rb = 20k (1-t) + 1 between N and the wiper W, Ra = 20k - Rb + 2 between P and W;
// W -C6 0.22u- -R11 220- gnd. With IN- = IN+ (ideal op-amp), G = 1/Ra + 1/Rb, g0 = 1/R8 + 1/R9, k1 = G R11 + 1:
//    H(s) = OUT / Vclip = (1/R8) [G + s C6 (k1 + R10/Rb)] / [ g0 G + s (g0 C6 k1 + C3 G + C6/Ra) + s^2 C3 C6 k1 ]
// At the pot's middle the stage is "balanced" (no boost or cut but the 723 Hz low-pass of R8 C3); TONE up = Rb small = treble boost.
// Bilinear transform, pre-warped at 1 kHz. Output divided by |H(1 kHz)| at TONE 5, so turning the stage on keeps the 1 kHz level.
struct TsTone {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0, sr = 48000, norm = 1; float toneSet = -1.0f;
    static void analog(double t, double& n0, double& n1, double& d0, double& d1, double& d2) {
        const double R8 = 1000, R9 = 10000, R10 = 1000, R11 = 220, C3 = 0.22e-6, C6 = 0.22e-6, P = 20000;
        const double Rb = P * (1.0 - std::clamp(t, 0.0, 1.0)) + 1.0, Ra = P - Rb + 2.0;   // Rb: the IN- side; TONE 10 -> Rb ~ 1 ohm: full treble
        const double G = 1.0 / Ra + 1.0 / Rb, g0 = 1.0 / R8 + 1.0 / R9, k1 = G * R11 + 1.0;
        n0 = G / R8; n1 = C6 * (k1 + R10 / Rb) / R8; d0 = g0 * G; d1 = g0 * C6 * k1 + C3 * G + C6 / Ra; d2 = C3 * C6 * k1;
    }
    static double mag(double t, double f) {
        double n0, n1, d0, d1, d2; analog(t, n0, n1, d0, d1, d2); const double w = 2.0 * 3.14159265358979 * f;
        const std::complex<double> s(0.0, w); return std::abs((n0 + n1 * s) / (d0 + d1 * s + d2 * s * s));
    }
    void init(double s) { sr = s; norm = 1.0 / mag(0.5, 1000.0); toneSet = -1.0f; reset(); }
    void reset() { z1 = z2 = 0.0; }
    void set(float tone010) {
        if (tone010 == toneSet) return; toneSet = tone010;
        double n0, n1, d0, d1, d2; analog(tone010 / 10.0, n0, n1, d0, d1, d2);
        const double w0 = 2.0 * 3.14159265358979 * 1000.0, K = w0 / std::tan(w0 / (2.0 * sr)), K2 = K * K;
        const double A0 = d0 + d1 * K + d2 * K2, A1 = 2.0 * d0 - 2.0 * d2 * K2, A2 = d0 - d1 * K + d2 * K2;
        const double B0 = n0 + n1 * K, B1 = 2.0 * n0, B2 = n0 - n1 * K;
        b0 = B0 / A0 * norm; b1 = B1 / A0 * norm; b2 = B2 / A0 * norm; a1 = A1 / A0; a2 = A2 / A0;
    }
    inline float tick(float x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return (float)y; }
};

// ── (2026-12-16) KLON: the Klon Centaur's circuit (General Guitar Gadgets replica schematic, 2014-09-10; values = the original's) ──
// Buffer out S. Gain path: S -C3 0.1u- T; T -(R6 10k || C5 68n)- G = IC1b IN+; G -Rtop- Vb (gang b of the 100k dual GAIN pot, Rtop = 100k g);
//   IC1b: feedback R12 422k || C8 390p; ground leg (R11 15k || C7 82n) + R10 2k + Rbot (= 100k (1-g)): gain 4.6 .. 25.8 (Coda Effects). IC1b runs on +9 V: its output swings
//   about +-11 V around Vb (TL072 on the charge pump's +18 / -9 V: the Klon's famous headroom; the diodes do the clipping). Then -C9 1u- -R13 1k- D: two 1N34A (germanium) to ground; D -C10 1u- E; E -R16 47k- SUM; E -C11 2.2n- -R15 22k- SUM.
// Clean path: S -(R5 5k1 || C4 68n)- U; U -R8 1k5- Vb; U -C6 390n- -R9 1k- Vb; U -gang a- Vb, its wiper Wa (clean = most at GAIN 0); Wa -R17 27k- SUM; Wa -R18 12k- -C12 27n- SUM.
// Low path: T -R7 1k5- V; V -C16 1u- gnd; V -R19 15k- SUM.  SUM = IC2a IN- (virtual ground): feedback R20 392k || C13 820p (inverting; IC2 on 18 V: no clipping).
// Treble (IC2b, inverting): OUT2 -R21 1k8- [TREBLE 10k linear] -R23 4k7- OUT3, wiper -C14 3.9n- IN-; OUT2 -R22 100k- IN-; OUT3 -R24 100k- IN-:
//   H = -(Gw/R22 + s C14 (1/Ra + 1/R22)) / (Gw/R24 + s C14 (1/Rb + 1/R24)), Ra = R21 + 10k (1-t), Rb = 10k t + R23, Gw = 1/Ra + 1/Rb.
// Every capacitor is a trapezoidal companion (i = Gc v - h); each linear network is solved by its inverse matrix (rebuilt only when GAIN moves); the diode node by a
// bracketed Newton step. Runs at 176.4 kHz and up. Output: 1 kHz small-signal gain 1 at GAIN 3 / TREBLE 5, times kMatch (BOOST adds level as in the other types).
#ifndef KLON_VRAIL
#define KLON_VRAIL 11.0   // test hook: the Klon gain stage's swing (V); 11 = the charge pump's +18/-9 V rails
#endif
#ifndef KLON_COUNT_IT
#define KLON_COUNT_IT
#endif
struct KlonNet {   // a small linear network: nodes 1..n unknown, 0 = AC ground (or a virtual ground), -1 = the input (known)
    struct E { int a, b; double r, C, g, h, i; bool cap; };
    int n = 0; std::vector<E> e; double M[4][4] = {};
    void clear(int nn) { n = nn; e.clear(); }
    int R(int a, int b, double r) { e.push_back({ a, b, std::max(r, 1.0), 0, 0, 0, 0, false }); return (int)e.size() - 1; }
    int Cp(int a, int b, double c) { e.push_back({ a, b, 0, c, 0, 0, 0, true }); return (int)e.size() - 1; }
    void build(double T) {
        double A[4][4] = {};
        for (E& x : e) { x.g = x.cap ? 2.0 * x.C / T : 1.0 / x.r;
            if (x.a > 0) A[x.a - 1][x.a - 1] += x.g; if (x.b > 0) A[x.b - 1][x.b - 1] += x.g; if (x.a > 0 && x.b > 0) { A[x.a - 1][x.b - 1] -= x.g; A[x.b - 1][x.a - 1] -= x.g; } }
        double m[4][8] = {}; for (int i = 0; i < n; ++i) { for (int j = 0; j < n; ++j) m[i][j] = A[i][j]; m[i][n + i] = 1.0; }
        for (int c = 0; c < n; ++c) { int p = c; for (int q = c + 1; q < n; ++q) if (std::fabs(m[q][c]) > std::fabs(m[p][c])) p = q;
            for (int j = 0; j < 2 * n; ++j) std::swap(m[p][j], m[c][j]); const double d = 1.0 / m[c][c]; for (int j = 0; j < 2 * n; ++j) m[c][j] *= d;
            for (int q = 0; q < n; ++q) if (q != c) { const double f = m[q][c]; for (int j = 0; j < 2 * n; ++j) m[q][j] -= f * m[c][j]; } }
        for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) M[i][j] = m[i][n + j];
    }
    void rhs(double vin, double* r) const {   // KCL, currents leaving each node = 0: the known input and the capacitors' history
        for (int i = 0; i < n; ++i) r[i] = 0.0;
        for (const E& x : e) { if (x.a > 0 && x.b == -1) r[x.a - 1] += x.g * vin; if (x.b > 0 && x.a == -1) r[x.b - 1] += x.g * vin;
            if (x.cap) { if (x.a > 0) r[x.a - 1] += x.h; if (x.b > 0) r[x.b - 1] -= x.h; } }
    }
    void solve(const double* r, double* v) const { for (int i = 0; i < n; ++i) { double s = 0.0; for (int j = 0; j < n; ++j) s += M[i][j] * r[j]; v[i] = s; } }
    void update(double vin, const double* v) {   // each element's current a -> b, and the capacitors' new history
        for (E& x : e) { const double va = x.a > 0 ? v[x.a - 1] : x.a == -1 ? vin : 0.0, vb = x.b > 0 ? v[x.b - 1] : x.b == -1 ? vin : 0.0, d = va - vb;
            if (x.cap) { x.i = x.g * d - x.h; x.h = x.g * d + x.i; } else x.i = x.g * d; }
    }
    void reset() { for (E& x : e) { x.h = 0.0; x.i = 0.0; } }
    void getH(double* o) const { int j = 0; for (const E& x : e) if (x.cap) o[j++] = x.h; }
    void setH(const double* o) { int j = 0; for (E& x : e) if (x.cap) x.h = o[j++]; }
};
struct KlonCore {
    KlonNet nb, na, nc;   // the gain/low path (T, G, V), the clean path (U, Y, Wa, Z), the clipper (X, D, E, F)
    int iRtop = 0, iR19 = 0, iRa1 = 0, iRa2 = 0, iR17 = 0, iC12 = 0, iR16 = 0, iR15 = 0;
    double fs = 176400.0, T = 1.0 / 176400.0, g = -1.0, t = -1.0;
    double Rbot = 50000.0, h7 = 0.0, h8 = 0.0, Gc7 = 0.0, Gc8 = 0.0, h13 = 0.0, Gc13 = 0.0, vD = 0.0;
    double tb0 = 1.0, tb1 = 0.0, ta1 = 0.0, tz = 0.0, norm = 1.0;
    double Is = 2.0e-7, nVt = 1.3 * 0.02585;   // the clipping pair: 1N34A germanium (the original); setDiodes(true): 1N914 silicon (the common mod; the DIY captures' DSi)
    static constexpr double Vrail = KLON_VRAIL;   // (2026-12-16 05:15) was 3: the Klon's charge pump runs IC1b on +18 / -9 V around Vb 4.5 V
    static constexpr double kMatch = 3.18;   // (12-16: 2.63 -> 3.18 with the TONE audio taper, same match) Matched: at DRIVE 5 / TONE 5 on a 0.5-peak chord the Klon sits where the Tube Screamer does at DRIVE 5 (+3.0 dB over bypass; klon_lvl probe)
    void init(double f) {
        fs = f; T = 1.0 / f; g = t = -1.0;
        nb.clear(3); nb.Cp(-1, 1, 0.1e-6); nb.R(1, 2, 10e3); nb.Cp(1, 2, 68e-9); iRtop = nb.R(2, 0, 50e3); nb.R(1, 3, 1.5e3); nb.Cp(3, 0, 1e-6); iR19 = nb.R(3, 0, 15e3);
        na.clear(4); na.R(-1, 1, 5.1e3); na.Cp(-1, 1, 68e-9); na.R(1, 0, 1.5e3); na.Cp(1, 2, 0.39e-6); na.R(2, 0, 1e3); iRa1 = na.R(1, 3, 50e3); iRa2 = na.R(3, 0, 50e3);
        iR17 = na.R(3, 0, 27e3); na.R(3, 4, 12e3); iC12 = na.Cp(4, 0, 27e-9);
        nc.clear(4); nc.Cp(-1, 1, 1e-6); nc.R(1, 2, 1e3); nc.Cp(2, 3, 1e-6); iR16 = nc.R(3, 0, 47e3); nc.Cp(3, 4, 2.2e-9); iR15 = nc.R(4, 0, 22e3); nc.build(T);
        Gc7 = 2.0 * 82e-9 / T; Gc8 = 2.0 * 390e-12 / T; Gc13 = 2.0 * 820e-12 / T; probeClip();
        Gc7 = 2.0 * 82e-9 / T; Gc8 = 2.0 * 390e-12 / T; Gc13 = 2.0 * 820e-12 / T;
        reset(); setup(0.3, 0.8517); norm = 1.0; norm = kMatch / measure1k(); reset();   /* 0.8517: the pot at the same split (half the track) the level was matched at before the audio taper (0.5 on the old linear law) */   // measure1k includes kMatch: this leaves gain 1 x kMatch
    }
    void reset() { nb.reset(); na.reset(); nc.reset(); h7 = h8 = h13 = 0.0; vD = 0.0; vDp = 0.0; tz = 0.0; for (double& v : xf) v = 0.0; for (double& v : xc) v = 0.0; }
    void setup(double gain01, double treble01) {
        gain01 = std::clamp(gain01, 0.0, 1.0); treble01 = std::clamp(treble01, 0.0, 1.0);
        if (gain01 != g) { g = gain01; const double P = 100e3;
            nb.e[(size_t)iRtop].r = std::max(50.0, P * g); nb.build(T); Rbot = std::max(1.0, P * (1.0 - g));
            na.e[(size_t)iRa1].r = std::max(50.0, P * g); na.e[(size_t)iRa2].r = std::max(50.0, P * (1.0 - g)); na.build(T);
            double keepB[3], keepA[3]; nb.getH(keepB); na.getH(keepA); probeFront(); nb.setH(keepB); na.setH(keepA); }
        if (treble01 != t) { t = treble01; const double R21 = 1.8e3, R23 = 4.7e3, R22 = 100e3, R24 = 100e3, C14 = 3.9e-9, P = 10e3;
            const double tr = (std::pow(10.0, 2.0 * t) - 1.0) / 99.0;   // (2026-12-16) an audio (A) taper: the DIY Klon fits put TONE 0.2 / 0.9 / 2.5 / 4.5 on real 4 / 5 / 8 / 8 (A: 0.5 / 0.9 / 3.9)
            const double Ra = R21 + P * (1.0 - tr), Rb = P * tr + R23, Gw = 1.0 / Ra + 1.0 / Rb;
            const double n0 = -Gw / R22, n1 = -C14 * (1.0 / Ra + 1.0 / R22), d0 = Gw / R24, d1 = C14 * (1.0 / Rb + 1.0 / R24);
            const double K = 2.0 * fs;   // bilinear (first order: the cutoffs sit far below fs / 2)
            const double a0 = d0 + d1 * K; tb0 = (n0 + n1 * K) / a0; tb1 = (n0 - n1 * K) / a0; ta1 = (d0 - d1 * K) / a0; }
    }
    void setDiodes(bool si) { Is = si ? 2.52e-9 : 2.0e-7; nVt = (si ? 1.752 : 1.3) * 0.02585; }   // (2026-12-16) KLON DIODES; Si as the RAT's 1N914
    inline double did(double v) const { const double x = std::clamp(v / nVt, -60.0, 60.0); return 2.0 * Is * std::sinh(x); }
    inline double ddid(double v) const { const double x = std::clamp(v / nVt, -60.0, 60.0); return 2.0 * Is * std::cosh(x) / nVt; }
    // ── the fast path: the same trapezoidal discretisation as tickRef, as state-space matrices probed from it (front: 8 states, clipper: 3)
    double Af[8][8] = {}, Bf[8] = {}, Cf[2][8] = {}, Df[2] = {}, xf[8] = {};
    double Ac[3][3] = {}, Bc[3] = {}, Ec[3] = {}, Cp[3] = {}, Dp = 0.0, Co[3] = {}, Do = 0.0, Fo = 0.0, kc = 1.0, xc[3] = {}; double vDp = 0.0;
    void frontStep(const double* x, double u, double* xn, double& O1, double& Il) {   // generic: nb, na and the gain stage from the state x = (nb caps, h7, h8, na caps)
        double r[4], vb[4], va[4]; nb.setH(x); na.setH(x + 5); double h7s = x[3], h8s = x[4];
        nb.rhs(u, r); nb.solve(r, vb); nb.update(u, vb); const double G = vb[1], Ib = nb.e[(size_t)iR19].i;
        na.rhs(u, r); na.solve(r, va); na.update(u, va); Il = Ib + na.e[(size_t)iR17].i + na.e[(size_t)iC12].i;
        const double Rg2 = 2e3 + Rbot, K1 = (G / 15e3 + Gc7 * G - h7s) / (1.0 / 15e3 + Gc7 + 1.0 / Rg2);
        O1 = G + (K1 / Rg2 + h8s) / (1.0 / 422e3 + Gc8);
        { const double v7 = G - K1, i7 = Gc7 * v7 - h7s; h7s = Gc7 * v7 + i7; const double v8 = O1 - G, i8 = Gc8 * v8 - h8s; h8s = Gc8 * v8 + i8; }
        nb.getH(xn); xn[3] = h7s; xn[4] = h8s; na.getH(xn + 5);
    }
    void clipStep(const double* x, double u, double id, double* xn, double& p, double& Io) {   // generic: the clipper network with a given diode current
        double r[4], vc[4]; nc.setH(x); nc.rhs(u, r); nc.solve(r, vc); p = vc[1];
        for (int i = 0; i < 4; ++i) vc[i] -= nc.M[i][1] * id;
        nc.update(u, vc); Io = nc.e[(size_t)iR16].i + nc.e[(size_t)iR15].i; nc.getH(xn);
    }
    void probeFront() {
        double x[8], xn[8], O1, Il;
        for (int j = 0; j <= 8; ++j) { for (double& v : x) v = 0.0; double u = 0.0; if (j < 8) x[j] = 1.0; else u = 1.0;
            frontStep(x, u, xn, O1, Il);
            for (int i = 0; i < 8; ++i) (j < 8 ? Af[i][j] : Bf[i]) = xn[i];
            if (j < 8) { Cf[0][j] = O1; Cf[1][j] = Il; } else { Df[0] = O1; Df[1] = Il; } }
    }
    void probeClip() {
        double x[3], xn[3], p, Io; kc = nc.M[1][1];
        for (int j = 0; j <= 4; ++j) { for (double& v : x) v = 0.0; double u = 0.0, id = 0.0; if (j < 3) x[j] = 1.0; else if (j == 3) u = 1.0; else id = 1.0;
            clipStep(x, u, id, xn, p, Io);
            for (int i = 0; i < 3; ++i) (j < 3 ? Ac[i][j] : j == 3 ? Bc[i] : Ec[i]) = xn[i];
            if (j < 3) { Cp[j] = p; Co[j] = Io; } else if (j == 3) { Dp = p; Do = Io; } else Fo = Io; }
    }
    inline double tick(double s) {
        double y0 = Df[0] * s, y1 = Df[1] * s, xn[8];
        for (int i = 0; i < 8; ++i) { y0 += Cf[0][i] * xf[i]; y1 += Cf[1][i] * xf[i]; }
        for (int i = 0; i < 5; ++i) { double a = Bf[i] * s; for (int j = 0; j < 5; ++j) a += Af[i][j] * xf[j]; xn[i] = a; }   // block diagonal: the gain path (C3, C5, C16, C7, C8) and the clean path (C4, C6, C12) share no state
        for (int i = 5; i < 8; ++i) { double a = Bf[i] * s; for (int j = 5; j < 8; ++j) a += Af[i][j] * xf[j]; xn[i] = a; }
        for (int i = 0; i < 8; ++i) xf[i] = xn[i];
        const double O1 = y0, q = O1 / Vrail, O1c = O1 / std::sqrt(std::sqrt(1.0 + q * q * q * q));
        const double p = Cp[0] * xc[0] + Cp[1] * xc[1] + Cp[2] * xc[2] + Dp * O1c, k = kc;
        double lo = std::min(0.0, p), hi = std::max(0.0, p);
        double v = std::clamp(2.0 * vD - vDp, lo, hi);   // the diode voltage moves smoothly at 4x: start from its linear extrapolation
        for (int it = 0; it < 24; ++it) {
            if (it == 4) { const double bnd = nVt * std::asinh(std::fabs(p) / (2.0 * Is * k)); if (p > 0.0) hi = std::min(hi, bnd); else lo = std::max(lo, -bnd); v = std::clamp(v, lo, hi); }   // slow to converge (Newton from far above): cut the bracket at the diode's own bound
            const double xx = std::clamp(v / nVt, -60.0, 60.0), ex = std::exp(xx), ei = 1.0 / ex;
            const double f = v - p + k * Is * (ex - ei); if (f > 0.0) hi = v; else lo = v; double nv = v - f / (1.0 + k * Is * (ex + ei) / nVt);
            if (nv <= lo || nv >= hi) nv = 0.5 * (lo + hi); KLON_COUNT_IT if (std::fabs(nv - v) < 1e-7) { v = nv; break; } v = nv; }
        vDp = vD; vD = v; const double id = (p - v) / k;
        const double Io = Co[0] * xc[0] + Co[1] * xc[1] + Co[2] * xc[2] + Do * O1c + Fo * id;
        double xcn[3]; for (int i = 0; i < 3; ++i) xcn[i] = Ac[i][0] * xc[0] + Ac[i][1] * xc[1] + Ac[i][2] * xc[2] + Bc[i] * O1c + Ec[i] * id;
        xc[0] = xcn[0]; xc[1] = xcn[1]; xc[2] = xcn[2];
        const double I = y1 + Io, o2 = (h13 - I) / (1.0 / 392e3 + Gc13); { const double i13 = Gc13 * o2 - h13; h13 = Gc13 * o2 + i13; }
        const double o3 = tb0 * o2 + tz; tz = tb1 * o2 - ta1 * o3;
        return o3 * norm * kMatch;
    }
    inline double tickRef(double s) {   // the generic network solve (the reference the matrices are probed from; klon_check compares the two)
        double r[4], vb[4], va[4], vc[4];
        nb.rhs(s, r); nb.solve(r, vb); nb.update(s, vb); const double G = vb[1], Ib = nb.e[(size_t)iR19].i;
        na.rhs(s, r); na.solve(r, va); na.update(s, va); const double Ia = na.e[(size_t)iR17].i + na.e[(size_t)iC12].i;
        // gain stage: IN- = G; K1 between (R11 || C7) and R10 + Rbot
        const double Rg2 = 2e3 + Rbot, K1 = (G / 15e3 + Gc7 * G - h7) / (1.0 / 15e3 + Gc7 + 1.0 / Rg2);
        const double iZg = K1 / Rg2, O1 = G + (iZg + h8) / (1.0 / 422e3 + Gc8);
        { const double v7 = G - K1, i7 = Gc7 * v7 - h7; h7 = Gc7 * v7 + i7; const double v8 = O1 - G, i8 = Gc8 * v8 - h8; h8 = Gc8 * v8 + i8; }
        const double q = O1 / Vrail, O1c = O1 / std::sqrt(std::sqrt(1.0 + q * q * q * q));   // the op-amp's swing (a smooth limit at about +-11 V)
        // clipper: v = M (r - e_D Id(vD)); vD = p - k Id(vD), solved by Newton inside the bracket [min(0,p), max(0,p)] cut by the diode bound; Id then taken as (p - vD) / k
        nc.rhs(O1c, r); nc.solve(r, vc); const double p = vc[1], k = nc.M[1][1];
        double lo = std::min(0.0, p), hi = std::max(0.0, p);
        { const double bnd = nVt * std::asinh(std::fabs(p) / (2.0 * Is * k)); if (p > 0.0) hi = std::min(hi, bnd); else lo = std::max(lo, -bnd); }   // k Id(v) = p - v <= |p|: the solution lies inside the diode's own bound
        double v = std::clamp(vD, lo, hi);
        for (int it = 0; it < 24; ++it) { const double f = v - p + k * did(v); if (f > 0.0) hi = v; else lo = v; const double dv = f / (1.0 + k * ddid(v)); double nv = v - dv;
            if (nv <= lo || nv >= hi) nv = 0.5 * (lo + hi); if (std::fabs(nv - v) < 1e-9) { v = nv; break; } v = nv; }
        vD = v; const double id = (p - v) / k; for (int i = 0; i < 4; ++i) vc[i] -= nc.M[i][1] * id;
        nc.update(O1c, vc); const double Id_ = nc.e[(size_t)iR16].i + nc.e[(size_t)iR15].i;
        // summing amp (inverting, virtual ground): OUT2/R20 + (Gc13 OUT2 - h13) + I = 0
        const double I = Ia + Ib + Id_, o2 = (h13 - I) / (1.0 / 392e3 + Gc13); { const double i13 = Gc13 * o2 - h13; h13 = Gc13 * o2 + i13; }
        // treble stage (first order, transposed direct form)
        const double o3 = tb0 * o2 + tz; tz = tb1 * o2 - ta1 * o3;
        return o3 * norm * kMatch;
    }
    double measure1k() {   // the small-signal gain at 1 kHz (10 mV in), after the coupling caps have settled
        const int N = (int)(0.25 * fs), M0 = (int)(0.15 * fs); double sx = 0.0, sy = 0.0;
        for (int i = 0; i < N; ++i) { const double x = 0.01 * std::sin(2.0 * 3.14159265358979 * 1000.0 * i / fs), y = tick(x); if (i >= M0) { sx += x * x; sy += y * y; } }
        return std::sqrt(sy / std::max(1e-30, sx));
    }
};

// ── (2026-12-16) RAT: the ProCo RAT's circuit (values as ElectroSmash's "ProCo RAT analysis" lists them) ──
// Input: 22 nF and 1M (a 7 Hz high-pass) into the LM308's IN+. Gain stage: non-inverting, feedback DISTORTION (100k log) || 100 pF; IN- to ground through
//   560 R + 4.7 uF and 47 R + 2.2 uF (gain up to 1 + 100k / 47 above ~1.5 kHz). The LM308 (30 pF compensation) is the sound: a single-pole op-amp, GBW ~1 MHz
//   (so at full gain its band ends near 500 Hz), slew rate 0.3 V/us, output about +-3.5 V around the 4.5 V bias. Modelled as its macro-model: Vout' = w (V+ - V-),
//   backward Euler (stiff-safe), the step limited to the slew rate and the output to the rails. Then 4.7 uF, 1k, two 1N914 to ground (Is 2.52 nA, n 1.75),
//   FILTER: 1k5 + 100k linear into 3.3 nF (32 kHz down to 475 Hz), the JFET buffer (unity, 1M load). TONE 10 = FILTER fully open (brightest).
struct RatCore {
    KlonNet ng, nc;   // the op-amp's feedback network (IN-, the two legs) driven by Vout; the clipper + filter (X, D, F) driven by Vout
    int iRd = 0, iRf = 0, iCf = 0; double fs = 176400.0, T = 1.0 / 176400.0, d = -1.0, t = -1.0;
    double a = 0.0, vout = 0.0, vD = 0.0, vDp = 0.0, hpX = 0.0, hpY = 0.0, hpA = 0.0, kc = 1.0, norm = 1.0;
    static constexpr double w = 2.0 * 3.14159265358979 * 1.0e6, SR = 0.3e6, Vrail = 3.5, Is = 2.52e-9, nVt = 1.752 * 0.02585;
    static constexpr double kMatch = 0.192;   // Matched: DRIVE 5 / TONE 5 on a 0.5-peak chord sits where the TS does at DRIVE 5 (+3.0 dB over bypass; klon_lvl probe: +17.35 dB before)
    void init(double f) {
        fs = f; T = 1.0 / f; d = t = -1.0;
        ng.clear(3); iRd = ng.R(-1, 1, 50e3); ng.Cp(-1, 1, 100e-12); ng.R(1, 2, 560.0); ng.Cp(2, 0, 4.7e-6); ng.R(1, 3, 47.0); ng.Cp(3, 0, 2.2e-6);
        nc.clear(3); nc.Cp(-1, 1, 4.7e-6); nc.R(1, 2, 1e3); iRf = nc.R(2, 3, 1.5e3 + 50e3); iCf = nc.Cp(3, 0, 3.3e-9); nc.R(3, 0, 1e6);
        hpA = 1.0 / (1.0 + 2.0 * 3.14159265358979 * 7.2 * T);   // 22 nF into 1M: one-pole high-pass
        reset(); setup(0.5, 0.5); norm = kMatch;   // a high-gain circuit: its level is set on a loud chord (rat_lvl probe), not by a small-signal gain
    }
    void reset() { ng.reset(); nc.reset(); vout = vD = vDp = hpX = hpY = 0.0; for (double& v : xg) v = 0.0; for (double& v : xc2) v = 0.0; }
    void setup(double dist01, double filt01) {
        dist01 = std::clamp(dist01, 0.0, 2.0); filt01 = std::clamp(filt01, 0.0, 1.2);   // (2026-12-16) filt 1..1.2 (TONE 10..12): the cap shrinks to a quarter; dist 1..2 (DRIVE 10..20): the pot grows past 100k to 1M (a gain mod)
        if (dist01 != d) { d = dist01; const double tap = d <= 1.0 ? (std::pow(10.0, 2.0 * d) - 1.0) / 99.0 : std::pow(10.0, d - 1.0);   // a log (audio) pot
            ng.e[(size_t)iRd].r = std::max(100.0, 100e3 * tap); ng.build(T);
            a = ng.M[0][0] * (1.0 / ng.e[(size_t)iRd].r + 2.0 * 100e-12 / T);  probeG(); }   // V- = a Vout + b: Vout enters node 1 through Rd and the 100 pF
        if (filt01 != t) { t = filt01; nc.e[(size_t)iRf].r = 1.5e3 + 100e3 * (1.0 - std::min(t, 1.0)); nc.e[(size_t)iCf].C = t > 1.0 ? 3.3e-9 * (1.0 - 3.75 * (t - 1.0)) : 3.3e-9; nc.build(T); kc = nc.M[1][1];  probeC(); }
    }
    // the fast path: state-space matrices probed from the generic solves (feedback net: 3 states; clipper + filter: 2 states)
    double Ag[3][3] = {}, Bg[3] = {}, Cb[3] = {}, xg[3] = {}, Ac2[2][2] = {}, Bc2[2] = {}, Ec2[2] = {}, Cp2[2] = {}, Dp2 = 0.0, Co2[2] = {}, Do2 = 0.0, Fo2 = 0.0, xc2[2] = {};
    void probeG() {   // b = Cb x (V- with Vout = 0); x' = Ag x + Bg Vout
        double keep[3]; ng.getH(keep); double r[4], v[4];
        for (int j = 0; j <= 3; ++j) { double x[3] = { 0, 0, 0 }, u = 0.0; if (j < 3) x[j] = 1.0; else u = 1.0; ng.setH(x);
            if (j < 3) { ng.rhs(0.0, r); ng.solve(r, v); Cb[j] = v[0]; }
            ng.setH(x); ng.rhs(u, r); ng.solve(r, v); ng.update(u, v); double xn[3]; ng.getH(xn); for (int i = 0; i < 3; ++i) (j < 3 ? Ag[i][j] : Bg[i]) = xn[i]; }
        ng.setH(keep);
    }
    void probeC() {   // p = Cp2 x + Dp2 u; x' = Ac2 x + Bc2 u + Ec2 id; out = Co2 x + Do2 u + Fo2 id
        double keep[2]; nc.getH(keep); double r[4], v[4];
        for (int j = 0; j <= 3; ++j) { double x[2] = { 0, 0 }, u = 0.0, id = 0.0; if (j < 2) x[j] = 1.0; else if (j == 2) u = 1.0; else id = 1.0; nc.setH(x);
            nc.rhs(u, r); nc.solve(r, v); const double p = v[1]; for (int i = 0; i < 3; ++i) v[i] -= nc.M[i][1] * id; nc.update(u, v); double xn[2]; nc.getH(xn);
            for (int i = 0; i < 2; ++i) (j < 2 ? Ac2[i][j] : j == 2 ? Bc2[i] : Ec2[i]) = xn[i];
            if (j < 2) { Cp2[j] = p; Co2[j] = v[2]; } else if (j == 2) { Dp2 = p; Do2 = v[2]; } else Fo2 = v[2]; }
        nc.setH(keep);
    }
    inline double tick(double s) {
        const double vp = hpY = hpA * (hpY + s - hpX); hpX = s;
        const double b = Cb[0] * xg[0] + Cb[1] * xg[1] + Cb[2] * xg[2];
        double vn = (vout + T * w * (vp - b)) / (1.0 + T * w * a);
        vn = std::clamp(vn, vout - SR * T, vout + SR * T); vn = std::clamp(vn, -Vrail, Vrail);
        { double xn[3]; for (int i = 0; i < 3; ++i) xn[i] = Ag[i][0] * xg[0] + Ag[i][1] * xg[1] + Ag[i][2] * xg[2] + Bg[i] * vn; xg[0] = xn[0]; xg[1] = xn[1]; xg[2] = xn[2]; }
        vout = vn;
        const double p = Cp2[0] * xc2[0] + Cp2[1] * xc2[1] + Dp2 * vout, k = kc;
        double lo = std::min(0.0, p), hi = std::max(0.0, p), x = std::clamp(2.0 * vD - vDp, lo, hi);
        for (int it = 0; it < 24; ++it) {
            if (it == 4) { const double bnd = nVt * std::asinh(std::fabs(p) / (2.0 * Is * k)); if (p > 0.0) hi = std::min(hi, bnd); else lo = std::max(lo, -bnd); x = std::clamp(x, lo, hi); }
            const double xx = std::clamp(x / nVt, -60.0, 60.0), ex = std::exp(xx), ei = 1.0 / ex;
            const double f = x - p + k * Is * (ex - ei); if (f > 0.0) hi = x; else lo = x; double nx = x - f / (1.0 + k * Is * (ex + ei) / nVt);
            if (nx <= lo || nx >= hi) nx = 0.5 * (lo + hi); if (std::fabs(nx - x) < 1e-7) { x = nx; break; } x = nx; }
        vDp = vD; vD = x; const double id = (p - x) / k;
        const double y = Co2[0] * xc2[0] + Co2[1] * xc2[1] + Do2 * vout + Fo2 * id;
        { const double n0 = Ac2[0][0] * xc2[0] + Ac2[0][1] * xc2[1] + Bc2[0] * vout + Ec2[0] * id, n1 = Ac2[1][0] * xc2[0] + Ac2[1][1] * xc2[1] + Bc2[1] * vout + Ec2[1] * id; xc2[0] = n0; xc2[1] = n1; }
        return y * norm;
    }
    inline double tickRef(double s) {   // the generic solves (rat_check compares the two)
        const double vp = hpY = hpA * (hpY + s - hpX); hpX = s;
        double r[4], v[4]; ng.rhs(0.0, r); ng.solve(r, v); const double b = v[0];
        double vn = (vout + T * w * (vp - b)) / (1.0 + T * w * a);
        vn = std::clamp(vn, vout - SR * T, vout + SR * T); vn = std::clamp(vn, -Vrail, Vrail);   // slew rate, then the rails
        ng.rhs(vn, r); ng.solve(r, v); ng.update(vn, v); vout = vn;
        nc.rhs(vout, r); nc.solve(r, v); const double p = v[1], k = kc;
        double lo = std::min(0.0, p), hi = std::max(0.0, p), x = std::clamp(2.0 * vD - vDp, lo, hi);
        for (int it = 0; it < 24; ++it) {
            if (it == 4) { const double bnd = nVt * std::asinh(std::fabs(p) / (2.0 * Is * k)); if (p > 0.0) hi = std::min(hi, bnd); else lo = std::max(lo, -bnd); x = std::clamp(x, lo, hi); }
            const double xx = std::clamp(x / nVt, -60.0, 60.0), ex = std::exp(xx), ei = 1.0 / ex;
            const double f = x - p + k * Is * (ex - ei); if (f > 0.0) hi = x; else lo = x; double nx = x - f / (1.0 + k * Is * (ex + ei) / nVt);
            if (nx <= lo || nx >= hi) nx = 0.5 * (lo + hi); if (std::fabs(nx - x) < 1e-7) { x = nx; break; } x = nx; }
        vDp = vD; vD = x; const double id = (p - x) / k; for (int i = 0; i < 3; ++i) v[i] -= nc.M[i][1] * id;
        nc.update(vout, v);
        return v[2] * norm;
    }
    double measure1k() {
        const int N = (int)(0.25 * fs), M0 = (int)(0.15 * fs); double sx = 0.0, sy = 0.0;
        for (int i = 0; i < N; ++i) { const double x = 1e-4 * std::sin(2.0 * 3.14159265358979 * 1000.0 * i / fs), y = tick(x); if (i >= M0) { sx += x * x; sy += y * y; } }
        return std::sqrt(sy / std::max(1e-30, sx));
    }
};

// The overdrive with the tone stage: Overdrive::process runs word for word (saved presets stay bit-identical: /fp:fast rule), then,
// with TONE STAGE on and the TYPE Mid-hump (the Tube Screamer), the TS808 tone stage. The pedal DLL uses this one.
struct OverdriveT : Overdrive {
    float tstage = 0.0f;   // TONE STAGE: 0 none (as every preset was made), 1 the circuit's tone stage
    float tone = 5.0f;     // TONE 0..10 (the 20k linear pot; 5 = balanced)
    float kdiode = 0.0f;   // (2026-12-16) KLON DIODES: 0 germanium (as built), 1 silicon
    TsTone tt;
    KlonCore klon; aa::OversamplerN klonOs; Smooth sKlon; float kDrv = 5.0f, kTone = 5.0f; bool klonSeeded = false; RatCore rat;
    void init(double s) { Overdrive::init(s); tt.init(s); klonOs.init(aa::osFor(s, 176400.0), 100.0, true); klon.init(s * (double)klonOs.factor()); rat.init(s * (double)klonOs.factor()); klonSeeded = false; }
    void reset() { Overdrive::reset(); tt.reset(); klon.reset(); rat.reset(); klonOs.reset(); klonSeeded = false; }
    void process(float* buf, size_t n) {
        const long ty = std::lround(type);
        if (ty == 5 || ty == 6) {   // KLON / RAT (a TYPE past the old ones: no saved preset reaches it); DRIVE = its GAIN, TONE = its TREBLE, BOOST = level
            if (!klonSeeded) { sKlon.init(gain, smoothCoef); kDrv = drive; kTone = tone; klonSeeded = true; }
            if (ty == 5) klon.setDiodes(kdiode >= 0.5f);
            const int f = klonOs.factor(); const float c16 = 1.0f - std::pow(1.0f - smoothCoef, 16.0f);   // DRIVE and TONE glide (their networks are rebuilt every 16 samples while they move)
            for (size_t i0 = 0; i0 < n; i0 += 16) {
                kDrv += c16 * (drive - kDrv); kTone += c16 * (tone - kTone); if (std::fabs(kDrv - drive) < 1e-4f) kDrv = drive; if (std::fabs(kTone - tone) < 1e-4f) kTone = tone;
                if (ty == 5) klon.setup(kDrv / 10.0, kTone / 10.0); else rat.setup(kDrv / 10.0, kTone / 10.0);
                for (size_t i = i0; i < std::min(n, i0 + 16); ++i) { float hs[16]; klonOs.upBlock(0.5f * (buf[2*i] + buf[2*i+1]), hs);
                    if (ty == 5) { for (int j = 0; j < f; ++j) hs[j] = (float)klon.tick((double)hs[j]); } else { for (int j = 0; j < f; ++j) hs[j] = (float)rat.tick((double)hs[j]); }
                    const float y = klonOs.downBlock(hs) * sKlon.next(gain); buf[2*i] = y; buf[2*i+1] = y; } }
            return;
        }
        Overdrive::process(buf, n);
        if (tstage < 0.5f || typeI() == 0 || (typeI() != 1 && tstage < 1.5f)) { if (tt.z1 != 0.0 || tt.z2 != 0.0) tt.reset(); return; }   // (2026-12-16) 2 = All types
        tt.set(tone);
        for (size_t i = 0; i < n; ++i) { const float y = tt.tick(buf[2*i]); buf[2*i] = y; buf[2*i+1] = y; }
    }
};

// ── FUZZ: two ADAA tanh stages (Classic), or the Big Muff / Fuzz Face schematics on the nodal DK solver ──
struct Fuzz {
    bool force = false;
    float on = 0, type = 0, sustain = 6.0f, tone = 5.0f, level = 0.25f, bass = 120.0f, clipK = 3.0f, asym = 0.0f;
    float lvl = 1.0f;   // (2026-12-15) LEVEL: 1 Matched (a fresh pedal: the three types sit at the dry level at their defaults, and the classic one has its
                        // output cap), 0 Vintage (saved presets: the Sustain type 20 dB over the others, as they were made)
    static constexpr float kMkClassic = 1.46f, kMkMuff = 0.148f, kMkFace = 1.86f;   // Matched: each type at the dry level at its defaults (they were -3.3, +16.6, -5.4 dB)
    double sr = 48000;
    aa::OversamplerN fuzzOs, cirOs; aa::AdaaTanh adaa1, adaa2; CircuitFx cir; int cirKind = -1;
    Biquad hp, lo, hi; float bassSet = -1.0f; CoreDc1 dc;
    int typeI() const { return std::clamp((int)std::lround(type), 0, 2); }
    int fac() const { return typeI() == 0 ? fuzzOs.factor() : cirOs.factor(); }
    void init(double s) {
        sr = s;   // the pedal runs at its rateNeed (88.2 kHz and up, enough for the Muff / Face circuits); the classic fuzz's two clippers need 176.4 kHz: they alone are oversampled, inside
        fuzzOs.init(aa::osFor(s, 176400.0), 100.0, true); cirOs.init(aa::osFor(s, 88200.0), 100.0, true);
        cir.init(s * (double)cirOs.factor(), typeI() == 1 ? CircuitFx::Muff : CircuitFx::Face); cirKind = typeI(); cir.setup(sustain / 10.0, tone / 10.0);
        coreKeep(lo, Biquad::lowpass(s, 650.0, 0.707)); coreKeep(hi, Biquad::highpass(s, 1100.0, 0.707)); bassSet = -1.0f;
    }
    void reset() { hp.reset(); lo.reset(); hi.reset(); adaa1.reset(); adaa2.reset(); fuzzOs.reset(); cirOs.reset(); cir.reset(); dc.reset(); }
    void process(float* buf, size_t n) {
        if (on < 0.5f && !force) return;
        if (bassSet != bass) { coreKeep(hp, Biquad::highpass(sr, bass, 0.707)); bassSet = bass; }
        const int ft = typeI();
        if (ft > 0) {
            if (cirKind != ft) { cir.init(sr * (double)cirOs.factor(), ft == 1 ? CircuitFx::Muff : CircuitFx::Face); cirKind = ft; }
            cir.setup(sustain / 10.0, tone / 10.0);
            const int f = cirOs.factor(); const float dcR = 1.0f - 2.0f * 3.14159265f * 15.0f / (float)sr;
            for (size_t i = 0; i < n; ++i) {
                float hs[16]; cirOs.upBlock(0.5f * (buf[2*i] + buf[2*i+1]), hs);
                for (int j = 0; j < f; ++j) hs[j] = cir.tick(hs[j]);
                float y = dc.process(cirOs.downBlock(hs), dcR) * level * (lvl > 0.5f ? 4.0f * (ft == 1 ? kMkMuff : kMkFace) : 4.0f);
                buf[2*i] = y; buf[2*i+1] = y;
            }
            return;
        }
        const float g = 1.0f + sustain * sustain * 1.2f;
        const float t = tone / 10.0f;
        const int f = fuzzOs.factor(); const float k2 = clipK;
        const float b1 = 0.8f * asym, dcR = 1.0f - 2.0f * 3.14159265f * 15.0f / (float)sr;
        for (size_t i = 0; i < n; ++i) {
            const float x = hp.process(0.5f * (buf[2*i] + buf[2*i+1]));
            float hs[16], a[16], c[16];
            fuzzOs.upBlock(x, hs);
            for (int j = 0; j < f; ++j) hs[j] *= g;
            if (b1 != 0.0f) { for (int j = 0; j < f; ++j) hs[j] += b1; }
            aa::adaaTanhBatch(adaa1, hs, a, f);
            for (int j = 0; j < f; ++j) a[j] *= k2;
            aa::adaaTanhBatch(adaa2, a, c, f);
            for (int j = 0; j < f; ++j) c[j] *= 0.8f;
            float y = fuzzOs.downBlock(c);
            if (b1 != 0.0f || lvl > 0.5f) y = dc.process(y, dcR);
            const float l = lo.process(y), h = hi.process(y);
            y = (l * (1.0f - t) + h * t * 1.6f) * (lvl > 0.5f ? level * kMkClassic : level);
            buf[2*i] = y; buf[2*i+1] = y;
        }
    }
};
// (2026-12-16) The fuzz with BASS CUT on every type: the Muff and Face circuits get a high-pass at their output (the Muff versions differ most in their coupling caps:
// the EHX unit in ToneTwist has ~8 dB less at 71 Hz than the DIY one at the same knobs). Fuzz::process runs word for word; bpre 0 = as before.
struct FuzzT : Fuzz {
    float bpre = 0.0f; Biquad hpAll; float bassAll = -1.0f;
    CircuitFx face; aa::OversamplerN faceOs; int faceKind = -1; CoreDc1 faceDc;   // (2026-12-17) TYPE 3 / 4: the stock Fuzz Face (Ge / Si)
    static constexpr float kMkStd = 1.86f;   // Matched level (to be measured)
    int stdType() const { const long t = std::lround(type); return t >= 3 ? (int)std::min(4L, t) : 0; }
    void init(double s) { Fuzz::init(s); hpAll.reset(); bassAll = -1.0f; faceOs.init(aa::osFor(s, 88200.0), 100.0, true); face.init(s * (double)faceOs.factor(), CircuitFx::FaceStd); faceKind = -1; }
    void reset() { Fuzz::reset(); hpAll.reset(); face.reset(); faceOs.reset(); faceDc.reset(); }
    void process(float* buf, size_t n) {
        const int st = stdType();
        if (st > 0) {
            if (on < 0.5f && !force) return;
            if (faceKind != st) { face.init(sr * (double)faceOs.factor(), CircuitFx::FaceStd); faceKind = st; }
            face.bias = asym; face.setup(sustain / 10.0, st == 4 ? 1.0 : 0.0);   // (12-17) ASYM = the Face's BIAS (Q2 starve)
            const int f = faceOs.factor(); const float dcR = 1.0f - 2.0f * 3.14159265f * 15.0f / (float)sr;
            for (size_t i = 0; i < n; ++i) {
                float hs[16]; faceOs.upBlock(0.5f * (buf[2*i] + buf[2*i+1]), hs);
                for (int j = 0; j < f; ++j) hs[j] = face.tick(hs[j]);
                const float y = faceDc.process(faceOs.downBlock(hs), dcR) * level * (lvl > 0.5f ? 4.0f * kMkStd : 4.0f); buf[2*i] = y; buf[2*i+1] = y;
            }
        } else Fuzz::process(buf, n);
        if (bpre >= 0.5f && (on >= 0.5f || force) && (typeI() > 0 || st > 0)) {   // after the circuit: a high-pass before a saturating fuzz barely shows (it restores the level)
            if (bassAll != bass) { coreKeep(hpAll, Biquad::highpass(sr, bass, 0.707)); bassAll = bass; }
            for (size_t i = 0; i < n; ++i) { const float m = hpAll.process(buf[2*i]); buf[2*i] = m; buf[2*i+1] = m; }
        }
    }
};

// ── OCTAVE: -1 and -2 by flip-flop dividers, +1 by a rectifier, oversampled ──
struct Octave {
    bool force = false;
    float on = 0, down = 0.6f, up = 0.0f, dry = 0.7f, trackHz = 280.0f, toneHz = 900.0f, down2 = 0.0f;
    double sr = 48000; int fac = 4; float trackSet = -1.0f, toneSet = -1.0f;
    aa::OversamplerN os; Biquad track, smooth, upHp, smooth2;
    float env = 0.0f; int sign = 0; bool flip = false, flip2 = false;
    void init(double s) {
        sr = s; /* a pedal never converts its rate: the host runs it at the rate it needs (rateNeed) */ fac = 1; os.init(fac, 100.0, true);
        coreKeep(upHp, Biquad::highpass(s * fac, 90.0, 0.707)); trackSet = toneSet = -1.0f;
    }
    void reset() { track.reset(); smooth.reset(); smooth2.reset(); upHp.reset(); env = 0.0f; sign = 0; flip2 = false; }
    void process(float* buf, size_t n) {
        if (on < 0.5f && !force) return;
        if (trackSet != trackHz) { coreKeep(track, Biquad::lowpass(sr * fac, trackHz, 0.9)); trackSet = trackHz; }
        if (toneSet != toneHz) { coreKeep(smooth, Biquad::lowpass(sr * fac, toneHz, 0.707)); coreKeep(smooth2, Biquad::lowpass(sr * fac, std::min(toneHz * 0.6, 600.0), 0.707)); toneSet = toneHz; }
        const float envK = 1.0f - std::exp(-1.0f / (0.010f * (float)sr * (float)fac));
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (buf[2*i] + buf[2*i+1]);
            const float y = os.process(x, [&](float u) {
                env += envK * (std::fabs(u) - env);
                const float tr = track.process(u);
                const int sg = tr > 0.002f ? 1 : tr < -0.002f ? -1 : sign;
                if (sg > 0 && sign <= 0) { flip = !flip; if (flip) flip2 = !flip2; }
                sign = sg;
                const float dn = smooth.process((flip ? 1.0f : -1.0f) * env * 1.6f);
                const float dn2 = smooth2.process((flip2 ? 1.0f : -1.0f) * env * 1.8f);
                const float upv = upHp.process(std::fabs(u)) * 1.5f;
                return u * dry + dn * down + dn2 * down2 + upv * up; });
            buf[2*i] = y; buf[2*i+1] = y;
        }
    }
};

// ── MODULATION: tremolo, chorus, flanger, phaser, vibrato ──
// Every control means something in every type (at its default, each type sounds as it always did):
//   TREMOLO  MIX: below half, the dry sound blends back in.  SPREAD: the right side's LFO is turned up to 180 degrees from the left (a
//            stereo / panning tremolo).  VOICES: 1 the classic tremolo; 2..4 a HARMONIC tremolo (the sound split in 2..4 bands, the bands
//            pulsing out of step, like a 60s brownface).  FEEDBACK: the playing feeds the LFO: pick harder and it speeds up.  STAGES: 6 the
//            classic; fewer = a harder chop; more = the slow, smeared swell of an optical cell.
//   CHORUS / FLANGER / VIBRATO  FEEDBACK: regeneration (the flanger's own; a little for chorus and vibrato).  STAGES: the bucket brigade's
//            tone: 6 open; fewer = darker (an old BBD), more = brighter.  SPREAD: the right side up to 6 ms later (wider).  VOICES: the
//            voices (vibrato too: an ensemble).  MIX on VIBRATO: below half, the dry sound returns (vibrato into chorus, as on a Uni-Vibe).
//   PHASER   DEPTH: how far the notches sweep (0.5 = the full classic sweep; 0 = still; above = wider).  VOICES: the right side's sweep
//            offset by 60..180 degrees (stereo).
struct Modulation {
    bool force = false;
    float on = 0, type = 0, rate = 2.0f, depth = 0.5f, feedback = 0.0f, mix = 0.5f, stages = 6.0f, spread = 0.0f, voices = 1.0f, shape = 0.0f;
    double sr = 48000;
    float phase = 0.0f, lfoPeak = 1.0f, lfoKey = -1.0f, tremKey = -1.0f, tremNorm = 1.0f, mixDry = 0.7071f, mixWet = 0.7071f;
    std::vector<float> dL, dR; int pos = 0;
    std::array<Allpass1, 12> phL, phR; std::array<float, 12> phCs{}, phCsR{}; float phZL = 0.f, phZR = 0.f; int phTick = 0; float phC = 0.6f;
    float env = 0.0f, gSmL = 1.0f, gSmR = 1.0f; float bandL[3] = {}, bandR[3] = {};          // tremolo: the playing's level, the optical lag, the band splits
    float toneL = 0.0f, toneR = 0.0f, toneHL = 0.0f, toneHR = 0.0f;                           // the BBD tone of the wet signal
    void init(double s) { sr = s; dL.assign((size_t)(s * 0.06), 0.0f); dR.assign((size_t)(s * 0.06), 0.0f); pos = 0; phase = 0.0f; reset(); }
    void reset() { std::fill(dL.begin(), dL.end(), 0.0f); std::fill(dR.begin(), dR.end(), 0.0f); for (auto& a : phL) a.reset(); for (auto& a : phR) a.reset(); phZL = phZR = 0.0f;
                   env = 0; gSmL = gSmR = 1; for (int k = 0; k < 3; ++k) bandL[k] = bandR[k] = 0; toneL = toneR = toneHL = toneHR = 0; }
    float shapedSC(float s, float c) const {
        if (shape < 0.001f) return s;
        const float y = c * c;
        const float s3 = s * (4.0f * y - 1.0f), s5 = s * (16.0f * y * y - 12.0f * y + 1.0f), s7 = s * (64.0f * y * y * y - 80.0f * y * y + 24.0f * y - 1.0f);
        return (s + shape * (s3 * (1.0f / 3.0f) + s5 * 0.2f + s7 * (1.0f / 7.0f))) * lfoPeak;
    }
    float shaped(float p) const { return shapedSC(std::sin(p), shape < 0.001f ? 0.0f : std::cos(p)); }
    void process(float* buf, size_t n) {
        if (on < 0.5f && !force) return;
        const int mt = std::clamp((int)std::lround(type), 0, 4);
        const float rateRad = 2.0f * (float)AMPDSP_PI * rate / (float)sr;
        if (lfoKey != shape) {
            lfoKey = shape; lfoPeak = 1.0f;
            if (shape > 0.001f) { float pk = 0; for (int k = 0; k < 256; ++k) { lfoPeak = 1.0f; pk = std::max(pk, std::fabs(shaped(6.2831853f * (float)k / 256.0f))); } lfoPeak = pk > 1e-6f ? 1.0f / pk : 1.0f; }
        }
        if (mt == 0) {
            if (tremKey != depth + 7.0f * shape) {
                tremKey = depth + 7.0f * shape; double acc = 0;
                for (int k = 0; k < 128; ++k) { const float g = 1.0f - depth * (0.5f - 0.5f * shaped(6.2831853f * (float)k / 128.0f)); acc += (double)g * g; }
                tremNorm = (float)(1.0 / std::sqrt(acc / 128.0));
            }
            if (depth < 0.001f) return;
            const float wet = std::min(1.0f, mix * 2.0f), dry = 1.0f - wet;                        // MIX: below half the dry returns
            const float off = 3.1415927f * std::clamp(spread, 0.0f, 1.0f);                           // SPREAD: the right side's LFO offset
            const int nb = std::clamp((int)std::lround(voices), 1, 4);                               // VOICES: harmonic bands
            const float st = std::clamp(stages, 2.0f, 12.0f);
            const float chop = st < 6.0f ? (6.0f - st) / 4.0f : 0.0f;                                // fewer stages: a harder chop
            const float lagA = st > 6.0f ? 1.0f - std::exp(-1.0f / ((st - 6.0f) / 6.0f * 0.45f / std::max(0.1f, rate) * (float)sr)) : 1.0f;   // more: an optical cell's lag
            const float envA = 1.0f - std::exp(-1.0f / (0.05f * (float)sr));
            float bandA[3];
            for (int k = 0; k < 3; ++k) { const float hz = nb == 2 ? 700.0f : (k == 0 ? 300.0f : k == 1 ? 1500.0f : 3500.0f); bandA[k] = 1.0f - std::exp(-2.0f * 3.1415927f * hz / (float)sr); }
            const auto gainAt = [&](float ph) {
                float l = 0.5f - 0.5f * shaped(ph);
                if (chop > 0.0f) l = l * (1.0f - chop) + chop * (l > 0.5f ? 1.0f : 0.0f);
                return (1.0f - depth * l) * tremNorm; };
            for (size_t i = 0; i < n; ++i) {
                env += envA * (0.5f * (std::fabs(buf[2 * i]) + std::fabs(buf[2 * i + 1])) - env);
                phase += rateRad * (1.0f + feedback * 6.0f * std::min(1.0f, env * 4.0f));            // FEEDBACK: the playing drives the LFO
                if (phase > 2 * (float)AMPDSP_PI) phase -= 2 * (float)AMPDSP_PI;
                if (nb == 1) {
                    const float gL = gainAt(phase), gR = off > 0.0f ? gainAt(phase + off) : gL;
                    gSmL += lagA * (gL - gSmL); gSmR += lagA * (gR - gSmR);
                    buf[2 * i] *= dry + wet * gSmL; buf[2 * i + 1] *= dry + wet * gSmR;
                } else {   // harmonic: the sound split into bands (one-pole low parts), each band pulsing out of step with the one below it
                    for (int c = 0; c < 2; ++c) {
                        const float x = buf[2 * i + c]; float* bs = c ? bandR : bandL; float rest = x, out = 0.0f;
                        for (int k = 0; k < nb; ++k) {
                            float part;
                            if (k < nb - 1) { bs[k] += bandA[k] * (rest - bs[k]); part = bs[k]; rest -= part; } else part = rest;
                            out += part * (dry + wet * gainAt(phase + (c ? off : 0.0f) + 6.2831853f * (float)k / (float)nb));
                        }
                        buf[2 * i + c] = out;
                    }
                }
            }
            return;
        }
        if (mix < 0.001f) return;
        mixDry = std::cos(mix * 1.5707963f); mixWet = std::sin(mix * 1.5707963f);
        if (mt == 3) {
            const int N = std::clamp((int)std::lround(stages), 2, 12);
            const float span = std::clamp(depth, 0.0f, 1.0f) * 2.0f;                                 // DEPTH: 0.5 = the full classic sweep
            const float offR = 3.1415927f * (float)(std::clamp((int)std::lround(voices), 1, 4) - 1) / 3.0f;   // VOICES: the right side's sweep offset
            for (size_t i = 0; i < n; ++i) {
                phase += rateRad; if (phase > 2*(float)AMPDSP_PI) phase -= 2*(float)AMPDSP_PI;
                if (phTick-- <= 0) {
                    phTick = 15;
                    static const float fHi = 44100.0f / (float)AMPDSP_PI * std::atan((1.0f - 0.30f) / (1.0f + 0.30f)), fLo = 44100.0f / (float)AMPDSP_PI * std::atan((1.0f - 0.90f) / (1.0f + 0.90f));
                    auto coefAt = [&](float fk) { const float w = std::tan((float)AMPDSP_PI * std::min(fk, (float)sr * 0.45f) / (float)sr); return (1.0f - w) / (1.0f + w); };
                    for (int side = 0; side < 2; ++side) {
                        const float lfo = std::clamp(0.5f + 0.5f * span * shaped(phase + (side ? offR : 0.0f)), -0.5f, 1.5f);
                        const float f = fHi * std::exp2(std::log2(fLo / fHi) * lfo);
                        std::array<float, 12>& cs = side ? phCsR : phCs;
                        if (spread < 0.001f) { const float c0 = coefAt(f); for (int k = 0; k < N; ++k) cs[(size_t)k] = c0; if (!side) phC = c0; }
                        else for (int k = 0; k < N; ++k) {
                            const float x = N > 1 ? 2.0f * (float)k / (float)(N - 1) - 1.0f : 0.0f;
                            cs[(size_t)k] = coefAt(f * std::exp2(spread * x * 1.0f)); }
                    }
                }
                float xL = buf[2*i]   + phZL * feedback;
                float xR = buf[2*i+1] + phZR * feedback;
                for (int k = 0; k < N; ++k) { phL[(size_t)k].setCoef(phCs[(size_t)k]); xL = phL[(size_t)k].process(xL);
                                              phR[(size_t)k].setCoef(phCsR[(size_t)k]); xR = phR[(size_t)k].process(xR); }
                phZL = xL; phZR = xR;
                buf[2*i]   = buf[2*i]  *(1.0f-mix) + xL*mix;
                buf[2*i+1] = buf[2*i+1]*(1.0f-mix) + xR*mix;
            }
            return;
        }
        const float maxD   = (float)dL.size() - 2.0f;
        const float baseD  = (mt == 1) ? (float)(sr * 0.020) : (float)(sr * 0.005);
        const float depthS = depth * 0.010f * (float)sr;
        const float sprD   = std::clamp(spread, 0.0f, 1.0f) * 0.006f * (float)sr;                   // SPREAD: the right side later
        const int V = std::clamp((int)std::lround(voices), 1, 4);                                    // VOICES: chorus, flanger and vibrato
        const float vNorm = V > 1 ? 1.0f / std::sqrt((float)V) : 1.0f;
        const float st = std::clamp(stages, 2.0f, 12.0f);                                            // STAGES: the BBD's tone
        const float darkA = st < 6.0f ? 1.0f - std::exp(-2.0f * 3.1415927f * 12000.0f * std::exp2(st - 6.0f) / (float)sr) : 1.0f;
        const float brightG = st > 6.0f ? (st - 6.0f) * 0.12f : 0.0f;
        const float brightA = 1.0f - std::exp(-2.0f * 3.1415927f * 3000.0f / (float)sr);
        const float fb = mt == 2 ? feedback : feedback * (mt == 1 ? 0.6f : 0.5f);                    // FEEDBACK: regeneration
        const float vWet = std::min(1.0f, mix * 2.0f), vDry = 1.0f - vWet;                           // vibrato's MIX
        float vsa[4], vca[4], vsr[4], vcr[4];
        for (int v = 0; v < V; ++v) { const float a = 6.2831853f * (float)v / (float)V, b = a + 3.1415927f / (float)V; vsa[v] = std::sin(a); vca[v] = std::cos(a); vsr[v] = std::sin(b); vcr[v] = std::cos(b); }
        for (size_t i = 0; i < n; ++i) {
            phase += rateRad; if (phase > 2*(float)AMPDSP_PI) phase -= 2*(float)AMPDSP_PI;
            float oL = 0.0f, oR = 0.0f, oL0 = 0.0f, oR0 = 0.0f;
            const float sb = std::sin(phase), cb = (V > 1 || shape >= 0.001f) ? std::cos(phase) : 0.0f;
            for (int v = 0; v < V; ++v) {
                const float lfoL = 0.5f + 0.5f * shapedSC(sb * vca[v] + cb * vsa[v], cb * vca[v] - sb * vsa[v]);
                const float lfoR = V > 1 ? 0.5f + 0.5f * shapedSC(sb * vcr[v] + cb * vsr[v], cb * vcr[v] - sb * vsr[v]) : lfoL;
                const float xL = coreReadFrac(dL, pos, std::clamp(baseD + depthS * lfoL, 1.0f, maxD));
                const float xR = coreReadFrac(dR, pos, std::clamp(baseD + sprD + depthS * lfoR, 1.0f, maxD));
                oL += xL; oR += xR; if (v == 0) { oL0 = xL; oR0 = xR; }
            }
            oL *= vNorm; oR *= vNorm;
            if (darkA < 1.0f) { toneL += darkA * (oL - toneL); toneR += darkA * (oR - toneR); oL = toneL; oR = toneR; }
            if (brightG > 0.0f) { toneHL += brightA * (oL - toneHL); toneHR += brightA * (oR - toneHR); oL += brightG * (oL - toneHL); oR += brightG * (oR - toneHR); }
            dL[(size_t)pos] = ampFlush(buf[2*i]   + fb * oL0);
            dR[(size_t)pos] = ampFlush(buf[2*i+1] + fb * oR0);
            pos = (pos + 1) % (int)dL.size();
            if (mt == 4) { buf[2*i] = buf[2*i] * vDry + oL * vWet; buf[2*i+1] = buf[2*i+1] * vDry + oR * vWet; }
            else { buf[2*i]   = buf[2*i]   * mixDry + oL * mixWet;
                   buf[2*i+1] = buf[2*i+1] * mixDry + oR * mixWet; }
        }
    }
};

// ── DELAY: a gliding read head, 1..4 taps, the repeats through a gentle low-pass ──
struct Delay {
    bool force = false;
    float on = 0, time = 500.0f, feedback = 0.3f, mix = 0.3f, toneHz = 4000.0f, taps = 1.0f;
    float tlaw = 1.0f;   // (2026-12-15) TONE LAW: 1 Every repeat (a fresh pedal: the first repeat is filtered too, as in a tape or bucket-brigade
                         // delay), 0 Feedback (saved presets: only the 2nd repeat on was filtered, so TONE was nearly silent: 0.1 dB at RPT 0.3)
    double sr = 48000; float toneSet = -1.0f;
    std::vector<float> bL, bR; int pL = 0, pR = 0; float smS = -1.0f; Biquad toneL, toneR;
    bool mono = true;   // every sample since the last reset had L == R: the two lines hold the same, so one is worked out
    void init(double s) { sr = s; bL.assign((size_t)(s * 2.0), 0.0f); bR.assign((size_t)(s * 2.0), 0.0f); pL = pR = 0; toneSet = -1.0f; reset(); }
    void reset() { std::fill(bL.begin(), bL.end(), 0.0f); std::fill(bR.begin(), bR.end(), 0.0f); toneL.reset(); toneR.reset(); smS = -1.0f; mono = true; }
    void process(float* buf, size_t n) {
        if (toneSet != toneHz) { const Biquad q = Biquad::lowpass(sr, toneHz, 0.707); coreKeep(toneL, q); coreKeep(toneR, q); toneSet = toneHz; }
        if ((on < 0.5f && !force) || mix < 0.001f) return;
        const float target = std::clamp(time * 0.001f * (float)sr, 1.0f, (float)bL.size() - 2.0f);
        if (smS < 0.0f) smS = target;
        const float glide = 1.0f - std::exp(-1.0f / (0.050f * (float)sr));
        const int T = std::clamp((int)std::lround(taps), 1, 4);
        float tapW[3]; for (int k = 1; k < T; ++k) tapW[k - 1] = std::pow(0.6f, (float)(T - k));
        for (size_t i = 0; i < n; ++i) {
            smS += glide * (target - smS);
            if (mono && buf[2*i] == buf[2*i+1]) {   // a mono sound stays EXACTLY mono: one side worked out, copied (the cabinet treats L == R as mono, bit for bit)
                float dl = coreReadFrac(bL, pL, smS);
                { const float df = toneL.process(dl); bL[(size_t)pL] = ampFlush(buf[2*i] + df * feedback); if (tlaw > 0.5f) dl = df; }
                for (int k = 1; k < T; ++k) { const float dk = smS * (float)k / (float)T; dl += tapW[k - 1] * coreReadFrac(bL, pL, std::max(dk, 1.0f)); }
                bR[(size_t)pR] = bL[(size_t)pL]; toneR = toneL;
                pL = (pL + 1) % (int)bL.size(); pR = pL;
                buf[2*i] += dl * mix; buf[2*i+1] = buf[2*i];
                continue;
            }
            mono = false;
            float dl = coreReadFrac(bL, pL, smS), dr = coreReadFrac(bR, pR, smS);
            { const float fl = toneL.process(dl), fr = toneR.process(dr);
              bL[(size_t)pL] = ampFlush(buf[2*i]   + fl * feedback);
              bR[(size_t)pR] = ampFlush(buf[2*i+1] + fr * feedback);
              if (tlaw > 0.5f) { dl = fl; dr = fr; } }
            for (int k = 1; k < T; ++k) {
                const float dk = smS * (float)k / (float)T, wk = tapW[k - 1];
                dl += wk * coreReadFrac(bL, pL, std::max(dk, 1.0f)); dr += wk * coreReadFrac(bR, pR, std::max(dk, 1.0f)); }
            pL = (pL + 1) % (int)bL.size();
            pR = (pR + 1) % (int)bR.size();
            buf[2*i]   += dl * mix;
            buf[2*i+1] += dr * mix;
        }
    }
};

// ── REVERB: spring (dispersive waveguides), hall and room (FDNs), plate (Dattorro); Freeverb kept for old presets ──
struct Reverb {
    bool force = false;
    float on = 0, type = 0, decay = 2.0f, preDelay = 20.0f, mix = 0.3f, tone = 0.5f;
    float tlaw = 1.0f;   // TONE LAW (2026-12-15): 0 Classic (Hall / Room TONE ran backwards: the corrector's splash), 1 Even (no corrector: a real room, TONE up = brighter; a wider TONE)
    double sr = 48000; float setType = -1.0f, setDecay = -1.0f, setTone = -1.0f, setTlaw = -1.0f;
    CombBank8 combL, combR; int sizesL[8] = {}, sizesR[8] = {};
    std::array<AllpassFV, 4> apL, apR; std::vector<float> preL, preR; int prePosL = 0, prePosR = 0; float rvGain = 0.015f;
    DattorroPlate plate; FdnReverb fdnHall, fdnRoom; SpringRev spring;
    void init(double s) {
        sr = s;
        { static const double hall[8] = { 53, 61, 71, 83, 97, 109, 127, 139 }, room[8] = { 11, 13, 17, 19, 23, 29, 31, 37 }; fdnHall.init(s, hall); fdnRoom.init(s, room); }
        spring.init(s); plate.init(s);
        preL.assign((size_t)(s * 0.2) + 4, 0.0f); preR.assign((size_t)(s * 0.2) + 4, 0.0f);
        static const int cTune[8] = { 1116,1188,1277,1356,1422,1491,1557,1617 };
        static const int aTune[4] = { 556,441,341,225 };
        const int spreadN = 23; const double scl = s / 44100.0;
        for (int i = 0; i < 8; ++i) { sizesL[i] = (int)(cTune[i] * scl); sizesR[i] = (int)((cTune[i] + spreadN) * scl); }
        combL.setSizes(sizesL); combR.setSizes(sizesR);
        for (int i = 0; i < 4; ++i) { apL[i].setSize((int)(aTune[i] * scl)); apL[i].feedback = 0.5f; apR[i].setSize((int)((aTune[i] + spreadN) * scl)); apR[i].feedback = 0.5f; }
        setType = setDecay = setTone = setTlaw = -1.0f;
    }
    void reset() { combL.reset(); combR.reset(); for (auto& a : apL) a.reset(); for (auto& a : apR) a.reset(); std::fill(preL.begin(), preL.end(), 0.0f); std::fill(preR.begin(), preR.end(), 0.0f); }
    void build() {
        const int rtp = std::clamp((int)std::lround(type), 0, 3);
        float rt = decay, damp;
        switch (rtp) {
            case 0: damp = 0.20f; rt *= 0.85f; break;
            case 1: damp = 0.55f; rt *= 1.10f; break;
            case 2: damp = 0.15f; break;
            default:damp = 0.35f; rt *= 0.90f; break;
        }
        damp = std::clamp(damp * (1.5f - tone), 0.0f, 0.95f);
        damp = (float)std::pow((double)damp, 44100.0 / sr);
        plate.set(decay, tone);
        if (tlaw > 0.5f) { const float tf = std::exp2(3.0f * (tone - 0.5f)); fdnHall.set(decay, 0.30f * tf, true); fdnRoom.set(decay, std::min(0.95f, 0.50f * tf), true); }   // alpha 0.11-0.85 (Hall), 0.18-0.95 (Room)
        else { const float tf = std::exp2(2.0f * (tone - 0.5f)); fdnHall.set(decay, 0.30f * tf); fdnRoom.set(decay, 0.50f * tf); }
        combL.setRt60(rt, (float)sr, damp);
        combR.setRt60(rt, (float)sr, damp);
    }
    void process(float* buf, size_t n) {
        if (setType != type || setDecay != decay || setTone != tone || setTlaw != tlaw) { build(); setType = type; setDecay = decay; setTone = tone; setTlaw = tlaw; }
        if ((on < 0.5f && !force) || mix < 0.001f) return;
        const int rtp = std::clamp((int)std::lround(type), 0, 3);
        const int preN = std::clamp((int)(preDelay * 0.001f * sr), 1, (int)preL.size() - 1);
        const int pSz  = (int)preL.size();
        if (rtp == 0) spring.set(decay, tone);
        for (size_t i = 0; i < n; ++i) {
            float inL = buf[2*i], inR = buf[2*i+1];
            preL[(size_t)prePosL] = inL; preR[(size_t)prePosR] = inR;
            float pdL = preL[(size_t)((prePosL - preN + pSz) % pSz)];
            float pdR = preR[(size_t)((prePosR - preN + pSz) % pSz)];
            prePosL = (prePosL + 1) % pSz; prePosR = (prePosR + 1) % pSz;
            if (rtp == 2) { float pl, pr; plate.process(0.5f * (pdL + pdR), pl, pr); buf[2*i] = inL + 2.0f * pl * mix; buf[2*i+1] = inR + 2.0f * pr * mix; continue; }
            if (rtp == 1 || rtp == 3) { float fL, fR; (rtp == 1 ? fdnHall : fdnRoom).process(0.5f * (pdL + pdR), fL, fR); buf[2*i] = inL + fL * mix; buf[2*i+1] = inR + fR * mix; continue; }
            if (rtp == 0) { float sL, sR; spring.process(0.5f * (pdL + pdR), sL, sR); buf[2*i] = inL + sL * mix; buf[2*i+1] = inR + sR * mix; continue; }
            float input = (pdL + pdR) * rvGain;
            float wL = combL.process(input), wR = combR.process(input);
            for (int a = 0; a < 4; ++a) { wL = apL[a].process(wL); wR = apR[a].process(wR); }
            buf[2*i]   = inL + 3.0f * wL * mix;
            buf[2*i+1] = inR + 3.0f * wR * mix;
        }
    }
};

} // namespace pedals
