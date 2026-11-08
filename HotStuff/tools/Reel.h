// Reel.h -- the standard HotStuff listening reel, shared by hotstuff_tests and
// hotstuff_experiments.
//
// Every scenario is played with the SAME reference input: a band-limited
// harmonic stack (a sawtooth spectrum, 1/k amplitudes, every harmonic of
// 110 Hz below 20 kHz, nothing else -- no aliasing, no vibrato), so any change
// you hear or measure comes from the mouth. renderReel() writes one WAV with
// the reference first, then every scenario in Mode B and Mode A, separated by
// short gaps, plus a CSV of where each one starts.
#pragma once
#include "hotstuff/Engine.h"
#include "hotstuff/Script.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace hotstuff_reel {
using namespace hotstuff;

constexpr double FS = 48000.0, PI2 = 6.283185307179586;
constexpr double kRefF0 = 110.0;                      // A2

// A minor pentatonic phrase in the guitar's range: segment i plays note i.
inline double melodyHz(int i) {
    static const double notes[] = { 110.00, 130.81, 146.83, 164.81, 196.00, 220.00, 196.00, 164.81,
                                    146.83, 130.81, 110.00, 98.00, 110.00, 146.83, 164.81, 130.81 };
    return notes[(size_t)i % (sizeof(notes) / sizeof(notes[0]))];
}

// One sustained, guitar-like note (an overdriven lead held with sustain):
// harmonics fall ~1/k^1.3 and are rolled off above ~4 kHz like a pickup and
// speaker, so it is warm, not a buzzsaw; 15 ms attack, a gentle decay, a
// vibrato that eases in after 0.3 s (5.3 Hz, +-0.35%), 60 ms release so
// segments never click. Deterministic.
inline std::vector<float> guitarNote(double seconds, double f0) {
    const size_t N = (size_t)(seconds * FS);
    std::vector<double> x(N, 0.0);
    const int K = std::max(1, (int)(9000.0 / f0));
    std::vector<double> ph(K + 1, 0.0);
    for (int k = 1; k <= K; ++k) ph[k] = 0.37 * k * k;                  // fixed phases: no peaky sawtooth edge
    double phase = 0.0;
    for (size_t i = 0; i < N; ++i) {
        const double t = i / FS;
        const double vibAmt = 0.0035 * std::clamp((t - 0.3) / 0.4, 0.0, 1.0);
        const double f = f0 * (1.0 + vibAmt * std::sin(PI2 * 5.3 * t));
        phase += PI2 * f / FS;
        double v = 0.0;
        for (int k = 1; k <= K; ++k) {
            const double hz = k * f0;
            const double a = std::pow((double)k, -1.3) / (1.0 + std::pow(hz / 4000.0, 4.0));
            v += a * std::sin(k * phase + ph[k]);
        }
        const double env = std::min(1.0, t / 0.015) * (0.75 + 0.25 * std::exp(-t / 0.8)) * std::min(1.0, (seconds - t) / 0.06);
        x[i] = v * env;
    }
    double pk = 1e-9; for (double v : x) pk = std::max(pk, std::fabs(v));
    std::vector<float> out(N);
    for (size_t i = 0; i < N; ++i) out[i] = (float)(0.4 * x[i] / pk);
    return out;
}

// Kept for tools that want the plain stack (sum sin(k w t)/k to 20 kHz).
inline std::vector<float> referenceInput(double seconds, double f0 = kRefF0) {
    const size_t N = (size_t)(seconds * FS);
    std::vector<double> x(N, 0.0);
    const int K = (int)(20000.0 / f0);
    for (int k = 1; k <= K; ++k) {
        const double w = PI2 * k * f0 / FS, a = 1.0 / k;
        for (size_t i = 0; i < N; ++i) x[i] += a * std::sin(w * (double)i);
    }
    double pk = 1e-9; for (double v : x) pk = std::max(pk, std::fabs(v));
    std::vector<float> out(N);
    for (size_t i = 0; i < N; ++i) out[i] = (float)(0.35 * x[i] / pk * std::min(1.0, i / (0.02 * FS)));
    return out;
}

inline void writeWav(const std::string& path, const std::vector<float>& x) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t n = (uint32_t)x.size(), bytes = n * 4, rate = (uint32_t)FS, br = rate * 4;
    const uint16_t fmt = 3, ch = 1, ba = 4, bits = 32;
    const uint32_t fmtSz = 16, riffSz = 36 + bytes;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riffSz, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
    std::fwrite(&fmtSz, 4, 1, f); std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f);
    std::fwrite(&rate, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(&ba, 2, 1, f); std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f); std::fwrite(x.data(), 4, n, f);
    std::fclose(f);
}

struct Scenario {
    std::string name, title;
    float seconds = 3.0f;
    float larynx = 0.f, metal = 0.f;
    std::function<Pose(float)> pose;   // live pose at time t (s); empty -> script
    std::string say;                   // script text, pedal pressed at t = 0.05 s
    float airflow = 0.f, pressure = 0.f, noise = 0.f, contact = 0.f;
    float cheekPuff = 0.f;
    std::function<float(float)> puffAt;  // optional: cheek puff over time
    float whistle = 0.f, formantTune = 0.f;
    double noteHz = 0.0;                 // > 0: play this note instead of the melody's
    bool  silentInput = false;           // no guitar (a whistle needs only breath)
    std::function<void(Settings&)> tweak;   // tools: anything else
};

inline Pose rest() { Pose p{}; return p; }

inline std::vector<Scenario> scenarios() {
    std::vector<Scenario> sc;
    auto say = [&](const std::string& name, const std::string& text, float sec, float larynx = 0.f, float metal = 0.f) {
        Scenario x; x.name = name; x.title = "say '" + text + "'"; x.seconds = sec; x.say = text; x.larynx = larynx; x.metal = metal;
        sc.push_back(x);
    };
    auto pose = [&](const std::string& name, const std::string& title, float sec, std::function<Pose(float)> f) {
        Scenario x; x.name = name; x.title = title; x.seconds = sec; x.pose = std::move(f); sc.push_back(x); return &sc.back();
    };

    // 1. Every vowel, 1 s each.
    for (const char* v : { "AA", "AE", "AH", "AO", "EH", "ER", "EY", "IH", "IY", "OW", "UH", "UW" })
        say(std::string("vowel_") + v, std::string("[") + v + ":1]", 1.f);
    // 2. Every consonant between two a's (a consonant is a movement: it needs
    //    a vowel on each side to be heard), 1 s each.
    for (const char* c : { "P", "B", "T", "D", "K", "G", "M", "N", "NG", "F", "V", "TH", "DH",
                           "S", "Z", "SH", "ZH", "HH", "L", "R", "RR", "W", "Y" })
        say(std::string("cons_") + c, std::string("a[") + c + ":1]a", 1.f);
    // 3. Combinations and useful words.
    for (const char* w : { "fo", "ti", "ye", "ba", "mamamamamama", "da", "sssssssssssa", "ie ie",
                           "yeah", "wow", "hello", "no no no", "van haaalen" })
        say(std::string("word_") + w, w, std::string(w).size() > 6 ? 2.f : 1.2f);
    // 4. The metal throat: same words, clean then screamed.
    for (const char* w : { "aaaa", "wow", "no" }) {
        say(std::string("clean_") + w, w, 1.5f);
        say(std::string("scream_") + w, w, 1.5f, 0.7f, 0.85f);
    }
    // 5. Tongue out as far as it goes: up-down, then left-right, at 2/4/8/12 Hz.
    for (int lateral = 0; lateral < 2; ++lateral)
        for (double hz : { 2.0, 4.0, 8.0, 12.0 }) {
            char nm[48]; std::snprintf(nm, sizeof nm, "tongue_%s_%gHz", lateral ? "lr" : "ud", hz);
            pose(nm, std::string("Tongue out, ") + (lateral ? "left-right" : "up-down") + " at " + std::to_string((int)hz) + " Hz", 1.5f,
                 [=](float t) { Pose p = rest(); p[JAW] = 0.45f; p[TIP_OUT] = 1.f;
                                const float v = (float)std::sin(PI2 * hz * t); if (lateral) p[TIP_LAT] = v; else p[TIP_UP] = v; return p; });
        }
    // 6. Closed mouth (a hum), then with the tongue curling up and back inside.
    auto closed = [](float tipUp) { Pose p = rest(); p[JAW] = 0.1f; p[LIP_LOWER] = 1.f; p[LIP_UPPER] = -0.4f; p[LIP_ROUND] = 0.3f;
                                    p[VELUM] = 1.f; p[TIP_UP] = tipUp; p[TIP_FWD] = -0.6f * tipUp; return p; };
    pose("hum", "Closed mouth: a hum", 1.5f, [=](float) { return closed(0.f); });
    pose("hum_tongue_curl", "Closed mouth, tongue curling up and back", 2.f, [=](float t) { return closed(std::clamp(t / 1.6f, 0.f, 1.f)); });
    // 7. Tongue out, lips closed around it.
    pose("tongue_out_lips_around", "Tongue out, lips closed around it", 1.5f, [](float) {
        Pose p = rest(); p[JAW] = 0.25f; p[TIP_OUT] = 0.7f; p[LIP_ROUND] = 1.f; p[LIP_PROTRUDE] = 0.8f; p[LIP_LOWER] = 0.6f; return p; });
    // 8. Whistle position: lips pursed to a small round hole, tongue high.
    pose("whistle_shape", "Whistle position (no breath: the guitar is the air)", 1.5f, [](float) {
        Pose p = rest(); p[JAW] = 0.1f; p[TB_X] = 0.3f; p[TB_Y] = 1.0f; p[LIP_ROUND] = 1.f; p[LIP_PROTRUDE] = 1.f; return p; });
    // 9. The rolled R: the tongue tip flutters ~27 times a second.
    say("trill_rrr", "arrrrrrrrrrra", 2.f);
    // 10. The whistle: breath through pursed lips, no guitar -- the pitch is
    //     the mouth's own resonance. Then the tongue moving retunes it, then
    //     whistle and guitar together.
    auto whistlePose = [](float tbx) { Pose p = rest(); p[JAW] = 0.1f; p[TB_X] = tbx; p[TB_Y] = 1.5f; p[LIP_ROUND] = 1.f; p[LIP_PROTRUDE] = 1.f; return p; };
    { Scenario w; w.name = "whistle_blow"; w.title = "Whistle, started by the guitar"; w.seconds = 1.5f; w.whistle = 0.6f;
      w.pose = [=](float) { return whistlePose(-0.8f); }; sc.push_back(w); }
    { Scenario w; w.name = "whistle_tongue_sweep"; w.title = "Whistle, tongue moving front to back"; w.seconds = 2.5f; w.whistle = 0.6f;
      w.pose = [=](float t) { return whistlePose(1.5f - 2.3f * std::clamp(t / 2.3f, 0.f, 1.f)); }; sc.push_back(w); }
    { Scenario w; w.name = "whistle_with_guitar"; w.title = "Whistle and guitar together"; w.seconds = 2.f; w.whistle = 0.4f;
      w.pose = [=](float) { return whistlePose(-0.8f); }; sc.push_back(w); }

    // 11. Musically meaningful shapes, the mouth as a filter.
    auto ooAa = [](float k) { Pose p = rest(); p[JAW] = 0.8f * k; p[TB_X] = -0.8f + 0.5f * k; p[TB_Y] = 0.8f - 1.4f * k;
                              p[LIP_ROUND] = 1.f - k; p[LIP_PROTRUDE] = 1.f - k; return p; };
    pose("wah_fast", "Wah: oo-aa at 2 Hz (a wah pedal rocked by the mouth)", 2.5f,
         [=](float t) { return ooAa(0.5f - 0.5f * (float)std::cos(PI2 * 2.0 * t)); });
    pose("wah_slow", "Wah: oo-aa at 0.6 Hz", 2.5f, [=](float t) { return ooAa(0.5f - 0.5f * (float)std::cos(PI2 * 0.6 * t)); });
    { Scenario r; r.name = "resonator_oh_puffed"; r.title = "Resonator: hold 'oh', cheeks puffed (a hollow body)"; r.seconds = 1.5f; r.cheekPuff = 1.f;
      r.pose = [](float) { Pose p = rest(); p[JAW] = 0.45f; p[TB_X] = -0.5f; p[TB_Y] = 0.f; p[LIP_ROUND] = 0.7f; return p; }; sc.push_back(r); }
    pose("cabinet", "Cabinet: half-rounded small opening (a closed-back box)", 1.5f, [](float) {
        Pose p = rest(); p[JAW] = 0.3f; p[TB_X] = -0.4f; p[TB_Y] = -0.2f; p[LIP_ROUND] = 0.75f; p[LIP_PROTRUDE] = 0.4f; return p; });
    pose("bite_grin", "Front teeth closed, tongue relaxed, lips stretched, minimal gap", 1.5f, [](float) {
        Pose p = rest(); p[JAW] = 0.f; p[LIP_SPREAD] = 1.f; p[LIP_UPPER] = 0.15f; p[LIP_LOWER] = 0.1f; return p; });
    { Scenario c; c.name = "cheek_pump"; c.title = "Cheeks pumping: puff and thin, 3 times a second"; c.seconds = 2.f;
      c.pose = [](float) { Pose p = rest(); p[JAW] = 0.15f; p[LIP_ROUND] = 0.8f; p[LIP_LOWER] = 0.4f; return p; };
      c.puffAt = [](float t) { return 0.5f - 0.5f * (float)std::cos(PI2 * 3.0 * t); }; sc.push_back(c); }
    say("word_i_want_van_halen", "aai waant van haleeeeeeeeeeen", 3.f);
    // Singers: low notes rounded, high notes open with the teeth showing (the
    // mouth's first resonance kept above the note). Right way, then wrong way.
    auto rounded = [](float) { Pose p = rest(); p[JAW] = 0.3f; p[TB_X] = -0.8f; p[TB_Y] = 0.5f; p[LIP_ROUND] = 1.f; p[LIP_PROTRUDE] = 0.8f; return p; };
    auto spread = [](float) { Pose p = rest(); p[JAW] = 0.7f; p[TB_X] = 0.6f; p[TB_Y] = 0.2f; p[LIP_SPREAD] = 1.f; p[LIP_UPPER] = 0.6f; return p; };
    { Scenario x; x.name = "low_note_rounded"; x.title = "Low note (E2), rounded"; x.seconds = 1.5f; x.noteHz = 82.41; x.pose = rounded; sc.push_back(x); }
    { Scenario x; x.name = "high_note_spread"; x.title = "High note (E4), open, teeth showing"; x.seconds = 1.5f; x.noteHz = 329.63; x.pose = spread; sc.push_back(x); }
    { Scenario x; x.name = "high_note_rounded"; x.title = "High note (E4), rounded (the wrong way: compare)"; x.seconds = 1.5f; x.noteHz = 329.63; x.pose = rounded; sc.push_back(x); }

    // The same neutral 'ah', formant tuning on: the mouth adapts by itself.
    auto ahN = [](float) { Pose p = rest(); p[JAW] = 0.5f; p[TB_X] = -0.2f; p[TB_Y] = -0.3f; return p; };
    { Scenario x; x.name = "tuned_low_E2"; x.title = "Formant tuning on: low note (E2), mouth rounds by itself"; x.seconds = 1.5f; x.noteHz = 82.41; x.formantTune = 1.f; x.pose = ahN; sc.push_back(x); }
    { Scenario x; x.name = "tuned_high_E4"; x.title = "Formant tuning on: high note (E4), mouth opens and spreads by itself"; x.seconds = 1.5f; x.noteHz = 329.63; x.formantTune = 1.f; x.pose = ahN; sc.push_back(x); }

    // 12. New: hum "mmm", then open into "waaaaa" while the cheeks puff out.
    {
        Scenario* x = nullptr;
        Scenario w; w.name = "hum_to_waaa_puffed"; w.title = "Hum 'mmm' -> 'waaaa', cheeks puffing out"; w.seconds = 3.f;
        w.pose = [](float t) {
            Pose p = rest();
            const float open = std::clamp((t - 0.8f) / 0.6f, 0.f, 1.f);       // mmm until 0.8 s, then w -> aa
            const float wph = std::clamp((t - 0.8f) / 0.25f, 0.f, 1.f) * (1.f - std::clamp((t - 1.05f) / 0.3f, 0.f, 1.f));
            p[JAW] = 0.1f + 0.75f * open; p[TB_X] = -0.3f; p[TB_Y] = -0.6f * open;
            p[LIP_LOWER] = 1.f - 1.4f * open; p[LIP_UPPER] = -0.4f * (1.f - open);
            p[LIP_ROUND] = 0.3f * (1.f - open) + 0.9f * wph; p[LIP_PROTRUDE] = 0.8f * wph;
            p[VELUM] = 1.f - open;
            return p; };
        w.puffAt = [](float t) { return std::clamp((t - 0.6f) / 1.2f, 0.f, 1.f); };
        sc.push_back(w); (void)x;
        Scenario flat = w; flat.name = "hum_to_waaa_flat"; flat.title = "Same, cheeks NOT puffed (compare)"; flat.puffAt = nullptr;
        sc.push_back(flat);
    }
    return sc;
}

// Per-block observer: (time, engine) after each 10 ms block.
using Observer = std::function<void(float, const Engine&)>;

inline std::vector<float> render(const Scenario& s, Mode mode, const std::vector<float>& in, const Observer& obs = {}) {
    Engine e;
    Settings st = e.settings();
    st.mode = mode;
    st.guitarIsAir = true;
    st.livePose = (bool)s.pose;
    st.larynx = s.larynx; st.metal = s.metal;
    st.airflow = s.airflow; st.pressureDrive = s.pressure; st.noiseGain = s.noise; st.contact = s.contact;
    st.cheekPuff = s.cheekPuff; st.whistle = s.whistle; st.formantTune = s.formantTune;
    if (s.tweak) s.tweak(st);
    e.setSettings(st);
    e.prepare(FS);
    if (!s.say.empty()) {
        auto lib = std::make_shared<EventLibrary>();
        lib->events.push_back(makeSayEvent("reel", s.say, s.seconds * 1000.f - 200.f));
        e.setLibrary(lib);
        e.selectEvent(0);
    }
    const size_t N = std::min(in.size(), (size_t)(s.seconds * FS));
    std::vector<float> out(N);
    bool pressed = false;
    for (size_t i0 = 0; i0 < N; i0 += 480) {
        const size_t n = std::min<size_t>(480, N - i0);
        const float t = (float)(i0 / FS);
        if (s.pose) e.setLivePose(s.pose(t));
        if (s.puffAt) { Settings c = e.settings(); c.cheekPuff = s.puffAt(t); e.setSettings(c); }
        else if (!pressed && t >= 0.05f) { e.pedal(); pressed = true; }
        e.process(in.data() + i0, out.data() + i0, n);
        if (obs) obs(t, e);
    }
    return out;
}

// The whole reel, in order, one mode per file: each segment plays the next
// note of the melody (guitarNote), with a short gap. CSV: where each starts.
inline int renderReel(const std::string& wavPath, const std::string& csvPath, Mode mode = Mode::B_FullTract) {
    const auto sc = scenarios();
    const size_t gap = (size_t)(0.25 * FS);
    std::vector<float> reel;
    FILE* csv = std::fopen(csvPath.c_str(), "w");
    if (csv) std::fprintf(csv, "start_s,note_hz,name,title\n");
    int i = 0;
    for (auto& s : sc) {
        const double f0 = s.noteHz > 0 ? s.noteHz : melodyHz(i);
        ++i;
        auto in = guitarNote(s.seconds, f0);
        if (s.silentInput) std::fill(in.begin(), in.end(), 0.f);
        const auto out = render(s, mode, in);
        if (csv) std::fprintf(csv, "%.3f,%.2f,%s,\"%s\"\n", reel.size() / FS, f0, s.name.c_str(), s.title.c_str());
        reel.insert(reel.end(), out.begin(), out.end());
        reel.insert(reel.end(), gap, 0.f);
    }
    if (csv) std::fclose(csv);
    writeWav(wavPath, reel);
    return i;
}

// The reference instrument alone, playing the same melody (to compare).
inline void renderReference(const std::string& wavPath) {
    std::vector<float> reel;
    for (int i = 0; i < 16; ++i) { auto n = guitarNote(1.0, melodyHz(i)); reel.insert(reel.end(), n.begin(), n.end()); }
    writeWav(wavPath, reel);
}

} // namespace hotstuff_reel
