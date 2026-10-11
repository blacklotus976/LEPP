// debug_detect.cpp -- prints what the detector sees frame by frame.
#include "Theory.h"
#include "PolyPitch.h"
#include "Synth.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace wr;

int main(int argc, char** argv) {
    const double fs = 48000.0;
    const char* what = argc > 1 ? argv[1] : "chord";
    uint32_t rng = 12345;
    std::vector<float> sig((size_t)(fs * 1.4), 0.f);
    if (!std::strcmp(what, "chord")) {                       // D major open: D3 A3 D4 F#4
        const int notes[] = {50, 57, 62, 66};
        double t = 0.1;
        for (int n : notes) { wrtest::addPluck(sig, fs, { n, t, 0.2 }, rng); t += 0.014; }
    } else if (!std::strcmp(what, "cmaj")) {                 // C major open: C3 E3 G3 C4 E4
        const int notes[] = {48, 52, 55, 60, 64};
        double t = 0.1;
        for (int n : notes) { wrtest::addPluck(sig, fs, { n, t, 0.2 }, rng); t += 0.014; }
    } else if (!std::strncmp(what, "ch:", 3)) {              // ch:<root>:<chordIndex>  (guitar voicing)
        int root = std::atoi(what + 3); const char* c2 = std::strchr(what + 3, ':');
        int ci = c2 ? std::atoi(c2 + 1) : 0;
        auto pos = fingerChord(root, chords()[(size_t)ci].intervals);
        double t = 0.1;
        for (auto& p : pos) {
            int m = kOpenString[p.string] + p.fret;
            std::printf("voicing: s%d f%d = %s%d\n", p.string, p.fret, pcName(m % 12, false).c_str(), m / 12 - 1);
            wrtest::addPluck(sig, fs, { m, t, 0.2 }, rng); t += 0.014;
        }
    } else {                                                 // scale: C3 D3 E3
        const int notes[] = {48, 50, 52};
        double t = 0.2;
        for (int n : notes) { wrtest::addPluck(sig, fs, { n, t, 0.25 }, rng); t += 0.42; }
    }
    for (auto& v : sig) v += (float)((wrtest::rngUnit(rng) * 2 - 1) * 0.002);

    PolyConfig cfg; PolyPitch pp(cfg); NoteTracker tr;
    std::vector<PolyNote> det; std::vector<NoteEvent> evs; std::vector<int> act;
    const size_t hop = (size_t)(0.012 * fs);
    int frameNo = 0;
    for (size_t end = (size_t)cfg.frame; end <= sig.size(); end += hop, ++frameNo) {
        tr.activeMidis(act); pp.setPreferred(act);
        pp.analyze(sig.data() + (end - (size_t)cfg.frame), det);
        evs.clear(); tr.update(det, pp.lastRms() < pp.gate(), evs);
        std::printf("t=%.3f rms=%.4f |", (double)end / fs, pp.lastRms());
        for (auto& d : det) std::printf(" %s%d(%.2f a=%.3f)", pcName(d.midi % 12, false).c_str(), d.midi / 12 - 1, d.strength, d.amp);
        for (auto& e : evs) std::printf("  [%s %s%d]", e.on ? "ON" : "off", pcName(e.midi % 12, false).c_str(), e.midi / 12 - 1);
        std::printf("\n");
    }
    return 0;
}
