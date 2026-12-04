// AmpEngine.h -- ENGINE: the guitar plays a combustion engine. Inspired by physically informed engine synthesis (Baldan, Lachambre,
// Delle Monache & Boussard 2015: firing pulses through an exhaust and a muffler; Jagla et al.: the sound follows the engine speed).
//
// The sound is mostly TONE, not noise: an engine is a train of pressure pulses, one per firing, so it is a pitched "brrr" at the firing
// rate with its harmonics. Each firing here is a smooth raised-cosine pressure pulse (no step, no click: its spectrum falls away fast),
// a little different per cylinder; the exhaust shapes it with a few soft resonances (no delay-line comb: a comb buzzes metallic) and a
// muffler; noise is only a faint texture riding each pulse. Everything is in seconds (the same sound at any rate) and it asks the host
// for 192 kHz (rateNeed): pulses, pops and the turbo's whistle are made far above hearing, then filtered down.
//
//   1. Listen: the guitar's pitch (the tuner's tracker) and its picking (a fast envelope against a slow one).
//   2. RPM: TRACK (the note sets the speed: a riff is a gear change), THROTTLE (a hard pick revs it), IDLE, inertia (up fast, down
//      slow). SHIFT: past the red line the gearbox shifts up (revs drop a third, a short cut in the pull).
//   3. Firing: a four-stroke fires each of CYL cylinders once every two turns. CAM: a hot cam's lope (the idle shakes).
//   4. EXHAUST: two banks (cylinders alternate; WIDTH spreads them), each through soft body resonances (EXHAUST: deeper, louder body)
//      and the muffler (TONE: closed and round .. open and raspy).
//   5. INTAKE: air drawn in, a soft noise band rising with RPM. TURBO: the whistle rises with boost. The BOV lever: when the throttle
//      closes, SMOOTH vents the boost at once (the blow-off valve's "pssshh") or FLUTTER lets it surge back through the compressor
//      (compressor surge, "turbo flutter"): repeated "tu"s, fast (~16 a second) slowing (~7) as the pressure bleeds out, each a puff
//      of air while the turbo's wheel winds down.
//   6. BACKFIRE: after a hard rev, a few ragged pops from the exhaust.
//   7. CHOP: the guitar itself putters with the firings; MIX; LEVEL.
#pragma once
#include "AmpCorePedals.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace pedals {

struct Engine {
    bool force = false;
    float on = 0, cyl = 8, idle = 0.35f, track = 0.6f, throttle = 0.7f, exhaust = 0.7f, intake = 0.35f, backfire = 0.5f, chop = 0.0f, mix = 0.6f;
    float cam = 0.3f, turbo = 0.0f, shift = 0.0f, tone = 0.5f, width = 0.5f, level = 1.0f, bovMode = 0.0f;   // bovMode: 0 SMOOTH, 1 FLUTTER
    // FLUTTER's own controls: SURGE RATE (how fast the tus start: 12..34 a second), SURGE LEN (how long it keeps going: a few tus .. ~3 s),
    // STU (the first long blow-back: none .. long and loud), BREATH (the air's pitch: dark whoosh .. bright hiss)
    float flRate = 0.45f, flLen = 0.55f, flStu = 0.6f, flBreath = 0.5f;
    // RPM LINK (set by the host from the RPM pedal, when its ENGINE switch is on and both are on the board): the engine stops listening to
    // the guitar; its speed is the RPM pedal's MULT (1 = idle .. 4 = near the red line; under 1 it idles), and the throttle is how far and
    // how fast that pedal is pushed (a fast push = full throttle: the turbo spools; letting go closes it: the pops, the blow-off or flutter)
    float ext = 0.0f, extMult = 1.0f, extPrev = 1.0f;
    Tuner tuner; double sr = 48000;

    struct Svf { float g = 0, k = 1, a1 = 1, ic1 = 0, ic2 = 0;
        void set(double fs, double f, double q) { g = (float)std::tan(3.14159265 * std::min(f, fs * 0.45) / fs); k = (float)(1.0 / q); a1 = 1.0f / (1.0f + g * (g + k)); }
        inline void run(float x, float& lp, float& bp) { const float v3 = x - ic2, v1 = a1 * ic1 + g * a1 * v3, v2 = ic2 + g * v1; ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2; lp = v2; bp = v1; }
        inline float lpf(float x) { float l, b; run(x, l, b); return l; }
        inline float bpf(float x) { float l, b; run(x, l, b); return b; }
        void clear() { ic1 = ic2 = 0; } };

    double slotPos = 0.0, camPh = 0.0, turboPh = 0.0, surgePh = 0.0; int nextCyl = 0, fired = 0;
    float rpm = 900.0f, load = 0.0f, envF = 0.0f, envS = 0.0f, peakLoad = 0.0f, lastHz = 0.0f, boost = 0.0f, gearCut = 0.0f, gearMul = 1.0f, chopEnv = 0.0f;
    float cylGain[12] = {}, cylLate[12] = {}, cylLen[12] = {};
    struct Pulse { float ph = 1.0f, step = 0.0f, amp = 0.0f; int bank = 0; };   // a raised-cosine pressure pulse in flight
    Pulse pul[16]; int pulAt = 0;
    float tex[2] = {};
    Svf body[2][3], muffler[2], dcb[2], noiseLp[2], top[2], intakeF, popF, puffF, ventF;
    int popsLeft = 0, popWait = 0; float popEnv = 0.0f; bool revving = false;
    float vent = 0.0f, surgeP = 0.0f, surgeT = 0.0f, surgeRate = 22.0f, puff = 0.0f, spool = 0.0f;
    float puffK = 0.99f, puffAtk = 0.0f, chirpHz = 3000.0f; double chirpPh = 0.0; int tuCount = 0; Svf puffF2, whineF;
    float lastTone = -1.0f, kOut = 0.6f; uint32_t rng = 0x2545F491u;

    inline float noise() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (float)(int32_t)rng * (1.0f / 2147483648.0f); }
    inline float uni() { return 0.5f + 0.5f * noise(); }
    inline float perSec(float tau) const { return std::exp(-1.0f / (tau * (float)sr)); }
    static inline float soft(float x) { const float a = std::fabs(x); return a < 0.8f ? x : std::copysign(0.8f + 0.2f * std::tanh((a - 0.8f) / 0.2f), x); }

    void init(double s) {
        sr = s; tuner.init(s); tuner.on = 1; tuner.out = 0; tuner.display = false;
        for (int p = 0; p < 2; ++p) {
            body[p][0].set(s, p ? 88.0 : 80.0, 1.1); body[p][1].set(s, p ? 240.0 : 220.0, 1.4); body[p][2].set(s, p ? 640.0 : 600.0, 1.2);
            dcb[p].set(s, 22.0, 0.7); noiseLp[p].set(s, 900.0, 0.6); top[p].set(s, 6000.0, 0.55);
        }
        popF.set(s, 500.0, 0.8); puffF.set(s, 1400.0, 1.2); puffF2.set(s, 3200.0, 1.5); ventF.set(s, 4200.0, 0.7); whineF.set(s, 6000.0, 6.0);
        uint32_t r = 77u; const auto rnd = [&r] { r = r * 1664525u + 1013904223u; return (float)(r >> 8) / 16777216.0f; };
        for (int c = 0; c < 12; ++c) { cylGain[c] = 0.88f + 0.24f * rnd(); cylLate[c] = 0.04f * (rnd() - 0.5f); cylLen[c] = 0.9f + 0.2f * rnd(); }
        lastTone = -1.0f; reset();
    }
    void reset() {
        tuner.reset(); slotPos = camPh = turboPh = surgePh = 0.0; nextCyl = fired = 0;
        rpm = 900.0f; load = envF = envS = peakLoad = lastHz = boost = gearCut = chopEnv = 0.0f; gearMul = 1.0f;
        for (auto& q : pul) q = Pulse{}; pulAt = 0; tex[0] = tex[1] = 0.0f;
        for (int p = 0; p < 2; ++p) { for (auto& f : body[p]) f.clear(); muffler[p].clear(); dcb[p].clear(); noiseLp[p].clear(); top[p].clear(); }
        intakeF.clear(); popF.clear(); puffF.clear(); ventF.clear();
        popsLeft = popWait = 0; popEnv = 0.0f; revving = false; vent = surgeP = surgeT = puff = spool = puffAtk = 0.0f; surgeRate = 22.0f; tuCount = 0; chirpPh = 0.0; puffF2.clear(); whineF.clear();
    }
    void process(float* b, size_t n) {
        if (on < 0.5f && !force) return;
        const bool linked = ext >= 0.5f;
        const float bt = (float)n / (float)sr;
        float pk = 0.0f;
        if (!linked) {
            tuner.process(b, n);
            const float hz = tuner.hz.load(); if (hz > 50.0f && hz < 1500.0f) lastHz = hz;
            for (size_t i = 0; i < n; ++i) pk = std::max(pk, std::fabs(0.5f * (b[2 * i] + b[2 * i + 1])));
        }
        envF += (1.0f - std::exp(-bt / 0.005f)) * (pk - envF); envS += (1.0f - std::exp(-bt / 0.25f)) * (pk - envS);
        const int nc = std::clamp((int)std::lround(cyl), 1, 12);
        const float playing = std::min(1.0f, envS * 12.0f), pick = std::clamp((envF - envS) * 25.0f, 0.0f, 1.0f);
        const float push = std::clamp((extMult - 1.0f) / 3.0f, 0.0f, 1.0f), pushRate = (extMult - extPrev) / std::max(1e-4f, bt); extPrev = extMult;
        const float target = (linked ? std::clamp(0.1f + 0.75f * push + 0.6f * std::max(0.0f, pushRate) * 0.25f, 0.0f, 1.0f)
                                     : std::clamp(0.12f + throttle * (0.55f * playing + 0.9f * pick), 0.0f, 1.0f)) * (1.0f - gearCut);
        load += (1.0f - std::exp(-bt / (target > load ? 0.03f : 0.25f))) * (target - load);
        const float idleRpm = 600.0f + 1400.0f * idle;
        const float noteRpm = lastHz > 0.0f ? lastHz * 120.0f / (float)nc : idleRpm;
        float wantRpm = linked ? std::clamp(idleRpm + (8200.0f - idleRpm) * std::pow(push, 0.85f), 400.0f, 9500.0f)
                               : std::clamp((idleRpm + (noteRpm - idleRpm) * track * playing) * (1.0f + 1.2f * load * throttle), 400.0f, 9500.0f);
        if (shift > 0.0f) {
            const float redline = 9000.0f - 4500.0f * shift;
            if (wantRpm * gearMul > redline && gearMul > 0.35f) { gearMul *= 0.68f; gearCut = 1.0f; }
            else if (wantRpm * gearMul < 0.4f * redline && gearMul < 1.0f) gearMul = std::min(1.0f, gearMul / 0.68f);
            wantRpm = std::max(idleRpm, wantRpm * gearMul);
        } else gearMul = 1.0f;
        gearCut *= std::exp(-bt / 0.06f);
        rpm += (1.0f - std::exp(-bt / (wantRpm > rpm ? 0.12f : 0.45f))) * (wantRpm - rpm);
        // the throttle closing: backfire pops; the boost vented (SMOOTH) or surging back through the compressor (FLUTTER)
        if (load > 0.6f) { revving = true; peakLoad = std::max(peakLoad, load); }
        else if (revving && load < 0.35f) {
            revving = false;
            if (backfire > 0.0f) { popsLeft = (int)(backfire * peakLoad * (2.0f + 4.0f * uni())); popWait = (int)((0.03f + 0.1f * uni()) * sr); }
            if (turbo > 0.0f && boost > 0.05f) {
                if (bovMode >= 0.5f) { surgeP = std::max(0.5f, boost); surgeT = 0.0f; surgeRate = 12.0f + 22.0f * flRate; surgePh = 0.999; tuCount = 0;
                                      puffF.set(sr, 700.0 * std::pow(4.0, flBreath), 1.2); puffF2.set(sr, 1600.0 * std::pow(4.0, flBreath), 1.5); }
                else vent = boost;
            }
            boost *= 0.15f; peakLoad = 0.0f;
        }
        boost += (1.0f - std::exp(-bt / (load > boost ? 0.6f : 0.3f))) * (load * load - boost);
        spool += (1.0f - std::exp(-bt / (boost > spool ? 0.5f : 1.1f))) * (boost - spool);   // the wheel: spins up with boost, winds down slowly
        if (tone != lastTone) { lastTone = tone; for (int p = 0; p < 2; ++p) muffler[p].set(sr, 500.0 * std::pow(10.0, 0.9 * tone), 0.6); }
        intakeF.set(sr, 200.0 + rpm * 0.25, 1.6);
        const double slotsPerSample = rpm / 60.0 / sr * nc / 2.0, camPerSample = rpm / 60.0 / sr / 2.0;
        const float firingPeriod = (float)(1.0 / std::max(1e-9, slotsPerSample));
        const float spread = 0.5f + 0.5f * width, other = 1.0f - spread;
        const float popK = perSec(0.03f), ventK = perSec(0.35f), texK = perSec(0.006f), chopK = perSec(0.025f), atkK = 1.0f - perSec(0.0015f), chirpK = perSec(0.05f);
        const float whistleHz = 2500.0f + 11000.0f * spool;
        if (nextCyl >= nc) nextCyl = 0;
        for (size_t i = 0; i < n; ++i) {
            slotPos += slotsPerSample; camPh += camPerSample; if (camPh >= 1.0) camPh -= 1.0;
            if (slotPos >= 1.0 + cylLate[nextCyl]) {   // a firing: a raised-cosine pulse ~a third of the gap to the next (1..14 ms)
                slotPos -= 1.0; const int c = nextCyl; nextCyl = (nextCyl + 1) % nc;
                const float lope = 1.0f + cam * (1.0f - load) * 0.8f * (float)std::sin(6.283185307 * camPh + 1.3 * c);
                Pulse& q = pul[pulAt]; pulAt = (pulAt + 1) % 16;
                const float len = std::clamp(0.38f * firingPeriod * cylLen[c], 0.001f * (float)sr, 0.014f * (float)sr);
                q.ph = 0.0f; q.step = 1.0f / len; q.amp = cylGain[c] * (0.3f + 0.7f * load) * std::max(0.1f, lope);
                q.bank = nc > 1 ? (c & 1) : (fired++ & 1);
                tex[q.bank] = std::max(tex[q.bank], q.amp * (0.2f + 0.8f * load));
                chopEnv = 1.0f;
            }
            float ex[2] = { 0.0f, 0.0f };
            for (auto& q : pul) if (q.ph < 1.0f) { ex[q.bank] += q.amp * (0.5f - 0.5f * std::cos(6.2831853f * q.ph)); q.ph += q.step; }
            for (int p = 0; p < 2; ++p) { ex[p] += 0.12f * tex[p] * noiseLp[p].lpf(noise()); tex[p] *= texK; }   // faint texture, only with a pulse
            if (popsLeft > 0 && --popWait <= 0) { popEnv = 0.6f + 0.8f * uni(); --popsLeft; popWait = (int)((0.04f + 0.16f * uni()) * sr); }
            if (popEnv > 1e-4f) { const float pp = popF.bpf(noise() * popEnv) * 1.5f + popEnv * 0.4f; ex[0] += pp; ex[1] += pp * 0.8f; popEnv *= popK; }
            float y[2];
            for (int p = 0; p < 2; ++p) {
                const float x = ex[p];
                const float bodyS = body[p][0].bpf(x) * 1.2f + body[p][1].bpf(x) * 0.7f + body[p][2].bpf(x) * 0.25f;
                float v = (1.0f - exhaust) * x * 0.6f + exhaust * bodyS * 1.4f;
                v = muffler[p].lpf(v);
                y[p] = v - dcb[p].lpf(v);
            }
            float air = intake * intakeF.bpf(noise()) * (0.1f + 0.4f * load) * 0.15f;
            if (turbo > 0.0f) {
                // the turbo's whine: quiet, airy, rising with the wheel's speed (a narrow noise band with a little tone in it)
                turboPh += 6.283185307 * whistleHz / sr; if (turboPh > 6.283185307) turboPh -= 6.283185307;
                whineF.set(sr, whistleHz, 6.0);
                air += turbo * spool * (0.010f * (float)std::sin(turboPh) + 0.04f * whineF.bpf(noise()));
                if (vent > 1e-4f) { air += turbo * ventF.bpf(noise()) * vent * 0.9f; vent *= ventK; }          // SMOOTH: the valve's pssshh
                if (surgeP > 1e-3f) {   // FLUTTER: the surge cycles. The first is the long "stuuu", then the "tu"s, faster first, slowing, fading
                    surgeT += (float)(1.0 / sr); surgePh += surgeRate / sr;
                    if (surgePh >= 1.0) {
                        surgePh -= 1.0;
                        const bool first = tuCount++ == 0;
                        const bool stu = first && flStu > 0.02f;
                        puff = surgeP * (stu ? 0.5f + 0.7f * flStu : 0.9f); puffAtk = 0.0f;
                        puffK = perSec(stu ? 0.03f + 0.12f * flStu : 0.02f);
                        chirpHz = first ? 2600.0f : 3400.0f; chirpPh = 0.0;
                        if (stu) surgePh = -1.2 * flStu;   // the "stuuu" holds before the first "tu" (longer with STU)
                        surgeP *= 0.80f + 0.15f * flLen; surgeRate = std::max(6.0f, surgeRate * 0.96f); spool *= 0.95f;
                    }
                    if (surgeT > 0.6f + 2.6f * flLen || surgeP < 0.04f) surgeP = 0.0f;
                }
                if (puff > 1e-4f) {   // one "tu": a sharp 1.5 ms attack, a breathy body (two bands), a little pitch flick falling
                    puffAtk += atkK * (1.0f - puffAtk);
                    chirpPh += 6.283185307 * chirpHz / sr; chirpHz = 900.0f + (chirpHz - 900.0f) * chirpK;
                    const float breath = puffF.bpf(noise()) * 1.6f + puffF2.bpf(noise()) * 0.9f;
                    air += turbo * puff * puffAtk * (breath + 0.25f * (float)std::sin(chirpPh)) * 1.8f;
                    puff *= puffK;
                }
            }
            const float L = soft(top[0].lpf(y[0] * spread + y[1] * other + air) * kOut);
            const float R = soft(top[1].lpf(y[1] * spread + y[0] * other + air) * kOut);
            const float g0 = 1.0f - chop * (1.0f - chopEnv); chopEnv *= chopK;
            const float dry = 1.0f - mix, wet = mix * level;   // MIX 1: the engine alone
            b[2 * i] = b[2 * i] * g0 * dry + L * wet; b[2 * i + 1] = b[2 * i + 1] * g0 * dry + R * wet;
        }
    }
};

} // namespace pedals
