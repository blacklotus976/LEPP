// AmpPedals.h -- the amp's extra stompboxes. Each one owns its knobs (plain
// floats the amp's screen points at) and its state; init() allocates, process()
// never does. Buffers are interleaved stereo; a pedal that is mono by nature
// (gate, boost, tuner, whammy, envelope filter) works on the two sides summed.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace pedals {

constexpr float kPi = 3.14159265358979f;

// Fractional read from a ring (d samples behind the write position w).
inline float readRing(const std::vector<float>& b, int w, float d) {
    const int n = (int)b.size();
    float pos = (float)w - d;
    while (pos < 0) pos += (float)n;
    const int i0 = (int)pos % n, i1 = (i0 + 1) % n;
    const float f = pos - std::floor(pos);
    return b[(size_t)i0] * (1.0f - f) + b[(size_t)i1] * f;
}
inline float flush(float x) { return std::fabs(x) < 1e-20f ? 0.0f : x; }

// Keeps a filter pedal at the level its input came in at, whatever notes are
// played: the input's and output's power, followed over ~250 ms, set the gain
// (within +-24 dB). Slow enough to keep the pedal's own movement, quick enough
// that a resonant band catching a strong note never jumps out.
struct LevelMatch {
    float pin = 0, pout = 0, g = 1, k = 0.0001f;
    void init(double sr, float g0 = 1) { k = (float)(1.0 - std::exp(-1.0 / (0.25 * sr))); pin = pout = 0; g = g0; }   // g0: a good first guess, so it starts near the level
    float apply(float x, float y) {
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
    void init(double sr) { buf.assign((size_t)(sr * 0.2), 0.0f); win = baseWin = (float)(sr * 0.045); phase = 0; w = 0; }
    void reset() { std::fill(buf.begin(), buf.end(), 0.0f); phase = 0; }
    void setSemis(float s) { ratio = std::pow(2.0f, s / 12.0f); }
    // A window that holds a whole number of the note's cycles keeps the two heads
    // in phase where they cross: no beating, the note stays one clean note.
    float baseWin = 2400;
    void setPeriod(float samples) {
        if (samples < 8.0f) { win = baseWin; return; }
        const float k = std::max(1.0f, std::round(baseWin / samples));
        win = std::min(samples * k, (float)buf.size() * 0.45f);
    }
    float process(float x) {
        buf[(size_t)w] = x;
        phase += 1.0f - ratio;
        while (phase < 0) phase += win;
        while (phase >= win) phase -= win;
        float p2 = phase + win * 0.5f; if (p2 >= win) p2 -= win;
        const float g1 = std::sin(kPi * phase / win), g2 = std::sin(kPi * p2 / win);
        const float y = readRing(buf, w, phase + 2.0f) * g1 * g1 + readRing(buf, w, p2 + 2.0f) * g2 * g2;
        w = (w + 1) % (int)buf.size();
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
    void reset() { g = 1; }
    float on = 0, db = 9; float g = 1;
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float t = std::pow(10.0f, db / 20.0f);
        for (size_t i = 0; i < n; ++i) { g += 0.002f * (t - g); b[2 * i] *= g; b[2 * i + 1] *= g; }
    }
};

// ── VOLUME (expression) pedal ─────────────────────────────────────────────────
struct Volume {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { g = 1; }
    float on = 0, level = 0.8f; float g = 1;
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float t = level * level;   // a pot taper: half way is about -12 dB
        for (size_t i = 0; i < n; ++i) { g += 0.002f * (t - g); b[2 * i] *= g; b[2 * i + 1] *= g; }
    }
};

// ── TUNER: autocorrelation on a quarter-rate copy; mutes the output if asked ──
struct Tuner {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { std::fill(ring.begin(), ring.end(), 0.0f); w = 0; sinceLast = 0; acc = 0; accN = 0; hz.store(0); }
    float on = 0, out = 1, cal = 0;   // out: 0 thru, 1 mute; cal: A4 moved from 440 Hz, in cents
    float a4() const { return 440.0f * std::pow(2.0f, cal / 1200.0f); }
    std::atomic<float> hz{0}; std::atomic<float> level{0};
    std::vector<float> ring; int w = 0, sinceLast = 0, dec = 4; double sr = 48000; float acc = 0; int accN = 0;
    void init(double s) { sr = s; dec = std::max(1, (int)std::lround(s / 12000.0)); ring.assign(2048, 0.0f); w = 0; }
    void detect() {
        const double rs = sr / dec;
        const int N = 1024, minLag = (int)(rs / 1100.0), maxLag = std::min(900, (int)(rs / 38.0));
        float x[2048];
        for (int i = 0; i < 2048; ++i) x[i] = ring[(size_t)((w + i) % 2048)];
        float e = 0; for (int i = 0; i < N; ++i) e += x[i] * x[i];
        level.store(std::sqrt(e / N));
        if (e / N < 1e-6f) { hz.store(0); return; }
        // YIN difference with cumulative-mean normalisation
        static thread_local float d[1024];
        float run = 0; int best = -1;
        d[0] = 1;
        for (int t = 1; t <= maxLag; ++t) {
            float s = 0;
            for (int i = 0; i < N; ++i) { const float q = x[i] - x[i + t]; s += q * q; }
            run += s; d[t] = run > 0 ? s * t / run : 1;
            if (t >= minLag && best < 0 && d[t] < 0.15f) {
                while (t + 1 <= maxLag) {   // walk down to the dip's bottom
                    float s2 = 0; for (int i = 0; i < N; ++i) { const float q = x[i] - x[i + t + 1]; s2 += q * q; }
                    const float run2 = run + s2, d2 = s2 * (t + 1) / run2;
                    if (d2 >= d[t]) break;
                    run = run2; ++t; d[t] = d2;
                }
                best = t; break;
            }
        }
        if (best < 2) { hz.store(0); return; }
        // parabolic interpolation around the dip
        float s0 = 0, s2 = 0;
        for (int i = 0; i < N; ++i) { const float a = x[i] - x[i + best - 1], c = x[i] - x[i + best + 1]; s0 += a * a; s2 += c * c; }
        float s1 = 0; for (int i = 0; i < N; ++i) { const float q = x[i] - x[i + best]; s1 += q * q; }
        const float den = s0 - 2 * s1 + s2;
        const float lag = best + (std::fabs(den) > 1e-12f ? 0.5f * (s0 - s2) / den : 0.0f);
        hz.store((float)(rs / lag));
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) { hz.store(0); return; }
        for (size_t i = 0; i < n; ++i) {
            acc += 0.5f * (b[2 * i] + b[2 * i + 1]);
            if (++accN == dec) { ring[(size_t)w] = acc / dec; w = (w + 1) % 2048; acc = 0; accN = 0; }
        }
        sinceLast += (int)n;
        if (sinceLast >= (int)(sr / 12)) { sinceLast = 0; detect(); }
        if (out > 0.5f) std::fill(b, b + n * 2, 0.0f);
    }
};

// ── WHAMMY: the whole signal moved by up to an octave either way ──────────────
struct Whammy {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { ps.reset(); track.reset(); }
    Tuner track; double srate = 48000;
    float on = 0, shift = 12, mix = 1.0f, windowMs = 45; PitchShift ps;
    void init(double sr) { ps.init(sr); track.init(sr); track.on = 1; track.out = 0; srate = sr; }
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
    float on = 0, interval = 7, mix = 0.5f, windowMs = 45, pan = 0.2f; PitchShift ps;
    void init(double sr) { ps.init(sr); track.init(sr); track.on = 1; track.out = 0; srate = sr; }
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
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { env = lp = bp = 0; lm.init(sr, 1.5f); }
    float on = 0, sens = 6, range = 6, q = 4, decayMs = 120, low = 200; LevelMatch lm;
    float env = 0, lp = 0, bp = 0; double sr = 48000;
    void init(double s) { sr = s; env = lp = bp = 0; lm.init(s, 1.5f); }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float atk = 1.0f - std::exp(-1.0f / (0.004f * (float)sr)), rel = 1.0f - std::exp(-1.0f / (decayMs * 0.001f * (float)sr));
        const float damp = 1.0f / std::max(0.5f, q);
        for (size_t i = 0; i < n; ++i) {
            const float x = 0.5f * (b[2 * i] + b[2 * i + 1]);
            const float a = std::fabs(x) * sens * 0.6f;
            env += (a > env ? atk : rel) * (a - env);
            const float fc = std::min(low + std::min(env, 1.0f) * range * 450.0f, (float)sr * 0.2f);
            const float f = 2.0f * std::sin(kPi * fc / (float)sr);
            // Chamberlin SVF, run twice per sample for stability at high cutoffs
            for (int k = 0; k < 2; ++k) { const float hp = x - lp - damp * bp; bp = flush(bp + f * 0.5f * hp); lp = flush(lp + f * 0.5f * bp); }
            const float y = lm.apply(x, bp * damp * 1.4f + lp * 0.4f);   // damp: the band's peak at 1; then the input's level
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
        const float hornT = fast > 0.5f ? hornFast : 0.8f, drumT = fast > 0.5f ? hornFast * 0.866f : 0.7f;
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
    float on = 0, freq = 220, mix = 0.6f; float ph = 0; double sr = 48000;
    void init(double s) { sr = s; ph = 0; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        for (size_t i = 0; i < n; ++i) {
            ph += 2 * kPi * freq / (float)sr; if (ph > 2 * kPi) ph -= 2 * kPi;
            const float c = std::sin(ph);
            // x times (a + b sin): its average power is a^2 + b^2/2; scaled back to 1
            const float a = 1 - mix, bb = mix * 1.4142136f, k = 1.0f / std::sqrt(a * a + bb * bb * 0.5f);
            const float m = (a + bb * c) * k;
            b[2 * i] *= m; b[2 * i + 1] *= m;
        }
    }
};

// ── BIT CRUSHER: fewer bits, a lower rate ─────────────────────────────────────
struct Crush {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { hL = hR = 0; count = 0; }
    float on = 0, bits = 8, down = 4, mix = 1.0f; float hL = 0, hR = 0; int count = 0; double sr = 48000;
    void init(double s) { sr = s; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const float q = std::pow(2.0f, std::round(bits) - 1.0f);
        const int every = std::max(1, (int)std::lround(down * sr / 44100.0));   // the same held rate at any sample rate
        for (size_t i = 0; i < n; ++i) {
            if (count++ % every == 0) { hL = std::round(b[2 * i] * q) / q; hR = std::round(b[2 * i + 1] * q) / q; }
            b[2 * i] = b[2 * i] * (1 - mix) + hL * mix; b[2 * i + 1] = b[2 * i + 1] * (1 - mix) + hR * mix;
        }
    }
};

// ── TAPE ECHO: a wobbling head, repeats that darken and saturate ──────────────
struct Tape {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { std::fill(L.begin(), L.end(), 0.0f); std::fill(R.begin(), R.end(), 0.0f); tSm = -1; tlL.z = tlR.z = 0; }
    float on = 0, time = 380, fb = 0.45f, wow = 0.4f, mix = 0.35f, tone = 3200, drive = 0.2f; float toneSet = -1;
    std::vector<float> L, R; int w = 0; float ph1 = 0, ph2 = 0, tSm = -1; OnePole tlL, tlR; double sr = 48000;
    void init(double s) { sr = s; L.assign((size_t)(s * 1.6), 0.0f); R = L; w = 0; tlL.set(s, 3200); tlR.set(s, 3000); tSm = -1; }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        if (tone != toneSet) { tlL.set(sr, tone); tlR.set(sr, tone * 0.94f); toneSet = tone; }
        const float target = std::clamp(time * 0.001f * (float)sr, 10.0f, (float)L.size() - 4.0f);
        if (tSm < 0) tSm = target;
        const float glide = 1.0f - std::exp(-1.0f / (0.15f * (float)sr));   // a tape speed knob slides
        for (size_t i = 0; i < n; ++i) {
            tSm += glide * (target - tSm);
            ph1 += 2 * kPi * 0.6f / (float)sr; if (ph1 > 2 * kPi) ph1 -= 2 * kPi;     // wow
            ph2 += 2 * kPi * 7.1f / (float)sr; if (ph2 > 2 * kPi) ph2 -= 2 * kPi;     // flutter
            const float mod = wow * (float)sr * (0.0022f * std::sin(ph1) + 0.0004f * std::sin(ph2));
            const float d = std::clamp(tSm + mod, 4.0f, (float)L.size() - 4.0f);
            const float eL = readRing(L, w, d), eR = readRing(R, w, d * 1.003f);
            L[(size_t)w] = flush(b[2 * i] + std::tanh(tlL.lp(eL) * fb * (1.0f + drive)));
            R[(size_t)w] = flush(b[2 * i + 1] + std::tanh(tlR.lp(eR) * fb * (1.0f + drive)));
            w = (w + 1) % (int)L.size();
            b[2 * i] += eL * mix; b[2 * i + 1] += eR * mix;   // the guitar stays; the echoes are added
        }
    }
};

// ── SHIMMER: a reverb whose tail is fed back an octave up ─────────────────────
struct Shimmer {
    bool force = false;   // the host's on/off crossfade runs it while the switch says off
    void reset() { for (auto& l : line) std::fill(l.begin(), l.end(), 0.0f); for (auto& d : damp) d.z = 0; up.reset(); fbSig = 0; }
    float on = 0, decay = 0.8f, amount = 0.5f, mix = 0.4f, tone = 5200, shift = 12; float toneSet = -1, shiftSet = -99; double srate = 48000;
    std::array<std::vector<float>, 4> line; std::array<int, 4> len{}, pos{}; std::array<OnePole, 4> damp; PitchShift up; float fbSig = 0;
    void init(double sr) {
        static const double ms[4] = { 41.1, 53.7, 61.3, 73.9 };
        for (int k = 0; k < 4; ++k) { len[(size_t)k] = (int)(sr * ms[k] / 1000.0); line[(size_t)k].assign((size_t)len[(size_t)k], 0.0f); pos[(size_t)k] = 0; damp[(size_t)k].set(sr, 5200); }
        up.init(sr); up.setSemis(12); fbSig = 0; srate = sr; toneSet = -1; shiftSet = -99;
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        if (tone != toneSet) { for (auto& d : damp) d.set(srate, tone); toneSet = tone; }
        if (shift != shiftSet) { up.setSemis(std::round(shift)); shiftSet = shift; }
        const float g = 0.55f + 0.42f * std::clamp(decay, 0.0f, 1.0f);
        for (size_t i = 0; i < n; ++i) {
            const float in = 0.5f * (b[2 * i] + b[2 * i + 1]) * 0.35f + up.process(fbSig) * amount * 0.5f;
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
                const float target = std::clamp(vowel + talk * std::min(env * 3.0f, 1.0f), 0.0f, 1.0f);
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

} // namespace pedals
