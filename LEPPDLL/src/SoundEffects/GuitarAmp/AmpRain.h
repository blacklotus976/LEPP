// AmpRain.h -- TRÄNEN REGEN: rain and thunder (it plays on its own, like the drums).
//
// Version 5. Every drop is a physical event (no noise in the rain), and every surface is WET:
//  * Miklavcic, Zita & Arvidsson, DAFx 2004: a drop on a hard surface = one short smooth pressure pulse (size, speed); rain = their sum at
//    random times/places/sizes; on water an entrained bubble's ring follows.
//  * van den Doel, ACM TAP 2005: a bubble of radius r rings at f0 = 3.26 kHz mm / r, damped d = 0.043 f0 + 0.0014 f0^1.5 /s, pitch rising
//    f(t) = f0 (1 + 0.1 d t). Streams of small bubbles are what makes anything sound like WATER.
//  * Farnell, Designing Sound (Practical 15): pulses, not noise, exciting the surface (a pane's modes near 2 kHz).
//  * Liu, Cheng & Tong, SIGGRAPH 2019: per drop an impact part + a bubble part, and a material response.
// v4 sounded real on water only: on glass, tin and leaves the drops hit a DRY resonator (cracks, wood). In real rain those surfaces
// carry a film of water, so now every drop on them: hits through the film (a softer pulse), throws a crown of tiny secondary droplets
// that land 3-30 ms later, and often traps a small film bubble (a short, high plink); and the water that has landed runs off, a babble
// of small bubbles (more with STRENGTH x DENSITY). The surface's own resonances stay, quieter and lower-Q: they colour the water.
//
// RATE: the drops are rendered at an internal rate of at least 88.2 kHz (2x at 44.1/48 kHz, 1x at 88.2 kHz and up) and decimated with the
// linear-phase half-band FIR cascade (aa::OversamplerN, 100 dB stop band, pass band to 0.45 of the output rate): the bubbles' and the
// clicks' content above the output's Nyquist is removed instead of folding back as metallic aliases, and linear phase keeps each drop's
// transient shape. Only the rain is resampled: the guitar passes at the host rate, untouched (dry * (1 - MIX)).
// CONTROLS: SPEED (rate) fall speed 0.5 .. 1.3 x terminal; STRENGTH drop size (0.5 .. 100 mm/h, Marshall-Palmer); DENSITY 1 .. 6000 drops/s;
// SURFACE water .. leaves/ground .. window .. tin (smooth); WIND; DISTANCE; THUNDER, HEAVY, T. SOUND; WIDTH; MIX; LEVEL.
#pragma once
#include "../AntiAlias.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace pedals {

struct Rain {
    bool force = false;
    float on = 0, rate = 0.5f, strength = 0.45f, density = 0.6f, surface = 0.0f, wind = 0.2f, dist = 0.35f;
    float thunder = 0.0f, heavy = 0.5f, thunderDist = 0.5f, width = 0.7f, mix = 0.5f, level = 1.0f;
    float extMult = 1.0f;   // the RPM pedal's revs (1 without it): the rain's rate and the thunder's clock run that much faster
    float rainVol = 1.0f, thunderVol = 1.0f;
    float closest = 0.6f;   // CLOSEST: how near the nearest drops land: 0.2 m .. 20 m (log); keeps the rain all around but no drop "at your feet"   // RAIN VOL, THUNDER VOL: each part's own volume
    double sr = 96000;      // the INTERNAL rate
    double hostSr = 48000;
    int F = 2;              // internal / host

    struct Svf { float g = 0, k = 1, a1 = 1, ic1 = 0, ic2 = 0;
        void set(double fs, double f, double q) { g = (float)std::tan(3.14159265 * std::clamp(f, 10.0, fs * 0.45) / fs); k = (float)(1.0 / q); a1 = 1.0f / (1.0f + g * (g + k)); }
        inline void run(float x, float& lp, float& bp) { const float v3 = x - ic2, v1 = a1 * ic1 + g * a1 * v3, v2 = ic2 + g * v1; ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2; lp = v2; bp = v1; }
        inline float lpf(float x) { float l, b; run(x, l, b); return l; }
        inline float bpf(float x) { float l, b; run(x, l, b); return b; }
        inline float hpf(float x) { float l, b; run(x, l, b); return x - k * b - l; }
        void clear() { ic1 = ic2 = 0; } };

    uint32_t rng = 0x9E3779B9u;
    inline float noise() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (float)(int32_t)rng * (1.0f / 2147483648.0f); }
    inline float uni() { return 0.5f + 0.5f * noise(); }
    // a fast sine for x in [0, 2 pi): 7th-order odd polynomial after folding to [-pi/2, pi/2] (error < 2e-4, ~5x cheaper than std::sin)
    static inline float fsin(float x) {
        x -= 3.14159265f; if (x > 1.5707963f) x = 3.14159265f - x; else if (x < -1.5707963f) x = -3.14159265f - x;
        const float x2 = x * x; return -(x * (1.0f - x2 * (1.0f / 6.0f - x2 * (1.0f / 120.0f - x2 * (1.0f / 5040.0f))))); }
    inline float expo() { return -std::log(std::max(1e-7f, uni())); }
    inline float perSec(float tau) const { return std::exp(-1.0f / (std::max(1e-5f, tau) * (float)sr)); }

    // ---- live lists (compact: only live events are visited) ----
    // v9: each drop has its own place around the listener (distance, angle): each EAR hears it with its own delay (ITD) and level (ILD).
    struct Pulse { float t = 0, w = 1, a = 0, gl = 0, gr = 0, dl = 0, dr = 0, end = 0; };   // t < 0: waiting; dl/dr: the ears' delays (samples)
    static constexpr int kPulses = 2048;
    Pulse pulses[kPulses]; int nPulses = 0;
    struct Bubble { float ph = 0, w = 0, rise = 0, a = 0, k = 0, gl = 0, gr = 0, left = 0; int wait = 0; };
    static constexpr int kBubbles = 512;
    Bubble bubbles[kBubbles]; int nBubbles = 0;
    double dropAcc = 0.0, runAcc = 0.0;
    float gust = 1.0f, gustTarget = 1.0f, gustT = 0.0f, wetness = 0.0f;

    Svf clickHp[2], clickLp[2], clickLp2[2], groundLp[2], groundLp2[2], thud[2], leaf[2][2], pane[2][6], tin[2][6], windF[2], air[2], dc[2];
    float wS[4] = { 1, 0, 0, 0 };
    float lastSurf = -1.0f, lastDist = -1.0f;
    struct Ap { float buf[8192] = {}; int n = 1, at = 0; float g = 0.6f;
        void set(double fs, double ms, float gg) { n = std::clamp((int)(ms * 0.001 * fs), 1, 8191); g = gg; at = 0; std::fill(buf, buf + 8192, 0.0f); }
        inline float run(float x) { const float d = buf[at], v = x + g * d, y = d - g * v; buf[at] = v; if (++at >= n) at = 0; return y; } };
    Ap diff[2][4];

    // ---- v10: the FAR FIELD in closed form ----
    // Real rain is ~10^4 drops per m^2 per second (Marshall-Palmer: flux = N0 int e^(-Lambda D) v(D) dD, N0 = 8000 /m^3/mm): millions a
    // second around a listener. Rendering them one by one is impossible and rendering a few thousand sounds like one stream ("peeing").
    // So: the NEAREST drops (up to kNearCap a second, the ring rMin..r1) are rendered one by one; ALL the others (r1..rMax) are summed in
    // closed form. A sum of infinitely many independent random pulses (Poisson in time) is, by Campbell's theorem, a stationary Gaussian
    // process whose power spectrum is  S(f) = lambda * E[ |P(f)|^2 ]  (lambda: drops a second; the expectation over the drop sizes
    // (Marshall-Palmer), the distances (uniform over the ground: density 2r dr), the speeds). Each drop's pulse has the analytic spectrum
    // |P(f)| = A W |2 w cos(w/2) / (pi^2 - w^2)|, w = 2 pi f W (the derivative of a half-sine bump of width W), and a bubble the Lorentzian
    // of a damped sine, a^2/4 / (d^2 + (2 pi (f - f0))^2). That spectrum is synthesised exactly: random complex Gaussian bins scaled by
    // sqrt(S), inverse FFT, sine-windowed overlap-add (sum of w^2 = 1: stationary variance). The two ears get the coherence of a diffuse
    // field, gamma(f) = sinc(2 pi f d / c) (d = 17.5 cm): the rain comes from everywhere. The far excitation then goes through the same
    // surface filters as the near drops (they are linear), so the surface colours both alike.
    static constexpr int kN = 1024, kH = kN / 2;
    static constexpr double kNearCap = 2500.0;   // (v11: was 1500: a thin far field is not Gaussian -- it was heard as hiss)
    struct Field { float buf[2][kN] = {}; int pos = kH; };
    Field fEx, fBub;
    float psdEx[kH + 1] = {}, psdBub[kH + 1] = {}, coh[kH + 1] = {};
    float fr[kN] = {}, fi[kN] = {}, fr2[kN] = {}, fi2[kN] = {}, win[kN] = {};
    float key[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    int keyWait = 0;
    double rNear0 = 0.4, rNear1 = 0.4, rFar = 25.0, nearRate = 0.0, farRate = 0.0, totalRate = 0.0;
    float dropCal = 0.05f;
    bool anyFar = false;
    inline void gauss2(float& a, float& b) { const float u1 = std::max(1e-7f, uni()), u2 = uni(), m = std::sqrt(-2.0f * std::log(u1)); a = m * fsin(6.2831853f * u2 * 0.9999f + 1.5707963f > 6.2831853f ? 6.2831853f * u2 * 0.9999f + 1.5707963f - 6.2831853f : 6.2831853f * u2 * 0.9999f + 1.5707963f); b = m * fsin(6.2831853f * u2 * 0.9999f); }
    static void fft(float* re, float* im, int n, bool inv) {   // in place, radix 2
        for (int i = 1, j = 0; i < n; ++i) { int bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); } }
        for (int len = 2; len <= n; len <<= 1) {
            const double a = (inv ? 2.0 : -2.0) * 3.141592653589793 / len; const float wr = (float)std::cos(a), wi = (float)std::sin(a);
            for (int i = 0; i < n; i += len) { float cr = 1.0f, ci = 0.0f;
                for (int k = 0; k < len / 2; ++k) { const int u = i + k, v = u + len / 2;
                    const float tr = re[v] * cr - im[v] * ci, ti = re[v] * ci + im[v] * cr;
                    re[v] = re[u] - tr; im[v] = im[u] - ti; re[u] += tr; im[u] += ti;
                    const float nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr; } } }
    }
    // one new frame of the field (both ears), overlap-added
    void frame(Field& F, const float* psd) {
        for (int c = 0; c < 2; ++c) { std::copy(F.buf[c] + kH, F.buf[c] + kN, F.buf[c]); std::fill(F.buf[c] + kH, F.buf[c] + kN, 0.0f); }
        std::fill(fr, fr + kN, 0.0f); std::fill(fi, fi + kN, 0.0f); std::fill(fr2, fr2 + kN, 0.0f); std::fill(fi2, fi2 + kN, 0.0f);
        for (int k = 1; k < kH; ++k) {
            const float sc = std::sqrt(std::max(0.0f, psd[k]) * (float)kN * 0.5f);
            if (sc <= 0.0f) continue;
            float a1, b1, a2, b2; gauss2(a1, b1); gauss2(a2, b2); const float g = coh[k], h = std::sqrt(std::max(0.0f, 1.0f - g * g));
            fr[k] = sc * a1; fi[k] = sc * b1; fr2[k] = sc * (g * a1 + h * a2); fi2[k] = sc * (g * b1 + h * b2);
            fr[kN - k] = fr[k]; fi[kN - k] = -fi[k]; fr2[kN - k] = fr2[k]; fi2[kN - k] = -fi2[k];
        }
        fft(fr, fi, kN, true); fft(fr2, fi2, kN, true);
        const float inv = 1.0f / (float)kN;
        for (int n2 = 0; n2 < kN; ++n2) { F.buf[0][n2] += fr[n2] * inv * win[n2]; F.buf[1][n2] += fr2[n2] * inv * win[n2]; }
        F.pos = 0;
    }
    inline void fieldNext(Field& F, const float* psd, float& l, float& r) { if (F.pos >= kH) frame(F, psd); l = F.buf[0][F.pos]; r = F.buf[1][F.pos]; ++F.pos; }

    // the drop flux (drops per m^2 per s) of rain intensity R mm/h (Marshall-Palmer), from 0.3 mm
    static double flux(double Rmmh, double speed) {
        const double L = 4.1 * std::pow(Rmmh, -0.21); double f = 0.0; const int n = 60; const double dD = (5.5 - 0.3) / n;
        for (int i = 0; i < n; ++i) { const double D = 0.3 + (i + 0.5) * dD; f += 8000.0 * std::exp(-L * D) * std::max(0.8, (9.65 - 10.3 * std::exp(-0.6 * D)) * speed) * dD; }
        return f;
    }
    // where the drops are and how many: the near ring (one by one) and the far field (closed form); its spectra
    void computeField(float Rmmh, float speed) {
        const double dd = std::clamp(dist, 0.0f, 1.0f), rMin = 0.2 * std::pow(100.0, (double)std::clamp(closest, 0.0f, 1.0f)), rMax = std::max(2.5 * rMin, 25.0 + 25.0 * dd);
        // (v12) an S-shaped log scale: the ends still reach single drops and beyond a cloudburst, but the middle (0.3 .. 0.7) spreads the
        // everyday rains (~10^-3.2 .. 10^-1.8) over a wide turn -- "rain on the window at night" lives around 0.45 .. 0.55
        const double dx = 2.0 * (double)std::clamp(density, 0.0f, 1.0f) - 1.0, curve = 0.5 + 0.5 * (dx < 0 ? -1.0 : 1.0) * std::pow(std::fabs(dx), 1.8);
        const double dScale = std::pow(10.0, 7.0 * curve - 6.0);   // DENSITY: 1e-6 .. 10 x real rain's flux (single drops .. beyond a cloudburst)
        totalRate = flux(Rmmh, speed) * dScale * 3.141592653589793 * (rMax * rMax - rMin * rMin);
        rNear0 = rMin; rFar = rMax;
        if (totalRate <= kNearCap) { nearRate = totalRate; farRate = 0.0; rNear1 = rMax; }
        else { nearRate = kNearCap; farRate = totalRate - kNearCap; rNear1 = std::sqrt(rMin * rMin + kNearCap / totalRate * (rMax * rMax - rMin * rMin)); }
        anyFar = farRate > 0.0;
        const float wd = std::clamp(width * (1.0f + 0.4f * wind), 0.0f, 1.0f);
        for (int k = 0; k <= kH; ++k) {
            const double f = k * sr / kN, x = 2.0 * 3.141592653589793 * f * 0.175 / 343.0;
            const double sinc = x < 1e-6 ? 1.0 : std::sin(x) / x;
            coh[k] = (float)(1.0 - wd * (1.0 - sinc));
            psdEx[k] = psdBub[k] = 0.0f;
        }
        if (!anyFar) return;
        const double Lam = 4.1 * std::pow((double)Rmmh, -0.21), wetS = 1.0 - wS[0], soft = wS[1];
        const int nD = 10, nR = 12; const double wq = 1.0 / (nD * nR);
        static thread_local double acc[kH + 1], accB[kH + 1];
        std::fill(acc, acc + kH + 1, 0.0); std::fill(accB, accB + kH + 1, 0.0);
        for (int i = 0; i < nD; ++i) {
            const double D = std::min(5.5, 0.3 + (-std::log(1.0 - (i + 0.5) / nD)) / Lam);
            const double v = std::max(0.8, (9.65 - 10.3 * std::exp(-0.6 * D)) * speed);
            for (int j = 0; j < nR; ++j) {
                const double r = std::sqrt(rNear1 * rNear1 + (j + 0.5) / nR * (rMax * rMax - rNear1 * rNear1));
                const double here = 1.0 / (1.0 + r / 2.5), far1 = 1.0 + 2.5 * (1.0 - here);
                const double W = std::max(0.00006, (0.00004 + 0.0007 * D / v) * (1.0 + 4.0 * soft) * (1.0 + 0.8 * wetS) * far1);
                const double A = std::pow(D * D * D * v * v, 0.32) * dropCal / (0.3 + r);
                const double Ap = A * (1.0 - 0.35 * wetS), P0 = Ap * Ap * W * W * 1.03 * 0.83;
                for (int k = 1; k < kH; ++k) {
                    const double w = 2.0 * 3.141592653589793 * (k * sr / kN) * W, den = 9.8696044 - w * w;
                    const double F = std::fabs(den) < 1e-4 ? 0.5 : 2.0 * w * std::cos(0.5 * w) / den;
                    acc[k] += wq * P0 * F * F;
                }
                // bubbles: open water (entrained), the film (glass/tin), leaves; each a Lorentzian at its Minnaert pitch
                auto bub = [&](double prob, double r0, double r1, double a2) {
                    if (prob <= 0.0) return;
                    for (int q = 0; q < 3; ++q) {
                        const double rb = r0 + (r1 - r0) * (q + 0.5) / 3.0, f0 = 3260.0 / rb; if (f0 > 0.45 * hostSr) continue;
                        const double d = 0.043 * f0 + 0.0014 * std::pow(f0, 1.5), aa = a2 * (rb > 0 ? 1.0 : 0.0);
                        for (int k = 1; k < kH; ++k) { const double dw = 2.0 * 3.141592653589793 * (k * sr / kN - f0);
                            accB[k] += wq * prob / 3.0 * aa * 0.25 / (d * d + dw * dw); } } };
                const bool reg = D > 0.8 && D < 1.3;
                bub(wS[0] * (reg ? 0.6 : 0.12), reg ? 0.15 : 0.25, reg ? 0.45 : 0.25 + 0.45 * std::min(1.0, D / 3.0), A * A * 6.25 * (reg ? 0.3 : 0.45) * 0.583);
                const double pf = 0.45 * (wS[2] + wS[3]);
                bub(pf, 0.18, 0.53, A * A * (wS[2] + wS[3]) * (wS[2] + wS[3]) * 1.89);
                bub((1.0 - pf) * 0.10 * wS[1], 0.15, 0.35, A * A * wS[1] * wS[1] * 0.163);
            }
        }
        for (int k = 1; k < kH; ++k) { psdEx[k] = (float)(farRate * sr * acc[k]); psdBub[k] = (float)(farRate * sr * accB[k]); }
    }
    aa::OversamplerN down[2];
    float hiL[16] = {}, hiR[16] = {};

    // ---- thunder (v14): a real lightning channel and its N-waves ----
    // Few (1969), Ribner & Roy (1982): thunder is the sum of the shock waves of every short segment of a tortuous lightning channel. Each
    // segment sends an N-wave (a pressure jump up, a straight fall through zero, a jump back) whose length is set by the relaxation radius
    // R0 (dominant frequency f_m = 0.63 c / R0: ~40-100 Hz) and which arrives after r / c. A channel kilometres long, seen from one point,
    // gives arrivals spread over seconds: segments nearly perpendicular to the line of sight arrive together (the CLAPS), the rest one
    // after another (the ROLL). The near ones keep steep shock fronts (the CRACK); far ones are smoothed and the air takes the top off.
    // Return strokes (1-4, 40-120 ms apart) follow the same channel. Branches add weaker waves.
    // Fineberg, Walters & Reiss (AES 2022), Farnell (Designing Sound, practical 17): a "deep" growl (noise < 60 Hz, driven into a clip,
    // low-passed) gives the body heard in recordings; terrain echoes (many random taps, seconds long, dull) give the long tail.
    // Here the growl follows the N-wave train's own energy (it swells with the claps), and the echoes are a 10-tap terrain line.
    static constexpr int kSeg = 6144;   // (v17: fine tortuosity -- coarse 8-28 m steps made a regular pulse train: an electric buzz)
    struct Strike { bool live = false; float t = 0, end = 0; int n = 0, next = 0;
                    float at[kSeg], amp[kSeg], T[kSeg], edge[kSeg], pan[kSeg]; int idx[kSeg]; Svf air[2], air2[2]; };
    Strike st[4]; double strikeWait = 0.0; long long thunderAwake = 0;
    float px[kSeg] = {}, py[kSeg] = {}, pz[kSeg] = {}, pl[kSeg] = {}, pa[kSeg] = {};   // the channel being built (per instance)
    struct Wave { float t = 0, T = 1, a = 0, edge = 1, gl = 0, gr = 0; };
    static constexpr int kWaves = 2048;
    Wave waves[kWaves]; int nWaves = 0;
    float growlEnv = 0.0f; Svf growlLp[2], growlLp2[2], growlHp[2], growlOut[2], tHp[2];
    // terrain echoes, at 1/8 of the internal rate (they are dull): 10.9 s at 12 kHz
    static constexpr int kEcho = 1 << 17, kEchoDec = 8;
    float echo[2][kEcho] = {}; int echoAt = 0, echoPh = 0; float echoAcc[2] = {}, echoOut[2] = {}, echoPrev[2] = {}; Svf echoF[2], echoF2[2];
    int tapD[10] = {}; float tapG[10] = {};

    void init(double s) {
        hostSr = s; F = aa::osFor(s, 88200.0); sr = s * F;
        for (auto& d : down) d.init(F, 100.0, false);   // linear phase: each drop's transient keeps its shape
        for (int n2 = 0; n2 < kN; ++n2) win[n2] = (float)std::sin(3.141592653589793 * (n2 + 0.5) / kN);   // sine window: w^2 sums to 1 at 50 % overlap
        reset();
    }
    void reset() {
        nPulses = nBubbles = 0; dropAcc = runAcc = 0.0; wetness = 0.0f;
        fEx = Field{}; fBub = Field{}; for (auto& k2 : key) k2 = -1.0f; keyWait = 0;
        gust = gustTarget = 1.0f; gustT = 0.0f; lastSurf = lastDist = -1.0f;
        for (auto& d : down) d.reset();
        for (int c = 0; c < 2; ++c) {
            clickHp[c].clear(); clickLp[c].clear(); clickLp2[c].clear(); groundLp[c].clear(); groundLp2[c].clear(); thud[c].clear(); windF[c].clear(); air[c].clear(); dc[c].clear(); echoF[c].clear();
            for (auto& f : leaf[c]) f.clear(); for (auto& f : pane[c]) f.clear(); for (auto& f : tin[c]) f.clear();
        }
        for (auto& q : st) { q.live = false; q.n = q.next = 0; } strikeWait = 2.0; nWaves = 0; growlEnv = 0.0f;
        for (auto& e : echo) std::fill(e, e + kEcho, 0.0f); echoAt = echoPh = 0; echoAcc[0] = echoAcc[1] = echoOut[0] = echoOut[1] = 0.0f;
        for (int k = 0; k < 10; ++k) { const float tt = 0.3f + 7.7f * uni() * uni(); tapD[k] = std::min(kEcho - 1, (int)(tt * (float)sr / kEchoDec)); tapG[k] = 0.32f * std::exp(-tt / 3.5f); }
        for (int c = 0; c < 2; ++c) { growlLp[c].set(sr, 110.0, 0.7); growlLp2[c].set(sr, 140.0, 0.7); growlHp[c].set(sr, 30.0, 0.7); growlOut[c].set(sr, 80.0, 0.7); tHp[c].set(sr, 32.0, 0.7);
                                      growlLp[c].clear(); growlLp2[c].clear(); growlHp[c].clear(); growlOut[c].clear(); tHp[c].clear(); }
        static const double ms[2][4] = { { 4.7, 11.3, 17.9, 29.3 }, { 5.9, 13.1, 19.7, 31.1 } };
        for (int c = 0; c < 2; ++c) {
            dc[c].set(sr, 18.0, 0.7); echoF[c].set(sr, 700.0, 0.6); echoF2[c].set(sr, 900.0, 0.6); echoF2[c].clear();
            for (int k = 0; k < 4; ++k) diff[c][k].set(sr, ms[c][k], 0.62f);
            const double sp = 1.0 + 0.015 * c;
            clickHp[c].set(sr, 350.0, 0.6);
            clickLp[c].set(sr, 6500.0 * sp, 0.55); clickLp2[c].set(sr, 9000.0 * sp, 0.55);   // (v7) a wet hit on glass or metal is rounded: no digital tick up to 20 kHz
            groundLp[c].set(sr, 2600.0 * sp, 0.6); groundLp2[c].set(sr, 3800.0 * sp, 0.6); thud[c].set(sr, 160.0 * sp, 0.7);
            leaf[c][0].set(sr, 750.0 * sp, 1.0); leaf[c][1].set(sr, 1900.0 * sp, 1.1);
            const double pf[6] = { 1985.0, 2012.0, 3900.0, 254.0, 443.0, 669.0 }, pq[6] = { 4, 4, 5, 3, 3, 3 };   // wet glass: damped
            for (int m = 0; m < 6; ++m) pane[c][m].set(sr, pf[m] * sp, pq[m]);
            const double tf[6] = { 520.0, 1207.0, 2210.0, 3447.0, 4990.0, 7310.0 }, tq[6] = { 28, 30, 30, 26, 22, 18 };  // wet tin: still rings, less
            for (int m = 0; m < 6; ++m) tin[c][m].set(sr, tf[m] * sp, tq[m]);
            windF[c].set(sr, 300.0 + 120.0 * c, 0.9);
        }
    }

    float earDl = 0.0f, earDr = 0.0f;   // the current drop's arrival delay at each ear (s): set by drop(), used by addPulse / addBubble
    inline void addPulse(float delaySec, float wSec, float a, float gl, float gr) {
        if (nPulses >= kPulses) return;
        Pulse& p = pulses[nPulses++]; p.t = -delaySec * (float)sr; p.w = std::max(0.00006f * (float)sr, wSec * (float)sr); p.a = a; p.gl = gl; p.gr = gr;   // (v11: never narrower than 60 us: a 2-sample pulse is a digital tick)
        p.dl = earDl * (float)sr; p.dr = earDr * (float)sr; p.end = p.w + std::max(p.dl, p.dr);
    }
    // a bubble of radius r mm (van den Doel), after a delay
    inline void addBubble(float r, float amp, float delaySec, float gl, float gr, float xi = 0.1f) {
        if (nBubbles >= kBubbles) return;
        const float f0 = 3260.0f / std::max(0.05f, r);
        if (f0 > 0.45f * (float)hostSr) return;   // above the output's band: inaudible, and would only be filtered away
        const float dmp = 0.043f * f0 + 0.0014f * std::pow(f0, 1.5f);
        // one voice per ear (each with its own arrival delay), so the bubble sits at its place, not between the speakers
        for (int e = 0; e < 2 && nBubbles < kBubbles; ++e) {
            Bubble& b = bubbles[nBubbles++];
            b.ph = 0; b.w = 6.2831853f * f0 / (float)sr; b.rise = 1.0f + xi * dmp / (float)sr; b.k = std::exp(-dmp / (float)sr);
            b.left = 7.0f / dmp * (float)sr; b.a = amp; b.gl = e == 0 ? gl : 0.0f; b.gr = e == 1 ? gr : 0.0f;
            b.wait = (int)((delaySec + (e == 0 ? earDl : earDr)) * (float)sr);
        }
    }

    void drop(float Rmmh, float speed, float /*near_*/) {
        const float lambda = 4.1f * std::pow(Rmmh, -0.21f);
        const float D = std::clamp(0.3f + expo() / lambda, 0.3f, 5.5f);
        const float v = std::max(0.8f, (9.65f - 10.3f * std::exp(-0.6f * D)) * speed);
        // WHERE it lands: uniformly over the ground around the listener (so most drops are far and few are near, as in real rain),
        // r from rMin (0.4 m near .. 6 m far, DISTANCE) to rMax; any direction. Level ~ 1/distance; arrival at each ear from the angle:
        // Woodworth's interaural time difference (head radius 8.75 cm: up to 0.66 ms) and a head-shadow level difference.
        // (v10: only the NEAREST ring, rNear0..rNear1, is rendered drop by drop; the rest is the far field)
        const float rMin = (float)rNear0, rMax = (float)rNear1;
        const float rr = std::sqrt(rMin * rMin + uni() * (rMax * rMax - rMin * rMin));
        const float th = 6.2831853f * uni(), az = std::sin(th) * std::clamp(width * (1.0f + 0.4f * wind), 0.0f, 1.0f);   // -1 left .. +1 right
        const float ang = std::asin(std::clamp(az, -1.0f, 1.0f)), itd = 0.0875f / 343.0f * (std::fabs(ang) + std::sin(std::fabs(ang)));
        earDl = az > 0.0f ? itd : 0.0f; earDr = az < 0.0f ? itd : 0.0f;
        const float gl = az > 0.0f ? 1.0f - 0.45f * az : 1.0f, gr = az < 0.0f ? 1.0f + 0.45f * az : 1.0f;
        const float here = std::clamp(1.0f / (1.0f + rr / 2.5f), 0.0f, 1.0f);       // 1 at the ear .. ~0.1 at 25 m (for widths)
        const float A = std::pow(D * D * D * v * v, 0.32f) * dropCal / (0.3f + rr) * (0.7f + 0.6f * uni());
        const float wetS = 1.0f - wS[0];   // how much of this rain falls on a wet solid surface (vs open water)
        const float soft = wS[1];
        const float far1 = 1.0f + 2.5f * (1.0f - here);   // far: the air smears it
        // the impact: through a water film it is softer and a little wider
        const float wSec = (0.00004f + 0.0007f * D / v) * (1.0f + 4.0f * soft) * (1.0f + 0.8f * wetS) * far1;
        addPulse(0.0f, wSec, A * (1.0f - 0.35f * wetS), gl, gr);
        // open water: the entrained bubble (regular entrainment ~0.8-1.3 mm drops)
        if (wS[0] > 0.0f && uni() < wS[0] * (D > 0.8f && D < 1.3f ? 0.6f : 0.12f)) {
            const float r = (D > 0.8f && D < 1.3f) ? 0.15f + 0.3f * uni() : 0.25f + 0.45f * uni() * std::min(1.0f, D / 3.0f);   // (v6: no big, low bubbles: they "bloop")
            addBubble(r, A * 2.5f * std::sqrt(r) * (0.5f + 0.5f * uni()), 0.0f, gl, gr);
        }
        if (wetS > 0.0f) {
            // the crown: tiny droplets thrown up, landing 3-30 ms later as small ticks (more for big, fast drops)
            const int nc = (int)(uni() * std::min(4.0f, 0.6f * D * v / 6.0f + 1.0f));
            for (int k = 0; k < nc; ++k)
                addPulse(0.003f + 0.027f * uni() * uni(), (0.00008f + 0.00012f * uni()) * far1, A * wetS * (0.08f + 0.18f * uni()), gl, gr);
            // the film bubble: a small, short, high plink, often
            if (uni() < 0.45f * (wS[2] + wS[3])) addBubble(0.18f + 0.35f * uni(), A * (wS[2] + wS[3]) * (0.9f + 0.9f * uni()), 0.0005f + 0.004f * uni(), gl, gr, 0.06f);
            else if (uni() < 0.10f * wS[1]) addBubble(0.15f + 0.2f * uni(), A * wS[1] * (0.25f + 0.3f * uni()), 0.0005f + 0.004f * uni(), gl, gr, 0.02f);   // leaves: v6, which was fine   // (v8: v5's film bubbles, a gentler glide)
        }
    }

    void strike() {
        Strike* q = nullptr; for (auto& x : st) if (!x.live) { q = &x; break; } if (!q) return;
        const float h = std::clamp(heavy, 0.0f, 1.0f);
        // where: T. DISTANCE 0.3 km .. 12 km (log), +-20 %; any bearing
        const float D = 300.0f * std::pow(40.0f, std::clamp(thunderDist, 0.0f, 1.0f)) * (0.8f + 0.4f * uni());
        const float phi = 6.2831853f * uni();
        const float H = 2000.0f + 4000.0f * h;                          // the channel's height (m)
        const int strokes = 1 + (int)(h * 3.5f * uni());                 // return strokes
        const float R0 = 0.9f + 0.6f * h;                                 // relaxation radius (m) of a segment: ~3-12 ms N-waves (100-300 Hz), longer for a bigger strike
        const float T0 = 0.8f * R0 / (0.63f * 343.0f);                    // N-wave length at the source (s)
        // the channel: a tortuous random walk from the ground up (steps 8-28 m, ~20-30 degrees of wandering), with branches
        int m = 0;
        const int perStroke = kSeg / std::max(1, strokes);
        auto walk = [&](float x, float y, float z, float dx, float dy, float dz, int steps, float a, bool main) {
            for (int k = 0; k < steps && m < perStroke; ++k) {
                dx += 0.35f * noise(); dy += 0.35f * noise(); dz += 0.35f * noise() + (main ? 0.12f : -0.02f);
                const float nn = std::sqrt(dx * dx + dy * dy + dz * dz) + 1e-6f; dx /= nn; dy /= nn; dz /= nn;
                const float L = 1.5f + 6.0f * uni() * uni() + 0.5f * expo();
                px[m] = x + 0.5f * L * dx; py[m] = y + 0.5f * L * dy; pz[m] = std::max(1.0f, z + 0.5f * L * dz); pl[m] = L; pa[m] = a; ++m;
                x += L * dx; y += L * dy; z = std::max(1.0f, z + L * dz);
                if (main && z >= H) break;
                if (main && uni() < 0.004f + 0.01f * h) { const int save = k; (void)save;
                    // a branch: weaker, wandering sideways and down
                    float bx = x, by = y, bz = z, bdx = noise(), bdy = noise(), bdz = -0.3f;
                    for (int j = 0; j < 60 + (int)(180.0f * uni()) && m < perStroke; ++j) {
                        bdx += 0.5f * noise(); bdy += 0.5f * noise(); bdz += 0.5f * noise() - 0.1f;
                        const float bn = std::sqrt(bdx * bdx + bdy * bdy + bdz * bdz) + 1e-6f; bdx /= bn; bdy /= bn; bdz /= bn;
                        const float L2 = 1.5f + 5.0f * uni();
                        px[m] = bx + 0.5f * L2 * bdx; py[m] = by + 0.5f * L2 * bdy; pz[m] = std::max(1.0f, bz + 0.5f * L2 * bdz); pl[m] = L2; pa[m] = 0.35f * a; ++m;
                        bx += L2 * bdx; by += L2 * bdy; bz = std::max(1.0f, bz + L2 * bdz); }
                }
            } };
        walk(D * std::cos(phi), D * std::sin(phi), 0.0f, 0.0f, 0.0f, 1.0f, 100000, 1.0f, true);
        // every stroke along the same channel
        int n = 0; float off = 0.0f, tMin = 1e9f;
        for (int sIdx = 0; sIdx < strokes; ++sIdx) {
            const float sa = sIdx == 0 ? 1.0f : 0.4f + 0.25f * uni();
            if (sIdx > 0) off += 0.04f + 0.08f * uni();
            for (int k = 0; k < m && n < kSeg; ++k) {
                const float dxl = px[k], dyl = py[k], dzl = pz[k] - 1.5f, r = std::max(5.0f, std::sqrt(dxl * dxl + dyl * dyl + dzl * dzl));
                q->at[n] = r / 343.0f + off + pl[k] / 343.0f * noise() * 0.5f; tMin = std::min(tMin, q->at[n]);
                q->amp[n] = pl[k] / 300.0f * std::pow(300.0f / r, 0.12f) * pa[k] * sa * (0.6f + 0.8f * uni()) * (0.45f + 0.55f * h);   // ~1/r, softened (the ear: a 12 km rumble is not 32 dB under a 300 m crack)
                q->T[n] = T0 * (0.6f + 0.8f * uni()) * (1.0f + 0.25f * std::log10(r / 300.0f + 1.0f));       // N-waves lengthen as they travel
                q->edge[n] = std::min(0.45f * q->T[n], 0.00004f + r * 9e-7f);                                     // shock fronts: steep near, smoothed far
                const float az = std::sin(std::atan2(dyl, dxl)) * std::clamp(width, 0.0f, 1.0f);
                q->pan[n] = az; ++n;
            }
        }
        q->n = n; q->next = 0; q->t = 0.0f; float last = 0.0f;
        for (int k = 0; k < n; ++k) { q->at[k] -= tMin; last = std::max(last, q->at[k] + q->T[k]); q->idx[k] = k; }
        std::sort(q->idx, q->idx + n, [q](int a, int b) { return q->at[a] < q->at[b]; });
        q->end = last + 0.5f; q->live = true; thunderAwake = (long long)((q->end + 14.0f) * (float)sr);
        const double fair = std::clamp(10000.0 * std::pow(D / 300.0, -0.8), 700.0, 12000.0);   // the air: ~10 kHz at 300 m .. ~300 Hz at 12 km
        for (int c = 0; c < 2; ++c) { q->air[c].clear(); q->air2[c].clear(); q->air[c].set(sr, fair, 0.6); q->air2[c].set(sr, fair * 1.4, 0.6); }
    }

    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float fs = (float)sr, bt = (float)n / (float)hostSr;
        gustT -= bt; if (gustT <= 0.0f) { gustT = 2.0f + 4.0f * uni(); gustTarget = 1.0f + wind * (1.4f * uni() - 0.4f); }
        gust += (1.0f - std::exp(-bt / 1.2f)) * (gustTarget - gust);
        const float Rmmh = 0.5f * std::pow(200.0f, std::clamp(strength, 0.0f, 1.0f));
        const float speed = 0.5f + 0.8f * std::clamp(rate, 0.0f, 1.0f);
        const float near_ = 1.0f - std::clamp(dist, 0.0f, 1.0f);
        const float g = std::max(0.05f, gust) * std::clamp(extMult, 0.25f, 4.0f);   // (x 1 exactly without the RPM pedal)
        // the field's layout and spectra: recomputed when a knob that shapes it moves (at most every ~20 ms)
        { const float k2[8] = { Rmmh, speed, density, surface, dist, width, wind, closest }; bool ch = false; for (int q = 0; q < 8; ++q) ch |= std::fabs(k2[q] - key[q]) > 1e-5f;
          if (ch && --keyWait <= 0) { std::copy(k2, k2 + 8, key); computeField(Rmmh, speed); keyWait = std::max(1, (int)(0.02 * hostSr / std::max<size_t>(1, n))); } }
        const double dropsPerSec = std::min(totalRate, kNearCap) * g;   // the near ones, one by one
        const double perSample = dropsPerSec / sr;
        const float fieldG = std::sqrt(g) * rainVol;
        // the ear's compression of the range: physically a 1 mm/h drizzle and a cloudburst differ by ~35 dB in power; heard (and on a
        // pedal) that is too much -- power is taken ~ rate^0.5 instead of ~ rate (the balance within one rain stays physical)
        const float levelComp = (float)std::clamp(0.5 * std::pow(std::max(totalRate, 10.0) / 1e4, -0.12), 0.03, 4.0);   // (v11: DENSITY is clearly heard: power ~ rate^0.76)                       // the gusts swell the field's rate: amplitude ~ sqrt(rate)
        // the run-off: water gathered on a solid surface babbles away as small bubbles; it builds up over a few seconds of rain
        const float wetTarget = std::min(1.0f, (float)std::pow(std::min(totalRate * g, 3000.0) / 3000.0, 0.5) * std::pow(Rmmh / 20.0f, 0.4f));
        wetness += (1.0f - std::exp(-bt / 4.0f)) * (wetTarget - wetness);
        if (surface != lastSurf) { lastSurf = surface; const float s = std::clamp(surface, 0.0f, 1.0f) * 3.0f;
            for (int k = 0; k < 4; ++k) wS[k] = std::max(0.0f, 1.0f - std::fabs(s - (float)k)); }
        const double runPerSample = (wS[2] + wS[3] + 0.48 * wS[1]) * wetness * 250.0 / sr;   // (leaves keep v6's lighter run-off)
        if (dist != lastDist) { lastDist = dist; const double fc = 20000.0 * std::pow(0.15, (double)std::clamp(dist, 0.0f, 1.0f));
            for (int c = 0; c < 2; ++c) air[c].set(sr, fc, 0.6); }
        const float windAmp = 0.03f * wind * wind * g;
        // T. DENSITY: 0 = never, then 0.2 .. 60 strikes a minute (one now and then .. a continuous storm), Poisson
// (v13) T. PERIOD: the average time between strikes. 0 = no thunder; then 10 minutes (left) .. 3 seconds (right), log.
        // Each wait is the period x a random factor 0.4 .. ~2.5 (a gamma-like spread: storms are irregular but not wildly so).
        const double period = thunder > 0.0f ? 600.0 * std::pow(3.0 / 600.0, (double)std::clamp(thunder, 0.0f, 1.0f)) : 0.0;
        if (thunder > 0.0f) { strikeWait = std::min(strikeWait, period * 1.5); strikeWait -= bt * std::clamp(extMult, 0.25f, 4.0f);
            if (strikeWait <= 0.0) { strike(); strikeWait = period * (0.4 + 0.6 * 0.5 * (expo() + expo())); } }
        else strikeWait = std::max(strikeWait, 3.0);
        const float wdt = std::clamp(width, 0.0f, 1.0f), space = 0.35f + 0.5f * (float)std::clamp(dist, 0.0f, 1.0f);
        const float runAmp = 0.025f * (0.3f + 0.7f * near_);
        const float nScale = std::sqrt(fs / 96000.0f);   // white noise through a fixed low-pass: the same level at any internal rate
        const float dry = 1.0f, wet = level;   // (v17) it only adds: the guitar passes untouched (no MIX)
        auto guard = [](float x) { const float a = std::fabs(x); if (a <= 0.7f) return x; const float o = 0.7f + 0.25f * std::tanh((a - 0.7f) / 0.25f); return x < 0 ? -o : o; };
        for (size_t i = 0; i < n; ++i) {
            for (int f = 0; f < F; ++f) {
                dropAcc += perSample;
                while (dropAcc >= 1.0) { dropAcc -= 1.0; drop(Rmmh, speed, near_); }
                if (dropAcc > 0.0 && uni() < 0.02f) dropAcc += (uni() - 0.5f) * 0.5;
                runAcc += runPerSample;
                while (runAcc >= 1.0) { runAcc -= 1.0; const float pan = 0.5f + (uni() - 0.5f) * wdt; earDl = pan > 0.5f ? (pan - 0.5f) * 0.0013f : 0.0f; earDr = pan < 0.5f ? (0.5f - pan) * 0.0013f : 0.0f;
                    addBubble(0.25f + 0.5f * uni() * uni(), runAmp * (0.4f + 0.6f * uni()), 0.0f, std::sqrt(1.0f - pan), std::sqrt(pan), 0.04f); }   // (v8: v5's run-off without the big low bubbles that squished)
                float ex[2] = { 0.0f, 0.0f }, fb[2] = { 0.0f, 0.0f };
                if (anyFar) { float a, c2; fieldNext(fEx, psdEx, a, c2); ex[0] = a * fieldG / std::max(1e-3f, rainVol); ex[1] = c2 * fieldG / std::max(1e-3f, rainVol);
                              fieldNext(fBub, psdBub, a, c2); fb[0] = a * fieldG / std::max(1e-3f, rainVol); fb[1] = c2 * fieldG / std::max(1e-3f, rainVol); }
                for (int k = 0; k < nPulses;) {
                    Pulse& p = pulses[k];
                    if (p.t < 0.0f) { p.t += 1.0f; ++k; continue; }
                    const float tl = p.t - p.dl, tr = p.t - p.dr;
                    if (tl >= 0.0f && tl < p.w) ex[0] += fsin(3.14159265f * tl / p.w + 1.5707963f) * p.a * p.gl;
                    if (tr >= 0.0f && tr < p.w) ex[1] += fsin(3.14159265f * tr / p.w + 1.5707963f) * p.a * p.gr;
                    if (++p.t >= p.end) pulses[k] = pulses[--nPulses]; else ++k;
                }
                float bl = fb[0], br = fb[1];
                for (int k = 0; k < nBubbles;) {
                    Bubble& bb = bubbles[k];
                    if (bb.wait > 0) { --bb.wait; ++k; continue; }
                    bb.ph += bb.w; if (bb.ph > 6.2831853f) bb.ph -= 6.2831853f;
                    const float s = bb.a * fsin(bb.ph); bl += s * bb.gl; br += s * bb.gr;
                    bb.a *= bb.k; bb.w *= bb.rise;
                    if (--bb.left <= 0.0f) bubbles[k] = bubbles[--nBubbles]; else ++k;
                }
                float y[2];
                for (int c = 0; c < 2; ++c) {
                    const float e = ex[c], click = clickHp[c].hpf(e);
                    const float hard = (wS[2] + wS[3]) > 0.0f ? clickLp2[c].lpf(clickLp[c].lpf(click)) : 0.0f;
                    float s = 0.0f;
                    if (wS[0] > 0.0f) s += wS[0] * click * 2.0f;
                    if (wS[1] > 0.0f) { const float soft = groundLp2[c].lpf(groundLp[c].lpf(e)) * 2.0f;
                                        s += wS[1] * (soft + click * 0.6f + thud[c].bpf(e) * 0.3f + 0.25f * (leaf[c][0].bpf(e) + leaf[c][1].bpf(e))); }
                    if (wS[2] > 0.0f) { float m = 0.0f; for (int k = 0; k < 6; ++k) m += pane[c][k].bpf(e) * (k < 3 ? 0.25f : 0.18f);
                                        s += wS[2] * (click * 1.6f + m); }
                    if (wS[3] > 0.0f) { float m = 0.0f; for (int k = 0; k < 6; ++k) m += tin[c][k].bpf(e) * (0.22f / (1.0f + 0.3f * k));
                                        s += wS[3] * (click * 1.2f + m); }
                    y[c] = s + (c == 0 ? bl : br);
                }
                for (int c = 0; c < 2; ++c) { float d = y[c]; for (auto& a : diff[c]) d = a.run(d); y[c] = y[c] + space * d; }
                const float mono = 0.5f * (y[0] + y[1]);
                float L = mono + wdt * (y[0] - mono) + windAmp * nScale * windF[0].bpf(noise());
                float R = mono + wdt * (y[1] - mono) + windAmp * nScale * windF[1].bpf(noise());
                L = air[0].lpf(L) * rainVol * levelComp; R = air[1].lpf(R) * rainVol * levelComp;
                float th[2] = { 0.0f, 0.0f }, el = 0.0f, er = 0.0f;
                // (v18) the whole thunder path sleeps when nothing is sounding: no strike, no wave, and the echoes rung out (14 s)
                if (thunderAwake > 0) { --thunderAwake;
                for (auto& q : st) {
                    if (!q.live) continue;
                    q.t += 1.0f / fs;
                    while (q.next < q.n && q.at[q.idx[q.next]] <= q.t) {   // the next N-waves arriving
                        const int k = q.idx[q.next++];
                        if (nWaves < kWaves) { Wave& w = waves[nWaves++]; w.t = 0; w.T = q.T[k] * fs; w.a = q.amp[k]; w.edge = std::max(1.0f, q.edge[k] * fs);
                            w.gl = std::sqrt(0.5f * (1.0f - 0.85f * q.pan[k])); w.gr = std::sqrt(0.5f * (1.0f + 0.85f * q.pan[k])); }
                    }
                    if (q.t > q.end && q.next >= q.n) q.live = false;
                }
                float tr[2] = { 0.0f, 0.0f };
                for (int k = 0; k < nWaves;) {   // each N-wave: up, a straight fall through zero, back (its fronts as steep as its distance allows)
                    Wave& w = waves[k];
                    const float x = w.t / w.T, u1 = std::min(1.0f, w.t / w.edge), u2 = std::min(1.0f, (w.T - w.t) / w.edge);
                    const float p = (1.0f - 2.0f * x) * u1 * u1 * (3.0f - 2.0f * u1) * u2 * u2 * (3.0f - 2.0f * u2) * w.a;
                    tr[0] += p * w.gl; tr[1] += p * w.gr;
                    if (++w.t >= w.T) waves[k] = waves[--nWaves]; else ++k;
                }
                // the air (one filter for all live strikes: the nearest's, i.e. the brightest -- they rarely overlap)
                { Strike* qa = nullptr; for (auto& q : st) if (q.live) { qa = &q; break; }
                  if (qa) for (int c = 0; c < 2; ++c) tr[c] = qa->air2[c].lpf(qa->air[c].lpf(tr[c])); }
                // the deep growl, swelling with the train's energy
                const float e = std::fabs(tr[0]) + std::fabs(tr[1]);
                growlEnv += (e > growlEnv ? 1.0f - std::exp(-1.0f / (0.03f * fs)) : 1.0f - std::exp(-1.0f / (0.35f * fs))) * (e - growlEnv);
                // (v16) the body: the train's own low end, reinforced -- no noise, no clipping (those were the "noisy" grit)
                for (int c = 0; c < 2; ++c) {
                    const float body = growlOut[c].lpf(growlLp2[c].lpf(growlLp[c].lpf(tr[c])));
                    th[c] = tHp[c].hpf(tr[c] * 26.0f + body * 36.0f);
                }
                // terrain echoes (at 1/8 rate)
                echoAcc[0] += th[0]; echoAcc[1] += th[1];
                if (++echoPh >= kEchoDec) { echoPh = 0;
                    echo[0][echoAt] = echoAcc[0] / kEchoDec; echo[1][echoAt] = echoAcc[1] / kEchoDec; echoAcc[0] = echoAcc[1] = 0.0f;
                    float a0 = 0.0f, a1 = 0.0f; for (int k = 0; k < 10; ++k) { const int i2 = (echoAt - tapD[k] + kEcho) % kEcho; if (k & 1) { a0 += tapG[k] * echo[1][i2]; a1 += tapG[k] * echo[0][i2]; } else { a0 += tapG[k] * echo[0][i2]; a1 += tapG[k] * echo[1][i2]; } }
                    echoPrev[0] = echoOut[0]; echoPrev[1] = echoOut[1]; echoOut[0] = a0; echoOut[1] = a1; echoAt = (echoAt + 1) % kEcho; }
                const float fr8 = (float)echoPh / kEchoDec;
                el = echoF2[0].lpf(echoF[0].lpf(echoPrev[0] + fr8 * (echoOut[0] - echoPrev[0]))); er = echoF2[1].lpf(echoF[1].lpf(echoPrev[1] + fr8 * (echoOut[1] - echoPrev[1]))); }
                float oL = L + (th[0] + el) * thunderVol, oR = R + (th[1] + er) * thunderVol;
                oL -= dc[0].lpf(oL); oR -= dc[1].lpf(oR);
                hiL[f] = oL; hiR[f] = oR;
            }
            // back to the host rate: the half-band cascade (only the rain; the guitar never left the host rate)
            const float oL = F > 1 ? down[0].downBlock(hiL) : hiL[0], oR = F > 1 ? down[1].downBlock(hiR) : hiR[0];
            b[2 * i] = b[2 * i] * dry + guard(oL) * wet; b[2 * i + 1] = b[2 * i + 1] * dry + guard(oR) * wet;
        }
    }
};

} // namespace pedals
