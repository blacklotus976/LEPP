// AmpPowerT.h -- the physical power amp (AmpPower.h's PowerAmp) written once for any number type, so the SAME code runs as the
// shipped amp (F = float, D = double: bit-identical to the PowerAmp it replaces) and as its exact derivative (F = D = ad::Dual<N>:
// every output sample carries d(sample)/d(each knob)). See AmpPower.h for the physics and the sources; this file only adds the types.
// Rules (Dual.h): branches and table indices look at values only; the stability search for the feedback amount (stableBeta) is a
// design decision on values (its result is a constant to the gradient, except where NFB itself is what limits it).
#pragma once
#include "../AmpDsp.h"
#include "../Dual.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <type_traits>
#include <immintrin.h>

namespace power {

// ---- the number types --------------------------------------------------------------------------------------------------------
template <class T> inline double vd(const T& x) { return (double)ad::val(x); }               // the value, as a double
template <class To, class From> inline To cv(const From& x) {                                // a cast that keeps derivatives
    if constexpr (ad::is_dual_v<To>) { if constexpr (ad::is_dual_v<From>) return x; else return To((double)x); }
    else return (To)ad::val(x);
}
// a complex number over any type (std::complex is only for float/double); used for the AD level computation
template <class T> struct Cx { T r, i; };
template <class T> inline Cx<T> operator+(Cx<T> a, Cx<T> b) { return { a.r + b.r, a.i + b.i }; }
template <class T> inline Cx<T> operator-(Cx<T> a, Cx<T> b) { return { a.r - b.r, a.i - b.i }; }
template <class T> inline Cx<T> operator*(Cx<T> a, Cx<T> b) { return { a.r * b.r - a.i * b.i, a.r * b.i + a.i * b.r }; }
template <class T> inline Cx<T> operator/(Cx<T> a, Cx<T> b) { const T m = b.r * b.r + b.i * b.i; return { (a.r * b.r + a.i * b.i) / m, (a.i * b.r - a.r * b.i) / m }; }
template <class T> inline T cabs(Cx<T> a) { using namespace adm; return sqrt(a.r * a.r + a.i * a.i); }
template <class T> inline Cx<T> cx(const T& r) { return { r, T(0.0) }; }

// RBJ biquad coefficients over any type: for double the shipped Biquad's own functions (identical), for a Dual the same formulas
template <class D> struct BqC { D b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0; };
template <class D> struct BqDesign {
    static BqC<D> from(const Biquad& q) { BqC<D> c; c.b0 = q.b0; c.b1 = q.b1; c.b2 = q.b2; c.a1 = q.a1; c.a2 = q.a2; return c; }
    static BqC<D> norm(D b0, D b1, D b2, D a0, D a1, D a2) { BqC<D> c; c.b0 = b0 / a0; c.b1 = b1 / a0; c.b2 = b2 / a0; c.a1 = a1 / a0; c.a2 = a2 / a0; return c; }
    static BqC<D> lowpass(double fs, D fc, D Q) {
        if constexpr (std::is_same_v<D, double>) return from(Biquad::lowpass(fs, fc, Q));
        else { using namespace adm; const D w0 = 2.0 * AMPDSP_PI * fc / fs, cw = cos(w0), sw = sin(w0), alpha = sw / (2.0 * max(Q, D(0.01)));
               return norm((1.0 - cw) / 2.0, 1.0 - cw, (1.0 - cw) / 2.0, 1.0 + alpha, -2.0 * cw, 1.0 - alpha); }
    }
    static BqC<D> peaking(double fs, D fc, D gainDb, D Q) {
        if constexpr (std::is_same_v<D, double>) return from(Biquad::peaking(fs, fc, gainDb, Q));
        else { using namespace adm; const D A = pow(10.0, gainDb / 40.0), w0 = 2.0 * AMPDSP_PI * fc / fs, cw = cos(w0), sw = sin(w0), alpha = sw / (2.0 * max(Q, D(0.01)));
               return norm(1.0 + alpha * A, -2.0 * cw, 1.0 - alpha * A, 1.0 + alpha / A, -2.0 * cw, 1.0 - alpha / A); }
    }
    static BqC<D> highShelf(double fs, D fc, D gainDb, double S = 1.0) {
        if constexpr (std::is_same_v<D, double>) return from(Biquad::highShelf(fs, fc, gainDb, S));
        else { using namespace adm; const D A = pow(10.0, gainDb / 40.0), w0 = 2.0 * AMPDSP_PI * fc / fs, cw = cos(w0), sw = sin(w0);
               const D alpha = sw / 2.0 * sqrt((A + 1.0 / A) * (1.0 / S - 1.0) + 2.0), sA = sqrt(A);
               return norm(A * ((A + 1.0) + (A - 1.0) * cw + 2.0 * sA * alpha), -2.0 * A * ((A - 1.0) + (A + 1.0) * cw), A * ((A + 1.0) + (A - 1.0) * cw - 2.0 * sA * alpha),
                           (A + 1.0) - (A - 1.0) * cw + 2.0 * sA * alpha, 2.0 * ((A - 1.0) - (A + 1.0) * cw), (A + 1.0) - (A - 1.0) * cw - 2.0 * sA * alpha); }
    }
};

// float filters for the per-sample loop
template <class F> struct OnePoleT {
    F a = 1.0f, z = 0.0f;
    template <class H> void lp(double fs, const H& hz) { using namespace adm; a = cv<F>(1.0 - exp(-2.0 * 3.14159265358979 * hz / fs)); }
    inline F process(F x) { z += a * (x - z); return z; } void reset() { z = 0.0f; }
    std::complex<double> h(std::complex<double> zi) const { return vd(a) / (1.0 - (1.0 - vd(a)) * zi); }          // values only
    template <class D> Cx<D> hx(Cx<D> zi) const { const D A = cv<D>(a); return cx(A) / (cx(D(1.0)) - cx(D(1.0) - A) * zi); }   // with derivatives
};
template <class F> struct BqFT {
    F b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f, z1 = 0.0f, z2 = 0.0f;
    template <class D> void set(const BqC<D>& q) { b0 = cv<F>(q.b0); b1 = cv<F>(q.b1); b2 = cv<F>(q.b2); a1 = cv<F>(q.a1); a2 = cv<F>(q.a2); }
    inline F process(F x) { const F y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    void reset() { z1 = z2 = 0.0f; }
    std::complex<double> h(std::complex<double> zi) const { return (vd(b0) + vd(b1) * zi + vd(b2) * zi * zi) / (1.0 + vd(a1) * zi + vd(a2) * zi * zi); }
    template <class D> Cx<D> hx(Cx<D> zi) const { const Cx<D> z2_ = zi * zi;
        return (cx(cv<D>(b0)) + cx(cv<D>(b1)) * zi + cx(cv<D>(b2)) * z2_) / (cx(D(1.0)) + cx(cv<D>(a1)) * zi + cx(cv<D>(a2)) * z2_); }
};

template <class F, class D> struct ParamsT {
    double fs = 96000.0;
    // tube, cathode, classA and rectifier are CONTINUOUS (their whole numbers are the old switches, bit-identical): a fractional tube type
    // blends the two tube laws, cathode 0..1 is how much of the cathode resistor is unbypassed-in-effect (the bias shift), classA 0..1 moves
    // the idle point, rectifier 0..1 the rectifier's series resistance and its slower recovery. triode 0..1: pentode -> triode wiring
    // (screen tied to plate: less gain, a softer knee, less power). variac: the mains voltage, x the nominal (every rail follows it).
    float tube = 0; float cathode = 0; F bias = 0.5f; float classA = 0; F sag = 0.25f; F bplusMs = 15.0f; float rectifier = 0;
    F triode = 0.0f; F variac = 1.0f;
    float se = 0.0f;   // (2026-12-16) SINGLE END 0..1: push-pull -> one tube alone (Champ, AC4, GA-5): its own curve unmatched, so even harmonics and lopsided clipping. 0: untouched
    float smallTri = 0.0f;   // (2026-12-16) SMALL TRIODE 0..1: the power tubes morph into a small dual triode (12AU7 / 12BH7 push-pull, as in 1-5 W amps): low gain, a 3/2-law soft knee, little current. 0: untouched
    float v2 = 0.0f;   // (2026-12-14) VOICE V2: a fresh amp's stronger SAG and NFB (0: every saved preset as it was made)
    float hardScale = 1.0f;   // PWR HARD: x the tube law's knee sharpness (how abruptly the current meets its ceiling)
    F biasX = 0.3f; F ripple = 0.0f; float mainsHz = 60.0f; F piBalance = 0.2f; F xfmrDrive = 0.3f; F xfmrLowHz = 28.0f, xfmrHighHz = 16000.0f;
    F xfmrHyst = 0.0f;   // (2026-12-15) XFMR HYST: the core's memory (0: none, as before). The flux the core saturates on lags the drive by a play
                         // (backlash) of this width, in units of the saturation flux: the onset comes later going up, the release later coming down.
    D xfmrQ = 0.6; D piHz = 16000.0; D presHz = 3200.0; F nfb = 0.5f; F presence = 5.0f, depth = 5.0f; bool load = true;
    F spkFs = 95.0f, spkQ = 1.3f, spkPeak = 5.0f; F spkLeHz = 1200.0f, spkTop = 3.0f; F zo = 6.0f;
};

struct TubeLawT { float k, e, isat, hard; };
inline TubeLawT tubeLawT(int t) {
    static const TubeLawT L[5] = { { 4.0f, 1.5f, 1.00f, 2.0f }, { 5.6f, 1.3f, 0.82f, 3.5f }, { 3.6f, 1.3f, 1.30f, 4.5f }, { 3.0f, 1.7f, 0.66f, 1.4f }, { 4.8f, 1.45f, 0.58f, 2.6f } };
    return L[std::clamp(t, 0, 4)];
}
// a fractional tube type: the laws on either side blended (a whole number is that tube exactly)
inline TubeLawT tubeLawT(float t) {
    t = std::clamp(t, 0.0f, 4.0f); const int i = std::min((int)t, 3); const float f = t - (float)i;
    if (f <= 0.0f) return tubeLawT(i); if (f >= 1.0f) return tubeLawT(i + 1);
    const TubeLawT a = tubeLawT(i), b = tubeLawT(i + 1);
    return { a.k + f * (b.k - a.k), a.e + f * (b.e - a.e), a.isat + f * (b.isat - a.isat), a.hard + f * (b.hard - a.hard) };
}

template <class F, class D>
class PowerAmpT {
public:
    using Params = ParamsT<F, D>;
    void design(const Params& p) {
        using namespace adm;
        P = p; const double fs = p.fs;
        TubeLawT L = tubeLawT(p.tube);
        if (p.smallTri > 0.0f) {   // SMALL TRIODE: a straight blend of the law toward the small triode's, defined at every value (0: the code above, untouched)
            const float s = std::clamp(p.smallTri, 0.0f, 1.0f); const TubeLawT T = { 2.6f, 1.5f, 0.35f, 1.2f };
            L = { L.k + s * (T.k - L.k), L.e + s * (T.e - L.e), L.isat + s * (T.isat - L.isat), L.hard + s * (T.hard - L.hard) };
        }
        const float ca_ = std::clamp(p.classA, 0.0f, 1.0f);
        {   // TRIODE: the screen strapped to the plate: lower transconductance and a rounder knee, less current (power) at the top
            const float tr = std::clamp((float)ad::val(p.triode), 0.0f, 1.0f);
            if (tr > 0.0f) { L.k *= 1.0f - 0.35f * tr; L.hard *= 1.0f - 0.45f * tr; L.isat *= 1.0f - 0.3f * tr; }
        }
        if (ca_ <= 0.0f) g0 = F(-0.32f + 0.42f * clamp(p.bias, F(0.0f), F(1.0f)));
        else if (ca_ >= 1.0f) g0 = F(0.65f);
        else g0 = F(ca_ * 0.65f + (1.0f - ca_) * (-0.32f + 0.42f * clamp(p.bias, F(0.0f), F(1.0f))));
        isat = L.isat * (ca_ >= 1.0f ? 0.85f : 1.0f - 0.15f * ca_); hard = L.hard * std::clamp(p.hardScale, 0.25f, 4.0f); classAmk = p.v2 > 0.5f ? 1.0f + 2.3f * ca_ : ca_ >= 1.0f ? 1.6f : 1.0f + 0.6f * ca_;   // v2: CLASS A at the level of AB (it was 6.5 dB quieter)
        for (int i = 0; i < kK; ++i) { const double xx = kKmax * i / (kK - 1); knee[(size_t)i] = (float)(xx / std::pow(1.0 + std::pow(xx, (double)hard), 1.0 / hard)); }
        for (int i = 0; i < kN; ++i) {
            const D g = cv<D>(gLo + (gHi - gLo) * i / (kN - 1)), u = (double)L.k * (g + cv<D>(g0));
            const D sp = u > 30 ? u : log1p(exp(u));
            tab[(size_t)i] = cv<F>(pow(sp / (double)L.k, (double)L.e));
        }
        iIdle = lawRaw(F(0.0f));
        const float h = 1e-3f; const F s0 = (lawRaw(F(h)) - lawRaw(F(-h))) / (2 * h);
        norm = 1.0f / max(F(1e-4f), 2.0f * s0);
        const float rc_ = std::clamp(p.rectifier, 0.0f, 1.0f);
        // (2026-12-07) the supply's source resistance: SAG 1 with a tube rectifier now drops B+ ~20 % at full power (-1.5 to -2 dB of headroom,
        // a GZ34/5U4 supply); before, SAG 1 gave 0.34 dB: barely heard
        // v2 (2026-12-15, measured with a picked chord at MASTER 8): SAG 1 squeezes a hard chord ~3 dB, but the B+ falls 2.5x slower, so
        // the first ~10 ms of the attack gets through untouched (-0.4 dB) and the squeeze builds over 10-40 ms; it recovers in ~60-100 ms
        // after a burst; soft clean notes lose ~0.1 dB. (v2 was 2.6 at the same speed: -6.5 dB in 20-60 ms, -3.5 dB already at the attack.)
        rs = 0.2f + (p.v2 > 0.5f ? 1.6f : 1.4f) * clamp(p.sag, F(0.0f), F(1.0f)) + (rc_ >= 1.0f ? 0.9f : 0.9f * rc_);
        const D tb = max(D(1.0), cv<D>(p.bplusMs)) * (rc_ >= 1.0f ? 2.5 : 1.0 + 1.5 * (double)rc_) * 1e-3 * (p.v2 > 0.5f ? 2.5 : 1.0);
        kb = cv<F>(1.0 - exp(-1.0 / (fs * tb)));
        ks = cv<F>(1.0 - exp(-1.0 / (fs * (0.6 * tb + 0.004))));
        kb4 = cv<F>(1.0 - exp(-4.0 / (fs * tb))); ks4 = cv<F>(1.0 - exp(-4.0 / (fs * (0.6 * tb + 0.004))));
        ripW = (float)(kPi * p.mainsHz / fs);
        {   // BIAS X: how fast grid current charges the coupling caps. v2 (2026-12-15): along the knob by ratios, (50^x - 1)/49, so every step is heard
            // (linear, the first fifth of the travel did most of it: steps of 1.9, 0.5, 0.3, 0.2, 0.1 dB); x 0.54 = the linear 0.15
            F bx = clamp(p.biasX, F(0.0f), F(1.0f));
            if (p.v2 > 0.5f) bx = (exp(bx * 3.91202301f) - 1.0f) * (1.0f / 49.0f);
            kc = cv<F>(cv<D>(bx) * (1.0 - std::exp(-1.0 / (fs * 0.0006)))); }
        kd = (float)(1.0 - std::exp(-1.0 / (fs * 0.045)));
        { const float c_ = std::clamp(p.cathode, 0.0f, 1.0f);   // cathode bias: its full rate, its depth by how much (0: fixed bias)
          kcat4 = c_ > 0.0f ? (float)(1.0 - std::exp(-4.0 / (fs * 0.025))) : 0.0f; catAmt = (p.v2 > 0.5f ? 2.2f : 0.9f) * (c_ >= 1.0f ? 1.0f : c_); }
        // v2 (2026-12-15): a cathode-biased amp's shift is 10-25 % of the grid swing (5-10 V of the cathode against a +-40 V drive); 0.9 x the
        // draw moved it ~0.27 of a swing of +-2.6 here: AB CATHODE sounded as AB FIXED (0.1 dB apart at MASTER 10). 2.2: the squash and the
        // colder, grainier hand-over when it is pushed.
        vnom = cv<F>(clamp(p.variac, F(0.5f), F(1.3f)));   // VARIAC: the supply's own voltage (1 = nominal)
        pim = 0.3f * clamp(p.piBalance, F(0.0f), F(1.0f));
        fluxW = (float)(2.0 * kPi * 50.0 / fs);
        fluxLeak = (float)(2.0 * kPi * 5.0 / fs);
        fsat = p.xfmrDrive > 0.005f ? F(0.25f / clamp(p.xfmrDrive, F(0.005f), F(1.0f))) : F(1e9f);
        fsatInv = 1.0f / fsat;
        xLow.lp(fs, clamp(cv<D>(p.xfmrLowHz), D(8.0), D(120.0)));
        xHighLoop.lp(fs, min(1.4 * cv<D>(p.xfmrHighHz), D(0.3 * fs)));
        xHigh.set(BqDesign<D>::lowpass(fs, min(cv<D>(p.xfmrHighHz), D(0.42 * fs)), clamp(p.xfmrQ, D(0.3), D(3.0))));
        loadOn = p.load;
        if (loadOn) {
            const D zo = cv<D>(p.zo);
            const auto r = [&](const D& z) { return z * (zo + 1.0) / (zo + z); };
            const D gp = 20.0 * log10(r(cv<D>(p.spkPeak))), gt = 20.0 * log10(r(cv<D>(p.spkTop)));
            zRes.set(BqDesign<D>::peaking(fs, cv<D>(p.spkFs), gp, cv<D>(p.spkQ)));
            zTop.set(BqDesign<D>::highShelf(fs, cv<D>(p.spkLeHz) * 2.0, gt, 0.7));
        }
        beta = (p.v2 > 0.5f ? 4.0f : 2.4f) * clamp(p.nfb, F(0.0f), F(1.0f)) * (fs < 80000.0 ? 0.6f : 1.0f);   // v2: NFB over a real amp's range (none: loose and bright; full: tight)
        presAmt = clamp(p.presence / 10.0f, F(0.0f), F(1.0f)); depAmt = clamp(p.depth / 10.0f, F(0.0f), F(1.0f));
        fbHi.lp(fs, clamp(p.presHz, D(300.0), D(0.3 * fs)));
        fbLo.lp(fs, max(D(60.0), 1.2 * cv<D>(p.spkFs)));
        fbGuard.lp(fs, std::min(40000.0, 0.35 * fs));
        piIn.set(BqDesign<D>::lowpass(fs, min(p.piHz, D(0.4 * fs)), D(0.6)));
        // v2 (2026-12-15): NFB over the loop's own stable range. The ask (4 x NFB) passed the stability cap on a clean amp at NFB ~0.6, so the
        // last 40 % of the knob did nothing (knob_audit v2: FLAT). Now NFB scales the largest stable amount: every step of the knob is heard,
        // and an amp whose cap is above the ask (hi-gain) gets exactly what it had. v1 (every saved preset) is untouched.
        if (p.v2 > 0.5f) beta = F((double)stableBetaV(4.0f * (fs < 80000.0 ? 0.6f : 1.0f))) * clamp(p.nfb, F(0.0f), F(1.0f));
        beta = stableBeta(beta);
        if constexpr (std::is_same_v<D, double>) {   // the shipped amp: exactly AmpPower.h's level
            const std::complex<double> zi = std::polar(1.0, -2.0 * kPi * 1000.0 / fs);
            std::complex<double> A = (1.0 - xLow.h(zi)) * xHighLoop.h(zi); if (loadOn) A *= zRes.h(zi) * zTop.h(zi);
            const std::complex<double> G = fbGuard.h(zi) * (1.0 - vd(presAmt) * (1.0 - fbHi.h(zi)) - vd(depAmt) * fbLo.h(zi));
            inGain = (1.0f + beta) * 1.7f;
            const double hh = (double)inGain * std::abs(A / (1.0 + (double)beta * zi * G * A)) * std::abs(xHigh.h(zi));
            outGain = (float)((1.0 / 0.7) / std::max(1e-3, hh)) * classAmk;
        } else {                                     // the same with derivatives
            const double w = -2.0 * kPi * 1000.0 / fs; const Cx<D> zi{ D(std::cos(w)), D(std::sin(w)) }, one = cx(D(1.0));
            Cx<D> A = (one - xLow.hx(zi)) * xHighLoop.hx(zi); if (loadOn) A = A * (zRes.hx(zi) * zTop.hx(zi));
            const Cx<D> G = fbGuard.hx(zi) * (one - cx(cv<D>(presAmt)) * (one - fbHi.hx(zi)) - cx(cv<D>(depAmt)) * fbLo.hx(zi));
            inGain = (1.0f + beta) * 1.7f;
            const D hh = cv<D>(inGain) * cabs(A / (one + cx(cv<D>(beta)) * zi * G * A)) * cabs(xHigh.hx(zi));
            outGain = cv<F>((1.0 / 0.7) / max(D(1e-3), hh)) * classAmk;
        }
        lim = isat * vs; limInv = 1.0f / lim; plate = norm * (0.4f + 0.6f * vbr);
    }
    void reset() {
        supplyN = 0; drawAcc = 0.0f; vbr = vnom; lim = isat * vnom; limInv = 1.0f / lim; plate = norm * (0.4f + 0.6f * vnom);
        vb = vs = vnom; ca = cb = 0.0f; cat = 0.0f; flux = 0.0f; hyst = 0.0f; fb = 0.0f; uPrev = 0.0f; rip = 0.0;
        xLow.reset(); xHighLoop.reset(); fbHi.reset(); fbLo.reset(); fbGuard.reset(); xHigh.reset(); zRes.reset(); zTop.reset(); piIn.reset();
    }
    inline F process(F x) { return xHigh.process(loop(piIn.process(x))) * outGain; }
    void processBlock(F* __restrict x, int n) {
        for (int i = 0; i < n; ++i) x[i] = piIn.process(x[i]);
        for (int i = 0; i < n; ++i) x[i] = loop(x[i]);
        for (int i = 0; i < n; ++i) x[i] = xHigh.process(x[i]) * outGain;
    }
#if defined(_MSC_VER)
    __forceinline
#else
    inline __attribute__((always_inline))
#endif
    F loop(F x) {
        using namespace adm;
        F f = fbGuard.process(fb);
        const F lo = fbLo.process(f), hi = f - fbHi.process(f);
        f -= presAmt * hi + depAmt * lo;
        inPk = std::max(inPk * 0.99999f, (float)std::fabs(ad::val(x)));
        const F u = x * inGain - beta * f;
        const F t = 2.6f * fastTanhF(u * (1.0f / 2.6f));
        const F pa = t * (1.0f + pim) + pim * 0.25f * t * t, pb = -t * (1.0f - pim) + pim * 0.25f * t * t;
        F ga = pa - ca - cat, gb = pb - cb - cat;
        if (ga > 1.0f) ca += kc * (ga - 1.0f); if (gb > 1.0f) cb += kc * (gb - 1.0f);
        ca -= kd * ca; cb -= kd * cb; ga = pa - ca - cat; gb = pb - cb - cat;
        F ia = lawRaw(ga), ib = lawRaw(gb);
        ia = lim * kneeAt(ia * limInv); ib = lim * kneeAt(ib * limInv);
        drawAcc += ia + ib;
        if (++supplyN == 4) {
            supplyN = 0;
            const F draw = (drawAcc * 0.25f - 2.0f * iIdle) / (2.0f * isat); drawAcc = 0.0f;
            if (kcat4 > 0.0f) cat += kcat4 * (max(F(0.0f), draw) * catAmt - cat);
            vb += kb4 * ((vnom - rs * max(F(0.0f), draw)) - vb); vb = clamp(vb, F(0.25f) * vnom, vnom);
            vbr = vb;
            if (P.ripple > 0.0f) { rip += 4.0 * ripW; if (rip > kPi) rip -= kPi; vbr -= P.ripple * 0.9f * max(F(0.0f), draw + 0.15f) * ((float)std::fabs(std::sin(rip)) - 0.6366f); }
            vs += ks4 * (vbr - vs);
            lim = isat * vs; limInv = 1.0f / lim; plate = norm * (0.4f + 0.6f * vbr);
        }
        F v = P.se > 0.0f ? ((ia - ib) * (1.0f - P.se) + 2.0f * (ia - iIdle) * P.se) * plate : (ia - ib) * plate;   // SINGLE END: tube a alone, its idle current taken out (the same small-signal gain)
        flux += fluxW * v - fluxLeak * flux;
        if (fsat < 1e8f) {
            if (P.xfmrHyst > 0.0f) { const F w = P.xfmrHyst * 0.5f * fsat; hyst = clamp(hyst, flux - w, flux + w);   // the play operator
                                     const F q = hyst * fsatInv, q2 = q * q; v *= rsqrtT(1.0f + q2 * q2); }
            else { const F q = flux * fsatInv, q2 = q * q; v *= rsqrtT(1.0f + q2 * q2); }   // at 0 the old line itself (bit-identical under /fp:fast)
        }
        v = xHighLoop.process(v - xLow.process(v));
        if (loadOn) v = zTop.process(zRes.process(v));
        fb = v;
        return v;
    }
    float stableBeta(float want) const { return stableBetaV(want); }
    // as Dual: the shipped search returns a multiple of 0.05 (the largest stable one not over NFB's ask), so the feedback amount is a
    // staircase in NFB: its true derivative is 0. Kept exact (a fit moves NFB by the selector-style sweep, not by its gradient).
    template <class B = F, class = std::enable_if_t<ad::is_dual_v<B>>> F stableBeta(const F& want) const { const float ok = stableBetaV((float)want.v); return ok >= (float)want.v ? want : F((double)ok); }
    float stableBetaV(float want) const {
        if (want <= 0.0f) return 0.0f;
        constexpr int K = 160; std::array<std::complex<double>, K> L0;
        for (int k = 0; k < K; ++k) {
            const double hz = 4.0 * std::pow(0.45 * P.fs / 4.0, (double)k / (K - 1)), w = 2.0 * kPi * hz / P.fs;
            const std::complex<double> zi = std::polar(1.0, -w);
            std::complex<double> a = (1.0 - xLow.h(zi)) * xHighLoop.h(zi);
            if (loadOn) a *= zRes.h(zi) * zTop.h(zi);
            const std::complex<double> g = fbGuard.h(zi) * (1.0 - vd(presAmt) * (1.0 - fbHi.h(zi)) - vd(depAmt) * fbLo.h(zi));
            L0[(size_t)k] = zi * g * a;
        }
        // the largest stable amount, to 1e-4 (bisection): the ask passes unchanged below it, so NFB is smooth (it was rounded down to
        // a multiple of 0.05: a staircase of 0.05 steps in the feedback)
        const auto margin = [&](double b) { double m = 1e9; for (const auto& l : L0) m = std::min(m, std::abs(1.0 + b * l)); return m; };
        if (margin((double)want) >= 0.4) return want;
        double lo = 0.0, hi = (double)want;
        for (int it = 0; it < 24 && hi - lo > 1e-5; ++it) { const double m = 0.5 * (lo + hi); (margin(m) >= 0.4 ? lo : hi) = m; }
        return (float)lo;
    }
    float loopBeta() const { return (float)ad::val(beta); }
    F gainOut() const { return outGain; }   // (tests)
    float inPeak() const { return inPk; } float inPk = 0.0f;
    float supply() const { return (float)ad::val(vb); }
    float excursion() const { return (float)ad::val(0.5f * (ca + cb)); }

private:
    static constexpr int kN = 4096; static constexpr float gLo = -6.0f, gHi = 6.0f;
    static constexpr int kK = 2048; static constexpr float kKmax = 16.0f; std::array<float, kK> knee{};
    inline F kneeAt(F x) const {
        using namespace adm;
        const F p = min(x, F(kKmax)) * ((kK - 1) / kKmax); const int i = std::min((int)ad::val(p), kK - 2); const F fr = p - (float)i;
        return knee[(size_t)i] + fr * (knee[(size_t)i + 1] - knee[(size_t)i]); }
    static inline F rsqrtT(F x) {
        if constexpr (std::is_same_v<F, float>) { const float y = _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(x))); return y * (1.5f - 0.5f * x * y * y); }
        else { using namespace adm; return 1.0 / sqrt(x); }
    }
    std::array<F, kN> tab{};
    inline F lawRaw(F g) const {
        using namespace adm;
        const F p = (clamp(g, F(gLo), F(gHi)) - gLo) * ((kN - 1) / (gHi - gLo)); const int i = std::min((int)ad::val(p), kN - 2); const F fr = p - (float)i;
        return tab[(size_t)i] + fr * (tab[(size_t)i + 1] - tab[(size_t)i]);
    }
    static inline F fastTanhF(F x) { using namespace adm; x = clamp(x, F(-4.97f), F(4.97f)); const F x2 = x * x; return x * (27.0f + x2) / (27.0f + 9.0f * x2); }
    static constexpr double kPi = 3.14159265358979323846;
    Params P; float hard = 2.0f; F g0 = 0.0f, isat = 1.0f, iIdle = 0.0f, norm = 1.0f, rs = 0.3f, kb = 0.01f, ks = 0.01f, kc = 0.0f, kd = 0.0f, pim = 0.0f; float fluxW = 0, fluxLeak = 0; F fsat = 1e9f, fsatInv = 1e-9f;
    float classAmk = 1.0f;
    F inGain = 1.0f, beta = 0.0f, presAmt = 0.5f, depAmt = 0.5f, outGain = 1.0f; float ripW = 0; bool loadOn = true;
    F vnom = 1.0f, vb = 1.0f, vs = 1.0f, ca = 0.0f, cb = 0.0f, cat = 0.0f, kcat4 = 0.0f, catAmt = 0.0f, flux = 0.0f, hyst = 0.0f, fb = 0.0f, uPrev = 0.0f; double rip = 0;
    F kb4 = 0.01f, ks4 = 0.01f, drawAcc = 0.0f, vbr = 1.0f, lim = 1.0f, limInv = 1.0f, plate = 1.0f; int supplyN = 0;
    OnePoleT<F> xLow, xHighLoop, fbHi, fbLo, fbGuard; BqFT<F> xHigh, zRes, zTop, piIn;
};

} // namespace power
