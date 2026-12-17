// AmpPedals.h -- the amp's extra stompboxes. Each one owns its knobs (plain
// floats the amp's screen points at) and its state; init() allocates, process()
// never does. Buffers are interleaved stereo; a pedal that is mono by nature
// (gate, boost, tuner, whammy, envelope filter) works on the two sides summed.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>
#include "../AmpDsp.h"      // AmpShape::fastTanh
#include "AntiAlias.h"   // the sinh(z) pedal's oversampler
#include "../SimdCompat.h"   // AVX2 intrinsics (a plain stand-in without AVX2) and the SSE shaper of sinh(z)

namespace pedals {

constexpr float kPi = 3.14159265358979f;

// Fractional read from a ring (d samples behind the write position w): 3rd-order Lagrange interpolation on the four samples around the point (Laakso, Valimaki, Karjalainen
// & Laine 1996; Dattorro 1997): flat to about a quarter of the sample rate, where linear interpolation (a 2-tap low-pass) loses 0.45 dB at 5 kHz and the pitch shifters'
// read heads image. The newest sample the four taps reach is 2 samples nearer than the point, so a read closer than 3 samples to the write position falls back to linear.
inline float readRing(const std::vector<float>& b, int w, float d) {
    const int n = (int)b.size();
    float pos = (float)w - d;
    while (pos < 0) pos += (float)n;
    const int fi = (int)pos;                       // pos >= 0: truncation is floor
    const float f = pos - (float)fi;
    const int i0 = fi >= n ? fi - n : fi, i1 = i0 + 1 == n ? 0 : i0 + 1;   // no division
    if (d < 3.0f) return b[(size_t)i0] * (1.0f - f) + b[(size_t)i1] * f;
    const int im = i0 == 0 ? n - 1 : i0 - 1, i2 = i1 + 1 == n ? 0 : i1 + 1;
    const float c0 = -f * (f - 1.0f) * (f - 2.0f) * (1.0f / 6.0f), c1 = (f + 1.0f) * (f - 1.0f) * (f - 2.0f) * 0.5f, c2 = -(f + 1.0f) * f * (f - 2.0f) * 0.5f, c3 = (f + 1.0f) * f * (f - 1.0f) * (1.0f / 6.0f);
    return c0 * b[(size_t)im] + c1 * b[(size_t)i0] + c2 * b[(size_t)i1] + c3 * b[(size_t)i2];
}
// A turning pair (cos, sin) advanced by a fixed angle per sample: one rotation instead of a sin() call. Kept honest by a
// renormalisation every 1024 steps (the rotation's rounding would otherwise let |z| drift over hours).
struct Osc {
    double c = 1, s = 0, cd = 1, sd = 0; unsigned n = 0; float hz = -1;
    void set(double sr, float f) { if (f == hz) return; hz = f; const double a = 2.0 * 3.14159265358979323846 * (double)f / sr; cd = std::cos(a); sd = std::sin(a); }
    void reset(double phase = 0) { c = std::cos(phase); s = std::sin(phase); n = 0; }
    inline void tick() { const double nc = c * cd - s * sd; s = s * cd + c * sd; c = nc; if ((++n & 1023u) == 0) { const double r = 1.0 / std::sqrt(c * c + s * s); c *= r; s *= r; } }
};
inline float flush(float x) { return std::fabs(x) < 1e-20f ? 0.0f : x; }

// Keeps a filter pedal at the level its input came in at, whatever notes are
// played: the input's and output's power, followed over ~250 ms, set the gain
// (within +-24 dB). Slow enough to keep the pedal's own movement, quick enough
// that a resonant band catching a strong note never jumps out.
struct LevelMatch {
    float pin = 0, pout = 0, g = 1, k = 0.0001f, kf = 0.001f; int warm = 0, warmN = 0;
    // g0: a first guess. A fresh one (a pedal just made, or made again at a new rate) measures fast for its first ~0.3 s and takes
    // the match at once, then settles into the slow follower: it starts at the right level instead of a burst or a slow climb.
    void init(double sr, float g0 = 1) { k = (float)(1.0 - std::exp(-1.0 / (0.25 * sr))); kf = (float)(1.0 - std::exp(-1.0 / (0.015 * sr))); pin = pout = 0; g = g0; warm = 0; warmN = (int)(0.3 * sr); }
    float apply(float x, float y) {
        if (warm < warmN) {
            ++warm; pin += kf * (x * x - pin); pout += kf * (y * y - pout);
            if (pout > 1e-8f && pin > 1e-8f) g = std::clamp(std::sqrt(pin / pout), 0.0625f, 16.0f);
            const int w0 = std::max(1, warmN / 30);   // its first 10 ms: still measuring, so its output fades in (no burst from a gain not yet known)
            return warm < w0 ? y * g * ((float)warm / (float)w0) : y * g;
        }
        pin += k * (x * x - pin); pout += k * (y * y - pout);
        const float target = pout > 1e-12f ? std::clamp(std::sqrt(pin / pout), 0.0625f, 16.0f) : g;
        g += 4.0f * k * (target - g);
        return y * g;
    }
};

struct OnePole {   // a gentle lowpass
    float a = 0, z = 0;
    void set(double sr, double hz) { a = (float)(1.0 - std::exp(-2.0 * kPi * hz / sr)); }
    float lp(float x) { z += a * (x - z); return z; }
};

// Two read heads moving at `ratio` speed through a 50 ms window, crossfaded so
// each one is silent where it jumps back. The classic delay-line pitch shifter.
struct PitchShift {
    std::vector<float> buf; int w = 0; float phase = 0, win = 2400, ratio = 1;
    float tab[2050];   // sin^2(pi k / 2048): the first head's window; the second head, half a window on, is 1 - it (sin^2 + cos^2 = 1)
    PitchShift() { for (int k = 0; k <= 2049; ++k) { const double s = std::sin(3.14159265358979323846 * k / 2048.0); tab[k] = (float)(s * s); } }
    void init(double sr) { buf.assign((size_t)(sr * 0.2), 0.0f); win = baseWin = (float)(sr * 0.045); phase = 0; w = 0; }
    void reset() { std::fill(buf.begin(), buf.end(), 0.0f); phase = 0; }
    void setSemis(float s) { ratio = std::pow(2.0f, s / 12.0f); }
    // A window that holds a whole number of the note's cycles keeps the two heads
    // in phase where they cross: no beating, the note stays one clean note.
    float baseWin = 2400;
    void setPeriod(float samples) {
        if (samples < 8.0f) { win = baseWin; return; }
        // an EVEN number of periods: the two heads read half a window apart, so half a window must be whole periods too, or (an odd
        // count) the heads sit half a cycle apart and cancel each other where they cross (measured: the shifted note 50 dB down)
        float k = std::max(2.0f, 2.0f * std::round(baseWin / (2.0f * samples)));
        while (k > 2.0f && samples * k > (float)buf.size() * 0.45f) k -= 2.0f;
        win = samples * k;
    }
    float process(float x) {
        buf[(size_t)w] = x;
        phase += 1.0f - ratio;
        while (phase < 0) phase += win;
        while (phase >= win) phase -= win;
        float p2 = phase + win * 0.5f; if (p2 >= win) p2 -= win;
        const float ws = phase * (2048.0f / win); const int k = std::min((int)ws, 2047); const float fr = ws - (float)k;
        const float g1 = tab[k] + fr * (tab[k + 1] - tab[k]);      // sin^2(pi phase / win)
        const float y = readRing(buf, w, phase + 2.0f) * g1 + readRing(buf, w, p2 + 2.0f) * (1.0f - g1);
        if (++w >= (int)buf.size()) w = 0;
        return y;
    }
};

// ── NOISE GATE: opens over the threshold, closes 6 dB under it (no chatter) ──
struct Gate {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { env = 0; gain = 1; open = false; }
    float on = 0, threshDb = -55, releaseMs = 120;
    float hystDb = 6, attackMs = 0.5f;   // how far under the threshold it closes; how fast it opens
    float env = 0, gain = 1; bool open = false; double sr = 48000;
    void init(double s) { sr = s; env = 0; gain = 1; open = false; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float thr = std::pow(10.0f, threshDb / 20.0f), close = thr * std::pow(10.0f, -hystDb / 20.0f);
        const float envK = 1.0f - std::exp(-1.0f / (0.002f * (float)sr));
        const float rel = 1.0f - std::exp(-1.0f / (releaseMs * 0.001f * (float)sr)), atk = 1.0f - std::exp(-1.0f / (attackMs * 0.001f * (float)sr));
        for (size_t i = 0; i < n; ++i) {
            const float a = std::max(std::fabs(b[2 * i]), std::fabs(b[2 * i + 1]));
            env += envK * (a - env);
            if (!open && env > thr) open = true;
            else if (open && env < close) open = false;
            const float target = open ? 1.0f : 0.0f;
            gain += (target > gain ? atk : rel) * (target - gain);
            b[2 * i] *= gain; b[2 * i + 1] *= gain;
        }
    }
};

// ── CLEAN BOOST: just level, smoothed ─────────────────────────────────────────
struct Boost {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void init(double s) { sr = s; seeded = false; }
    void reset() { seeded = false; }
    float on = 0, db = 9; float g = 1; bool seeded = false; double sr = 48000;
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float t = std::pow(10.0f, db / 20.0f);
        if (!seeded) { g = t; seeded = true; }                                  // it wakes AT its level: no fade-in from 1
        const float k = 1.0f - std::exp(-1.0f / (0.0113f * (float)sr));        // the glide is 11.3 ms at every sample rate (it was 0.002 per sample)
        for (size_t i = 0; i < n; ++i) { g += k * (t - g); b[2 * i] *= g; b[2 * i + 1] *= g; }
    }
};

// ── VOLUME (expression) pedal ─────────────────────────────────────────────────
struct Volume {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void init(double s) { sr = s; seeded = false; }
    void reset() { seeded = false; }
    float on = 0, level = 0.8f; float g = 1; bool seeded = false; double sr = 48000;
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float t = level * level;   // a pot taper: half way is about -12 dB
        if (!seeded) { g = t; seeded = true; }
        const float k = 1.0f - std::exp(-1.0f / (0.0113f * (float)sr));
        for (size_t i = 0; i < n; ++i) { g += k * (t - g); b[2 * i] *= g; b[2 * i + 1] *= g; }
    }
};

// ── TUNER: YIN, fed properly. The guitar is cleaned (a 40 Hz high-pass against rumble), band-limited (a 4th-order
// low-pass at 0.4 x the analysis rate) and only THEN thinned to ~24 kHz, at every host rate, so no overtone folds down
// into the analysis as a false pitch. YIN's normalised difference d'(lag) finds the period; a dip at twice the lag
// that is clearly deeper means the first one was an octave too high (a strong 2nd harmonic); the dip's bottom is
// interpolated on d' itself. The last three readings are medianed, so the needle does not jump.
// Then the fundamental's own peak is measured (refine()), as a strobe tuner does.
// Range: about 40 Hz (low B of a 7-string, tuned down) to 1500 Hz (the 22nd fret of the high string). Measured
// (amp_bench tunertest): 288 cases, 44.1-192 kHz, clean and bridge-pickup strings with hum: never a wrong note,
// mean error under 1 cent, every reading within 5 cents.
struct Tuner {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    struct Bi { float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        float run(float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
        void lp(double fs, double f, double q) { const double w = 2 * kPi * f / fs, al = std::sin(w) / (2 * q), c = std::cos(w), a0 = 1 + al;
            b0 = (float)((1 - c) / 2 / a0); b1 = (float)((1 - c) / a0); b2 = b0; a1 = (float)(-2 * c / a0); a2 = (float)((1 - al) / a0); }
        void hp(double fs, double f, double q) { const double w = 2 * kPi * f / fs, al = std::sin(w) / (2 * q), c = std::cos(w), a0 = 1 + al;
            b0 = (float)((1 + c) / 2 / a0); b1 = (float)(-(1 + c) / a0); b2 = b0; a1 = (float)(-2 * c / a0); a2 = (float)((1 - al) / a0); }
        void clear() { z1 = z2 = 0; } };
    void reset() { std::fill(ring.begin(), ring.end(), 0.0f); w = 0; sinceLast = 0; ph = 0; for (auto* f : { &hp1, &lp1, &lp2 }) f->clear(); last[0] = last[1] = last[2] = 0; hz.store(0);
                   shown = pending = prevLevel = 0; sinceOnset = 1000; quiet = 0; held.store(false); }
    float on = 0, out = 1, cal = 0;   // out: 0 thru, 1 mute; cal: A4 moved from 440 Hz, in cents
    float a4() const { return 440.0f * std::pow(2.0f, cal / 1200.0f); }
    std::atomic<float> hz{0}; std::atomic<float> level{0};
    std::atomic<float> raw{0}; std::atomic<int> reads{0};   // (2026-12-15) display off: the newest YIN reading (no median) and a count of readings, so a
                                                              // user can wait for the first reading taken after an event (the BELLS strike)
    static constexpr int kRing = 4096, kN = 1024;
    std::vector<float> ring, dd, hann; int w = 0, sinceLast = 0, dec = 2, ph = 0; double sr = 48000, rs = 24000; Bi hp1, lp1, lp2; float last[3] = {};
    void init(double s) {
        sr = s; dec = std::max(1, (int)std::lround(s / 24000.0)); rs = s / dec;
        hp1.hp(s, 40.0, 0.7071); lp1.lp(s, 0.4 * rs, 0.5412); lp2.lp(s, 0.4 * rs, 1.3066);   // Butterworth, 4th order
        ring.assign(kRing, 0.0f); dd.assign(kRing, 1.0f); hann.resize(2048);
        for (int i = 0; i < 2048; ++i) hann[(size_t)i] = 0.5f - 0.5f * std::cos(2 * kPi * i / 2048);
        reset();
    }
    // sum of (a[i] - b[i])^2 over the analysis stretch: 16 floats per step, two accumulators (kN is a multiple of 16)
    static inline float sqDiff(const float* a, const float* b) {
        __m256 s0 = _mm256_setzero_ps(), s1 = _mm256_setzero_ps();
        for (int i = 0; i < kN; i += 16) {
            const __m256 d0 = _mm256_sub_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i)), d1 = _mm256_sub_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8));
            s0 = _mm256_fmadd_ps(d0, d0, s0); s1 = _mm256_fmadd_ps(d1, d1, s1);
        }
        s0 = _mm256_add_ps(s0, s1);
        __m128 h = _mm_add_ps(_mm256_castps256_ps128(s0), _mm256_extractf128_ps(s0, 1)); h = _mm_add_ps(h, _mm_movehl_ps(h, h)); h = _mm_add_ss(h, _mm_shuffle_ps(h, h, 1));
        return _mm_cvtss_f32(h);
    }
    float yin() {
        const int minLag = std::max(2, (int)(rs / 1500.0)), maxLag = std::min(kRing - kN - 2, (int)(rs / 38.0));
        float x[kRing];
        for (int i = 0; i < kRing; ++i) x[i] = ring[(size_t)((w + i) % kRing)];
        const float* v = x + (kRing - kN - maxLag - 1);   // the newest stretch: kN samples plus the longest lag
        float e = 0; for (int i = 0; i < kN; ++i) e += v[i] * v[i];
        level.store(std::sqrt(e / kN));
        if (e / kN < 1e-7f) return 0.0f;
        float run = 0; dd[0] = 1;
        for (int t = 1; t <= maxLag; ++t) {
            const float s = sqDiff(v, v + t);
            run += s; dd[(size_t)t] = run > 0 ? s * t / run : 1;
        }
        int best = -1;
        for (int t = minLag; t < maxLag; ++t)
            if (dd[(size_t)t] < 0.12f) { while (t + 1 < maxLag && dd[(size_t)t + 1] < dd[(size_t)t]) ++t; best = t; break; }
        if (best < 0) {   // nothing under the threshold: the deepest dip, if it is a real one
            int m = minLag; for (int t = minLag; t < maxLag; ++t) if (dd[(size_t)t] < dd[(size_t)m]) m = t;
            if (dd[(size_t)m] > 0.35f) return 0.0f;
            best = m;
        }
        conf = 1.0f - dd[(size_t)best];   // how clean the period is: 1 = a perfect repeat
        for (int k = 0; k < 2 && 2 * best + 1 < maxLag; ++k) {   // octave check: a clearly deeper dip at twice the lag
            int t2 = 2 * best; for (int t = 2 * best - 2; t <= 2 * best + 2; ++t) if (dd[(size_t)t] < dd[(size_t)t2]) t2 = t;
            if (dd[(size_t)best] > 0.1f && dd[(size_t)t2] < 0.4f * dd[(size_t)best]) best = t2; else break;   // only a muddy first dip is doubted
        }
        const float s0 = dd[(size_t)best - 1], s1 = dd[(size_t)best], s2 = dd[(size_t)best + 1], den = s0 - 2 * s1 + s2;
        const float lag = best + (std::fabs(den) > 1e-9f ? 0.5f * (s0 - s2) / den : 0.0f);
        return refine((float)(rs / lag), x);
    }
    // YIN gives the period, which a real string's slightly sharp overtones pull up by a few cents. A strobe tuner
    // reads the fundamental itself: so look at the fundamental's own peak, a narrow scan around YIN's answer
    // (Hann window over the newest 2048 samples, 41 steps across +-2%, then a parabola on the log magnitude).
    float refine(float f, const float* x) const {
        const int L = 2048; const float* v = x + (kRing - L);
        if (f * 3.0f > (float)rs * 0.45f || f < 30.0f) return f;
        float bestM = -1, bestR = 1; float m[48];
        // The 41 magnitudes, eight candidate frequencies per pass: each lane is its own rotating phasor
        // (re += w c, im += w s, then rotate (c, s) by the step), so the 2048-step dependent chain runs six times instead of 41.
        for (int g = 0; g < 6; ++g) {
            alignas(32) float cwA[8], swA[8], out[8];
            for (int l = 0; l < 8; ++l) { const float wst = 2 * kPi * f * (0.98f + 0.001f * (float)(g * 8 + l)) / (float)rs; cwA[l] = std::cos(wst); swA[l] = std::sin(wst); }
            const __m256 cw = _mm256_load_ps(cwA), sw = _mm256_load_ps(swA);
            __m256 c = _mm256_set1_ps(1.0f), sn = _mm256_setzero_ps(), re = _mm256_setzero_ps(), im = _mm256_setzero_ps();
            for (int i = 0; i < L; ++i) {
                const __m256 wv = _mm256_set1_ps(v[i] * hann[(size_t)i]);
                re = _mm256_fmadd_ps(wv, c, re); im = _mm256_fmadd_ps(wv, sn, im);
                const __m256 c2 = _mm256_fnmadd_ps(sn, sw, _mm256_mul_ps(c, cw));    // c cos - s sin
                sn = _mm256_fmadd_ps(c, sw, _mm256_mul_ps(sn, cw));                   // s cos + c sin
                c = c2;
            }
            _mm256_store_ps(out, _mm256_fmadd_ps(re, re, _mm256_mul_ps(im, im)));
            for (int l = 0; l < 8; ++l) m[g * 8 + l] = out[l];
        }
        for (int k = 0; k < 41; ++k) if (m[k] > bestM) { bestM = m[k]; bestR = 0.98f + 0.001f * k; }
        const int k = (int)std::lround((bestR - 0.98f) / 0.001f);
        if (k <= 0 || k >= 40) return f;   // no peak inside the scan: keep YIN's answer
        const float a = std::log(m[k - 1] + 1e-30f), b = std::log(m[k] + 1e-30f), c = std::log(m[k + 1] + 1e-30f), den = a - 2 * b + c;
        const float r = bestR + (std::fabs(den) > 1e-12f ? 0.5f * (a - c) / den * 0.001f : 0.0f);
        return f * r;
    }
    // What the player sees. A pluck starts sharp and its first period is messy, so the
    // first 80 ms after a pick attack are not shown; a reading must be clean (conf), a jump
    // to another note must be seen twice, small moves are smoothed, and as the note dies
    // the last good reading is held (dimmed on the screen) instead of blinking off.
    float conf = 0, shown = 0, pending = 0, prevLevel = 0; int sinceOnset = 1000, quiet = 0;
    std::atomic<bool> held{false};
    bool display = true;   // false: a pitch tracker for Whammy / Harmony: the raw reading, no hold or smoothing
    void detect() {
        const float f = yin();
        if (!display) {
            raw.store(f > 0 ? f : 0.0f); reads.fetch_add(1, std::memory_order_relaxed);
            if (f <= 0) { last[0] = last[1] = last[2] = 0; hz.store(0); return; }
            last[0] = last[1]; last[1] = last[2]; last[2] = f;
            const float a = last[0], b = last[1], c = last[2];
            if (a <= 0 || b <= 0) { hz.store(f); return; }
            hz.store(std::max(std::min(a, b), std::min(std::max(a, b), c)));
            return;
        }
        const float lv = level.load();
        if (lv > 2.0f * prevLevel + 1e-4f && lv > 1e-3f) sinceOnset = 0;   // a new pluck
        else ++sinceOnset;
        prevLevel = lv;
        const bool attack = sinceOnset < 2;            // detections ~33 ms apart: skip ~65 ms of attack
        const bool good = f > 0 && conf > 0.75f && !attack;
        if (!good) {
            if (f <= 0 && !attack) ++quiet;
            if (shown > 0 && quiet < 45) { held.store(true); return; }   // hold for 1.5 s
            if (quiet >= 45) { shown = 0; pending = 0; hz.store(0); held.store(false); }
            return;
        }
        quiet = 0;
        last[0] = last[1]; last[1] = last[2]; last[2] = f;
        const float cents = shown > 0 ? 1200.0f * std::log2(f / shown) : 1e9f;
        if (std::fabs(cents) < 25.0f) {                 // the same note: smooth
            shown *= std::pow(2.0f, 0.4f * cents / 1200.0f);
            pending = 0;
        } else {                                         // another note: only when two readings agree
            if (pending > 0 && std::fabs(1200.0f * std::log2(f / pending)) < 25.0f) { shown = f; pending = 0; }
            else if (shown <= 0 && conf > 0.9f) { shown = f; pending = 0; }   // a very clean first reading: show it at once
            else { pending = f; if (shown <= 0) return; }
        }
        if (shown > 0) { hz.store(shown); held.store(false); }
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) { hz.store(0); return; }
        for (size_t i = 0; i < n; ++i) {
            const float y = lp2.run(lp1.run(hp1.run(0.5f * (b[2 * i] + b[2 * i + 1]))));
            if (++ph >= dec) { ph = 0; ring[(size_t)w] = flush(y); w = (w + 1) % kRing; }
        }
        sinceLast += (int)n;
        if (sinceLast >= (int)(sr / (display ? 30 : 20))) { sinceLast = 0; detect(); }   // the tuner: ~30 readings a second
        if (out > 0.5f) std::fill(b, b + n * 2, 0.0f);
    }
};

// ── WHAMMY: the whole signal moved by up to an octave either way ──────────────
struct Whammy {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { ps.reset(); track.reset(); }
    Tuner track; double srate = 48000;
    float on = 0, shift = 12, mix = 1.0f, windowMs = 28; PitchShift ps;
    void init(double sr) { ps.init(sr); track.init(sr); track.on = 1; track.out = 0; track.display = false; srate = sr; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        track.process(b, n);   // reads only
        { const float hz = track.hz.load(); ps.setPeriod(hz > 30.0f ? (float)(srate / hz) : 0.0f); }
        ps.baseWin = (float)(srate * windowMs * 0.001);
        ps.setSemis(std::round(shift));
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            const float y = x * (1 - mix) + ps.process(x) * mix;
            b[2 * i] = y; b[2 * i + 1] = y;
        }
    }
};

// ── HARMONY: a second voice an interval away, beside the dry one ──────────────
struct Harmony {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { ps.reset(); track.reset(); }
    Tuner track; double srate = 48000;
    float on = 0, interval = 7, mix = 0.5f, windowMs = 28, pan = 0.2f; PitchShift ps;
    void init(double sr) { ps.init(sr); track.init(sr); track.on = 1; track.out = 0; track.display = false; srate = sr; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        track.process(b, n);   // reads only
        { const float hz = track.hz.load(); ps.setPeriod(hz > 30.0f ? (float)(srate / hz) : 0.0f); }
        ps.baseWin = (float)(srate * windowMs * 0.001);
        ps.setSemis(std::round(interval));
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            const float h = ps.process(x) * mix;
            b[2 * i] += h * std::min(1.0f, 1.0f - pan); b[2 * i + 1] += h * std::min(1.0f, 1.0f + pan);   // PAN: where the voice sits
        }
    }
};

// ── ENVELOPE FILTER: picking harder opens a resonant filter (state-variable) ──
struct EnvFilter {
    // A zero-delay-feedback (topology-preserving) state-variable filter, Zavalishin: stable at any cutoff and any Q, and exact under fast cutoff modulation
    // (the Chamberlin form it replaces needed a cap at 0.2 of the sample rate and a double step). The cutoff follows the playing's envelope.
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { env = ic1 = ic2 = 0; tick = 0; lm.init(sr, 1.5f); }
    float on = 0, sens = 6, range = 6, q = 4, decayMs = 120, low = 200; LevelMatch lm;
    float env = 0, ic1 = 0, ic2 = 0, a1 = 1, a2 = 0, a3 = 0; int tick = 0; double sr = 48000;
    void init(double s) { sr = s; env = ic1 = ic2 = 0; tick = 0; lm.init(s, 1.5f); }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float atk = 1.0f - std::exp(-1.0f / (0.004f * (float)sr)), rel = 1.0f - std::exp(-1.0f / (decayMs * 0.001f * (float)sr));
        const float k = 1.0f / std::max(0.5f, q);
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            const float a = std::fabs(x) * sens * 0.6f;
            env += (a > env ? atk : rel) * (a - env);
            if (tick-- <= 0) {   // the cutoff is refreshed every 8 samples (a smooth envelope: no audible steps)
                tick = 7;
                // exponential in the envelope (equal octaves per step: the control-voltage law of an envelope filter), between the same two ends as before: LOW and LOW + RANGE x 450 Hz
                const float top = low + range * 450.0f, fc = std::min(low * std::exp2(std::log2(std::max(top, low) / low) * std::min(env, 1.0f)), (float)sr * 0.45f);
                const float g = std::tan(kPi * fc / (float)sr); a1 = 1.0f / (1.0f + g * (g + k)); a2 = g * a1; a3 = g * a2;
            }
            const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = flush(2 * v1 - ic1); ic2 = flush(2 * v2 - ic2);
            const float y = lm.apply(x, v1 * k * 1.4f + v2 * 0.4f);   // v1 k: the band's peak at 1; then the input's level
            b[2 * i] = y; b[2 * i + 1] = y;
        }
    }
};

// ── UNI-VIBE: four phase stages each swept a little differently, a lopsided LFO ─
struct Vibe {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { xs = ys = xsR = ysR = {}; }
    float on = 0, rate = 2.5f, depth = 0.7f, mix = 0.5f, shape = 1.8f;   // mix 1 = vibrato, 0.5 = chorus; shape: the lamp's throb
    float ph = 0; std::array<float, 4> xs{}, ys{}, xsR{}, ysR{}, c{}; int tick = 0; double sr = 48000;
    void init(double s) { sr = s; ph = 0; xs = ys = xsR = ysR = {}; tick = 0; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        static const float stag[4] = { 1.0f, 0.82f, 0.66f, 0.5f };
        for (size_t i = 0; i < n; ++i) {
            ph += 2 * kPi * rate / (float)sr; if (ph > 2 * kPi) ph -= 2 * kPi;
            if (tick-- <= 0) {   // the stages' turning points, every 16 samples
                tick = 15;
                const float l = std::pow(0.5f + 0.5f * std::sin(ph), shape);   // lamp-like: quick up, slow down
                for (int s = 0; s < 4; ++s) {
                    const float f = 8200.0f * std::pow(740.0f / 8200.0f, std::clamp(depth * l * stag[s], 0.0f, 1.0f));
                    const float w = std::tan(kPi * std::min(f, (float)sr * 0.45f) / (float)sr);
                    c[(size_t)s] = (1.0f - w) / (1.0f + w);
                }
            }
            float L = b[2 * i], R = b[2 * i + 1];
            for (int s = 0; s < 4; ++s) {
                const float cs = c[(size_t)s];
                const float yL = -cs * L + xs[(size_t)s] + cs * ys[(size_t)s]; xs[(size_t)s] = L; ys[(size_t)s] = flush(yL); L = yL;
                const float yR = -cs * R + xsR[(size_t)s] + cs * ysR[(size_t)s]; xsR[(size_t)s] = R; ysR[(size_t)s] = flush(yR); R = yR;
            }
            b[2 * i] = b[2 * i] * (1 - mix) + L * mix; b[2 * i + 1] = b[2 * i + 1] * (1 - mix) + R * mix;   // the stages follow the dry signal: a straight blend keeps the level
        }
    }
};

// ── ROTARY speaker: a spinning horn (highs) and drum (lows), slow or fast ─────
struct Rotary {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { std::fill(dL.begin(), dL.end(), 0.0f); std::fill(dR.begin(), dR.end(), 0.0f); xo.z = 0; }
    float on = 0, fast = 0, drive = 0.3f, mix = 1.0f, rampS = 0.8f, hornFast = 6.7f;
    float hornPh = 0, drumPh = 0, hornHz = 0.8f, drumHz = 0.7f;
    OnePole xo; std::vector<float> dL, dR; int w = 0; double sr = 48000;
    void init(double s) { sr = s; xo.set(s, 800.0); dL.assign((size_t)(s * 0.01), 0.0f); dR = dL; w = 0; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        // HORN sets both speeds: fast as it says, slow at 12 % of it (a real Leslie's two motors are geared together; 6.7 Hz -> 0.80 Hz slow)
        const float hornT = fast > 0.5f ? hornFast : hornFast * 0.1194f, drumT = fast > 0.5f ? hornFast * 0.866f : hornFast * 0.1045f;
        const float hRamp = 1.0f / (rampS * (float)sr), dRamp = 1.0f / (rampS * 5.0f * (float)sr);   // the drum is heavy: it speeds up slowly
        const float g = 1.0f + drive * 6.0f;
        const float base = (float)sr * 0.0015f, swing = (float)sr * 0.0010f;
        for (size_t i = 0; i < n; ++i) {
            hornHz += (hornT - hornHz) * hRamp * 4.0f; drumHz += (drumT - drumHz) * dRamp * 4.0f;
            hornPh += 2 * kPi * hornHz / (float)sr; if (hornPh > 2 * kPi) hornPh -= 2 * kPi;
            drumPh += 2 * kPi * drumHz / (float)sr; if (drumPh > 2 * kPi) drumPh -= 2 * kPi;
            float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            x = std::tanh(x * g) / g;                     // the cabinet's own little tube preamp: unity for quiet notes
            const float lo = xo.lp(x), hi = x - lo;
            dL[(size_t)w] = hi; dR[(size_t)w] = hi;
            const float sh = std::sin(hornPh), ch = std::cos(hornPh);
            const float hL = readRing(dL, w, base + swing * sh) * (1.0f + 0.55f * ch);
            const float hR = readRing(dR, w, base - swing * sh) * (1.0f - 0.55f * ch);
            w = (w + 1) % (int)dL.size();
            const float dAm = 0.25f * std::sin(drumPh);
            const float L = hL + lo * (1.0f + dAm), R = hR + lo * (1.0f - dAm);
            b[2 * i] = b[2 * i] * (1 - mix) + L * mix; b[2 * i + 1] = b[2 * i + 1] * (1 - mix) + R * mix;
        }
    }
};

// ── RING MODULATOR ────────────────────────────────────────────────────────────
struct Ring {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() {}
    float on = 0, freq = 220, mix = 0.6f; Osc osc; double sr = 48000;
    void init(double s) { sr = s; osc = Osc{}; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        osc.set(sr, freq);
        // x times (a + b sin): its average power is a^2 + b^2/2; scaled back to 1
        const float a = 1 - mix, bb = mix * 1.4142136f, k = 1.0f / std::sqrt(a * a + bb * bb * 0.5f);
        for (size_t i = 0; i < n; ++i) {
            osc.tick();
            const float m = (a + bb * (float)osc.s) * k;
            b[2 * i] *= m; b[2 * i + 1] *= m;
        }
    }
};

// ── BIT CRUSHER: fewer bits, a lower rate ─────────────────────────────────────
struct Crush {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { hL = hR = 0; count = 0; ph = 1.0; }
    float on = 0, bits = 8, down = 4, mix = 1.0f; float hL = 0, hR = 0; int count = 0; double sr = 48000;   // count: samples left until the next hold
    // HOLD (2026-12-15): 0 Whole, the hold a whole number of samples (DOWN 4 held at 11 025 Hz at 44.1 kHz but 12 000 at 48, 10 667 at 96, 11 294
    // at 192: the aliases fell elsewhere, 7-11 dB between rates); 1 Exact, a clock at 44 100 / DOWN Hz at every rate (at 44.1 kHz and a whole
    // DOWN the same samples as Whole). A preset without the key is Whole.
    float hold = 1.0f; double ph = 1.0;
    void init(double s) { sr = s; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float q = std::pow(2.0f, std::round(bits) - 1.0f);   // N bits: 2^(N-1) steps per unit, signed: levels -q .. q-1
        const int every = std::max(1, (int)std::lround(down * sr / 44100.0));   // the same held rate at any sample rate
        const double inc = 44100.0 / ((double)std::max(1.0f, down) * sr); const bool exact = hold > 0.5f;
        for (size_t i = 0; i < n; ++i) {
            if (exact) { if (ph >= 1.0) { ph -= std::floor(ph); hL = std::clamp(std::round(b[2 * i] * q), -q, q - 1.0f) / q; hR = std::clamp(std::round(b[2 * i + 1] * q), -q, q - 1.0f) / q; } ph += inc; }
            else if (count <= 0) { count = every; hL = std::clamp(std::round(b[2 * i] * q), -q, q - 1.0f) / q; hR = std::clamp(std::round(b[2 * i + 1] * q), -q, q - 1.0f) / q; }
            --count;
            b[2 * i] = b[2 * i] * (1 - mix) + hL * mix; b[2 * i + 1] = b[2 * i + 1] * (1 - mix) + hR * mix;
        }
    }
};

// ── TAPE ECHO: the tape, as Chowdhury's physical model (DAFx-19) ────────────────────────────────────────────────────────────────────────────
// A tape echo records onto tape and plays it back a moment later: the signal goes  record head -> magnetisation of the tape -> (the tape travels) -> play head, and the play
// head's output is fed back to the record head. Each part is the paper's:
//   * RECORD HEAD: the field H = N E I / g from the head current (N 100 turns, E 0.1, g 6 um). The paper states 5e5 A/m peak to peak for the TC-260's nominal input, which does not follow from
//     its own N, E, g and 0.1 mA (that gives about 170 A/m), and which, with a bias 5 times larger, steps the field across tens of coercivities in one sample and defeats the integration.
//     Here 1.0 full scale is H = 27 kA/m (the tape's coercivity), DRIVE sets the input gain (DRIVE 0.2 is 1x, up to 5x), and the AC BIAS of 55 kHz is 5 times the nominal input, as in the paper (eq. 28).
//   * MAGNETISATION: the Jiles-Atherton model (eq. 6 to 10, 18, 19), ferric oxide: Ms 3.5e5 A/m, a 22 kA/m, k 27 kA/m, c 0.17, alpha 1.6e-3.
//        dM/dt = [ A + c (Ms/a) L'(Q) ] / [ 1 - c alpha (Ms/a) L'(Q) ] dH/dt,   A = (1-c) dM (Man - M) / [ (1-c) S k - alpha (Man - M) ],   Man = Ms L(Q),   Q = (H + alpha M) / a,
//     L the Langevin function L(x) = coth x - 1/x, S = sign(dH/dt), dM = 1 where S and (Man - M) have the same sign and 0 otherwise.
//     Advanced by the paper's explicit 4th-order Runge-Kutta step (eq. 22) with dH/dt by the trapezoidal rule (eq. 21): NO iteration; the paper found the low-order implicit
//     methods unstable on a biased signal. It runs at 8x the sample rate below 88.2 kHz (384 kHz: the bias is 7 samples a cycle; the paper uses 16x). The bias is exactly 1/7 of that
//     rate (54.9 kHz for the TC-260's 55): then every harmonic of the bias that the hysteresis makes falls, on sampling, on a multiple of the bias (0, 54.9 kHz, ...), never on an audible tone
//     (at 55.0 kHz the 7th harmonic lands on 1 kHz: 7 x 55 = 385 against 384). The bias is removed by the
//     oversampler's low-pass at the audio band, as the paper's de-biasing filter does. With bias the tape records the anhysteretic curve, so the output is scaled to UNIT
//     GAIN for a small signal (3 a / (Ms H_FS)) and saturates at 3a/(H_FS g): 2.4 FS at DRIVE 0.2, 0.49 FS at DRIVE 1.
//   * PLAY HEAD: the loss filter of eq. (13): |H| = e^(-k d) [(1 - e^(-k delta)) / (k delta)] [sin(k g / 2) / (k g / 2)], k = 2 pi f / v: spacing loss (d), thickness loss (delta 35 um)
//     and the gap null (g 5 um); tape speed v = 15 ips; a FIR from its inverse DFT, as the paper does (101 taps at 48 kHz, in proportion to the rate). TONE sets the spacing: d = 20 um x 3200 Hz / TONE (3200 Hz = the
//     paper's 20 um). The FIR sits before the delay (the tape is linear between the heads), and its delay (half its length) is taken off the echo time.
//   * The play head is inductive, so DC is blocked by a 10 Hz high-pass (the paper's ideal V ~ M has none; the biased magnetisation carries an offset).
//   * WOW AND FLUTTER: the paper measures the TC-260's timing error and builds a periodic function from it; those data are not published, so the delay is modulated by a 0.6 Hz
//     and a 7.1 Hz sine as before (not from the paper). WOW is their depth.
struct TapeHyst {
    static constexpr double Ms = 3.5e5, a = 22e3, alpha = 1.6e-3, k = 27e3, c = 0.17;
    double T = 1.0 / 384000.0, H1 = 0, Hd1 = 0, M = 0;
    static inline double tanhR(double x) {   // the odd rational minimax (error ~1e-7, one division), |x| clamped to 7.9
        x = std::max(-7.9, std::min(7.9, x)); const double z = x * x;
        double p = -2.76076847742355e-16; p = p * z + 2.00018790482477e-13; p = p * z - 8.60467152213735e-11; p = p * z + 5.12229709037114e-08; p = p * z + 1.48572235717979e-05; p = p * z + 6.37261928875436e-04; p = p * z + 4.89352455891786e-03;
        double q = 1.19825839466702e-06; q = q * z + 1.18534705686654e-04; q = q * z + 2.26843463243900e-03; q = q * z + 4.89352518554385e-03; return x * p / q;
    }
    static inline void langevinExact(double x, double& L, double& dL) {   // L = coth x - 1/x and L' = 1/x^2 - coth^2 x + 1, with the series where the difference of large terms would cancel
        const double ax = std::fabs(x);
        if (ax < 0.1) { const double x2 = x * x; L = x * (1.0 / 3.0 - x2 * (1.0 / 45.0 - x2 * (2.0 / 945.0 - x2 / 4725.0))); dL = 1.0 / 3.0 - x2 * (1.0 / 15.0 - x2 * (2.0 / 189.0 - x2 / 675.0)); return; }
        if (ax > 7.9) { L = (x > 0 ? 1.0 : -1.0) - 1.0 / x; dL = 1.0 / (x * x); return; }
        const double ct = 1.0 / tanhR(x); L = ct - 1.0 / x; dL = 1.0 / (x * x) - ct * ct + 1.0;
    }
    // L and L' tabulated on [0, 8] (L odd, L' even) and linearly interpolated: 2049 points, error under 2e-6 (the exact form above builds it)
    struct LTable { double L[2050], dL[2050]; LTable() { for (int i = 0; i < 2050; ++i) langevinExact(8.0 * i / 2048.0, L[i], dL[i]); } };
    static const LTable& table() { static const LTable t; return t; }
    static inline void langevin(double x, double& L, double& dL) {
        const LTable& t = table(); const double ax = std::fabs(x);
        if (!(ax < 8.0)) { if (!std::isfinite(x)) { L = 0.0; dL = 1.0 / 3.0; return; } langevinExact(x, L, dL); return; }   // (a NaN must never become a table index)
        const double p = ax * (2048.0 / 8.0); const int i = (int)p; const double f = p - i, l = t.L[i] + f * (t.L[i + 1] - t.L[i]);
        L = x < 0 ? -l : l; dL = t.dL[i] + f * (t.dL[i + 1] - t.dL[i]);
    }
    inline double f(double H, double Hd, double Mv) const {   // dM/dt
        const double Q = (H + alpha * Mv) / a; double L, dL; langevin(Q, L, dL);
        const double diff = Ms * L - Mv, S = Hd >= 0.0 ? 1.0 : -1.0, dM = (diff * S > 0.0) ? 1.0 : 0.0, sl = (Ms / a) * dL;
        const double A = dM * (1.0 - c) * diff / ((1.0 - c) * S * k - alpha * diff);
        return (A + c * sl) / (1.0 - c * alpha * sl) * Hd;
    }
    void reset() { H1 = Hd1 = M = 0.0; }
    int rk = 4;   // (experiment) the solver's order: 4 (the paper's RK4) or 2 (midpoint RK2: half the work)
    inline double step(double H) {   // the paper's eq. (21) and (22)
        const double Hd = 2.0 / T * (H - H1) - Hd1, Hm = 0.5 * (H + H1), Hdm = 0.5 * (Hd + Hd1);
        if (rk == 2) { const double k1 = T * f(H1, Hd1, M), k2 = T * f(Hm, Hdm, M + 0.5 * k1); M += k2; }
        else { const double k1 = T * f(H1, Hd1, M), k2 = T * f(Hm, Hdm, M + 0.5 * k1), k3 = T * f(Hm, Hdm, M + 0.5 * k2), k4 = T * f(H, Hd, M + k3);
        M += (k1 + 2.0 * k2 + 2.0 * k3 + k4) / 6.0; }
        H1 = H; Hd1 = Hd;
        // the magnetisation stays physical: never past saturation, and a step that went non-finite (the model run far below the rate it
        // needs, e.g. a player's rate-unit choice of 48 kHz) starts the tape again instead of poisoning everything after it
        if (!std::isfinite(M) || !std::isfinite(H1) || !std::isfinite(Hd1)) { reset(); return 0.0; }
        M = std::clamp(M, -Ms, Ms); return M;
    }
};
struct Tape {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { std::fill(L.begin(), L.end(), 0.0f); std::fill(hist.begin(), hist.end(), 0.0f); hw = 0; w = 0; tSm = -1; os.reset(); hy.reset(); bc = 1.0; bs = 0.0; deb1.reset(); deb2.reset(); dcX = dcY = 0; warm(); }
    // a tape machine's bias is running before the signal arrives: 4 ms of bias settle the magnetisation (and its offset), and the DC block starts settled
    void warm() { const int n = (int)(0.004 * sr), last = 7 * 8; double acc = 0; for (int i = 0; i < n; ++i) { const float y = record(0.0f, 1.0); if (i >= n - last) acc += y; } dcX = acc / last; dcY = 0.0; }   // 4 ms; the DC block starts at the AVERAGE over the last 8 bias cycles (7 samples each): one sample of the bias wave would start it off by the bias' size (a thump, heard 300 ms later in the echo)
    float on = 0, time = 380, fb = 0.45f, wow = 0.4f, mix = 0.35f, tone = 3200, drive = 0.2f; float toneSet = -1;
    static constexpr double Hnom = 27e3, kSpeed = 0.381, kThick = 35e-6, kGap = 5e-6, kBiasHz = 55e3;   // 1 FS in A/m; 15 ips in m/s; tape thickness; play-head gap; bias frequency
    int kTaps = 101;   // 101 at 48 kHz, in proportion to the rate (the same frequency resolution)
    std::vector<float> L, hist, firF; std::vector<double> fir; int w = 0, hw = 0, fac = 8; double kSmall = 1.0; Biquad deb1, deb2; bool debias = false; double dcX = 0, dcY = 0, dcA = 0.999; Osc wowO, fluO; float tSm = -1; double sr = 48000, bc = 1.0, bs = 0.0, bcd = 1.0, bsd = 0.0; aa::OversamplerN os; TapeHyst hy;
    void init(double s) { sr = s; L.assign((size_t)(s * 1.6), 0.0f); kTaps = 2 * (int)std::lround(s / 960.0) + 1; hist.assign((size_t)2 * kTaps, 0.0f); fir.assign((size_t)kTaps, 0.0); fir[(size_t)(kTaps / 2)] = 1.0; firF.assign((size_t)kTaps, 0.0f); firF[(size_t)(kTaps / 2)] = 1.0f; hw = 0; w = 0; tSm = -1; toneSet = -1;
        /* only the hysteresis needs the bias rate (352.8 kHz and up): it alone is oversampled; the heads, the delay line and wow run at the pedal's own rate */ fac = aa::osFor(s, 352800.0); os.init(fac, 100.0, true); hy.T = 1.0 / (s * fac); const double wb = 2.0 * 3.14159265358979 / 7.0; bcd = std::cos(wb); bsd = std::sin(wb);   // the bias: 55 kHz rounded to exactly 1/7 of the internal rate (54.9 kHz at 384 kHz) bc = 1.0; bs = 0.0;
        wowO = Osc{}; fluO = Osc{}; wowO.set(s, 0.6f); fluO.set(s, 7.1f); hy.reset();
        debias = s >= 70000.0; deb1 = Biquad::lowpass(s, 24000.0, 0.5412); deb2 = Biquad::lowpass(s, 24000.0, 1.3066);   // the paper's de-biasing low-pass (24 kHz), where the bias is inside the audio rate's band
        dcA = 1.0 - 2.0 * 3.14159265358979 * 10.0 / s; kSmall = 1.0; calibrate(); reset(); }
    // unit gain for a small signal: the biased magnetisation's own slope (about 0.46 of the anhysteretic one, because of the bias cycle), measured once here, 1 kHz, 0.001 FS
    void calibrate() {
        const int N = (int)(s_cal * sr); double sa = 0, ca = 0; int cnt = 0;
        for (int i = 0; i < N; ++i) { const float y = record((float)(1e-3 * std::sin(2.0 * 3.14159265358979 * 1000.0 * (double)i / sr)), 1.0); if (i >= N / 2) { const double ph = 2.0 * 3.14159265358979 * 1000.0 * (double)i / sr; sa += y * std::sin(ph); ca += y * std::cos(ph); ++cnt; } }
        const double amp = 2.0 * std::sqrt(sa * sa + ca * ca) / cnt; kSmall = amp / 1e-3 > 1e-6 ? amp / 1e-3 : 1.0;
    }
    static constexpr double s_cal = 0.08;
    // the play-head loss, eq. (13), as a 101-tap FIR (zero-phase design, Hann window, 50 samples late); the spacing d follows TONE
    static double lossAt(double f, double d) {
        if (f < 1.0) return 1.0; const double k = 2.0 * 3.14159265358979 * f / kSpeed, kd = k * kThick, kg = 0.5 * k * kGap;
        return std::exp(-k * d) * ((1.0 - std::exp(-kd)) / kd) * (std::fabs(kg) < 1e-9 ? 1.0 : std::sin(kg) / kg);
    }
    void design(double d) {
        const int Nf = 1024; std::vector<double> Hk((size_t)Nf / 2 + 1); for (int q = 0; q <= Nf / 2; ++q) Hk[(size_t)q] = lossAt((double)q * sr / Nf, d);
        for (int n = 0; n < kTaps; ++n) { const int m = n - kTaps / 2; double acc = Hk[0]; for (int q = 1; q < Nf / 2; ++q) acc += 2.0 * Hk[(size_t)q] * std::cos(2.0 * 3.14159265358979 * q * m / Nf); acc += Hk[(size_t)Nf / 2] * std::cos(3.14159265358979 * m);
            fir[(size_t)n] = acc / Nf * (0.5 + 0.5 * std::cos(2.0 * 3.14159265358979 * m / kTaps)); firF[(size_t)n] = (float)fir[(size_t)n]; }
    }
    // one sample through the record head, the tape's magnetisation and the de-biasing (the paper's Figure 7, up to the play head)
    inline float record(float x, double gain) {
        float hs[16]; os.upBlock(x, hs); const double inv = 3.0 * TapeHyst::a / (TapeHyst::Ms * Hnom * gain * kSmall), B = 5.0 * Hnom;
        for (int j = 0; j < fac; ++j) { const double c2 = bc * bcd - bs * bsd, s2 = bs * bcd + bc * bsd; bc = c2; bs = s2; hs[j] = (float)(hy.step(Hnom * gain * (double)hs[j] + B * bc) * inv); }
        const double r = 1.0 / std::sqrt(bc * bc + bs * bs); bc *= r; bs *= r;
        const float y = os.downBlock(hs); return debias ? deb2.process(deb1.process(y)) : y;
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        if (tone != toneSet) { design(20e-6 * 3200.0 / std::max(500.0, (double)tone)); toneSet = tone; }
        const double gain = std::max(1.0, 5.0 * (double)drive);   // below DRIVE 0.2 the tape is at its nominal level (a smaller input only buries the signal in the bias hiss)
        const float target = std::clamp((time * 0.001f * (float)sr) - (float)(kTaps / 2), 10.0f, (float)L.size() - 4.0f);   // the FIR's delay comes off the time
        if (tSm < 0) tSm = target;
        const float glide = 1.0f - std::exp(-1.0f / (0.15f * (float)sr));   // a tape speed knob slides
        for (size_t i = 0; i < n; ++i) {
            tSm += glide * (target - tSm);
            wowO.tick(); fluO.tick();                                                   // wow 0.6 Hz, flutter 7.1 Hz
            const float mod = wow * (float)sr * (0.0022f * (float)wowO.s + 0.0004f * (float)fluO.s);
            const float d = std::clamp(tSm + mod, 4.0f, (float)L.size() - 4.0f);
            const float eL = readRing(L, w, d), eR = readRing(L, w, std::min(d * 1.003f, (float)L.size() - 4.0f));   // the right head 0.3 % further: kept inside the tape (at full TIME it read past the end)
            const float rm = record(0.5f * (b[2 * i] + b[2 * i + 1]) + fb * eL, gain);
            const double dcv = (double)rm - dcX + dcA * dcY; dcX = (double)rm; dcY = dcv; const float rec = (float)dcv;   // the play head senses flux CHANGE: no DC (a 10 Hz one-pole; the paper's ideal V ~ M leaves it out)
            hist[(size_t)hw] = rec; hist[(size_t)hw + (size_t)kTaps] = rec; float acc = 0.0f; { const float* hp = &hist[(size_t)hw + 1]; const float* fp = firF.data();
                // the head's FIR is zero-phase, so symmetric (fp[t] == fp[N-1-t]): the two mirrored samples are added first, half the products,
                // eight pairs per AVX step (the FIR is 801 taps at 384 kHz)
                const int N = kTaps, H = N / 2; const __m256i rev = _mm256_set_epi32(0, 1, 2, 3, 4, 5, 6, 7);
                __m256 s0 = _mm256_setzero_ps(), s1 = s0; int t = 0;
                for (; t + 16 <= H; t += 16) {
                    const __m256 a0 = _mm256_add_ps(_mm256_loadu_ps(hp + t), _mm256_permutevar8x32_ps(_mm256_loadu_ps(hp + N - 8 - t), rev));
                    const __m256 a1 = _mm256_add_ps(_mm256_loadu_ps(hp + t + 8), _mm256_permutevar8x32_ps(_mm256_loadu_ps(hp + N - 16 - t), rev));
                    s0 = _mm256_fmadd_ps(_mm256_loadu_ps(fp + t), a0, s0); s1 = _mm256_fmadd_ps(_mm256_loadu_ps(fp + t + 8), a1, s1); }
                const __m256 sv = _mm256_add_ps(s0, s1); const __m128 h4 = _mm_add_ps(_mm256_castps256_ps128(sv), _mm256_extractf128_ps(sv, 1));
                const __m128 h2 = _mm_add_ps(h4, _mm_movehl_ps(h4, h4)); acc = _mm_cvtss_f32(_mm_add_ss(h2, _mm_shuffle_ps(h2, h2, 1)));
                for (; t < H; ++t) acc += fp[t] * (hp[t] + hp[N - 1 - t]);
                if (N & 1) acc += fp[H] * hp[H]; } if (++hw >= kTaps) hw = 0;   // the history is mirrored: a contiguous (vectorised) dot product
            L[(size_t)w] = flush(acc);
            if (++w >= (int)L.size()) w = 0;
            b[2 * i] += eL * mix; b[2 * i + 1] += eR * mix;   // the guitar stays; the echoes are added
        }
    }
};

// A biquad by the cookbook formulas (state in double: no noise at low cutoffs).
struct Bq {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    float process(float x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return (float)y; }
    void reset() { z1 = z2 = 0; }
    void set(double B0, double B1, double B2, double A0, double A1, double A2) { b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0; }
    void peak(double sr, double f, double db, double q) {
        const double A = std::pow(10.0, db / 40.0), w = 2 * kPi * f / sr, al = std::sin(w) / (2 * q), c = std::cos(w);
        set(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    }
    void highShelf(double sr, double f, double db) {
        const double A = std::pow(10.0, db / 40.0), w = 2 * kPi * f / sr, c = std::cos(w), al = std::sin(w) / 2 * std::sqrt(2.0), sA = 2 * std::sqrt(A) * al;
        set(A * ((A + 1) + (A - 1) * c + sA), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sA),
            (A + 1) - (A - 1) * c + sA, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sA);
    }
    void highPass(double sr, double f, double q) {
        const double w = 2 * kPi * f / sr, al = std::sin(w) / (2 * q), c = std::cos(w);
        set((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
    }
};

// ── SHIMMER: a reverb whose tail is fed back an octave up ─────────────────────
struct Shimmer {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { for (auto& l : line) std::fill(l.begin(), l.end(), 0.0f); for (auto& d : damp) d.z = 0; up.reset(); fbSig = 0; fbHp.reset(); }
    float on = 0, decay = 0.8f, amount = 0.5f, mix = 0.4f, tone = 5200, shift = 12; float toneSet = -1, shiftSet = -99; double srate = 48000;
    std::array<std::vector<float>, 4> line; std::array<int, 4> len{}, pos{}; std::array<OnePole, 4> damp; PitchShift up; float fbSig = 0;
    // The loop gain is not provably below 1 (the network's 0.97 plus the shifted path), and a pitch shifter does not move DC or a
    // very low rumble anywhere: it came straight back and grew without limit (measured: 9e12 after a few seconds at DECAY = AMOUNT = 1).
    // So: (1) the shifted feedback passes a 2nd-order high-pass at 90 Hz (its low end has nowhere to climb to), and (2) the loop's input
    // meets a soft ceiling, so even a mistuned or zero-shift setting can only sustain, never grow.
    Bq fbHp;
    void init(double sr) {
        static const double ms[4] = { 41.1, 53.7, 61.3, 73.9 };
        for (int k = 0; k < 4; ++k) { len[(size_t)k] = (int)(sr * ms[k] / 1000.0); line[(size_t)k].assign((size_t)len[(size_t)k], 0.0f); pos[(size_t)k] = 0; damp[(size_t)k].set(sr, 5200); }
        up.init(sr); up.setSemis(12); fbSig = 0; srate = sr; toneSet = -1; shiftSet = -99;
        fbHp = Bq{}; fbHp.highPass(sr, 90.0, 0.707);
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        if (tone != toneSet) { for (auto& d : damp) d.set(srate, tone); toneSet = tone; }
        if (shift != shiftSet) { up.setSemis(std::round(shift)); shiftSet = shift; }
        const float g = 0.55f + 0.42f * std::clamp(decay, 0.0f, 1.0f);
        for (size_t i = 0; i < n; ++i) {
            // soft ceiling (x / (1 + |x|), unity slope at 0 and exactly 1 at most): small signals are untouched
            const float fbShift = up.process(fbHp.process(fbSig)) * amount * 0.5f;
            const float raw = 0.5f * (b[2 * i] + b[2 * i + 1]) * 0.35f + fbShift;
            const float in = raw / (1.0f + std::fabs(raw) * 0.25f);
            float o[4];
            for (int k = 0; k < 4; ++k) o[k] = line[(size_t)k][(size_t)pos[(size_t)k]];
            // Hadamard mix: energy stays, echoes spread
            const float a = o[0] + o[1], c = o[0] - o[1], e = o[2] + o[3], f = o[2] - o[3];
            const float m[4] = { (a + e) * 0.5f, (c + f) * 0.5f, (a - e) * 0.5f, (c - f) * 0.5f };
            for (int k = 0; k < 4; ++k) {
                line[(size_t)k][(size_t)pos[(size_t)k]] = flush(damp[(size_t)k].lp(in + m[k] * g));
                pos[(size_t)k] = (pos[(size_t)k] + 1) % len[(size_t)k];
            }
            fbSig = (o[0] + o[2]) * 0.5f;
            const float wL = (o[0] + o[2]) * 0.7f, wR = (o[1] + o[3]) * 0.7f;
            b[2 * i] += wL * mix; b[2 * i + 1] += wR * mix;   // the guitar stays; the shimmer is added
        }
    }
};

// ── ACOUSTIC SIMULATOR: an electric's pickup made to sound like a flat-top's
// body: the wooden box's low resonance up, the pickup's thick low-mids down,
// the string "air" up, and two tiny reflections inside the box. Pure EQ and
// two short taps: no distortion, the level stays as it came in.
struct Acoustic {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    float on = 0, body = 0.5f, top = 0.5f, level = 1.0f, scoop = 7.0f, room = 0.5f;
    std::array<Bq, 5> fl, fr; std::vector<float> dl, dr; int w = 0; double sr = 48000;
    float setBody = -1, setTop = -1, setScoop = -1;
    void init(double s) { sr = s; dl.assign((size_t)(s * 0.006) + 4, 0.0f); dr = dl; w = 0; setBody = setTop = -1; }
    void reset() { for (auto& q : fl) q.reset(); for (auto& q : fr) q.reset(); std::fill(dl.begin(), dl.end(), 0.0f); std::fill(dr.begin(), dr.end(), 0.0f); }
    void design() {
        Bq q[5];
        q[0].highPass(sr, 70.0, 0.707);                    // a box has no deep bass
        q[1].peak(sr, 105.0, body * 9.0, 1.3);             // the body's air resonance
        q[2].peak(sr, 420.0, -scoop, 0.8);                   // the magnetic pickup's thickness, out
        q[3].peak(sr, 2600.0, -3.0, 1.2);                  // its honk, softened
        q[4].highShelf(sr, 5000.0, top * 10.0);            // the strings' sparkle
        for (int k = 0; k < 5; ++k) { auto keep = [&](Bq& d) { const double z1 = d.z1, z2 = d.z2; d = q[k]; d.z1 = z1; d.z2 = z2; }; keep(fl[(size_t)k]); keep(fr[(size_t)k]); }
        setBody = body; setTop = top; setScoop = scoop;
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        if (body != setBody || top != setTop || scoop != setScoop) design();
        const float r1 = 0.32f * room, r2 = 0.20f * room;
        const int n1 = (int)(sr * 0.0019), n2 = (int)(sr * 0.0033), N = (int)dl.size();
        // what the EQ leaves at the same loudness (measured on strummed chords at body = top = 0.5)
        const float g = level * 0.955f;
        for (size_t i = 0; i < n; ++i) {
            float L = b[2 * i], R = b[2 * i + 1];
            for (auto& q : fl) L = q.process(L);
            for (auto& q : fr) R = q.process(R);
            dl[(size_t)w] = L; dr[(size_t)w] = R;
            const float eL = dl[(size_t)((w - n1 + N) % N)] * r1 - dl[(size_t)((w - n2 + N) % N)] * r2;
            const float eR = dr[(size_t)((w - n2 + N) % N)] * r1 - dr[(size_t)((w - n1 + N) % N)] * r2;
            w = (w + 1) % N;
            b[2 * i] = (L + eL) * g; b[2 * i + 1] = (R + eR) * g;
        }
    }
};

// A state-variable filter (topology-preserving): stays stable and smooth while
// its frequency moves every few samples, as a talk box's formants do.
struct Svf {
    float ic1 = 0, ic2 = 0, a1 = 1, a2 = 0, a3 = 0, k = 1;
    void set(double sr, float f, float q) {
        const float g = std::tan(kPi * std::min(f, (float)sr * 0.45f) / (float)sr);
        k = 1.0f / q; a1 = 1.0f / (1.0f + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    float band(float x) {   // a band-pass whose peak is exactly 1
        const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = flush(2 * v1 - ic1); ic2 = flush(2 * v2 - ic2);
        return v1 * k;
    }
    void reset() { ic1 = ic2 = 0; }
};

// ── TALK BOX: the guitar is "spoken" through a mouth: three formant bands
// (the vowel's resonances) move between A, E, I, O, U. VOWEL picks the mouth
// shape; TALK lets your picking open the mouth (harder = towards the next
// vowels); MOUTH sets how sharp the formants are.
struct TalkBox {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    float on = 0, vowel = 0.0f, talk = 0.6f, mouth = 0.5f, level = 1.0f, speedMs = 30;
    // (2026-12-15) EDGE: where VOWEL + TALK runs past the last vowel (U). 0 Stop: it stays at U (saved presets: with VOWEL at the top TALK did
    // nothing at all, a hidden dependency); 1 Bounce: it turns back down the row, so TALK always moves the mouth by as much as it says.
    float edge = 1.0f;
    std::array<Svf, 3> fm; float env = 0, pos = 0; int tick = 0; double sr = 48000; LevelMatch lm;
    void init(double s) { sr = s; reset(); }
    void reset() { for (auto& f : fm) f.reset(); env = 0; pos = vowel; tick = 0; lm.init(sr, 9.0f); }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        // formants of five vowels (Hz) and how loud each one is
        static const float F[5][3] = { { 800, 1150, 2900 }, { 400, 1600, 2700 }, { 350, 2300, 3000 }, { 450, 800, 2830 }, { 325, 700, 2530 } };   // A E I O U
        static const float G[3] = { 1.0f, 0.63f, 0.32f };
        const float atk = 1.0f - std::exp(-1.0f / (0.005f * (float)sr)), rel = 1.0f - std::exp(-1.0f / (0.15f * (float)sr));
        const float glide = 1.0f - std::exp(-16.0f / (speedMs * 0.001f * (float)sr));   // SPEED: how fast the mouth moves
        const float q = 4.0f + mouth * 10.0f;
        // a formant bank passes a narrow part of the sound: bring it back to the level it came in at
        const float makeup = level;   // the level match below brings it to the input's; LEVEL goes from there
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            const float a = std::fabs(x);
            env += (a > env ? atk : rel) * (a - env);
            if (tick-- <= 0) {
                tick = 15;
                const float t0 = vowel + talk * std::min(env * 3.0f, 1.0f);
                const float target = std::clamp(edge > 0.5f && t0 > 1.0f ? 2.0f - t0 : t0, 0.0f, 1.0f);
                pos += glide * (target - pos);
                const float v = pos * 4.0f; const int i0 = std::min(3, (int)v); const float fr = v - i0;
                for (int k = 0; k < 3; ++k) {   // between two vowels, glide on a log scale (as pitch is heard)
                    const float f = F[i0][k] * std::pow(F[i0 + 1][k] / F[i0][k], fr);
                    fm[(size_t)k].set(sr, f, q);
                }
            }
            float y = 0;
            for (int k = 0; k < 3; ++k) y += fm[(size_t)k].band(x) * G[k];
            y = lm.apply(x, y) * makeup;
            b[2 * i] = y; b[2 * i + 1] = y;
        }
    }
};

// A 90-degree phase splitter (two chains of all-pass sections, the design of Olli Niemitalo): over the band that matters,
// `re` and `im` are the same sound a quarter turn apart. Together they are the sound as a turning (complex) number z = re + i*im.
// A fixed set of coefficients covers a fixed band in cycles per sample, so a high sample rate pushes the low end out of it: the
// low E (41 Hz) at 192 kHz sat 18 degrees off. init(sr) therefore picks the set designed for the rate (each section's coefficient
// a^2 was found by minimising the worst phase error over a log grid of 25 Hz..8 kHz; the maximum error of each set is below):
//   up to 70 kHz   : 4 sections, Niemitalo's original (60 Hz..8 kHz within 1 degree)
//   70..150 kHz    : 4 sections, designed at 96 kHz   (25 Hz..8 kHz within 1.6 degrees)
//   150 kHz and up : 5 sections, designed at 192 kHz  (25 Hz..8 kHz within 0.5 degrees at 192 kHz, 0.9 at 176.4 kHz)
// The state is in double: a coefficient this close to 1 amplifies float rounding.
struct Hilbert {
    // Two chains of z^-2 allpasses whose outputs are 90 degrees apart (path A one sample later lines up with path B). The coefficients come
    // from the closed-form elliptic half-band design (Valenzuela & Constantinides 1983; the formulas as in Laurent de Soras' HIIR), worked
    // out for the rate it runs at: 90 degrees to within the design's accuracy from kLowHz up to the same distance below Nyquist, the same
    // audible band at 48 kHz or 384 kHz (the order grows with the rate). A fixed set of coefficients was right for one rate only.
    static constexpr int kMax = 24; static constexpr double kLowHz = 15.0, kAttenDb = 80.0;
    double a2A[kMax] = {}, a2B[kMax] = {};
    int n = 4, nB = 4;
    double xa[kMax][2] = {}, ya[kMax][2] = {}, xb[kMax][2] = {}, yb[kMax][2] = {}, d1 = 0;
    static void transitionParam(double tbw, double& k, double& q) {
        k = std::tan((1.0 - tbw * 2.0) * 3.14159265358979323846 / 4.0); k *= k;
        // the nome of the modulus k, exactly: q = exp(-pi K(k') / K(k)), K by the arithmetic-geometric mean (the usual series in e is only
        // accurate for a wide transition; a few Hz at 384 kHz is a very narrow one)
        const auto agm = [](double a, double b) { for (int i = 0; i < 60 && std::fabs(a - b) > 1e-16 * a; ++i) { const double t = 0.5 * (a + b); b = std::sqrt(a * b); a = t; } return a; };
        const double kp = std::sqrt(std::max(0.0, 1.0 - k * k));
        const double Kk = 3.14159265358979323846 / (2.0 * agm(1.0, kp)), Kkp = 3.14159265358979323846 / (2.0 * agm(1.0, k));
        q = std::exp(-3.14159265358979323846 * Kkp / Kk);
    }
    static double coefAt(int index, double k, double q, int order) {
        const double pi = 3.14159265358979323846; const int c = index + 1;
        double num = 0; { int i = 0, j = 1; double t; do { t = std::pow(q, (double)(i * (i + 1))) * std::sin((i * 2 + 1) * c * pi / order) * j; num += t; j = -j; ++i; } while (std::fabs(t) > 1e-100 && i < 200); }
        double den = 0; { int i = 1, j = -1; double t; do { t = std::pow(q, (double)(i * i)) * std::cos(i * 2 * c * pi / order) * j; den += t; j = -j; ++i; } while (std::fabs(t) > 1e-100 && i < 200); }
        const double ww = num * std::pow(q, 0.25) / (den + 0.5), wwsq = ww * ww, x = std::sqrt((1.0 - wwsq * k) * (1.0 - wwsq / k)) / (1.0 + wwsq);
        return (1.0 - x) / (1.0 + x);
    }
    void init(double sr) {
        const double tbw = std::clamp(kLowHz / sr, 1e-6, 0.45); double k, q; transitionParam(tbw, k, q);
        const double ap2 = std::pow(10.0, -kAttenDb / 10.0), a = ap2 / (1.0 - ap2);
        int order = (int)std::ceil(std::log(a * a / 16.0) / std::log(q)); if ((order & 1) == 0) ++order; if (order < 3) order = 3;
        int nc = std::min((order - 1) / 2, 2 * kMax); order = nc * 2 + 1;
        n = nB = 0;
        for (int c = 0; c < nc; ++c) { const double v = coefAt(c, k, q, order); if ((c & 1) == 0) a2B[nB++] = v; else a2A[n++] = v; }
        reset();
    }
    void reset() { std::memset(xa, 0, sizeof xa); std::memset(ya, 0, sizeof ya); std::memset(xb, 0, sizeof xb); std::memset(yb, 0, sizeof yb); d1 = 0; }
    static double ap(double x, double a2, double (&xs)[2], double (&ys)[2]) {   // y[n] = a^2 (x[n] + y[n-2]) - x[n-2]
        const double y = a2 * (x + ys[1]) - xs[1];
        xs[1] = xs[0]; xs[0] = x; ys[1] = ys[0]; ys[0] = std::fabs(y) < 1e-30 ? 0.0 : y; return y;
    }
    void process(float x, float& re, float& im) {
        double a = x, b = x;
        for (int k = 0; k < n; ++k) a = ap(a, a2A[k], xa[k], ya[k]);
        for (int k = 0; k < nB; ++k) b = ap(b, a2B[k], xb[k], yb[k]);
        re = (float)d1; d1 = a; im = (float)b;   // path A one sample later lines up with path B
    }
};

// ── SINH(z): the guitar turned into a spinning number z and passed through sinh.
// sinh(z) = z + z^3/3! + z^5/5! + ...: each term spins 3, 5, 7 times faster, so it
// adds the ODD harmonics of every note, in amounts set by the maths (A^n/n!).
//   MODE   x: sinh of the plain signal (sharpens peaks; on chords its new notes go
//          up AND down)   z: sinh of the complex signal (new notes mostly above)
//   A      the drive: how big z is (small = nearly clean, big = bright)
//   SERIES which series: 0 sinh z = z + z^3/3! + z^5/5! ... (ODD harmonics only), 1 cosh z - 1 = z^2/2! + z^4/4! + ... (EVEN harmonics
//          only, no DC: the constant term is left out), 2 e^z - 1 = z + z^2/2! + z^3/3! ... (all of them). For one note all three are the
//          same kind of thing; for two notes sinh adds only 3rd-order sums (2 f1 + f2), cosh and e^z add the 2nd-order sum f1 + f2 as well
//          (a brighter, bell-like colour on chords). In z mode none of them ever makes a difference tone.
//   HARM   how many terms of the series are kept: 1 = clean, 2 = up to the 3rd
//          harmonic, ... 8 = up to the 15th (the "all" series: up to the 16th). The maths sets their sizes; this caps them.
//   TAME   0 raw, 1 the size of z is squeezed by tanh first: no explosion, less of
//          the "whale" pulse that chords make (strings beating against each other)
//   MIX, LEVEL; the output is kept at the input's loudness (LevelMatch), LEVEL from there.
// Runs 4x oversampled. Chords burp by nature (see the guide); single notes stay clean.
struct SinhZ {
    bool force = false;
    float on = 0, mode = 1, drive = 3.0f, harm = 8, tame = 1, mix = 1.0f, level = 1.0f, type = 0;
    // Fast path: the phase splitter runs at the guitar's own rate (a quarter of the work); the two parts (re, im)
    // are each upsampled 4x, and the 4 high-rate values of one guitar sample are shaped together in one SSE
    // register (4 lanes). No block is gathered: each sample goes straight through (a few samples of delay).
    aa::OversamplerN osRe, osIm; Hilbert hb; LevelMatch lm; double sr = 48000; int fac = 4;
    // 4x up to 88.2 kHz, 2x up to 176.4 kHz, none above: the shaper's lanes beyond `fac` stay at zero (sinh(0) = 0)
    void init(double s) { sr = s; /* only the shaper needs 176.4 kHz: it alone is oversampled (its 4 lanes); the phase splitter and the level run at the pedal's rate */ fac = std::min(4, aa::osFor(s, 176400.0)); osRe.init(fac, 100.0, true); osIm.init(fac, 100.0, true); hb.init(s); reset(); }
    void reset() { osRe.reset(); osIm.reset(); hb.reset(); lm.init(sr, 1.0f); }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const int terms = std::clamp((int)std::lround(harm), 1, 8);
        const float g = std::max(0.05f, drive), tm = std::clamp(tame, 0.0f, 1.0f);
        const int ty = std::clamp((int)std::lround(type), 0, 2);       // 0 odd (sinh), 1 even (cosh - 1), 2 all (e^z - 1)
        // the series' own size at |z| = g (a full-size note peaks near 1 after dividing by it), and the multiplier that turns
        // term k into term k+1:  odd z^(2k+1)/(2k+1)!, even z^(2k)/(2k)!, all z^k/k!  (the last runs twice as many terms)
        const int count = ty == 2 ? 2 * terms : terms;
        float norm = 0, p = ty == 1 ? 0.5f * g * g : g;
        for (int k = 1; k <= count; ++k) {
            norm += p;
            p *= ty == 0 ? g * g / (float)((2 * k) * (2 * k + 1)) : ty == 1 ? g * g / (float)((2 * k + 1) * (2 * k + 2)) : g / (float)(k + 1);
        }
        const bool cplx = mode > 0.5f;
        const __m128 vg = _mm_set1_ps(g), vtm = _mm_set1_ps(tm), v1tm = _mm_set1_ps(1.0f - tm), v27 = _mm_set1_ps(27.0f), v9 = _mm_set1_ps(9.0f);
        const __m128 vtiny = _mm_set1_ps(1e-9f), vone = _mm_set1_ps(1.0f), vtwo = _mm_set1_ps(2.0f), vinvN = _mm_set1_ps(1.0f / norm);
        __m128 vc[16];
        for (int k = 1; k < 16; ++k) vc[k] = _mm_set1_ps(ty == 0 ? 1.0f / (float)((2 * k) * (2 * k + 1)) : ty == 1 ? 1.0f / (float)((2 * k + 1) * (2 * k + 2)) : 1.0f / (float)(k + 1));
        alignas(16) float ur[4] = { 0, 0, 0, 0 }, ui[4] = { 0, 0, 0, 0 }, yo[4] = { 0, 0, 0, 0 };
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            float re = x, im = 0.0f;
            if (cplx) { hb.process(x, re, im); osIm.upBlock(im, ui); }
            osRe.upBlock(re, ur);
            __m128 r = _mm_load_ps(ur), q = cplx ? _mm_load_ps(ui) : _mm_setzero_ps();
            if (tm > 0.0f) {   // TAME: the size e = |z| squeezed by tanh (tanh(e)/e: a Pade fraction, then 1/e once tanh is ~1)
                const __m128 e2 = _mm_add_ps(_mm_mul_ps(r, r), _mm_mul_ps(q, q)), e = _mm_sqrt_ps(e2);
                const __m128 rat = _mm_div_ps(_mm_add_ps(v27, e2), _mm_add_ps(v27, _mm_mul_ps(v9, e2)));
                const __m128 inv = _mm_div_ps(vone, _mm_max_ps(e, vtiny));
                const __m128 sc = _mm_add_ps(v1tm, _mm_mul_ps(vtm, _mm_min_ps(rat, inv)));
                r = _mm_mul_ps(r, sc); q = _mm_mul_ps(q, sc);
            }
            {   // whatever comes in (hotter than full scale, raw): |z| is held at 1.5 at most, so the series stays bounded
                const __m128 e = _mm_sqrt_ps(_mm_add_ps(_mm_mul_ps(r, r), _mm_mul_ps(q, q)));
                const __m128 lim = _mm_min_ps(vone, _mm_div_ps(_mm_set1_ps(1.5f), _mm_max_ps(e, vtiny)));
                r = _mm_mul_ps(r, lim); q = _mm_mul_ps(q, lim);
            }
            r = _mm_mul_ps(r, vg); q = _mm_mul_ps(q, vg);
            const __m128 w2r = _mm_sub_ps(_mm_mul_ps(r, r), _mm_mul_ps(q, q)), w2i = _mm_mul_ps(vtwo, _mm_mul_ps(r, q));
            // the first term and the multiplier of the series: odd z and z^2, even z^2/2 and z^2, all z and z
            const __m128 mr = ty == 2 ? r : w2r, mi = ty == 2 ? q : w2i;
            __m128 pr = ty == 1 ? _mm_mul_ps(w2r, _mm_set1_ps(0.5f)) : r, pi = ty == 1 ? _mm_mul_ps(w2i, _mm_set1_ps(0.5f)) : q, sum = pr;
            for (int k = 1; k < count; ++k) {   // the next term: times z^2 / ((2k)(2k+1)), z^2 / ((2k+1)(2k+2)) or z / (k+1)
                const __m128 nr = _mm_mul_ps(_mm_sub_ps(_mm_mul_ps(pr, mr), _mm_mul_ps(pi, mi)), vc[k]);
                const __m128 ni = _mm_mul_ps(_mm_add_ps(_mm_mul_ps(pr, mi), _mm_mul_ps(pi, mr)), vc[k]);
                pr = nr; pi = ni; sum = _mm_add_ps(sum, pr);
            }
            _mm_store_ps(yo, _mm_mul_ps(sum, vinvN));
            const float y = osRe.downBlock(yo);
            const float wet = lm.apply(x, y) * level;
            const float o = x * (1.0f - mix) + wet * mix;
            b[2 * i] = o; b[2 * i + 1] = o;
        }
    }
};

// ── DOPPLER: the sound becomes a source travelling on a road past you. Its
// distance sets a delay (sound takes d/343 s to arrive: coming closer the delay
// shrinks and the pitch rises, going away it drops), the loudness (closer is
// louder), the air (far is darker) and the side (it comes from the left and leaves
// to the right). The pedal's own footswitch starts and ends a trip: on = pressed,
// off = released (in the hold modes it keeps sounding until the sound has gone).
//   MODE  0 Capture fly-by : switching on grabs LENGTH ms of what you play and holds it;
//                            it comes from far away, passes you and goes away to silence.
//         1 Follow fly-by  : nothing is held: everything you play travels the same trip.
//         2 Capture hold   : grabs LENGTH ms; it comes to you and stays while the pedal is
//                            on; switch it off and it goes away to silence.
//         3 Follow hold    : your live playing comes to you while the pedal is on and goes
//                            away when you switch it off.
//   LENGTH (capture) ms grabbed;  FAR  where the trip starts and ends (m);  SPEED  m/s
//   (faster = a bigger pitch swoop);  NEAR  how close it passes (m);  air (fixed at
//   0.7) darkens what is far away;  MIX  how much of the trip is heard (capture modes add it to your
//   playing; follow modes replace your playing while a trip runs).
struct Doppler {
    bool force = false;
    float on = 0, mode = 0, lenMs = 300, farM = 25, speed = 25, nearM = 1.5f, air = 0.7f, mix = 1.0f;   // (2026-12-11) a 2 s trip by default (60 m at 18 m/s took 6.7 s and began 32 dB down: it seemed to do nothing)
    double sr = 48000;
    std::vector<float> line, cap; int w = 0, capLen = 0, capPos = 0; float ph = 0;
    bool wasPressed = false; int state = 0;
   double t = 0; float dist = 0; OnePole lpL; float lpZ = 0;
    int tick = 0; float gainC = 1, airA = 1;   // loudness and air coefficients: re-derived every 16 samples (the distance moves slowly)
    bool busy() const { return state != 0; }   // still travelling: the host keeps it running after the switch goes off
    // state: 0 idle, 1 capturing (capture modes), 2 travelling, 3 holding near (hold modes), 4 leaving (hold modes)
    void init(double s) { sr = s; line.assign((size_t)(s * 1.0) + 8, 0.0f); cap.assign((size_t)(s * 2.0) + 8, 0.0f); reset(); }
    void reset() { std::fill(line.begin(), line.end(), 0.0f); w = 0; state = 0; t = 0; capLen = capPos = 0; ph = 0; wasPressed = false; lpZ = 0; dist = farM; }
    float frozen() {   // the held slice, looped: two heads half a loop apart, sin^2 windows, so it never clicks
        if (capLen < 16) return 0.0f;
        const float L = (float)capLen;
        ph += 1.0f; if (ph >= L) ph -= L;
        float p2 = ph + 0.5f * L; if (p2 >= L) p2 -= L;
        const float g1 = std::sin(kPi * ph / L), g2 = std::sin(kPi * p2 / L);
        return cap[(size_t)ph] * g1 * g1 + cap[(size_t)p2] * g2 * g2;
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force && state == 0) return;
        const bool capture = mode < 0.5f || (mode > 1.5f && mode < 2.5f), hold = mode > 1.5f;
        const float F = std::clamp(farM, 5.0f, 200.0f), N = std::clamp(nearM, 0.3f, F * 0.5f), V = std::clamp(speed, 1.0f, 80.0f);
        const float maxDelay = (float)line.size() - 4.0f;
        const bool pressed = on > 0.5f;
        if (pressed && !wasPressed) {   // a new trip
            state = capture ? 1 : 2; t = 0; capLen = 0; capPos = 0; ph = 0;
        }
        if (!pressed && wasPressed && hold && (state == 2 || state == 3 || state == 1)) state = 4;   // released: it leaves
        wasPressed = pressed;
        const double dt = 1.0 / sr; const float run = std::sqrt(F * F - N * N);
        const int want = std::clamp((int)(lenMs * 0.001 * sr), 64, (int)cap.size() - 1);
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            // where the source is
            if (state == 1) {   // grabbing the slice; it is already far away
                cap[(size_t)capPos++] = x;
                if (capPos >= want) { capLen = capPos; state = 2; t = 0; }
                dist = F;
            } else if (state == 2) {
                t += dt; const float along = run - V * (float)t;           // + coming, - leaving
                if (hold && along <= 0) { state = 3; dist = N; }
                else { dist = std::sqrt(N * N + along * along); if (!hold && along < -run) state = 0; }
            } else if (state == 3) { dist = N; t = run / V; }
            else if (state == 4) {
                t += dt; const float along = run - V * (float)t;           // keeps going: past you and away
                dist = std::sqrt(N * N + along * along);
                if (along < -run) state = 0;
            }
            const bool active = state != 0 && !(capture && state == 1);
            // what travels: the held slice, or your live playing
            const float src = capture ? (state >= 2 ? frozen() : 0.0f) : x;
            line[(size_t)w] = src;
            // What you hear NOW left the source tau ago, where tau = r(t - tau) / c: the exact retarded time. For a source moving
            // straight along its road at V the equation is a quadratic: (c^2 - V^2) tau^2 - 2 A V tau - (N^2 + A^2) = 0, A = where it is
            // now along the road. (The shortcut tau = r(t) / c gives the pitch 1 + V/c, which is 24 cents flat at 40 m/s: the true Doppler
            // shift of a moving source is c / (c - V).) Loudness, air and the side belong to where it WAS when it made the sound.
            float tau = dist / 343.0f, rE = dist, alongE = (state == 0) ? 0.0f : (run - V * (float)t);
            if (state == 2 || state == 4) {
                const double c = 343.0, A = (double)run - (double)V * t, c2v2 = c * c - (double)V * V;
                const double tt = (A * V + std::sqrt(A * A * (double)V * V + c2v2 * ((double)N * N + A * A))) / c2v2;
                tau = (float)tt; alongE = (float)(A + (double)V * tt); rE = (float)(c * tt);
            }
            const float d = std::clamp(tau * (float)sr, 1.0f, maxDelay);
            float y = readRing(line, w, d);
            w = (w + 1) % (int)line.size();
            if ((tick++ & 15) == 0) {
                // loudness: 1 when passing at NEAR, falling as 1/distance, fading to nothing at FAR
                gainC = N / std::max(rE, N) * std::clamp((F - rE) / (0.25f * F) + 0.0f, 0.0f, 1.0f);
                // air: far = darker (a one-pole lowpass from ~16 kHz near to ~900 Hz far)
                const float k = std::clamp((rE - N) / (F - N), 0.0f, 1.0f) * air;
                const float fc = 16000.0f * std::pow(900.0f / 16000.0f, k);
                airA = 1.0f - std::exp(-2.0f * kPi * fc / (float)sr);
            }
            lpZ += airA * (y - lpZ); y = lpZ * gainC;
            // the side: from the left while coming, to the right while leaving
            const float pan = std::clamp(-alongE / std::max(rE, 0.1f), -1.0f, 1.0f);
            const float gl = std::sqrt(0.5f * (1.0f - pan)), gr = std::sqrt(0.5f * (1.0f + pan));
            float L, R;
            if (capture) { L = b[2 * i] + y * gl * mix * 1.4142f; R = b[2 * i + 1] + y * gr * mix * 1.4142f; }
            else if (active) { L = b[2 * i] * (1 - mix) + y * gl * mix * 1.4142f; R = b[2 * i + 1] * (1 - mix) + y * gr * mix * 1.4142f; }
            else if (state == 0 && pressed && !hold) { L = b[2 * i] * (1 - mix); R = b[2 * i + 1] * (1 - mix); }   // the trip is over: gone until you release
            else { L = b[2 * i]; R = b[2 * i + 1]; }
            b[2 * i] = L; b[2 * i + 1] = R;
        }
    }
};

} // namespace pedals
