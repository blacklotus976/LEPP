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
    float on = 0, threshold = 0.77f, ratio = 4.0f, attack = 5.0f, release = 80.0f, mix = 0.5f, makeup = 0.0f, autoMk = 0.0f, knee = 6.0f;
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
            const float y = cry.process(mono);
            buf[2*i] = y; buf[2*i+1] = y;
        }
    }
};

// ── OVERDRIVE: Tube Screamer circuit / Blues Breaker / distortion / treble booster circuit; TYPE Off is its bypass ──
struct Overdrive {
    bool force = false;
    float type = 0, gain = 1.0f, drive = 5.0f, asym = 0.0f;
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
        if (bt == 1) { if (tsFac != f) { ts.init(sr * (double)f); tsFac = f; } ts.setup(drive / 10.0, asym); }
        if (bt == 4) cir.setup(drive / 10.0, 0.0);
        const float dcR = 1.0f - 2.0f * 3.14159265f * 15.0f / (float)sr;
        for (size_t i = 0; i < n; ++i) {
            const float b = sBoost.next(gain);
            float y = 0.5f * (buf[2*i] + buf[2*i+1]);
            if (bt > 0) { float hs[16]; os.upBlock(y, hs); boostBlock(hs, f); y = os.downBlock(hs); }
            if (asym > 0.0f) y = dc.process(y, dcR);
            y *= b;
            buf[2*i] = y; buf[2*i+1] = y;
        }
    }
};

// ── FUZZ: two ADAA tanh stages (Classic), or the Big Muff / Fuzz Face schematics on the nodal DK solver ──
struct Fuzz {
    bool force = false;
    float on = 0, type = 0, sustain = 6.0f, tone = 5.0f, level = 0.25f, bass = 120.0f, clipK = 3.0f, asym = 0.0f;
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
                float y = dc.process(cirOs.downBlock(hs), dcR) * level * 4.0f;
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
            if (b1 != 0.0f) y = dc.process(y, dcR);
            const float l = lo.process(y), h = hi.process(y);
            y = (l * (1.0f - t) + h * t * 1.6f) * level;
            buf[2*i] = y; buf[2*i+1] = y;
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
                bL[(size_t)pL] = ampFlush(buf[2*i] + toneL.process(dl) * feedback);
                for (int k = 1; k < T; ++k) { const float dk = smS * (float)k / (float)T; dl += tapW[k - 1] * coreReadFrac(bL, pL, std::max(dk, 1.0f)); }
                bR[(size_t)pR] = bL[(size_t)pL]; toneR = toneL;
                pL = (pL + 1) % (int)bL.size(); pR = pL;
                buf[2*i] += dl * mix; buf[2*i+1] = buf[2*i];
                continue;
            }
            mono = false;
            float dl = coreReadFrac(bL, pL, smS), dr = coreReadFrac(bR, pR, smS);
            bL[(size_t)pL] = ampFlush(buf[2*i]   + toneL.process(dl) * feedback);
            bR[(size_t)pR] = ampFlush(buf[2*i+1] + toneR.process(dr) * feedback);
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
    double sr = 48000; float setType = -1.0f, setDecay = -1.0f, setTone = -1.0f;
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
        setType = setDecay = setTone = -1.0f;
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
        { const float tf = std::exp2(2.0f * (tone - 0.5f)); fdnHall.set(decay, 0.30f * tf); fdnRoom.set(decay, 0.50f * tf); }
        combL.setRt60(rt, (float)sr, damp);
        combR.setRt60(rt, (float)sr, damp);
    }
    void process(float* buf, size_t n) {
        if (setType != type || setDecay != decay || setTone != tone) { build(); setType = type; setDecay = decay; setTone = tone; }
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
