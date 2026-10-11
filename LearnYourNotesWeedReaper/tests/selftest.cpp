// selftest.cpp -- headless tests for Theory + PolyPitch (+ GameLogic, added later).
#include "Theory.h"
#include "PolyPitch.h"
#include "Synth.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

using namespace wr;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) ++g_pass; else { ++g_fail; std::printf("  FAIL %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)
#define INFO(cond, ...)  do { if (cond) ++g_pass; else { std::printf("  (info) "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

struct Heard { double t; NoteEvent ev; };

// Runs the detector + tracker over a synthetic signal the way the GraphicsInfo
// worker does: every `hopMs`, analyse the newest 4096 samples.
static double g_hopMs = 12.0;
static std::vector<Heard> runPipeline(const std::vector<float>& sig, double fs, float sens, PolyConfig* cfgOut = nullptr) {
    PolyConfig cfg; cfg.sampleRate = (float)fs; cfg.sensitivity = sens;
    LivePoly lp(cfg);
    lp.useYin = std::getenv("WR_NOYIN") == nullptr; lp.useRamp = std::getenv("WR_NORAMP") == nullptr;
    if (cfgOut) *cfgOut = cfg;
    std::vector<Heard> out; std::vector<NoteEvent> evs;
    const size_t hop = (size_t)(g_hopMs * 0.001 * fs);
    for (size_t end = (size_t)cfg.frame; end <= sig.size(); end += hop) {
        evs.clear();
        lp.process(sig.data() + (end - (size_t)cfg.frame), evs);
        for (auto& e : evs) out.push_back({ (double)end / fs, e });
    }
    return out;
}

// How soon is a note announced, and how much junk comes first? (hop 6 ms: what the live analyser really runs at)
static void testLatencyAndJunk() {
    std::printf("[latency / junk, hop 6 ms]\n");
    const double fs = 48000.0; g_hopMs = 6.0;
    double sumDelay = 0; int found = 0, total = 0, junk = 0;
    const int singles[] = {40, 45, 50, 55, 60, 64, 69, 72};
    for (int midi : singles) {
        std::vector<float> sig((size_t)(1.2 * fs), 0.f); uint32_t rng = 99u + (uint32_t)midi;
        wrtest::addPluck(sig, fs, { midi, 0.30, 0.25, -1.0, 0.7 }, rng);
        for (auto& v : sig) v += (float)((wrtest::rngUnit(rng) * 2 - 1) * 0.002);
        auto h = runPipeline(sig, fs, 0.65f);
        ++total; double first = -1;
        for (auto& e : h) {
            if (!e.ev.on) continue;
            if (e.ev.midi % 12 == midi % 12) { if (first < 0) first = e.t; }
            else if (e.t < 0.9) ++junk;
        }
        if (first >= 0) { ++found; sumDelay += first - 0.30; }
    }
    std::printf("  single notes: %d/%d found, mean time to ON %.0f ms, junk ONs (wrong pitch class) %d\n", found, total, found ? 1000.0 * sumDelay / found : -1.0, junk);
    // strummed chords: time until ALL notes are on, and junk
    double sumAll = 0; int full = 0, nch = 0, cjunk = 0;
    for (int root : {0, 2, 4, 7, 9}) for (int ci : {0, 1, 8}) {
        auto pos = fingerChord(root, chords()[(size_t)ci].intervals);
        std::vector<float> sig((size_t)(1.4 * fs), 0.f); uint32_t rng = 5u + (uint32_t)(root * 7 + ci);
        uint16_t want = 0; double t = 0.30;
        for (auto& p : pos) { const int m = kOpenString[p.string] + p.fret; want |= (uint16_t)(1u << (m % 12)); wrtest::addPluck(sig, fs, { m, t, 0.2, -1.0, 0.7 }, rng); t += 0.014; }
        for (auto& v : sig) v += (float)((wrtest::rngUnit(rng) * 2 - 1) * 0.002);
        auto h = runPipeline(sig, fs, 0.65f);
        ++nch; double tAll = -1; uint16_t seen = 0;
        for (auto& e : h) {
            if (!e.ev.on) continue;
            const uint16_t bit = (uint16_t)(1u << (e.ev.midi % 12));
            if (want & bit) { seen |= bit; if (tAll < 0 && (seen & want) == want) tAll = e.t; }
            else if (e.t < 1.0) ++cjunk;
        }
        if (tAll >= 0) { ++full; sumAll += tAll - 0.30; }
    }
    std::printf("  strummed chords: %d/%d complete, mean time to ALL notes %.0f ms, junk ONs %d\n", full, nch, full ? 1000.0 * sumAll / full : -1.0, cjunk);
    g_hopMs = 12.0;
}

// Pitch classes sounding at time t. `strong` additionally returns only those whose
// announced strength reached `strongMin` (what the game treats as "definitely
// played" when judging for FOREIGN notes).
static uint16_t pcsOnAt(const std::vector<Heard>& h, double t, uint16_t* strong = nullptr, float strongMin = 0.35f) {
    int cnt[128] = {}; float str[128] = {};
    for (auto& e : h) { if (e.t > t) break; cnt[e.ev.midi] += e.ev.on ? 1 : -1; if (e.ev.on) str[e.ev.midi] = e.ev.strength; }
    uint16_t m = 0, s = 0;
    for (int i = 0; i < 128; ++i) if (cnt[i] > 0) { m |= (uint16_t)(1u << (i % 12)); if (str[i] >= strongMin) s |= (uint16_t)(1u << (i % 12)); }
    if (strong) *strong = s;
    return m;
}


// A bright pickup-like string (flat upper partials) over mains hum + hiss. The detector must report the one
// played pitch class and nothing else.
static void testBrightWithHum() {
    std::printf("[bright string + hum + hiss]\n");
    const double fs = 48000.0; int bad = 0, badHum = 0, total = 0;
    for (int midi = 40; midi <= 79; midi += 3) for (int hum = 0; hum < 2; ++hum) {
        std::vector<float> sig((size_t)(1.6 * fs), 0.f); uint32_t rng = 7u + (uint32_t)midi;
        wrtest::Pluck pl{ midi, 0.3, 0.30, -1.0, 0.35 };
        wrtest::addPluck(sig, fs, pl, rng);
        for (size_t i = 0; i < sig.size(); ++i) {
            const double t = (double)i / fs;
            double n = (wrtest::rngUnit(rng) * 2.0 - 1.0) * 0.004;
            if (hum) n += 0.012 * std::sin(6.2831853 * 50.0 * t) + 0.010 * std::sin(6.2831853 * 150.0 * t) + 0.008 * std::sin(6.2831853 * 250.0 * t) + 0.005 * std::sin(6.2831853 * 350.0 * t);
            sig[i] += (float)n;
        }
        auto h = runPipeline(sig, fs, 0.65f);
        const uint16_t pcs = pcsOnAt(h, 1.0);
        ++total;
        if (pcs != (uint16_t)(1u << (midi % 12))) { if (!hum) ++bad; else ++badHum; std::printf("  midi %d hum %d -> pcs mask %03x (want %03x)\n", midi, hum, pcs, 1u << (midi % 12)); }
    }
    INFO(badHum == 0, "%d single notes with LOUD mains hum still gain a stray pitch class (no hum rejection yet)", badHum);
    CHECK(bad == 0, "%d of %d single notes came back with wrong/extra pitch classes", bad, total);
}

static void testTheory() {
    std::printf("[theory]\n");
    CHECK(noteNameToMidi("note_C4") == 60, "C4");
    CHECK(noteNameToMidi("A4") == 69, "A4");
    CHECK(noteNameToMidi("note_Db2") == 37, "Db2");
    CHECK(noteNameToMidi("note_C#-1") == 1, "C#-1");
    CHECK(midiToNoteName(61) == "note_C#4", "name %s", midiToNoteName(61).c_str());
    ExerciseRequest r; r.mode = Mode::Scales; r.root = 9; r.scaleIndex = 1;   // A natural minor
    Exercise e = makeExercise(r);
    CHECK(e.steps.size() == 8, "A minor = 8 notes, got %zu", e.steps.size());
    CHECK(e.title == "A Natural Minor (Aeolian)", "title %s", e.title.c_str());
    r.root = 0; r.scaleIndex = 3; r.direction = Direction::UpDown;             // C melodic minor up/down
    e = makeExercise(r);
    CHECK(e.steps.size() == 15, "melodic up/down = 15, got %zu", e.steps.size());
    CHECK(e.steps[5].pcMask == (1u << 9), "ascending 6th is A");
    CHECK(e.steps[9].pcMask == (1u << 8), "descending 6th is Ab");
    r.mode = Mode::Chords; r.root = 7; r.chordIndex = 8;                       // G7
    e = makeExercise(r);
    CHECK(e.steps.size() == 1 && e.steps[0].label == "G7", "G7 label %s", e.steps[0].label.c_str());
    CHECK(popcount16(e.steps[0].pcMask) == 3 && e.steps[0].optionalMask != 0, "G7: 5th optional");
    r.mode = Mode::Progressions; r.root = 0; r.progIndex = 0;
    e = makeExercise(r);
    CHECK(e.steps.size() == 4 && e.steps[2].label == "Am", "I V vi IV in C: step3 %s", e.steps[2].label.c_str());
    // every chord x root must have a guitar voicing
    int missing = 0;
    for (const auto& c : chords()) for (int root = 0; root < 12; ++root)
        if (fingerChord(root, c.intervals).empty()) { ++missing; std::printf("  no voicing: %s root %d\n", c.name, root); }
    CHECK(missing == 0, "%d chords without a guitar voicing", missing);
    // melody fingering stays on the neck
    r.mode = Mode::Scales; r.instrument = Instrument::Guitar; r.direction = Direction::Up;
    int bad = 0;
    for (size_t si = 0; si < scales().size(); ++si) for (int root = 0; root < 12; ++root) {
        r.scaleIndex = (int)si; r.root = root;
        Exercise ex = makeExercise(r);
        std::vector<int> m; for (auto& s : ex.steps) m.push_back(s.midi[0]);
        auto pos = fingerMelody(m);
        for (size_t i = 0; i < pos.size(); ++i)
            if (pos[i].string < 0 || kOpenString[pos[i].string] + pos[i].fret != m[i]) ++bad;
    }
    CHECK(bad == 0, "%d scale notes without a valid fretboard position", bad);
}

static void testChordDetection(float sens, double fs) {
    std::printf("[chords @%.0f Hz, sens %.2f]\n", fs, sens);
    int total = 0, ok = 0, missCount = 0, extraCount = 0; std::vector<std::string> fails;
    struct Obs { bool allReq; float maxForeign; float minReq; };
    std::vector<Obs> obs;
    uint32_t rng = 12345;
    for (const auto& cd : chords()) for (int root = 0; root < 12; root += 1) {
        auto pos = fingerChord(root, cd.intervals);
        if (pos.empty()) continue;
        std::vector<float> sig((size_t)(fs * 1.4), 0.f);
        double t = 0.1; double amp = 0.18 + 0.1 * wrtest::rngUnit(rng);
        for (auto& p : pos) {
            wrtest::addPluck(sig, fs, { kOpenString[p.string] + p.fret, t, amp * (0.8 + 0.4 * wrtest::rngUnit(rng)) }, rng);
            t += 0.014;
        }
        for (auto& v : sig) v += (float)((wrtest::rngUnit(rng) * 2 - 1) * 0.002);      // mic / hum floor
        auto heard = runPipeline(sig, fs, sens);
        uint16_t gotStrong = 0;
        const uint16_t got = pcsOnAt(heard, 0.9, &gotStrong);
        float pcStr[12] = {};                                   // peak announced strength per pitch class
        for (auto& h : heard) if (h.ev.on) pcStr[h.ev.midi % 12] = std::max(pcStr[h.ev.midi % 12], h.ev.strength);
        uint16_t chordPcs = 0, optional = 0;
        std::set<int> ivs; for (int iv : cd.intervals) ivs.insert(iv % 12);
        for (int iv : cd.intervals) chordPcs |= (uint16_t)(1u << ((root + iv) % 12));
        uint16_t req = chordPcs;
        if (ivs.size() >= 4 && ivs.count(7)) { optional = (uint16_t)(1u << ((root + 7) % 12)); req = (uint16_t)(chordPcs & ~optional); }
        ++total;
        { Obs o; o.allReq = ((got & req) == req); o.maxForeign = 0; o.minReq = 9;
          for (int pc = 0; pc < 12; ++pc) {
              if (!((got >> pc) & 1)) { if ((req >> pc) & 1) o.minReq = 0; continue; }
              if (!((chordPcs >> pc) & 1)) o.maxForeign = std::max(o.maxForeign, pcStr[pc]);
              else if ((req >> pc) & 1) o.minReq = std::min(o.minReq, pcStr[pc]);
          }
          obs.push_back(o); }
        const bool pass = ((got & req) == req) && ((gotStrong & ~chordPcs) == 0);
        if (pass) ++ok; else {
            const unsigned miss = (unsigned)(req & ~got), extra = (unsigned)(gotStrong & ~chordPcs);
            if (miss) ++missCount;
            if (extra) ++extraCount;
            char b[160]; std::snprintf(b, sizeof b, "%s %s: want %03x got %03x  (missing %03x, foreign %03x)", rootName(root), cd.name, (unsigned)chordPcs, (unsigned)got, miss, extra);
            fails.push_back(b);
        }
    }
    std::printf("  %d / %d chords exact (%.1f%%)   with a missing note: %d, with a foreign note: %d\n", ok, total, 100.0 * ok / total, missCount, extraCount);
    std::printf("  pass-rate if a FOREIGN note must reach strength T to count (required notes always accepted):\n    ");
    for (float T : {0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f}) {
        int p = 0; for (auto& o : obs) if (o.allReq && o.maxForeign < T) ++p;
        std::printf("T=%.1f: %.1f%%   ", T, 100.0 * p / (double)obs.size());
    }
    std::printf("\n");
    int shown = 0;
    for (const auto& f : fails) if (f.find("(missing 000") == std::string::npos && shown++ < 12) std::printf("    %s\n", f.c_str());
    INFO(ok >= total * 0.92, "raw chord transcription %.1f%% (the game judges ghost-tolerantly, see e2e below)", 100.0 * ok / total);
}

static void testScaleDetection(double fs, bool damped) {
    std::printf("[scale runs @%.0f Hz, %s]\n", fs, damped ? "each note stopped by the next (typical)" : "every note rings on (worst case, informational)");
    uint32_t rng = 777; int runs = 0, okRuns = 0; std::vector<std::string> fails;
    ExerciseRequest r; r.mode = Mode::Scales; r.instrument = Instrument::Guitar;
    for (int root = 0; root < 12; root += 1) for (int si : {0, 1, 11}) {
        r.root = root; r.scaleIndex = si;
        Exercise ex = makeExercise(r);
        std::vector<float> sig((size_t)(fs * (0.4 + 0.42 * ex.steps.size())), 0.f);
        double t = 0.2;
        for (auto& s : ex.steps) { wrtest::addPluck(sig, fs, { s.midi[0], t, 0.25, damped ? t + 0.42 : -1.0 }, rng); t += 0.42; }
        for (auto& v : sig) v += (float)((wrtest::rngUnit(rng) * 2 - 1) * 0.002);
        auto heard = runPipeline(sig, fs, 0.5f);
        std::vector<int> pcs; for (auto& h : heard) if (h.ev.on && h.ev.strength >= 0.35f) pcs.push_back(h.ev.midi % 12);
        std::vector<int> want; for (auto& s : ex.steps) want.push_back(s.midi[0] % 12);
        ++runs;
        if (pcs == want) ++okRuns; else {
            std::string a, b; for (int p : pcs) a += pcName(p, false) + " "; for (int p : want) b += pcName(p, false) + " ";
            fails.push_back(std::string(rootName(root)) + " " + scales()[(size_t)si].name + "\n      want " + b + "\n      got  " + a);
        }
    }
    std::printf("  %d / %d scale runs produced exactly the right note sequence\n", okRuns, runs);
    for (size_t i = 0; i < fails.size() && i < 4; ++i) std::printf("    %s\n", fails[i].c_str());
    INFO(okRuns >= runs * 0.9, "raw scale-sequence %d/%d exact", okRuns, runs);
}

static void testRepeatedNote(double fs) {
    std::printf("[repeated note]\n");
    uint32_t rng = 99; int ok = 0, n = 0;
    for (int midi : {45, 52, 57, 64, 69, 76}) {
        std::vector<float> sig((size_t)(fs * 2.0), 0.f);
        wrtest::addPluck(sig, fs, { midi, 0.2, 0.25 }, rng);
        wrtest::addPluck(sig, fs, { midi, 0.8, 0.25 }, rng);         // same string re-plucked while the first still rings
        auto heard = runPipeline(sig, fs, 0.5f);
        int ons = 0; for (auto& h : heard) if (h.ev.on && h.ev.strength >= 0.35f && h.ev.midi % 12 == midi % 12) ++ons;
        ++n; if (ons == 2) ++ok; else std::printf("    midi %d: %d onsets (want 2)\n", midi, ons);
    }
    INFO(ok >= n - 1, "re-pluck detection %d/%d", ok, n);
}

static void testSilenceAndNoise(double fs) {
    std::printf("[silence / noise]\n");
    uint32_t rng = 5;
    std::vector<float> sig((size_t)(fs * 1.0), 0.f);
    for (auto& v : sig) v = (float)((wrtest::rngUnit(rng) * 2 - 1) * 0.004);   // faint hiss
    auto heard = runPipeline(sig, fs, 0.5f);
    int ons = 0; for (auto& h : heard) if (h.ev.on) ++ons;
    CHECK(ons == 0, "hiss produced %d false notes", ons);
}

static void testSpeed(double fs) {
    PolyConfig cfg; cfg.sampleRate = (float)fs; PolyPitch pp(cfg);
    std::vector<float> sig((size_t)(fs * 1.0), 0.f); uint32_t rng = 1;
    for (int m : {40, 47, 52, 56, 59, 64}) wrtest::addPluck(sig, fs, { m, 0.0, 0.2 }, rng);
    std::vector<PolyNote> det;
    const int iters = 400;
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < iters; ++i) pp.analyze(sig.data() + 2000 + (i % 20) * 100, det);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / iters;
    std::printf("[speed] %.3f ms per frame (6-note chord)\n", ms);
    CHECK(ms < 2.0, "analysis too slow: %.3f ms", ms);
}

// ─────────────────────────────────────────────────────────────────────────
//  Game rules, end to end
// ─────────────────────────────────────────────────────────────────────────
#include "GameLogic.h"

struct Played { int midi; double at; };            // `at` = seconds after "Listening" begins

// Drives the logic at 60 Hz until it reaches Listening; returns that time.
static double runToListening(GameLogic& g, double& t) {
    g.start(t);
    int guard = 0;
    while (g.phase() != Phase::Listening && g.phase() != Phase::CountIn && ++guard < 20000) { t += 1.0 / 60; g.update(t); g.takeActions(); }
    return t;
}

// Plays `perf` against the logic with exact (piano-style) events; returns the final verdict.
static Verdict pianoRound(Settings s, const std::vector<Played>& perf, double* timeToVerdict = nullptr, GameLogic* out = nullptr) {
    s.instrument = Instrument::Piano; s.countdownSec = 1;
    GameLogic g; g.configure(s); double t = 0;
    runToListening(g, t);
    double tL = t;
    if (g.phase() == Phase::CountIn) {                       // Hard: 4 beats of count-in first
        int guard = 0; while (g.phase() != Phase::Listening && ++guard < 20000) { t += 1.0 / 60; g.update(t); g.takeActions(); }
        tL = g.beatPhase(t) >= 0 ? t : t;
    }
    // beat 0 of the performance = start of Listening for Easy; for Hard the first expected note is exactly now
    size_t next = 0; const double end = t + 30;
    const double base = t;
    while (t < end) {
        t += 1.0 / 240;
        while (next < perf.size() && t >= base + perf[next].at) {
            g.onHeard({ perf[next].midi, true, 1.0f, base + perf[next].at }); ++next;
        }
        g.update(t); g.takeActions();
        if (g.phase() == Phase::Success || g.phase() == Phase::Fail) { if (timeToVerdict) *timeToVerdict = t - base; if (out) *out = g; return g.verdict(); }
    }
    if (out) *out = g;
    return Verdict::None;
}

static std::vector<Played> scalePerf(const Exercise& ex, double spacing, double start = 0.3) {
    std::vector<Played> p; double t = start;
    for (auto& st : ex.steps) { p.push_back({ st.midi[0], t }); t += spacing; }
    return p;
}

static void testRulesPiano() {
    std::printf("[rules: piano]\n");
    Settings s; s.mode = Mode::Scales; s.root = 0; s.scaleIndex = 0; s.startBpm = 60; s.bpmStep = 5;
    ExerciseRequest rq; rq.mode = Mode::Scales; rq.root = 0; rq.scaleIndex = 0;
    Exercise ex = makeExercise(rq);

    CHECK(pianoRound(s, scalePerf(ex, 0.4)) == Verdict::Ok, "C major in order should pass");
    { GameLogic g; CHECK(pianoRound(s, scalePerf(ex, 3.0)) == Verdict::Ok, "slow playing is fine in Easy"); }
    {   // 'A B C' with the second note doubled: AA B C -> error
        auto p = scalePerf(ex, 0.4); p.insert(p.begin() + 1, p[0]); for (size_t i = 1; i < p.size(); ++i) p[i].at = 0.3 + 0.4 * (double)i;
        CHECK(pianoRound(s, p) == Verdict::Wrong, "C C D ... must be an error");
    }
    {   // wrong note in the middle
        auto p = scalePerf(ex, 0.4); p[3].midi += 1;
        CHECK(pianoRound(s, p) == Verdict::Wrong, "a wrong note must be an error");
    }
    {   // octave doesn't matter (pitch class)
        auto p = scalePerf(ex, 0.4); p[2].midi += 12; p[4].midi -= 12;
        CHECK(pianoRound(s, p) == Verdict::Ok, "other octaves are fine");
    }
    {   // skipped note
        auto p = scalePerf(ex, 0.4); p.erase(p.begin() + 3);
        CHECK(pianoRound(s, p) == Verdict::Wrong, "a skipped note must be an error");
    }
    {   // bpm goes up on success
        GameLogic out; pianoRound(s, scalePerf(ex, 0.4), nullptr, &out);
        CHECK(out.bpm() == 65, "bpm should step 60 -> 65, got %d", out.bpm());
        CHECK(out.stats().score > 0 && out.stats().streak == 1, "score/streak");
    }
    // Chords
    Settings c = s; c.mode = Mode::Chords; c.chordIndex = 0; c.root = 0;          // C major
    ExerciseRequest cq; cq.mode = Mode::Chords; cq.root = 0; cq.chordIndex = 0;
    Exercise ce = makeExercise(cq);
    {
        std::vector<Played> p = { {60, 0.30}, {64, 0.33}, {67, 0.36} };
        CHECK(pianoRound(c, p) == Verdict::Ok, "C major chord (rolled) should pass");
        p = { {48, 0.3}, {64, 0.3}, {67, 0.3}, {72, 0.3} };
        CHECK(pianoRound(c, p) == Verdict::Ok, "C major with doubled octaves should pass");
        p = { {60, 0.3}, {64, 0.3} };
        CHECK(pianoRound(c, p) == Verdict::Missing, "C-E only is a missing note");
        p = { {60, 0.3}, {64, 0.3}, {67, 0.3}, {62, 0.3} };
        CHECK(pianoRound(c, p) == Verdict::Wrong, "an extra D is a wrong note");
        p = { {60, 0.3}, {63, 0.3}, {67, 0.3} };
        CHECK(pianoRound(c, p) == Verdict::Wrong, "C minor is not C major");
    }
    {   // 7th chord with the 5th left out is accepted
        Settings d = c; d.chordIndex = 8; d.root = 7;                              // G7
        std::vector<Played> p = { {55, 0.3}, {59, 0.3}, {65, 0.3} };               // G B F (no D)
        CHECK(pianoRound(d, p) == Verdict::Ok, "G7 without the 5th is fine");
    }
    {   // progression: I V vi IV in C
        Settings pr = s; pr.mode = Mode::Progressions; pr.progIndex = 0; pr.root = 0;
        std::vector<Played> p = {
            {60,0.3},{64,0.3},{67,0.3},   {67,1.2},{71,1.2},{62,1.2},    {69,2.1},{72,2.1},{64,2.1},   {65,3.0},{69,3.0},{60,3.0} };
        CHECK(pianoRound(pr, p) == Verdict::Ok, "I V vi IV in C should pass");
        p = { {60,0.3},{64,0.3},{67,0.3},   {67,1.2},{71,1.2},{62,1.2},    {69,2.1},{72,2.1},{64,2.1},   {65,3.0},{68,3.0},{60,3.0} };
        CHECK(pianoRound(pr, p) == Verdict::Wrong, "a wrong chord in the progression must fail");
    }
    {   // Hard: on the beat passes, late fails
        Settings h = s; h.difficulty = Difficulty::Hard; h.startBpm = 120;          // 0.5 s per beat
        auto p = scalePerf(ex, 0.5, 0.0);
        CHECK(pianoRound(h, p) == Verdict::Ok, "Hard: playing on the beat should pass");
        p = scalePerf(ex, 0.5, 0.0); for (size_t i = 3; i < p.size(); ++i) p[i].at += 0.30;
        CHECK(pianoRound(h, p) == Verdict::Late, "Hard: drifting off the beat should fail");
        p = scalePerf(ex, 0.8, 0.0);
        CHECK(pianoRound(h, p) != Verdict::Ok, "Hard: too slow should fail");
    }
}

// Renders a performance as audio, runs the real detector pipeline, and feeds
// the resulting HeardNote stream to the rules.
static std::string g_lastMsg;
static Verdict guitarRound(Settings s, const std::vector<Played>& perf, bool damp, float sens = 0.5f, uint32_t seed = 4242) {
    s.instrument = Instrument::Guitar; s.countdownSec = 1;
    GameLogic g; g.configure(s); g.setLatencies(0.05, 0.0);
    double t = 0; runToListening(g, t);
    if (g.phase() == Phase::CountIn) { int guard = 0; while (g.phase() != Phase::Listening && ++guard < 20000) { t += 1.0 / 60; g.update(t); g.takeActions(); } }
    const double base = t;
    const double fs = 48000.0;
    double lastAt = 0; for (auto& p : perf) lastAt = std::max(lastAt, p.at);
    const double lead = 0.6;                                              // quiet lead-in so the detector is warm
    std::vector<float> sig((size_t)((lead + lastAt + 3.5) * fs), 0.f);
    uint32_t rng = seed;
    for (size_t i = 0; i < perf.size(); ++i) {
        const double stop = damp && i + 1 < perf.size() ? lead + perf[i + 1].at : -1.0;
        wrtest::addPluck(sig, fs, { perf[i].midi, lead + perf[i].at, 0.22, stop }, rng);
    }
    for (auto& v : sig) v += (float)((wrtest::rngUnit(rng) * 2 - 1) * 0.002);

    PolyConfig cfg; cfg.sampleRate = (float)fs; cfg.sensitivity = sens;
    PolyPitch pp(cfg); NoteTracker tr; std::vector<PolyNote> det; std::vector<NoteEvent> evs; std::vector<int> act;
    const size_t hop = (size_t)(0.012 * fs);
    size_t end = (size_t)cfg.frame;
    for (double now = base; now < base + lead + lastAt + 3.4; now += 1.0 / 240) {
        const double audioT = now - base + lead;                          // seconds of audio "heard" so far
        while (end <= (size_t)(audioT * fs) && end <= sig.size()) {
            tr.activeMidis(act); pp.setPreferred(act);
            pp.analyze(sig.data() + (end - (size_t)cfg.frame), det);
            evs.clear(); tr.update(det, pp.lastRms() < pp.gate(), evs);
            for (auto& e : evs) {
                if (std::getenv("WR_TRACE")) std::printf("      [%.3f] %s %s%d str %.2f\n", (double)end / fs - lead, e.on ? "ON " : "off", pcName(e.midi % 12, false).c_str(), e.midi / 12 - 1, e.strength);
                if (e.on) g.onHeard({ e.midi, true, e.strength, base + ((double)end / fs - lead) + 0.045 /* ~detection latency */ });
                else g.onHeard({ e.midi, false, 0.f, base + ((double)end / fs - lead) });
            }
            end += hop;
        }
        g.update(now); g.takeActions();
        if (g.phase() == Phase::Success || g.phase() == Phase::Fail) { g_lastMsg = g.message(); return g.verdict(); }
    }
    return Verdict::None;
}

static void testRulesGuitar() {
    std::printf("[rules: guitar through the real detector]\n");
    int okRuns = 0, runs = 0, rejRuns = 0, rejTotal = 0;
    std::vector<std::string> bad;
    Settings s; s.mode = Mode::Scales; s.startBpm = 60;
    for (int root : {0, 2, 4, 5, 7, 9, 11}) for (int si : {0, 1, 11}) {
        s.root = root; s.scaleIndex = si;
        ExerciseRequest rq; rq.mode = Mode::Scales; rq.instrument = Instrument::Guitar; rq.root = root; rq.scaleIndex = si;
        Exercise ex = makeExercise(rq);
        auto perf = scalePerf(ex, 0.5);
        ++runs;
        const Verdict v = guitarRound(s, perf, true);
        if (v == Verdict::Ok) ++okRuns; else bad.push_back(std::string(rootName(root)) + " " + scales()[(size_t)si].name + " -> verdict " + std::to_string((int)v) + " (idx " + "?" + ")");
        // a wrong note somewhere in the middle must be caught
        auto wrongPerf = perf; wrongPerf[3].midi += (root % 2 ? 1 : 2);
        ++rejTotal; if (guitarRound(s, wrongPerf, true) == Verdict::Wrong) ++rejRuns;
    }
    std::printf("  correct scales accepted: %d / %d    wrong-note scales rejected: %d / %d\n", okRuns, runs, rejRuns, rejTotal);
    for (size_t i = 0; i < bad.size() && i < 6; ++i) std::printf("    %s\n", bad[i].c_str());
    CHECK(okRuns >= runs * 0.85, "guitar scale acceptance %d/%d", okRuns, runs);
    CHECK(rejRuns >= rejTotal * 0.8, "guitar wrong-note rejection %d/%d", rejRuns, rejTotal);

    // repeated note: C C D
    { ExerciseRequest rq; rq.mode = Mode::Scales; rq.instrument = Instrument::Guitar; rq.root = 9; rq.scaleIndex = 1;
      Exercise ex = makeExercise(rq); auto perf = scalePerf(ex, 0.55);
      perf.insert(perf.begin() + 1, perf[0]); for (size_t i = 1; i < perf.size(); ++i) perf[i].at = 0.3 + 0.55 * (double)i;
      Settings a = s; a.root = 9; a.scaleIndex = 1;
      const Verdict v = guitarRound(a, perf, false);
      INFO(v == Verdict::Wrong, "guitar 'A A B' should be an error (got verdict %d)", (int)v); }

    // chords through the detector
    int cOk = 0, cN = 0, cRej = 0, cRejN = 0;
    Settings c; c.mode = Mode::Chords;
    for (int root : {0, 2, 4, 7, 9}) for (int ci : {0, 1, 8, 9, 7}) {
        if (const char* only = std::getenv("WR_ONLY")) { int r = -1, k = -1; std::sscanf(only, "%d:%d", &r, &k); if (r != root || k != ci) continue; }
        c.root = root; c.chordIndex = ci;
        auto pos = fingerChord(root, chords()[(size_t)ci].intervals);
        std::vector<Played> perf; double t = 0.3; for (auto& p : pos) { perf.push_back({ kOpenString[p.string] + p.fret, t }); t += 0.014; }
        ++cN;
        { const Verdict vv = guitarRound(c, perf, false);
          if (vv == Verdict::Ok) ++cOk;
          else std::printf("    chord %s %s -> verdict %d: %s\n", rootName(root), chords()[(size_t)ci].name, (int)vv, g_lastMsg.c_str()); }
        // a different chord on the same root (minor <-> major, or major) must be rejected
        const int other = (ci == 0) ? 1 : 0;
        auto pos2 = fingerChord(root, chords()[(size_t)other].intervals);
        std::vector<Played> perf2; t = 0.3; for (auto& p : pos2) { perf2.push_back({ kOpenString[p.string] + p.fret, t }); t += 0.014; }
        if (ci != 7 && ci != 8 && ci != 9) { ++cRejN; if (guitarRound(c, perf2, false) != Verdict::Ok) ++cRej; }
    }
    std::printf("  correct chords accepted: %d / %d    wrong chords rejected: %d / %d\n", cOk, cN, cRej, cRejN);
    CHECK(cOk >= cN * 0.8, "guitar chord acceptance %d/%d", cOk, cN);
    CHECK(cRej >= cRejN * 0.7, "guitar wrong-chord rejection %d/%d", cRej, cRejN);
}

int main() {
    testBrightWithHum();
    testLatencyAndJunk();
    testRulesPiano();
    testRulesGuitar();
    testTheory();
    testChordDetection(0.5f, 48000.0);
    testChordDetection(0.5f, 44100.0);
    testScaleDetection(48000.0, true);
    testScaleDetection(48000.0, false);
    testRepeatedNote(48000.0);
    testSilenceAndNoise(48000.0);
    testSpeed(48000.0);
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
