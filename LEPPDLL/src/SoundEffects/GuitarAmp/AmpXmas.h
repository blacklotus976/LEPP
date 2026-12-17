// AmpXmas.h -- the undertone pedal and the Christmas pedals.
//
//   UNDERTONE  adds the guitar's own sound an octave (and 1/3, 1/4, 1/5) below, polyphonic, by dividing the PHASE of each band of the
//              sound (the analytic signal of the band, our exact Hilbert pair) while keeping each band's own loudness: every partial k f
//              goes to k f / N, so the timbre is the guitar's, only lower. The dry sound passes untouched (it only ADDS).
//   BELLS      bells on what you play: a ring an octave up (the analytic signal squared: the Green Ringer's character, polyphonic) and
//              real struck bells at the note you pick (modal: handbell, church bell, celesta partial ratios).
//   SLEIGH     a sleigh-bell layer: Perry Cook's PhISEM model (random collisions of many little bells, five jittered resonances),
//              shaken by your picking, or trotting by itself at a tempo.
//   CROONER    the colours of the old Christmas records above each note: a 6th, a 7th, a 9th or a mix of them, parallel (bright) or in a key.
//   SNOWFALL   hold a note and a hidden voice walks down from it, root, major 7th, flat 7th, 6th (the line cliche of the old standards).
//   FROST      an icy shimmer: the shimmer reverb, bright and long, with sparkles (short grains two octaves up) falling into it.
#pragma once
#include "AmpCorePedals.h"
#include <complex>
#include <random>
#include "../SimdCompat.h"   // AVX2 intrinsics; a plain lane-by-lane stand-in when built without AVX2

namespace pedals {

// ── UNDERTONE ────────────────────────────────────────────────────────────────────
// Per band b (55 Hz .. 7 kHz; wide bands low, where chugs need speed, narrow high, where chords' partials crowd):
//   z_b = the band's analytic signal = A_b e^{i phi_b};  the undertone N of the band is A_b cos(phi_b / N), phi_b followed continuously.
// The division is done on the phase STEP of each sample (its exact angle, then divided by N and the result turned on), so there is no
// branch to choose and nothing to jump: the undertone follows bends, vibrato and slides as the string does. Everything is one
// structure of arrays over the bands (vectorised four bands at a time, double precision for the Hilbert's slow poles).
// ADD: how many undertones (1: an octave down; 2: + a twelfth down (f/3); 3: + two octaves down (f/4); 4: + f/5).
// ENVELOPE: 0 the undertones breathe exactly with the strings; up: they bloom slower and ring longer (a swell under the notes).
struct Undertone {
    // The bands are COMPLEX resonators: z <- (1 - r) x + r e^{i w} z, three times. A one-sided (complex) band filter passes the band's
    // positive frequencies only, so its output IS the band's analytic signal: its length is the band's loudness, its angle the band's phase.
    // Single precision, eight bands at a time (AVX): its error (1e-7) moves an undertone by less than a thousandth of a hertz.
    bool force = false;
    float on = 0, add = 0, level = 0.7f, envelope = 0.0f, tone = 1500.0f;   // ADD: 0 the octave .. 3 down to f/5 (a selector's position)
    double sr = 48000; int nb = 0, nbp = 0;
    static constexpr int kPad = 8;                                  // zeros before and after each array: a band's neighbours can always be read
    std::vector<float> pr, pi, g, z1r, z1i, z2r, z2i, z3r, z3i;    // per band: the pole r e^{iw}, the gain 1 - r, the three stages' states
    std::vector<float> lr, li, la, env, w[4][2], am, th;           // the band's last sample (for the phase step); envelopes; the divided phases
    float outGain = 2.0f;   // measured: a glide over the neck comes out at the input's level at LEVEL 1 (the bank's peak gain is 1, the weighting halves a note between bands)
    double lp = 0, lp2 = 0, lpA = 0.2, hp1 = 0, hp0 = 0, hpR = 0.997; float toneSet = -1;
    static constexpr double kWide = 2.0;   // three stages narrow the band; this keeps neighbouring bands crossing about -6 dB down
    float* P(std::vector<float>& v) { return v.data() + kPad; }
    void init(double s) {
        sr = s;
        // only up to 2 kHz: the undertones of the higher partials (1..3.5 kHz) sounded metallic; a natural undertone lives low.
        // Bands wide low (chugs need speed), narrow high (chords' partials crowd there).
        std::vector<double> fc, bw; const double lo = 55.0, hi = std::min(2000.0, s * 0.4);
        for (double f = lo; f < hi; ) { const double po = 3.5 + 10.5 * std::log2(f / lo) / std::log2(hi / lo); fc.push_back(f); bw.push_back(f * (std::pow(2.0, 0.5 / po) - std::pow(2.0, -0.5 / po))); f *= std::pow(2.0, 1.0 / po); }
        nb = (int)fc.size(); nbp = (nb + 7) & ~7;
        auto z = [&](std::vector<float>& v, float x = 0.0f) { v.assign((size_t)(nbp + 2 * kPad), 0.0f); std::fill(v.begin() + kPad, v.begin() + kPad + nbp, x); };
        z(pr); z(pi); z(g); z(z1r); z(z1i); z(z2r); z(z2i); z(z3r); z(z3i); z(lr); z(li); z(la); z(env); z(am); z(th);
        for (int k = 0; k < 4; ++k) { z(w[k][0], 1.0f); z(w[k][1]); }
        for (int b = 0; b < nb; ++b) {
            const double r = std::exp(-3.141592653589793 * bw[(size_t)b] * kWide / s), wv = 2 * 3.141592653589793 * fc[(size_t)b] / s;
            P(pr)[b] = (float)(r * std::cos(wv)); P(pi)[b] = (float)(r * std::sin(wv)); P(g)[b] = (float)(1.0 - r);
        }
        hpR = 1.0 - 2 * 3.141592653589793 * 22.0 / s; toneSet = -1;
        reset();
    }
    void reset() {
        for (auto* v : { &z1r, &z1i, &z2r, &z2i, &z3r, &z3i, &lr, &li, &la, &env, &am, &th }) std::fill(v->begin(), v->end(), 0.0f);
        for (int k = 0; k < 4; ++k) { std::fill(w[k][0].begin() + kPad, w[k][0].begin() + kPad + nbp, 1.0f); std::fill(w[k][1].begin(), w[k][1].end(), 0.0f); }
        lp = lp2 = hp0 = hp1 = 0;
    }
    void process(float* buf, size_t n) {
        if (on < 0.5f && !force) return;
        if (tone != toneSet) { lpA = 1.0 - std::exp(-2 * 3.141592653589793 * std::clamp((double)tone, 200.0, sr * 0.45) / sr); toneSet = tone; }
        const int N = std::clamp((int)std::lround(add), 0, 3) + 1;
        static const float gN[4] = { 1.0f, 0.75f, 0.6f, 0.5f };   // the octave the strongest; each further undertone a little softer
        const double e2 = (double)envelope * envelope;
        // the level of each band glides at least 3 ms up and 40 ms down (a hand-over between two bands must not flutter); ENVELOPE slows it further
        const __m256 atk = _mm256_set1_ps((float)(1.0 - std::exp(-1.0 / ((0.003 + 0.35 * e2) * sr)))), rel = _mm256_set1_ps((float)(1.0 - std::exp(-1.0 / ((0.04 + 2.5 * e2) * sr))));
        const double lev = (double)level * outGain;
        float* PR = P(pr); float* PI = P(pi); float* G = P(g); float* Z1R = P(z1r); float* Z1I = P(z1i); float* Z2R = P(z2r); float* Z2I = P(z2i); float* Z3R = P(z3r); float* Z3I = P(z3i);
        float* LR = P(lr); float* LI = P(li); float* LA = P(la); float* EN = P(env); float* AM = P(am); float* TH = P(th);
        float* WR[4]; float* WI[4]; for (int q = 0; q < 4; ++q) { WR[q] = P(w[q][0]); WI[q] = P(w[q][1]); }
        const __m256 one = _mm256_set1_ps(1.0f), tiny = _mm256_set1_ps(1e-30f), half = _mm256_set1_ps(0.5f), threeHalf = _mm256_set1_ps(1.5f);
        const auto stage = [](__m256 gv, __m256 prv, __m256 piv, __m256 xr, __m256 xi, float* SR, float* SI, int b, __m256& orr, __m256& oi) {
            const __m256 ar = _mm256_loadu_ps(SR + b), ai = _mm256_loadu_ps(SI + b);
            orr = _mm256_fmadd_ps(gv, xr, _mm256_fmsub_ps(prv, ar, _mm256_mul_ps(piv, ai))); oi = _mm256_fmadd_ps(gv, xi, _mm256_fmadd_ps(prv, ai, _mm256_mul_ps(piv, ar)));
            _mm256_storeu_ps(SR + b, orr); _mm256_storeu_ps(SI + b, oi); };
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (buf[2 * i] + buf[2 * i + 1]);
            const __m256 xv = _mm256_set1_ps(x), zero = _mm256_setzero_ps();
            // 1. the bands, and each band's phase step: d = z conj(z_last), theta = 2 atan(Im d / (|d| + Re d)), |d| = A A_last (no root needed);
            //    atan by halving the argument once (|t| <= 0.27) and its series to t^11 (error under 1e-7 rad, single precision's own)
            for (int b = 0; b < nbp; b += 8) {
                const __m256 prv = _mm256_loadu_ps(PR + b), piv = _mm256_loadu_ps(PI + b), gv = _mm256_loadu_ps(G + b);
                __m256 r1, i1, r2, i2, zr, zi;
                stage(gv, prv, piv, xv, zero, Z1R, Z1I, b, r1, i1); stage(gv, prv, piv, r1, i1, Z2R, Z2I, b, r2, i2); stage(gv, prv, piv, r2, i2, Z3R, Z3I, b, zr, zi);
                const __m256 A = _mm256_sqrt_ps(_mm256_fmadd_ps(zr, zr, _mm256_mul_ps(zi, zi)));
                const __m256 cr = _mm256_loadu_ps(LR + b), ci = _mm256_loadu_ps(LI + b), Al = _mm256_loadu_ps(LA + b);
                const __m256 dr = _mm256_fmadd_ps(zr, cr, _mm256_mul_ps(zi, ci)), di = _mm256_fmsub_ps(zi, cr, _mm256_mul_ps(zr, ci));
                _mm256_storeu_ps(LR + b, zr); _mm256_storeu_ps(LI + b, zi); _mm256_storeu_ps(LA + b, A); _mm256_storeu_ps(AM + b, A);
                __m256 t = _mm256_div_ps(di, _mm256_max_ps(tiny, _mm256_fmadd_ps(A, Al, dr)));   // tan(theta / 2); a silent band: 0 (its phases wait)
                t = _mm256_min_ps(_mm256_set1_ps(1e6f), _mm256_max_ps(_mm256_set1_ps(-1e6f), t));
                t = _mm256_div_ps(t, _mm256_add_ps(one, _mm256_sqrt_ps(_mm256_fmadd_ps(t, t, one))));   // tan(theta / 4)
                const __m256 t2 = _mm256_mul_ps(t, t);
                __m256 sr2 = _mm256_set1_ps(1.0f / 11);
                for (const float d : { 9.0f, 7.0f, 5.0f, 3.0f }) sr2 = _mm256_fnmadd_ps(t2, sr2, _mm256_set1_ps(1.0f / d));
                sr2 = _mm256_fnmadd_ps(t2, sr2, one);
                _mm256_storeu_ps(TH + b, _mm256_mul_ps(_mm256_set1_ps(4.0f), _mm256_mul_ps(t, sr2)));   // theta = 4 atan(tan(theta / 4))
            }
            // 2. the divided phases: each undertone's unit phasor turned by theta / N (sin, cos by their series; |theta / N| <= pi / 2)
            for (int q = 0; q < N; ++q) {
                float* wr0 = WR[q]; float* wi0 = WI[q]; const __m256 invN = _mm256_set1_ps(1.0f / (float)(q + 2));
                for (int b = 0; b < nbp; b += 8) {
                    const __m256 x1 = _mm256_mul_ps(_mm256_loadu_ps(TH + b), invN), x2 = _mm256_mul_ps(x1, x1);
                    __m256 sn = one; for (const float d : { 110.0f, 72.0f, 42.0f, 20.0f, 6.0f }) sn = _mm256_fnmadd_ps(_mm256_mul_ps(x2, _mm256_set1_ps(1.0f / d)), sn, one);
                    sn = _mm256_mul_ps(x1, sn);
                    __m256 cs = one; for (const float d : { 132.0f, 90.0f, 56.0f, 30.0f, 12.0f, 2.0f }) cs = _mm256_fnmadd_ps(_mm256_mul_ps(x2, _mm256_set1_ps(1.0f / d)), cs, one);
                    const __m256 wr = _mm256_loadu_ps(wr0 + b), wi = _mm256_loadu_ps(wi0 + b);
                    const __m256 r2 = _mm256_fmsub_ps(wr, cs, _mm256_mul_ps(wi, sn)), i2 = _mm256_fmadd_ps(wr, sn, _mm256_mul_ps(wi, cs));
                    const __m256 gg = _mm256_fnmadd_ps(half, _mm256_fmadd_ps(r2, r2, _mm256_mul_ps(i2, i2)), threeHalf);   // back onto the unit circle
                    _mm256_storeu_ps(wr0 + b, _mm256_mul_ps(r2, gg)); _mm256_storeu_ps(wi0 + b, _mm256_mul_ps(i2, gg));
                }
            }
            // 3. who carries each note: each band weighted by how much it DOMINATES its neighbours (shares in power, so that two bands holding
            //    one note, 90 degrees apart in the octave, add up to it), with the note's whole loudness over the neighbourhood
            __m256 acc8 = _mm256_setzero_ps();
            for (int b = 0; b < nbp; b += 8) {
                const __m256 a0 = _mm256_loadu_ps(AM + b), am0 = _mm256_loadu_ps(AM + b - 1), ap = _mm256_loadu_ps(AM + b + 1);   // the pads are zeros
                const __m256 p0 = _mm256_mul_ps(a0, a0), pm = _mm256_mul_ps(am0, am0), pp = _mm256_mul_ps(ap, ap), q0 = _mm256_mul_ps(p0, p0);
                const __m256 qd = _mm256_fmadd_ps(pm, pm, _mm256_fmadd_ps(pp, pp, q0));
                const __m256 loud = _mm256_sqrt_ps(_mm256_div_ps(_mm256_mul_ps(_mm256_add_ps(p0, _mm256_add_ps(pm, pp)), q0), _mm256_max_ps(qd, _mm256_set1_ps(1e-35f))));
                __m256 e = _mm256_loadu_ps(EN + b);
                e = _mm256_fmadd_ps(_mm256_blendv_ps(rel, atk, _mm256_cmp_ps(loud, e, _CMP_GT_OQ)), _mm256_sub_ps(loud, e), e);
                _mm256_storeu_ps(EN + b, e);
                __m256 s = _mm256_mul_ps(_mm256_set1_ps(gN[0]), _mm256_loadu_ps(WR[0] + b));
                for (int q = 1; q < N; ++q) s = _mm256_fmadd_ps(_mm256_set1_ps(gN[q]), _mm256_loadu_ps(WR[q] + b), s);
                acc8 = _mm256_fmadd_ps(e, s, acc8);
            }
            const __m128 h4 = _mm_add_ps(_mm256_castps256_ps128(acc8), _mm256_extractf128_ps(acc8, 1)), h2 = _mm_add_ps(h4, _mm_movehl_ps(h4, h4));
            const double sum = (double)_mm_cvtss_f32(_mm_add_ss(h2, _mm_shuffle_ps(h2, h2, 1)));
            // 4. the undertones: no DC (a 22 Hz high-pass), TONE (12 dB an octave), level; ADDED to the guitar, which passes untouched
            const double hpo = sum - hp0 + hpR * hp1; hp0 = sum; hp1 = std::fabs(hpo) < 1e-30 ? 0.0 : hpo;
            lp += lpA * (hp1 - lp); lp2 += lpA * (lp - lp2);
            const float u = (float)(lp2 * lev);
            buf[2 * i] += u; buf[2 * i + 1] += u;
        }
    }
};

// ── BELLS ─────────────────────────────────────────────────────────────────────
// RING: the analytic signal squared (z^2 / |z|): every note an octave up, with the sum and difference tones of a chord (the Green Ringer's
// clangy, bell-like octave; the MAS Holiday Bell is a Green Ringer). A 250 Hz high-pass in front keeps it a chime, not a rumble.
// BELL: on each pick, real bells at the note's pitch: struck modal partials (resonators that ring and decay, the higher the faster).
//   Handbell (English, tuned twelfth): 1, 3, 5.04, 6.8   Church bell: hum 0.5, prime 1, tierce 1.2, quint 1.5, nominal 2, 2.5, 2.67, 3
//   Celesta / glockenspiel (a free bar): 1, 2.76, 5.40, 8.93
struct Bells {
    bool force = false;
    float on = 0, ring = 0.4f, bell = 0.6f, type = 0, decay = 4.0f, bright = 0.6f;   // DECAY: seconds to ring out (-60 dB)
    double sr = 48000; Hilbert hb; Bq hpRing; float dRing = 0; Tuner track;
    const float* keyIn = nullptr;   // the side-chain (the clean guitar, when the host gives it): the picks and the pitch are found in it
    float envF = 0, envS = 0, armVel = 0, lastHz = 0; int hold = 0, armed = 0;   // a pick ARMS a strike; it rings once the tracker has the note (it needs 10..30 ms)
    float strikeMode = 1.0f;   // (2026-12-15) STRIKE: 1 Exact (a fresh pedal): the bell waits for the first pitch reading taken 30 ms or more after the pick
                               // and rings at it; 0 Quick (saved presets): after 40 ms it rang at whatever the tracker held, which (one reading in 50 ms,
                               // the median of three) was often the PREVIOUS note: E4 rang over a new low E, and which notes depended on the rate
    int readsAtPick = 0, pickAge = 0;
    struct Mode { double c = 0, s = 0, rr = 0, cosw = 1, sinw = 0; };
    static constexpr int kVoices = 4, kModes = 8; Mode m[kVoices][kModes]; int nextV = 0;
    void init(double s) { sr = s; hb.init(s); hpRing = Bq{}; hpRing.highPass(s, 250.0, 0.707); track.init(s); track.on = 1; track.out = 0; track.display = false; reset(); }
    void reset() { hb.reset(); hpRing.reset(); track.reset(); envF = envS = 0; hold = 0; dRing = 0; for (auto& v : m) for (auto& q : v) q = Mode{}; }
    void strike(float hz, float vel) {
        static const double ratio[3][kModes] = { { 1, 3, 5.04, 6.8, 0, 0, 0, 0 }, { 0.5, 1, 1.2, 1.5, 2, 2.5, 2.67, 3 }, { 1, 2.76, 5.40, 8.93, 0, 0, 0, 0 } };
        static const double amp[3][kModes] = { { 1, 0.55, 0.25, 0.12, 0, 0, 0, 0 }, { 0.35, 0.6, 0.45, 0.3, 1.0, 0.25, 0.2, 0.15 }, { 1, 0.35, 0.15, 0.06, 0, 0, 0, 0 } };
        const int t = std::clamp((int)std::lround(type), 0, 2); Mode* v = m[nextV]; nextV = (nextV + 1) % kVoices;
        const double base = hz * (t == 1 ? 1.0 : 2.0);   // an octave up (the church bell's nominal sits an octave over the prime already)
        for (int k = 0; k < kModes; ++k) {
            const double f = base * ratio[t][k];
            if (ratio[t][k] <= 0 || f > sr * 0.45) { v[k] = Mode{}; continue; }
            const double w = 2 * 3.141592653589793 * f / sr, T = std::max(0.01, (double)decay / 6.9078 * std::pow(ratio[t][k] / ratio[t][t == 1 ? 1 : 0], -0.7)), a = amp[t][k] * std::pow(ratio[t][k], (double)bright - 0.6);
            v[k].cosw = std::cos(w); v[k].sinw = std::sin(w); v[k].rr = std::exp(-1.0 / (T * sr)); v[k].c = 0; v[k].s = a * vel;   // a phasor started at the strike, ringing down
        }
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float* d = keyIn ? keyIn : b;
        track.process(const_cast<float*>(d), n);   // reads only
        const float aF = 1.0f - std::exp(-1.0f / (0.002f * (float)sr)), aS = 1.0f - std::exp(-1.0f / (0.06f * (float)sr));
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            // the pick: a fast envelope jumping well above the slow one (in the key: the clean guitar)
            const float ax = std::fabs(0.5f * (d[2 * i] + d[2 * i + 1])); envF += aF * (ax - envF); envS += aS * (ax - envS);
            if (hold > 0) --hold;
            else if (envF > 0.01f && envF > 2.2f * envS + 0.002f) { armed = (int)((strikeMode > 0.5f ? 0.16 : 0.08) * sr); armVel = std::min(1.0f, std::sqrt(envF * 10.0f)); /* a normal pick rings out; a hard one is louder, not much louder */ lastHz = track.hz.load(); hold = (int)(0.06 * sr); readsAtPick = track.reads.load(); pickAge = 0; }
            if (armed > 0 && strikeMode > 0.5f) {   // EXACT: the first reading whose window starts after the pick's own first 30 ms
                --armed; ++pickAge; const int rd = track.reads.load();
                if (pickAge < (int)(0.03 * sr)) readsAtPick = rd;
                else if (rd != readsAtPick) { const float hz = track.raw.load(); if (hz > 50.0f && hz < 1600.0f) { strike(hz, armVel); armed = 0; } else readsAtPick = rd; }
            }
            else if (armed > 0) {   // strike when the tracker has a note that is not the one before the pick (or after 40 ms on the same note: a repeated note)
                --armed; const float hz = track.hz.load();
                if (hz > 50.0f && hz < 1600.0f && (std::fabs(hz - lastHz) > 0.01f * hz || armed < (int)(0.04 * sr))) { strike(hz, armVel); armed = 0; }
            }
            // the ring: z^2 / |z| (the octave, polyphonic, with a chord's intermodulation)
            float re, im; hb.process(hpRing.process(x), re, im);
            const float a = std::sqrt(re * re + im * im), r2 = a > 1e-9f ? (re * re - im * im) / a : 0.0f;
            // the bells
            double bs = 0;
            for (auto& v : m) for (auto& q : v) { if (q.rr == 0) continue; const double c2 = (q.c * q.cosw - q.s * q.sinw) * q.rr, s2 = (q.c * q.sinw + q.s * q.cosw) * q.rr; q.c = c2; q.s = s2; bs += s2; if (std::fabs(c2) + std::fabs(s2) < 1e-7) q.rr = 0; }
            const float add = r2 * ring * 1.2f + (float)bs * bell * 0.5f;
            b[2 * i] += add; b[2 * i + 1] += add;
        }
    }
};

// ── SLEIGH ─────────────────────────────────────────────────────────────────────
// PhISEM (Cook 1997; the STK's "sleighbells"): the shaking puts energy in; it leaks away (system decay); while it lasts, each of
// 32 little bells collides at random, each collision a burst of noise through five resonances (2.5, 5.3, 6.5, 8.3, 9.8 kHz) whose
// centres are jittered at every collision (no two jingles alike). MODE: shaken by your picking; trotting by itself (the sleigh-ride
// rhythm: two quavers and a crotchet, accented); or both.
struct Sleigh {
    bool force = false;
    float on = 0, mode = 0, shake = 0.6f, tempo = 120.0f, tone = 0.5f, level = 0.5f;
    double sr = 48000, E = 0, snd = 0, sysDec = 0.9994, sndDec = 0.97, prob = 0; double beat = 0;
    double rr[5] = {}, c1[5] = {}, c2[5] = {}, y1[5] = {}, y2[5] = {}, gn[5] = { 1, 1, 1, 1, 1 }; std::mt19937 rng{ 1225u }; std::uniform_real_distribution<double> U{ 0.0, 1.0 };
    float envF = 0, envS = 0, bandEnv = 0; int hold = 0, answer = 0; double answerE = 0; const float* keyIn = nullptr;   // the side-chain: the picks are found in the clean guitar
    void init(double s) { sr = s; const double k = 22050.0 / s; sysDec = std::pow(0.9994, k); sndDec = std::pow(0.97, k); prob = 32.0 / 1024.0 * k; for (int j = 0; j < 5; ++j) rr[j] = std::pow(0.999, k); reset(); retune(); }
    void reset() { E = snd = 0; beat = 0; envF = envS = 0; bandEnv = 0; hold = 0; for (int j = 0; j < 5; ++j) y1[j] = y2[j] = 0; }
    void retune() {
        static const double f0[5] = { 2500, 5300, 6500, 8300, 9800 };
        const double sc = 0.7 + 0.6 * tone;
        for (int j = 0; j < 5; ++j) { const double f = std::min(sr * 0.45, f0[j] * sc * (1.0 + 0.04 * (U(rng) - 0.5))); c1[j] = 2 * rr[j] * std::cos(2 * 3.141592653589793 * f / sr); c2[j] = -rr[j] * rr[j];
                                      gn[j] = sr == 48000.0 ? 1.0 : std::sqrt(noiseGain(std::pow(0.999, 22050.0 / 48000.0), f / 48000.0) / noiseGain(rr[j], f / sr)); }
    }
    // (2026-12-15) a two-pole resonance fed white noise puts out a power that grows with the rate (~ rate^3 for the same Hz and bandwidth:
    // the jingle was +18 dB in its band at 192 kHz): each resonance is scaled to its 48 kHz power (48 kHz itself untouched, bit for bit)
    static double noiseGain(double r, double fn) { const double r2 = r * r, cs = std::cos(2.0 * 3.141592653589793 * fn); return (1.0 + r2) / ((1.0 - r2) * ((1.0 + r2) * (1.0 + r2) - 4.0 * r2 * cs * cs)); }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const int md = std::clamp((int)std::lround(mode), 0, 2);
        const float aF = 1.0f - std::exp(-1.0f / (0.002f * (float)sr)), aS = 1.0f - std::exp(-1.0f / (0.06f * (float)sr));
        const double step = std::clamp((double)tempo, 40.0, 240.0) / 60.0 * 2.0 / sr;   // in quavers
        for (size_t i = 0; i < n; ++i) {
            const float* d = keyIn ? keyIn : b;
            const float ax = std::fabs(0.5f * (d[2 * i] + d[2 * i + 1]));
            envF += aF * (ax - envF); envS += aS * (ax - envS);
            if (md != 1) { if (hold > 0) --hold; else if (envF > 0.01f && envF > 2.2f * envS + 0.002f) { const double hit = shake * std::min(1.0, (double)envF * 5.0); E += hit; hold = (int)(0.05 * sr);
                               if (md == 0) { answer = (int)(30.0 / std::clamp((double)tempo, 40.0, 240.0) * sr); answerE = hit * 0.55; } } }   // PICKING: TEMPO answers each pick a quaver later
            if (answer > 0 && --answer == 0) E += answerE;
            if (md != 0) {   // the trot: | jin-gle JING | jin-gle JING | (quaver, quaver, crotchet)
                const double prev = beat; beat += step; if (beat >= 4.0) beat -= 4.0;
                for (const double at : { 0.0, 1.0, 2.0 }) if ((prev < at && beat >= at) || (prev > beat && at == 0.0)) E += shake * (at == 2.0 ? 1.0 : 0.6);
            }
            E *= sysDec;
            if (U(rng) < prob && E > 1e-4) { snd += E * 0.6; retune(); }   // a collision: louder the more shaking is left; new centres
            const double ex = snd * (2.0 * U(rng) - 1.0); snd *= sndDec;
            double o = 0; for (int j = 0; j < 5; ++j) { const double y = ex + c1[j] * y1[j] + c2[j] * y2[j]; y2[j] = y1[j]; y1[j] = y; o += y * gn[j]; }
            // the jingle sits at a level relative to the music it is added to (a clean guitar, or a loud amp after it), like a player in the band
            bandEnv += (1.0f - std::exp(-1.0f / (0.3f * (float)sr))) * (std::fabs(0.5f * (b[2 * i] + b[2 * i + 1])) - bandEnv);
            const float rel = std::clamp(bandEnv * 6.0f, 0.5f, 6.0f);
            const float add = (float)(o * 0.032 * level) * rel;   // +18 dB: it sat 38-40 dB under the guitar after the amp (inaudible); now in the mix
            b[2 * i] += add * 0.9f; b[2 * i + 1] += add * 1.1f;   // a little to one side, as a percussionist would stand
        }
    }
};

// ── CROONER ────────────────────────────────────────────────────────────────────
// Adds the colours of the old Christmas records above each note you play: a 6th, a 7th, a 9th, or any combination (up to three voices).
// COLOR: 6 / 7 / 9 / 6+9 / 7+9 / 6+7 / 6+7+9 / Triads (3rd + 5th).
// MODE: PARALLEL (the default): the same bright intervals on every note (a major 6th, a major 7th, a major 9th): a lush, shining pad that
//       never turns dark; IN KEY: the intervals of KEY's major scale above the note (truer to the harmony, but the 7ths of the 2nd, 3rd and
//       6th degrees are minor: that was the "dark" sound).
struct Crooner {
    bool force = false;
    float on = 0, key = 12, color = 0, mode = 0, mix = 0.45f, warmth = 0.3f;   // KEY 12 = Any
    Tuner track; PitchShift ps[3]; double sr = 48000; float sv[3] = {}, tv[3] = {}; int nv = 1; Osc lfo; const float* keyIn = nullptr;   // the side-chain: the pitch from the clean guitar
    void init(double s) { sr = s; for (auto& p : ps) p.init(s); track.init(s); track.on = 1; track.out = 0; track.display = false; lfo.set(s, 0.7f); lfo.reset(); }
    void reset() { for (auto& p : ps) p.reset(); track.reset(); }
    void aim(float hz) {
        // which colours: bits 1 = 6th, 2 = 7th, 4 = 9th (Triads is its own)
        static const int sets[8] = { 1, 2, 4, 1 | 4, 2 | 4, 1 | 2, 1 | 2 | 4, 0 };
        const int c = std::clamp((int)std::lround(color), 0, 7);
        int iv[3] = {}; nv = 0;
        static const int scaleSet[12] = { 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1 };   // the major scale's pitch classes
        const int kk = std::clamp((int)std::lround(key), 0, 12);
        if (std::clamp((int)std::lround(mode), 0, 1) == 0) {   // PARALLEL: major 6th, major 7th, major 9th
            if (c == 7) { iv[nv++] = 4; iv[nv++] = 7; }
            else { if (sets[c] & 1) iv[nv++] = 9; if (sets[c] & 2) iv[nv++] = 11; if (sets[c] & 4) iv[nv++] = 14; }
            if (kk < 12) {   // a KEY chosen: a voice that would clash with it moves a semitone down into it (a smart parallel)
                const int note = (int)std::lround(69.0f + 12.0f * std::log2(hz / 440.0f));
                for (int v = 0; v < nv; ++v) { const int pc = ((note + iv[v] - kk) % 12 + 12) % 12; if (!scaleSet[pc]) iv[v] -= 1; }
            }
        } else {                                                // IN KEY: the scale's own steps above the note
            static const int scale[7] = { 0, 2, 4, 5, 7, 9, 11 };
            const float m = 69.0f + 12.0f * std::log2(hz / 440.0f); const int note = (int)std::lround(m);
            const int pc = ((note - (kk == 12 ? 0 : kk)) % 12 + 12) % 12;   // In key with Any: C
            int deg = 0; for (int d = 0; d < 7; ++d) if (scale[d] <= pc) deg = d;
            auto up = [&](int steps) { const int d2 = deg + steps; return scale[d2 % 7] + 12 * (d2 / 7) - scale[deg]; };
            if (c == 7) { iv[nv++] = up(2); iv[nv++] = up(4); }
            else { if (sets[c] & 1) iv[nv++] = up(5); if (sets[c] & 2) iv[nv++] = up(6); if (sets[c] & 4) iv[nv++] = up(8); }
        }
        for (int v = 0; v < 3; ++v) tv[v] = v < nv ? (float)iv[v] : tv[v];
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        track.process(const_cast<float*>(keyIn ? keyIn : b), n);
        const float hz = track.hz.load();
        if (hz > 50.0f && hz < 1600.0f) { aim(hz); const float per = (float)(sr / hz); for (auto& p : ps) p.setPeriod(per); }
        const float k = 1.0f - std::exp(-1.0f / (0.015f * (float)sr) * (float)n);   // a glide of 15 ms between harmonies: no step
        for (int v = 0; v < 3; ++v) sv[v] += k * (tv[v] - sv[v]);
        lfo.tick(); const float det = warmth * 0.08f * (float)lfo.s;                 // WARMTH: the voices breathe a few cents apart
        for (int v = 0; v < 3; ++v) ps[v].setSemis(sv[v] + (v == 1 ? -det : det));
        const float g = nv > 0 ? 1.0f / std::sqrt((float)nv) : 0.0f;                // more voices, each softer: the blend stays put
        static const float panL[3] = { 0.6f, 0.4f, 0.5f };
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            float L = 0, R = 0;
            for (int v = 0; v < nv; ++v) { const float h = ps[v].process(x) * g; L += h * panL[v]; R += h * (1.0f - panL[v]); }
            for (int v = nv; v < 3; ++v) ps[v].process(x);                            // the unused voices keep their place (no jump when they come in)
            b[2 * i] += L * mix * 1.6f; b[2 * i + 1] += R * mix * 1.6f;
        }
    }
};

// ── SNOWFALL ───────────────────────────────────────────────────────────────────
// Hold a note: when it has stayed on one pitch for a moment, a hidden voice appears on it and walks, one step every RATE, down the
// line cliche (root, major 7th, flat 7th, 6th) or up (5th, sharp 5th, 6th, sharp 5th), and stays on the last step while you hold.
// A new note (a pick, or the pitch moving) and it fades away and waits for the next long one.
struct Snowfall {
    bool force = false;
    float on = 0, rate = 600.0f, mix = 0.5f, octave = 1, pattern = 0;
    Tuner track; PitchShift ps; double sr = 48000; float lastHz = 0, gain = 0, semis = 0; double since = 0; int step = -1; float envF = 0, envS = 0; const float* keyIn = nullptr;
    void init(double s) { sr = s; ps.init(s); track.init(s); track.on = 1; track.out = 0; track.display = false; }
    void reset() { ps.reset(); track.reset(); lastHz = 0; gain = 0; since = 0; step = -1; envF = envS = 0; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float* d = keyIn ? keyIn : b;   // the side-chain: the held note is found in the clean guitar
        track.process(const_cast<float*>(d), n);
        static const float line[2][4] = { { 0, -1, -2, -3 }, { 7, 8, 9, 8 } };
        const float hz = track.hz.load(); bool fresh = false;
        float pk = 0; for (size_t i = 0; i < n; ++i) pk = std::max(pk, std::fabs(0.5f * (d[2 * i] + d[2 * i + 1])));
        const float aF = 1.0f - std::exp(-(float)n / (0.004f * (float)sr)), aS = 1.0f - std::exp(-(float)n / (0.15f * (float)sr));
        envF += aF * (pk - envF); envS += aS * (pk - envS);
        if (envF > 2.0f * envS + 0.003f) fresh = true;                                                  // a new pick
        if (hz > 50.0f && lastHz > 0.0f && std::fabs(12.0f * std::log2(hz / lastHz)) > 0.4f) fresh = true;   // the pitch moved
        if (hz > 50.0f) lastHz = hz;
        if (fresh || envF < 0.004f) { since = 0; step = -1; }
        else { since += (double)n / sr; const int s = since < 0.35 ? -1 : std::min(3, (int)((since - 0.35) / (std::max(80.0f, rate) * 0.001f))); step = s; }
        const float target = step >= 0 ? 1.0f : 0.0f; const float gk = 1.0f - std::exp(-(float)n / ((target > gain ? 0.08f : 0.03f) * (float)sr)); gain += gk * (target - gain);
        if (step >= 0) semis = line[std::clamp((int)std::lround(pattern), 0, 1)][step] + 12.0f * (std::clamp((int)std::lround(octave), 0, 2) - 1);
        if (lastHz > 50.0f) ps.setPeriod((float)(sr / lastHz));
        ps.setSemis(semis);
        for (size_t i = 0; i < n; ++i) { const float x = 0.5f * (b[2 * i] + b[2 * i + 1]); const float v = ps.process(x) * gain * mix; b[2 * i] += v * 0.8f; b[2 * i + 1] += v * 1.2f; }
    }
};

// ── FROST ──────────────────────────────────────────────────────────────────────
// The shimmer reverb tuned icy (bright, an octave up, long), with SPARKLE: short grains of the playing two octaves up, at random moments,
// high-passed, falling into the reverb like snow catching the light. CHILL: how bright the ice is.
struct Frost {
    bool force = false;
    float on = 0, decay = 0.85f, sparkle = 0.5f, chill = 0.6f, mix = 0.45f, sparkVol = 1.0f;   // SPARK VOL: the sparkles' own volume
    Shimmer sh; PitchShift up2; Bq hp; double sr = 48000; std::mt19937 rng{ 2512u }; std::uniform_real_distribution<float> U{ 0.0f, 1.0f };
    float gPos = 1.0f, gLen = 1.0f; std::vector<float> tmp;
    void init(double s) { sr = s; sh.init(s); up2.init(s); up2.setSemis(24); hp = Bq{}; hp.highPass(s, 1800.0, 0.707); tmp.assign(8192, 0.0f); }
    void reset() { sh.reset(); up2.reset(); hp.reset(); gPos = gLen = 1.0f; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        sh.on = 1; sh.decay = decay; sh.amount = 0.55f; sh.mix = mix * 1.4f; sh.tone = 3000.0f + 9000.0f * chill; sh.shift = 12;
        const float rate = 2.0f + 14.0f * sparkle;   // grains a second
        for (size_t at = 0; at < n; at += 4096) {
            const size_t m = std::min<size_t>(4096, n - at); float* bb = b + 2 * at;
            for (size_t i = 0; i < m; ++i) {   // the sparkles, added before the reverb so they ring in it
                const float x = 0.5f * (bb[2 * i] + bb[2 * i + 1]);
                const float g2 = up2.process(x);
                if (gPos >= gLen && U(rng) < rate / (float)sr) { gPos = 0; gLen = (float)sr * (0.03f + 0.05f * U(rng)); }
                float e = 0; if (gPos < gLen) { const float t = gPos / gLen; e = std::sin(3.14159265f * t); e *= e; gPos += 1.0f; }
                const float sp = hp.process(g2 * e) * sparkle * 2.0f * sparkVol;   // (2026-12-04: was 0.9, too faint to hear: +7 dB)
                tmp[i] = sp; bb[2 * i] += sp * 0.3f; bb[2 * i + 1] += sp * 0.3f;
            }
            sh.process(bb, m);
        }
    }
};

} // namespace pedals
