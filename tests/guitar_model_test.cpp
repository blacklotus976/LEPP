// guitar_model_test.cpp -- offline checks of the headless Floyd guitar model
// (LEPPDLL/src/Engines/GuitarSimulation/HeadlessFloydModel). Every check measures
// the AUDIO the model renders, not the numbers it reports.
//
//   guitar_model_test.exe [wav-dir]     wav-dir: also write demo phrases to listen to
#include "HeadlessFloydModel.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

using namespace hfloyd;
static int gFail = 0, gPass = 0;
#define CHECK(cond, ...) do { if (cond) { ++gPass; std::printf("  ok   "); } else { ++gFail; std::printf("  FAIL "); } std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

static std::vector<float> run(Model& m, double seconds) {
    std::vector<float> v((size_t)(seconds * 48000.0 * 4));
    const int sr = (int)std::lround(m.view().stringCount ? 0 : 0);   // unused
    (void)sr;
    return v;
}

struct Rig {
    Model m; double sr;
    explicit Rig(double rate = 48000) : sr(rate) { m.init(rate); m.knobs.gain[0] = m.knobs.gain[1] = m.knobs.gain[2] = m.knobs.gain[3] = 0.f; m.setPickup(NeckH); }
    std::vector<float> render(double sec) { std::vector<float> o((size_t)(sec * sr)); m.render(o.data(), (int)o.size()); return o; }
};

// Fundamental by a YIN difference function, searched near `guess` Hz (± 5 semitones).
static double pitchOf(const std::vector<float>& x, double sr, double guess, size_t from = 0) {
    const int W = (int)std::min<size_t>(x.size() - from, (size_t)(sr * 0.25)) / 2;
    const int lo = std::max(2, (int)(sr / (guess * 1.35))), hi = (int)(sr / (guess / 1.35));
    if (hi + W >= (int)(x.size() - from)) return 0;
    std::vector<double> d(hi + 2, 0.0), cm(hi + 2, 1.0);
    double run = 0;
    for (int t = 1; t <= hi + 1; ++t) {
        double s = 0;
        for (int i = 0; i < W; ++i) { const double e = x[from + i] - x[from + i + t]; s += e * e; }
        d[t] = s; run += s; cm[t] = s * t / std::max(1e-20, run);
    }
    int best = -1;
    for (int t = lo; t <= hi; ++t) if (cm[t] < 0.15 && cm[t] <= cm[t - 1] && cm[t] <= cm[t + 1]) { best = t; break; }
    if (best < 0) { best = lo; for (int t = lo; t <= hi; ++t) if (cm[t] < cm[best]) best = t; }
    const double a = cm[best - 1], b = cm[best], c = cm[best + 1], den = a - 2 * b + c;
    const double off = std::fabs(den) > 1e-12 ? 0.5 * (a - c) / den : 0;
    return sr / (best + off);
}
static double cents(double f, double ref) { return f > 0 && ref > 0 ? 1200.0 * std::log2(f / ref) : 9999; }
static double rms(const std::vector<float>& x, double sr, double t0, double t1) {
    size_t a = (size_t)(t0 * sr), b = std::min(x.size(), (size_t)(t1 * sr)); double s = 0;
    for (size_t i = a; i < b; ++i) s += (double)x[i] * x[i];
    return std::sqrt(s / std::max<size_t>(1, b - a));
}
// share of energy above `hz` (one-pole split), a brightness / noise measure
static double highShare(const std::vector<float>& x, double sr, double t0, double t1, double hz) {
    const double k = std::exp(-2 * 3.14159265 * hz / sr); double lp = 0, all = 0, hi = 0;
    for (size_t i = (size_t)(t0 * sr); i < std::min(x.size(), (size_t)(t1 * sr)); ++i) { lp = (1 - k) * x[i] + k * lp; const double h = x[i] - lp; hi += h * h; all += (double)x[i] * x[i]; }
    return hi / std::max(1e-20, all);
}
static double goertzel(const std::vector<float>& x, double sr, double hz, double t0, double t1) {
    const double w = 2 * 3.14159265358979 * hz / sr, c = 2 * std::cos(w); double s1 = 0, s2 = 0;
    for (size_t i = (size_t)(t0 * sr); i < std::min(x.size(), (size_t)(t1 * sr)); ++i) { const double s = x[i] + c * s1 - s2; s2 = s1; s1 = s; }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
}
static void writeWav(const std::string& path, const std::vector<float>& x, int sr) {
    FILE* f = nullptr; if (fopen_s(&f, path.c_str(), "wb") || !f) return;
    const uint32_t n = (uint32_t)x.size(), bytes = n * 2;
    auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); }; auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
    fwrite("RIFF", 1, 4, f); u32(36 + bytes); fwrite("WAVEfmt ", 1, 8, f); u32(16); u16(1); u16(1); u32(sr); u32(sr * 2); u16(2); u16(16);
    fwrite("data", 1, 4, f); u32(bytes);
    for (float v : x) { const int16_t s = (int16_t)std::lround(std::clamp(v, -1.f, 1.f) * 32000); fwrite(&s, 2, 1, f); }
    fclose(f);
}

static const double kStd[6] = { 82.41, 110.0, 146.83, 196.0, 246.94, 329.63 };

int main(int argc, char** argv) {
    (void)run;
    const std::string wavDir = argc > 1 ? argv[1] : "";

    std::printf("[open strings, three sample rates]\n");
    for (double sr : { 44100.0, 48000.0, 96000.0 }) {
        double worst = 0;
        for (int s = 0; s < 6; ++s) {
            Rig r(sr); r.m.pluck(s, 0.8f); auto x = r.render(1.0);
            const double c = cents(pitchOf(x, sr, kStd[s], (size_t)(0.3 * sr)), kStd[s]);
            if (std::getenv("GMT_VERBOSE")) std::printf("     string %d: %+.2f cents\n", s, c);
            worst = std::max(worst, std::fabs(c));
        }
        CHECK(worst < 3.0, "%.0f Hz: every open string within %.2f cents of standard tuning", sr, worst);
    }

    std::printf("[frets and the fretless half]\n");
    {   Rig r; r.m.pressFret(3, 0, 5); r.m.pluck(3, 0.8f); auto x = r.render(1.0);
        const double c = cents(pitchOf(x, r.sr, 261.63, 14400), 261.63);
        CHECK(std::fabs(c) < 4, "G string, fret 5 = C4 (%+.1f cents)", c); }
    {   Rig r; r.m.pressFret(5, 0, 12); r.m.pluck(5, 0.8f); auto x = r.render(1.0);
        const double c = cents(pitchOf(x, r.sr, 659.26, 14400), 659.26);
        CHECK(std::fabs(c) < 4, "high E, fret 12 = E5 (%+.1f cents)", c); }
    {   Rig r; r.m.pressFret(2, 0, 7); r.m.pluck(2, 0.8f); auto x = r.render(1.0);
        const double c = cents(pitchOf(x, r.sr, 220.0, 14400), 220.0);
        CHECK(std::fabs(c) < 4, "fretless D, finger on the 7th line = A3 (%+.1f cents)", c); }
    {   // the same finger anywhere in slot 5 gives fret 5 on a fretted string, but slides on a fretless one
        double fr[3], fl[3]; const double pos[3] = { 0.25, 0.5, 0.75 };
        for (int k = 0; k < 3; ++k) {
            const float mm = (float)(fretMm(4) + (fretMm(5) - fretMm(4)) * pos[k]);
            Rig a; a.m.press(4, 0, mm); a.m.pluck(4, 0.8f); auto xa = a.render(0.8); fr[k] = pitchOf(xa, a.sr, 329.63, 14400);
            Rig b; b.m.press(1, 0, mm); b.m.pluck(1, 0.8f); auto xb = b.render(0.8); fl[k] = pitchOf(xb, b.sr, 146.8, 14400);
        }
        CHECK(std::fabs(cents(fr[2], fr[0])) < 2, "fretted B: finger at 25%% / 75%% of the slot, same note (%.1f cents apart)", cents(fr[2], fr[0]));
        CHECK(cents(fl[2], fl[0]) > 40, "fretless A: the same move raises it %.0f cents", cents(fl[2], fl[0]));
    }

    std::printf("[bends]\n");
    {   Rig r; r.m.pressFret(5, 0, 12); r.m.pluck(5, 0.8f); r.render(0.05);
        const float mm = r.m.bendForSemitones(5, 2.f); r.m.bend(5, mm); auto x = r.render(1.0);
        const double c = cents(pitchOf(x, r.sr, 740, 24000), 659.26);
        CHECK(std::fabs(c - 200) < 12, "high E at fret 12, bent %.1f mm sideways: +%.0f cents (asked +200)", mm, c); }
    {   // a bend pulls the locked saddle: the floating bridge leans and the other strings go flat
        Rig r; r.m.pluck(0, 0.8f); r.m.pressFret(5, 0, 12); r.m.bend(5, r.m.bendForSemitones(5, 2.f)); auto x = r.render(1.2);
        const double c = cents(pitchOf(x, r.sr, 82.41, 36000), 82.41);
        CHECK(c < -5 && c > -80, "bending the high E pulls the open low E flat by %.0f cents (a real Floyd does)", c); }

    std::printf("[tremolo bar, both ways]\n");
    double pushC[6], pullC[6];
    for (int s = 0; s < 6; ++s) {
        Rig a; a.m.pluck(s, 0.8f); a.m.setBar(1.f); auto xa = a.render(1.0); pushC[s] = cents(pitchOf(xa, a.sr, kStd[s] * 0.7, 30000), kStd[s]);
        Rig b; b.m.pluck(s, 0.8f); b.m.setBar(-1.f); auto xb = b.render(1.0); pullC[s] = cents(pitchOf(xb, b.sr, kStd[s] * 1.3, 30000), kStd[s]);
    }
    CHECK(*std::max_element(pushC, pushC + 6) < -100, "full push dives every string (%.0f .. %.0f cents)", *std::min_element(pushC, pushC + 6), *std::max_element(pushC, pushC + 6));
    CHECK(*std::min_element(pullC, pullC + 6) > 100, "full pull raises every string (%.0f .. %.0f cents)", *std::min_element(pullC, pullC + 6), *std::max_element(pullC, pullC + 6));
    {   Rig r; r.m.pluck(2, 0.8f); r.m.setBar(-1.f); r.render(0.5); r.m.setBar(0.f, false); auto x = r.render(1.5);
        const double c = cents(pitchOf(x, r.sr, 146.83, (size_t)(1.0 * r.sr)), 146.83);
        CHECK(std::fabs(c) < 2, "let go of the bar: the bridge flutters and settles back in tune (%+.2f cents after 1 s)", c); }

    std::printf("[trigger levers]\n");
    {   double own = 0, other = 0;
        Rig r; r.m.pluck(3, 0.8f); r.m.pluck(0, 0.8f); r.render(0.05); r.m.setTrigger(3, 1.f); auto x = r.render(1.0);
        own = cents(pitchOf(x, r.sr, 196 * 1.3, 24000), 196.0);
        Rig o; o.m.pluck(0, 0.8f); o.m.setTrigger(3, 1.f); auto y = o.render(1.0); other = cents(pitchOf(y, o.sr, 82.41, 24000), 82.41);
        CHECK(own > 150, "G trigger pulled fully: G goes up %.0f cents", own);
        CHECK(std::fabs(other) < 1, "and the low E does not move (%+.2f cents)", other); }
    {   // pull the bar half way, push the G trigger the same amount: G keeps its note
        auto gCents = [](float trig) { Rig r; r.m.pluck(3, 0.8f); r.m.setBar(-0.5f); r.m.setTrigger(3, trig); auto x = r.render(1.0); return cents(pitchOf(x, r.sr, 196, 24000), 196.0); };
        float lo = -1, hi = 0;
        for (int k = 0; k < 18; ++k) { const float mid = 0.5f * (lo + hi); if (gCents(mid) > 0) hi = mid; else lo = mid; }
        const float t = 0.5f * (lo + hi); const double left = gCents(t);
        Rig o; o.m.pluck(0, 0.8f); o.m.setBar(-0.5f); o.m.setTrigger(3, t); auto y = o.render(1.0);
        Rig p; p.m.pluck(0, 0.8f); p.m.setBar(-0.5f); auto z = p.render(1.0);
        const double moved = cents(pitchOf(y, o.sr, 90, 24000), pitchOf(z, p.sr, 90, 24000));
        CHECK(std::fabs(left) < 3 && t > -1, "bar pulled 50%%, G trigger pushed %.0f%%: G stays at %+.1f cents", -t * 100, left);
        CHECK(std::fabs(moved) < 1, "while the low E still follows the bar (trigger moves it %+.2f cents)", moved); }

    std::printf("[where the finger lands on a fretted string]\n");
    {   const float wire = (float)fretMm(7), behind = (float)(fretMm(7) - (fretMm(7) - fretMm(6)) * 0.3), far = (float)(fretMm(7) - (fretMm(7) - fretMm(6)) * 0.92);
        Rig a; a.m.tap(5, 0, wire, 0.9f); auto xa = a.render(1.5);
        Rig b; b.m.tap(5, 0, behind, 0.9f); auto xb = b.render(1.5);
        Rig c; c.m.press(5, 0, far); c.m.pluck(5, 0.9f); auto xc = c.render(1.0);
        Rig d; d.m.press(5, 0, behind); d.m.pluck(5, 0.9f); auto xd = d.render(1.0);
        const double pa = pitchOf(xa, a.sr, 493.9, 4800), pb = pitchOf(xb, b.sr, 493.9, 4800);
        const double ra = rms(xa, a.sr, 1.0, 1.2) / rms(xa, a.sr, 0.05, 0.15), rb = rms(xb, b.sr, 1.0, 1.2) / rms(xb, b.sr, 0.05, 0.15);
        CHECK(std::fabs(cents(pa, pb)) < 3, "tap on the wire and just behind it: same note B4 (%.1f cents apart)", cents(pa, pb));
        CHECK(highShare(xa, a.sr, 0, 0.03, 3000) > highShare(xb, b.sr, 0, 0.03, 3000), "on the wire the attack is brighter (%.3f vs %.3f above 3 kHz)", highShare(xa, a.sr, 0, 0.03, 3000), highShare(xb, b.sr, 0, 0.03, 3000));
        CHECK(ra < rb * 0.8, "and the finger on the metal damps it: %.2f of the attack left at 1 s, vs %.2f behind the wire", ra, rb);
        const double hc = highShare(xc, c.sr, 0.05, 0.4, 2500), hd = highShare(xd, d.sr, 0.05, 0.4, 2500);
        CHECK(hc > hd * 1.3, "finger far back in the slot buzzes: %.3f vs %.3f of the sound above 2.5 kHz", hc, hd);
    }

    std::printf("[slides]\n");
    {   Rig a; a.m.pressFret(1, 0, 5); a.m.pluck(1, 0.8f); a.render(0.3);
        std::vector<double> fl;
        for (int k = 1; k <= 10; ++k) { a.m.press(1, 0, (float)(fretMm(5) + (fretMm(7) - fretMm(5)) * k / 10.0)); auto x = a.render(0.12); fl.push_back(pitchOf(x, a.sr, 150, 0)); }
        int steps = 0; for (size_t k = 1; k < fl.size(); ++k) if (cents(fl[k], fl[k - 1]) > 4) ++steps;
        CHECK(steps >= 7, "fretless A slid from 5 to 7: glides (%d of 9 steps move)", steps);
        Rig b; b.m.pressFret(4, 0, 5); b.m.pluck(4, 0.8f); b.render(0.3);
        std::vector<double> fr;
        for (int k = 1; k <= 10; ++k) { b.m.press(4, 0, (float)(fretMm(4.6) + (fretMm(6.6) - fretMm(4.6)) * k / 10.0)); auto x = b.render(0.12); fr.push_back(pitchOf(x, b.sr, 360, 0)); }
        int jumps = 0; for (size_t k = 1; k < fr.size(); ++k) if (cents(fr[k], fr[k - 1]) > 50) ++jumps;
        CHECK(jumps == 2, "fretted B slid across two frets: two semitone steps (%d)", jumps);
    }

    std::printf("[pinch harmonic, pull-off, mute, sustainer]\n");
    {   // node at 1/6 of the string -> the 6th harmonic is the loudest partial
        auto partials = [](bool pinch) { Rig r; r.m.setPickup(BridgeH); if (pinch) r.m.pinch(5, 0.9f, 108.f, 0); else r.m.pluck(5, 0.9f, 108.f); auto x = r.render(0.6);
            std::vector<double> p; for (int k = 1; k <= 10; ++k) p.push_back(goertzel(x, r.sr, 329.63 * k, 0.1, 0.5)); return p; };
        const auto pp = partials(true), pl = partials(false);
        const int top = (int)(std::max_element(pp.begin(), pp.end()) - pp.begin()) + 1;
        CHECK(top == 6 && pp[5] > 2 * pp[0], "pinch at 108 mm from the bridge: harmonic %d is the loudest, %.0fx the fundamental (plain pluck: %d)", top, pp[5] / std::max(1e-20, pp[0]), (int)(std::max_element(pl.begin(), pl.end()) - pl.begin()) + 1); }
    {   Rig r; r.m.pressFret(3, 0, 5); r.m.pluck(3, 0.8f); r.render(0.3); r.m.lift(3, 0, 0.8f); auto x = r.render(0.8);
        const double f = pitchOf(x, r.sr, 196, 4800);
        CHECK(std::fabs(cents(f, 196)) < 5 && rms(x, r.sr, 0.1, 0.3) > 0.01, "pull-off from fret 5 sounds the open G (%.1f Hz)", f); }
    {   Rig a; a.m.pluck(1, 0.8f); auto xa = a.render(1.0);
        Rig b; b.m.mute(1, 1.f); b.m.pluck(1, 0.8f); auto xb = b.render(1.0);
        CHECK(rms(xb, b.sr, 0.4, 0.6) < 0.2 * rms(xa, a.sr, 0.4, 0.6), "palm mute: %.0f%% of the open level at 0.5 s", 100 * rms(xb, b.sr, 0.4, 0.6) / rms(xa, a.sr, 0.4, 0.6)); }
    {   Rig a; a.m.pluck(4, 0.8f); auto xa = a.render(8.0);
        Rig b; b.m.knobs.sustain = true; b.m.pluck(4, 0.8f); auto xb = b.render(8.0);
        const double off = rms(xa, a.sr, 7, 8) / rms(xa, a.sr, 1, 2), on = rms(xb, b.sr, 7, 8) / rms(xb, b.sr, 1, 2);
        CHECK(on > 0.5 && off < 0.3, "sustainer holds the B at 8 s (%.2f of its 1 s level; %.2f without it)", on, off);
        Rig c; c.m.knobs.sustain = true; c.m.pluck(4, 0.8f); c.render(2.0); c.m.mute(4, 1.f); auto xc = c.render(1.5);
        if (std::getenv("GMT_VERBOSE")) { auto v = c.m.view(); for (int k = 0; k < 6; ++k) std::printf("     s%d lvl %.4f mute %.2f\n", k, v.s[k].level, v.s[k].mute); }
        CHECK(rms(xc, c.sr, 1.0, 1.5) < 0.05 * rms(xb, b.sr, 3.0, 3.5), "and a hand on the string silences it even with the sustainer on (%.4f vs %.4f)", rms(xc, c.sr, 1.0, 1.5), rms(xb, b.sr, 3.0, 3.5)); }

    std::printf("[mini piano]\n");
    {   Rig r; r.m.pianoKey(9, true, 0.8f); auto x = r.render(0.6);
        const double f = pitchOf(x, r.sr, 440, 4800);
        CHECK(std::fabs(cents(f, 440 * std::sqrt(1 + 3e-4))) < 4, "key A plays A4 (%.1f Hz)", f);
        r.m.pianoKey(9, false); auto y = r.render(0.6);
        CHECK(rms(y, r.sr, 0.4, 0.6) < 0.05 * rms(x, r.sr, 0.1, 0.3), "and the damper stops it when the key comes up"); }

    std::printf("[the same string at any sample rate]\n");
    {   auto decay = [](double sr) { Rig r(sr); r.m.pluck(1, 0.8f); auto x = r.render(4.0); return rms(x, sr, 3.0, 3.5) / rms(x, sr, 0.2, 0.7); };
        const double a = decay(44100), b = decay(96000);
        CHECK(std::fabs(std::log(a / b)) < 0.25, "open A after 3 s: %.3f of its level at 44.1 kHz, %.3f at 96 kHz", a, b); }

    std::printf("[stress: random hands for 20 s]\n");
    {   Rig r; uint32_t seed = 7; auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.f; };
        bool bad = false; float peak = 0;
        for (int blk = 0; blk < 20 * 48000 / 256; ++blk) {
            const int s = (int)(rnd() * 6);
            switch ((int)(rnd() * 12)) {
                case 0: r.m.pluck(s, rnd()); break; case 1: r.m.pinch(s, rnd(), 30 + 150 * rnd(), 0); break;
                case 2: r.m.press(s, (int)(rnd() * 4), 600 * rnd()); break; case 3: r.m.lift(s, (int)(rnd() * 4), rnd()); break;
                case 4: r.m.tap(s, 0, 600 * rnd(), rnd()); break; case 5: r.m.bend(s, 30 * rnd() - 5); break;
                case 6: r.m.setBar(2 * rnd() - 1, rnd() > 0.3f); break; case 7: r.m.setTrigger(s, 2 * rnd() - 1); break;
                case 8: r.m.setPickup((int)(rnd() * 4)); r.m.knobs.sustain = rnd() > 0.5f; r.m.knobs.susHarmonic = rnd(); break;
                case 9: r.m.pianoKey((int)(rnd() * 12), rnd() > 0.4f, rnd()); break; case 10: r.m.mute(s, rnd() > 0.7f ? rnd() : 0.f); break;
                default: r.m.knobs.gain[r.m.pickup()] = rnd(); break;
            }
            std::vector<float> o(256); r.m.render(o.data(), 256);
            for (float v : o) { if (!std::isfinite(v)) bad = true; peak = std::max(peak, std::fabs(v)); }
        }
        CHECK(!bad && peak <= 1.f, "no NaN, output inside +-1 (peak %.2f)", peak); }

    if (!wavDir.empty()) {
        Rig r; std::vector<float> all;
        auto add = [&](double sec) { auto x = r.render(sec); all.insert(all.end(), x.begin(), x.end()); };
        r.m.setPickup(BridgeH); r.m.knobs.gain[0] = 0.35f;
        for (int s = 0; s < 6; ++s) { r.m.pluck(s, 0.8f); add(0.25); } add(1.0);
        r.m.pressFret(5, 0, 12); r.m.pluck(5, 0.9f); add(0.3); for (int k = 1; k <= 20; ++k) { r.m.bend(5, r.m.bendForSemitones(5, 2.f) * k / 20.f); add(0.02); } add(0.6); r.m.bend(5, 0); add(0.4); r.m.liftAll(5);
        r.m.pressFret(2, 0, 5); r.m.pluck(2, 0.9f); for (int k = 0; k <= 60; ++k) { r.m.press(2, 0, (float)fretMm(5 + 2 * k / 60.0)); add(0.015); } add(0.8); r.m.liftAll(2);
        for (int s = 0; s < 6; ++s) r.m.pluck(s, 0.9f); add(0.2); for (int k = 0; k <= 30; ++k) { r.m.setBar(k / 30.f); add(0.02); } r.m.setBar(0, false); add(1.2);
        for (int s = 0; s < 6; ++s) r.m.pluck(s, 0.9f); add(0.2); for (int k = 0; k <= 30; ++k) { r.m.setBar(-k / 30.f * 0.6f); r.m.setTrigger(3, -k / 30.f * 0.6f); add(0.02); } add(0.8); r.m.setBar(0, false); r.m.setTrigger(3, 0); add(0.8);
        r.m.setPickup(Sus); r.m.knobs.susHarmonic = 0.f; r.m.pressFret(4, 0, 8); r.m.pluck(4, 0.8f); add(3.0); r.m.knobs.susHarmonic = 0.8f; add(2.0); r.m.mute(4, 1); add(0.6); r.m.mute(4, 0); r.m.liftAll(4); r.m.setPickup(BridgeH);
        for (int k : { 0, 4, 7, 12 % 12, 4, 7 }) { r.m.pianoKey(k, true, 0.8f); add(0.25); r.m.pianoKey(k, false); } add(1.0);
        writeWav(wavDir + "/guitar_demo.wav", all, 48000);
        std::printf("wrote %s/guitar_demo.wav\n", wavDir.c_str());
    }
    std::printf("\n%d passed, %d failed\n", gPass, gFail);
    return gFail ? 1 : 0;
}
