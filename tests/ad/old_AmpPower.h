// AmpPower.h -- the physical power amp: what a real push-pull tube output stage does that a clipping curve cannot.
//
//   phase inverter (long-tail pair, slightly unbalanced) -> two coupling caps into the power grids (grid conduction charges them:
//   BIAS EXCURSION, the crossover gap that opens after a hard hit) -> two power tubes (a measured-shape plate-current law per tube
//   type, limited by the SCREEN voltage) -> the output transformer (core saturation below ~100 Hz, the primary inductance's
//   low cut, the leakage inductance's top cut) -> the SPEAKER LOAD (the voice coil's impedance: its resonance bump and inductive
//   rise; a pentode stage is a current source, so the voltage follows the impedance) -> NEGATIVE FEEDBACK from the speaker back
//   to the phase inverter, through the PRESENCE and DEPTH (resonance) networks, which take highs / lows out of the feedback.
//   The POWER SUPPLY: a rectifier (silicon or tube: series resistance), a filter cap (B+ TIME), the screen node behind a choke,
//   and its ripple (load current x 120 Hz).
//
// Sources (see LEPP/reports/Amp and cabinet modelling papers.md): Macak & Schimmel DAFx-11 (push-pull + transformer + load);
// Cohen & Helie DAFx-10 (pentode laws); Paiva, Pakarinen et al. EURASIP 2011 (transformer: distortion only below ~100 Hz);
// Aiken (presence/resonance = taking bands out of the NFB); Fractal forum (amp as transconductance; Supply Sag vs B+ Time
// Constant vs Bias Excursion); Line 6 (Bias X, Ripple, Hum).
// All voltages and currents are normalised (1 = the stage's nominal swing); every state is a one-pole, every filter a biquad.
#pragma once
#include "../../LEPPDLL/src/SoundEffects/AmpDsp.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>
#include <immintrin.h>

namespace power_old {

// float filters for the per-sample loop (the amp's Biquad keeps double state: right for a tone stack, more than this loop needs)
struct OnePole { float a = 1.0f, z = 0.0f; void lp(double fs, double hz) { a = (float)(1.0 - std::exp(-2.0 * 3.14159265358979 * hz / fs)); } inline float process(float x) { z += a * (x - z); return z; } void reset() { z = 0; }
    std::complex<double> h(std::complex<double> zi) const { return (double)a / (1.0 - (1.0 - (double)a) * zi); } };
struct BqF {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void set(const Biquad& q) { b0 = (float)q.b0; b1 = (float)q.b1; b2 = (float)q.b2; a1 = (float)q.a1; a2 = (float)q.a2; }
    inline float process(float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    void reset() { z1 = z2 = 0; }
    std::complex<double> h(std::complex<double> zi) const { return ((double)b0 + (double)b1 * zi + (double)b2 * zi * zi) / (1.0 + (double)a1 * zi + (double)a2 * zi * zi); }
};

struct Params {
    double fs = 96000.0;
    int tube = 0;                 // 0 6L6, 1 EL34, 2 KT88, 3 6V6, 4 EL84
    bool cathode = false;         // cathode bias: the bias follows the mean current (the shift and squish of an AC30 or a small combo)
    float bias = 0.5f;            // 0 cold .. 1 hot
    bool classA = false;
    float sag = 0.25f;            // supply resistance (0 stiff .. 1 spongy)
    float bplusMs = 15.0f;        // B+ TIME: the filter cap's time constant (ms)
    int rectifier = 0;            // 0 silicon, 1 tube (more resistance, slower)
    float biasX = 0.3f;           // BIAS EXCURSION: how hard grid conduction charges the power-tube coupling caps
    float ripple = 0.0f;          // RIPPLE: the supply's 2x-mains ripple under load
    float mainsHz = 60.0f;
    float piBalance = 0.2f;       // PI MISMATCH: 0 perfect .. 1 a badly matched long-tail pair (even harmonics)
    float xfmrDrive = 0.3f;       // XFMR DRIVE: core saturation (0 an ideal core)
    float xfmrLowHz = 28.0f, xfmrHighHz = 16000.0f;
    double xfmrQ = 0.6;           // XFMR Q: the leakage corner's resonance (0.6 smooth; ~1-2 rings like a real transformer: sharp clipped edges)
    double piHz = 16000.0;        // PI Hz: the phase inverter's input corner (grid stopper x Miller)
    double presHz = 3200.0;       // PRES Hz: the presence network's corner (the highs it takes out of the feedback)
    float nfb = 0.5f;             // NFB 0..1
    float presence = 5.0f, depth = 5.0f;   // 0..10
    bool load = true;             // the speaker's impedance loads the amp
    float spkFs = 95.0f, spkQ = 1.3f, spkPeak = 5.0f;   // impedance peak at the cone resonance (x Re); Q 1.3: the thump without a ring that blurs a palm-muted chug
    float spkLeHz = 1200.0f, spkTop = 3.0f;              // where the voice coil's inductance takes over; the impedance at 5 kHz (x Re)
    float zo = 6.0f;              // the stage's own output impedance without feedback (x Re): a pentode is high
};

struct TubeLaw { float k, e, isat, hard; };   // hard: how sharply the current meets its ceiling (the knee of the plate curves)
inline TubeLaw tubeLaw(int t) {
    static const TubeLaw L[5] = { { 4.0f, 1.5f, 1.00f, 2.0f },    // 6L6: round, big clean headroom
                                  { 5.6f, 1.3f, 0.82f, 3.5f },    // EL34: sharper knee, earlier, grindier breakup (the mid-forward British crunch)
                                  { 3.6f, 1.3f, 1.30f, 4.5f },    // KT88: stiff and the most headroom, then a hard edge
                                  { 3.0f, 1.7f, 0.66f, 1.4f },    // 6V6: soft, compressed, the least headroom
                                  { 4.8f, 1.45f, 0.58f, 2.6f } }; // EL84: small, early, chimey grit (the British class A combos)
    return L[std::clamp(t, 0, 4)];
}

class PowerAmp {
public:
    void design(const Params& p) {
        P = p; const double fs = p.fs;
        const TubeLaw L = tubeLaw(p.tube);
        // the idle point: cold bias sits near cutoff (crossover), hot well into conduction; class A idles at half the current
        g0 = p.classA ? 0.65f : -0.32f + 0.42f * std::clamp(p.bias, 0.0f, 1.0f);
        isat = L.isat * (p.classA ? 0.85f : 1.0f); hard = L.hard; classAmk = p.classA ? 1.6f : 1.0f;   // class A: a lower ceiling (it idles at half the swing), its level made up so the switch is a SOUND, not a 13 dB drop
        // the knee where the current meets the screen's ceiling, x / (1 + x^h)^(1/h) of x = I / ceiling: tabulated (it was two pow() a sample)
        for (int i = 0; i < kK; ++i) { const double xx = kKmax * i / (kK - 1); knee[(size_t)i] = (float)(xx / std::pow(1.0 + std::pow(xx, (double)hard), 1.0 / hard)); }
        for (int i = 0; i < kN; ++i) {   // the plate current law I(g): a softplus to the power e (Koren / Cohen-Helie shape)
            const double g = gLo + (gHi - gLo) * i / (kN - 1), u = L.k * (g + g0);
            const double sp = u > 30 ? u : std::log1p(std::exp(u));
            tab[(size_t)i] = (float)std::pow(sp / L.k, (double)L.e);
        }
        iIdle = lawRaw(0.0f);
        const float h = 1e-3f, s0 = (lawRaw(h) - lawRaw(-h)) / (2 * h);   // the small-signal slope at idle
        norm = 1.0f / std::max(1e-4f, 2.0f * s0);                           // push-pull: two slopes add
        // the supply
        rs = 0.2f + 2.0f * std::clamp(p.sag, 0.0f, 1.0f) + (p.rectifier ? 0.9f : 0.0f);   // a tube rectifier: ~100 ohm more in series, the sag of a Fender / Vox
        const double tb = std::max(1.0, (double)p.bplusMs) * (p.rectifier ? 2.5 : 1.0) * 1e-3;
        kb = (float)(1.0 - std::exp(-1.0 / (fs * tb)));
        ks = (float)(1.0 - std::exp(-1.0 / (fs * (0.6 * tb + 0.004))));
        kb4 = (float)(1.0 - std::exp(-4.0 / (fs * tb))); ks4 = (float)(1.0 - std::exp(-4.0 / (fs * (0.6 * tb + 0.004))));   // the same, stepped every 4th sample
        ripW = (float)(kPi * p.mainsHz / fs);   // |sin| at 2x mains
        // the power grids' coupling caps: charged fast through the conducting grid, drained slowly through the grid-leak
        kc = (float)(std::clamp(p.biasX, 0.0f, 1.0f) * (1.0 - std::exp(-1.0 / (fs * 0.0006))));
        kd = (float)(1.0 - std::exp(-1.0 / (fs * 0.045)));
        // cathode bias: the cathode resistor and its bypass cap (~ 25 ms) carry the mean current; more current, a colder bias
        kcat4 = p.cathode ? (float)(1.0 - std::exp(-4.0 / (fs * 0.025))) : 0.0f; catAmt = p.cathode ? 0.9f : 0.0f;
        pim = 0.3f * std::clamp(p.piBalance, 0.0f, 1.0f);
        // the transformer
        fluxW = (float)(2.0 * kPi * 50.0 / fs);                 // flux normalised so a full swing at 50 Hz reaches 1
        fluxLeak = (float)(2.0 * kPi * 5.0 / fs);
        fsat = p.xfmrDrive > 0.005f ? 0.25f / std::clamp(p.xfmrDrive, 0.005f, 1.0f) : 1e9f;
        fsatInv = 1.0f / fsat;
        xLow.lp(fs, std::clamp((double)p.xfmrLowHz, 8.0, 120.0));                       // the primary inductance: a first-order low cut
        // the leakage inductance: a gentle first-order top cut inside the loop (what the feedback sees), its steeper second half after it
        xHighLoop.lp(fs, std::min(1.4 * (double)p.xfmrHighHz, 0.3 * fs));
        xHigh.set(Biquad::lowpass(fs, std::min((double)p.xfmrHighHz, 0.42 * fs), std::clamp(p.xfmrQ, 0.3, 3.0)));
        // the speaker load: the voltage across the voice coil for a given current, damped by the stage's own output impedance
        loadOn = p.load;
        if (loadOn) {
            const auto r = [&](double z) { return z * (p.zo + 1.0) / (p.zo + z); };   // (Z || Zo) / (Re || Zo)
            const double gp = 20.0 * std::log10(r(p.spkPeak)), gt = 20.0 * std::log10(r(p.spkTop));
            zRes.set(Biquad::peaking(fs, p.spkFs, gp, p.spkQ));
            zTop.set(Biquad::highShelf(fs, p.spkLeHz * 2.0, gt, 0.7));
        }
        // the feedback: beta from NFB; PRESENCE takes the highs out of it, DEPTH the lows (around the speaker's resonance)
        beta = 2.4f * std::clamp(p.nfb, 0.0f, 1.0f) * (fs < 80000.0 ? 0.6f : 1.0f);   // one sample of loop delay: keep the loop safe at low rates
        presAmt = std::clamp(p.presence / 10.0f, 0.0f, 1.0f); depAmt = std::clamp(p.depth / 10.0f, 0.0f, 1.0f);
        fbHi.lp(fs, std::clamp(p.presHz, 300.0, 0.3 * fs));          // the presence cap's corner (one RC: first order; 3.2 kHz by default)
        fbLo.lp(fs, std::max(60.0, 1.2 * (double)p.spkFs));         // the depth network's corner
        fbGuard.lp(fs, std::min(40000.0, 0.35 * fs));
        piIn.set(Biquad::lowpass(fs, std::min(p.piHz, 0.4 * fs), 0.6));
        beta = stableBeta(beta);
        {   // the level: the closed loop's gain at 1 kHz (the mid band) set to the classic stage's (1 / 0.7): the speaker bump, the
            // inductive top and the NFB change the SHAPE around the mids, not the loudness of the amp
            const std::complex<double> zi = std::polar(1.0, -2.0 * kPi * 1000.0 / fs);
            std::complex<double> A = (1.0 - xLow.h(zi)) * xHighLoop.h(zi); if (loadOn) A *= zRes.h(zi) * zTop.h(zi);
            const std::complex<double> G = fbGuard.h(zi) * (1.0 - (double)presAmt * (1.0 - fbHi.h(zi)) - (double)depAmt * fbLo.h(zi));
            inGain = (1.0f + beta) * 1.7f;   // the phase inverter's own gain: it makes up what the NFB takes, so MASTER ~5 sits at the edge of power-tube breakup (as in a real amp)
            const double h = (double)inGain * std::abs(A / (1.0 + (double)beta * zi * G * A)) * std::abs(xHigh.h(zi));
            outGain = (float)((1.0 / 0.7) / std::max(1e-3, h)) * classAmk;
        }
        lim = isat * vs; limInv = 1.0f / lim; plate = norm * (0.4f + 0.6f * vbr);   // the supply's cached values, after a redesign
    }
    void reset() {
        supplyN = 0; drawAcc = 0.0f; vbr = 1.0f; lim = isat; limInv = 1.0f / isat; plate = norm;
        vb = vs = 1.0f; ca = cb = 0.0f; cat = 0.0f; flux = 0.0f; fb = 0.0f; uPrev = 0.0f; rip = 0.0;
        xLow.reset(); xHighLoop.reset(); fbHi.reset(); fbLo.reset(); fbGuard.reset(); xHigh.reset(); zRes.reset(); zTop.reset(); piIn.reset();
    }
    // x: the drive into the phase inverter (master already applied). Returns the voltage at the speaker.
    // one sample (the per-sample paths)
    inline float process(float x) { return xHigh.process(loop(piIn.process(x))) * outGain; }
    // a block, in place: the phase inverter's input filter and the transformer's outer top cut are outside the feedback loop, so they run
    // as their own passes over the block (independent of the loop's sample-to-sample chain): the same sound, a shorter serial path
    void processBlock(float* __restrict x, int n) {
        for (int i = 0; i < n; ++i) x[i] = piIn.process(x[i]);   // the phase inverter's input: grid stopper x Miller, the coupling network: ~16 kHz
        for (int i = 0; i < n; ++i) x[i] = loop(x[i]);
        for (int i = 0; i < n; ++i) x[i] = xHigh.process(x[i]) * outGain;
    }
    // the loop itself: NFB, phase inverter, grids, tubes, supply, transformer, speaker load
#if defined(_MSC_VER)
    __forceinline
#else
    inline __attribute__((always_inline))
#endif
    float loop(float x) {
        // NFB: what reached the speaker a sample ago, minus the bands PRESENCE and DEPTH take out of it
        float f = fbGuard.process(fb);
        const float lo = fbLo.process(f), hi = f - fbHi.process(f);   // the bands PRESENCE and DEPTH take out
        f -= presAmt * hi + depAmt * lo;
        inPk = std::max(inPk * 0.99999f, std::fabs(x));   // for the tests: how hard the stage is driven
        const float u = x * inGain - beta * f;
        // the long-tail pair: a soft limit at its own headroom, the two sides a little unequal
        const float t = 2.6f * fastTanhF(u * (1.0f / 2.6f));
        const float pa = t * (1.0f + pim) + pim * 0.25f * t * t, pb = -t * (1.0f - pim) + pim * 0.25f * t * t;
        // grid conduction: a grid driven positive charges its coupling cap (the bias moves colder), the grid leak drains it
        float ga = pa - ca - cat, gb = pb - cb - cat;
        if (ga > 1.0f) ca += kc * (ga - 1.0f); if (gb > 1.0f) cb += kc * (gb - 1.0f);
        ca -= kd * ca; cb -= kd * cb; ga = pa - ca - cat; gb = pb - cb - cat;
        // the tubes: their law, the current limited by the screen voltage (sag lowers the ceiling)
        float ia = lawRaw(ga), ib = lawRaw(gb);
        ia = lim * kneeAt(ia * limInv); ib = lim * kneeAt(ib * limInv);
        // the supply: the current drawn pulls B+ down through the rectifier, the cap (B+ TIME) holds it up, the screen lags behind;
        // ripple at twice the mains, as big as the load. It moves over milliseconds: it is stepped every 4th sample (96 kHz and up),
        // from the mean draw of those 4, so the loop's sample-to-sample chain stays short
        drawAcc += ia + ib;
        if (++supplyN == 4) {
            supplyN = 0;
            const float draw = (drawAcc * 0.25f - 2.0f * iIdle) / (2.0f * isat); drawAcc = 0.0f;
            if (kcat4 > 0.0f) cat += kcat4 * (std::max(0.0f, draw) * catAmt - cat);   // the cathode rises with the mean current
            vb += kb4 * ((1.0f - rs * std::max(0.0f, draw)) - vb); vb = std::clamp(vb, 0.25f, 1.0f);
            vbr = vb;
            if (P.ripple > 0.0f) { rip += 4.0 * ripW; if (rip > kPi) rip -= kPi; vbr -= P.ripple * 0.9f * std::max(0.0f, draw + 0.15f) * ((float)std::fabs(std::sin(rip)) - 0.6366f); }
            vs += ks4 * (vbr - vs);
            lim = isat * vs; limInv = 1.0f / lim; plate = norm * (0.4f + 0.6f * vbr);
        }
        float v = (ia - ib) * plate;   // the plate swing follows B+ (and its ripple)
        // the output transformer: flux = the integral of the voltage; past saturation the core's permeability falls and the
        // low notes lose their drive (the bass "fart" of a small or overdriven transformer). Then its low and high cuts.
        flux += fluxW * v - fluxLeak * flux;
        if (fsat < 1e8f) { const float q = flux * fsatInv, q2 = q * q; v *= rsqrt(1.0f + q2 * q2); }
        v = xHighLoop.process(v - xLow.process(v));
        // the speaker load
        if (loadOn) v = zTop.process(zRes.process(v));
        fb = v;
        return v;
    }
    // The loop, linearised (the tubes at their small-signal slope): L = beta z^-1 G_fb(z) A(z). A real amp's designer keeps a margin
    // from oscillation; so does this: the feedback is raised from 0 towards what NFB asks for and stops before |1 + L| comes within
    // 0.4 of zero at any frequency (as long as that never happens on the way up, the loop cannot have started to encircle -1: stable).
    float stableBeta(float want) const {
        if (want <= 0.0f) return 0.0f;
        constexpr int K = 160; std::array<std::complex<double>, K> L0;
        for (int k = 0; k < K; ++k) {
            const double hz = 4.0 * std::pow(0.45 * P.fs / 4.0, (double)k / (K - 1)), w = 2.0 * kPi * hz / P.fs;
            const std::complex<double> zi = std::polar(1.0, -w);
            std::complex<double> a = (1.0 - xLow.h(zi)) * xHighLoop.h(zi);
            if (loadOn) a *= zRes.h(zi) * zTop.h(zi);
            const std::complex<double> g = fbGuard.h(zi) * (1.0 - (double)presAmt * (1.0 - fbHi.h(zi)) - (double)depAmt * fbLo.h(zi));
            L0[(size_t)k] = zi * g * a;
        }
        float ok = 0.0f;
        for (float b = 0.05f; b <= want + 1e-4f; b += 0.05f) {
            double m = 1e9; for (const auto& l : L0) m = std::min(m, std::abs(1.0 + (double)b * l));
            if (m < 0.4) break; ok = b;
        }
        return std::min(ok, want);
    }
    float loopBeta() const { return beta; }
    float inPeak() const { return inPk; } float inPk = 0.0f;
    float supply() const { return vb; }
    float excursion() const { return 0.5f * (ca + cb); }

private:
    static constexpr int kN = 4096; static constexpr float gLo = -6.0f, gHi = 6.0f;
    static constexpr int kK = 2048; static constexpr float kKmax = 16.0f; std::array<float, kK> knee{};
    inline float kneeAt(float x) const {   // x >= 0 (a current over its ceiling); beyond the table the knee is flat at 1
        const float p = std::min(x, kKmax) * ((kK - 1) / kKmax); const int i = std::min((int)p, kK - 2); const float fr = p - (float)i;
        return knee[(size_t)i] + fr * (knee[(size_t)i + 1] - knee[(size_t)i]); }
    static inline float rsqrt(float x) {   // 1/sqrt(x): the hardware estimate and one Newton step (about 23 bits)
        const float y = _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(x))); return y * (1.5f - 0.5f * x * y * y); }
    std::array<float, kN> tab{};
    inline float lawRaw(float g) const {
        const float p = (std::clamp(g, gLo, gHi) - gLo) * ((kN - 1) / (gHi - gLo)); const int i = std::min((int)p, kN - 2); const float fr = p - (float)i;
        return tab[(size_t)i] + fr * (tab[(size_t)i + 1] - tab[(size_t)i]);
    }
    static inline double logCoshS(float x) {   // the antiderivative of 2.6 tanh(x / 2.6): 2.6^2 log cosh(x / 2.6), stable for any x
        const double a = std::fabs((double)x) / 2.6; return 6.76 * (a + std::log1p(std::exp(-2.0 * a)) - 0.6931471805599453); }
    static inline float fastTanhF(float x) { x = std::clamp(x, -4.97f, 4.97f); const float x2 = x * x; return x * (27.0f + x2) / (27.0f + 9.0f * x2); }
    static constexpr double kPi = 3.14159265358979323846;
    Params P; float hard = 2.0f, g0 = 0, isat = 1, iIdle = 0, norm = 1, rs = 0.3f, kb = 0.01f, ks = 0.01f, kc = 0, kd = 0, pim = 0, fluxW = 0, fluxLeak = 0, fsat = 1e9f, fsatInv = 1e-9f;
    float classAmk = 1.0f;
    float inGain = 1.0f, beta = 0, presAmt = 0.5f, depAmt = 0.5f, outGain = 1, ripW = 0; bool loadOn = true;
    float vb = 1, vs = 1, ca = 0, cb = 0, cat = 0, kcat4 = 0, catAmt = 0, flux = 0, fb = 0, uPrev = 0; double rip = 0;
    float kb4 = 0.01f, ks4 = 0.01f, drawAcc = 0.0f, vbr = 1.0f, lim = 1.0f, limInv = 1.0f, plate = 1.0f; int supplyN = 0;
    OnePole xLow, xHighLoop, fbHi, fbLo, fbGuard; BqF xHigh, zRes, zTop, piIn;
};

} // namespace power
