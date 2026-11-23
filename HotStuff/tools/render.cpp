// hotstuff_render -- hear an event without LEPP or a guitar.
//
//   hotstuff_render <events.hot> <event|all> <out.wav> [options]
//     --in guitar.wav     use your own DI recording as the guitar (any rate, 16-bit or float)
//     --mode A|B          A = mouth only (cable at the back of the mouth), B = full tract (default)
//     --f0 110            pitch of the built-in test guitar (Hz)
//     --len 14.5          vocal tract length (cm): 14.5 female, 17 male, 11.5 child
//     --dry               also write <out>_dry.wav
//     --repluck           with --in: restart the note at every line (you pick it again)
//     --drive 4           amp-style overdrive on the input (distorted lead)
//     --char 0.7         0 = guitar tone with vowels .. 1 = human voice tilt
//
// With no --in, the "guitar" is a sustained, lightly overdriven sawtooth
// with 5 Hz vibrato (a held note). The pedal is pressed at the start of each
// event; with "all", events play one after another with a short gap.
#include "hotstuff/Engine.h"
#include "hotstuff/Script.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace hotstuff;

static bool readWav(const std::string& path, std::vector<float>& mono, int& rate) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    char riff[12]; f.read(riff, 12);
    if (std::strncmp(riff, "RIFF", 4) || std::strncmp(riff + 8, "WAVE", 4)) return false;
    int fmt = 0, ch = 0, bits = 0;
    while (f) {
        char id[4]; uint32_t sz = 0;
        f.read(id, 4); f.read((char*)&sz, 4);
        if (!f) break;
        if (!std::strncmp(id, "fmt ", 4)) {
            std::vector<char> b(sz); f.read(b.data(), sz);
            fmt = *(uint16_t*)&b[0]; ch = *(uint16_t*)&b[2]; rate = *(uint32_t*)&b[4]; bits = *(uint16_t*)&b[14];
            if (fmt == 0xFFFE && sz >= 26) fmt = *(uint16_t*)&b[24];
        } else if (!std::strncmp(id, "data", 4)) {
            std::vector<char> b(sz); f.read(b.data(), sz);
            size_t frames = sz / (bits / 8) / ch;
            mono.resize(frames);
            for (size_t i = 0; i < frames; ++i) {
                double acc = 0;
                for (int c = 0; c < ch; ++c) {
                    size_t k = i * ch + c;
                    if (fmt == 3 && bits == 32) acc += ((float*)b.data())[k];
                    else if (bits == 16) acc += ((int16_t*)b.data())[k] / 32768.0;
                    else if (bits == 24) { const uint8_t* p = (uint8_t*)b.data() + 3 * k; int32_t v = (p[0] << 8 | p[1] << 16 | p[2] << 24) >> 8; acc += v / 8388608.0; }
                    else if (bits == 32) acc += ((int32_t*)b.data())[k] / 2147483648.0;
                }
                mono[i] = (float)(acc / ch);
            }
            return true;
        } else f.seekg(sz + (sz & 1), std::ios::cur);
    }
    return false;
}

static void writeWav(const std::string& path, const std::vector<float>& x, int rate) {
    std::ofstream f(path, std::ios::binary);
    uint32_t data = (uint32_t)x.size() * 2, riff = 36 + data, fmtSz = 16, br = rate * 2;
    uint16_t pcm = 1, ch = 1, align = 2, bits = 16;
    f.write("RIFF", 4); f.write((char*)&riff, 4); f.write("WAVEfmt ", 8); f.write((char*)&fmtSz, 4);
    f.write((char*)&pcm, 2); f.write((char*)&ch, 2); f.write((char*)&rate, 4); f.write((char*)&br, 4);
    f.write((char*)&align, 2); f.write((char*)&bits, 2); f.write("data", 4); f.write((char*)&data, 4);
    for (float v : x) { int16_t s = (int16_t)std::lround(std::fmax(-1.0, std::fmin(1.0, v)) * 32767); f.write((char*)&s, 2); }
}

static std::vector<float> testGuitar(double seconds, double f0, int rate) {
    std::vector<float> x((size_t)(seconds * rate));
    double ph = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        double t = (double)i / rate;
        double f = f0 * (1 + 0.006 * std::sin(2 * M_PI * 5 * t));
        ph += f / rate; ph -= std::floor(ph);
        // band-limited-ish saw via PolyBLEP
        double dt = f / rate, s = 2 * ph - 1;
        if (ph < dt) { double u = ph / dt; s -= u + u - u * u - 1; }
        else if (ph > 1 - dt) { double u = (ph - 1) / dt; s -= u * u + u + u + 1; }
        x[i] = (float)(0.35 * std::tanh(1.6 * s));
    }
    return x;
}

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: hotstuff_render <events.hot> <event|all> <out.wav> [--in guitar.wav] [--mode A|B] [--f0 Hz] [--len cm] [--dry]\n");
        return 2;
    }
    std::string evPath = argv[1], which = argv[2], out = argv[3]; std::vector<std::string> inPaths;
    Mode mode = Mode::B_FullTract; double f0 = 110; float len = 14.5f; bool dry = false; float character = 0.85f; float wetAmt = 1.0f; bool repluck = false; float drive = 0.f; float folds = 0.3f; float foldQ = -1, foldLow = -1, foldChink = -1; float wordInert = -1, wordZ = -1, wordPs = -1, wordBreath = -1; float wordSustain = -1; std::string dumpPoses; float wordAir = -1, wordLevel = -1; float micCm = -1; float foldRest = -1, foldSwing = -1, foldSoft = -1; bool naturalT = true; std::string voicePath; bool glottisOn = false; float whistle = 0.f; float pharynx = -1.f, mouthW = 1.f; float sing = 0.f; float topHz = 7000.f; float gainDb = 0.f; float wander = -1.f; 
    for (int i = 4; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--in" && i + 1 < argc) inPaths.push_back(argv[++i]);   // repeat --in to play a chord
        else if (a == "--mode" && i + 1 < argc) mode = argv[++i][0] == 'A' ? Mode::A_Mouth : Mode::B_FullTract;
        else if (a == "--f0" && i + 1 < argc) f0 = std::atof(argv[++i]);
        else if (a == "--len" && i + 1 < argc) len = (float)std::atof(argv[++i]);
        else if (a == "--dry") dry = true;
        else if (a == "--repluck") repluck = true;
        else if (a == "--speak" && i + 1 < argc) wetAmt = (float)std::atof(argv[++i]);
        else if (a == "--drive" && i + 1 < argc) drive = (float)std::atof(argv[++i]);
        else if (a == "--char" && i + 1 < argc) character = (float)std::atof(argv[++i]);
        else if (a == "--top" && i + 1 < argc) topHz = (float)std::atof(argv[++i]);
        else if (a == "--gain" && i + 1 < argc) gainDb = (float)std::atof(argv[++i]);
        else if (a == "--sing" && i + 1 < argc) sing = (float)std::atof(argv[++i]);
        else if (a == "--pharynx" && i + 1 < argc) pharynx = (float)std::atof(argv[++i]);
        else if (a == "--mouthw" && i + 1 < argc) mouthW = (float)std::atof(argv[++i]);
        else if (a == "--voice" && i + 1 < argc) voicePath = argv[++i];
        else if (a == "--whistle" && i + 1 < argc) whistle = (float)std::atof(argv[++i]);
        else if (a == "--glottis") glottisOn = true;
        else if (a == "--no-natural-timing") naturalT = false;
        else if (a == "--fold-rest" && i + 1 < argc) foldRest = (float)std::atof(argv[++i]);
        else if (a == "--fold-swing" && i + 1 < argc) foldSwing = (float)std::atof(argv[++i]);
        else if (a == "--fold-soft" && i + 1 < argc) foldSoft = (float)std::atof(argv[++i]);
        else if (a == "--fold-chink" && i + 1 < argc) foldChink = (float)std::atof(argv[++i]);
        else if (a == "--fold-q" && i + 1 < argc) foldQ = (float)std::atof(argv[++i]);
        else if (a == "--fold-low" && i + 1 < argc) foldLow = (float)std::atof(argv[++i]);
        else if (a == "--mic" && i + 1 < argc) micCm = (float)std::atof(argv[++i]);
        else if (a == "--word-air" && i + 1 < argc) wordAir = (float)std::atof(argv[++i]);
        else if (a == "--word-level" && i + 1 < argc) wordLevel = (float)std::atof(argv[++i]);
        else if (a == "--dump-poses" && i + 1 < argc) dumpPoses = argv[++i];
        else if (a == "--word-sustain" && i + 1 < argc) wordSustain = (float)std::atof(argv[++i]);
        else if (a == "--word-inert" && i + 1 < argc) wordInert = (float)std::atof(argv[++i]);
        else if (a == "--word-z" && i + 1 < argc) wordZ = (float)std::atof(argv[++i]);
        else if (a == "--word-ps" && i + 1 < argc) wordPs = (float)std::atof(argv[++i]);
        else if (a == "--word-breath" && i + 1 < argc) wordBreath = (float)std::atof(argv[++i]);
        else if (a == "--folds" && i + 1 < argc) folds = (float)std::atof(argv[++i]);
    }
    EventLibrary lib = loadLibrary(evPath);
    for (auto& e : lib.errors) std::fprintf(stderr, "%s\n", e.c_str());
    if (lib.events.empty()) return 1;
    std::vector<int> order;
    if (which == "all") for (int i = 0; i < (int)lib.events.size(); ++i) order.push_back(i);
    else { int k = lib.find(which); if (k < 0) { std::fprintf(stderr, "no event '%s'\n", which.c_str()); return 1; } order.push_back(k); }

    int rate = 48000;
    std::vector<float> guitar;
    for (auto& ip : inPaths) {                      // several --in = a chord
        std::vector<float> g; int r = rate;
        if (!readWav(ip, g, r)) { std::fprintf(stderr, "cannot read %s\n", ip.c_str()); return 1; }
        rate = r;
        if (g.size() > guitar.size()) guitar.resize(g.size(), 0.f);
        for (size_t i = 0; i < g.size(); ++i) guitar[i] += g[i] / std::sqrt((float)inPaths.size());
    }

    Engine eng;
    Settings s; s.mode = mode; s.body.lengthCm = len; s.autoNext = false; s.character = character; s.wet = wetAmt; s.folds = folds; if (wordInert >= 0) s.wordInertance = wordInert; if (wordZ >= 0) s.wordLoadZ = wordZ; if (wordPs >= 0) s.wordPs = wordPs; if (wordBreath >= 0) s.wordBreath = wordBreath; if (wordSustain >= 0) s.wordSustain = wordSustain; if (wordAir >= 0) s.wordAir = wordAir; if (wordLevel >= 0) s.wordLevel = wordLevel; if (micCm >= 0) s.micCm = micCm;  s.naturalTiming = naturalT; if (pharynx > 0.f) s.body.pharynxFraction = pharynx; s.body.mouthWidth = mouthW; s.sing = sing; s.topHz = topHz; s.outputGainDb = gainDb;
    if (!voicePath.empty()) {
        std::string err; auto v = loadVoiceProfile(voicePath, &err);
        if (!v) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
        useVoice(s, v);
    }
    if (glottisOn) s.glottis = true; s.whistle = whistle;
    if (foldRest >= 0) s.foldRest = foldRest; if (foldSwing >= 0) s.foldSwing = foldSwing; if (foldSoft >= 0) s.foldSoft = foldSoft; if (foldChink >= 0) s.foldChink = foldChink; if (foldQ > 0) s.foldQ = foldQ; if (foldLow >= 0) s.foldLowHz = foldLow;
    eng.setSettings(s);
    eng.prepare(rate);
    auto shared = std::make_shared<EventLibrary>(lib);
    eng.setLibrary(shared);

    std::vector<float> outAll, dryAll;
    FILE* poseLog = dumpPoses.empty() ? nullptr : std::fopen(dumpPoses.c_str(), "w");   // tools/pose_clusters.py
    size_t pos = 0;
    for (int k : order) {
        const Event& e = lib.events[k];
        double secs = e.durationMs / 1000.0 + 0.45;
        std::vector<float> in;
        if (!guitar.empty()) {
            size_t n = (size_t)(secs * rate);
            if (repluck) pos = 0;
            for (size_t i = 0; i < n; ++i) in.push_back(i + pos < guitar.size() ? guitar[pos + i] : 0.f);
            pos += n;
        } else {
            in = testGuitar(e.durationMs / 1000.0 + 0.05, f0, rate);
            in.resize((size_t)(secs * rate), 0.f);              // stop playing -> silence ends the line
        }
        if (drive > 0) {   // overdrive: makes the harmonics a talk box needs
            float pk = 1e-6f; for (float v : in) pk = std::max(pk, std::fabs(v));
            for (auto& v : in) v = 0.4f * std::tanh(drive * v / pk) / std::tanh(drive);
        }
        eng.selectEvent(k);
        std::vector<float> o(in.size());
        for (size_t i = 0; i < in.size(); i += 128) {
            if (i == 0) eng.pedal();
            eng.process(in.data() + i, o.data() + i, std::min<size_t>(128, in.size() - i));
            if (poseLog) { const Pose pz = eng.view().pose; for (int a = 0; a < ART_COUNT; ++a) std::fprintf(poseLog, "%.4f ", pz[a]); std::fprintf(poseLog, "\n"); }
        }
        outAll.insert(outAll.end(), o.begin(), o.end());
        dryAll.insert(dryAll.end(), in.begin(), in.end());
        std::printf("%-18s %5.0f ms  %s\n", e.name.c_str(), e.durationMs, e.sourceText.c_str());
    }
    if (poseLog) std::fclose(poseLog);
    writeWav(out, outAll, rate);
    if (dry) { std::string d = out.substr(0, out.size() - 4) + "_dry.wav"; writeWav(d, dryAll, rate); }
    std::printf("wrote %s (%.1f s, mode %c)\n", out.c_str(), outAll.size() / (double)rate, mode == Mode::A_Mouth ? 'A' : 'B');
}
