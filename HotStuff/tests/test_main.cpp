// hotstuff_tests -- self-checking logic + physics tests (no LEPP, no audio device).
//
// A "standard frequency" stands in for the guitar (band-limited sawtooth at
// 110 Hz, the A string). The output is measured the way a phonetician would:
// formants by LPC, energy, spectral centroid -- and a nearest-vowel listener
// on the published female means decides what the mouth said.
#include "hotstuff/Engine.h"
#include "hotstuff/Analysis.h"
#include "hotstuff/Phonemes.h"
#include "hotstuff/Script.h"
#include "../tools/Reel.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <cstring>
#include <string>
#include <vector>

using namespace hotstuff;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; std::printf("  [ok]   "); } else { ++g_fail; std::printf("  [FAIL] "); } \
                              std::printf(__VA_ARGS__); std::printf("\n"); } while (0)
static void section(const char* s) { std::printf("\n== %s ==\n", s); }

constexpr double FS = 48000.0;

// ── signal helpers ──────────────────────────────────────────────────────────
static std::vector<float> saw(double f0, double seconds, float amp = 0.3f, double fs = FS) {
    size_t n = (size_t)(seconds * fs);
    std::vector<float> x(n);
    int K = (int)(fs / 2 / f0) - 1;
    for (size_t i = 0; i < n; ++i) {
        double t = i / fs, s = 0;
        for (int k = 1; k <= K; ++k) s += std::sin(2 * M_PI * k * f0 * t) / k;
        x[i] = (float)(amp * 0.6 * s);
    }
    return x;
}
static std::vector<float> silence(double seconds) { return std::vector<float>((size_t)(seconds * FS), 0.f); }
static std::vector<float> concat(std::vector<float> a, const std::vector<float>& b) { a.insert(a.end(), b.begin(), b.end()); return a; }

// Low-pass (windowed sinc) and decimate by M -- so LPC sees a speech band.
static std::vector<float> decimate(const std::vector<float>& x, int M) {
    const int taps = 63; std::vector<double> h(taps);
    double fc = 0.45 / M, sum = 0;
    for (int i = 0; i < taps; ++i) {
        double k = i - (taps - 1) / 2.0;
        double sinc = k == 0 ? 2 * fc : std::sin(2 * M_PI * fc * k) / (M_PI * k);
        h[i] = sinc * (0.54 - 0.46 * std::cos(2 * M_PI * i / (taps - 1)));
        sum += h[i];
    }
    std::vector<float> y;
    for (size_t n = taps; n < x.size(); n += M) {
        double acc = 0; for (int i = 0; i < taps; ++i) acc += h[i] * x[n - i];
        y.push_back((float)(acc / sum));
    }
    return y;
}

static std::vector<float> run(Engine& e, const std::vector<float>& in, std::function<void(size_t)> atSample = nullptr) {
    std::vector<float> out(in.size());
    const size_t B = 128;
    for (size_t i = 0; i < in.size(); i += B) {
        if (atSample) atSample(i);
        size_t n = std::min(B, in.size() - i);
        e.process(in.data() + i, out.data() + i, n);
    }
    return out;
}

static Engine& freshEngine(Engine& e, Mode mode, const std::vector<Event>& events) {
    Settings s; s.mode = mode; s.autoNext = false; s.wet = 1.f; s.noiseGain = 1.f; s.guitarIsAir = false;   // measure the classic physics
    s.naturalTiming = false; s.liveliness = 0.f;   // these tests hold each sound for its written time (section 18 tests the timing itself)
    e.setSettings(s);
    e.prepare(FS);
    auto lib = std::make_shared<EventLibrary>();
    lib->events = events;
    e.setLibrary(lib);
    e.selectEvent(0);
    float z = 0; e.process(&z, &z, 1);       // pick up settings + library
    return e;
}

static Event phonemeEvent(const std::string& list, float ms, bool freeClock = true) {
    Event e; e.name = list; e.durationMs = ms; e.clockWhilePlaying = !freeClock;
    layout(e, parsePhonemeList(list));
    return e;
}

static const VowelRef* listen(const std::vector<float>& y, double t0, double t1, std::vector<float>* fOut = nullptr) {
    std::vector<float> seg(y.begin() + (size_t)(t0 * FS), y.begin() + (size_t)(t1 * FS));
    auto d = decimate(seg, 4);                       // 12 kHz
    auto f = lpcFormants(d.data(), d.size(), FS / 4, 14, 3);
    if (fOut) *fOut = f;
    if (f.size() < 2) return nullptr;
    return classifyVowel(f[0], f[1], f.size() > 2 ? f[2] : 0);
}

static double segDb(const std::vector<float>& y, double t0, double t1) {
    return rmsDb(y.data() + (size_t)(t0 * FS), (size_t)((t1 - t0) * FS));
}

static const char* kVowelMap[][2] = {{"IY","i"},{"IH","I"},{"EY","e"},{"EH","E"},{"AE","ae"},{"AA","a"},
    {"AO","O"},{"OW","o"},{"UH","U"},{"UW","u"},{"AH","V"},{"ER","er"}};

int main() {
    std::printf("HotStuff tests -- physical mouth model\n");

    // ─────────────────────────────────────────────────────────────────────
    section("1. Tube physics: uniform 14.5 cm tube resonates at (2k-1) c / 4L");
    {
        TractConfig cfg; cfg.piriform = false; Tract t; t.configure(cfg);   // the bare tube: no side pockets
        std::vector<float> A(t.sections(), 3.f);
        auto f = tractFormants(cfg, Mode::B_FullTract, A, 0.f, 3);
        for (int k = 0; k < 3; ++k) {
            double th = (2 * k + 1) * cfg.soundSpeed / (4 * cfg.lengthCm);
            double err = std::fabs(f[k] - th) / th;
            CHECK(err < 0.02, "F%d = %.0f Hz (theory %.0f, err %.2f%%)", k + 1, f[k], th, 100 * err);
        }
        TractConfig c2 = cfg; c2.lengthCm = 17.5;
        Tract t2; t2.configure(c2);
        std::vector<float> A2(t2.sections(), 3.f);
        auto f2 = tractFormants(c2, Mode::B_FullTract, A2, 0.f, 1);
        CHECK(std::fabs(f2[0] - 500) / 500 < 0.03, "17.5 cm (male) F1 = %.0f Hz (theory 500)", f2[0]);
    }

    // ─────────────────────────────────────────────────────────────────────
    section("2. Vowel shapes -> tube resonances (Mode B, female body) vs Hillenbrand 1995");
    {
        TractConfig cfg; Tract t; t.configure(cfg);
        Geometry g; Body b; MouthShape m;
        int correct = 0;
        for (auto& vm : kVowelMap) {
            g.compute(findPhoneme(vm[0])->pose, b, t.sections(), (float)t.dx(), m);
            auto f = tractFormants(cfg, Mode::B_FullTract, m.area, m.velumArea, 3);
            auto ref = findVowelRef(vm[1]);
            auto got = classifyVowel(f[0], f[1], f[2]);
            bool ok = got == ref;
            correct += ok;
            std::printf("  %-3s F1 %4.0f (%4.0f)  F2 %4.0f (%4.0f)  F3 %4.0f (%4.0f)  heard /%s/ %s\n", vm[0], f[0], ref->f1, f[1], ref->f2,
                        f[2], ref->f3, got->sym, ok ? "" : "<-- confusable");
        }
        CHECK(correct >= 10, "%d / 12 vowels heard as intended (tube transfer function)", correct);
        for (const char* corner : {"IY", "AA", "UW", "AE"}) {
            g.compute(findPhoneme(corner)->pose, b, t.sections(), (float)t.dx(), m);
            auto f = tractFormants(cfg, Mode::B_FullTract, m.area, m.velumArea, 3);
            const char* want = corner[0] == 'I' ? "i" : corner[0] == 'U' ? "u" : corner[1] == 'A' ? "a" : "ae";
            CHECK(classifyVowel(f[0], f[1], f[2]) == findVowelRef(want), "corner vowel %s is unambiguous", corner);
        }
    }

    // ─────────────────────────────────────────────────────────────────────
    section("3. Your mouth experiments (physical coupling, nothing scripted)");
    {
        TractConfig cfg; Tract t; t.configure(cfg);
        Geometry g; Body b; MouthShape m;
        Pose iy = findPhoneme("IY")->pose;
        g.compute(iy, b, t.sections(), (float)t.dx(), m);
        auto f0 = tractFormants(cfg, Mode::B_FullTract, m.area, 0, 3);
        Pose jawOpen = iy; jawOpen[JAW] = 1.0f;
        g.compute(jawOpen, b, t.sections(), (float)t.dx(), m);
        auto f1 = tractFormants(cfg, Mode::B_FullTract, m.area, 0, 3);
        auto v1 = classifyVowel(f1[0], f1[1], f1[2]);
        CHECK(v1 != findVowelRef("i") && f1[0] > 1.4 * f0[0],
              "'iiii' + open the jaw like 'A': F1 %.0f -> %.0f Hz, heard /%s/ (the i is cut off)", f0[0], f1[0], v1->sym);
        Pose tongueOut = iy; tongueOut[TIP_OUT] = 1.0f;
        int notI = 0;
        for (float lat : {-1.f, 0.f, 1.f}) {
            tongueOut[TIP_LAT] = lat;
            g.compute(tongueOut, b, t.sections(), (float)t.dx(), m);
            auto f = tractFormants(cfg, Mode::B_FullTract, m.area, 0, 3);
            auto v = classifyVowel(f[0], f[1], f[2]);
            std::printf("         tongue out, lateral %+.0f: F1 %.0f F2 %.0f -> /%s/\n", lat, f[0], f[1], v->sym);
            notI += v != findVowelRef("i");
        }
        CHECK(notI == 3, "'iiii' with the tongue stuck out and wiggled is never /i/");
    }

    // ─────────────────────────────────────────────────────────────────────
    section("4. Listener: synthetic guitar (110 Hz saw) through the running effect");
    {
        // Per-harmonic gain out/in = the colour the mouth puts on the guitar
        // (what the ear hears as the vowel), independent of the guitar's tone.
        for (Mode mode : {Mode::B_FullTract, Mode::A_Mouth}) {
            int ok = 0, tot = 0;
            for (const char* v : {"IY", "EH", "AA", "OW", "UW"}) {
                Engine e; freshEngine(e, mode, {phonemeEvent(std::string(v) + ":1", 1000)});
                auto in = saw(110, 1.0);
                auto out = run(e, in, [&](size_t i) { if (i == 0) e.pedal(); });
                size_t a = (size_t)(0.4 * FS), n = (size_t)(0.4 * FS);
                auto f = harmonicFormants(out.data() + a, in.data() + a, n, FS, 110.0, 3);
                const VowelRef* heard = f.size() >= 2 ? classifyVowel(f[0], f[1], f.size() > 2 ? f[2] : 0) : nullptr;
                const char* want = nullptr;
                for (auto& vm : kVowelMap) if (!std::strcmp(vm[0], v)) want = vm[1];
                bool good = heard && heard == findVowelRef(want);
                ok += good; ++tot;
                std::printf("         mode %c  %-3s F1 %4.0f F2 %4.0f F3 %4.0f -> heard /%s/%s\n", mode == Mode::A_Mouth ? 'A' : 'B', v,
                            f.size() > 0 ? f[0] : 0, f.size() > 1 ? f[1] : 0, f.size() > 2 ? f[2] : 0, heard ? heard->sym : "?", good ? "" : "  (miss)");
            }
            CHECK(ok >= 4, "Mode %c: %d/%d vowels recognised from the audio", mode == Mode::A_Mouth ? 'A' : 'B', ok, tot);
        }
    }

    // ─────────────────────────────────────────────────────────────────────
    section("5. Consonants are movements: closure, burst, frication, nasal");
    {
        auto in = saw(110, 1.6);
        // T: 0..600 AA, 600..1000 T closure, 1000..1600 AA
        Engine e; freshEngine(e, Mode::B_FullTract, {phonemeEvent("AA:3 T:2 AA:3", 1600)});
        auto out = run(e, in, [&](size_t i) { if (i == 0) e.pedal(); });
        double vowel = segDb(out, 0.25, 0.55), closure = segDb(out, 0.75, 0.95);
        CHECK(vowel - closure > 30, "T closure silences the mouth: vowel %.1f dB, closure %.1f dB (drop %.1f dB)", vowel, closure, vowel - closure);
        double burst = bandEnergyDb(out.data() + (size_t)(1.0 * FS), (size_t)(0.03 * FS), FS, 2000, 8000);
        double closHi = bandEnergyDb(out.data() + (size_t)(0.85 * FS), (size_t)(0.03 * FS), FS, 2000, 8000);
        CHECK(burst - closHi > 20, "T release makes a high-frequency burst (+%.1f dB over the closure)", burst - closHi);

        Engine e2; freshEngine(e2, Mode::B_FullTract, {phonemeEvent("AA:3 F:3 AA:3", 1800), });
        auto in2 = saw(110, 1.8);
        auto o2 = run(e2, in2, [&](size_t i) { if (i == 0) e2.pedal(); });
        double cV = spectralCentroid(o2.data() + (size_t)(0.3 * FS), (size_t)(0.2 * FS), FS);
        double cF = spectralCentroid(o2.data() + (size_t)(0.8 * FS), (size_t)(0.2 * FS), FS);
        double lowV = bandEnergyDb(o2.data() + (size_t)(0.3 * FS), (size_t)(0.2 * FS), FS, 0, 500);
        double lowF = bandEnergyDb(o2.data() + (size_t)(0.8 * FS), (size_t)(0.2 * FS), FS, 0, 500);
        CHECK(cF > 4000 && cF > 1.5 * cV, "F is turbulence: centroid %.0f Hz (vowel %.0f Hz)", cF, cV);
        CHECK(lowV - lowF > 20, "F is voiceless: guitar below 500 Hz drops %.1f dB", lowV - lowF);

        Engine e3; freshEngine(e3, Mode::B_FullTract, {phonemeEvent("AA:3 S:3 AA:3", 1800)});
        auto o3 = run(e3, in2, [&](size_t i) { if (i == 0) e3.pedal(); });
        double cS = spectralCentroid(o3.data() + (size_t)(0.8 * FS), (size_t)(0.2 * FS), FS);
        CHECK(cS > 3000, "S hiss is high: centroid %.0f Hz (F was %.0f Hz)", cS, cF);

        Engine e4; freshEngine(e4, Mode::B_FullTract, {phonemeEvent("AA:3 M:3 AA:3", 1800)});
        auto o4 = run(e4, in2, [&](size_t i) { if (i == 0) e4.pedal(); });
        Engine e5; freshEngine(e5, Mode::B_FullTract, {phonemeEvent("AA:3 B:3 AA:3", 1800)});
        auto o5 = run(e5, in2, [&](size_t i) { if (i == 0) e5.pedal(); });
        double vM = segDb(o4, 0.3, 0.5), mM = segDb(o4, 0.75, 0.95), bB = segDb(o5, 0.75, 0.95);
        CHECK(mM > bB + 15, "M hums through the nose (lips shut): M %.1f dB vs B closure %.1f dB", mM, bB);
        CHECK(mM < vM, "M is quieter than the open vowel (%.1f < %.1f dB)", mM, vM);
    }

    // ─────────────────────────────────────────────────────────────────────
    section("6. Pedal helper: arm on silence, fire on the note, instant if playing");
    {
        Engine e; freshEngine(e, Mode::B_FullTract, {phonemeEvent("AA:1", 500, false)});
        auto in = concat(silence(0.3), saw(110, 0.3));
        size_t firstWet = 0;
        PedalState atSilence = PedalState::Idle;
        std::vector<float> out(in.size());
        for (size_t i = 0; i < in.size(); i += 64) {
            if (i == 0) e.pedal();
            e.process(in.data() + i, out.data() + i, std::min<size_t>(64, in.size() - i));
            if (i == (size_t)(0.25 * FS) / 64 * 64) atSilence = e.view().state;
            if (!firstWet && e.view().state == PedalState::Running) firstWet = i;
        }
        CHECK(atSilence == PedalState::Armed, "pressed in silence -> %s (does not start on nothing)", stateName(atSilence));
        double lagMs = (double)((long long)firstWet - (long long)(0.3 * FS)) / FS * 1000;
        CHECK(firstWet > 0 && lagMs >= 0 && lagMs < 4, "starts %.2f ms after the first note", lagMs);

        Engine e2; freshEngine(e2, Mode::B_FullTract, {phonemeEvent("AA:1", 500, false)});
        auto play = saw(110, 0.4);
        PedalState st = PedalState::Idle;
        size_t pressAt = (size_t)(0.2 * FS);
        run(e2, play, [&](size_t i) { if (i == pressAt) e2.pedal(); if (i == pressAt + 128) st = e2.view().state; });
        CHECK(st == PedalState::Running, "pressed while already playing -> %s within 1 block", stateName(st));

        std::vector<float> dry = saw(110, 0.4), o(dry.size());
        Engine e3; freshEngine(e3, Mode::B_FullTract, {phonemeEvent("AA:1", 500)});
        e3.process(dry.data(), o.data(), dry.size());
        double diff = 0; for (size_t i = 0; i < dry.size(); ++i) diff = std::max(diff, (double)std::fabs(o[i] - dry[i]));
        double lvIn = segDb(dry, 0.2, 0.4), lvOut = segDb(o, 0.2, 0.4);
        CHECK(diff > 0.01 && std::fabs(lvOut - lvIn) < 12, "no START: like a pedal, the sound still passes through the relaxed mouth (changed, level %+.1f dB)", lvOut - lvIn);
    }

    // ─────────────────────────────────────────────────────────────────────
    section("7. Event clock follows your playing (clock playing)");
    {
        Engine e; freshEngine(e, Mode::B_FullTract, {phonemeEvent("AA:1 IY:1", 600, false), phonemeEvent("UW:1", 300, false)});
        Settings s = e.settings(); s.autoNext = true; s.holdMs = 300; e.setSettings(s);
        auto in = concat(concat(saw(110, 0.2), silence(0.15)), concat(saw(110, 0.2), silence(0.5)));
        float tBefore = 0, tDuring = 0, tAfter = 0; PedalState mid = PedalState::Idle, end = PedalState::Idle;
        run(e, in, [&](size_t i) {
            if (i == 0) e.pedal();
            if (i == (size_t)(0.21 * FS) / 128 * 128) tBefore = e.view().eventTimeMs;
            if (i == (size_t)(0.33 * FS) / 128 * 128) { tDuring = e.view().eventTimeMs; mid = e.view().state; }
            if (i == (size_t)(0.45 * FS) / 128 * 128) tAfter = e.view().eventTimeMs;
        });
        end = e.view().state;
        CHECK(mid == PedalState::Holding && std::fabs(tDuring - tBefore) < 70,
              "you stop -> clock holds within 70 ms of silence (%.0f ms -> %.0f ms, %s)", tBefore, tDuring, stateName(mid));
        CHECK(tAfter > tDuring + 50, "you play again -> the word continues (%.0f ms)", tAfter);
        CHECK(end == PedalState::Idle && e.selectedEvent() == 1, "long silence ends it; next pedal fires the next line (selected %d)", e.selectedEvent());
    }

    // ─────────────────────────────────────────────────────────────────────
    section("8. Scripts");
    {
        auto w = spellToPhonemes("fooooooti");
        std::string d = describe(w);
        CHECK(d == "F:1 UW:6 T:1 IY:1", "'fooooooti' -> %s (9 parts: 1/9 + 6/9 + 1/9 + 1/9)", d.c_str());
        Event ev = makeSayEvent("footi", "fooooooti", 1800);
        CHECK(ev.segments.size() == 4 && std::fabs(ev.segments[1].t0 - 200) < 1e-3 && std::fabs(ev.segments[1].t1 - 1400) < 1e-3,
              "1800 ms: F 0-200, UW 200-1400, T 1400-1600, IY 1600-1800");
        CHECK(describe(spellToPhonemes("van haaaalen")) == "V:1 AA:1 N:1 HH:1 AA:4 L:1 EH:1 N:1",
              "'van haaaalen' -> %s", describe(spellToPhonemes("van haaaalen")).c_str());
        CHECK(describe(spellToPhonemes("heeheeheee")) == "HH:1 IY:2 HH:1 IY:2 HH:1 IY:3", "laugh -> %s", describe(spellToPhonemes("heeheeheee")).c_str());
        auto lib = loadLibrary(HOTSTUFF_EVENTS_DIR "/band_intro.hot");
        CHECK(lib.errors.empty() && lib.events.size() >= 6, "events/band_intro.hot: %zu events, %zu errors%s", lib.events.size(), lib.errors.size(),
              lib.errors.empty() ? "" : (" -- " + lib.errors[0]).c_str());
        auto lib2 = parseLibrary(serializeLibrary(lib));
        bool same = lib2.events.size() == lib.events.size();
        for (size_t i = 0; same && i < lib.events.size(); ++i)
            same = lib2.events[i].segments.size() == lib.events[i].segments.size() && lib2.events[i].keys.size() == lib.events[i].keys.size()
                && lib2.events[i].lfos.size() == lib.events[i].lfos.size();
        CHECK(same, "save -> load round trip keeps every event");
    }

    // ─────────────────────────────────────────────────────────────────────
    section("9. Free play: tongue out + wiggle (lolololo)");
    {
        auto lib = parseLibrary("event lolo\n duration 1000\n clock free\n pose jaw=0.5 tip_out=1\n lfo tip_lat sine 6 1\n");
        Engine e; freshEngine(e, Mode::B_FullTract, lib.events);
        auto in = saw(110, 1.0);
        int flips = 0; float prev = 0; float maxOut = 0;
        run(e, in, [&](size_t i) {
            if (i == 0) e.pedal();
            float v = e.view().pose[TIP_LAT];
            if (i > FS * 0.05 && ((v > 0.15f && prev < -0.15f) || (v < -0.15f && prev > 0.15f))) { ++flips; prev = v; }
            else if (std::fabs(v) > 0.15f && prev == 0) prev = v;
            maxOut = std::max(maxOut, e.view().pose[TIP_OUT]);
        });
        CHECK(flips >= 9 && flips <= 13, "tongue swings left/right %d times in 1 s at 6 Hz", flips);
        CHECK(maxOut > 0.9f, "tongue is out (tip_out %.2f)", maxOut);
    }

    // ─────────────────────────────────────────────────────────────────────
    section("10. Robustness, determinism, speed");
    {
        auto lib = loadLibrary(HOTSTUFF_EVENTS_DIR "/band_intro.hot");
        std::vector<float> in(10 * (size_t)FS);
        uint32_t r = 7;
        for (size_t i = 0; i < in.size(); ++i) {
            r = r * 1664525u + 1013904223u;
            in[i] = (float)(0.5 * std::sin(2 * M_PI * 196 * i / FS) * (0.6 + 0.4 * std::sin(i / 9000.0)) + ((int)(r >> 9) - 4194304) / 4194304.0 * 0.05);
        }
        auto runAll = [&](Engine& e) {
            freshEngine(e, Mode::B_FullTract, lib.events);
            Settings s = e.settings(); s.autoNext = true; s.retrigger = Retrigger::Next; e.setSettings(s);
            std::vector<float> out(in.size());
            for (size_t i = 0; i < in.size(); i += 256) {
                if (i % (size_t)(0.7 * FS) < 256) e.pedal();
                if (i % (size_t)(2.3 * FS) < 256) { Pose p{}; for (int a = 0; a < ART_COUNT; ++a) p[a] = artMin(a) + (artMax(a) - artMin(a)) * ((i / 256 * (a + 3)) % 17) / 16.f; e.setLivePose(p); }
                e.process(in.data() + i, out.data() + i, std::min<size_t>(256, in.size() - i));
            }
            return out;
        };
        Engine a, b;
        auto oa = runAll(a), ob = runAll(b);
        bool finite = true; float peak = 0;
        for (float v : oa) { finite &= std::isfinite(v); peak = std::max(peak, std::fabs(v)); }
        CHECK(finite && peak <= 1.0f, "10 s of pedal spam: finite, peak %.3f", peak);
        CHECK(oa == ob, "deterministic: two runs are bit-identical");

        Engine live; freshEngine(live, Mode::B_FullTract, lib.events);
        Settings ls = live.settings(); ls.livePose = true; live.setSettings(ls);
        std::vector<float> lo(in.size());
        bool lf = true;
        for (size_t i = 0; i < in.size(); i += 256) {
            Pose p{}; for (int k = 0; k < ART_COUNT; ++k) p[k] = artMin(k) + (artMax(k) - artMin(k)) * ((i / 256 * (k + 5)) % 23) / 22.f;
            live.setLivePose(p);
            live.process(in.data() + i, lo.data() + i, std::min<size_t>(256, in.size() - i));
        }
        for (float v : lo) lf &= std::isfinite(v);
        CHECK(lf, "random free-play poses every 5 ms: stays finite");

        // Best of 3: one run can lose a time slice to the OS.
        double sec = 1e9;
        for (int rep = 0; rep < 3; ++rep) {
            Engine sp; freshEngine(sp, Mode::B_FullTract, lib.events);
            std::vector<float> so(in.size());
            auto t0 = std::chrono::steady_clock::now();
            for (size_t i = 0; i < in.size(); i += 128) { if (i % (size_t)FS == 0) sp.pedal(); sp.process(in.data() + i, so.data() + i, std::min<size_t>(128, in.size() - i)); }
            sec = std::min(sec, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        }
        CHECK(10.0 / sec > 20, "speed: 10 s of audio in %.0f ms = %.0fx real time (one core)", sec * 1000, 10.0 / sec);
    }

    // ─────────────────────────────────────────────────────────────────────
    section("11. Anatomy limits (same body for sound and picture)");
    {
        Body b;
        Pose p{}; p[TIP_OUT] = 1.f; p[JAW] = 0.f; p[LIP_LOWER] = 1.f;
        Pose q = applyAnatomy(p, b);
        CHECK(q[JAW] >= 0.3f && q[LIP_LOWER] <= -0.39f, "tongue fully out: teeth stay apart (jaw %.2f), lower lip opens (%.2f)", q[JAW], q[LIP_LOWER]);
        Pose w{}; w[TIP_OUT] = 1.f; w[TIP_LAT] = 1.f; w[LIP_ROUND] = 1.f;
        bool hit = false; Pose r = applyAnatomy(w, b, &hit);
        CHECK(r[TIP_LAT] < 1.f && hit, "wiggle with pursed lips: the tongue hits the corner (spread %.2f, tip reach %.2f)%s",
              r[LIP_SPREAD], r[TIP_LAT], hit ? " -- hits the corner" : "");
        Pose u{}; u[TIP_OUT] = 1.f; u[TIP_UP] = 1.f; u[LIP_SPREAD] = 1.f;
        Pose t = applyAnatomy(u, b);
        CHECK(t[LIP_ROUND] >= 0.44f && t[JAW] >= 0.6f, "tongue flapping up/down: lips go to an O (round %.2f), jaw %.2f", t[LIP_ROUND], t[JAW]);
        Pose k{}; k[LIP_ROUND] = 1.f; k[LIP_SPREAD] = 1.f;
        Pose kk = applyAnatomy(k, b);
        CHECK(kk[LIP_ROUND] + kk[LIP_SPREAD] <= 1.0001f, "cannot pucker and smile at once (%.2f + %.2f)", kk[LIP_ROUND], kk[LIP_SPREAD]);
    }

    // ─────────────────────────────────────────────────────────────────────
    section("12. Only shapes: no sound of its own");
    {
        auto lib = loadLibrary(HOTSTUFF_EVENTS_DIR "/band_intro.hot");
        Engine e;
        Settings s; s.autoNext = true; s.retrigger = Retrigger::Next; s.noiseGain = 0.f; s.guitarIsAir = true;
        e.setSettings(s); e.prepare(FS);
        auto shared = std::make_shared<EventLibrary>(lib);
        e.setLibrary(shared);
        std::vector<float> in((size_t)(20 * FS), 0.f), out(in.size(), 1.f);
        for (size_t i = 0; i < in.size(); i += 256) {
            if (i % (size_t)(0.9 * FS) < 256) e.pedal();          // START every line, over and over
            e.process(in.data() + i, out.data() + i, std::min<size_t>(256, in.size() - i));
        }
        double peak = 0; for (float v : out) peak = std::max(peak, (double)std::fabs(v));
        CHECK(peak == 0.0, "silence in, every built-in sound started: output peak %.3g (must be exactly 0)", peak);
    }

    // ─────────────────────────────────────────────────────────────────────
    section("13. The mouth never changes the notes: only how loud each one is");
    {
        auto toneThrough = [&](const Event& ev, double hz) {
            Engine e; Settings s; s.autoNext = false; s.wet = 1.f;
            s.folds = 0.f;               // what the MOUTH does to the note: no fold flutter
            e.setSettings(s); e.prepare(FS);
            auto lib = std::make_shared<EventLibrary>(); lib->events = {ev};
            e.setLibrary(lib); e.selectEvent(0);
            std::vector<float> in((size_t)(2.0 * FS));
            for (size_t i = 0; i < in.size(); ++i) in[i] = (float)(0.3 * std::sin(2 * M_PI * hz * i / FS));
            return run(e, in, [&](size_t i) { if (i == 0) e.pedal(); });
        };
        // Loudness pumping (dB) of the output, 10 ms windows over 1 s.
        auto pump = [&](const std::vector<float>& y) {
            double lo = 1e9, hi = -1e9;
            for (size_t a = (size_t)(0.7 * FS); a + 480 < (size_t)(1.7 * FS); a += 480) {
                double d = segDb(y, a / FS, (a + 480) / FS); lo = std::min(lo, d); hi = std::max(hi, d);
            }
            return hi - lo;
        };
        // Power at frequency f over 1 s of steady output (Hann-windowed DFT bin).
        auto binPow = [&](const std::vector<float>& y, double f) {
            size_t a = (size_t)(0.7 * FS), n = (size_t)FS;
            double re = 0, im = 0;
            for (size_t i = 0; i < n; ++i) {
                double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / (n - 1));
                re += w * y[a + i] * std::cos(2 * M_PI * f * i / FS);
                im -= w * y[a + i] * std::sin(2 * M_PI * f * i / FS);
            }
            return re * re + im * im;
        };
        const char* nl = "\n";
        std::string heldTxt = std::string("event aa") + nl + " duration 2000" + nl + " clock free" + nl + " phonemes AA:1" + nl;
        std::string wigTxt = std::string("event wig") + nl + " duration 2000" + nl + " clock free" + nl +
                             " pose jaw=0.35 tip_out=1 lip_lower=-0.4" + nl + " lfo tip_lat sine 7 1" + nl;
        std::string flapTxt = std::string("event flap") + nl + " duration 2000" + nl + " clock free" + nl +
                              " pose jaw=0.35 tip_out=0.9 lip_lower=-0.3" + nl + " lfo tip_up sine 8 1" + nl;
        auto held = parseLibrary(heldTxt), wig = parseLibrary(wigTxt), flap = parseLibrary(flapTxt);
        for (double hz : {440.0, 1200.0}) {
            auto yh = toneThrough(held.events[0], hz), yw = toneThrough(wig.events[0], hz), yf = toneThrough(flap.events[0], hz);
            std::printf("         %4.0f Hz tone: held vowel %.2f dB, tongue LEFT-RIGHT %.2f dB, tongue UP-DOWN at the lip %.2f dB (loudness pumping)%s",
                        hz, pump(yh), pump(yw), pump(yf), nl);
            CHECK(pump(yh) < 0.5, "%4.0f Hz through a held vowel: steady (%.2f dB) -- the note goes through untouched", hz, pump(yh));
            if (hz > 1000)
                CHECK(pump(yf) > 1.0 && pump(yw) > 1.0, "%4.0f Hz: both tongue moves audibly throb the sound (left-right %.1f dB, up-down %.1f dB)", hz, pump(yw), pump(yf));
        }
        // Up-down flap at 1200 Hz: energy only at 1200 Hz and 1200 +- multiples of the flap rate.
        auto yf = toneThrough(flap.events[0], 1200.0);
        double p0 = binPow(yf, 1200.0), other = 0, side = 0;
        for (double f = 1150; f <= 1250; f += 1.0) {
            double off = std::fabs(f - 1200);
            if (off < 3.0) continue;                                   // the note's own window spread
            double pw = binPow(yf, f);
            bool isSide = std::fmod(off + 1.5, 8.0) < 3.0;             // near a multiple of 8 Hz
            if (isSide) side = std::max(side, pw); else other = std::max(other, pw);
        }
        std::printf("         1200 Hz + up-down flap: strongest side-tone %.0f dB below the note, anything else %.0f dB below%s",
                    10 * std::log10(p0 / (side + 1e-30)), 10 * std::log10(p0 / (other + 1e-30)), nl);
        CHECK(10 * std::log10(p0 / (other + 1e-30)) > 30, "no new notes: only 1200 Hz and its +-8 Hz side-tones (anything else >30 dB down)");
    }
    // ─────────────────────────────────────────────────────────────────────
    section("14. Spamming notes: the mouth runs continuously over the whole wave");
    {
        auto lib = loadLibrary(HOTSTUFF_EVENTS_DIR "/band_intro.hot");
        int k = lib.find("want_van_halen");
        Engine e; Settings s; s.autoNext = false; e.setSettings(s); e.prepare(FS);
        e.setLibrary(std::make_shared<EventLibrary>(lib)); e.selectEvent(k);
        // 100 ms notes with 150 ms of silence between them, 3 s.
        std::vector<float> in((size_t)(3.0 * FS), 0.f);
        for (size_t i = 0; i < in.size(); ++i) {
            double t = i / FS, ph = std::fmod(t, 0.25);
            if (ph < 0.1) in[i] = (float)(0.3 * std::sin(2 * M_PI * 220.0 * t) * std::exp(-ph * 20));
        }
        float tPrev = -1; int stalls = 0; bool ended = false;
        run(e, in, [&](size_t i) {
            if (i == 0) e.pedal();
            if (i > FS * 0.05 && i < FS * 2.4 && i % 4800 == 0) {
                auto v = e.view();
                if (v.state == PedalState::Idle) ended = true;
                if (tPrev >= 0 && v.eventTimeMs <= tPrev) ++stalls;
                tPrev = v.eventTimeMs;
            }
        });
        CHECK(!ended && stalls == 0, "notes with gaps for 2.4 s: the line never pauses or ends early (%d stalls)", stalls);
    }

    // ─────────────────────────────────────────────────────────────────────
    section("15. Rolled r: the filter flutters ~27 times a second; more r = longer");
    {
        CHECK(describe(spellToPhonemes("arrrra")) == "AA:1 RR:4 AA:1", "'arrrra' -> %s", describe(spellToPhonemes("arrrra")).c_str());
        auto trillRun = [&](const std::string& word, float ms, double& rateHz, double& depthDb) {
            Engine e; Settings s; s.autoNext = false; e.setSettings(s); e.prepare(FS);
            auto lib = std::make_shared<EventLibrary>(); lib->events = {makeSayEvent("t", word, ms)};
            e.setLibrary(lib); e.selectEvent(0);
            auto in = saw(110, ms / 1000.0 + 0.1);
            auto out = run(e, in, [&](size_t i) { if (i == 0) e.pedal(); });
            const auto& sg = lib->events[0].segments;
            double t0 = sg[1].t0 / 1000.0 + 0.02, t1 = sg[1].t1 / 1000.0 - 0.02;
            // 2 ms loudness frames inside the trill; count dips (contacts).
            std::vector<double> env;
            for (double t = t0; t + 0.002 < t1; t += 0.002) env.push_back(segDb(out, t, t + 0.002));
            double lo = 1e9, hi = -1e9; for (double v : env) { lo = std::min(lo, v); hi = std::max(hi, v); }
            depthDb = hi - lo;
            double mid = 0.5 * (lo + hi); int dips = 0; bool below = false;
            for (double v : env) { if (!below && v < mid) { ++dips; below = true; } else if (below && v > mid + 3) below = false; }
            // Flutter rate = dominant period of the loudness signal (autocorrelation, 15-50 Hz).
            {
                double m = 0; for (double v : env) m += v; m /= env.size();
                double best = -1e18; int bestLag = 1;
                for (int lag = (int)(1.0 / 50 / 0.002); lag <= (int)(1.0 / 15 / 0.002); ++lag) {
                    double c = 0; for (size_t i = 0; i + lag < env.size(); ++i) c += (env[i] - m) * (env[i + lag] - m);
                    c /= (env.size() - lag);
                    if (c > best) { best = c; bestLag = lag; }
                }
                rateHz = 1.0 / (bestLag * 0.002);
            }
            return dips;
        };
        double r1, d1, r2, d2;
        int n1 = trillRun("arra", 800, r1, d1);
        int n2 = trillRun("arrrrrra", 1600, r2, d2);
        std::printf("         'arra': %d contacts, %.0f Hz, %.0f dB deep;  'arrrrrra': %d contacts, %.0f Hz, %.0f dB deep\n", n1, r1, d1, n2, r2, d2);
        CHECK(r1 > 20 && r1 < 34 && d1 > 10, "the trill flutters at %.0f Hz (real trills: 25-30 Hz), %.0f dB deep", r1, d1);
        CHECK(n2 > n1, "more r's = a longer trill (%d contacts vs %d)", n2, n1);
    }

    // ─────────────────────────────────────────────────────────────────────
    section("16. Smooth: the filter glides, it never clicks");
    {
        auto lib = loadLibrary(HOTSTUFF_EVENTS_DIR "/band_intro.hot");
        // The FILTER must glide; hiss is a fast signal by nature and would read
        // as a "kink", so sibilance and the consonants' air are off for this check.
        Engine e; Settings s; s.autoNext = true; s.retrigger = Retrigger::Next; s.sibilance = 0.f; s.consonants = 0.f; e.setSettings(s); e.prepare(FS);
        e.setLibrary(std::make_shared<EventLibrary>(lib));
        // A steady 220 Hz sine: any click shows up as a sample jump far beyond the tone's own.
        std::vector<float> in((size_t)(30 * FS));
        for (size_t i = 0; i < in.size(); ++i) in[i] = (float)(0.3 * std::sin(2 * M_PI * 220.0 * i / FS));
        auto out = run(e, in, [&](size_t i) { if (i % (size_t)(2.0 * FS) == 0) e.pedal(); });
        // Second difference (a click is a kink) relative to the local level.
        double worst = 0;
        for (size_t i = (size_t)(0.05 * FS); i + 2 < out.size(); ++i) {
            double d2 = std::fabs(out[i + 2] - 2.0 * out[i + 1] + out[i]);
            double lvl = 0; for (int k = -24; k <= 24; k += 8) { size_t j = i + 24 + k; if (j < out.size()) lvl = std::max(lvl, (double)std::fabs(out[j])); }
            if (lvl > 1e-3) worst = std::max(worst, d2 / lvl);
        }
        // A pure sine at 220 Hz has |d2|/peak = (2 pi 220 / 48000)^2 ~ 0.0008; the tube's
        // resonances raise it; a click is >~0.5.
        std::printf("         worst kink over 30 s of every sound: %.3f (a pure 220 Hz sine: 0.0008, a click: >0.5)\n", worst);
        CHECK(worst < 0.5, "no clicks across every built-in sound (worst kink %.3f)", worst);
    }
    // ─────────────────────────────────────────────────────────────────────
    section("17. Listening reel: every scenario, both modes, one standard input");
    {
        // Reference input: a harmonic stack at 110 Hz (1/k, to 20 kHz). Written
        // next to where the tests run on every run, so each build can be heard.
        const int n = hotstuff_reel::renderReel("hotstuff_reel.wav", "hotstuff_reel.csv");
        hotstuff_reel::renderReel("hotstuff_reel_modeA.wav", "hotstuff_reel_modeA.csv", Mode::A_Mouth);
        hotstuff_reel::renderReference("hotstuff_reference.wav");   // the note alone, same melody
        std::FILE* f = std::fopen("hotstuff_reel.wav", "rb");
        long bytes = 0; if (f) { std::fseek(f, 0, SEEK_END); bytes = std::ftell(f); std::fclose(f); }
        CHECK(n > 10 && bytes > 1000000, "hotstuff_reel.wav: %d segments, %.1f MB (hotstuff_reel.csv says where each starts)", n, bytes / 1e6);
    }
    // ─────────────────────────────────────────────────────────────────────
    section("18. Natural timing: consonants take their real time, vowels the rest");
    {
        // "AA:3 T:2 AA:3" over 1600 ms: written, the T closure lasts 400 ms. Played
        // naturally it lasts ~100 ms (70 ms x sqrt 2) and the vowels absorb the rest.
        auto in = saw(110, 1.6);
        Engine e; freshEngine(e, Mode::B_FullTract, {phonemeEvent("AA:3 T:2 AA:3", 1600)});
        Settings s = e.settings(); s.naturalTiming = true; e.setSettings(s);
        float z = 0; e.process(&z, &z, 1);
        std::vector<float> out(in.size());
        size_t closedFrom = 0, closedTo = 0;
        for (size_t i = 0; i < in.size(); i += 64) {
            if (i == 0) e.pedal();
            e.process(in.data() + i, out.data() + i, std::min<size_t>(64, in.size() - i));
            const int ph = e.view().phoneme;
            if (ph >= 0 && std::string(phonemeTable()[(size_t)ph].sym) == "T") { if (!closedFrom) closedFrom = i; closedTo = i; }
        }
        const double ms = (closedTo - closedFrom) * 1000.0 / FS;
        CHECK(closedFrom > 0 && ms > 60 && ms < 160, "T held %.0f ms naturally (written: 400 ms)", ms);
    }
    // ─────────────────────────────────────────────────────────────────────
    section("19. Physical throat: your playing moves the vocal folds");
    {
        const char* nlc = "\n";
        const std::string txt = std::string("event a") + nlc + " duration 1800" + nlc + " clock free" + nlc + " phonemes AH:1" + nlc;
        auto lib = std::make_shared<EventLibrary>(parseLibrary(txt));
        auto renderIt = [&](const std::vector<float>& in) {
            Engine e; Settings s; s.autoNext = false; s.wet = 1.f; s.glottis = true; s.folds = 0.f; s.character = 1.f; s.topHz = 12000.f;
            e.setSettings(s); e.prepare(FS); e.setLibrary(lib); e.selectEvent(0);
            return run(e, in, [&](size_t i) { if (i == 0) e.pedal(); });
        };
        auto pw = [&](const std::vector<float>& y, double f) {
            size_t a = (size_t)(0.7 * FS), n = (size_t)(0.5 * FS); double re = 0, im = 0;
            for (size_t i = 0; i < n; ++i) { const double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / (n - 1)); re += w * y[a + i] * std::cos(2 * M_PI * f * i / FS); im -= w * y[a + i] * std::sin(2 * M_PI * f * i / FS); }
            return re * re + im * im + 1e-20;
        };
        std::vector<float> sine((size_t)(1.5 * FS));
        for (size_t i = 0; i < sine.size(); ++i) sine[i] = (float)(0.3 * std::sin(2 * M_PI * 220.0 * i / FS));
        auto y = renderIt(sine);
        // a pure tone in: the folds still close each cycle, so a full voice comes out
        const double h1 = pw(y, 220), h3 = pw(y, 660), h5 = pw(y, 1100), h7 = pw(y, 1540);
        std::printf("         sine in: harmonics 3, 5, 7 at %.0f, %.0f, %.0f dB against the note\n", 10 * std::log10(h3 / h1), 10 * std::log10(h5 / h1), 10 * std::log10(h7 / h1));
        CHECK(10 * std::log10(h3 / h1) > -30 && 10 * std::log10(h5 / h1) > -40, "a pure tone becomes a full voice: the folds make the harmonics");
        // the pitch is exactly the note: energy off the harmonic series stays far down
        const double off = pw(y, 330) + pw(y, 550);
        std::printf("         between harmonics: %.0f dB\n", 10 * std::log10(off / h1));
        CHECK(10 * std::log10(off / h1) < -40, "the note's pitch is kept: nothing between its harmonics");
        // no input, no sound: no breath of its own
        std::vector<float> none((size_t)(1.5 * FS), 0.f);
        auto z = renderIt(none); double pk = 0; for (float v : z) pk = std::max(pk, (double)std::fabs(v));
        CHECK(pk < 1e-4, "silence in, silence out (peak %.6f)", pk);
        double pk2 = 0; for (float v : y) pk2 = std::max(pk2, (double)std::fabs(v));
        CHECK(pk2 < 1.0 && pk2 > 0.05, "a normal level (peak %.2f)", pk2);
    }
    section("21. Words from shape tracks: the ready set plays");
    {
        auto lib = std::make_shared<EventLibrary>(loadLibrary(HOTSTUFF_EVENTS_DIR "/sing.hot"));
        CHECK(lib->errors.empty(), "the set loads without errors (%d)", (int)lib->errors.size());
        const int idx = lib->find("love");
        CHECK(idx >= 0 && !lib->events[(size_t)idx].shapes.empty() && !lib->events[(size_t)idx].track.empty(), "a line has its tube shapes and its mouth movement");
        if (idx >= 0) {
            Engine e; Settings s; s.autoNext = false; s.glottis = true; s.wet = 1.f; s.character = 1.f; s.topHz = 12000.f;
            e.setSettings(s); e.prepare(FS); e.setLibrary(lib); e.selectEvent(idx);
            std::vector<float> in((size_t)(2.0 * FS)); for (size_t i = 0; i < in.size(); ++i) in[i] = (float)(0.3 * std::sin(2 * M_PI * 220.0 * i / FS));
            auto y = run(e, in, [&](size_t i) { if (i == 0) e.pedal(); });
            double pk = 0, en = 0; bool finite = true; for (float v : y) { pk = std::max(pk, (double)std::fabs(v)); en += v * v; finite = finite && std::isfinite(v); }
            CHECK(finite && pk > 0.05 && pk < 1.0, "a pure tone speaks the line, at a sane level (peak %.2f)", pk);
            std::vector<float> none((size_t)(2.0 * FS), 0.f);
            Engine e2; e2.setSettings(s); e2.prepare(FS); e2.setLibrary(lib); e2.selectEvent(idx);
            auto z = run(e2, none, [&](size_t i) { if (i == 0) e2.pedal(); }); double pz = 0; for (float v : z) pz = std::max(pz, (double)std::fabs(v));
            CHECK(pz < 1e-4, "no playing, no words: the air comes only from your note (peak %.6f)", pz);
        }
    }
    section("22. The words' tube: an exact all-pole filter, and it never jumps when it moves");
    {
        std::array<float, WordTube::kSections> A{}, B{};
        float a = 3.f, b = 3.f; uint32_t r = 12345u;
        for (size_t i = 0; i < A.size(); ++i) {
            r = r * 1664525u + 1013904223u; a *= std::exp(0.9f * (((r >> 16) & 0xffffu) / 65535.f - 0.5f)); A[i] = a;
            r = r * 1664525u + 1013904223u; b *= std::exp(0.9f * (((r >> 16) & 0xffffu) / 65535.f - 0.5f)); B[i] = b;
        }
        // The same filter written out: one section is a round trip of 2 samples at 48 kHz.
        std::vector<double> den(1, 1.0); double g = 1.0;
        for (int j = 0; j < WordTube::kJunctions; ++j) {
            const double k = (A[(size_t)j + 1] - A[(size_t)j]) / (double)(A[(size_t)j + 1] + A[(size_t)j]);
            std::vector<double> nd(den.size() + 1, 0.0);
            for (size_t i = 0; i < den.size(); ++i) { nd[i] += den[i]; nd[den.size() - i] += k * den[i]; }
            den = nd; g *= std::sqrt(1.0 - k * k);
        }
        WordTube t; t.prepare(48000.0); t.setAreas(A.data(), 1);
        const int N = 4000; std::vector<double> y((size_t)N, 0.0); double worst = 0.0, top = 0.0;
        for (int n = 0; n < N; ++n) {
            double v = n == 0 ? g : 0.0;
            for (size_t m = 1; m < den.size(); ++m) if (n >= (int)(2 * m)) v -= den[m] * y[(size_t)(n - 2 * (int)m)];
            y[(size_t)n] = v;
            const float o = t.process(n == 0 ? 1.f : 0.f);
            worst = std::max(worst, std::fabs(v - o)); top = std::max(top, std::fabs(v));
        }
        CHECK(worst < 1e-3 * top + 1e-5, "its impulse response is the filter's (off by %.5f of a peak of %.3f)", worst, top);
        // Same input, the shape flipping every 5 ms: no louder than the louder of the two held still.
        auto peakOf = [&](bool flip, const float* one) {
            WordTube w; w.prepare(48000.0); w.setAreas(one, 1); double pk = 0.0;
            for (int n = 0; n < 48000; ++n) {
                if (flip && n % 240 == 0) w.setAreas((n / 240) % 2 ? A.data() : B.data(), 32);
                const float in = (n % 218) == 0 ? 1.f : 0.f;
                const float o = w.process(in); if (n > 4800) pk = std::max(pk, (double)std::fabs(o));
            }
            return pk;
        };
        const double held = std::max(peakOf(false, A.data()), peakOf(false, B.data())), moving = peakOf(true, A.data());
        CHECK(moving < 1.3 * held, "moving fast keeps its level (peak %.2f moving, %.2f held)", moving, held);
    }
    section("23. The larynx: a real pulse, in her range, on your note");
    {
        const std::string txt = "event a\n duration 1800\n";
        auto lib = std::make_shared<EventLibrary>(parseLibrary(txt));
        ShapeFrame fr{}; fr.gain = 1.f; fr.voiced = 1.f; for (float& v : fr.area) v = 3.f;
        lib->events[0].shapes.assign(360, fr); lib->events[0].shapeStepMs = 5.f;
        auto say = [&](double hz, float low) {
            Engine e; Settings s; s.autoNext = false; s.wet = 1.f; s.glottis = true; s.character = 1.f; s.topHz = 12000.f; s.foldLowHz = low; s.wordBreath = 0.f; s.folds = 0.f;
            e.setSettings(s); e.prepare(FS); e.setLibrary(lib); e.selectEvent(0);
            std::vector<float> in((size_t)(1.5 * FS)); for (size_t i = 0; i < in.size(); ++i) in[i] = (float)(0.3 * std::sin(2 * M_PI * hz * i / FS));
            return run(e, in, [&](size_t i) { if (i == 0) e.pedal(); });
        };
        auto pw = [&](const std::vector<float>& y, double f) {
            size_t a = (size_t)(0.7 * FS), n = (size_t)(0.5 * FS); double re = 0, im = 0;
            for (size_t i = 0; i < n; ++i) { const double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / (n - 1)); re += w * y[a + i] * std::cos(2 * M_PI * f * i / FS); im -= w * y[a + i] * std::sin(2 * M_PI * f * i / FS); }
            return 10 * std::log10(re * re + im * im + 1e-20);
        };
        auto y = say(220.0, 155.f);
        double h[9]; for (int k = 1; k <= 8; ++k) h[k] = pw(y, 220.0 * k);
        std::printf("         harmonics 1-8 against the first: %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f dB\n", 0.0, h[2] - h[1], h[3] - h[1], h[4] - h[1], h[5] - h[1], h[6] - h[1], h[7] - h[1], h[8] - h[1]);
        CHECK(h[2] > h[3] - 2.0 && h[3] > h[4] - 2.0 && h[4] > h[5] - 2.0, "the harmonics fall evenly: a real pulse, not a hollow square wave");
        CHECK(h[1] - h[2] < 15.0, "the second harmonic is there (%.0f dB under the first)", h[1] - h[2]);
        auto lowNote = say(110.0, 155.f); const double up = pw(lowNote, 220.0), sub = pw(lowNote, 110.0);
        CHECK(up - sub > 20.0, "a note under her range rings an octave up (%.0f dB over the note itself)", up - sub);
        auto keep = say(110.0, 0.f); CHECK(pw(keep, 110.0) - pw(keep, 165.0) > 20.0, "with the range off, the note stays where it is");
        auto high = say(330.0, 155.f); CHECK(pw(high, 330.0) - pw(high, 165.0) > 25.0, "a note in her range keeps its pitch exactly");
    }
    section("20. Voice profile: anatomy and shapes load and are used");
    {
        const std::string path = std::string(HOTSTUFF_EVENTS_DIR) + "/../assets/voices/mean_w.voice";
        std::string err; auto v = loadVoiceProfile(path, &err);
        CHECK((bool)v, "the woman's profile loads %s", err.c_str());
        if (v) {
            CHECK(v->poses.size() == 12 && v->body.lengthCm > 10.f && v->body.lengthCm < 20.f, "12 vowel shapes, a body length of %.1f cm", v->body.lengthCm);
            CHECK(v->find(phonemeIndex("AA")) != nullptr, "the vowels are there");
        }
        CHECK(!loadVoiceProfile(std::string(HOTSTUFF_EVENTS_DIR) + "/no_such.voice"), "a missing file gives no voice, not a crash");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
