// tuner_nsynth.cpp -- the Lepp-Amp tuner against real recorded guitar notes with known pitch:
// Google Magenta's NSynth test set (CC BY 4.0), its guitar_* files. Each name carries the
// MIDI pitch it was played at ("guitar_acoustic_010-052-127" = MIDI 52).
// usage: tuner_nsynth <folder of .wav> [lowest MIDI] [highest MIDI]
// The 16 kHz files are brought up to 48 kHz (windowed sinc) and fed in 256-sample blocks,
// exactly as the amp feeds its tuner.
#include "SoundEffects/GuitarAmp/AmpPedals.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

static std::vector<float> readWav16(const std::string& path, int& rate) {
    std::ifstream f(path, std::ios::binary);
    std::vector<char> d((std::istreambuf_iterator<char>(f)), {});
    std::vector<float> out;
    if (d.size() < 44 || std::memcmp(d.data(), "RIFF", 4)) return out;
    size_t p = 12; int bits = 16, ch = 1; rate = 16000;
    while (p + 8 <= d.size()) {
        uint32_t sz; std::memcpy(&sz, &d[p + 4], 4);
        if (!std::memcmp(&d[p], "fmt ", 4)) { uint16_t c, b; uint32_t r; std::memcpy(&c, &d[p + 10], 2); std::memcpy(&r, &d[p + 12], 4); std::memcpy(&b, &d[p + 22], 2); ch = c; rate = (int)r; bits = b; }
        if (!std::memcmp(&d[p], "data", 4)) {
            const size_t n = std::min<size_t>(sz, d.size() - p - 8) / (bits / 8) / ch;
            out.resize(n);
            for (size_t i = 0; i < n; ++i) { int16_t s; std::memcpy(&s, &d[p + 8 + i * 2 * ch], 2); out[i] = s / 32768.0f; }
            break;
        }
        p += 8 + sz + (sz & 1);
    }
    return out;
}

static std::vector<float> upsample(const std::vector<float>& x, int k) {   // windowed-sinc, 32 taps a side
    std::vector<float> y(x.size() * k);
    const int H = 32;
    for (size_t n = 0; n < y.size(); ++n) {
        const double t = (double)n / k; const long c = (long)std::floor(t); double s = 0;
        for (long i = c - H + 1; i <= c + H; ++i) {
            if (i < 0 || i >= (long)x.size()) continue;
            const double u = t - i, sinc = u == 0 ? 1.0 : std::sin(M_PI * u) / (M_PI * u);
            const double w = 0.5 + 0.5 * std::cos(M_PI * u / H);
            s += x[(size_t)i] * sinc * w;
        }
        y[n] = (float)s;
    }
    return y;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: tuner_nsynth <folder> [loMidi] [hiMidi]\n"); return 2; }
    const int lo = argc > 2 ? std::atoi(argv[2]) : 0, hi = argc > 3 ? std::atoi(argv[3]) : 127;
    struct Stat { int n = 0, right = 0, octave = 0, wrong = 0, none = 0, tailLost = 0; double absCentsSum = 0, jitSum = 0, attackBad = 0; std::vector<double> cents; };
    std::map<std::string, Stat> by;
    std::vector<std::string> fails;
    for (const auto& e : std::filesystem::directory_iterator(argv[1])) {
        const std::string name = e.path().stem().string();
        const size_t d1 = name.rfind('-', name.rfind('-') - 1);
        if (d1 == std::string::npos) continue;
        const int midi = std::atoi(name.c_str() + d1 + 1);
        if (midi < lo || midi > hi) continue;
        const std::string kind = name.substr(0, name.find('_', 7));   // guitar_acoustic / guitar_electronic
        int rate = 16000; auto x = readWav16(e.path().string(), rate);
        if (x.empty()) continue;
        const int k = 48000 / rate; const int sr = rate * k;
        auto y = upsample(x, k);
        pedals::Tuner t; t.init(sr); t.on = 1; t.out = 0;
        std::vector<float> buf(512);
        const double f0 = 440.0 * std::pow(2.0, (midi - 69) / 12.0);
        std::vector<double> held; int attackWrong = 0; bool sawEnd = false, lastHave = false;
        for (size_t at = 0; at < y.size(); at += 256) {
            const size_t m = std::min<size_t>(256, y.size() - at);
            for (size_t i = 0; i < m; ++i) buf[2 * i] = buf[2 * i + 1] = y[at + i];
            t.process(buf.data(), m);
            const double tm = (double)at / sr; const float hz = t.hz.load();
            const double c = hz > 20 ? 1200.0 * std::log2(hz / f0) : 1e9;
            if (tm < 0.25 && c < 1e8 && std::fabs(c) > 50) ++attackWrong;   // a wrong note flashed during the pick
            if (tm > 0.25 && tm < 2.5 && c < 1e8) held.push_back(c);
            if (tm > 2.5 && tm < 2.9) { sawEnd = true; lastHave = c < 1e8; }   // NSynth notes are held 3 s
        }
        Stat& s = by[kind]; Stat& all = by["ALL"];
        for (Stat* p : { &s, &all }) {
            p->n++;
            if (attackWrong) p->attackBad++;
            if (sawEnd && !lastHave) p->tailLost++;
            if (held.empty()) { p->none++; continue; }
            std::vector<double> h = held; std::nth_element(h.begin(), h.begin() + h.size() / 2, h.end());
            const double med = h[h.size() / 2];
            const double octs = std::round(med / 1200.0);
            if (std::fabs(med) <= 50) { p->right++; p->absCentsSum += std::fabs(med); p->cents.push_back(med);
                double mu = 0; for (double v : held) mu += v; mu /= held.size(); double var = 0; for (double v : held) var += (v - mu) * (v - mu); p->jitSum += std::sqrt(var / held.size()); }
            else if (octs != 0 && std::fabs(med - octs * 1200.0) <= 50) p->octave++;
            else p->wrong++;
        }
        if (!held.empty()) {
            std::vector<double> h = held; std::nth_element(h.begin(), h.begin() + h.size() / 2, h.end());
            if (std::fabs(h[h.size() / 2]) > 50 && fails.size() < 25) { char b[160]; sprintf_s(b, "  %s  read %+.0f cents", name.c_str(), h[h.size() / 2]); fails.push_back(b); }
        }
    }
    for (auto& [kind, s] : by) {
        if (!s.n) continue;
        std::sort(s.cents.begin(), s.cents.end());
        const double med = s.cents.empty() ? 0 : s.cents[s.cents.size() / 2];
        std::printf("%-18s notes %4d | right note %5.1f%% | octave off %4.1f%% | other wrong %4.1f%% | no reading %4.1f%% | "
                    "wrong flash on the pick %4.1f%% | tail lost %4.1f%% | |cents| avg %.1f (median %+.1f) | held jitter %.2f c\n",
                    kind.c_str(), s.n, 100.0 * s.right / s.n, 100.0 * s.octave / s.n, 100.0 * s.wrong / s.n, 100.0 * s.none / s.n,
                    100.0 * s.attackBad / s.n, 100.0 * s.tailLost / s.n, s.right ? s.absCentsSum / s.right : 0, med, s.right ? s.jitSum / s.right : 0);
    }
    if (!fails.empty()) { std::printf("some misses:\n"); for (auto& f : fails) std::printf("%s\n", f.c_str()); }
    return 0;
}
