// AmpDrums.h -- the DRUMS pedal: a drum kit and a metronome that play in time, added after the amp (they are never distorted).
//
// The voices are the modal drums of LEPP's DrumEngine (a round head = decaying resonators at the Bessel-mode ratios, plus the shell's
// air) with what a real kit needs on top:
//   - VELOCITY changes the sound, not only the level: a harder hit is brighter (the high modes lose less), clicks more, and starts
//     sharp in pitch (the head is stretched by the hit) and falls back within tens of ms (kick and toms the most)
//   - WHERE it is hit: each mode is excited by the head's own shape at the stick, J_m(alpha_mn r): the centre wakes the round modes
//     only, near the rim the fundamental fades and the ringing overtones come up (rimshot, side stick)
//   - SNARE WIRES: noise the head's motion sets buzzing (an envelope of the head's swing gates it), so it rises and dies with the hit
//   - METAL (hats, cymbals, ride, cowbell): banks of inharmonic square partials plus noise, filtered; the hats share a CHOKE: a closed
//     or pedal hat cuts an open one, as the foot closing the hats does
//   - every hit differs a little (level, pitch, stick spot), so a run of the same note never sounds like a machine
//   - the NOTE of each drum tunes it: the head's fundamental, or the base of a metal's partials
// The sequencer: GRID steps a bar, one step a beat of BPM; each drum plays its (HITS, PATTERN) of DrumKitTables.h; the metronome
// clicks every step, louder and higher ("red") on its own accent pattern.
#pragma once
#include "../../Recording/Footswitch.h"
#include "DrumKitTables.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include <xmmintrin.h>

namespace pedals {

struct DrumSvf {   // a TPT state-variable filter: band and high pass from one state
    float g = 0, k = 1, a1 = 0, a2 = 0, a3 = 0, ic1 = 0, ic2 = 0;
    void set(double sr, double f, double q) {
        f = std::clamp(f, 20.0, sr * 0.45); g = (float)std::tan(3.141592653589793 * f / sr); k = (float)(1.0 / q);
        a1 = 1.0f / (1.0f + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    void reset() { ic1 = ic2 = 0; }
    inline void tick(float x, float& lp, float& bp, float& hp) {
        const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2; lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
};

struct DrumVoice {
    static constexpr int kModes = 10, kLanes = 12, kSpots = 5;   // kLanes: the modes + the shell, padded for SIMD
    // the head's modes: (m, n), their Bessel zero alpha_mn, and the peak of |J_m| (to weigh the stick's spot)
    struct ModeDef { int m; double alpha; double peak; };
    static const ModeDef* modeDefs() {
        static const ModeDef d[kModes] = { { 0, 2.405, 1.0 }, { 1, 3.832, 0.582 }, { 2, 5.136, 0.486 }, { 0, 5.520, 1.0 }, { 3, 6.380, 0.434 },
                                           { 1, 7.016, 0.582 }, { 4, 7.588, 0.400 }, { 2, 8.417, 0.486 }, { 0, 8.654, 1.0 }, { 5, 8.771, 0.373 } };
        return d;
    }
    struct Spec {   // one kind of drum
        int family;          // 0 head, 1 metal (hats, cymbals), 2 cowbell, 3 clap, 4 wood (side stick)
        float strike;        // 0 centre .. 1 rim
        float wires;         // snare buzz
        float click;         // stick / beater click
        float glide, glideMs;// pitch drop of a hard hit: how much above, how fast it falls back
        float decay;         // s: the fundamental's ring
        float bright;        // how much the high modes keep (0..1)
        float body;          // the shell's air resonance
        float metalDecay;    // s (metal, clap, wood)
        float metalHz;       // the metal's filter centre (high pass for hats and cymbals)
        float noise;         // metal: noise against partials
        int   choke;         // 1 = a hat: closed / pedal cut the open one
        float pan, gain;
    };
    static const Spec& spec(int kind) {
        using namespace drumkit;
        static const Spec s[kKinds] = {
            /* None      */ { 0, 0.0f, 0.0f, 0.0f, 0.0f, 30, 0.1f, 0.5f, 0.0f, 0.1f, 1000, 0, 0, 0.0f, 0.0f },
            /* Kick      */ { 0, 0.15f, 0.0f, 0.55f, 1.10f, 16, 0.42f, 0.25f, 0.9f, 0.1f, 2800, 0, 0, 0.0f, 0.391f },
            /* Snare     */ { 0, 0.30f, 0.70f, 0.45f, 0.10f, 18, 0.22f, 0.65f, 0.60f, 0.1f, 1000, 0, 0, 0.02f, 0.450f },
            /* Rimshot   */ { 0, 0.88f, 0.75f, 1.00f, 0.08f, 15, 0.24f, 0.95f, 0.2f, 0.1f, 1000, 0, 0, 0.02f, 1.010f },
            /* SideStick */ { 4, 0.95f, 0.10f, 0.80f, 0.00f, 10, 0.08f, 0.90f, 0.0f, 0.05f, 1700, 0, 0, 0.04f, 0.188f },
            /* TomHigh   */ { 0, 0.30f, 0.0f, 0.30f, 0.14f, 45, 0.55f, 0.55f, 0.35f, 0.1f, 1000, 0, 0, 0.25f, 0.476f },
            /* TomMid    */ { 0, 0.30f, 0.0f, 0.30f, 0.14f, 50, 0.65f, 0.50f, 0.40f, 0.1f, 1000, 0, 0, -0.05f, 0.432f },
            /* TomFloor  */ { 0, 0.30f, 0.0f, 0.28f, 0.16f, 55, 0.85f, 0.45f, 0.50f, 0.1f, 1000, 0, 0, -0.3f, 0.386f },
            /* HatClosed */ { 1, 0.0f, 0.0f, 0.35f, 0.0f, 10, 0.0f, 1.0f, 0.0f, 0.055f, 7500, 0.55f, 1, 0.3f, 0.628f },
            /* HatPedal  */ { 1, 0.0f, 0.0f, 0.15f, 0.0f, 10, 0.0f, 1.0f, 0.0f, 0.035f, 6000, 0.35f, 1, 0.3f, 0.559f },
            /* HatOpen   */ { 1, 0.0f, 0.0f, 0.35f, 0.0f, 10, 0.0f, 1.0f, 0.0f, 0.55f, 7000, 0.6f, 1, 0.3f, 0.607f },
            /* Crash     */ { 1, 0.0f, 0.0f, 0.30f, 0.0f, 10, 0.0f, 1.0f, 0.0f, 1.8f, 4500, 0.75f, 0, -0.4f, 0.792f },
            /* Ride      */ { 1, 0.0f, 0.0f, 0.45f, 0.0f, 10, 0.0f, 1.0f, 0.0f, 2.6f, 5500, 0.3f, 0, 0.4f, 0.840f },
            /* RideBell  */ { 1, 0.0f, 0.0f, 0.30f, 0.0f, 10, 0.0f, 1.0f, 0.0f, 2.2f, 2500, 0.1f, 0, 0.4f, 0.634f },
            /* Cowbell   */ { 2, 0.0f, 0.0f, 0.25f, 0.0f, 10, 0.0f, 1.0f, 0.0f, 0.35f, 0, 0.0f, 0, 0.15f, 0.120f },
            /* Clap      */ { 3, 0.0f, 0.0f, 0.0f, 0.0f, 10, 0.0f, 1.0f, 0.0f, 0.2f, 1150, 1.0f, 0, -0.1f, 0.900f },
            /* Jingle    */ { 5, 0.0f, 0.0f, 0.0f, 0.0f, 10, 0.0f, 1.0f, 0.0f, 0.06f, 0, 0.0f, 0, 0.2f, 0.700f },
        };
        return s[std::clamp(kind, 0, kKinds - 1)];
    }

    int kind = 0; double sr = 48000; float f0 = 100.0f;
    float decayMul = 1.0f, toneAdd = 0.0f, snapMul = 1.0f;   // the preset's own sound for this drum: DECAY, TONE, SNAP
    // the head
    alignas(32) float cr[kLanes] = {}, ci[kLanes] = {}, wr[kLanes] = {}, wi[kLanes] = {};
    float dec[kLanes] = {}, w[kLanes] = {}, wtab[kSpots][kModes] = {}; int nModes = 0;
    float glideNow = 0.0f, glideK = 0.0f, glideK16 = 0.0f; int coefCount = 0;
    float wireEnv = 0.0f, wireAtt = 0.0f, wireRel = 0.0f, wireAmt = 0.0f;
    // the click, the metal, the wood, the clap
    float clickEnv = 0.0f, clickDec = 0.0f; DrumSvf clickF;
    float metEnv = 0.0f, metDec = 0.0f, chokeDec = 0.0f; bool choked = false; double ph[6] = {}; double inc[6] = {}; DrumSvf metF, metF2;
    DrumSvf wireF; float clapT = 0.0f; float lastOut = 0.0f;
    // JINGLE: eight little bells, two modes each (a rotating phasor that decays), struck by their pellets while shaken
    static constexpr int kBells = 8; float jr[2 * kBells] = {}, ji[2 * kBells] = {}, jwr[2 * kBells] = {}, jwi[2 * kBells] = {}; float shakeT = 1.0f; DrumSvf rattle;
    float airK = 0.5f, air1 = 0.0f, air2 = 0.0f, wireLp = 0.0f;   // the air's and the mic's top-end loss: hiss above ~10 kHz is what cheap drums have
    int quiet = 0;
    float hit = 0.0f;   // for the screen: 1 at a hit, falls away
    uint32_t rng = 0x9e3779b9u;

    inline float noise() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (float)(int32_t)rng * (1.0f / 2147483648.0f); }
    inline float uni() { return 0.5f + 0.5f * noise(); }
    // (2026-12-15) the noise that is HEARD (wires, metal, rattle, click): white noise spreads the same power over a wider band at a higher rate, so a
    // filter of fixed Hz passed less of it (-6 dB at 192 kHz: the hats and wires fell 6.9 dB in the 12.9 kHz band); scaled to its 48 kHz density.
    // 48 kHz itself is untouched (x 1, bit for bit); the random velocity and knock timing use noise() / uni() as before.
    float nsc = 1.0f;
    inline float hnoise() { return noise() * nsc; }
    static inline double blep(double t, double dt) {   // the polyBLEP correction near a step
        if (t < dt) { t /= dt; return t + t - t * t - 1.0; }
        if (t > 1.0 - dt) { t = (t - 1.0) / dt; return t * t + t + t + 1.0; }
        return 0.0;
    }
    inline float square(int j) {   // a band-limited square at partial j
        ph[j] += inc[j]; if (ph[j] >= 1.0) ph[j] -= 1.0;
        const double t = ph[j], dt = inc[j]; double t2 = t + 0.5; if (t2 >= 1.0) t2 -= 1.0;
        return (float)((t < 0.5 ? 1.0 : -1.0) + blep(t, dt) - blep(t2, dt));
    }

    void setup(int k, int note, double s, uint32_t seed) {
        kind = k; sr = s; rng = seed | 1u; nsc = s == 48000.0 ? 1.0f : (float)std::sqrt(s / 48000.0);
        f0 = (float)(440.0 * std::pow(2.0, (std::clamp(note, drumkit::kNoteLo, drumkit::kNoteHi) - 69) / 12.0));
        const Spec& p = spec(k);
        clickDec = (float)std::exp(-1.0 / (0.0035 * sr));
        clickF.set(sr, k == drumkit::Kick ? 3200.0 : 4500.0, 0.9);
        wireF.set(sr, 3800.0, 0.8);
        airK = (float)(1.0 - std::exp(-2.0 * 3.141592653589793 * 9500.0 / sr)); air1 = air2 = wireLp = 0.0f;
        wireAtt = (float)(1.0 - std::exp(-1.0 / (0.001 * sr))); wireRel = (float)(1.0 - std::exp(-1.0 / (0.06 * sr)));
        metDec = (float)std::exp(-1.0 / (std::max(0.005f, p.metalDecay * decayMul) * sr));
        chokeDec = (float)std::exp(-1.0 / (0.018 * sr));
        if (p.family == 1) { metF.set(sr, p.metalHz, 0.7); metF2.set(sr, std::min(sr * 0.4, p.metalHz * 1.6), 0.9); }
        if (p.family == 2) { metF.set(sr, f0 * 1.25, 2.5); }
        if (p.family == 3) { metF.set(sr, p.metalHz * f0 / 261.63, 2.2); }
        if (p.family == 5) {   // each bell a little off the next (no two sleigh bells are alike); its second mode 2.76 x up, shorter
            for (int j = 0; j < kBells; ++j) for (int m = 0; m < 2; ++m) {
                const double f = std::min(sr * 0.45, f0 * 3.2 * (0.82 + 0.055 * j + 0.012 * ((j * 7) % 5)) * (m ? 2.76 : 1.0));
                const double tau = (m ? 0.06 : 0.16) * decayMul * (1.0 - 0.04 * j);
                const double dk = std::exp(-1.0 / (tau * sr)), w = 2.0 * 3.141592653589793 * f / sr;
                const int q = 2 * j + m; jwr[q] = (float)(dk * std::cos(w)); jwi[q] = (float)(dk * std::sin(w)); jr[q] = ji[q] = 0.0f;
            }
            rattle.set(sr, 7000.0, 0.7); rattle.reset();
        }
        if (p.family == 4) { metF.set(sr, p.metalHz * f0 / 261.63, 6.0); metF2.set(sr, 450.0 * f0 / 261.63, 3.0); }
        // metal partials (the classic six inharmonic square waves; the note moves them all)
        static const double ratio[6] = { 1.0, 1.483, 1.800, 2.546, 2.630, 3.897 };
        const double base = f0 * (k == drumkit::RideBell ? 1.0 : 0.52);
        for (int j = 0; j < 6; ++j) { inc[j] = std::min(0.45, base * ratio[j] / sr); }
        if (k == drumkit::Cowbell) { inc[0] = f0 / sr; inc[1] = f0 * 1.48 / sr; }
        nModes = 0;
        for (auto& v : cr) v = 0; for (auto& v : ci) v = 0; for (auto& v : wr) v = 0; for (auto& v : wi) v = 0; for (auto& v : dec) v = 0; for (auto& v : w) v = 0;
        if (p.family == 0) {
            const ModeDef* d = modeDefs();
            for (int m = 0; m < kModes; ++m) {
                const double f = f0 * d[m].alpha / 2.405;
                if (f > sr * 0.45) break;
                const double tau = p.decay * decayMul / (1.0 + f / 900.0) * (m == 0 ? 1.0 : 0.85);
                dec[m] = (float)std::exp(-1.0 / (std::max(0.01, tau) * sr)); w[m] = (float)(2.0 * 3.141592653589793 * f / sr); ++nModes;
            }
            if (p.body > 0.0f) {   // the shell's air: a low resonance under the head (a kick's boom)
                const double fb = std::clamp((double)f0, 30.0, 300.0);
                dec[nModes] = (float)std::exp(-1.0 / ((p.decay * decayMul * 0.35) * sr)); w[nModes] = (float)(2.0 * 3.141592653589793 * fb / sr); ++nModes;
            }
            for (int j = 0; j < kSpots; ++j) {   // the head's shape under the stick, at five spots around the drum's own (a hit picks one)
                const double r0 = std::clamp((double)p.strike + 0.02 * (j - 2), 0.02, 0.97);
                for (int m = 0; m < kModes; ++m) {
                    double wt = 0.0;
                    for (const double dr : { -0.05, 0.0, 0.05 }) wt += std::fabs(std::cyl_bessel_j((double)d[m].m, d[m].alpha * std::clamp(r0 + dr, 0.0, 1.0))) / d[m].peak;
                    wtab[j][m] = (float)(wt / 3.0);
                }
            }
            glideK = (float)std::exp(-1.0 / (p.glideMs * 0.001 * sr)); glideK16 = std::pow(glideK, 16.0f);
            coefs(0.0f);
        }
    }
    void coefs(float glide) {   // the resonators' turn per sample, with the pitch raised by `glide`
        for (int m = 0; m < nModes; ++m) { const float ww = w[m] * (1.0f + glide); wr[m] = dec[m] * std::cos(ww); wi[m] = dec[m] * std::sin(ww); }
    }
    void strike(float vel) {
        const Spec& p = spec(kind);
        if (kind == drumkit::None) return;
        vel = std::clamp(vel * (1.0f + 0.07f * noise()), 0.05f, 1.2f);   // no two hits alike
        hit = 1.0f;
        clickEnv += p.click * snapMul * vel * (0.5f + 0.5f * vel);
        if (p.family == 0) {
            const float* wt0 = wtab[std::min(kSpots - 1, (int)(uni() * kSpots))];
            const int nm = nModes - (p.body > 0.0f ? 1 : 0);
            // the beater or stick lands on a head that is still moving: it damps what was ringing (a fast roll restarts the drum,
            // it does not pile up into a drone)
            for (int m = 0; m < kLanes; ++m) { cr[m] *= 0.3f; ci[m] *= 0.3f; }
            for (int m = 0; m < nm; ++m) {
                const float wt = wt0[m];
                static const float base[kModes] = { 1.0f, 0.75f, 0.6f, 0.55f, 0.45f, 0.4f, 0.35f, 0.3f, 0.28f, 0.25f };
                const float tilt = std::pow(std::clamp(p.bright + toneAdd, 0.02f, 1.0f) * (0.55f + 0.45f * std::min(1.0f, vel)), 0.6f * (float)m);   // harder = brighter
                const float a = vel * wt * base[m] * tilt;
                cr[m] += a;   // an impulse into the resonator: it rings from here
            }
            if (p.body > 0.0f) cr[nModes - 1] += vel * p.body;
            glideNow = p.glide * vel * vel; coefs(glideNow);
            wireAmt = p.wires;
        } else if (p.family == 1 || p.family == 2) {
            metEnv = std::max(metEnv, vel); choked = false;
            if (p.family == 1) metDec = (float)std::exp(-1.0 / (std::max(0.005f, p.metalDecay * decayMul * (0.8f + 0.3f * vel)) * sr));
        } else if (p.family == 3) { metEnv = vel; clapT = 0.0f; }
        else if (p.family == 4) { metEnv = vel; }
        else if (p.family == 5) { metEnv = vel; shakeT = 0.0f; }
    }
    void choke() { if (spec(kind).choke && kind == drumkit::HatOpen) choked = true; }
    bool active() const { return hit > 1e-4f || metEnv > 1e-5f || clickEnv > 1e-5f || std::fabs(lastOut) > 1e-6f || wireEnv > 1e-5f; }
    inline float tick() {
        const Spec& p = spec(kind);
        float out = 0.0f;
        if (p.family == 0) {
            if (glideNow > 1e-4f && ++coefCount >= 16) { coefCount = 0; glideNow *= glideK16; coefs(glideNow); }
            float head = 0.0f, low = 0.0f;
            for (int m = 0; m < kLanes; ++m) {   // all lanes (unused ones are 0): a fixed count the compiler turns into SIMD
                const float r = cr[m] * wr[m] - ci[m] * wi[m], i = cr[m] * wi[m] + ci[m] * wr[m];
                cr[m] = r; ci[m] = i; head += i;
            }
            low = ci[0] + ci[1];
            if (++quiet >= 256) {   // every 256 samples: a head that has died away is stopped (no endless tiny ringing to compute)
                quiet = 0; float e = 0.0f; for (int m = 0; m < kLanes; ++m) e += cr[m] * cr[m] + ci[m] * ci[m];
                if (e < 1e-12f && clickEnv < 1e-6f && wireEnv < 1e-6f) { for (int m = 0; m < kLanes; ++m) cr[m] = ci[m] = 0.0f; hit = 0.0f; lastOut = 0.0f; return 0.0f; }
            }
            out = head;
            if (wireAmt > 0.0f) {   // the snare wires: noise the head's swing keeps buzzing
                const float a = std::fabs(low);
                wireEnv += (a > wireEnv ? wireAtt : wireRel) * (a - wireEnv);
                float lp, bp, hp; wireF.tick(hnoise() * wireEnv, lp, bp, hp);
                wireLp += airK * (bp + 0.25f * hp - wireLp); out += wireAmt * 1.5f * wireLp;   // the wires: a band around 4 kHz, the very top rolled off
            }
        } else if (p.family == 1) {
            // the partials ring-modulated in pairs: sum and difference tones everywhere, a dense clang with no one pitch to hear
            // (six plain squares summed are a chord: it beeps)
            float sq[6]; for (int j = 0; j < 6; ++j) sq[j] = square(j);
            const float ring = (sq[0] * sq[1] + sq[2] * sq[3] + sq[4] * sq[5]) * (1.0f / 3.0f);
            const float src = (1.0f - p.noise) * ring + p.noise * hnoise();
            float lp, bp, hp; metF.tick(src, lp, bp, hp); float lp2, bp2, hp2; metF2.tick(hp, lp2, bp2, hp2);
            out = (hp * 0.6f + bp2 * 0.8f) * metEnv;
            if (kind == drumkit::RideBell || kind == drumkit::Ride) out += bp * metEnv * (kind == drumkit::RideBell ? 0.6f : 0.25f);
            air1 += airK * (out - air1); air2 += airK * (air1 - air2); out = 0.4f * out + 0.6f * air2;   // the top softened, not gone
            metEnv *= choked ? chokeDec : metDec;
        } else if (p.family == 2) {   // cowbell: two square partials through a resonant band
            float sq = 0.0f; for (int j = 0; j < 2; ++j) sq += square(j);
            float lp, bp, hp; metF.tick(sq * 0.5f, lp, bp, hp); out = bp * metEnv * 1.6f; metEnv *= metDec;
        } else if (p.family == 3) {   // clap: three quick slaps, then the room's tail
            const float t = clapT; clapT += (float)(1.0 / sr);
            float e = 0.0f; for (const float at : { 0.0f, 0.009f, 0.019f }) if (t >= at && t < at + 0.03f) e += std::exp(-(t - at) / 0.0045f);
            e += t >= 0.029f ? std::exp(-(t - 0.029f) / std::max(0.02f, p.metalDecay)) * 0.8f : 0.0f;
            float lp, bp, hp; metF.tick(hnoise(), lp, bp, hp); out = bp * e * metEnv * 2.0f;
            if (t > 1.5f) metEnv = 0.0f;
        } else if (p.family == 5) {   // JINGLE: a shake forward (0..60 ms) and the softer one back (110..150 ms); in each, every bell's pellet
            // knocks it at random (~ 70 knocks a second a bell, thinning out), each knock rings that bell's two modes; a hiss of rattle under it
            const float t = shakeT; shakeT += (float)(1.0 / sr);
            float dens = 0.0f;
            if (t < 0.06f) dens = 1.0f - t / 0.06f * 0.6f; else if (t >= 0.11f && t < 0.15f) dens = 0.55f * (1.0f - (t - 0.11f) / 0.04f);
            float y = 0.0f;
            const float pKnock = dens * 70.0f / (float)sr;
            for (int j = 0; j < kBells; ++j) {
                if (dens > 0.0f && uni() < pKnock) { const float a = metEnv * (0.3f + 0.7f * uni()); jr[2 * j] += a; jr[2 * j + 1] += 0.5f * a; }
                for (int m = 0; m < 2; ++m) { const int q = 2 * j + m; const float r = jr[q] * jwr[q] - ji[q] * jwi[q], i = jr[q] * jwi[q] + ji[q] * jwr[q]; jr[q] = r; ji[q] = i; y += i * (m ? 0.6f : 1.0f); }
            }
            float lp, bp, hp; rattle.tick(hnoise() * dens * metEnv, lp, bp, hp);
            out = y * 0.35f + bp * 0.25f;
            if (t > 0.6f) { float e = 0.0f; for (int q = 0; q < 2 * kBells; ++q) e += jr[q] * jr[q] + ji[q] * ji[q]; if (e < 1e-10f) metEnv = 0.0f; }
        } else if (p.family == 4) {   // side stick: the stick on the rim (a hard wooden knock) and a little of the head
            float lp, bp, hp; metF.tick(hnoise() * metEnv, lp, bp, hp); float lp2, bp2, hp2; metF2.tick(hnoise() * metEnv, lp2, bp2, hp2);
            out = bp * 3.0f + bp2 * 1.2f; metEnv *= metDec;
        }
        if (clickEnv > 1e-6f) { float lp, bp, hp; clickF.tick(hnoise() * clickEnv, lp, bp, hp); out += bp * 1.4f; clickEnv *= clickDec; }
        hit *= 0.9995f;
        lastOut = out;
        return out * p.gain;
    }
};

struct DrumRoom {   // a small room around the kit: four combs and two all-passes a side (a little Schroeder room)
    std::vector<float> buf[12]; int len[12] = {}, at[12] = {}; float fb = 0.7f, damp = 0.3f, lp[8] = {};
    void init(double sr) {
        static const double ms[12] = { 25.3, 26.9, 28.9, 30.7, 25.8, 27.4, 29.5, 31.2, 5.0, 1.7, 5.3, 1.9 };
        for (int i = 0; i < 12; ++i) { len[i] = std::max(1, (int)(ms[i] * 0.001 * sr)); buf[i].assign((size_t)len[i], 0.0f); at[i] = 0; }
        for (auto& v : lp) v = 0.0f;
    }
    inline float side(float x, int c) {
        float y = 0.0f;
        for (int i = 4 * c; i < 4 * c + 4; ++i) {
            float& z = buf[i][(size_t)at[i]]; const float o = z; lp[i] += (1.0f - damp) * (o - lp[i]); z = x + fb * lp[i]; y += o;
            if (++at[i] >= len[i]) at[i] = 0;
        }
        y *= 0.25f;
        for (int i = 8 + 2 * c; i < 10 + 2 * c; ++i) { float& z = buf[i][(size_t)at[i]]; const float o = z; z = y + 0.5f * o; y = o - 0.5f * z; if (++at[i] >= len[i]) at[i] = 0; }
        return y;
    }
};

struct DrumMachine {
    static constexpr int kGlobal = 8, kPer = 5, kExtra = kGlobal + drumkit::kSlots * kPer;
    // after kExtra (STEPS/BEAT, REVS): ROOM, PUNCH, BARS (a written song of BARS bars; 0 = the HITS/PATTERN loops), EXHAUST (the drum, 1..8,
    // that pops as an exhaust when the revs fall back; it then leaves the grid); then each drum's sound (DECAY, TONE, SNAP);
    // then each drum's song: kSeqWords numbers of 24 steps each (step = bar * GRID + step in the bar)
    static constexpr int kMore = kExtra + 2, kSnd = kMore + 4, kSeqWords = 32, kSeq = kSnd + 3 * drumkit::kSlots, kExt = kSeq + kSeqWords * drumkit::kSlots, kControls = kExt + 2;   // kExt: what the RPM pedal sends (speed x, volume x)
    // kExtra: STEPS/BEAT (1..4: a step is a beat, an 8th, a triplet, a 16th), REVS (0..1: the tempo rides like an engine: it takes off,
    // idles, and now and then jumps up the rev range and falls back)
    // 0 on, 1 bpm, 2 grid, 3 level, 4 click on, 5 click accents (hits), 6 click accent pattern, 7 click level;
    // then per drum: kind, note, hits, pattern, level
    float ctl[kControls] = {};
    bool force = false;
    double sr = 48000, pos = 0.0; int step = -1; bool wasOn = false;
    int bar = 0, popsLeft = 0, popWait = 0; bool revUp = false; DrumRoom room; float compEnv = 0.0f;
    float sndNow[drumkit::kSlots][3] = {};
    double revT = 0.0, revJump = 0.0, revUntil = 0.0, revNext = 0.0, revRate = 1.0; uint32_t revSeed = 0x9e3779b9u;
    DrumVoice voice[drumkit::kSlots]; int vKind[drumkit::kSlots] = {}, vNote[drumkit::kSlots] = {};
    // the metronome's click
    float clickEnv = 0.0f, clickDec = 0.0f, clickPh = 0.0f, clickInc = 0.0f, clickHit = 0.0f;

    DrumMachine() {
        ctl[0] = 0; ctl[1] = 110; ctl[2] = 4; ctl[3] = 1.0f; ctl[4] = 0; ctl[5] = 1; ctl[6] = 0; ctl[7] = 0.8f; ctl[kExtra] = 1; ctl[kExtra + 1] = 0; ctl[kExt] = 1; ctl[kExt + 1] = 1;
        for (int s = 0; s < drumkit::kSlots; ++s) { float* c = ctl + kGlobal + s * kPer; c[0] = 0; c[1] = 60; c[2] = 0; c[3] = 0; c[4] = 1.0f; }
        for (int s = 0; s < drumkit::kSlots; ++s) { ctl[kSnd + 3 * s] = 1.0f; ctl[kSnd + 3 * s + 1] = 0.0f; ctl[kSnd + 3 * s + 2] = 1.0f; }        // (2026-12-14) a fresh kit plays at once: a rock beat in eighths (kick on 1 and 3, snare on 2 and 4, closed hat on every eighth).
        // It was empty: switching DRUMS on gave silence. Saved presets name every slot, so they are unchanged.
        ctl[2] = 8; ctl[kExtra] = 2;
        const auto slot = [&](int s, int kind, uint16_t m) { float* c = ctl + kGlobal + s * kPer; int h = 0; for (int i = 0; i < 8; ++i) h += m >> i & 1;
            c[0] = (float)kind; c[2] = (float)h; c[3] = (float)drumkit::indexOf(8, m); };
        slot(0, drumkit::Kick, 0x11); slot(1, drumkit::Snare, 0x44); slot(2, drumkit::HatClosed, 0xFF);
    }
    void init(double s) { sr = s; (void)drumkit::table(); room.init(s); clickDec = (float)std::exp(-1.0 / (0.012 * sr)); reset(); }
    void reset() { pos = 0.0; step = -1; wasOn = false; revT = 0.0; revJump = 0.0; revUntil = 0.0; revNext = 0.0; revRate = 1.0; revSeed = 0x9e3779b9u; clickEnv = 0; bar = 0; popsLeft = 0; revUp = false; compEnv = 0.0f; for (int s = 0; s < drumkit::kSlots; ++s) { vKind[s] = -1; voice[s].hit = 0; } }
    bool busy() const { if (clickEnv > 1e-5f) return true; for (const auto& v : voice) if (v.active()) return true; return false; }
    float readout(int which) {   // for the screen: 0 the step now, 1..8 each drum's hit, 9 the click's
        if (which == 0) return (float)step;
        if (which >= 1 && which <= drumkit::kSlots) return voice[which - 1].hit;
        if (which == 9) return clickHit;
        return 0.0f;
    }
    void playStep(int st) {
        const int grid = drumkit::clampGrid(ctl[2]);
        bool hatClosing = false;
        for (int s = 0; s < drumkit::kSlots; ++s) {
            const float* c = ctl + kGlobal + s * kPer; const int k = std::clamp((int)(c[0] + 0.5f), 0, drumkit::kKinds - 1);
            if (k == drumkit::None) continue;
            if (exhaustSlot() == s) continue;
            const int bars = std::clamp((int)(ctl[kMore + 2] + 0.5f), 0, 64);
            if (bars > 0) {   // the written song
                const int b = bar * grid + st, w = b / 24;
                if (w >= kSeqWords || !((uint32_t)(ctl[kSeq + s * kSeqWords + w] + 0.5f) >> (b % 24) & 1u)) continue;
            } else {
                const int hits = drumkit::clampHits(c[2], grid), pat = drumkit::clampPattern(c[3], grid, hits);
                if (!(drumkit::mask(grid, hits, pat) >> st & 1u)) continue;
            }
            const float vel = st == 0 ? 0.95f : 0.85f;   // beat one a little stronger; LEVEL is the drum's loudness, not how hard it is hit
            if (k == drumkit::HatClosed || k == drumkit::HatPedal) hatClosing = true;
            voice[s].strike(vel);
        }
        if (hatClosing) for (auto& v : voice) v.choke();
        if (ctl[4] >= 0.5f) {   // the metronome: every step clicks; the accents are red, higher and louder
            const int hits = drumkit::clampHits(ctl[5], grid), pat = drumkit::clampPattern(ctl[6], grid, hits);
            const bool acc = drumkit::mask(grid, hits, pat) >> st & 1u;
            clickEnv = acc ? 1.0f : 0.55f; clickInc = (float)((acc ? 1760.0 : 1175.0) / sr); clickPh = 0.0f; clickHit = acc ? 1.0f : 0.6f;
        }
    }
    int exhaustSlot() const { const int e = (int)(ctl[kMore + 3] + 0.5f); return e >= 1 && e <= drumkit::kSlots && ctl[kExtra + 1] > 0.0f ? e - 1 : -1; }
    void process(float* b, size_t n) {
        struct Ftz { unsigned c = _mm_getcsr(); Ftz() { _mm_setcsr(c | 0x8040u); } ~Ftz() { _mm_setcsr(c); } } ftz;   // denormals to zero while the kit runs: dying rings get no slower
        // the host's fade (force) keeps a PLAYING kit going for its 12 ms; it never starts a switched-off one again (that restarted the bar,
        // hit beat one, rang, faded again ... forever: a DRUMS switched off kept playing)
        const bool on = ctl[0] >= 0.5f || (force && wasOn);
        // a drum whose kind or note changed is rebuilt (between blocks: the hit in flight stops)
        for (int s = 0; s < drumkit::kSlots; ++s) {
            const float* c = ctl + kGlobal + s * kPer;
            const int k = std::clamp((int)(c[0] + 0.5f), 0, drumkit::kKinds - 1), nt = std::clamp((int)(c[1] + 0.5f), drumkit::kNoteLo, drumkit::kNoteHi);
            const float dm = std::clamp(ctl[kSnd + 3 * s], 0.2f, 4.0f), ta = std::clamp(ctl[kSnd + 3 * s + 1], -0.6f, 0.6f), sm = std::clamp(ctl[kSnd + 3 * s + 2], 0.0f, 3.0f);
            if (dm != sndNow[s][0] || ta != sndNow[s][1] || sm != sndNow[s][2]) { sndNow[s][0] = dm; sndNow[s][1] = ta; sndNow[s][2] = sm; voice[s].decayMul = dm; voice[s].toneAdd = ta; voice[s].snapMul = sm; vKind[s] = -1; }
            if (k != vKind[s] || nt != vNote[s]) { vKind[s] = k; vNote[s] = nt; voice[s].setup(k, nt, sr, 0x1234567u + 7919u * (uint32_t)s); }
        }
        if (!on && !busy()) { wasOn = false; return; }
        if (on && !wasOn) { pos = 0.0; step = -1; revT = 0.0; revJump = 0.0; revUntil = 0.0; revNext = 5.0; revSeed = 0x9e3779b9u; bar = 0; popsLeft = 0; revUp = false; }   // switched on: the bar starts now, on beat one
        wasOn = on;
        const int grid = drumkit::clampGrid(ctl[2]);
        const int div = std::clamp((int)(ctl[kExtra] + 0.5f), 1, 4);
        const double revs = std::clamp((double)ctl[kExtra + 1], 0.0, 1.0);
        double stepLen = 60.0 / (std::clamp((double)ctl[1], 20.0, 300.0) * div) * sr;
        stepLen /= std::clamp((double)ctl[kExt], 0.25, 4.0);   // RPM's MULT: the whole sequence (and the engine's revs) faster
        if (revs > 0.0 && on) {   // the engine: a take-off from a crawl, then idle with sudden revs up (held a moment, then back down)
            const double dt = (double)n / sr; revT += dt;
            const auto rnd = [this] { revSeed = revSeed * 1664525u + 1013904223u; return (double)(revSeed >> 8) / 16777216.0; };
            if (revT >= revNext) { revJump = 0.25 + 0.75 * rnd(); revUntil = revT + 0.4 + 1.6 * rnd(); revNext = revUntil + 1.5 + 4.0 * rnd(); }
            const bool up = revT < revUntil;
            if (revUp && !up && exhaustSlot() >= 0) { popsLeft = 1 + (int)(revJump * 5.0 * (0.5 + rnd())); popWait = (int)((0.02 + 0.08 * rnd()) * sr); }   // the revs fall: the exhaust pops
            revUp = up;
            const double takeoff = revT < 4.0 ? 0.35 + 0.65 * (revT / 4.0) * (revT / 4.0) : 1.0;   // 4 s from a third of the speed up to idle
            const double target = takeoff * (1.0 + (revT < revUntil ? revs * revJump * 2.0 : 0.0));
            const double a = 1.0 - std::exp(-dt / (target > revRate ? 0.08 : 0.35));   // revs up fast, falls back slower
            revRate += (target - revRate) * a;
            stepLen /= std::max(0.2, revRate);
        }
        const float lvl = std::clamp(ctl[3], 0.0f, 2.0f) * 0.5f * std::clamp(ctl[kExt + 1], 0.0f, 2.0f), clk = std::clamp(ctl[7], 0.0f, 2.0f) * 0.25f;
        const float punch = std::clamp(ctl[kMore + 1], 0.0f, 1.0f), rm = std::clamp(ctl[kMore], 0.0f, 1.0f) * 0.8f;
        const float cAtt = 1.0f - std::exp(-1.0f / (0.004f * (float)sr)), cRel = 1.0f - std::exp(-1.0f / (0.09f * (float)sr));
        float pan[drumkit::kSlots], lv[drumkit::kSlots];
        for (int s = 0; s < drumkit::kSlots; ++s) { pan[s] = DrumVoice::spec(vKind[s]).pan; lv[s] = std::clamp(ctl[kGlobal + s * kPer + 4], 0.0f, 2.0f); }
        for (size_t i = 0; i < n; ++i) {
            if (on) {
                if (step < 0) { step = 0; pos = 0.0; playStep(0); }
                else if ((pos += 1.0) >= stepLen) {
                    pos -= stepLen; step = (step + 1) % grid;
                    if (step == 0) { const int bars = std::clamp((int)(ctl[kMore + 2] + 0.5f), 0, 64); bar = bars > 0 ? (bar + 1) % bars : 0; }
                    playStep(step);
                }
                if (popsLeft > 0 && --popWait <= 0) {   // an exhaust pop: louder and softer at random, ragged gaps
                    const int e = exhaustSlot();
                    revSeed = revSeed * 1664525u + 1013904223u; const float r = (float)(revSeed >> 8) / 16777216.0f;
                    if (e >= 0) voice[e].strike(0.45f + 0.7f * r);
                    --popsLeft; popWait = (int)((0.035 + 0.15 * r) * sr);
                }
            }
            float L = 0.0f, R = 0.0f;
            for (int s = 0; s < drumkit::kSlots; ++s) {
                if (vKind[s] <= 0) continue;
                DrumVoice& v = voice[s];
                if (!v.active()) continue;
                const float x = v.tick() * lv[s];
                L += x * (1.0f - pan[s]); R += x * (1.0f + pan[s]);
            }
            float c = 0.0f;
            if (clickEnv > 1e-5f) { clickPh += clickInc; if (clickPh >= 1.0f) clickPh -= 1.0f; c = std::sin(6.2831853f * clickPh) * clickEnv * clk; clickEnv *= clickDec; }
            if (punch > 0.0f) {   // PUNCH: the kit squeezed (fast attack, quick release) and driven a little, as a mixed kit is
                const float a = std::max(std::fabs(L), std::fabs(R));
                compEnv += (a > compEnv ? cAtt : cRel) * (a - compEnv);
                const float th = 0.25f, g = compEnv > th ? std::pow(th / compEnv, 0.75f * punch) : 1.0f, mk = 1.0f + 1.5f * punch;
                L = std::tanh(L * g * mk * (1.0f + punch)) / (1.0f + 0.5f * punch); R = std::tanh(R * g * mk * (1.0f + punch)) / (1.0f + 0.5f * punch);
            }
            if (rm > 0.0f) { const float m = 0.5f * (L + R); const float rl = room.side(m, 0), rr = room.side(m, 1); L += rm * rl; R += rm * rr; }
            b[2 * i] += L * lvl + c; b[2 * i + 1] += R * lvl + c;
        }
        clickHit *= std::pow(0.9995f, (float)n);
        if (step >= grid) step = 0;
    }
};

// RPM (a development pedal: NOT FOR THE VST3). It makes no sound: it rides just before DRUMS on the board (it cannot be moved alone)
// and hands the drums a VOLUME and a MULT (the speed of the whole sequence, x0.25..x4). Made for an expression pedal (a foot on the
// gas): the host maps the pedal to MULT and the drums, and the engine kit's revs, speed up under the foot.
// RPM (2026-12-04): a THROTTLE (a foot switch: held = gas) revs a virtual engine; the revs drive the pedals it is LINKED to
// (DRUMS: their tempo, ENGINE: its revs instead of the guitar, RAIN: more drops and more frequent thunder). Alone it makes no sound.
// The gas is the THROTTLE knob (screen / automation) OR a real foot switch on the sound card's Line In, found by
// itself (Recording/Footswitch.h): plug it in, put RPM on the board, press = gas. Both work together (either one = gas).
//   held:     x climbs like an engine under load -- its pull depends on where the revs are (a torque curve):
//             lazy off idle, strongest in the middle, fading before the top:
//               dx/dt = 1.7 T(x) sqrt(1 - x) / s,  T(x) = 0.35 + 0.65 exp(-((x - 0.45) / 0.32)^2)
//             (idle -> 90 % in ~1.3 s; the last bit up to the top comes slowly, like the red line approaching)
//   released: x falls like revs dropping, the higher it is the faster it falls (engine braking), settling softly at idle:
//               dx/dt = -x (0.7 + 3.5 x) / s
//   A short tap = a short blip up and the fall after it; quick taps hold the revs part-way, like feathering the gas.
// x 0 = idle, 1 = the top. The pedals get the multiplier r = 1 + (MULT - 1) x  (MULT: the top, 1..4; 1 + x when MULT is 1).
struct DrumRpm {
    bool force = false;
    float on = 0, volume = 1.0f, mult = 2.0f, engine = 0.0f, drums = 1.0f, rain = 0.0f, throttle = 0.0f;   // engine / drums / rain: the links (0 off, 1 on)
    double sr = 48000; float x = 0.0f;
    bool wanting = false;
    // (2026-12-15) the foot switch is looked for once the pedal is USED (its first block on the board), not while it merely exists: every amp
    // makes every pedal, so the sound card's input was opened as soon as an amp loaded (the plugin, every test). The watcher thread starts
    // here, so the audio thread's want() is only an atomic add.
    DrumRpm() { footswitch::prepare(); }
    ~DrumRpm() { if (wanting) footswitch::want(false); }
    DrumRpm(const DrumRpm&) = delete;
    DrumRpm& operator=(const DrumRpm&) = delete;
    static float torque(float v) { const float d = (v - 0.45f) / 0.32f; return 0.35f + 0.65f * std::exp(-d * d); }
    bool gas() const { return throttle >= 0.5f || footswitch::held(); }
    void init(double s) { sr = s; x = 0.0f; }
    void reset() { x = 0.0f; }
    float top() const { return mult > 1.001f ? mult : 2.0f; }
    float ratio() const { return 1.0f + (top() - 1.0f) * x; }
    void process(float*, size_t n) {   // only the revs move: the sound passes untouched
        if (!wanting) { wanting = true; footswitch::want(true); }
        const float dt = (float)((double)n / sr);
        if (gas()) {
            // small steps (a big audio block must not overshoot the curve)
            const int steps = std::max(1, (int)std::ceil(dt / 0.002f));
            const float h = dt / (float)steps;
            for (int k = 0; k < steps; ++k) x += 1.7f * torque(x) * std::sqrt(std::max(0.0f, 1.0f - x)) * h;
        }
        else { const float k = 0.7f + 3.5f * x; x -= x * (1.0f - std::exp(-dt * k)); if (x < 1e-4f) x = 0.0f; }
        x = std::clamp(x, 0.0f, 1.0f);
    }
    // 0 the multiplier, 1 the revs shown (800 idle .. 7000), 2 x, 3 a foot switch was found (1/0), 4 the gas is down (1/0)
    float readout(int w) const {
        return w == 0 ? ratio() : w == 1 ? 800.0f + 6200.0f * x : w == 2 ? x : w == 3 ? (footswitch::present() ? 1.0f : 0.0f) : w == 4 ? (gas() ? 1.0f : 0.0f) : 0.0f;
    }
};

} // namespace pedals
