// AmpPedals3.h -- the fundamentals that were missing: AUTO-PAN, LOOPER, BBD DELAY, OPTO COMPRESSOR, PHASE (a dedicated phase-pedal model) and the SPRING reverb tank.
// Same conventions as AmpPedals.h/AmpPedals2.h: knobs are plain floats the amp's screen points at, init() allocates, process() never allocates, buffers are interleaved stereo.
// Where a paper gives the structure but its constants are not in front of me, the structure is the paper's and the constants are named below as MINE.
#pragma once
#include "AmpPedals2.h"

namespace pedals {

// ── AUTO-PAN ─────────────────────────────────────────────────────────────────────────────────
// An LFO m in [-1, 1] sets the pan angle  t = pi/4 (1 + DEPTH m)  and the two sides get sqrt(2) cos t and sqrt(2) sin t: the equal-power pan law (the sum of the squares is 2 at
// every angle: the loudness does not move), normalised so that DEPTH 0 leaves a stereo signal exactly as it is. A mono source is swept across the picture; a stereo one is balanced.
struct AutoPan {
    bool force = false;
    float on = 0, rate = 1.5f, depth = 0.8f, shape = 0.0f, level = 1.0f;   // shape: Sine, Triangle, smooth Square
    double sr = 48000, ph = 0.0;
    void init(double s) { sr = s; ph = 0.0; }
    void reset() { ph = 0.0; }
    static inline float lfo(double q, int sh) {
        q -= std::floor(q);
        if (sh == 0) { float sn, cs; fsincos(6.2831853f * (float)q, sn, cs); return sn; }
        if (sh == 1) return (float)(q < 0.25 ? 4.0 * q : (q < 0.75 ? 2.0 - 4.0 * q : 4.0 * q - 4.0));
        float sn, cs; fsincos(6.2831853f * (float)q, sn, cs); const float x = 4.0f * sn; return std::clamp(x / (1.0f + std::fabs(x) * 0.25f) * 1.25f, -1.0f, 1.0f);   // a sine pushed hard into a soft limiter: flat tops, quick edges
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const int sh = std::clamp((int)std::lround(shape), 0, 2); const double inc = (double)std::clamp(rate, 0.02f, 20.0f) / sr; const float dp = std::clamp(depth, 0.0f, 1.0f);
        for (size_t i = 0; i < n; ++i) {
            const float t = 0.78539816f * (1.0f + dp * lfo(ph, sh)); ph += inc; if (ph >= 1.0) ph -= 1.0;
            float sn, cs; fsincos(t, sn, cs);
            b[2 * i] *= 1.41421356f * cs * level; b[2 * i + 1] *= 1.41421356f * sn * level;
        }
    }
};

// ── LOOPER ───────────────────────────────────────────────────────────────────────────────────
// MODE: Stop (rewinds), Rec (records a new loop; leaving Rec sets its length), Play, Dub (plays and records on top, the old layer kept at FEEDBACK). Up to 12 seconds, mono (the
// two sides are summed on the way in; the loop comes out on both). The seam is faded over 3 ms at both ends so a loop does not click. LEVEL is the loop's level against the dry sound.
struct Looper {
    bool force = false;
    float on = 0, mode = 0.0f, feedback = 1.0f, level = 1.0f;
    double sr = 48000; std::vector<float> buf; int cap = 0, len = 0, pos = 0, st = 0, last = 0;
    void init(double s) { sr = s; cap = (int)(s * 12.0); buf.assign((size_t)cap, 0.0f); len = pos = st = last = 0; }
    void reset() { std::fill(buf.begin(), buf.end(), 0.0f); len = pos = st = last = 0; }
    void finish() {   // the recording ends: its length is what was recorded; the two ends fade so the seam is silent
        len = pos; if (len < 64) { len = 0; pos = 0; return; }
        const int N = std::min(len / 2, (int)(0.003 * sr)); for (int k = 0; k < N; ++k) { const float g = (float)k / (float)N; buf[(size_t)k] *= g; buf[(size_t)(len - 1 - k)] *= g; }
        pos = 0;
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const int m = std::clamp((int)std::lround(mode), 0, 3);
        if (m != last) {
            if (last == 1 && st == 1) finish();
            if (m == 1) { std::fill(buf.begin(), buf.end(), 0.0f); len = 0; pos = 0; st = 1; }
            else if (m == 0) { st = 0; pos = 0; }
            else if (len == 0) st = 0;                          // nothing recorded yet: nothing to play
            else { if (last == 0 || last == 1) pos = 0; st = m; }   // Play and Dub keep their place when switched between
            last = m;
        }
        const float fb = std::clamp(feedback, 0.0f, 1.0f);
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]); float y = 0.0f;
            if (st == 1) { buf[(size_t)pos] = x; if (++pos >= cap) { finish(); st = 2; } }
            else if (st == 2 && len > 0) { y = buf[(size_t)pos]; if (++pos >= len) pos = 0; }
            else if (st == 3 && len > 0) { y = buf[(size_t)pos]; buf[(size_t)pos] = flush(y * fb + x); if (++pos >= len) pos = 0; }
            b[2 * i] += y * level; b[2 * i + 1] += y * level;
        }
    }
};

// ── BBD DELAY ────────────────────────────────────────────────────────────────────────────────
// An analog delay built on a bucket-brigade device (Raffel & Smith, DAFx-10: the BBD, its clock and its two filters). A BBD of N stages clocked at f_clk delays by N / (2 f_clk);
// the clock runs from about 5 kHz to 100 kHz, so a chip covers a range of delays (CHIP: 1024, 2048 or 4096 stages: 5-100 ms, 10-205 ms, 20-410 ms). The sound is shaped by the clock:
// the filters in front of and behind the chip follow it, a 4th-order low-pass at 0.3 f_clk on each side (MINE: the paper measures them for a given circuit), so a longer delay is darker,
// and every repeat goes through both again, darker still. FEEDBACK passes a soft clip (the analog loop saturates), TONE is a low-pass in the loop, MOD swings the clock slowly (+-5 %
// x MOD at 0.6 Hz) for the chorus-like wobble of a real one. Not modelled: the companding noise reduction and the sample-and-hold staircase (the filters make it inaudible).
struct BbdDelay {
    bool force = false;
    float on = 0, chip = 1.0f, time = 250.0f, feedback = 0.4f, mix = 0.4f, tone = 6000.0f, mod = 0.0f, level = 1.0f;
    double sr = 48000, dSm = -1.0, lfo = 0.0;
    std::vector<float> buf; int w = 0, mask = 0;
    ::Biquad inA, inB, outA, outB, toneF; float fbs = 0.0f, kFc = -1, kTone = -1;
    void init(double s) { sr = s; int n = 1; while (n < (int)(0.5 * s) + 16) n <<= 1; buf.assign((size_t)n, 0.0f); mask = n - 1; reset(); }
    void reset() { std::fill(buf.begin(), buf.end(), 0.0f); w = 0; dSm = -1.0; fbs = 0.0f; kFc = kTone = -1; inA = inB = outA = outB = toneF = ::Biquad(); }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const int N = 1024 << std::clamp((int)std::lround(chip), 0, 2);
        const double Dmin = N / (2.0 * 100000.0), Dmax = N / (2.0 * 5000.0), D = std::clamp((double)time * 0.001, Dmin, Dmax), fclk = N / (2.0 * D);
        const float fc = (float)std::clamp(0.3 * fclk, 400.0, 0.45 * sr);
        if (fc != kFc) { const ::Biquad a = ::Biquad::lowpass(sr, fc, 0.5412), c = ::Biquad::lowpass(sr, fc, 1.3066); inA.setCoefs(a); outA.setCoefs(a); inB.setCoefs(c); outB.setCoefs(c); kFc = fc; }   // 4th-order Butterworth: two sections
        if (tone != kTone) { toneF.setCoefs(::Biquad::lowpass(sr, std::clamp((double)tone, 800.0, 0.45 * sr), 0.7071)); kTone = tone; }
        const float fb = std::clamp(feedback, 0.0f, 0.95f), mx = std::clamp(mix, 0.0f, 1.0f), md = std::clamp(mod, 0.0f, 1.0f); const double ks = 1.0 - std::exp(-1.0 / (0.05 * sr)), li = 0.6 / sr;
        const double dT = D * sr; if (dSm < 0.0) dSm = dT;
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            dSm += ks * (dT - dSm); lfo += li; if (lfo >= 1.0) lfo -= 1.0;
            const float dm = (float)std::clamp(dSm * (1.0 + 0.05 * md * std::sin(6.283185307179586 * lfo)), 4.0, (double)mask - 4.0);
            const float in = x + fbs * fb;
            buf[(size_t)w] = (float)inB.processD(inA.processD((double)in));
            const float tap = Chorus::lagrange(buf.data(), mask, w, dm); w = (w + 1) & mask;
            const float wet = (float)outB.processD(outA.processD((double)tap));
            const float t = (float)toneF.processD((double)wet); fbs = flush(t / (1.0f + 0.3f * std::fabs(t)));
            const float y = (x + wet * mx) * level; b[2 * i] = flush(y); b[2 * i + 1] = flush(y);
        }
    }
};

// ── OPTO COMPRESSOR ──────────────────────────────────────────────────────────────────────────
// A leveling amplifier in the manner of the LA-2A: an electro-luminescent panel lights a photocell (the T4), and the cell IS the gain element. Its published behaviour is what is
// modelled: attack about 10 ms, release 60 ms to half of the reduction and then a long tail of 1 to 15 seconds that depends on how long and how hard the cell was lit (Wikipedia / the
// manufacturer). The static curve is Giannoulis, Massberg & Reiss (2012)'s soft knee, ratio 3 (COMPRESS) or 10 (LIMIT), 10 dB knee, with the threshold moved by PEAK (MINE: -4 dB per
// step: PEAK 10 is -40 dB). The cell has TWO states (MINE: the structure of two-time-constant optical models): a fast one (attack 10 ms, release 87 ms = 60 ms to half) and a slow one
// that builds while the light stays on (attack 0.8 s) and lets go over 5 s; the reduction is their sum, so a short peak releases quickly and a long loud passage releases slowly.
// GAIN is make-up (1.5 dB per step), MIX parallel compression.
struct Opto {
    bool force = false;
    float on = 0, peak = 5.0f, gain = 3.0f, mode = 0.0f, mix = 1.0f;
    double sr = 48000; float e = 0, rf = 0, rs = 0;
    void init(double s) { sr = s; reset(); }
    void reset() { e = rf = rs = 0.0f; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float R = mode > 0.5f ? 10.0f : 3.0f, W = 10.0f, T = -4.0f * std::clamp(peak, 0.0f, 10.0f), slope = 1.0f / R - 1.0f, mk = std::pow(10.0f, 1.5f * std::clamp(gain, 0.0f, 10.0f) / 20.0f), mxv = std::clamp(mix, 0.0f, 1.0f);
        const float ke = 1.0f - std::exp(-1.0f / (0.005f * (float)sr)), kaf = 1.0f - std::exp(-1.0f / (0.010f * (float)sr)), krf = 1.0f - std::exp(-1.0f / (0.0867f * (float)sr)), kas = 1.0f - std::exp(-1.0f / (0.8f * (float)sr)), krs = 1.0f - std::exp(-1.0f / (5.0f * (float)sr));
        for (size_t i = 0; i < n; ++i) {
            const float s = std::max(std::fabs(b[2 * i]), std::fabs(b[2 * i + 1])); e += ke * (s * s - e);   // the power in the panel
            const float x = 10.0f * std::log10(std::max(e, 1e-12f)), d = x - T;
            float gc = 0.0f; if (2.0f * d > W) gc = slope * d; else if (2.0f * std::fabs(d) <= W) { const float u = d + 0.5f * W; gc = slope * u * u / (2.0f * W); }
            const float tgt = -gc;                                   // the reduction the light asks for, dB >= 0
            rs += (tgt > rs ? kas : krs) * (tgt - rs);                // the slow state
            const float tf = std::max(0.0f, tgt - rs); rf += (tf > rf ? kaf : krf) * (tf - rf);   // the fast one takes the rest
            const float red = rf + rs, g = (std::pow(10.0f, -red / 20.0f) * mxv + (1.0f - mxv)) * mk;
            b[2 * i] *= g; b[2 * i + 1] *= g;
        }
    }
};

// ── PHASE: a dedicated phase-pedal model ─────────────────────────────────────────────────────
// Four first-order all-pass stages in series, mixed 1:1 with the dry sound, swept by one triangle LFO: the structure of the MXR Phase 90 (Eichas, Fink, Holters & Zoelzer, DAFx-14).
// There each stage's corner is set by a JFET used as a voltage-controlled resistor in the triode region: R_ds = R0 / (1 - V_gs/V_p), so the sweep is not exponential in the LFO
// (MINE: R0 0.8 k, a fixed 4.5 k and 10 nF per stage, V_gs/V_p running 0 to 0.99: the corner sweeps 3.0 kHz down to 190 Hz; the paper measures the real JFETs). Stage corner
//     f_c = 1 / (2 pi (R_fix + R_ds) C),   a = (1 - tan(pi f_c / fs)) / (1 + tan(pi f_c / fs)),   A(z) = (a + z^-1) / (1 + a z^-1).
// Two notches appear where four stages add up to 180 degrees: at 0.414 f_c and 2.41 f_c. SPEED is the LFO rate, DEPTH how much of the sweep is used (from the bright end), MIX the
// wet against the dry (0.5 is the pedal: full-depth notches). Not modelled: the signal-dependent JFET distortion.
struct Phase90 {
    bool force = false;
    float on = 0, speed = 0.5f, depth = 1.0f, mix = 0.5f;
    double sr = 48000, ph = 0.0; float z[2][4] = {}, a = 0.5f;
    void init(double s) { sr = s; reset(); }
    void reset() { ph = 0.0; for (auto& r : z) for (auto& v : r) v = 0; a = 0.5f; }
    static double fcOf(double u) { const double Rds = 800.0 / (1.0 - 0.99 * u); return 1.0 / (2.0 * 3.14159265358979 * (4500.0 + Rds) * 10e-9); }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const double inc = (double)std::clamp(speed, 0.02f, 20.0f) / sr, dp = std::clamp((double)depth, 0.0, 1.0); const float mx = std::clamp(mix, 0.0f, 1.0f);
        for (size_t i = 0; i < n; ++i) {
            if ((i & 15) == 0) { const double u = dp * (ph < 0.5 ? 2.0 * ph : 2.0 - 2.0 * ph), t = std::tan(3.14159265358979 * std::min(fcOf(u), 0.45 * sr) / sr); a = (float)((t - 1.0) / (t + 1.0)); }
            ph += inc; if (ph >= 1.0) ph -= 1.0;
            for (int c = 0; c < 2; ++c) {
                const float x = b[2 * i + c]; float v = x;
                for (int s = 0; s < 4; ++s) { const float y = a * v + z[c][s]; z[c][s] = flush(v - a * y); v = y; }
                b[2 * i + c] = x * (1.0f - mx) + v * mx;
            }
        }
    }
};

// ── SPRING REVERB TANK ───────────────────────────────────────────────────────────────────────
// The structure of Abel, Berners, Costello & Smith (AES 121, 2006) and Valimaki, Parker & Abel (JAES 2010): a spring is a dispersive waveguide: a long delay in a feedback loop with a
// long CHAIN OF FIRST-ORDER ALL-PASS FILTERS. Each stage A(z) = (-a + z^-1) / (1 - a z^-1) delays the lows more than the highs (group delay 1 / tan(pi f0 / fs) samples at DC, with a
// = (1 - tan) / (1 + tan), so the corner f0 is the same at every sample rate); 96 of them (corner f0 2.7 kHz, MINE) make the lows arrive up to 11 ms after the highs: the falling "chirp" of a spring, and the
// "boing" when it is hit. Two springs of different lengths (33 and 41 ms, MINE) feed the left and the right. Each loop has gain g = 10^(-3 T_loop / RT60) and a low-pass (TONE), so
// the decay is the knob's. A 90 Hz high-pass in front is the transducer. Only the plain long chain is used (not the cheaper dispersion structures patented since).
struct SpringRev {
    static constexpr int M = 96;
    struct Spring { std::vector<float> dl; int len = 1, pos = 0; float z[M] = {}; float lp = 0, g = 0.8f; };
    double sr = 48000; Spring sp[2]; float hpx = 0, hpy = 0, hpR = 0.99f, lpA = 0.5f, a = 0.6f, inGain = 0.3f, kDecay = -1, kTone = -1;
    void init(double fs) {
        sr = fs; static const double ms[2] = { 33.0, 41.0 };
        for (int k = 0; k < 2; ++k) { sp[k].len = std::max(8, (int)std::lround(ms[k] * 0.001 * fs)); sp[k].dl.assign((size_t)sp[k].len, 0.0f); }
        const double t = std::tan(3.14159265358979 * 2700.0 / fs); a = (float)((1.0 - t) / (1.0 + t)); hpR = (float)std::exp(-2.0 * 3.14159265358979 * 90.0 / fs); reset(); set(2.0f, 0.5f);
    }
    void reset() { for (auto& s : sp) { std::fill(s.dl.begin(), s.dl.end(), 0.0f); s.pos = 0; for (auto& v : s.z) v = 0; s.lp = 0; } hpx = hpy = 0; }
    void set(float rt60, float tone) {
        if (rt60 == kDecay && tone == kTone) return; kDecay = rt60; kTone = tone; rt60 = std::max(0.2f, rt60);
        const double fc = std::min(2000.0 * std::pow(2.0, 2.0 * (double)tone), 0.45 * sr); lpA = (float)std::exp(-2.0 * 3.14159265358979 * fc / sr);
        const double w5 = 2.0 * 3.14159265358979 * 500.0 / sr, tau = (double)M * (1.0 - (double)a * a) / (1.0 + (double)a * a - 2.0 * (double)a * std::cos(w5)) / sr;   // the chain's own delay at 500 Hz
        for (auto& s : sp) { const double T = (double)s.len / sr + tau; s.g = (float)std::pow(10.0, -3.0 * T / ((double)rt60 * 1.38)); }   // 1.38: the loop's low-pass and the chain's spread of delays shorten the measured RT60; calibrated so the audit's measured RT60 is the knob's
        inGain = 0.7f * std::sqrt(std::max(0.0f, 1.0f - sp[0].g * sp[0].g));
    }
    inline void process(float in, float& L, float& R) {
        const float h = in - hpx + hpR * hpy; hpx = in; hpy = flush(h);   // the transducer's high-pass
        // the two springs' dispersive chains side by side: two independent dependency chains in flight at once (the same arithmetic, in the same order)
        float v0 = sp[0].dl[(size_t)sp[0].pos], v1 = sp[1].dl[(size_t)sp[1].pos]; float* z0 = sp[0].z; float* z1 = sp[1].z;
        for (int i = 0; i < M; ++i) {
            const float y0 = -a * v0 + z0[i], y1 = -a * v1 + z1[i];
            z0[i] = flush(v0 + a * y0); z1[i] = flush(v1 + a * y1); v0 = y0; v1 = y1;
        }
        const float out[2] = { v0, v1 };
        for (int k = 0; k < 2; ++k) {
            Spring& s = sp[k]; s.lp = flush(lpA * s.lp + (1.0f - lpA) * out[k]);
            s.dl[(size_t)s.pos] = flush(hpy * inGain + s.g * s.lp); if (++s.pos >= s.len) s.pos = 0;
        }
        L = out[0]; R = out[1];
    }
};

} // namespace pedals
