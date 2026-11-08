// hotstuff_dbg_aaa: a held vowel on a steady test tone, many settings side by
// side. Writes one WAV per variant and prints what each does to the vowel.
//   hotstuff_dbg_aaa <outdir> [f0=440]
#include "hotstuff/Engine.h"
#include "hotstuff/Script.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>
using namespace hotstuff;
static const double FS = 48000, PI2 = 6.283185307179586;

static void wav(const std::string& p, const std::vector<float>& x) {
    std::ofstream f(p, std::ios::binary); int32_t n = (int32_t)x.size() * 2;
    auto w32 = [&](int32_t a) { f.write((char*)&a, 4); }; auto w16 = [&](int16_t a) { f.write((char*)&a, 2); };
    f.write("RIFF", 4); w32(36 + n); f.write("WAVEfmt ", 8); w32(16); w16(1); w16(1); w32(48000); w32(96000); w16(2); w16(16); f.write("data", 4); w32(n);
    for (float s : x) w16((int16_t)(std::clamp(s, -1.f, 1.f) * 32767));
}
// polyBLEP saw / square / sine, as TestTone makes them
static std::vector<float> tone(double f0, double sec, int wave) {
    std::vector<float> o((size_t)(sec * FS)); double ph = 0, dt = f0 / FS;
    auto blep = [&](double t) { if (t < dt) { t /= dt; return t + t - t * t - 1; } if (t > 1 - dt) { t = (t - 1) / dt; return t * t + t + t + 1; } return 0.0; };
    for (auto& s : o) {
        ph += dt; if (ph >= 1) ph -= 1;
        double v;
        if (wave == 2) v = std::sin(PI2 * ph);
        else if (wave == 0) v = 2 * ph - 1 - blep(ph);
        else v = (ph < 0.5 ? 1 : -1) + blep(ph) - blep(std::fmod(ph + 0.5, 1.0));
        s = (float)(0.5 * v);
    }
    return o;
}
static double power(const std::vector<float>& y, double f) {
    const int N = 9600; size_t a = (size_t)(1.0 * FS); double re = 0, im = 0, w = PI2 * f / FS;
    for (int i = 0; i < N; ++i) { double h = 0.5 - 0.5 * std::cos(PI2 * i / N); re += h * y[a + i] * std::cos(w * i); im -= h * y[a + i] * std::sin(w * i); }
    return re * re + im * im + 1e-12;
}
struct V { std::string name, script; int wave; std::function<void(Settings&)> set; };

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "."; const double f0 = argc > 2 ? std::atof(argv[2]) : 440.0;
    const std::string aa = "phonemes AA:1", ah = "phonemes AH:1", ma = "phonemes M:1 AA:3";
    auto B = [](Settings& s) { s.mode = Mode::B_FullTract; s.wet = 1; };
    std::vector<V> vs = {
        {"01_old_render_defaults", aa, 0, [&](Settings& s) { B(s); s.wet = .7f; s.character = .7f; s.folds = 0; }},
        {"02_no_dry_no_folds", aa, 0, [&](Settings& s) { B(s); s.folds = 0; }},
        {"03_folds_tilt_flutter", aa, 0, [&](Settings& s) { B(s); s.jitterPct = 0; s.shimmerDb = 0; }},
        {"04_folds_jitter_shimmer", aa, 0, [&](Settings& s) { B(s); }},
        {"05_folds_full", aa, 0, [&](Settings& s) { B(s); s.folds = 1; }},
        {"06_folds_full_char1", aa, 0, [&](Settings& s) { B(s); s.folds = 1; s.character = 1; }},
        {"07_more_perturbation", aa, 0, [&](Settings& s) { B(s); s.folds = 1; s.jitterPct = 1; s.shimmerDb = .6f; }},
        {"08_vibrato_30c", aa, 0, [&](Settings& s) { B(s); s.folds = 1; s.vibratoCents = 30; }},
        {"09_vowel_AH", ah, 0, [&](Settings& s) { B(s); s.folds = 1; }},
        {"10_mmm_into_aaa", ma, 0, [&](Settings& s) { B(s); s.folds = 1; }},
        {"11_square_source", aa, 1, [&](Settings& s) { B(s); s.folds = 1; }},
        {"12_sine_source", aa, 2, [&](Settings& s) { B(s); s.folds = 1; }},
        {"13_talkbox_saw", aa, 0, [&](Settings& s) { s.mode = Mode::A_Mouth; s.wet = 1; }},
        {"14_talkbox_AH", ah, 0, [&](Settings& s) { s.mode = Mode::A_Mouth; s.wet = 1; }},
    };
    std::printf("%-26s %6s | harmonics dB rel. strongest: 1x .. 8x\n", "variant", "rms");
    for (auto& v : vs) {
        Engine e; Settings s = e.settings(); s.autoNext = false; v.set(s); e.setSettings(s); e.prepare(FS);
        auto lib = std::make_shared<EventLibrary>(parseLibrary("event a\n duration 4000\n clock free\n " + v.script + "\n"));
        e.setLibrary(lib); e.selectEvent(0);
        auto in = tone(f0, 4.0, v.wave); std::vector<float> out(in.size());
        for (size_t i = 0; i < in.size(); i += 256) { if (i == 256 * 8) e.pedal(); e.process(in.data() + i, out.data() + i, std::min<size_t>(256, in.size() - i)); }
        wav(dir + "/" + v.name + ".wav", out);
        double h[8], mx = -1e9, rms = 0;
        for (int k = 0; k < 8; ++k) { h[k] = 10 * std::log10(power(out, f0 * (k + 1))); mx = std::max(mx, h[k]); }
        for (size_t i = (size_t)FS; i < out.size(); ++i) rms += out[i] * out[i];
        rms = std::sqrt(rms / (out.size() - FS));
        std::printf("%-26s %6.3f |", v.name.c_str(), rms); for (double d : h) std::printf(" %4.0f", d - mx);
        std::printf("\n");
    }
}
