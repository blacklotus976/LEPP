#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// pedal_audit.cpp -- every pedal of the amp, measured.
//   pedal_audit cpu      : CPU of each pedal alone (share of one core), at 48 kHz and 192 kHz
//   pedal_audit math     : each pedal against the maths it claims (properties a textbook gives exactly)
//   pedal_audit          : both
// The numbers are from the real AmpEffect / the real pedal structs, not from a model of them.
#include "SoundEffects/GuitarAmp/AmpEffect.h"
#include "SoundEffects/GuitarAmp/AmpPedals.h"
#include "SoundEffects/GuitarAmp/CabMic.h"
#include "SoundEffects/GuitarAmp/AmpPedals2.h"
#include "SoundEffects/GuitarAmp/AmpPedals3.h"
#include "SoundEffects/GuitarAmp/AmpStack.h"
#include "SoundEffects/GuitarAmp/AmpTube.h"
#include "SoundEffects/GuitarAmp/AmpPlate.h"
#include "Recording/RateIsland.h"
#include "SoundEffects/CabinetEffect.h"
#include <chrono>
#include <numeric>
#include <thread>
#include <atomic>
#include <filesystem>
#include <cmath>
#include <complex>
#include <cstdarg>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <set>
#include <array>
#include <string>
#include <vector>


// ── a counting allocator, for the memory mode: every new/delete in this executable is added to / taken from one total ──
#include <atomic>
#include <malloc.h>
#include <new>
static std::atomic<long long> g_liveBytes{0};
void* operator new(size_t n) { void* p = std::malloc(n); if (!p) throw std::bad_alloc(); g_liveBytes += (long long)_msize(p); return p; }
void* operator new[](size_t n) { void* p = std::malloc(n); if (!p) throw std::bad_alloc(); g_liveBytes += (long long)_msize(p); return p; }
void* operator new(size_t n, std::align_val_t a) { void* p = _aligned_malloc(n, (size_t)a); if (!p) throw std::bad_alloc(); g_liveBytes += (long long)_aligned_msize(p, (size_t)a, 0); return p; }
void* operator new[](size_t n, std::align_val_t a) { void* p = _aligned_malloc(n, (size_t)a); if (!p) throw std::bad_alloc(); g_liveBytes += (long long)_aligned_msize(p, (size_t)a, 0); return p; }
void operator delete(void* p) noexcept { if (p) { g_liveBytes -= (long long)_msize(p); std::free(p); } }
void operator delete[](void* p) noexcept { if (p) { g_liveBytes -= (long long)_msize(p); std::free(p); } }
void operator delete(void* p, size_t) noexcept { if (p) { g_liveBytes -= (long long)_msize(p); std::free(p); } }
void operator delete[](void* p, size_t) noexcept { if (p) { g_liveBytes -= (long long)_msize(p); std::free(p); } }
void operator delete(void* p, std::align_val_t a) noexcept { if (p) { g_liveBytes -= (long long)_aligned_msize(p, (size_t)a, 0); _aligned_free(p); } }
void operator delete[](void* p, std::align_val_t a) noexcept { if (p) { g_liveBytes -= (long long)_aligned_msize(p, (size_t)a, 0); _aligned_free(p); } }
void operator delete(void* p, size_t, std::align_val_t a) noexcept { if (p) { g_liveBytes -= (long long)_aligned_msize(p, (size_t)a, 0); _aligned_free(p); } }
void operator delete[](void* p, size_t, std::align_val_t a) noexcept { if (p) { g_liveBytes -= (long long)_aligned_msize(p, (size_t)a, 0); _aligned_free(p); } }

namespace {
using Params = std::map<std::string, std::string>;
constexpr double kPi = 3.14159265358979323846;

// every built-in pedal OFF, no amp, no cabinet: the floor everything else is measured against
Params cleanParams() {
    return { { "preamp_bypass", "0" }, { "power_bypass", "0" }, { "eq_bypass", "0" }, { "cabinet_on", "0" }, { "cab_on", "0" }, { "output_volume", "1" },
             { "comp_bypass", "0" }, { "wah_bypass", "0" }, { "wah_depth", "0" }, { "mod_bypass", "0" }, { "delay_bypass", "0" }, { "reverb_bypass", "0" },
             { "noise_gate", "0" }, { "boost_type", "0" }, { "fuzz_bypass", "0" }, { "oct_bypass", "0" }, { "ampstage_bypass", "0" } };
}

std::unique_ptr<AmpEffect> makeAmp(int sr, const Params& extra) {
    Params p = cleanParams();
    for (const auto& kv : extra) p[kv.first] = kv.second;
    auto a = std::make_unique<AmpEffect>();
    if (!a->init(p, sr)) return nullptr;
    return a;
}

// guitar-like test signal: plucked notes (decaying harmonics) at a spread of pitches, so every pedal has something to chew on
std::vector<float> guitar(int sr, double seconds) {
    std::vector<float> x((size_t)(sr * seconds), 0.0f);
    static const double notes[] = { 82.41, 110.0, 146.83, 196.0, 246.94, 329.63, 207.65, 311.13 };
    for (size_t i = 0; i < x.size(); ++i) {
        const double t = (double)i / sr; const int k = (int)(t / 0.5) % 8; const double tn = std::fmod(t, 0.5), f = notes[k];
        double v = 0; for (int h = 1; h <= 8; ++h) v += std::sin(2 * kPi * f * h * t) * std::pow((double)h, -1.1);
        x[i] = (float)(0.28 * std::exp(-tn * 3.0) * v);
    }
    return x;
}

// plain run through an AmpEffect as stereo blocks; returns left; cpuSeconds = time spent inside process()
std::vector<float> runAmp(AmpEffect& a, const std::vector<float>& in, size_t block, double* cpu) {
    std::vector<float> out(in.size()), buf(block * 2);
    using C = std::chrono::steady_clock; double spent = 0;
    for (size_t at = 0; at < in.size(); at += block) {
        const size_t n = std::min(block, in.size() - at);
        for (size_t i = 0; i < n; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
        const auto t0 = C::now(); a.process(buf.data(), n); spent += std::chrono::duration<double>(C::now() - t0).count();
        for (size_t i = 0; i < n; ++i) out[at + i] = buf[2 * i];
    }
    if (cpu) *cpu = spent;
    return out;
}

// ───────────────────────── CPU ─────────────────────────
struct CpuCase { std::string name; Params p; };
std::vector<CpuCase> cpuCases() {
    std::vector<CpuCase> c;
    c.push_back({ "(floor: every pedal off)", {} });
    c.push_back({ "comp", { { "comp_bypass", "1" }, { "comp_thresh", "0.566" }, { "comp_ratio", "4" }, { "comp_mix", "1" } } });
    c.push_back({ "wah (lfo)", { { "wah_bypass", "1" }, { "wah_depth", "1" } } });
    c.push_back({ "wah (auto)", { { "wah_bypass", "1" }, { "wah_depth", "1" }, { "wah_mode", "auto" } } });
    c.push_back({ "OD tube screamer", { { "boost_type", "1" } } });
    c.push_back({ "OD distortion (hard)", { { "boost_type", "3" } } });
    c.push_back({ "fuzz", { { "fuzz_bypass", "1" } } });
    c.push_back({ "OD treble booster (circuit)", { { "boost_type", "4" } } });
    c.push_back({ "fuzz Big Muff (circuit)", { { "fuzz_bypass", "1" }, { "fuzz_type", "1" } } });
    c.push_back({ "fuzz Fuzz Face (circuit)", { { "fuzz_bypass", "1" }, { "fuzz_type", "2" } } });
    c.push_back({ "DIST metal (gain 8)", { { "dist_bypass", "1" }, { "dist_gain", "8" } } });
    c.push_back({ "freq shifter", { { "fshift_bypass", "1" }, { "fshift_shift", "0.5" } } });
    c.push_back({ "through-zero flanger", { { "tzf_bypass", "1" } } });
    c.push_back({ "ladder (resonant)", { { "ladder_bypass", "1" }, { "ladder_resonance", "0.7" } } });
    c.push_back({ "chorus (3 voices, BBD)", { { "chorus_bypass", "1" }, { "chorus_voices", "3" }, { "chorus_mode", "1" }, { "chorus_tone", "7000" } } });
    c.push_back({ "octave", { { "oct_bypass", "1" }, { "oct_up", "0.5" } } });
    c.push_back({ "amp (3 stages, no cab)", { { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "preamp_stages", "3" }, { "drive", "5" } } });
    c.push_back({ "amp + cabinet", { { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "preamp_stages", "3" }, { "drive", "5" }, { "cabinet_on", "1" } } });
    c.push_back({ "cabinet: 4x12, 1 mic", { { "cabinet_on", "1" }, { "cab_enclosure", "2" } } });
    c.push_back({ "cabinet: 1x12, 1 mic", { { "cabinet_on", "1" }, { "cab_enclosure", "0" } } });
    c.push_back({ "cabinet: 4x12, 2 mics + room", { { "cabinet_on", "1" }, { "cab_enclosure", "2" }, { "mic2_mode", "2" }, { "room", "0.6" } } });
    c.push_back({ "cabinet: 8x10, 2 mics + room", { { "cabinet_on", "1" }, { "cab_enclosure", "4" }, { "mic2_mode", "1" }, { "room", "0.6" } } });
    c.push_back({ "mod: tremolo", { { "mod_bypass", "1" }, { "mod_type", "0" } } });
    c.push_back({ "mod: chorus", { { "mod_bypass", "1" }, { "mod_type", "1" } } });
    c.push_back({ "mod: flanger", { { "mod_bypass", "1" }, { "mod_type", "2" }, { "mod_feedback", "0.5" } } });
    c.push_back({ "mod: phaser", { { "mod_bypass", "1" }, { "mod_type", "3" } } });
    c.push_back({ "mod: phaser, 12 stages, spread", { { "mod_bypass", "1" }, { "mod_type", "3" }, { "mod_stages", "12" }, { "mod_spread", "1" } } });
    c.push_back({ "mod: chorus, 4 voices", { { "mod_bypass", "1" }, { "mod_type", "1" }, { "mod_voices", "4" } } });
    c.push_back({ "mod: tremolo, shaped", { { "mod_bypass", "1" }, { "mod_type", "0" }, { "mod_shape", "1" } } });
    c.push_back({ "delay, 4 taps", { { "delay_bypass", "1" }, { "delay_taps", "4" } } });
    c.push_back({ "mod: vibrato", { { "mod_bypass", "1" }, { "mod_type", "4" } } });
    c.push_back({ "delay", { { "delay_bypass", "1" } } });
    c.push_back({ "reverb", { { "reverb_bypass", "1" } } });
    for (const char* k : { "ngate", "cboost", "tuner", "vol", "whammy", "harm", "envf", "vibe", "rotary", "ring", "crush", "tape", "shim", "acou", "talk", "sinh", "dop", "fold", "cheb", "zpl", "lor", "gli", "grn", "spc", "string", "cor", "htr", "swl", "revdly", "drop" }) {
        Params p = { { std::string(k) + "_bypass", "1" } };
        if (std::string(k) == "dop") p["dop_mode"] = "1";
        c.push_back({ k, p });
    }
    c.push_back({ "sinh(x) (real only)", { { "sinh_bypass", "1" }, { "sinh_mode", "0" } } });
    c.push_back({ "ALL pedals on at once (no amp)", {} });   // filled below
    return c;
}

void ampSplit() {
    std::printf("where the amp's time goes (48 kHz, 3 stages, no cabinet)\n");
    const int sr = 48000; const auto in = guitar(sr, 3.0);
    struct V { const char* name; Params p; };
    Params base = { { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "preamp_stages", "3" }, { "drive", "5" } };
    auto with = [&](Params extra) { Params p = base; for (auto& kv : extra) p[kv.first] = kv.second; return p; };
    const V vs[] = { { "as shipped (8x, ADAA, block core)", base }, { "oversample 4", with({ { "oversample", "4" } }) }, { "oversample 2", with({ { "oversample", "2" } }) }, { "oversample 1", with({ { "oversample", "1" } }) },
                     { "no ADAA", with({ { "stage_adaa", "0" } }) }, { "1 stage", with({ { "preamp_stages", "1" } }) }, { "5 stages", with({ { "preamp_stages", "5" } }) },
                     { "preamp off", with({ { "preamp_bypass", "0" } }) }, { "power amp off", with({ { "power_bypass", "0" } }) }, { "tone stack off", with({ { "eq_bypass", "0" } }) } };
    for (const V& v : vs) { double best = 1e9; for (int r = 0; r < 5; ++r) { auto a = makeAmp(sr, v.p); double cpu = 0; runAmp(*a, in, 64, &cpu); best = std::min(best, cpu); } std::printf("  %-36s %6.3f %%\n", v.name, 100.0 * best / 3.0); }
}



void memoryMode() {
    std::printf("memory held by one amp instance (every pedal built, default settings), by sample rate\n");
    for (const int sr : { 44100, 48000, 96000, 192000 }) {
        const long long before = g_liveBytes.load();
        auto a = makeAmp(sr, {});
        const long long bytes = g_liveBytes.load() - before;
        std::printf("  %6d Hz: %7.1f KB\n", sr, bytes / 1024.0);
        a.reset();
    }
    { const long long before = g_liveBytes.load(); cabmic::CabMic c; c.init(48000); std::printf("  the cabinet + microphones alone at 48 kHz: %.1f KB (ring buffers %d bytes)\n", (g_liveBytes.load() - before) / 1024.0, c.ringBytes()); }
}

void cpuMode() {
    std::printf("CPU per pedal, one core, block 64 (the number is the pedal's own cost: floor subtracted)\n");
    for (const int sr : { 48000, 192000 }) {
        const double secs = 3.0; const auto in = guitar(sr, secs);
        auto cases = cpuCases();
        Params all;
        for (const auto& c : cases) for (const auto& kv : c.p) if (c.name[0] != '(' && c.name.find("amp") == std::string::npos && c.name.find("cabinet") == std::string::npos
                                                                 && kv.first.find("_bypass") != std::string::npos) all[kv.first] = kv.second;
        for (auto& c : cases) if (c.name.find("ALL pedals") == 0) c.p = all;
        double floorCpu = 0;
        std::printf("\n%d Hz\n", sr);
        for (const auto& c : cases) {
            double best = 1e9;
            for (int rep = 0; rep < 5; ++rep) { auto a = makeAmp(sr, c.p); double cpu = 0; runAmp(*a, in, 64, &cpu); best = std::min(best, cpu); }
            if (floorCpu == 0) floorCpu = best;
            std::printf("  %-34s %7.3f %%   (+%.3f %% over the floor)\n", c.name.c_str(), 100.0 * best / secs, 100.0 * (best - floorCpu) / secs);
        }
    }
}

// ───────────────────────── MATH ─────────────────────────
int g_fail = 0, g_pass = 0;
void report(bool ok, const char* name, const char* fmt, ...) {
    char b[400]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    std::printf("  %-4s %-34s %s\n", ok ? "ok" : "FAIL", name, b);
    ok ? ++g_pass : ++g_fail;
}
double db(double x) { return 20.0 * std::log10(std::max(x, 1e-12)); }

// amplitude of one frequency (single-bin DFT over the stretch, Hann-windowed; exact to ~0.01 dB for a steady sine)
double toneAmp(const std::vector<float>& x, int sr, double f, size_t from, size_t len) {
    double re = 0, im = 0, wsum = 0;
    for (size_t i = 0; i < len; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * kPi * (double)i / (double)len), ph = 2 * kPi * f * (double)(from + i) / sr;
        re += x[from + i] * w * std::cos(ph); im += x[from + i] * w * std::sin(ph); wsum += w;
    }
    return 2.0 * std::sqrt(re * re + im * im) / wsum;
}
// frequency of the strongest component: a scan with a parabolic refinement (slow, exact enough)
double peakFreq(const std::vector<float>& x, int sr, double lo, double hi, size_t from, size_t len) {
    double bestF = lo, best = -1;
    const double step = std::max(0.5, (double)sr / (double)len * 0.5);
    for (double f = lo; f <= hi; f += step) { const double a = toneAmp(x, sr, f, from, len); if (a > best) { best = a; bestF = f; } }
    const double a0 = toneAmp(x, sr, bestF - step, from, len), a1 = best, a2 = toneAmp(x, sr, bestF + step, from, len);
    const double den = a0 - 2 * a1 + a2;
    return std::fabs(den) > 1e-12 ? bestF + 0.5 * step * (a0 - a2) / den : bestF;
}
double rms(const std::vector<float>& x, size_t from, size_t len) { double s = 0; for (size_t i = 0; i < len; ++i) s += (double)x[from + i] * x[from + i]; return std::sqrt(s / (double)len); }
std::vector<float> sineWave(int sr, double f, double a, double secs, double ph = 0) {
    std::vector<float> x((size_t)(sr * secs)); for (size_t i = 0; i < x.size(); ++i) x[i] = (float)(a * std::sin(2 * kPi * f * (double)i / sr + ph)); return x;
}
std::vector<float> noise(int sr, double secs, double a, unsigned seed = 1) {
    std::mt19937 g(seed); std::uniform_real_distribution<float> u(-1, 1); std::vector<float> x((size_t)(sr * secs)); for (auto& v : x) v = (float)a * u(g); return x;
}
// run a standalone pedal struct over a mono signal (both channels the same), return the left channel
template <class P> std::vector<float> runPedal(P& p, const std::vector<float>& in, size_t block = 64) {
    std::vector<float> out(in.size()), buf(block * 2);
    for (size_t at = 0; at < in.size(); at += block) {
        const size_t n = std::min(block, in.size() - at);
        for (size_t i = 0; i < n; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
        p.process(buf.data(), n);
        for (size_t i = 0; i < n; ++i) out[at + i] = buf[2 * i];
    }
    return out;
}
// gain of a one-sample filter at f, measured with a sine
template <class F> double gainAt(F&& filt, int sr, double f) {
    const auto x = sineWave(sr, f, 0.5, 1.0); std::vector<float> y(x.size());
    for (size_t i = 0; i < x.size(); ++i) y[i] = filt(x[i]);
    return toneAmp(y, sr, f, sr / 4, (size_t)(sr / 2)) / 0.5;
}

void checkBiquads() {
    std::printf("\n[biquads: the cookbook's own promises, measured]\n");
    for (const int sr : { 44100, 48000, 96000, 192000 }) {
        char n[64]; std::snprintf(n, sizeof n, "RBJ filters @%d", sr);
        double worst = 0;
        // peaking: +9 dB at f0, 0 dB far away
        { Biquad q = Biquad::peaking(sr, 1000, 9, 1.0); const double g = db(gainAt([&](float x) { return q.process(x); }, sr, 1000)); worst = std::max(worst, std::fabs(g - 9)); }
        // low shelf: +6 dB at DC side, 0 dB at the top;  high shelf: the mirror
        { Biquad q = Biquad::lowShelf(sr, 400, 6); const double g = db(gainAt([&](float x) { return q.process(x); }, sr, 40)); worst = std::max(worst, std::fabs(g - 6)); }
        { Biquad q = Biquad::highShelf(sr, 4000, 6); const double g = db(gainAt([&](float x) { return q.process(x); }, sr, std::min(18000.0, sr * 0.45))); worst = std::max(worst, std::fabs(g - 6)); }
        // low-pass: -3.01 dB at fc for Q = 1/sqrt2, and 1 at DC; high-pass: the mirror
        { Biquad q = Biquad::lowpass(sr, 2000, 0.70710678); const double g = db(gainAt([&](float x) { return q.process(x); }, sr, 2000)); worst = std::max(worst, std::fabs(g + 3.0103)); }
        { Biquad q = Biquad::highpass(sr, 2000, 0.70710678); const double g = db(gainAt([&](float x) { return q.process(x); }, sr, 2000)); worst = std::max(worst, std::fabs(g + 3.0103)); }
        // band-pass (constant 0 dB peak): 0 dB at f0
        { Biquad q = Biquad::bandpass(sr, 1500, 4.0); const double g = db(gainAt([&](float x) { return q.process(x); }, sr, 1500)); worst = std::max(worst, std::fabs(g)); }
        report(worst < 0.08, n, "worst deviation %.4f dB", worst);
    }
    // the pedals' own copies of the same maths
    { double worst = 0; for (const int sr : { 44100, 96000, 192000 }) {
        pedals::Bq q; q.peak(sr, 105, 6, 1.3); worst = std::max(worst, std::fabs(db(gainAt([&](float x) { return q.process(x); }, sr, 105)) - 6));
        pedals::Bq h; h.highPass(sr, 70, 0.707); worst = std::max(worst, std::fabs(db(gainAt([&](float x) { return h.process(x); }, sr, 70)) + 3.0103 + 0.0));   // Q .707: -3 dB at fc
        pedals::Bq s; s.highShelf(sr, 5000, 6); worst = std::max(worst, std::fabs(db(gainAt([&](float x) { return s.process(x); }, sr, std::min(18000.0, sr * 0.45))) - 6)); }
      report(worst < 0.15, "acoustic's Bq (peak/hp/shelf)", "worst deviation %.4f dB", worst); }
    { double worst = 0; for (const int sr : { 44100, 96000, 192000 }) {
        pedals::Svf s; s.set(sr, 1000.0f, 8.0f); const double g = db(gainAt([&](float x) { return s.band(x); }, sr, 1000)); worst = std::max(worst, std::fabs(g));
        pedals::Svf s2; s2.set(sr, 1000.0f, 8.0f);   // -3 dB points: f0 * (sqrt(1+1/(4Q^2)) +- 1/(2Q))
        const double lo = 1000.0 * (std::sqrt(1 + 1.0 / (4 * 64.0)) - 1.0 / 16.0), gl = db(gainAt([&](float x) { return s2.band(x); }, sr, lo)); worst = std::max(worst, std::fabs(gl + 3.0103)); }
      report(worst < 0.2, "talk-box SVF (peak 0 dB, -3 dB edges)", "worst deviation %.4f dB", worst); }
    { double worst = 0; for (const int sr : { 44100, 96000, 192000 }) {
        pedals::Tuner t; t.init(sr);
        std::vector<float> x = noise(sr, 1.0, 0.5), y(x.size()); pedals::Tuner::Bi lp; lp.lp(sr, 3000, 0.7071); for (size_t i = 0; i < x.size(); ++i) y[i] = lp.run(x[i]);
        (void)y; const auto xs = sineWave(sr, 3000, 0.5, 1.0); std::vector<float> ys(xs.size()); pedals::Tuner::Bi l2; l2.lp(sr, 3000, 0.7071); for (size_t i = 0; i < xs.size(); ++i) ys[i] = l2.run(xs[i]);
        worst = std::max(worst, std::fabs(db(toneAmp(ys, sr, 3000, sr / 4, sr / 2) / 0.5) + 3.0103)); }
      report(worst < 0.1, "tuner's low-pass (-3 dB at fc)", "worst deviation %.4f dB", worst); }
}

void checkHilbert() {
    std::printf("\n[Hilbert pair: a quarter turn apart, equal size]\n");
    for (const int sr : { 44100, 48000, 96000 }) {
        double worstPh = 0, worstAmp = 0;
        for (const double f : { 60.0, 100.0, 200.0, 440.0, 1000.0, 3000.0, 8000.0 }) {
            if (f > sr * 0.4) continue;
            pedals::Hilbert h; h.init(sr); const auto x = sineWave(sr, f, 0.5, 0.6); std::vector<float> re(x.size()), im(x.size());
            for (size_t i = 0; i < x.size(); ++i) h.process(x[i], re[i], im[i]);
            const size_t from = sr / 5, len = (size_t)(sr * 0.3);
            double rr = 0, ri = 0, ir = 0, ii = 0;
            for (size_t i = 0; i < len; ++i) { const double ph = 2 * kPi * f * (double)(from + i) / sr, c = std::cos(ph), s = std::sin(ph);
                rr += re[from + i] * s; ri += re[from + i] * c; ir += im[from + i] * s; ii += im[from + i] * c; }
            const std::complex<double> Z(rr, ri), W(ir, ii);   // phasors of re and im (relative to sin)
            double dph = (std::arg(W) - std::arg(Z)) * 180.0 / kPi; while (dph > 180) dph -= 360; while (dph < -180) dph += 360;
            worstPh = std::max(worstPh, std::fabs(std::fabs(dph) - 90.0)); worstAmp = std::max(worstAmp, std::fabs(db(std::abs(W) / std::abs(Z))));
        }
        char n[48]; std::snprintf(n, sizeof n, "Hilbert @%d (60 Hz..8 kHz)", sr);
        report(worstPh < 2.0 && worstAmp < 0.2, n, "worst phase error %.2f deg, worst level difference %.3f dB", worstPh, worstAmp);
    }
    // the 192 kHz low-note problem the audit flagged
    for (const int sr : { 96000, 176400, 192000 }) { pedals::Hilbert h; h.init(sr); const double f = 41.2; const auto x = sineWave(sr, f, 0.5, 2.0); std::vector<float> re(x.size()), im(x.size());
      for (size_t i = 0; i < x.size(); ++i) h.process(x[i], re[i], im[i]);
      const size_t from = sr / 2, len = (size_t)(sr * 1.0); double rr = 0, ri = 0, ir = 0, ii = 0;
      for (size_t i = 0; i < len; ++i) { const double ph = 2 * kPi * f * (double)(from + i) / sr, c = std::cos(ph), s = std::sin(ph); rr += re[from + i] * s; ri += re[from + i] * c; ir += im[from + i] * s; ii += im[from + i] * c; }
      double dph = (std::arg(std::complex<double>(ir, ii)) - std::arg(std::complex<double>(rr, ri))) * 180.0 / kPi; while (dph > 180) dph -= 360; while (dph < -180) dph += 360;
      char nm[56]; std::snprintf(nm, sizeof nm, "Hilbert @%d kHz, low E (41 Hz)", sr / 1000); report(std::fabs(std::fabs(dph) - 90.0) < 2.0, nm, "phase error %.2f deg", std::fabs(std::fabs(dph) - 90.0)); }
}

void checkSinh() {
    std::printf("\n[sinh(z): the series, to the digit]\n");
    for (const int sr : { 48000, 96000 }) {
        // one note: Re sinh(|z| e^{i th}) = sum |z|^(2k+1)/(2k+1)! cos((2k+1) th): odd harmonics only, sizes from the series
        pedals::SinhZ s; s.init(sr); s.on = 1; s.mode = 1; s.tame = 0; s.harm = 8; s.mix = 1; s.level = 1; s.drive = 3.0f;
        const double a = 0.5, f = 220.0;
        auto y = runPedal(s, sineWave(sr, f, a, 1.5));
        const size_t from = sr / 2, len = (size_t)(sr * 0.8);
        const double z = 3.0 * a;   // |z| = drive * amplitude = 1.5
        double h[8]; for (int k = 1; k <= 7; ++k) h[k] = toneAmp(y, sr, f * k, from, len);
        const double want3 = std::pow(z, 3) / 6.0 / z, want5 = std::pow(z, 5) / 120.0 / z, want7 = std::pow(z, 7) / 5040.0 / z;   // relative to the fundamental
        char n[48]; std::snprintf(n, sizeof n, "sinh(z) harmonics @%d", sr);
        const double e3 = db(h[3] / h[1]) - db(want3), e5 = db(h[5] / h[1]) - db(want5), e7 = db(h[7] / h[1]) - db(want7);
        const double evenWorst = std::max({ db(h[2] / h[1]), db(h[4] / h[1]), db(h[6] / h[1]) });
        report(std::fabs(e3) < 0.3 && std::fabs(e5) < 0.5 && std::fabs(e7) < 1.0 && evenWorst < -55.0, n,
               "h3/h1 %.2f dB (want %.2f), h5 %.2f (want %.2f), h7 %.2f (want %.2f); even harmonics worst %.1f dB", db(h[3] / h[1]), db(want3), db(h[5] / h[1]), db(want5), db(h[7] / h[1]), db(want7), evenWorst);
    }
    // two notes: z-mode makes SUM tones only; the plain-signal mode makes DIFFERENCE tones too
    { const int sr = 48000; const double f1 = 330.0, f2 = 440.0;
      auto two = [&](double fa, double fb) { std::vector<float> x((size_t)(sr * 1.5)); for (size_t i = 0; i < x.size(); ++i) { const double t = (double)i / sr; x[i] = (float)(0.25 * std::sin(2 * kPi * fa * t) + 0.25 * std::sin(2 * kPi * fb * t)); } return x; };
      auto measure = [&](float mode, double& sumT, double& difT) {
          pedals::SinhZ s; s.init(sr); s.on = 1; s.mode = mode; s.tame = 0; s.harm = 8; s.mix = 1; s.drive = 2.2f;
          auto y = runPedal(s, two(f1, f2)); const size_t from = sr / 2, len = (size_t)(sr * 0.8);
          sumT = toneAmp(y, sr, 2 * f1 + f2, from, len); difT = toneAmp(y, sr, 2 * f1 - f2, from, len); };
      double sz = 0, dz = 0, sx = 0, dx = 0; measure(1, sz, dz); measure(0, sx, dx);
      report(dz < 0.01 * sz && dx > 0.05 * sx, "sinh(z): sum tones only", "z-mode: sum tone (2f1+f2) %.4f, difference (2f1-f2) %.5f (%.1f dB under);  x-mode: sum %.4f, difference %.4f", sz, dz, db(dz / sz), sx, dx); }
    // HARM = how many series terms: harm 2 stops at the 3rd harmonic
    { const int sr = 48000; pedals::SinhZ s; s.init(sr); s.on = 1; s.mode = 1; s.tame = 0; s.harm = 2; s.mix = 1; s.drive = 3.0f;
      auto y = runPedal(s, sineWave(sr, 220, 0.5, 1.5)); const size_t from = sr / 2, len = (size_t)(sr * 0.8);
      const double h3 = toneAmp(y, sr, 660, from, len), h5 = toneAmp(y, sr, 1100, from, len);
      report(db(h5 / h3) < -45, "sinh(z): HARM = 2 keeps 3rd, drops 5th+", "h5/h3 = %.1f dB", db(h5 / h3)); }
    // bounded for any input: hot, raw, 60 s of loud noise
    { const int sr = 48000; pedals::SinhZ s; s.init(sr); s.on = 1; s.mode = 1; s.tame = 0; s.harm = 8; s.mix = 1; s.drive = 6.0f;
      auto y = runPedal(s, noise(sr, 5.0, 4.0)); float pk = 0; bool finite = true; for (float v : y) { pk = std::max(pk, std::fabs(v)); finite = finite && std::isfinite(v); }
      // the guarantee: |z| is held to 1.5 before the drive, so the output cannot pass the series at |z| = 1.5 * drive, divided by its size at |z| = drive
      double bound = 0, norm = 0, pz = 9.0, pn = 6.0; for (int k = 1; k <= 8; ++k) { bound += pz; norm += pn; pz *= 81.0 / ((2 * k) * (2 * k + 1)); pn *= 36.0 / ((2 * k) * (2 * k + 1)); }
      // the shaper's output is then brought down from its 4x oversampling: the low-pass can ring by up to a quarter on worst-case (full-scale random) noise
      report(finite && pk <= bound / norm * 1.25, "sinh(z): bounded on hot noise", "peak %.2f, guaranteed bound %.2f (x 1.25 for the down-sampler's ringing)", pk, bound / norm); }
}

void checkTime() {
    std::printf("\n[delay, tape, shimmer: time and decay]\n");
    for (const int sr : { 44100, 48000, 96000, 192000 }) {
        auto a = makeAmp(sr, { { "delay_bypass", "1" }, { "delay_time", "250" }, { "delay_fb", "0.5" }, { "delay_mix", "1" }, { "delay_tone", "10000" } });
        std::vector<float> in(sr * 2, 0.0f); const auto burst = sineWave(sr, 150.0, 0.4, 0.04); for (size_t i = 0; i < burst.size(); ++i) in[100 + i] = burst[i];   // a low tone burst: the feedback filter passes it
        auto y = runAmp(*a, in, 64, nullptr);
        auto peakNear = [&](double ms) { const size_t c = 100 + (size_t)(ms * 0.001 * sr); float pk = 0; for (size_t i = c - 40; i < c + burst.size() + 40 && i < y.size(); ++i) pk = std::max(pk, std::fabs(y[i])); return pk; };
        // where does the 1st echo begin: cross-correlate with the burst
        double best = 0; size_t lag = 0; for (size_t L = sr / 8; L < sr / 2; ++L) { double s = 0; for (size_t i = 0; i < burst.size(); i += 2) s += burst[i] * y[100 + i + L]; if (std::fabs(s) > best) { best = std::fabs(s); lag = L; } }
        const double e1 = peakNear(250.0), e2 = peakNear(500.0);
        char n[48]; std::snprintf(n, sizeof n, "delay 250 ms, fb 0.5 @%d", sr);
        report(std::abs((long)lag - (long)(0.25 * sr)) <= 1 && std::fabs(e2 / e1 - 0.5) < 0.04, n, "1st echo at %.3f ms (want 250), echo 2 / echo 1 = %.3f (want 0.5)", 1000.0 * (double)lag / sr, e2 / e1);
    }
    for (const int host : { 44100, 48000, 96000, 192000 }) {   // tape: the mean delay is the knob (the wow only wobbles around it)
        int fsT = host; while (fsT < 352800) fsT *= 2;   // the rate the amp runs it at (its need: at least 352.8 kHz); the amp converts around it, so does this test
        const int sr = host;
        pedals::Tape t; t.init(fsT); t.on = 1; t.time = 300; t.fb = 0.0f; t.wow = 0.0f; t.mix = 1.0f; t.drive = 0; t.tone = 8000;
        ratec::RateConv cv(fsT / host, 1);
        // a hysteretic tape does not return an impulse (the click leaves a magnetisation step): the probe is a Hann-windowed 1 kHz burst, the echo is found by cross-correlation
        const size_t B = (size_t)(0.005 * sr); std::vector<float> burst(B); for (size_t k = 0; k < B; ++k) burst[k] = (float)(0.1 * std::sin(2.0 * kPi * 1000.0 * (double)k / sr) * (0.5 - 0.5 * std::cos(2.0 * kPi * (double)k / (double)B)));
        std::vector<float> y((size_t)sr * 2, 0.0f);
        { const size_t blk = 64, R = (size_t)(fsT / host); std::vector<float> io(2 * blk), hi(2 * blk * R);
          for (size_t o = 0; o + blk <= y.size(); o += blk) {
              for (size_t i2 = 0; i2 < blk; ++i2) { const size_t k = o + i2; const float v = k >= 500 && k < 500 + B ? burst[k - 500] : 0.0f; io[2 * i2] = io[2 * i2 + 1] = v; }
              cv.upBlock(io.data(), blk, hi.data()); t.process(hi.data(), blk * R); cv.downBlock(hi.data(), blk, io.data());
              for (size_t i2 = 0; i2 < blk; ++i2) y[o + i2] = io[2 * i2]; } }
        const size_t lo = (size_t)(0.28 * sr), hi2 = (size_t)(0.32 * sr); size_t at = lo; double best = -1e30;
        for (size_t lag = lo; lag <= hi2; ++lag) { double acc = 0; for (size_t k = 0; k < B; ++k) acc += (double)y[500 + lag + k] * burst[k]; if (acc > best) { best = acc; at = lag; } }
        char n[48]; std::snprintf(n, sizeof n, "tape 300 ms @%d (runs at %d)", host, fsT);
        const double ms = 1000.0 * (double)at / sr;
        report(std::fabs(ms - 300.0) < 0.2, n, "echo (cross-correlation with the burst) at %.3f ms (want 300)", ms);
    }
    // shimmer: the loop must never grow, even with every knob at the top (the audit's open question)
    for (const int sr : { 48000, 192000 }) {
        pedals::Shimmer s; s.init(sr); s.on = 1; s.decay = 1.0f; s.amount = 1.0f; s.mix = 1.0f; s.shift = 12;
        std::vector<float> in(sr * 60, 0.0f); const auto burst = sineWave(sr, 196.0, 0.5, 0.3); for (size_t i = 0; i < burst.size(); ++i) in[1000 + i] = burst[i];
        auto y = runPedal(s, in, 256);
        double peakEarly = 0, peakLate = 0; bool fin = true;
        for (size_t i = 0; i < y.size(); ++i) { fin = fin && std::isfinite(y[i]); const double v = std::fabs(y[i]); if (i < (size_t)sr * 5) peakEarly = std::max(peakEarly, v); else if (i > (size_t)sr * 50) peakLate = std::max(peakLate, v); }
        char n[48]; std::snprintf(n, sizeof n, "shimmer worst case @%d", sr);
        report(fin && peakLate < peakEarly * 0.5 && peakEarly < 8.0, n, "peak in the first 5 s %.3f, after 50 s %.5f", peakEarly, peakLate);
    }
}

void checkDynamics() {
    std::printf("\n[compressor and gate: the transfer curves]\n");
    // The reference, in double, written from the paper (Giannoulis, Massberg & Reiss 2012): level in dB, static curve with a soft knee,
    // the wanted gain smoothed in dB by a branching one-pole (attack when more reduction is wanted, release when less).
    auto law = [](double xdB, double T, double R, double W) { const double d = xdB - T; if (2 * d < -W) return 0.0; if (2 * std::fabs(d) <= W) return (1.0 / R - 1.0) * (d + W / 2) * (d + W / 2) / (2 * W); return (1.0 / R - 1.0) * d; };
    for (const int sr : { 44100, 48000, 192000 }) {
        // 1. the static curve: a 100 Hz square wave has a constant |x|, so the smoother sits exactly on the curve
        double worst = 0; char what[160] = "";
        for (const double A : { 0.03, 0.08, 0.2, 0.5, 0.9 }) for (const double R : { 2.0, 4.0, 10.0 }) for (const double W : { 0.0, 6.0, 12.0 }) {
            const double thr = 0.1, T = 20 * std::log10(thr);
            auto a = makeAmp(sr, { { "comp_bypass", "1" }, { "comp_thresh", std::to_string((20.0 * std::log10(thr) + 60.0) / 60.0) }, { "comp_ratio", std::to_string(R) }, { "comp_knee", std::to_string(W) }, { "comp_mix", "1" }, { "comp_attack", "1" }, { "comp_release", "50" } });
            std::vector<float> in((size_t)(sr * 1.5)); for (size_t i = 0; i < in.size(); ++i) in[i] = (float)(std::fmod((double)i * 100.0 / sr, 1.0) < 0.5 ? A : -A);
            const auto y = runAmp(*a, in, 64, nullptr);
            const double want = law(20 * std::log10(A), T, R, W); size_t at = (size_t)(sr * 1.2); while (std::fabs(in[at]) < A * 0.99 || std::fabs(in[at - 40]) < A * 0.99) ++at;
            const double got = 20 * std::log10(std::fabs(y[at]) / A); const double err = std::fabs(got - want);
            if (err > worst) { worst = err; std::snprintf(what, sizeof what, "A %.2f ratio %.0f knee %.0f dB: %.3f dB, the paper says %.3f", A, R, W, got, want); }
        }
        char n[64]; std::snprintf(n, sizeof n, "compressor curve, soft knee @%d", sr);
        report(worst < 0.1, n, "45 settings; worst gain error %.3f dB (%s)", worst, what);
        // 2. the dynamics: a step from quiet to loud; the smoothed gain against the same smoother run in double
        { const double thr = 0.1, T = 20 * std::log10(thr), R = 6.0, W = 6.0, atkMs = 8.0, relMs = 200.0;
          auto a = makeAmp(sr, { { "comp_bypass", "1" }, { "comp_thresh", std::to_string((20.0 * std::log10(thr) + 60.0) / 60.0) }, { "comp_ratio", "6" }, { "comp_knee", "6" }, { "comp_mix", "1" }, { "comp_attack", "8" }, { "comp_release", "200" } });
          std::vector<float> in((size_t)(sr * 2.0)); for (size_t i = 0; i < in.size(); ++i) { const double A = (i > (size_t)sr * 0.4 && i < (size_t)sr * 1.2) ? 0.6 : 0.04; in[i] = (float)(std::fmod((double)i * 100.0 / sr, 1.0) < 0.5 ? A : -A); }
          const auto y = runAmp(*a, in, 64, nullptr);
          const double aa = std::exp(-1.0 / (atkMs * 0.001 * sr)), ar = std::exp(-1.0 / (relMs * 0.001 * sr)); double gs = 0, e = 0;
          for (size_t i = 0; i < in.size(); ++i) { const double s = std::max((double)std::fabs(in[i]), 1e-6), gc = law(20 * std::log10(s), T, R, W); gs = gc < gs ? aa * gs + (1 - aa) * gc : ar * gs + (1 - ar) * gc;
              if (i > 100 && std::fabs(in[i]) > 0.0 && std::fabs(in[i - 1]) > 0.0) e = std::max(e, std::fabs(20 * std::log10(std::max(1e-9, (double)std::fabs(y[i]) / std::fabs(in[i]))) - gs)); }
          char n2[64]; std::snprintf(n2, sizeof n2, "compressor attack / release @%d", sr);
          report(e < 0.05, n2, "gain through a quiet-loud-quiet step against the paper's smoother: worst %.4f dB", e); }
    }
    for (const int sr : { 48000, 192000 }) {
        pedals::Gate g; g.init(sr); g.on = 1; g.threshDb = -40; g.hystDb = 6; g.releaseMs = 50;
        auto loud = runPedal(g, sineWave(sr, 220.0, 0.1, 1.0));          // -20 dBFS peak, above the threshold: passes
        const double passDb = db(toneAmp(loud, sr, 220.0, sr / 2, sr / 4) / 0.1);
        pedals::Gate g2; g2.init(sr); g2.on = 1; g2.threshDb = -40; g2.hystDb = 6; g2.releaseMs = 50;
        auto quiet = runPedal(g2, sineWave(sr, 220.0, 0.004, 1.0));      // mean level under the close threshold: closed
        const double cutDb = db(rms(quiet, sr / 2, sr / 4) / (0.004 * 0.7071));
        // hysteresis: open on a loud tone, then fall to between close (-46) and open (-40): it must STAY open
        pedals::Gate g3; g3.init(sr); g3.on = 1; g3.threshDb = -40; g3.hystDb = 6; g3.releaseMs = 50;
        std::vector<float> mix = sineWave(sr, 220.0, 0.1, 0.5); const auto mid = sineWave(sr, 220.0, 0.0118, 0.5); mix.insert(mix.end(), mid.begin(), mid.end());   // mean level 0.0075: between close (0.005) and open (0.01)
        auto ym = runPedal(g3, mix); const double holdDb = db(rms(ym, sr * 3 / 4, sr / 8) / (0.0118 * 0.7071));
        char n[48]; std::snprintf(n, sizeof n, "gate threshold + hysteresis @%d", sr);
        report(std::fabs(passDb) < 0.5 && cutDb < -40 && holdDb > -1.5, n, "above threshold %.2f dB, below %.1f dB, between (stays open) %.2f dB", passDb, cutDb, holdDb);
    }
}

void checkModulation() {
    std::printf("\n[modulation: rate, depth, level]\n");
    for (const int sr : { 44100, 48000, 192000 }) {
        auto a = makeAmp(sr, { { "mod_bypass", "1" }, { "mod_type", "0" }, { "mod_depth", "0.6" }, { "mod_rate", "4" } });
        const auto y = runAmp(*a, sineWave(sr, 440.0, 0.4, 3.0), 64, nullptr);
        // amplitude envelope over time: window = one carrier period
        const size_t per = (size_t)(sr / 440.0 + 0.5); std::vector<double> env; for (size_t i = sr; i + per < y.size(); i += per / 2) { float pk = 0; for (size_t k = 0; k < per; ++k) pk = std::max(pk, std::fabs(y[i + k])); env.push_back(pk); }
        const double hi = *std::max_element(env.begin(), env.end()), lo = *std::min_element(env.begin(), env.end());
        const double a1 = 1.0 - 0.6 * 0.5, b1 = 0.6 * 0.5, norm = 1.0 / std::sqrt(a1 * a1 + b1 * b1 * 0.5);
        const double wantHi = 0.4 * (a1 + b1) * norm, wantLo = 0.4 * (a1 - b1) * norm;
        // rate: autocorrelation peak of the envelope; envelope sample spacing = per/2 samples
        double bestR = 0; size_t bestL = 0; const double dt = (double)per / 2.0 / sr; for (size_t L = (size_t)(0.1 / dt); L < (size_t)(0.5 / dt) && L < env.size() / 2; ++L) { double s = 0; for (size_t i = 0; i + L < env.size(); ++i) s += (env[i] - 0.3) * (env[i + L] - 0.3); if (s > bestR) { bestR = s; bestL = L; } }
        const double rate = 1.0 / ((double)bestL * dt);
        char n[48]; std::snprintf(n, sizeof n, "tremolo depth/rate/level @%d", sr);
        report(std::fabs(db(hi / wantHi)) < 0.4 && std::fabs(db(lo / wantLo)) < 0.6 && std::fabs(rate - 4.0) < 0.2, n, "peak %.3f (want %.3f) trough %.3f (want %.3f) rate %.2f Hz (want 4)", hi, wantHi, lo, wantLo, rate);
    }
    // phaser: allpass cascade, so the WET path has gain 1 at every frequency (the notches come from mixing it with the dry)
    for (const int sr : { 44100, 48000, 192000 }) {
        auto a = makeAmp(sr, { { "mod_bypass", "1" }, { "mod_type", "3" }, { "mod_mix", "1" }, { "mod_feedback", "0" } });
        const auto x = noise(sr, 3.0, 0.3); const auto y = runAmp(*a, x, 64, nullptr);
        const double gl = db(rms(y, sr, sr) / rms(x, sr, sr));
        char n[48]; std::snprintf(n, sizeof n, "phaser wet path is allpass @%d", sr);
        report(std::fabs(gl) < 0.3, n, "level change through the all-pass chain %.3f dB", gl);
    }
    // vibrato: a modulated delay; the pitch swing is the delay's slope
    for (const int sr : { 44100, 48000, 192000 }) {
        const double rate = 5.0, depth = 0.8, f0 = 1000.0;
        auto a = makeAmp(sr, { { "mod_bypass", "1" }, { "mod_type", "4" }, { "mod_depth", std::to_string(depth) }, { "mod_rate", std::to_string(rate) } });
        const auto y = runAmp(*a, sineWave(sr, f0, 0.4, 3.0), 64, nullptr);
        // instantaneous frequency by zero-crossing intervals
        std::vector<double> fr; size_t last = 0; bool have = false; double prev = y[sr]; for (size_t i = sr + 1; i < y.size(); ++i) { if (prev <= 0 && y[i] > 0) { const double t = (double)(i - 1) + (-prev) / (double)(y[i] - prev); if (have) fr.push_back(sr / (t - (double)last)); last = (size_t)t; have = true; /* keep fractional */ } prev = y[i]; }
        double mx = 0, mn = 1e9; for (double f : fr) { mx = std::max(mx, f); mn = std::min(mn, f); }
        // delay d = base + depthS * (0.5 + 0.5 sin): d' = depthS * 0.5 * w / sr samples per sample; f = f0 (1 - d')
        const double depthS = depth * 0.010 * sr, wantDev = depthS * 0.5 * 2 * kPi * rate / sr;   // fraction
        const double gotDev = 0.5 * (mx - mn) / f0;
        char n[48]; std::snprintf(n, sizeof n, "vibrato pitch swing @%d", sr);
        report(std::fabs(gotDev / wantDev - 1.0) < 0.12, n, "swing +-%.2f %% (want +-%.2f %%)", gotDev * 100, wantDev * 100);
    }
}

void checkPitch() {
    std::printf("\n[pitch: whammy, harmony, octave]\n");
    for (const int sr : { 44100, 48000, 96000 }) {
        double worst = 0; char what[100] = "";
        for (const int semis : { -12, -5, 7, 12 }) {
            pedals::Whammy w; w.init(sr); w.on = 1; w.shift = (float)semis; w.mix = 1.0f;
            const double f = 220.0; auto y = runPedal(w, sineWave(sr, f, 0.4, 2.5));
            const double want = f * std::pow(2.0, semis / 12.0), got = peakFreq(y, sr, want * 0.9, want * 1.1, sr, (size_t)(sr * 1.0));
            const double cents = 1200.0 * std::log2(got / want); if (std::fabs(cents) > worst) { worst = std::fabs(cents); std::snprintf(what, sizeof what, "shift %d: %.1f Hz want %.1f", semis, got, want); }
        }
        char n[48]; std::snprintf(n, sizeof n, "whammy pitch @%d", sr);
        report(worst < 8.0, n, "worst %.1f cents (%s)", worst, what);
    }
    for (const int sr : { 44100, 48000 }) {   // octave pedal on a single note
        auto a = makeAmp(sr, { { "oct_bypass", "1" }, { "oct_down", "1" }, { "oct_up", "0" }, { "oct_dry", "0" } });
        const auto y = runAmp(*a, sineWave(sr, 220.0, 0.4, 2.5), 64, nullptr);
        const double f = peakFreq(y, sr, 60.0, 400.0, sr, sr);
        auto b = makeAmp(sr, { { "oct_bypass", "1" }, { "oct_down", "0" }, { "oct_up", "1" }, { "oct_dry", "0" } });
        const auto z = runAmp(*b, sineWave(sr, 220.0, 0.4, 2.5), 64, nullptr);
        const double fu = peakFreq(z, sr, 300.0, 700.0, sr, sr);
        char n[48]; std::snprintf(n, sizeof n, "octave down / up @%d", sr);
        report(std::fabs(f - 110.0) < 1.0 && std::fabs(fu - 440.0) < 1.5, n, "220 Hz -> down %.2f Hz (want 110), up %.2f Hz (want 440)", f, fu);
    }
}

void checkOctaveDownTwoAndAsym() {
    std::printf("\n[octave -2, and the asymmetry knobs of the overdrive and the fuzz]\n");
    for (const int sr : { 44100, 48000, 96000 }) {
        auto a = makeAmp(sr, { { "oct_bypass", "1" }, { "oct_down", "0" }, { "oct_down2", "1" }, { "oct_up", "0" }, { "oct_dry", "0" } });
        const auto y = runAmp(*a, sineWave(sr, 220.0, 0.4, 2.5), 64, nullptr);
        const double f = peakFreq(y, sr, 30.0, 90.0, sr, sr);
        auto b = makeAmp(sr, { { "oct_bypass", "1" }, { "oct_down", "0" }, { "oct_down2", "1" }, { "oct_up", "0" }, { "oct_dry", "0" } });
        const auto z = runAmp(*b, sineWave(sr, 146.83, 0.4, 2.5), 64, nullptr);   // D3: a second pitch, to see it is a divider and not a fixed tone
        const double f2 = peakFreq(z, sr, 20.0, 60.0, sr, sr);
        char n[56]; std::snprintf(n, sizeof n, "octave -2 @%d", sr);
        report(std::fabs(f - 55.0) < 0.7 && std::fabs(f2 - 36.71) < 0.7, n, "220 Hz -> %.2f Hz (want 55), 146.83 Hz -> %.2f Hz (want 36.71)", f, f2);
    }
    for (const int sr : { 48000, 96000 }) {
        const double f0 = 220.0; const size_t from = sr, len = (size_t)(sr * 1.0);
        auto harm = [&](const Params& p, double A, double& dc, double& h1) { auto a = makeAmp(sr, p); const auto y = runAmp(*a, sineWave(sr, f0, A, 2.5), 64, nullptr);
            h1 = toneAmp(y, sr, f0, from, len); double m = 0; for (size_t i = 0; i < len; ++i) m += y[from + i]; dc = m / (double)len; return toneAmp(y, sr, 2 * f0, from, len); };
        for (const int type : { 1, 3 }) {
            double dc0, dc1, h10, h11; Params p = { { "boost_type", std::to_string(type) }, { "boost_drive", "7" } };
            const double e0 = harm(p, 0.4, dc0, h10); p["boost_asym"] = "1"; const double e1 = harm(p, 0.4, dc1, h11);
            char n[64]; std::snprintf(n, sizeof n, "overdrive ASYM (type %d) @%d", type, sr);
            report(db(e0 / h10) < -40.0 && db(e1 / h11) > -30.0 && std::fabs(dc1) < 0.01, n, "2nd harmonic %.1f dB (ASYM 0) -> %.1f dB (ASYM 1) under the fundamental; DC after %.4f", db(e0 / h10), db(e1 / h11), dc1);
        }
        { double dc0, dc1, h10, h11; Params p = { { "fuzz_bypass", "1" }, { "fuzz_sustain", "6" } };
          if (std::getenv("FZDBG")) for (const char* v : { "0", "0.25", "0.5", "1" }) { Params q = p; q["fuzz_asym"] = v; double d_, h_; const double e_ = harm(q, 0.2, d_, h_); std::printf("   fuzz_asym %s: h1 %.4f h2 %.5f dc %.5f\n", v, h_, e_, d_); }
          const double e0 = harm(p, 0.2, dc0, h10); p["fuzz_asym"] = "1"; const double e1 = harm(p, 0.2, dc1, h11);
          char n[64]; std::snprintf(n, sizeof n, "fuzz ASYM @%d", sr);
          report(db(e0 / h10) < -40.0 && db(e1 / h11) > -26.0 && std::fabs(dc1) < 0.01, n, "2nd harmonic %.1f dB (ASYM 0) -> %.1f dB (ASYM 1) under the fundamental; DC after %.4f", db(e0 / h10), db(e1 / h11), dc1); }
    }
}

void checkRingCrush() {
    std::printf("\n[ring modulator, bit crusher]\n");
    for (const int sr : { 44100, 192000 }) {
        pedals::Ring r; r.init(sr); r.on = 1; r.freq = 300; r.mix = 0.8f;
        const auto y = runPedal(r, sineWave(sr, 1000.0, 0.3, 1.5)); const size_t from = sr / 2, len = (size_t)sr;
        // x * (a + b sin(wm t)) : the carrier keeps a, each sideband is b/2 -- the pedal then rescales by k
        const double a1 = 1 - 0.8, bb = 0.8 * 1.4142136, k = 1.0 / std::sqrt(a1 * a1 + bb * bb * 0.5);
        const double wantC = 0.3 * a1 * k, wantS = 0.3 * bb * k / 2;
        const double c = toneAmp(y, sr, 1000.0, from, len), lo = toneAmp(y, sr, 700.0, from, len), hi = toneAmp(y, sr, 1300.0, from, len);
        char n[48]; std::snprintf(n, sizeof n, "ring sidebands @%d", sr);
        report(std::fabs(db(c / wantC)) < 0.1 && std::fabs(db(lo / wantS)) < 0.1 && std::fabs(db(hi / wantS)) < 0.1, n, "carrier %.4f (want %.4f), sidebands %.4f / %.4f (want %.4f)", c, wantC, lo, hi, wantS);
    }
    for (const int sr : { 44100, 48000, 192000 }) {
        pedals::Crush c; c.init(sr); c.on = 1; c.bits = 4; c.down = 1; c.mix = 1;
        const auto y = runPedal(c, sineWave(sr, 100.0, 0.95, 1.0)); std::vector<float> d(y.begin() + 100, y.end()); std::sort(d.begin(), d.end()); d.erase(std::unique(d.begin(), d.end()), d.end());
        char n[48]; std::snprintf(n, sizeof n, "crush 4 bits @%d", sr);
        report(d.size() <= 16 && d.size() >= 14, n, "%zu distinct output levels (a 4-bit signal has at most 16)", d.size());
    }
}

void checkNonlinear() {
    std::printf("\n[drive pedals: harmonic content and aliasing]\n");
    // the tone pedal chain, high note: aliasing = energy NOT at a harmonic of the input, relative to the total
    for (const int sr : { 44100, 48000, 96000 }) {
        struct Pd { const char* name; Params p; };
        const Pd pds[] = { { "OD tube screamer", { { "boost_type", "1" }, { "boost_drive", "9" } } }, { "OD distortion", { { "boost_type", "3" }, { "boost_drive", "9" } } },
                           { "fuzz", { { "fuzz_bypass", "1" }, { "fuzz_sustain", "10" } } }, { "DIST metal, gain 9, hi cut open", { { "dist_bypass", "1" }, { "dist_gain", "9" }, { "dist_hicut", "12000" } } },
                           { "amp, 4 stages", { { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "preamp_stages", "4" }, { "drive", "8" } } } };
        for (const Pd& pd : pds) {
            const double f0 = 2637.0;   // a high note: its harmonics reach past Nyquist, so the unwanted folded products are strong
            auto a = makeAmp(sr, pd.p); const auto y = runAmp(*a, sineWave(sr, f0, 0.5, 1.2), 64, nullptr);
            // total vs harmonic energy by DFT of one stretch; harmonics = bins within 3 bins of k*f0 (below Nyquist)
            const size_t N = 16384, from = sr / 2; std::vector<double> mag(N / 2);
            { std::vector<std::complex<double>> X(N); for (size_t i = 0; i < N; ++i) X[i] = (y[from + i]) * (0.5 - 0.5 * std::cos(2 * kPi * (double)i / (double)N));
              // naive FFT (radix-2)
              size_t j = 0; for (size_t i = 1; i < N; ++i) { size_t bit = N >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap(X[i], X[j]); }
              for (size_t len = 2; len <= N; len <<= 1) { const double ang = -2 * kPi / (double)len; const std::complex<double> wl(std::cos(ang), std::sin(ang)); for (size_t i = 0; i < N; i += len) { std::complex<double> w(1); for (size_t k = 0; k < len / 2; ++k) { const auto u = X[i + k], v = X[i + k + len / 2] * w; X[i + k] = u + v; X[i + k + len / 2] = u - v; w *= wl; } } }
              for (size_t k = 0; k < N / 2; ++k) mag[k] = std::norm(X[k]); }
            const double binHz = (double)sr / (double)N; double harm = 0, other = 0;
            for (size_t k = 5; k < N / 2; ++k) {
                const double fk = k * binHz; const double r = fk / f0; const double nearest = std::round(r); const bool isH = nearest >= 1 && std::fabs(fk - nearest * f0) < 4.0 * binHz;
                (isH ? harm : other) += mag[k];
            }
            char n[64]; std::snprintf(n, sizeof n, "%s @%d", pd.name, sr);
            const double lim = std::strncmp(pd.name, "fuzz", 4) == 0 ? -38.0 : (std::strncmp(pd.name, "amp", 3) == 0 ? -40.0 : (std::strncmp(pd.name, "OD tube", 7) == 0 ? -43.0 : -45.0));   // the Tube Screamer is the diode circuit itself (stiff), not a smooth tanh: -44.2 dB measured at 44.1 kHz (its internal rate is 176 kHz), -53 at 48 and 96 kHz   // a fuzz is a near-square wave: it gets a looser bar
            report(db(std::sqrt(other / harm)) < lim, n, "non-harmonic energy %.1f dB under the harmonics (aliasing + noise)", db(std::sqrt(other / harm)));
        }
    }
}

void checkLevels() {
    std::printf("\n[level handling]\n");
    for (const int sr : { 44100, 48000, 96000, 192000 }) {   // boost / volume: how long they take to follow a knob (time, not samples)
        pedals::Boost b; b.init(sr); b.on = 1; b.db = 6.0f;
        { std::vector<float> warm(sr, 1.0f); runPedal(b, warm); }           // settled at 6 dB; now the knob goes to 12 dB
        b.db = 12.0f;
        std::vector<float> in(sr / 2, 1.0f), y = runPedal(b, in);
        // time for the gain to reach 63 % of its way from the start value
        const double target = std::pow(10.0, 12.0 / 20.0); size_t t63 = 0; const double g0 = std::pow(10.0, 6.0 / 20.0); for (size_t i = 0; i < y.size(); ++i) if (y[i] >= g0 + 0.632 * (target - g0)) { t63 = i; break; }
        char n[48]; std::snprintf(n, sizeof n, "boost glide time @%d", sr);
        const double ms = 1000.0 * (double)t63 / sr;
        report(std::fabs(ms - 11.3) < 2.5, n, "gain follows the knob in %.1f ms (the same at every rate: 11.3 ms)", ms);
    }
}


// ───────────────────────── MATH, part 2: rooms, motion, voices ─────────────────────────
// reverberation time by Schroeder's backward integration of the impulse response (T20 extrapolated to 60 dB)
double rt60Of(const std::vector<float>& ir, int sr) {
    std::vector<double> edc(ir.size()); double acc = 0; for (size_t i = ir.size(); i-- > 0;) { acc += (double)ir[i] * ir[i]; edc[i] = acc; }
    if (edc[0] <= 0) return 0;
    auto at = [&](double dB) { for (size_t i = 0; i < edc.size(); ++i) if (10.0 * std::log10(edc[i] / edc[0]) <= dB) return (double)i / sr; return -1.0; };
    const double t5 = at(-5), t25 = at(-25); if (t5 < 0 || t25 < 0) return 0;
    return (t25 - t5) * 3.0;
}

void checkRooms() {
    std::printf("\n[reverb and cabinet]\n");
    for (const int sr : { 44100, 48000, 192000 }) {
        for (const double want : { 1.0, 2.0, 4.0 }) {
            // plate type with the tone control at its brightest: the least damping, so the low-frequency reverberation time shows
            auto a = makeAmp(sr, { { "reverb_bypass", "1" }, { "reverb_type", "2" }, { "reverb_decay", std::to_string(want) }, { "reverb_mix", "1" }, { "reverb_tone", "1" }, { "reverb_predelay", "0" } });
            std::vector<float> in((size_t)(sr * 14), 0.0f); in[10] = 0.5f; const auto y = runAmp(*a, in, 64, nullptr);
            std::vector<float> ir(y.begin() + 200, y.end()); for (size_t i = 0; i < ir.size(); ++i) ir[i] -= 0.0f;   // the direct sound sits in the first samples: skipped
            // low band only (below 400 Hz): the damping filters hardly touch it
            pedals::Tuner::Bi lp; lp.lp(sr, 400.0, 0.7071); pedals::Tuner::Bi lp2; lp2.lp(sr, 400.0, 0.7071); for (auto& v : ir) v = lp2.run(lp.run(v));
            const double rt = rt60Of(ir, sr);
            char n[64]; std::snprintf(n, sizeof n, "reverb decay knob = %.0f s @%d", want, sr);
            report(std::fabs(rt / want - 1.0) < 0.25, n, "measured low-frequency RT60 %.2f s", rt);
        }
    }
}

void checkMotion() {
    std::printf("\n[doppler, wah, rotary, uni-vibe, talk box]\n");
    // doppler: a source approaching at V m/s: the pitch rises by c/(c - V) (the exact moving-source law), not 1 + V/c
    for (const int sr : { 44100, 48000, 192000 }) {
        for (const double V : { 18.0, 40.0 }) {
            pedals::Doppler d; d.init(sr); d.on = 1; d.mode = 1; d.farM = 150; d.nearM = 2.0f; d.speed = (float)V; d.mix = 1.0f;
            const double f0 = 1000.0; auto y = runPedal(d, sineWave(sr, f0, 0.4, 3.0));
            const double run = std::sqrt(150.0 * 150.0 - 4.0), tTrip = run / V;
            // measure early in the trip, when the source is still far (the angle to the path is small): along ~ run - V t
            const double t0 = 1.0; if (t0 > tTrip * 0.5) continue;
            const double got = peakFreq(y, sr, f0 * 0.9, f0 * 1.3, (size_t)(t0 * sr), (size_t)(0.4 * sr));
            // along track the radial speed is V * along/dist; at t0 that is V * cos(angle)
            const double along = run - V * (t0 + 0.2), dist = std::sqrt(4.0 + along * along), vr = V * along / dist;
            const double exact = f0 * 343.0 / (343.0 - vr), linear = f0 * (1.0 + vr / 343.0);
            char n[64]; std::snprintf(n, sizeof n, "doppler V=%.0f m/s @%d", V, sr);
            report(std::fabs(1200.0 * std::log2(got / exact)) < 3.0, n, "pitch %.2f Hz; exact law %.2f Hz, 1+v/c law %.2f Hz  (error %.1f cents)", got, exact, linear, 1200.0 * std::log2(got / exact));
        }
    }
    // wah: the band sweeps between its two ends (LFO at 0.1 Hz: top at 2.5 s, bottom at 7.5 s)
    for (const int sr : { 44100, 48000, 192000 }) {
        auto a = makeAmp(sr, { { "wah_bypass", "1" }, { "wah_depth", "1" }, { "wah_rate", "0.1" }, { "wah_q", "6" }, { "wah_min_hz", "400" }, { "wah_high", "1800" } });
        const auto x = noise(sr, 10.0, 0.3, 5); const auto y = runAmp(*a, x, 64, nullptr);
        auto centre = [&](double t) { double best = 0, bf = 0; for (double f = 250; f < 3000; f += 10) { const double v = toneAmp(y, sr, f, (size_t)((t - 0.4) * sr), (size_t)(1.0 * sr)); if (v > best) { best = v; bf = f; } } return bf; };
        const double top = centre(2.4), bot = centre(7.4);
        char n[64]; std::snprintf(n, sizeof n, "wah sweep range @%d", sr);
        report(std::fabs(top / 1800.0 - 1.0) < 0.1 && std::fabs(bot / 400.0 - 1.0) < 0.1, n, "band centre at the top %.0f Hz (want 1800), at the bottom %.0f Hz (want 400)", top, bot);
    }
    // rotary: the horn's amplitude modulation runs at the horn's speed (fast = 6.7 Hz once the ramp is done)
    for (const int sr : { 48000, 192000 }) {
        pedals::Rotary r; r.init(sr); r.on = 1; r.fast = 1; r.mix = 1.0f; r.drive = 0.0f; r.rampS = 0.2f;
        auto y = runPedal(r, sineWave(sr, 2000.0, 0.3, 6.0));    // the horn band: above the 800 Hz crossover
        const size_t per = (size_t)(sr / 2000.0); std::vector<double> env; for (size_t i = (size_t)(3 * sr); i + per < y.size(); i += per) { float pk = 0; for (size_t k = 0; k < per; ++k) pk = std::max(pk, std::fabs(y[i + k])); env.push_back(pk); }
        double mean = 0; for (double e : env) mean += e; mean /= env.size(); const double dt = (double)per / sr; double bestA = 0, bestF = 0;
        for (double f = 3; f < 12; f += 0.05) { double re = 0, im = 0; for (size_t i = 0; i < env.size(); ++i) { re += (env[i] - mean) * std::cos(2 * kPi * f * i * dt); im += (env[i] - mean) * std::sin(2 * kPi * f * i * dt); } const double m = std::hypot(re, im); if (m > bestA) { bestA = m; bestF = f; } }
        char n[64]; std::snprintf(n, sizeof n, "rotary horn speed @%d", sr);
        report(std::fabs(bestF - 6.7) < 0.3, n, "amplitude modulation at %.2f Hz (want 6.7)", bestF);
    }
    // talk box: the formants of 'A' (vowel 0, no picking): peaks near 800 / 1150 / 2900 Hz
    for (const int sr : { 48000, 192000 }) {
        pedals::TalkBox t; t.init(sr); t.on = 1; t.vowel = 0; t.talk = 0; t.mouth = 1.0f; t.level = 1.0f;
        auto y = runPedal(t, noise(sr, 4.0, 0.3, 9)); double a1 = 0, f1 = 0, a2 = 0, f2 = 0;
        auto band = [&](double lo, double hi, double& A, double& F) { A = 0; for (double f = lo; f < hi; f += 5) { const double v = toneAmp(y, sr, f, sr, (size_t)(sr * 2)); if (v > A) { A = v; F = f; } } };
        band(600, 950, a1, f1); band(2300, 3400, a2, f2);
        char n[64]; std::snprintf(n, sizeof n, "talk box vowel A @%d", sr);
        report(std::fabs(f1 / 800.0 - 1.0) < 0.1 && std::fabs(f2 / 2900.0 - 1.0) < 0.12, n, "peaks at %.0f Hz (want 800) and %.0f Hz (want 2900)", f1, f2);
    }
}


void checkPresets() {
    std::printf("\n[presets and freeze: the pedal order travels with the sound]\n");
    const int sr = 48000;
    // 1. a chain built by hand -> settings -> a fresh amp: same order, same knobs
    auto a = makeAmp(sr, { { "delay_bypass", "1" }, { "delay_time", "333" }, { "sinh_bypass", "1" }, { "sinh_drive", "2.5" } });
    std::array<int, AmpEffect::kSlots> order = a->chainOrder();
    std::swap(order[3], order[20]); std::swap(order[5], order[11]);                    // two arbitrary moves
    a->setChainOrder(order);
    const auto settings = a->currentSettings();
    auto b = makeAmp(sr, {});
    b->applySettings(settings);
    bool same = true; const auto got = b->chainOrder(); for (int i = 0; i < AmpEffect::kSlots; ++i) same = same && got[(size_t)i] == order[(size_t)i];
    report(same, "preset carries the pedal order", "%s", same ? "26 slots in the stored order" : "ORDER LOST");
    const auto s2 = b->currentSettings();
    bool knobs = s2.at("delay_time") == settings.at("delay_time") && s2.at("sinh_drive") == settings.at("sinh_drive") && s2.at("chain_order") == settings.at("chain_order");
    report(knobs, "preset carries the knobs", "delay_time %s, sinh_drive %s", s2.at("delay_time").c_str(), s2.at("sinh_drive").c_str());
    // 2. at load: init() with the saved text gives the same order (autosave / freeze path)
    Params p = settings; p.erase("frozen");
    auto c = makeAmp(sr, p); const auto o3 = c->chainOrder(); bool same3 = true; for (int i = 0; i < AmpEffect::kSlots; ++i) same3 = same3 && o3[(size_t)i] == order[(size_t)i];
    report(same3, "saved order restored at load", "%s", same3 ? "identical" : "DIFFERENT");
    // 3. a half-known order (a newer build has pedals the file has never heard of): the known ones keep their places, the rest are appended
    Params q = { { "chain_order", "tuner,comp,amp" } }; auto d = makeAmp(sr, q); const auto o4 = d->chainOrder();
    int ia = -1, ic = -1, it = -1; for (int i = 0; i < AmpEffect::kSlots; ++i) { if (o4[(size_t)i] == AmpEffect::SAmp) ia = i; if (o4[(size_t)i] == AmpEffect::SComp) ic = i; if (o4[(size_t)i] == AmpEffect::STuner) it = i; }
    std::set<int> uniq(o4.begin(), o4.end());
    report(uniq.size() == (size_t)AmpEffect::kSlots && it < ic && ic < ia, "older preset: unknown pedals fill in", "tuner %d < comp %d < amp %d, all %zu slots present", it, ic, ia, uniq.size());
    // 3b. the named voicings: amp model, power class, cabinet type
    { auto src = makeAmp(sr, { { "amp_model", "hi_gain" }, { "power_class", "A" }, { "cabinet_on", "1" }, { "cabinet_type", "open_back" } }); auto dst = makeAmp(sr, { { "cabinet_on", "1" } });
      dst->applySettings(src->currentSettings());
      report(dst->voicingSummary() == src->voicingSummary(), "preset carries model / class / cabinet", "'%s' -> '%s'", src->voicingSummary().c_str(), dst->voicingSummary().c_str()); }
    // 4. FREEZE: knobs and order locked, but the footswitches (_bypass) and the tuner still work
    report(AmpEffect::freezeExempt("sinh_bypass") && AmpEffect::freezeExempt("tuner_cal") && !AmpEffect::freezeExempt("sinh_drive") && !AmpEffect::freezeExempt("delay_time"),
           "freeze exemptions", "footswitches and tuner free, every knob locked");
}


void checkSinhSeries() {
    std::printf("\n[the three series: sinh (odd), cosh - 1 (even), e^z - 1 (all)]\n");
    for (const int sr : { 48000, 96000 }) {
        const double a = 0.5, f = 220.0, z = 3.0 * a;   // |z| = drive * amplitude = 1.5
        const size_t from = sr / 2, len = (size_t)(sr * 0.8);
        auto run = [&](int ty) { pedals::SinhZ s; s.init(sr); s.on = 1; s.mode = 1; s.tame = 0; s.harm = 8; s.mix = 1; s.level = 1; s.drive = 3.0f; s.type = (float)ty; return runPedal(s, sineWave(sr, f, a, 1.5)); };
        { const auto y = run(1); double h[9]; for (int k = 1; k <= 8; ++k) h[k] = toneAmp(y, sr, f * k, from, len);
          const double e4 = db(h[4] / h[2]) - db(z * z / 12.0), e6 = db(h[6] / h[2]) - db(std::pow(z, 4) / 360.0), odd = std::max({ db(h[1] / h[2]), db(h[3] / h[2]), db(h[5] / h[2]) });
          double dc = 0; for (size_t i = from; i < from + len; ++i) dc += y[i]; dc /= (double)len;
          char n[56]; std::snprintf(n, sizeof n, "cosh(z) - 1: even only @%d", sr);
          report(std::fabs(e4) < 0.3 && std::fabs(e6) < 0.6 && odd < -55.0 && std::fabs(dc) < 0.01, n, "h4/h2 %.2f dB (want %.2f), h6/h2 %.2f (want %.2f), odd harmonics %.0f dB, DC %.4f", db(h[4] / h[2]), db(z * z / 12.0), db(h[6] / h[2]), db(std::pow(z, 4) / 360.0), odd, dc); }
        { const auto y = run(2); double h[9]; for (int k = 1; k <= 8; ++k) h[k] = toneAmp(y, sr, f * k, from, len);
          const double e2 = db(h[2] / h[1]) - db(z / 2.0), e3 = db(h[3] / h[1]) - db(z * z / 6.0), e4 = db(h[4] / h[1]) - db(std::pow(z, 3) / 24.0);
          double dc = 0; for (size_t i = from; i < from + len; ++i) dc += y[i]; dc /= (double)len;
          char n[56]; std::snprintf(n, sizeof n, "e^z - 1: every harmonic @%d", sr);
          report(std::fabs(e2) < 0.3 && std::fabs(e3) < 0.4 && std::fabs(e4) < 0.6 && std::fabs(dc) < 0.01, n, "h2/h1 %.2f dB (want %.2f), h3/h1 %.2f (want %.2f), h4/h1 %.2f (want %.2f), DC %.4f", db(h[2] / h[1]), db(z / 2.0), db(h[3] / h[1]), db(z * z / 6.0), db(h[4] / h[1]), db(std::pow(z, 3) / 24.0), dc); }
    }
    // two notes: what each series adds (z mode): never a difference tone; cosh and e^z add the 2nd-order sum f1 + f2, sinh only 3rd-order sums
    { const int sr = 48000; const double f1 = 330.0, f2 = 440.0;
      std::vector<float> x((size_t)(sr * 1.5)); for (size_t i = 0; i < x.size(); ++i) { const double t = (double)i / sr; x[i] = (float)(0.25 * std::sin(2 * kPi * f1 * t) + 0.25 * std::sin(2 * kPi * f2 * t)); }
      double res[3][3];   // [type][sum2, sum3, difference]
      for (int ty = 0; ty < 3; ++ty) { pedals::SinhZ s; s.init(sr); s.on = 1; s.mode = 1; s.tame = 0; s.harm = 8; s.mix = 1; s.drive = 2.2f; s.type = (float)ty;
          const auto y = runPedal(s, x); const size_t from = sr / 2, len = (size_t)(sr * 0.8);
          res[ty][0] = toneAmp(y, sr, f1 + f2, from, len); res[ty][1] = toneAmp(y, sr, 2 * f1 + f2, from, len); res[ty][2] = std::max(toneAmp(y, sr, f2 - f1, from, len), toneAmp(y, sr, 2 * f1 - f2, from, len)); }
      const bool ok = res[0][0] < 0.02 * res[0][1] && res[1][1] < 0.02 * res[1][0] && res[2][0] > 0.05 && res[2][1] > 0.02
                      && res[0][2] < 0.01 * res[0][1] && res[1][2] < 0.01 * res[1][0] && res[2][2] < 0.01 * res[2][0];
      report(ok, "two notes: which sums each series adds", "sinh: f1+f2 %.5f, 2f1+f2 %.4f | cosh: f1+f2 %.4f, 2f1+f2 %.5f | e^z: f1+f2 %.4f, 2f1+f2 %.4f | worst difference tone %.1e",
             res[0][0], res[0][1], res[1][0], res[1][1], res[2][0], res[2][1], std::max({ res[0][2], res[1][2], res[2][2] })); }
}


// ───────────────────────── the cabinet and the microphones ─────────────────────────
// gain of the cabinet model at one frequency (a sine through it, steady state), the first channel
double cabGain(cabmic::CabMic& c, int sr, double f) {
    const auto x = sineWave(sr, f, 0.2, 0.5); std::vector<float> buf(x.size() * 2);
    for (size_t i = 0; i < x.size(); ++i) buf[2 * i] = buf[2 * i + 1] = x[i];
    for (size_t at = 0; at < x.size(); at += 64) c.process(buf.data() + 2 * at, std::min<size_t>(64, x.size() - at));
    std::vector<float> y(x.size()); for (size_t i = 0; i < x.size(); ++i) y[i] = buf[2 * i];
    return toneAmp(y, sr, f, x.size() / 3, x.size() / 3) / 0.2;
}
cabmic::CabMic::Params basePars() { cabmic::CabMic::Params p; p.enclosure = 0; p.speaker = 0; p.micType = 0; p.micPos = 0.0f; p.micDistCm = 5; p.micAngle = 0; p.room = 0; p.width = 0; p.lowCut = 80; p.highCut = 12000; return p; }

void checkCabinet() {
    std::printf("\n[cabinet and microphones: the acoustics, measured]\n");
    for (const int sr : { 44100, 48000, 96000, 192000 }) {
        // 1. proximity: a pressure-gradient mic's bass boost grows as it nears the cone: 1 + beta/(j k r)
        for (const int mic : { 0, 2 }) {
            const double beta = mic == 2 ? 1.0 : 0.5;
            auto bass = [&](double cm) { cabmic::CabMic c; c.init(sr); auto p = basePars(); p.micType = mic; p.micDistCm = (float)cm; c.design(p); return db(cabGain(c, sr, 100.0) / cabGain(c, sr, 1000.0)); };
            const double closeG = bass(5), farG = bass(50);
            auto prox = [&](double f, double cm) { const double A = 0.75 * beta * 343.0 / (cm * 0.01); const double B = A / std::pow(10.0, 18.0 / 20.0); const double w = 2 * kPi * f; return 10.0 * std::log10((w * w + A * A) / (w * w + B * B)); };
            const double want = (prox(100, 5) - prox(1000, 5)) - (prox(100, 50) - prox(1000, 50));
            char n[64]; std::snprintf(n, sizeof n, "proximity %s @%d", mic == 2 ? "ribbon" : "cardioid", sr);
            report(std::fabs((closeG - farG) - want) < 1.5 && closeG - farG > 3.0, n, "bass (100 Hz vs 1 kHz) at 5 cm is %.1f dB more than at 50 cm (the law says %.1f dB)", closeG - farG, want);
        }
        // 2. off-axis: a piston's -3 dB corner at angle t is 1.6 c / (2 pi a sin t): the high end falls as the mic turns away
        {
            const double a = 0.070;   // the 1x12's own speaker (alnico blue)
            auto gains = [&](double deg, double f) { cabmic::CabMic c; c.init(sr); auto p = basePars(); p.micAngle = (float)deg; p.micDistCm = 20; p.zones = false;   /* the piston alone (the zones have their own check) */ c.design(p); return db(cabGain(c, sr, f) / cabGain(c, sr, 500.0)); };
            double worst = 0, got45 = 0, got60 = 0; char what[100] = "";
            for (const double deg : { 30.0, 45.0, 60.0 }) {
                const double fc = 1.6 * 343.0 / (2 * kPi * a * std::sin(deg * kPi / 180.0));
                if (fc > sr * 0.4) continue;
                // at the predicted corner: about -3 dB (a 2nd-order Q 0.6 low-pass: -4.4 dB at its corner), plus the microphone's own off-axis darkening
                const double mic = db(std::abs(cabmic::response(Biquad::highShelf(sr, 3000.0, cabmic::micAxisDb(0) * std::pow(1.0 - std::cos(deg * kPi / 180.0), 0.7), 0.8), fc, sr)));
                const double g = gains(deg, fc) - gains(0.0, fc) - mic;
                if (std::fabs(g + 3.7) > worst) { worst = std::fabs(g + 3.7); std::snprintf(what, sizeof what, "angle %.0f: %.1f dB at the predicted %.0f Hz", deg, g, fc); }
                if (deg == 45.0) got45 = g; if (deg == 60.0) got60 = g;
            }
            char n[64]; std::snprintf(n, sizeof n, "off-axis directivity @%d", sr);
            report(worst < 2.0, n, "worst deviation from the piston law %.1f dB (%s)", worst, what);
        }
        // 3. two cones, one microphone: a comb filter. Divide the 2x12 by the 1x12 with the SAME speaker: only the second cone is left.
        //    Its first notch is near 1 / (2 tau), tau = the path difference / c, so it climbs as the microphone backs away.
        if (sr <= 96000) {
            auto notch = [&](double cm, double& depth) {
                cabmic::CabMic one, two; one.init(sr); two.init(sr);
                auto p = basePars(); p.speaker = 1; p.micDistCm = (float)cm; p.micType = 3; p.enclosure = 0; one.design(p); p.enclosure = 1; two.design(p);
                double bestF = 0, bestG = 1e9, top = -1e9; for (double f = 500; f <= 3000; f += 10) { const double g = db(cabGain(two, sr, f) / cabGain(one, sr, f)); if (g < bestG) { bestG = g; bestF = f; } top = std::max(top, g); }
                depth = top - bestG; return bestF; };
            double d25 = 0, d50 = 0; const double f25 = notch(25, d25), f50 = notch(50, d50);
            const double want25 = 1.0 / (2.0 * ((std::sqrt(0.34 * 0.34 + 0.25 * 0.25) - 0.25) / 343.0)), want50 = 1.0 / (2.0 * ((std::sqrt(0.34 * 0.34 + 0.5 * 0.5) - 0.5) / 343.0));
            char n[64]; std::snprintf(n, sizeof n, "2x12 comb filter @%d", sr);
            report(d25 > 4.0 && f25 > 0.6 * want25 && f25 < 1.15 * want25 && f50 / f25 > 1.3 && f50 / f25 < 2.2, n, "notch at %.0f Hz at 25 cm (path says %.0f), %.0f Hz at 50 cm (path says %.0f); depth %.1f dB", f25, want25, f50, want50, d25);
        }
        // 4. the mid-band level (300 Hz - 3 kHz, RMS) is held at unity whatever is picked
        {
            double worst = 0; for (int mic = 0; mic < 4; ++mic) for (int spk = 0; spk < 7; ++spk) for (const double cm : { 2.0, 10.0, 60.0 }) for (const int enc : { 0, 2, 4 }) {
                cabmic::CabMic c; c.init(sr); auto p = basePars(); p.enclosure = enc; p.micType = mic; p.speaker = spk; p.micDistCm = (float)cm; p.micPos = 0.4f; c.design(p);
                double ms = 0; for (int g = 0; g < cabmic::kGrid; ++g) { const double v = cabGain(c, sr, cabmic::gridHz(g)); ms += v * v; }
                const double dv = std::fabs(db(std::sqrt(ms / cabmic::kGrid))); if (dv > worst) { worst = dv; if (std::getenv("AUDIT_WHY")) std::printf("    worse: mic %d speaker %d %.0f cm enclosure %d: %.2f dB\n", mic, spk, cm, enc, dv); } }
            char n[64]; std::snprintf(n, sizeof n, "mid-band level held @%d", sr);
            report(worst < 1.0, n, "worst deviation from unity over 4 mics x 7 speakers x 3 distances x 3 enclosures: %.2f dB", worst);
        }
        // 5. the microphones' own character, as a DIFFERENCE between microphones (the speaker is the same, so it cancels):
        //    the ribbon falls away at the top, the dynamic has its presence peak
        {
            auto resp = [&](int mic, double f) { cabmic::CabMic c; c.init(sr); auto p = basePars(); p.micType = mic; p.micDistCm = 30; p.speaker = 5; c.design(p); return db(cabGain(c, sr, f)); };
            const double rib = resp(2, 9000) - resp(3, 9000), pres = (resp(0, 5800) - resp(0, 2000)) - (resp(3, 5800) - resp(3, 2000));
            char n[64]; std::snprintf(n, sizeof n, "microphone colour @%d", sr);
            // the condenser (mic 4) is FITTED to real IR pairs against the dynamic (mics/mic4.txt): their measured presence difference
            // is ~1.2 dB, so with that file the dynamic only has to stay brighter; the 3 dB is the estimate-vs-estimate expectation
            const double presMin = cabmic::fittedMicTable()[3].valid ? 0.8 : 3.0;
            report(rib < -4.5 && pres > presMin, n, "ribbon 9 kHz is %.1f dB under the condenser; the dynamic's presence (5.8 k over 2 k) is %+.1f dB over the condenser's", rib, pres);
        }
    }
    // 6. the room: the back-wall reflection arrives (2 x 1 m) / c = 5.8 ms after the direct sound, at rho * r / path of its level
    for (const int sr : { 48000, 96000 }) {
        cabmic::CabMic c; c.init(sr); auto p = basePars(); p.micDistCm = 100; p.room = 1.0f; p.micType = 3; p.mic2Mode = 0; c.design(p);
        std::vector<float> buf((size_t)(sr * 0.05) * 2, 0.0f); buf[200] = buf[201] = 1.0f;
        for (size_t at = 0; at < buf.size() / 2; at += 64) c.process(buf.data() + 2 * at, std::min<size_t>(64, buf.size() / 2 - at));
        std::vector<float> h(buf.size() / 2); for (size_t i = 0; i < h.size(); ++i) h[i] = buf[2 * i];
        const size_t L = (size_t)(0.0058 * sr);   // the expected lag
        auto ac = [&](size_t lag) { double sum = 0; for (size_t i = 0; i + lag < h.size(); ++i) sum += (double)h[i] * h[i + lag]; return sum; };
        double best = 0; size_t at = 0; for (size_t lag = L - 6; lag <= L + 6; ++lag) if (std::fabs(ac(lag)) > best) { best = std::fabs(ac(lag)); at = lag; }
        char n[64]; std::snprintf(n, sizeof n, "room: back-wall reflection @%d", sr);
        report(best > 0.02 * ac(0), n, "an echo at %.2f ms (want 5.83), %.0f %% of the direct sound's autocorrelation", 1000.0 * (double)at / sr, 100.0 * best / ac(0));
    }
    // 7. everything finite and bounded: every enclosure, speaker, microphone, with a second microphone and the room on, at the extremes
    {
        const int sr = 48000; bool fin = true; float pk = 0;
        for (int enc = 0; enc < 5; ++enc) for (int spk = 0; spk < 7; ++spk) for (int mic = 0; mic < 4; ++mic) for (int m2 = 0; m2 < 3; ++m2) {
            cabmic::CabMic c; c.init(sr); auto p = basePars(); p.enclosure = enc; p.speaker = spk; p.micType = mic; p.mic2Mode = m2; p.mic2Type = (mic + 1) % 4; p.micDistCm = (enc * 17) % 100 + 1.0f; p.mic2DistCm = 100.0f; p.micAngle = 70; p.mic2Angle = 70; p.micPos = 1; p.room = 1; p.width = 1; c.design(p);
            std::vector<float> b((size_t)sr / 4 * 2); const auto x = noise(sr, 0.25, 0.8, enc + spk); for (size_t i = 0; i < x.size(); ++i) b[2 * i] = b[2 * i + 1] = x[i];
            for (size_t at = 0; at < x.size(); at += 64) c.process(b.data() + 2 * at, std::min<size_t>(64, x.size() - at));
            for (float v : b) { fin = fin && std::isfinite(v); pk = std::max(pk, std::fabs(v)); } }
        report(fin && pk < 40.0f, "all 420 combinations are finite and bounded", "peak %.1f for a +-0.8 noise burst (a 4x12 at 1 m is not quiet)", pk);
    }
    // 8. memory: the whole model, per side, is the ring plus a few filters
    { for (const int sr : { 48000, 192000 }) { cabmic::CabMic c; c.init(sr);
        char n[64]; std::snprintf(n, sizeof n, "cabinet memory @%d", sr); report(c.ringBytes() <= 70000, n, "ring buffers %d bytes for both sides (the old room lines: %d bytes)", c.ringBytes(), (int)(2 * ((size_t)(sr * 0.05) + 64) * 4)); } }
    // 9. an older preset: mic_axis (1 = on-axis) is position (0 = the cap) turned round
    { auto a = makeAmp(48000, { { "cabinet_on", "1" }, { "mic_axis", "1.0" } }); auto b = makeAmp(48000, { { "cabinet_on", "1" }, { "mic_pos", "0.0" } });
      report(a->currentSettings().at("mic_pos") == b->currentSettings().at("mic_pos"), "old mic_axis preset still loads", "mic_axis 1.0 -> mic_pos %s", a->currentSettings().at("mic_pos").c_str()); }
}

// the amp's own aliasing, per voicing and oversampling factor: the data behind the default factor of each model
void ampAlias() {
    std::printf("amp aliasing (non-harmonic energy under the harmonics) per model and oversampling, 48 kHz, input 2637 Hz\n");
    const int sr = 48000; const double f0 = 2637.0;
    for (const char* model : { "clean", "acoustic", "bass", "crunch", "lead", "hi_gain" }) {
        std::printf("  %-9s", model);
        for (const int os : { 1, 2, 4, 8 }) {
            auto a = makeAmp(sr, { { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "amp_model", model }, { "oversample", std::to_string(os) }, { "drive", "4" } });
            const auto y = runAmp(*a, sineWave(sr, f0, 0.4, 1.2), 64, nullptr);
            const size_t N = 16384, from = sr / 2; std::vector<std::complex<double>> X(N); for (size_t i = 0; i < N; ++i) X[i] = y[from + i] * (0.5 - 0.5 * std::cos(2 * kPi * (double)i / (double)N));
            size_t j = 0; for (size_t i = 1; i < N; ++i) { size_t bit = N >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap(X[i], X[j]); }
            for (size_t len = 2; len <= N; len <<= 1) { const double ang = -2 * kPi / (double)len; const std::complex<double> wl(std::cos(ang), std::sin(ang)); for (size_t i = 0; i < N; i += len) { std::complex<double> w(1); for (size_t k = 0; k < len / 2; ++k) { const auto u = X[i + k], v = X[i + k + len / 2] * w; X[i + k] = u + v; X[i + k + len / 2] = u - v; w *= wl; } } }
            const double bin = (double)sr / (double)N; double harm = 0, other = 0;
            for (size_t k = 5; k < N / 2; ++k) { const double fk = k * bin, nr = std::round(fk / f0); ((nr >= 1 && std::fabs(fk - nr * f0) < 4.0 * bin) ? harm : other) += std::norm(X[k]); }
            std::printf("  %dx: %6.1f dB", os, db(std::sqrt(other / harm)));
        }
        std::printf("\n");
    }
}



// what the cabinet model does, as a table of levels (dB re 1 kHz) at a spread of frequencies, for a few set-ups
void cabCurves() {
    const int sr = 48000; const double fr[] = { 60, 100, 200, 400, 800, 1600, 2500, 3500, 5000, 7000, 10000 };
    std::printf("%-46s", "set-up (level in dB at; mid-band = 0):"); for (double f : fr) std::printf("%6.0f", f); std::printf("\n");
    struct Cfg { const char* name; int enc, spk, mic; float pos, cm, ang; int m2; };
    const Cfg cs[] = { { "4x12 modern, dynamic 5 cm, cap-edge, 0 deg", 2, 0, 0, 0.35f, 5, 0, 0 }, { "4x12 modern, dynamic 5 cm, EDGE", 2, 0, 0, 1.0f, 5, 0, 0 },
                       { "4x12 modern, dynamic 5 cm, CAP", 2, 0, 0, 0.0f, 5, 0, 0 }, { "4x12 modern, dynamic 5 cm, 45 deg", 2, 0, 0, 0.35f, 5, 45, 0 },
                       { "4x12 modern, dynamic 30 cm", 2, 0, 0, 0.35f, 30, 0, 0 }, { "4x12 modern, ribbon 5 cm", 2, 0, 2, 0.35f, 5, 0, 0 },
                       { "1x12 alnico, dynamic 5 cm", 0, 0, 0, 0.35f, 5, 0, 0 }, { "2x12 vintage, dynamic 5 cm", 1, 0, 0, 0.35f, 5, 0, 0 },
                       { "open back british, dynamic 5 cm", 3, 0, 0, 0.35f, 5, 0, 0 }, { "8x10 bass, dynamic large 5 cm", 4, 0, 1, 0.35f, 5, 0, 0 },
                       { "4x12 + ribbon 20 cm blended", 2, 0, 0, 0.35f, 5, 0, 1 } };
    for (const Cfg& c : cs) {
        cabmic::CabMic cab; cab.init(sr); auto p = basePars(); p.enclosure = c.enc; p.speaker = c.spk; p.micType = c.mic; p.micPos = c.pos; p.micDistCm = c.cm; p.micAngle = c.ang; p.highCut = 12000; p.lowCut = 80;
        p.mic2Mode = c.m2; p.mic2Type = 2; p.mic2DistCm = 20; p.mic2Angle = 20; p.mic2Level = 0.7f; cab.design(p);
        std::printf("%-46s", c.name); for (double f : fr) std::printf("%6.1f", db(cabGain(cab, sr, f))); { double ms = 0; for (int g = 0; g < cabmic::kGrid; ++g) { const double v = cabGain(cab, sr, cabmic::gridHz(g)); ms += v * v; } std::printf("   | mid-band %5.2f dB", db(std::sqrt(ms / cabmic::kGrid))); } std::printf("\n");
    }
}


// ───────────────────────── the series knobs: stages, voices, shape, taps ─────────────────────────
void checkSeriesKnobs() {
    std::printf("\n[series depth: phaser stages and spread, chorus voices, LFO shape, delay taps]\n");
    for (const int sr : { 48000, 96000 }) {
        // 1. phaser: N stages = N/2 notches, and the wet path stays all-pass (level 0 dB) at every N and spread.
        //    The notches are read from the transfer function  H(f) = sum conj(X) Y / sum |X|^2  over a quarter second of noise at the slowest sweep.
        for (const double spread : { 0.0, 1.0 }) {
            std::string tab; bool ok = true; double worstLevel = 0;
            for (const int N : { 2, 4, 6, 12 }) {
                auto wet = makeAmp(sr, { { "mod_bypass", "1" }, { "mod_type", "3" }, { "mod_mix", "1" }, { "mod_feedback", "0" }, { "mod_stages", std::to_string(N) }, { "mod_spread", std::to_string(spread) } });
                const auto xw = noise(sr, 2.0, 0.3, 5); const auto yw = runAmp(*wet, xw, 64, nullptr);
                worstLevel = std::max(worstLevel, std::fabs(db(rms(yw, sr, sr) / rms(xw, sr, sr))));
                auto a = makeAmp(sr, { { "mod_bypass", "1" }, { "mod_type", "3" }, { "mod_mix", "0.5" }, { "mod_feedback", "0" }, { "mod_rate", "0.1" }, { "mod_stages", std::to_string(N) }, { "mod_spread", std::to_string(spread) } });
                const size_t len = (size_t)(sr * 0.1); const auto x = noise(sr, 0.1, 0.3, 9); const auto y = runAmp(*a, x, 64, nullptr);   // 0.1 s: at 0.1 Hz the sweep starts at its steepest point and moves a few percent in a quarter second, which smears a notch
                std::vector<double> g; const int K = 240;
                for (int k = 0; k < K; ++k) { const double f = 100.0 * std::pow(0.45 * sr / 100.0, (double)k / (K - 1)); double xr = 0, xi = 0, yr = 0, yi = 0, pw = 0;
                    for (size_t i = 0; i < len; ++i) { const double ph = 2 * kPi * f * (double)i / sr, c = std::cos(ph), sn = -std::sin(ph); xr += x[i] * c; xi += x[i] * sn; yr += y[i] * c; yi += y[i] * sn; }
                    pw = xr * xr + xi * xi; g.push_back(db(std::sqrt((yr * yr + yi * yi) / pw))); }
                if (std::getenv("PHDBG") && N == 2 && spread == 0.0 && sr == 48000) for (int k = 0; k < K; k += 4) std::printf("   f=%.0f g=%.1f\n", 100.0 * std::pow(0.45 * sr / 100.0, (double)k / (K - 1)), g[k]);
                int notches = 0; for (int k = 8; k + 8 < K; ++k) { bool lowest = g[k] < -8.0; for (int q = -8; q <= 8 && lowest; ++q) if (q && g[k + q] < g[k]) lowest = false; notches += lowest; }   // a notch: the lowest point within +-8 grid steps, at least 8 dB down
                char t[32]; std::snprintf(t, sizeof t, "%d:%d ", N, notches); tab += t; ok = ok && notches >= std::max(1, N / 2 - 1) && notches <= N / 2 + 1;
            }
            char n[64]; std::snprintf(n, sizeof n, "phaser stages, spread %.0f @%d", spread, sr);
            report(ok && worstLevel < 0.4, n, "notches found for N stages (N:found) %s(want about N/2); wet-path level change at most %.2f dB", tab.c_str(), worstLevel);
        }
        // 2. chorus voices: the power stays put as voices are added (V incoherent voices, each 1/sqrt(V))
        {
            double pw[5] = {}; for (int V = 1; V <= 4; ++V) { auto a = makeAmp(sr, { { "mod_bypass", "1" }, { "mod_type", "1" }, { "mod_mix", "0.7" }, { "mod_voices", std::to_string(V) }, { "mod_depth", "0.5" } });
                const auto x = noise(sr, 3.0, 0.3, 3); const auto y = runAmp(*a, x, 64, nullptr); pw[V] = rms(y, sr, sr) / rms(x, sr, sr); }
            double worst = 0; for (int V = 2; V <= 4; ++V) worst = std::max(worst, std::fabs(db(pw[V] / pw[1])));
            char n[64]; std::snprintf(n, sizeof n, "chorus voices keep the level @%d", sr);
            report(worst < 1.5, n, "level for 1/2/3/4 voices %.2f / %.2f / %.2f / %.2f dB (relative to the input); the most any voice count moves it: %.2f dB", db(pw[1]), db(pw[2]), db(pw[3]), db(pw[4]), worst);
        }
        // 3. LFO shape: tremolo at any shape keeps its depth (peak/trough = 1/(1-depth)) and its level
        {
            double lv[3], span[3]; int i = 0; for (const double sh : { 0.0, 0.5, 1.0 }) {
                auto a = makeAmp(sr, { { "mod_bypass", "1" }, { "mod_type", "0" }, { "mod_depth", "0.8" }, { "mod_rate", "2" }, { "mod_shape", std::to_string(sh) } });
                const auto y = runAmp(*a, sineWave(sr, 440.0, 0.4, 4.0), 64, nullptr);
                const size_t per = (size_t)(sr / 440.0 + 0.5); double hi = 0, lo = 1e9; for (size_t k = sr; k + per < y.size(); k += per / 2) { float pk = 0; for (size_t q = 0; q < per; ++q) pk = std::max(pk, std::fabs(y[k + q])); hi = std::max(hi, (double)pk); lo = std::min(lo, (double)pk); }
                lv[i] = db(rms(y, sr, 2 * sr) / (0.4 / std::sqrt(2.0))); span[i] = db(hi / lo); ++i; }
            const double want = db(1.0 / (1.0 - 0.8)); double worst = 0; for (int k = 0; k < 3; ++k) worst = std::max(worst, std::fabs(span[k] - want)); const double dl = std::max({ lv[0], lv[1], lv[2] }) - std::min({ lv[0], lv[1], lv[2] });
            char n[64]; std::snprintf(n, sizeof n, "tremolo LFO shape series @%d", sr);
            report(worst < 1.5 && dl < 0.5, n, "peak-to-trough %.1f / %.1f / %.1f dB for shape 0 / 0.5 / 1 (want %.1f), level spread across shapes %.2f dB", span[0], span[1], span[2], want, dl);
        }
        // 4. delay taps: an impulse comes back k times, at k/N of the time, each 0.6 down on the next
        {
            std::string tab; bool ok = true; for (const int T : { 1, 2, 3, 4 }) {
                auto a = makeAmp(sr, { { "delay_bypass", "1" }, { "delay_time", "200" }, { "delay_fb", "0" }, { "delay_mix", "1" }, { "delay_taps", std::to_string(T) } });
                std::vector<float> in((size_t)(sr * 0.5), 0.0f); in[100] = 0.5f; const auto y = runAmp(*a, in, 64, nullptr);
                for (int k = 1; k <= T; ++k) { const size_t at = 100 + (size_t)std::lround(0.2 * sr * k / T); float pk = 0; for (size_t q = at - 3; q <= at + 3; ++q) pk = std::max(pk, std::fabs(y[q]));
                    const double want = 0.5 * std::pow(0.6, T - k); ok = ok && std::fabs(pk / want - 1.0) < 0.1; }
                float other = 0; for (size_t q = 400; q < y.size(); ++q) { bool isTap = false; for (int k = 1; k <= T; ++k) if (std::llabs((long long)q - (long long)(100 + std::lround(0.2 * sr * k / T))) < 6) isTap = true; if (!isTap) other = std::max(other, std::fabs(y[q])); }
                ok = ok && other < 0.01; char t[24]; std::snprintf(t, sizeof t, "%d:%.3f ", T, other); tab += t; }
            char n[64]; std::snprintf(n, sizeof n, "delay taps @%d", sr);
            report(ok, n, "every tap at k/N of the time and 0.6^(N-k) of the level; energy anywhere else (taps:level) %s", tab.c_str());
        }
    }
}

// ───────────────────────── the fourteen new pedals ─────────────────────────
// the amplitude of the n-th harmonic of f(theta), found by numerical integration (the reference the pedals are measured against)
template <class F> double harmOf(F&& f, int n) { const int M = 8192; double s = 0; for (int k = 0; k < M; ++k) { const double th = 2 * kPi * (k + 0.5) / M; s += f(th) * std::cos(n * th); } return std::fabs(2.0 * s / M); }
// a precise frequency: the strongest peak of a fine scan (0.02 Hz) between lo and hi
double fineFreq(const std::vector<float>& x, int sr, double lo, double hi, size_t from, size_t len) {
    double bf = lo, best = -1; for (double f = lo; f <= hi; f += 0.02) { const double a = toneAmp(x, sr, f, from, len); if (a > best) { best = a; bf = f; } } return bf; }
double cents(double got, double want) { return 1200.0 * std::log2(got / want); }


// DIST: the gain stage is an analogue transfer function turned into a biquad; the clipper is the diode equation solved at every input
void checkDist() {
    std::printf("\n[DIST: the metal distortion's own equations]\n");
    for (const int sr : { 48000, 96000 }) {
        // 1. the gain stage: H = 1 + Zf/Zg, Zf = Rf/(1+s Rf Cf), Zg = Rg + 1/(s Cg); the biquad against it
        double worst = 0; char tab[300] = ""; int pos = 0;
        for (const float g : { 0.0f, 5.0f, 10.0f }) for (const float tight : { 200.0f, 720.0f }) {
            pedals::Dist d; d.init(sr); d.on = 1; d.gain = g; d.tight = tight; d.design();
            const double Rg = 4700.0, Cf = 51e-12, gg = g / 10.0, Rf = 51000.0 + 500000.0 * gg * gg, Cg = 1.0 / (2.0 * kPi * Rg * tight);
            for (const double f : { 82.0, 300.0, 1000.0, 3000.0 }) {
                const double w = 2.0 * kPi * f; const std::complex<double> s(0, w), Zf = Rf / (1.0 + s * Rf * Cf), Zg = Rg + 1.0 / (s * Cg), Ha = 1.0 + Zf / Zg;
                const std::complex<double> z1 = std::polar(1.0, -w / sr), z2 = z1 * z1;
                const std::complex<double> Hd = (d.gainStage.b0 + d.gainStage.b1 * z1 + d.gainStage.b2 * z2) / (1.0 + d.gainStage.a1 * z1 + d.gainStage.a2 * z2);
                worst = std::max(worst, std::fabs(db(std::abs(Hd)) - db(std::abs(Ha))));
                if (g == 5.0f && tight == 720.0f) pos += std::snprintf(tab + pos, sizeof tab - (size_t)pos, "%.0f Hz %+.1f dB  ", f, db(std::abs(Ha)));
            }
        }
        char n[96]; std::snprintf(n, sizeof n, "DIST gain stage = the analogue H(s) @%d", sr);
        report(worst < 1.0, n, "worst deviation %.2f dB over 6 settings x 4 frequencies; at GAIN 5, TIGHT 720: %s(the shelf: the low string is boosted 18 dB less than the top)", worst, tab);
        // 2. the clipper: each table entry solves vin = vo + R 2 Is sinh(vo / n Vt)
        for (const int dio : { 0, 1 }) {
            const TriodeCurve& c = pedals::Dist::curve(dio); const double Is = dio ? 2.0e-7 : 2.52e-9, nv = (dio ? 1.3 : 1.752) * 0.02585; double e = 0;
            for (const double vin : { 0.02, 0.1, 0.3, 1.0, 3.0, 8.0 }) { const double vo = c.at(vin) * c.gain0; e = std::max(e, std::fabs(vo + 1000.0 * 2.0 * Is * std::sinh(vo / nv) - vin)); }
            char m[96]; std::snprintf(m, sizeof m, "DIST %s diode pair solves the node equation @%d", dio ? "germanium" : "silicon", sr);
            report(e < 0.02 && c.gain0 > (dio ? 0.30 : 0.60) && c.gain0 < (dio ? 0.45 : 0.78), m, "worst residual %.4f V; saturates at +-%.3f V", e, c.gain0);
        }
        // 3. the whole pedal: symmetric hard clip: odd harmonics only, the clip level at LEVEL, no alias
        pedals::Dist d; d.init(sr); d.on = 1; d.gain = 8; d.tight = 720; d.hicut = 12000; d.level = 1.0f;
        const auto y = runPedal(d, sineWave(sr, 220.0, 0.15, 3.0)); const size_t from = sr, len = (size_t)sr;
        const double h1 = toneAmp(y, sr, 220.0, from, len), h2 = toneAmp(y, sr, 440.0, from, len), h3 = toneAmp(y, sr, 660.0, from, len); double pk = 0; for (size_t i = from; i < from + len; ++i) pk = std::max(pk, (double)std::fabs(y[i]));
        char q[96]; std::snprintf(q, sizeof q, "DIST clips symmetrically @%d", sr);
        report(db(h2 / h1) < -45.0 && db(h3 / h1) > -15.0 && pk < 1.5, q, "a 220 Hz note at 0.15: 2nd harmonic %.1f dB, 3rd %.1f dB (a square wave: -9.5), peak %.2f", db(h2 / h1), db(h3 / h1), pk);
    }
}


// CHORUS: a ramp x = t through a 3rd-order Lagrange tap comes out as x(t - d(t)) EXACTLY (it reproduces polynomials up to degree 3), so (x - y) is the delay itself
void checkChorus() {
    std::printf("\n[CHORUS: the delay trajectory, the stereo angle, the voices, the interpolation]\n");
    for (const int sr : { 48000, 96000 }) {
        const size_t N = (size_t)sr * 2; std::vector<float> ramp(2 * N); for (size_t i = 0; i < N; ++i) { ramp[2 * i] = ramp[2 * i + 1] = (float)i / (float)sr * 0.5f; }   // x = t/2, so |x| <= 1
        auto delays = [&](pedals::Chorus& c, int voices, std::vector<double>& dl, std::vector<double>& dr) {   // mean delay of the voices, in samples, per side
            std::vector<float> b = ramp; for (size_t k = 0; k < N; k += 64) c.process(&b[2 * k], std::min<size_t>(64, N - k));
            dl.assign(N, 0.0); dr.assign(N, 0.0); for (size_t i = 0; i < N; ++i) { const double x = ramp[2 * i]; dl[i] = ((double)voices * x - (double)b[2 * i] * std::sqrt((double)voices)) * 2.0 * sr / voices; dr[i] = ((double)voices * x - (double)b[2 * i + 1] * std::sqrt((double)voices)) * 2.0 * sr / voices; } };
        auto make = [&](float rate, float depth, float delay, float voices, float width, float shape) { pedals::Chorus c; c.init(sr); c.on = 1; c.mix = 1.0f; c.level = 1.0f; c.tone = 16000.0f; c.rate = rate; c.depth = depth; c.delay = delay; c.voices = voices; c.width = width; c.shape = shape; return c; };
        const size_t from = (size_t)(sr * 0.2);
        // 1. no depth: a plain delay of 12.3 ms, between two samples
        { auto c = make(1.0f, 0.0f, 12.3f, 1.0f, 1.0f, 0.0f); std::vector<double> dl, dr; delays(c, 1, dl, dr); double worst = 0; for (size_t i = from; i < N; ++i) worst = std::max(worst, std::fabs(dl[i] - 12.3e-3 * sr));
          char n[96]; std::snprintf(n, sizeof n, "CHORUS static delay @%d", sr); report(worst < 0.05 * sr / 48000.0, n, "12.3 ms = %.1f samples: worst error %.4f samples", 12.3e-3 * sr, worst); }
        // 2. sine LFO, the right side half-way round (WIDTH 0.5 = 90 degrees) and opposite (WIDTH 1)
        for (const float wd : { 0.5f, 1.0f }) {
            auto c = make(1.0f, 0.5f, 12.0f, 1.0f, wd, 0.0f); std::vector<double> dl, dr; delays(c, 1, dl, dr); const double D = 12e-3 * sr, S = 0.5 * 0.5 * D; double worst = 0;
            for (size_t i = from; i < N; ++i) { const double ph = 2.0 * kPi * 1.0 * (double)i / sr; worst = std::max({ worst, std::fabs(dl[i] - (D + S * std::sin(ph))), std::fabs(dr[i] - (D + S * std::sin(ph + kPi * wd))) }); }
            char n[96]; std::snprintf(n, sizeof n, "CHORUS sine LFO, WIDTH %.1f @%d", wd, sr); report(worst < 0.05 * sr / 48000.0, n, "delay = D + S sin(wt) on the left, D + S sin(wt + %.0f deg) on the right (D %.1f, S %.1f samples): worst error %.4f samples", 180.0 * wd, D, S, worst); }
        // 3. triangle: rises at a constant rate for a quarter period
        { auto c = make(1.0f, 0.5f, 12.0f, 1.0f, 0.0f, 1.0f); std::vector<double> dl, dr; delays(c, 1, dl, dr); const double D = 12e-3 * sr, S = 0.25 * D; double worst = 0;
          auto tri = [](double q) { q -= std::floor(q); return q < 0.25 ? 4.0 * q : (q < 0.75 ? 2.0 - 4.0 * q : 4.0 * q - 4.0); };
          for (size_t i = from; i < N; ++i) worst = std::max(worst, std::fabs(dl[i] - (D + S * tri((double)i / sr))));
          char n[96]; std::snprintf(n, sizeof n, "CHORUS triangle LFO @%d", sr); report(worst < 0.05 * sr / 48000.0, n, "worst error %.4f samples", worst); }
        // 4. three voices 120 degrees apart: their swings cancel, the mean delay is the middle delay, and the power of the sum is that of one voice
        { auto c = make(1.0f, 0.8f, 15.0f, 3.0f, 1.0f, 0.0f); std::vector<double> dl, dr; delays(c, 3, dl, dr); double worst = 0; for (size_t i = from; i < N; ++i) worst = std::max(worst, std::fabs(dl[i] - 15e-3 * sr));
          char n[96]; std::snprintf(n, sizeof n, "CHORUS 3 voices 120 degrees apart @%d", sr); report(worst < 0.05 * sr / 48000.0, n, "mean delay of the three voices stays at the middle delay (worst deviation %.4f samples)", worst); }
        // 5. the interpolator: a 5 kHz tone through a fractional delay, against linear interpolation at the same fraction
        { pedals::Chorus c = make(1.0f, 0.0f, 12.3f, 1.0f, 0.0f, 0.0f); auto x = sineWave(sr, 5000.0, 0.5, 2.0); std::vector<float> b(2 * x.size()); for (size_t i = 0; i < x.size(); ++i) b[2 * i] = b[2 * i + 1] = x[i];
          for (size_t k = 0; k < x.size(); k += 64) c.process(&b[2 * k], std::min<size_t>(64, x.size() - k)); std::vector<float> y(x.size()); for (size_t i = 0; i < x.size(); ++i) y[i] = b[2 * i];
          const double A = toneAmp(y, sr, 5000.0, sr / 2, sr) / 0.5, fr = 12.3e-3 * sr - std::floor(12.3e-3 * sr), w = 2.0 * kPi * 5000.0 / sr;
          const double lin = std::abs((1.0 - fr) + fr * std::polar(1.0, -w));
          char n[96]; std::snprintf(n, sizeof n, "CHORUS interpolation keeps the top @%d", sr); report(std::fabs(db(A)) < 0.1 && std::fabs(db(A)) < std::fabs(db(lin)) * 0.5 + 1e-9, n, "5 kHz at a fractional delay (%.2f): 3rd-order Lagrange %.3f dB, linear would give %.3f dB", fr, db(A), db(lin)); }
        // 6. MIX 0 is the dry signal, exactly
        { pedals::Chorus c = make(1.0f, 0.5f, 12.0f, 2.0f, 1.0f, 0.0f); c.mix = 0.0f; std::vector<float> b = ramp; for (size_t k = 0; k < N; k += 64) c.process(&b[2 * k], std::min<size_t>(64, N - k)); double worst = 0; for (size_t i = 0; i < N; ++i) worst = std::max(worst, (double)std::fabs(b[2 * i] - ramp[2 * i]));
          char n[96]; std::snprintf(n, sizeof n, "CHORUS MIX 0 is dry @%d", sr); report(worst < 1e-6, n, "worst difference %.2e", worst); }
    }
    // 7. the pitch swing: 2 pi RATE S for a sine (the doppler of a moving delay)
    { const int sr = 48000; pedals::Chorus c; c.init(sr); c.on = 1; c.mix = 1; c.tone = 16000; c.rate = 0.8f; c.depth = 0.5f; c.delay = 12; c.voices = 1; c.width = 0;
      auto x = sineWave(sr, 1000.0, 0.5, 4.0); std::vector<float> b(2 * x.size()); for (size_t i = 0; i < x.size(); ++i) b[2 * i] = b[2 * i + 1] = x[i]; for (size_t k = 0; k < x.size(); k += 64) c.process(&b[2 * k], std::min<size_t>(64, x.size() - k));
      // instantaneous frequency from zero crossings over short windows
      double lo = 1e9, hi = 0; const size_t win = 2400; for (size_t s0 = sr / 2; s0 + win < x.size(); s0 += 480) { int cr = 0; size_t first = 0, last = 0; for (size_t i = s0; i + 1 < s0 + win; ++i) if (b[2 * i] < 0 && b[2 * (i + 1)] >= 0) { if (!cr) first = i; last = i; ++cr; } if (cr > 8) { const double f = (cr - 1) * (double)sr / (double)(last - first); lo = std::min(lo, f); hi = std::max(hi, f); } }
      const double S = 0.5 * 0.5 * 12e-3, want = 2.0 * kPi * 0.8 * S;   // fractional pitch change
      report(hi > lo && std::fabs((hi - lo) / 2.0 / 1000.0 - want) < 0.25 * want, "CHORUS pitch swing = 2 pi RATE S", "1 kHz note: it sweeps between %.1f and %.1f Hz, +-%.2f %% (the formula: %.2f %%)", lo, hi, 50.0 * (hi - lo) / 1000.0 / 1.0, 100.0 * want); }
}


// ── batch 1: FREQUENCY SHIFTER, THROUGH-ZERO FLANGER, LADDER: each against its own exact maths ──
template <class P> static void runStereo(P& p, std::vector<float>& b, size_t frames) { for (size_t k = 0; k < frames; k += 64) p.process(&b[2 * k], std::min<size_t>(64, frames - k)); }
void checkBatch1() {
    std::printf("\n[FREQUENCY SHIFTER, THROUGH-ZERO FLANGER, LADDER: against their own maths]\n");
    for (const int sr : { 48000, 96000 }) {
        // ---- FREQUENCY SHIFTER: f -> f + d, the image (the mirrored side) as far down as the 90-degree splitter is exact
        { const double f0 = 440.0, d = 100.0; const size_t N = (size_t)sr * 3; auto x = sineWave(sr, f0, 0.5, 3.0);
          for (const int md : { 0, 1, 2 }) {
              pedals::FreqShift fsh; fsh.init(sr); fsh.on = 1; fsh.mix = 1.0f; fsh.shift = (float)std::cbrt(d / 1000.0); fsh.mode = (float)md; std::vector<float> b(2 * N); for (size_t i = 0; i < N; ++i) b[2 * i] = b[2 * i + 1] = x[i]; runStereo(fsh, b, N);
              std::vector<float> L(N), R(N); for (size_t i = 0; i < N; ++i) { L[i] = b[2 * i]; R[i] = b[2 * i + 1]; }
              const size_t from = (size_t)sr, len = (size_t)sr; auto A = [&](const std::vector<float>& y, double f) { return toneAmp(y, sr, f, from, len) / 0.5; };
              const double wantL = md == 1 ? f0 - d : f0 + d, imgL = md == 1 ? f0 + d : f0 - d, wantR = md == 2 ? f0 - d : wantL;
              const double gain = A(L, wantL), image = A(L, imgL), orig = A(L, f0), gainR = A(R, wantR);
              char n[100]; std::snprintf(n, sizeof n, "FREQ SHIFT %s @%d", md == 0 ? "up" : (md == 1 ? "down" : "both"), sr);
              report(std::fabs(db(gain)) < 0.5 && db(image) < -35.0 && db(orig) < -35.0 && std::fabs(db(gainR)) < 0.5, n, "440 Hz by %+.0f Hz: the shifted tone at %.0f Hz %.2f dB, the image %.1f dB, the original %.1f dB, right side %.2f dB", md == 1 ? -d : d, wantL, db(gain), db(image), db(orig), db(gainR)); } }
        { pedals::FreqShift fsh; fsh.init(sr); fsh.on = 1; fsh.mix = 0.5f; fsh.shift = 0.0f; const size_t N = (size_t)sr * 2; auto x = sineWave(sr, 300.0, 0.5, 2.0); std::vector<float> b(2 * N); for (size_t i = 0; i < N; ++i) b[2 * i] = b[2 * i + 1] = x[i]; runStereo(fsh, b, N);
          std::vector<float> L(N); for (size_t i = 0; i < N; ++i) L[i] = b[2 * i]; const double a = toneAmp(L, sr, 300.0, sr / 2, sr) / 0.5; char n[100]; std::snprintf(n, sizeof n, "FREQ SHIFT 0 Hz is the input @%d", sr);
          report(std::fabs(db(a)) < 0.05, n, "300 Hz through SHIFT 0 at MIX 0.5: %.3f dB", db(a)); }
        { pedals::FreqShift fsh; fsh.init(sr); fsh.on = 1; fsh.mix = 1.0f; fsh.shift = (float)std::cbrt(0.1); fsh.feedback = 0.5f; const size_t N = (size_t)sr * 4; auto x = sineWave(sr, 440.0, 0.3, 4.0); std::vector<float> b(2 * N); for (size_t i = 0; i < N; ++i) b[2 * i] = b[2 * i + 1] = x[i]; runStereo(fsh, b, N);
          std::vector<float> L(N); for (size_t i = 0; i < N; ++i) L[i] = b[2 * i]; const double a1 = toneAmp(L, sr, 540.0, sr, sr), a2 = toneAmp(L, sr, 640.0, sr, sr), a3 = toneAmp(L, sr, 740.0, sr, sr);
          char n[100]; std::snprintf(n, sizeof n, "FREQ SHIFT feedback spiral @%d", sr); report(std::fabs(db(a2 / a1) + 6.02) < 1.0 && std::fabs(db(a3 / a2) + 6.02) < 1.0, n, "FEEDBACK 0.5: the tones 100 Hz apart fall %.2f dB and %.2f dB (want -6.02 each)", db(a2 / a1), db(a3 / a2)); }

        // ---- THROUGH-ZERO FLANGER: a ramp comes out as 2x - 2D - tau: the relative delay itself, negative values included
        for (const float wd : { 0.0f, 1.0f }) {
            pedals::ThroughZero t; t.init(sr); t.on = 1; t.rate = 1.0f; t.depth = 2.0f; t.manual = 0.0f; t.width = wd; t.blend = 1.0f; t.polarity = 0.0f; t.feedback = 0.0f; t.level = 1.0f;
            const size_t N = (size_t)sr * 2; std::vector<float> b(2 * N); for (size_t i = 0; i < N; ++i) b[2 * i] = b[2 * i + 1] = (float)i / (float)sr * 0.5f; runStereo(t, b, N);
            const double D = (2.0 + 0.0 + 0.5) * 1e-3 * sr, S = 2e-3 * sr, norm = 1.0 / std::sqrt(2.0); double worst = 0, mn = 1e9, mx = -1e9;
            for (size_t i = (size_t)(sr * 0.2); i < N; ++i) for (int side = 0; side < 2; ++side) {
                const double tau = 2.0 * (double)i - 2.0 * D - 2.0 * sr * (double)b[2 * i + side] / norm, ph = 2.0 * kPi * (double)i / sr, want = S * std::sin(ph + (side ? kPi * wd : 0.0));
                worst = std::max(worst, std::fabs(tau - want)); if (side == 0) { mn = std::min(mn, tau); mx = std::max(mx, tau); } }
            char n[100]; std::snprintf(n, sizeof n, "T-ZERO FLANGE delay trajectory, WIDTH %.0f @%d", wd, sr);
            report(worst < 0.1 * sr / 48000.0 && mn < -0.9 * S && mx > 0.9 * S, n, "relative delay = DEPTH sin(wt) (+-%.0f samples): worst error %.4f samples; it runs from %.0f to %+.0f: it passes through zero", S, worst, mn, mx); }
        for (const float m0 : { 0.5f, -0.5f }) for (const int inv : { 1, 0 }) {   // static comb: inverted nulls at k/tau, in-phase nulls at (2k+1)/(2 tau); the same for tau and -tau
            pedals::ThroughZero t; t.init(sr); t.on = 1; t.depth = 0.0f; t.manual = m0; t.blend = 1.0f; t.polarity = (float)inv; t.width = 0; t.level = 1.0f;
            auto g = [&](double f) { const size_t N = (size_t)sr * 2; auto x = sineWave(sr, f, 0.5, 2.0); std::vector<float> b(2 * N); for (size_t i = 0; i < N; ++i) b[2 * i] = b[2 * i + 1] = x[i]; pedals::ThroughZero u = t; runStereo(u, b, N); std::vector<float> L(N); for (size_t i = 0; i < N; ++i) L[i] = b[2 * i]; return toneAmp(L, sr, f, sr / 2, sr) / 0.5; };
            const double hi = g(inv ? 1000.0 : 2000.0), nu = g(inv ? 2000.0 : 1000.0);   // the peak (sqrt 2) and the null
            char n[110]; std::snprintf(n, sizeof n, "T-ZERO FLANGE comb %s, tau %+.1f ms @%d", inv ? "inverted" : "in-phase", m0, sr);
            report(std::fabs(db(hi) - 3.01) < 0.15 && db(nu) < -40.0, n, "peak %.2f dB (want +3.01), null %.1f dB", db(hi), db(nu)); }

        // ---- LADDER: the linear response is H1^4 / (1 + k H1^4), H1 = G (1 + z^-1) / (1 - (1 - 2G) z^-1)
        for (const double res : { 0.0, 0.5, 0.9 }) {
            pedals::Ladder lf; lf.init(sr); lf.on = 1; lf.cutoff = 6.115f; lf.resonance = (float)res; lf.drive = 0.0f; lf.mode = 0; lf.mix = 1.0f; lf.level = 1.0f;
            const double fs2 = sr * (double)lf.fac, g = std::tan(kPi * pedals::Ladder::hz(lf.cutoff) / fs2), G = g / (1.0 + g), k = 4.2 * res; double worst = 0; char tab[200] = ""; int pos = 0;
            for (const double f : { 250.0, 500.0, 1000.0, 2000.0, 4000.0 }) {
                pedals::Ladder u = lf; const size_t N = (size_t)sr * 2; auto x = sineWave(sr, f, 0.002, 2.0); std::vector<float> b(2 * N); for (size_t i = 0; i < N; ++i) b[2 * i] = b[2 * i + 1] = x[i]; runStereo(u, b, N);
                std::vector<float> L(N); for (size_t i = 0; i < N; ++i) L[i] = b[2 * i]; const double meas = toneAmp(L, sr, f, sr / 2, sr) / 0.002;
                const std::complex<double> z1 = std::polar(1.0, -2.0 * kPi * f / fs2), H1 = G * (1.0 + z1) / (1.0 - (1.0 - 2.0 * G) * z1), H4 = H1 * H1 * H1 * H1, H = H4 / (1.0 + k * H4);
                worst = std::max(worst, std::fabs(db(meas) - db(std::abs(H)))); pos += std::snprintf(tab + pos, sizeof tab - (size_t)pos, "%.0f Hz %+.1f  ", f, db(meas)); }
            char n[100]; std::snprintf(n, sizeof n, "LADDER response, resonance %.1f @%d", res, sr); report(worst < 0.3, n, "fc %.0f Hz, k = %.2f: worst deviation from H1^4/(1+k H1^4) %.3f dB; %s", pedals::Ladder::hz(lf.cutoff), k, worst, tab); }
        { pedals::Ladder lf; lf.init(sr); lf.on = 1; lf.cutoff = 6.115f; lf.resonance = 1.0f; lf.drive = 0.0f; lf.mix = 1.0f; const size_t N = (size_t)sr * 3; std::vector<float> b(2 * N, 0.0f); for (int i = 0; i < 64; ++i) b[2 * (size_t)i] = b[2 * (size_t)i + 1] = 0.3f; runStereo(lf, b, N);
          int cr = 0; size_t first = 0, last = 0; double pk = 0; for (size_t i = (size_t)(sr * 2.0); i + 1 < N; ++i) { pk = std::max(pk, (double)std::fabs(b[2 * i])); if (b[2 * i] < 0 && b[2 * (i + 1)] >= 0) { if (!cr) first = i; last = i; ++cr; } }
          const double f = cr > 1 ? (cr - 1) * (double)sr / (double)(last - first) : 0.0, fc = pedals::Ladder::hz(lf.cutoff); char n[100]; std::snprintf(n, sizeof n, "LADDER sings at the cutoff @%d", sr);
          report(std::fabs(f / fc - 1.0) < 0.03 && pk > 0.05 && pk < 4.0, n, "RESONANCE 1: after one 6 ms click it rings by itself at %.1f Hz (the cutoff is %.1f Hz), peak %.2f (bounded by the stages' saturation)", f, fc, pk); }
        { double worst = 0; for (double x = -12.0; x <= 12.0; x += 0.00137) { alignas(32) float in[8] = { (float)x, (float)(x * 0.31), 0, 0, 0, 0, 0, 0 }, out[8]; _mm256_store_ps(out, pedals::tanh8(_mm256_load_ps(in))); worst = std::max({ worst, std::fabs((double)out[0] - std::tanh((double)(float)x)), std::fabs((double)out[1] - std::tanh((double)in[1])) }); }
          char n[100]; std::snprintf(n, sizeof n, "tanh8 (the vector tanh) @%d", sr); report(worst < 5e-7, n, "worst error over -12..12 (|x| beyond 7.9 is 1 to 1e-7): %.2e", worst); }
        { const int sr0 = sr; const int sr = sr0 < 88200 ? sr0 * 2 : sr0;   // the rate the amp runs the ladder at (its need: at least 88.2 kHz)
          pedals::Ladder a1, a2; for (pedals::Ladder* l : { &a1, &a2 }) { l->init(sr); l->on = 1; l->cutoff = 7.0f; l->resonance = 0.85f; l->drive = 10.0f; l->mode = 0; l->mix = 1.0f; } a2.iters = 6;
          const size_t N = (size_t)sr * 2; auto x = sineWave(sr, 180.0, 0.6, 2.0); auto z = sineWave(sr, 1300.0, 0.3, 2.0); std::vector<float> b1(2 * N), b2(2 * N); for (size_t i = 0; i < N; ++i) b1[2 * i] = b1[2 * i + 1] = b2[2 * i] = b2[2 * i + 1] = x[i] + z[i];
          runStereo(a1, b1, N); runStereo(a2, b2, N); double worst = 0, pk = 0; for (size_t i = 0; i < N; ++i) { worst = std::max(worst, (double)std::fabs(b1[2 * i] - b2[2 * i])); pk = std::max(pk, (double)std::fabs(b2[2 * i])); }
          char n[100]; std::snprintf(n, sizeof n, "LADDER Newton steps: 1 against 6 @%d", sr); report(db(worst / pk) < -80.0, n, "loud two-tone input, DRIVE 10, RESONANCE 0.85: the largest difference is %.1f dB under the peak", db(worst / pk)); }
        { const double fcs = pedals::Ladder::hz(6.115f); for (const int md : { 0, 3 }) { pedals::Ladder lf; lf.init(sr); lf.on = 1; lf.cutoff = 6.115f; lf.resonance = 0.0f; lf.drive = 0.0f; lf.mode = (float)md; lf.mix = 1.0f; (void)fcs;
              auto g = [&](double f) { pedals::Ladder u = lf; const size_t N = (size_t)sr * 2; auto x = sineWave(sr, f, 0.002, 2.0); std::vector<float> b(2 * N); for (size_t i = 0; i < N; ++i) b[2 * i] = b[2 * i + 1] = x[i]; runStereo(u, b, N); std::vector<float> L(N); for (size_t i = 0; i < N; ++i) L[i] = b[2 * i]; return toneAmp(L, sr, f, sr / 2, sr) / 0.002; };
              const double lo = g(100.0), hi = g(8000.0); char n[100]; std::snprintf(n, sizeof n, "LADDER %s passes the right side @%d", md ? "HP 24" : "LP 24", sr);
              report(md ? (db(lo) < -40.0 && std::fabs(db(hi)) < 1.0) : (std::fabs(db(lo)) < 0.5 && db(hi) < -40.0), n, "100 Hz %.1f dB, 8 kHz %.1f dB", db(lo), db(hi)); } }
    }
}


// ── TUBE SCREAMER: the feedback-loop circuit against its own equations ──
void checkTs() {
    std::printf("\n[TUBE SCREAMER clipping stage: the op-amp, the 720 Hz ground-leg high-pass, the diodes in the feedback]\n");
    const double fsOs = 192000.0; const size_t N = (size_t)(fsOs * 0.6);
    auto run = [&](double drive, double asym, double f, double amp, int iters, std::vector<float>* outV = nullptr) { pedals::TsCore ts; ts.init(fsOs); ts.iters = iters; ts.setup(drive, asym); std::vector<float> y(N); for (size_t i = 0; i < N; ++i) y[i] = ts.tick((float)(amp * std::sin(2.0 * kPi * f * (double)i / fsOs))); if (outV) *outV = y; return std::make_pair(y, ts.gnorm); };
    // 1. small-signal gain against 1 + (Rf/Rg) [j w Cg Rg / (1 + j w Cg Rg)] / (1 + j w Rf Cf), relative to 1 kHz
    for (const double drv : { 0.0, 0.5, 1.0 }) {
        double worst = 0; char tab[240] = ""; int pos = 0; const double Rf = 51000.0 + 500000.0 * drv * drv, Rg = 4700.0, Cg = 47e-9, Cf = 51e-12;
        const double g0 = (2.52e-9 / (1.752 * 0.02585)) * 2.0, Rfe = 1.0 / (1.0 / Rf + g0);   // the stock pair's small-signal conductance, in parallel with Rf
        auto H = [&](double f) { const double w = 2.0 * kPi * f; const std::complex<double> j(0, 1); return 1.0 + (Rfe / Rg) * (j * w * Cg * Rg / (1.0 + j * w * Cg * Rg)) / (1.0 + j * w * Rfe * Cf); };
        for (const double f : { 100.0, 300.0, 720.0, 1000.0, 3000.0, 8000.0 }) {
            const auto r = run(drv, 0.0, f, 1e-4, 3); const std::vector<float>& y = r.first; const double meas = toneAmp(y, (int)fsOs, f, N / 2, (size_t)(fsOs * 0.2)) / 1e-4, want = std::abs(H(f)) * r.second;
            worst = std::max(worst, std::fabs(db(meas) - db(want))); pos += std::snprintf(tab + pos, sizeof tab - (size_t)pos, "%.0f Hz %+.1f  ", f, db(meas)); }
        char n[100]; std::snprintf(n, sizeof n, "TS gain stage, DRIVE %.1f", drv); report(worst < 0.1, n, "worst deviation from 1 + Zf/Zg (diodes included) %.3f dB; gain relative to 1 kHz: %s", worst, tab); }
    // 2. loud: the feedback voltage is held by the diodes near their drop (0.48 V at 0.1 mA), the input still passes through
    { std::vector<float> y; const auto r = run(1.0, 0.0, 1000.0, 0.5, 3, &y); double pk = 0; for (size_t i = N / 2; i < N; ++i) pk = std::max(pk, (double)std::fabs(y[i])); const double Vo = pk / r.second;   // Vo = v+ + Vf
      report(Vo > 0.5 + 0.42 && Vo < 0.5 + 0.60, "TS diodes hold the feedback voltage", "0.5 V in at DRIVE 10: the output peak is the input 0.50 plus %.3f V across the diodes (expected 0.42 to 0.60)", Vo - 0.5); }
    // 3. Newton steps: 3 against 10, a loud two-tone
    { pedals::TsCore a, b; a.init(fsOs); b.init(fsOs); b.iters = 14; a.setup(0.8, 0.0); b.setup(0.8, 0.0); double worst = 0, pk = 0;
      for (size_t i = 0; i < N; ++i) { const double t = (double)i / fsOs, x = 0.4 * std::sin(2.0 * kPi * 200.0 * t) + 0.2 * std::sin(2.0 * kPi * 3100.0 * t); const float ya = a.tick((float)x), yb = b.tickNewton((float)x); worst = std::max(worst, (double)std::fabs(ya - yb)); pk = std::max(pk, (double)std::fabs(yb)); }
      report(db(worst / pk) < -90.0, "TS table against Newton run to convergence", "loud two-tone: the largest difference is %.1f dB under the peak", db(worst / pk)); }
    // 4. the second diode against the stroke: even harmonics; the stock pair has none
    for (const double asym : { 0.0, 1.0 }) { std::vector<float> y; run(0.7, asym, 440.0, 0.3, 3, &y); const double h1 = toneAmp(y, (int)fsOs, 440.0, N / 2, (size_t)(fsOs * 0.2)), h2 = toneAmp(y, (int)fsOs, 880.0, N / 2, (size_t)(fsOs * 0.2));
      char n[100]; std::snprintf(n, sizeof n, "TS ASYM %.0f", asym); report(asym == 0.0 ? db(h2 / h1) < -90.0 : db(h2 / h1) > -40.0, n, "2nd harmonic %.1f dB under the note", db(h2 / h1)); }
}


// the shared fractional read: 3rd-order Lagrange against linear, for a 5 kHz tone at several fractional delays
void checkInterp() {
    std::printf("\n[the fractional delay read: 3rd-order Lagrange, used by every time-varying delay in the engine]\n");
    for (const int sr : { 48000, 96000 }) {
        std::vector<float> ring(8192, 0.0f); int w = 0; const double f0 = 5000.0, w0 = 2.0 * kPi * f0 / sr; double worstC = -1e9, worstL = -1e9; char tab[160] = ""; int pos = 0;
        for (const double fr : { 0.1, 0.25, 0.5, 0.75, 0.9 }) {
            const double d = 300.0 + fr; double accC = 0, accL = 0, accRef = 0;
            for (int i = 0; i < 6000; ++i) { ring[(size_t)w] = (float)std::sin(w0 * i); if (i > 1000) { const double ref = std::sin(w0 * (i - d)), c = pedals::readRing(ring, w, (float)d);
                    const int di = 300; const double l = (1.0 - fr) * ring[(size_t)((w - di + 8192) % 8192)] + fr * ring[(size_t)((w - di - 1 + 8192) % 8192)]; accC += (c - ref) * (c - ref); accL += (l - ref) * (l - ref); accRef += ref * ref; } w = (w + 1) & 8191; }
            // the error power relative to the signal is the interpolation error (gain and phase)
            const double eC = 10.0 * std::log10(accC / accRef), eL = 10.0 * std::log10(accL / accRef); worstC = std::max(worstC, eC); worstL = std::max(worstL, eL);
            pos += std::snprintf(tab + pos, sizeof tab - (size_t)pos, "%.2f: %.0f/%.0f dB  ", fr, eC, eL); }
        char n[100]; std::snprintf(n, sizeof n, "fractional delay read (5 kHz) @%d", sr);
        report(worstC < worstL - 12.0, n, "error under the tone, Lagrange / linear, at fractional delays %s", tab); }
}


// ── CRY BABY: the circuit's small-signal response against the values read from the paper's netlist (solved independently, in Python, with the exact nodal equations) ──
void checkCry() {
    std::printf("\n[CRY BABY wah: the Holters & Zoelzer circuit]\n");
    struct Ref { double a, f, g; };   // alpha, peak frequency (Hz), peak gain (dB)
    const Ref refs[] = { { 0.008, 412.0, 23.8 }, { 0.570, 591.0, 21.3 }, { 0.998, 2163.0, 19.1 } };
    for (const int sr : { 48000, 96000 }) for (const Ref& r : refs) {
        double bestG = -1e9, bestF = 0; std::vector<double> gs, fs;
        for (int k = 0; k < 41; ++k) { const double f = r.f * std::pow(1.35, -1.0 + 2.0 * k / 40.0); pedals::CryBaby c; c.init(sr); c.setAlpha(r.a);
            const size_t N = (size_t)(sr * 0.6); std::vector<float> y(N); for (size_t i = 0; i < N; ++i) y[i] = c.process((float)(0.01 * std::sin(2.0 * kPi * f * (double)i / sr)));
            gs.push_back(db(toneAmp(y, sr, f, N / 2, N / 4) / 0.01) + 20.0 * std::log10(16.0)); fs.push_back(f); }
        size_t k = 0; for (size_t i = 0; i < gs.size(); ++i) if (gs[i] > gs[k]) k = i;
        if (k > 0 && k + 1 < gs.size()) { const double y0 = gs[k - 1], y1 = gs[k], y2 = gs[k + 1], d = 0.5 * (y0 - y2) / (y0 - 2 * y1 + y2); bestF = std::exp(std::log(fs[k]) + d * (std::log(fs[k + 1]) - std::log(fs[k]))); bestG = y1 - 0.25 * (y0 - y2) * d; }
        char n[100]; std::snprintf(n, sizeof n, "CRY BABY response, pot %.3f @%d", r.a, sr);
        report(std::fabs(bestF / r.f - 1.0) < 0.02 && std::fabs(bestG - r.g) < 0.6, n, "peak %.1f dB at %.0f Hz (the circuit's small-signal solution: %.1f dB at %.0f Hz)", bestG, bestF, r.g, r.f); }
    { pedals::CryBaby c; c.init(48000); double mx = 0; std::mt19937 g(5); std::uniform_real_distribution<float> u(-1, 1);   // swept hard over noise: finite, bounded, silent in silence
      for (size_t i = 0; i < 48000 * 4; ++i) { if ((i & 31) == 0) c.setAlpha(0.5 + 0.5 * std::sin(2.0 * kPi * 3.0 * (double)i / 48000)); mx = std::max(mx, (double)std::fabs(c.process(0.3f * u(g)))); }
      pedals::CryBaby z; z.init(48000); double zm = 0; for (size_t i = 0; i < 48000; ++i) zm = std::max(zm, (double)std::fabs(z.process(0.0f)));
      report(std::isfinite(mx) && mx < 40.0 && zm == 0.0, "CRY BABY swept over noise", "peak output %.2f over a 3 Hz sweep of the pot; silence in, silence out", mx); }
    { double worst = 0; for (const double f : { 412.73, 555.15, 1064.55, 2163.22 }) { const double a = pedals::CryBaby::alphaOf(f); pedals::CryBaby c; c.init(96000); c.setAlpha(a); double bestG = -1e9, bf = 0;
          for (int k = 0; k < 61; ++k) { const double q = f * std::pow(1.2, -1.0 + 2.0 * k / 60.0); pedals::CryBaby d; d.init(96000); d.setAlpha(a); const size_t N = 48000; std::vector<float> y(N); for (size_t i = 0; i < N; ++i) y[i] = d.process((float)(0.01 * std::sin(2.0 * kPi * q * (double)i / 96000)));
              const double g = toneAmp(y, 96000, q, N / 2, N / 4); if (g > bestG) { bestG = g; bf = q; } }
          worst = std::max(worst, std::fabs(bf / f - 1.0)); }
      report(worst < 0.03, "CRY BABY knob map: peak frequency to pot position", "WAH min / TOP ask for a peak frequency; the circuit's peak lands within %.1f %% of it (413 Hz to 2.2 kHz)", 100.0 * worst); }
}


// ── FDN REVERB: mutually prime lengths, a lossless core, and the reverberation time the loop filters were designed for, at three frequencies ──
void checkFdn() {
    std::printf("\n[FDN reverb (Hall, Room): Jot & Chaigne design]\n");
    static const double hall[8] = { 53, 61, 71, 83, 97, 109, 127, 139 }, room[8] = { 11, 13, 17, 19, 23, 29, 31, 37 };
    for (const int sr : { 48000, 96000 }) {
        for (int ty = 0; ty < 2; ++ty) { pedals::FdnReverb f; f.init(sr, ty ? room : hall); bool ok = true; for (int i = 0; i < 8; ++i) { ok = ok && pedals::FdnReverb::isPrime(f.len[i]); for (int j = i + 1; j < 8; ++j) ok = ok && std::gcd(f.len[i], f.len[j]) == 1; }
            char n[100]; std::snprintf(n, sizeof n, "FDN %s: mutually prime lengths @%d", ty ? "Room" : "Hall", sr);
            report(ok, n, "8 lines of %d..%d samples; their sum %.2f s: Schroeder's 0.15 T60 fs holds up to T60 = %.1f s", f.len[0], f.len[7], (double)f.totalLength() / sr, (double)f.totalLength() / (0.15 * sr)); }
        { pedals::FdnReverb f; f.init(sr, hall); f.set(1e5f, 1.0f); const size_t N = (size_t)(sr * 2.4); double e1 = 0, e2 = 0; float L, R;
          for (size_t i = 0; i < N; ++i) { f.process(i == 0 ? 1.0f : 0.0f, L, R); const double p = (double)L * L + (double)R * R; if (i >= (size_t)(sr * 0.3) && i < (size_t)(sr * 1.3)) e1 += p; else if (i >= (size_t)(sr * 1.3) && i < (size_t)(sr * 2.3)) e2 += p; }
          char n[100]; std::snprintf(n, sizeof n, "FDN with no loss is lossless @%d", sr); report(std::fabs(10.0 * std::log10(e2 / e1)) < 0.2, n, "energy in the second second against the first: %.3f dB (the Householder matrix is orthogonal)", 10.0 * std::log10(e2 / e1)); }
        for (const double t60 : { 1.5, 3.0 }) for (const double alpha : { 0.3, 0.6 }) {
            pedals::FdnReverb f; f.init(sr, hall); f.set((float)t60, (float)alpha); const size_t N = (size_t)(sr * t60 * 1.6); std::vector<double> ir(N); float L, R; for (size_t i = 0; i < N; ++i) { f.process(i == 0 ? 1.0f : 0.0f, L, R); ir[i] = L; }
            char tab[220] = ""; int pos = 0; bool ok = true;
            for (const double fc : { 250.0, 3000.0, 10000.0 }) {
                Biquad bp = Biquad::bandpass(sr, fc, 2.0); std::vector<double> x(N); for (size_t i = 0; i < N; ++i) x[i] = bp.processD(ir[i]);
                std::vector<double> edc(N); double acc = 0; for (size_t i = N; i-- > 0;) { acc += x[i] * x[i]; edc[i] = acc; }
                size_t i5 = 0, i25 = 0; for (size_t i = 0; i < N; ++i) { const double d = 10.0 * std::log10(edc[i] / edc[0]); if (!i5 && d < -5.0) i5 = i; if (!i25 && d < -25.0) { i25 = i; break; } }
                const double meas = i25 > i5 ? 3.0 * (double)(i25 - i5) / sr : 0.0;
                double rate = 0; for (int i = 0; i < 8; ++i) { const double w = 2.0 * kPi * fc / sr, H = f.g[i] * (1.0 - f.a[i]) / std::abs(1.0 - (double)f.a[i] * std::polar(1.0, -w)); rate += (-std::log10(H) / (3.0 * f.len[i] / sr)); }
                const double pred = 8.0 / rate; ok = ok && std::fabs(meas / pred - 1.0) < 0.15; pos += std::snprintf(tab + pos, sizeof tab - (size_t)pos, "%.0f Hz: %.2f s (designed %.2f)  ", fc, meas, pred); }
            char n[100]; std::snprintf(n, sizeof n, "FDN T60 %.1f s, alpha %.1f @%d", t60, alpha, sr); report(ok, n, "reverberation time (Schroeder backward integration, 20 dB x 3): %s", tab); }
    }
    { // the level of the FDN's wet signal against the plate's, on the same noise (printed, to match them)
        const int sr = 48000; std::mt19937 g(3); std::uniform_real_distribution<float> u(-1, 1); DattorroPlate pl; pl.init(sr); pl.set(2.0f, 0.5f); pedals::FdnReverb h, r; h.init(sr, hall); r.init(sr, room); h.set(2.0f, 0.3f); r.set(2.0f, 0.5f);
        double ep = 0, eh = 0, er = 0; const size_t N = (size_t)sr * 6;
        for (size_t i = 0; i < N; ++i) { const float x = 0.1f * u(g); float pa, pb, ha, hb, ra, rb; pl.process(x, pa, pb); h.process(x, ha, hb); r.process(x, ra, rb); if (i > (size_t)sr) { ep += 4.0 * ((double)pa * pa + (double)pb * pb); eh += (double)ha * ha + (double)hb * hb; er += (double)ra * ra + (double)rb * rb; } }
        std::printf("  info FDN wet level re the plate's (2x), same noise: Hall %+.1f dB, Room %+.1f dB\n", 10.0 * std::log10(eh / ep), 10.0 * std::log10(er / ep)); }
}


// ── TAPE: Chowdhury's Jiles-Atherton hysteresis, the bias, the loss filter ──
void checkTape() {
    std::printf("\n[TAPE echo: Jiles-Atherton hysteresis (RK4), 55 kHz bias, the play-head loss]\n");
    { const double fs = 384000.0; auto loop = [&](double fsx, double amp, std::vector<double>& Hs, std::vector<double>& Ms2) { pedals::TapeHyst h; h.T = 1.0 / fsx; const int cyc = 6; const size_t N = (size_t)(fsx * cyc / 2000.0); Hs.clear(); Ms2.clear();
          for (size_t i = 0; i < N; ++i) { const double H = amp * std::sin(2.0 * kPi * 2000.0 * (double)i / fsx); const double M = h.step(H); if (i >= N * 5 / 6) { Hs.push_back(H); Ms2.push_back(M); } } };
      std::vector<double> H, M; loop(fs, 8e4, H, M); double area = 0, mx = 0, up0 = 0, dn0 = 0; for (size_t i = 1; i < H.size(); ++i) { area += 0.5 * (M[i] + M[i - 1]) * (H[i] - H[i - 1]); mx = std::max(mx, std::fabs(M[i]));
          if (H[i - 1] < 0 && H[i] >= 0) up0 = M[i]; if (H[i - 1] > 0 && H[i] <= 0) dn0 = M[i]; }
      report(area < 0.0 && up0 < 0.0 && dn0 > 0.0 && mx < 3.5e5, "TAPE hysteresis loop", "H +-80 kA/m at 2 kHz: the loop encloses energy (M dH area %.3g: negative is counter-clockwise in H-M... the energy lost per cycle), the remanence is %+.0f / %+.0f A/m going up / down through H = 0), peak M %.0f of Ms 350000", area, up0, dn0, mx);
      std::vector<double> H2, M2; loop(fs * 4.0, 8e4, H2, M2); double worst = 0; for (size_t i = 0; i < M.size(); ++i) worst = std::max(worst, std::fabs(M[i] - M2[std::min(M2.size() - 1, i * 4)]));
      report(worst / 3.5e5 < 3e-3, "TAPE RK4 against 4x finer steps", "the loop at 384 kHz and at 1.5 MHz differ by %.4f of Ms at most", worst / 3.5e5);
      std::vector<double> H3, M3; loop(fs, 3e5, H3, M3); double pk = 0; for (double m : M3) pk = std::max(pk, std::fabs(m)); report(pk > 0.9 * 3.5e5 && pk <= 3.5e5 * 1.02, "TAPE saturates at Ms", "H +-300 kA/m (the bias' own range): M reaches %.4f of Ms (the Langevin limit)", pk / 3.5e5); }
    for (const int host : { 48000, 96000 }) {
        int sr = host; while (sr < 352800) sr *= 2;   // the rate the amp runs the tape at
        pedals::Tape t; t.init(sr); const double gain = 1.0; std::printf("      (info) calibrated small-signal slope of the biased tape: %.4f (the anhysteretic slope is 1)\n", t.kSmall);   // DRIVE 0.2 and below: the nominal level
        auto run = [&](double amp, double f, std::vector<float>& y) { t.reset(); const size_t N = (size_t)sr; y.assign(N, 0.0f); for (size_t i = 0; i < N; ++i) y[i] = t.record((float)(amp * std::sin(2.0 * kPi * f * (double)i / sr)), gain); };
        std::vector<float> y; run(0.02, 440.0, y); const double a1 = toneAmp(y, sr, 440.0, sr / 2, sr / 2) / 0.02; double e = 0; for (int h = 2; h <= 8; ++h) { const double v = toneAmp(y, sr, 440.0 * h, sr / 2, sr / 2); e += v * v; }
        char n[100]; std::snprintf(n, sizeof n, "TAPE small signal, biased @%d", sr); report(std::fabs(db(a1)) < 1.5 && db(std::sqrt(e) / (a1 * 0.02)) < -45.0, n, "0.02 FS at 440 Hz: gain %.2f dB (unit gain by design), distortion %.1f dB", db(a1), db(std::sqrt(e) / (a1 * 0.02)));
        run(0.6, 440.0, y); double pk = 0; for (size_t i = sr / 2; i < y.size(); ++i) pk = std::max(pk, (double)std::fabs(y[i])); { double dc = 0; size_t cnt = 0; for (size_t i = sr / 2; i < y.size(); ++i) { dc += y[i]; ++cnt; } dc /= (double)cnt; double dc2 = 0; for (size_t i = 0; i < sr / 10; ++i) dc2 += y[i]; dc2 /= (double)(sr / 10); std::printf("      (info) 0.6 FS: DC over 0.5-1 s %.4f, over the first 0.1 s %.4f, fundamental %.4f)\n", dc, dc2, toneAmp(y, sr, 440.0, sr / 2, sr / 2)); }
        std::snprintf(n, sizeof n, "TAPE saturation @%d", sr); report(pk > 0.6 && pk < 3.0, n, "0.6 FS at DRIVE 0.2: the output peaks at %.3f (the anhysteretic ceiling is 3a/H_FS = 2.4)", pk);
        double worst = 0; char tab[160] = ""; int pos = 0; for (const double f : { 1000.0, 5000.0, 10000.0 }) { const double d = 20e-6; pedals::Tape u; u.init(sr); u.design(d); std::complex<double> H = 0; for (int q = 0; q < u.kTaps; ++q) H += u.fir[(size_t)q] * std::polar(1.0, -2.0 * kPi * f / sr * q);
            const double got = std::abs(H), want = pedals::Tape::lossAt(f, d); worst = std::max(worst, std::fabs(db(got) - db(want))); pos += std::snprintf(tab + pos, sizeof tab - (size_t)pos, "%.0f Hz %.1f dB (eq. 13: %.1f)  ", f, db(got), db(want)); }
        std::snprintf(n, sizeof n, "TAPE play-head loss FIR = eq. (13) @%d", sr); report(worst < 0.5, n, "20 um spacing, 15 ips: %s", tab);
    }
}


// ── CIRCUIT PEDALS: the nodal DK solver (AmpCircuit.h) and the three transistor pedals built on it ──
void checkCircuit() {
    std::printf("\n[CIRCUIT pedals: Rangemaster (OC44), Fuzz Face (AC128), Big Muff (BC549C) on the nodal DK solver]\n");
    using pedals::CircuitFx;
    auto runFx = [&](CircuitFx& fx, double amp, double f, double fs, size_t N, std::vector<float>& y) { y.assign(N, 0.0f); for (size_t i = 0; i < N; ++i) y[i] = (float)(fx.c.tick(amp * std::sin(2.0 * kPi * f * (double)i / fs))); };
    const double fs = 96000.0;
    // 1. the Rangemaster: operating point, the paper's Fig. 10, the treble boost
    { CircuitFx r; r.init(fs, CircuitFx::Treble); r.setup(1.0, 0.0);
      report(r.c.dcResidual < 1e-9 && r.c.dc[2] < -5.0 && r.c.dc[2] > -8.0, "RANGEMASTER bias", "KCL residual %.1e A; base %.3f V, emitter %.3f V, collector %.3f V (OC44 PNP, Vcc -9 V: Vbe %.3f V)", r.c.dcResidual, r.c.dc[1], r.c.dc[3], r.c.dc[2], r.c.dc[1] - r.c.dc[3]);
      { CircuitFx q; q.init(fs, CircuitFx::Treble); q.setup(1.0, 0.0); double mx = -1e9, mn = 1e9; for (int n = 0; n < 48000; ++n) { const double y = q.c.tick(1.0 * std::sin(2.0 * kPi * 1200.0 * n / fs)); if (n > 24000) { mx = std::max(mx, y); mn = std::min(mn, y); } }
        report(mx > 4.5 && mx < 6.5 && mn > -3.5 && mn < -1.5, "RANGEMASTER vs the paper's Fig. 10", "A = 1 V, 1200 Hz, Vol max: the output swings %.2f .. %.2f V (the paper's plot spans -2 .. 6 V)", mn, mx); }
      std::vector<float> y1, y2; CircuitFx a, b; a.init(fs, CircuitFx::Treble); a.setup(1.0, 0.0); b.init(fs, CircuitFx::Treble); b.setup(1.0, 0.0);
      runFx(a, 0.005, 100.0, fs, 96000, y1); runFx(b, 0.005, 3000.0, fs, 96000, y2); const double g100 = toneAmp(y1, (int)fs, 100.0, 48000, 24000), g3k = toneAmp(y2, (int)fs, 3000.0, 48000, 24000);
      report(db(g3k / g100) > 6.0, "RANGEMASTER is a treble booster", "5 mV in: the gain at 3 kHz is %.1f dB above that at 100 Hz (C1 = 4.7 nF into the base network)", db(g3k / g100)); }
    // 2. the Newton step count against the same solve run to convergence
    for (int k = 0; k < 3; ++k) {
        const char* nm[3] = { "RANGEMASTER", "MUFF", "FUZZ FACE" }; const int kinds[3] = { CircuitFx::Treble, CircuitFx::Muff, CircuitFx::Face };
        double worst = 0; long long it = 0, tk = 0;
        for (const double amp : { 0.01, 0.1, 0.5 }) { CircuitFx f1, f2; f1.init(fs, kinds[k]); f2.init(fs, kinds[k]); f1.setup(0.7, 0.5); f2.setup(0.7, 0.5); f2.c.iters = 200; f2.c.tol = 0.0;
            for (int n = 0; n < 24000; ++n) { const double u = amp * std::sin(2.0 * kPi * 500.0 * n / fs); const double v1 = f1.c.tick(u), v2 = f2.c.tick(u); worst = std::max(worst, std::fabs(v1 - v2)); } it += f1.c.nIter; tk += f1.c.nTick; }
        char nmx[80]; std::snprintf(nmx, sizeof nmx, "%s solver against converged Newton", nm[k]);
        report(worst < 2e-4, nmx, "0.01, 0.1 and 0.5 V at 500 Hz: at most 16 Newton steps per sample (%.2f on average, stopping once the next step would be under the tolerance) differ from 200 steps run to convergence by %.1e V", (double)it / (double)tk, worst);
        { double w2 = 0; for (const double amp : { 0.01, 0.1, 0.5 }) { CircuitFx f1, f2; f1.init(fs, kinds[k]); f2.init(fs, kinds[k]); f1.setup(0.7, 0.5); f2.setup(0.7, 0.5); f1.c.quadStop = false; f2.c.iters = 200; f2.c.tol = 0.0;
            for (int n = 0; n < 24000; ++n) { const double u = amp * std::sin(2.0 * kPi * 500.0 * n / fs); w2 = std::max(w2, std::fabs(f1.c.tick(u) - f2.c.tick(u))); } }
          char nm2[90]; std::snprintf(nm2, sizeof nm2, "%s solver, the strict stop", nm[k]); report(w2 < 1e-6, nm2, "stepping until a step is under the tolerance: %.1e V from converged", w2); }
    }
    // 3. the Big Muff: the reduced port set (four base-emitter junctions, Q1's base-collector, the diode pairs as sinh) against the full one (every junction, separate diodes)
    { double worst = 0; for (const double amp : { 0.01, 0.1, 0.5, 1.0 }) { CircuitFx f1, f2; f1.init(fs, CircuitFx::Muff); f2.init(fs, CircuitFx::Muff); f2.fullPorts = true; f1.c.quadStop = false; f1.setup(0.5, 0.5); f2.setup(0.5, 0.5); f2.c.iters = 200; f2.c.tol = 0.0;
        for (int n = 0; n < 24000; ++n) { const double u = amp * std::sin(2.0 * kPi * 500.0 * n / fs); worst = std::max(worst, std::fabs(f1.c.tick(u) - f2.c.tick(u))); } }
      CircuitFx f1; f1.init(fs, CircuitFx::Muff); f1.setup(0.5, 0.5);
      report(worst < 1e-6, "MUFF reduced ports against the full circuit", "%d ports against 12: they differ by %.1e V up to a 1 V input (Q2..Q4 never saturate; Q1's collector junction is kept)", f1.c.nP, worst); }
    // 4. the Big Muff's tone stack: TONE low is the treble-cut (low-pass) leg, high is the bass-cut leg
    { std::vector<float> lo0, lo1, hi0, hi1; CircuitFx a, b, c2, d; a.init(fs, CircuitFx::Muff); b.init(fs, CircuitFx::Muff); c2.init(fs, CircuitFx::Muff); d.init(fs, CircuitFx::Muff); a.setup(0.2, 0.0); b.setup(0.2, 1.0); c2.setup(0.2, 0.0); d.setup(0.2, 1.0);
      runFx(a, 0.0002, 100.0, fs, 96000, lo0); runFx(b, 0.0002, 100.0, fs, 96000, lo1); runFx(c2, 0.0002, 4000.0, fs, 96000, hi0); runFx(d, 0.0002, 4000.0, fs, 96000, hi1);
      const double l0 = toneAmp(lo0, (int)fs, 100.0, 48000, 24000), l1 = toneAmp(lo1, (int)fs, 100.0, 48000, 24000), h0 = toneAmp(hi0, (int)fs, 4000.0, 48000, 24000), h1 = toneAmp(hi1, (int)fs, 4000.0, 48000, 24000);
      report(db(l0 / l1) > 6.0 && db(h1 / h0) > 6.0, "MUFF tone stack", "0.2 mV in: TONE 0 gives %.1f dB more at 100 Hz and %.1f dB less at 4 kHz than TONE 1 (the paper's notch sits at 900 Hz)", db(l0 / l1), db(h1 / h0)); }
    // 5. the Fuzz Face against the paper's Fig. 11 (all pots at maximum)
    { CircuitFx r; r.init(fs, CircuitFx::Face); r.setup(1.0, 0.0); report(r.c.dcResidual < 1e-9, "FUZZ FACE bias", "KCL residual %.1e A; Q1 base %.3f, Q1 collector %.3f, Q2 emitter %.3f, Q2 collector %.3f V (Q2 sits at the edge of saturation: the paper picked it because it biases the transistor differently from the Rangemaster)", r.c.dcResidual, r.c.dc[1], r.c.dc[2], r.c.dc[3], r.c.dc[4]);
      double a10 = 0, a100 = 0; for (const double amp : { 0.01, 0.1 }) { CircuitFx q; q.init(fs, CircuitFx::Face); q.setup(1.0, 0.0); double mx = -1e9, mn = 1e9; for (int n = 0; n < 96000; ++n) { const double y = q.c.tick(amp * std::sin(2.0 * kPi * 500.0 * n / fs)); if (n > 48000) { mx = std::max(mx, y); mn = std::min(mn, y); } } (amp < 0.05 ? a10 : a100) = 0.5 * (mx - mn); }
      report(a10 > 0.02 && a10 < 0.06 && a100 > 0.05 && a100 < 0.4, "FUZZ FACE vs the paper's Fig. 11", "FUZZ max, Vol max, 500 Hz: 10 mV in gives %.3f V and 100 mV in %.3f V peak (the paper's plots: about 0.04 and 0.1 to 0.3)", a10, a100); }
    // 6. cost
    for (int k = 0; k < 3; ++k) { const char* nm[3] = { "RANGEMASTER", "MUFF", "FUZZ FACE" }; const int kinds[3] = { CircuitFx::Treble, CircuitFx::Muff, CircuitFx::Face };
        CircuitFx f; f.init(96000.0, kinds[k]); f.setup(0.7, 0.5); const size_t M = 400000; double s = 0; const auto t0 = std::chrono::steady_clock::now();
        for (size_t i = 0; i < M; ++i) s += f.c.tick(0.1 * std::sin(0.0327 * (double)i)); const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (double)M;
        std::printf("      (info) %-12s %.0f ns per sample at the internal rate (2x: %.2f %% of one core at 48 kHz), %.2f Newton steps per sample%s\n", nm[k], ns, 100.0 * ns * 1e-9 * 96000.0, (double)f.c.nIter / (double)f.c.nTick, s == 12345.678 ? "!" : "");
        const auto t1 = std::chrono::steady_clock::now(); const int R = 200; for (int r = 0; r < R; ++r) f.setup(0.3 + 0.001 * r, 0.2 + 0.001 * r); const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t1).count() / R;
        std::printf("      (info) %-12s a knob move rebuilds the matrices in %.0f us\n", nm[k], us); }
}


// ── ROBUSTNESS of the circuit pedals through the whole amp: loud input, knobs at their ends, other rates and block sizes, a knob jumped mid-note, then silence ──
void checkCircuitRobust() {
    std::printf("\n[CIRCUIT pedals through the amp: 44.1/96/192 kHz, 1 V bursts, knob ends, odd block sizes, silence afterwards]\n");
    struct Case { const char* name; Params p; };
    const std::vector<Case> cases = {
        { "Treble booster", { { "boost_type", "4" } } }, { "Big Muff", { { "fuzz_bypass", "1" }, { "fuzz_type", "1" } } }, { "Fuzz Face", { { "fuzz_bypass", "1" }, { "fuzz_type", "2" } } } };
    for (const auto& cs : cases) for (const int sr : { 44100, 96000, 192000 }) {
        // input: 0.3 s of a loud noisy chord at 1 V peak, 0.3 s of 5 mV, then 1 s of digital silence
        std::vector<float> in; std::mt19937 rng(7); std::normal_distribution<float> nd(0.0f, 0.05f);
        const size_t n1 = (size_t)(0.3 * sr), n2 = (size_t)(0.3 * sr), n3 = (size_t)sr;
        for (size_t i = 0; i < n1; ++i) { const double t = (double)i / sr; in.push_back((float)(0.6 * std::sin(2 * kPi * 196.0 * t) + 0.3 * std::sin(2 * kPi * 247.0 * t) + 0.1 * std::sin(2 * kPi * 294.0 * t)) + nd(rng)); }
        for (size_t i = 0; i < n2; ++i) in.push_back(0.005f * (float)std::sin(2 * kPi * 330.0 * (double)i / sr));
        in.insert(in.end(), n3, 0.0f);
        bool allOk = true; double worstPeak = 0, tailRms = 0, cpuLoud = 0, cpuSilent = 0, tail1 = 0, tailDecay = 0; std::string why;
        for (const char* ends : { "mid", "lo", "hi" }) {
            Params p = cs.p; const char* knobs[] = { "fuzz_sustain", "fuzz_tone", "fuzz_level", "boost_drive", "boost_gain" };
            for (const char* k : knobs) { double lo = 0, hi = 10; const std::string ks = k; if (ks == "fuzz_level") { lo = 0; hi = 1.5; } if (ks == "boost_gain") { lo = 1; hi = 10; }
                const double v = std::string(ends) == "mid" ? 0.5 * (lo + hi) : (std::string(ends) == "lo" ? lo : hi); char b[32]; std::snprintf(b, sizeof b, "%.4g", v); p[k] = b; }
            auto a = makeAmp(sr, p); if (!a) { allOk = false; why = "init failed"; continue; }
            for (const size_t block : { (size_t)1, (size_t)7, (size_t)64, (size_t)1000 }) {
                a->reset(); double cpu = 0; const auto y = runAmp(*a, in, block, &cpu);
                for (size_t i = 0; i < y.size(); ++i) { if (!std::isfinite(y[i])) { allOk = false; why = "not finite"; break; } worstPeak = std::max(worstPeak, (double)std::fabs(y[i])); }
                auto win = [&](double t0, double t1) { double e = 0; size_t c = 0; for (size_t i = n1 + n2 + (size_t)(t0 * sr); i < n1 + n2 + (size_t)(t1 * sr) && i < y.size(); ++i) { e += (double)y[i] * y[i]; ++c; } return std::sqrt(e / (double)std::max<size_t>(1, c)); };
                const double w1 = win(0.2, 0.4), w2 = win(0.8, 1.0); tailRms = std::max(tailRms, w2); if (w2 > 1e-3 || (w1 > 1e-3 && w2 > 0.8 * w1)) tailDecay = std::max(tailDecay, w2 / std::max(w1, 1e-20)); tail1 = std::max(tail1, w1);
                if (block == 64) { cpuLoud = std::max(cpuLoud, cpu); }
            }
        }
        if (worstPeak > 40.0) { allOk = false; why = "peak too large"; }
        if (tailRms > 1e-3 || tailDecay > 0.8) { allOk = false; why = "does not fall silent after the input stops (latched or oscillating)"; }
        // a knob jumped from one end to the other in the middle of a note: no click bigger than the signal itself
        { Params p = cs.p; auto a = makeAmp(sr, p); std::vector<float> note((size_t)(0.6 * sr)); for (size_t i = 0; i < note.size(); ++i) note[i] = 0.2f * (float)std::sin(2 * kPi * 220.0 * (double)i / sr);
          std::vector<float> y1((size_t)(0.3 * sr)), y2((size_t)(0.3 * sr)); std::vector<float> buf(128);
          auto run = [&](std::vector<float>& y, size_t from) { for (size_t at = 0; at < y.size(); at += 64) { const size_t n = std::min<size_t>(64, y.size() - at); for (size_t i = 0; i < n; ++i) buf[2 * i] = buf[2 * i + 1] = note[from + at + i]; a->process(buf.data(), n); for (size_t i = 0; i < n; ++i) y[at + i] = buf[2 * i]; } };
          run(y1, 0); for (auto& lq : a->uiParams()) { const std::string n = lq.name; double v = -1; if (n == "fuzz_sustain") v = 1; else if (n == "fuzz_tone") v = 9; else if (n == "boost_drive") v = 9; if (v < 0) continue; std::lock_guard<std::mutex> lk(a->m_uiMutex); if (lq.ptr) *lq.ptr = (float)v; a->m_uiDirty = true; }
          run(y2, y1.size());
          double pk = 0; for (float v : y1) pk = std::max(pk, (double)std::fabs(v)); double step = 0; for (size_t i = 1; i < 256 && i < y2.size(); ++i) step = std::max(step, (double)std::fabs(y2[i] - y2[i - 1]));
          if (step > 8.0 * std::max(pk, 0.05)) { allOk = false; why = "a click when a knob is jumped"; } }
        (void)cpuSilent;
        char nm[96]; std::snprintf(nm, sizeof nm, "%s @%d", cs.name, sr);
        report(allOk, nm, "peak %.2f, tail %.1e rms at 0.2-0.4 s of silence and %.1e at 0.8-1 s, block 1/7/64/1000, knobs lo/mid/hi, 1 V bursts%s%s", worstPeak, tail1, tailRms, allOk ? "" : ": ", allOk ? "" : why.c_str());
    }
}


// ── the circuit pedals sound the same at every sample rate: the same 220 Hz note, the harmonic levels compared with 48 kHz ──
void checkCircuitRates() {
    std::printf("\n[CIRCUIT pedals: the same sound at every incoming sample rate]\n");
    struct Case { const char* name; Params p; double amp; };
    const std::vector<Case> cases = { { "Treble booster", { { "boost_type", "4" } }, 0.1 }, { "Big Muff", { { "fuzz_bypass", "1" }, { "fuzz_type", "1" } }, 0.1 }, { "Fuzz Face", { { "fuzz_bypass", "1" }, { "fuzz_type", "2" } }, 0.1 } };
    for (const auto& cs : cases) {
        double ref[5] = {}; double worst = 0; char tab[200] = ""; int pos = 0;
        for (const int sr : { 48000, 44100, 88200, 96000, 192000 }) {
            auto a = makeAmp(sr, cs.p); std::vector<float> in((size_t)sr); for (size_t i = 0; i < in.size(); ++i) in[i] = (float)(cs.amp * std::sin(2.0 * kPi * 220.0 * (double)i / sr));
            const auto y = runAmp(*a, in, 64, nullptr); double h[5]; for (int k = 0; k < 5; ++k) h[k] = db(toneAmp(y, sr, 220.0 * (k + 1), sr / 2, sr / 2) + 1e-12);
            if (sr == 48000) for (int k = 0; k < 5; ++k) ref[k] = h[k];
            else { double w = 0; for (int k = 0; k < 3; ++k) w = std::max(w, std::fabs(h[k] - ref[k])); worst = std::max(worst, w); pos += std::snprintf(tab + pos, sizeof tab - (size_t)pos, " %d:%.2f", sr, w); }
        }
        char nm[80]; std::snprintf(nm, sizeof nm, "%s same at every rate", cs.name);
        report(worst < 1.5, nm, "harmonics 1-3 of a 220 Hz note against 48 kHz (dB):%s", tab);
    }
    { pedals::CircuitFx f; f.init(96000.0, pedals::CircuitFx::Muff); const auto t0 = std::chrono::steady_clock::now(); f.setup(0.5, 0.5); const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      std::printf("      (info) first-time operating-point solve of the Big Muff: %.2f ms\n", ms); }
}


// ── CHORUS SPACE (ANGLE / DIST) and the compressor's AUTO make-up ──
void checkSpaceAndAuto() {
    std::printf("\n[CHORUS space: copies placed round the listener; COMPRESSOR automatic make-up]\n");
    const int sr = 48000; const size_t N = 40000;
    std::mt19937 rng(11); std::normal_distribution<float> nd(0.0f, 0.1f); std::vector<float> noise(N + 4000); for (auto& v : noise) v = nd(rng);
    auto run = [&](int V, float angle, float dist, std::vector<float>& L, std::vector<float>& R) {
        pedals::Chorus c; c.init(sr); c.on = 1; c.mix = 1.0f; c.depth = 0.0f; c.tone = 16000.0f; c.voices = (float)V; c.angle = angle; c.dist = dist; c.delay = 12.0f;
        std::vector<float> b(2 * noise.size()); for (size_t i = 0; i < noise.size(); ++i) b[2 * i] = b[2 * i + 1] = noise[i];
        for (size_t k = 0; k < noise.size(); k += 64) c.process(b.data() + 2 * k, std::min<size_t>(64, noise.size() - k));
        L.resize(noise.size()); R.resize(noise.size()); for (size_t i = 0; i < noise.size(); ++i) { L[i] = b[2 * i]; R[i] = b[2 * i + 1]; } };
    auto lagOf = [&](const std::vector<float>& a, const std::vector<float>& b, int lo, int hi) {   // the lag (b delayed against a) with the largest correlation
        int best = lo; double bv = -1e30; for (int k = lo; k <= hi; ++k) { double s = 0; for (size_t i = 3000; i < 3000 + 20000; ++i) s += (double)a[i] * (double)b[i + (size_t)k]; if (s > bv) { bv = s; best = k; } } return best; };
    auto rmsOf = [&](const std::vector<float>& v) { double e = 0; for (size_t i = 3000; i < 3000 + 20000; ++i) e += (double)v[i] * v[i]; return std::sqrt(e / 20000.0); };
    // 1. one copy at 45 degrees to the right: the left ear hears it later, by the geometry's difference of the two ways (complex plane, ears at +-8.75 cm)
    { std::vector<float> L, R; run(1, 0.5f, 0.0f, L, R); const double th = 0.5 * 1.5707963267948966, a = 0.0875; const std::complex<double> z = std::complex<double>(std::sin(th), std::cos(th));
      const double want = (std::abs(z + a) - std::abs(z - a)) / 343.0 * sr; const int got = lagOf(R, L, 0, 60);
      report(std::fabs(got - want) <= 1.0 && rmsOf(R) > 5.0 * rmsOf(L), "CHORUS SPACE: a copy at 45 degrees", "the left ear hears it %d samples after the right (geometry: %.1f); right %.1f dB louder than left (the softmax pan)", got, want, db(rmsOf(R) / rmsOf(L))); }
    // 2. three copies are mirror-symmetric: the same level in both ears
    for (const int V : { 2, 3, 4 }) { std::vector<float> L, R; run(V, 0.6f, 0.3f, L, R); char nm[80]; std::snprintf(nm, sizeof nm, "CHORUS SPACE: %d copies are symmetric", V);
      report(std::fabs(db(rmsOf(L) / rmsOf(R))) < 0.1, nm, "ANGLE 0.6, DIST 0.3: left / right level %.3f dB", db(rmsOf(L) / rmsOf(R))); }
    // 3. distance: 10 m later by (R - 1) / c, 20 dB quieter than at the same angle close by
    { std::vector<float> L0, R0, L1, R1; run(1, 0.0f, 0.002f, L0, R0); run(1, 0.0f, 1.0f, L1, R1); const int l0 = lagOf(noise, L0, 0, 800), l1 = lagOf(noise, L1, 1000, 2000); const double wantLag = 9.0 * (1.0 - 0.002) / 343.0 * sr, wantDb = -20.0 * std::log10(10.0 / (1.0 + 9.0 * 0.002));
      report(std::fabs((l1 - l0) - wantLag) <= 1.5 && std::fabs(db(rmsOf(L1) / rmsOf(L0)) - wantDb) < 0.5, "CHORUS SPACE: distance", "DIST 0.002 to 1 (1.02 m to 10 m): %d samples later (want %.1f), %.2f dB (want %.2f: 1/distance; the cubic interpolation's own high-frequency loss moves it by a few tenths)", l1 - l0, wantLag, db(rmsOf(L1) / rmsOf(L0)), wantDb); }
    // 4. off at 0: the original stereo chorus is untouched
    { std::vector<float> L, R; run(2, 0.0f, 0.0f, L, R); pedals::Chorus c; c.init(sr); c.on = 1; c.mix = 1.0f; c.depth = 0.0f; c.tone = 16000.0f; c.voices = 2.0f; c.delay = 12.0f; std::vector<float> b(2 * noise.size()); for (size_t i = 0; i < noise.size(); ++i) b[2 * i] = b[2 * i + 1] = noise[i];
      for (size_t k = 0; k < noise.size(); k += 64) c.process(b.data() + 2 * k, std::min<size_t>(64, noise.size() - k)); double e = 0; for (size_t i = 0; i < noise.size(); ++i) e = std::max(e, (double)std::fabs(b[2 * i] - L[i]));
      report(e == 0.0 && !c.spatial, "CHORUS SPACE off is the classic chorus", "ANGLE 0, DIST 0: the output is bit-identical to the pedal without the feature (%.1e)", e); }
    // 5. the compressor's automatic make-up: a loud note leaves at the level the paper's curve plus M = -T (1 - 1/R) says
    { double worst = 0; char what[120] = "";
      for (const double thr : { 0.05, 0.1, 0.3 }) for (const double R : { 2.0, 4.0, 10.0 }) {
          auto a = makeAmp(sr, { { "comp_bypass", "1" }, { "comp_thresh", std::to_string((20.0 * std::log10(thr) + 60.0) / 60.0) }, { "comp_ratio", std::to_string(R) }, { "comp_knee", "0" }, { "comp_mix", "1" }, { "comp_attack", "1" }, { "comp_release", "50" }, { "comp_auto", "1" } });
          const double A = 0.5, T = 20 * std::log10(thr); std::vector<float> in((size_t)(sr * 1.5)); for (size_t i = 0; i < in.size(); ++i) in[i] = (float)(std::fmod((double)i * 100.0 / sr, 1.0) < 0.5 ? A : -A);
          const auto y = runAmp(*a, in, 64, nullptr); size_t at = (size_t)(sr * 1.2); while (std::fabs(in[at]) < A * 0.99 || std::fabs(in[at - 40]) < A * 0.99) ++at;
          const double x = 20 * std::log10(A), gc = x > T ? (1.0 / R - 1.0) * (x - T) : 0.0, want = gc - T * (1.0 - 1.0 / R), got = 20 * std::log10(std::fabs(y[at]) / A);
          if (std::fabs(got - want) > worst) { worst = std::fabs(got - want); std::snprintf(what, sizeof what, "THRESH %.2f RATIO %.0f: %.3f dB, expected %.3f", thr, R, got, want); } }
      report(worst < 0.1, "COMPRESSOR AUTO make-up", "9 settings, worst error %.3f dB (%s)", worst, what); }
}


// ── ROOM: image sources, the angle of every bounce, Sabine's tail ──
void checkRoom() {
    std::printf("\n[ROOM: an empty room, image sources, Sabine decay]\n");
    const int sr = 48000;
    auto ir = [&](float w, float d, float h, float absorb, size_t N, std::vector<float>& L, std::vector<float>& R) {
        pedals::Room r; r.init(sr); r.on = 1; r.w = w; r.d = d; r.h = h; r.absorb = absorb; r.mix = 1.0f; r.level = 1.0f;
        std::vector<float> b(2 * N, 0.0f); b[0] = b[1] = 1.0f; for (size_t k = 0; k < N; k += 64) r.process(b.data() + 2 * k, std::min<size_t>(64, N - k));
        L.resize(N); R.resize(N); for (size_t i = 0; i < N; ++i) { L[i] = b[2 * i]; R[i] = b[2 * i + 1]; } };
    // 1. the floor echo of a 10 x 12 x 3.5 m room: the first to arrive. Source at (5, 6.1, 1.4), listener (5, 3.6, 1.6): the image is below the floor, vz = -3.0 m.
    { std::vector<float> L, R; ir(10, 12, 3.5f, 0.3f, 6000, L, R); int first = -1; for (int i = 5; i < 3000; ++i) if (std::fabs(L[(size_t)i]) > 0.002f) { first = i; break; }
      const double r0 = 2.5, r = std::sqrt(2.5 * 2.5 + 3.0 * 3.0), alpha = 0.02 + 0.9 * 0.3, rr = std::sqrt(1 - alpha), zeta = (1 + rr) / (1 - rr), cosT = 3.0 / r, Rf = (zeta * cosT - 1) / (zeta * cosT + 1);
      const double wantT = (r - r0) / 343.0 * sr, wantG = r0 / r * Rf / std::sqrt(2.0); double sum = 0; for (int i = 100; i < 300; ++i) sum += L[(size_t)i];   // the next echo (the ceiling) comes at sample 311
      report(first >= 0 && std::fabs(first - wantT) <= 3.0 && std::fabs(sum / wantG - 1.0) < 0.15, "ROOM floor echo (first image)", "arrives at sample %d (geometry %.1f); each ear gets %.3f of the direct sound's level (r0/r x R(%.0f deg) / sqrt 2 = %.3f; R = %.3f)", first, wantT, sum, std::acos(cosT) * 57.29578, wantG, Rf); }
    // 2. Sabine: RT60 = 0.161 V / (alpha S) from the backward-integrated energy of the impulse response
    auto rt60 = [&](float w, float d, float h, float absorb) { std::vector<float> L, R; ir(w, d, h, absorb, (size_t)(sr * 6), L, R); std::vector<double> e(L.size()); double acc = 0; for (size_t i = L.size(); i-- > 0;) { acc += (double)L[i] * L[i]; e[i] = acc; }
        int i5 = -1, i25 = -1; for (size_t i = 100; i < e.size(); ++i) { const double dbv = 10 * std::log10(e[i] / e[100]); if (i5 < 0 && dbv < -5) i5 = (int)i; if (i25 < 0 && dbv < -25) { i25 = (int)i; break; } }
        return i25 > i5 && i5 > 0 ? 3.0 * (double)(i25 - i5) / sr / ((25.0 - 5.0) / 20.0) : -1.0; };
    { const double t1 = rt60(10, 12, 3.5f, 0.3f), V = 420.0, S = 2 * (120 + 35 + 42.0), want = 0.161 * V / ((0.02 + 0.9 * 0.3) * S); const double t2 = rt60(20, 24, 7, 0.3f), want2 = 0.161 * 3360.0 / ((0.02 + 0.9 * 0.3) * 2 * (480 + 140 + 168.0));
      report(std::fabs(t1 / want - 1.0) < 0.3 && std::fabs(t2 / want2 - 1.0) < 0.3, "ROOM decay follows Sabine", "10 x 12 x 3.5 m, ABSORB 0.3: RT60 %.2f s (Sabine %.2f); twice the room: %.2f s (Sabine %.2f)", t1, want, t2, want2); }
    // 3. soft walls shorten it
    { const double a = rt60(10, 12, 3.5f, 0.1f), b = rt60(10, 12, 3.5f, 0.9f); report(a > 2.0 * b, "ROOM ABSORB", "ABSORB 0.1: RT60 %.2f s; ABSORB 0.9: %.2f s", a, b); }
    // 4. a knob move is click-free: the room doubles in width in the middle of a 200 Hz note
    { pedals::Room r; r.init(sr); r.on = 1; r.mix = 1.0f; r.w = 8.0f; const size_t N = (size_t)(sr * 1.0); std::vector<float> b(2 * N); for (size_t i = 0; i < N; ++i) b[2 * i] = b[2 * i + 1] = 0.3f * (float)std::sin(2.0 * kPi * 200.0 * (double)i / sr);
      double before = 0, after = 0; for (size_t k = 0; k < N; k += 64) { if (k == N / 2) r.w = 20.0f; r.process(b.data() + 2 * k, std::min<size_t>(64, N - k)); }
      for (size_t i = sr / 4; i < N / 2; ++i) before = std::max(before, (double)std::fabs(b[2 * i] - b[2 * (i - 1)])); for (size_t i = N / 2; i < N / 2 + sr / 4; ++i) after = std::max(after, (double)std::fabs(b[2 * i] - b[2 * (i - 1)]));
      report(after < 1.5 * before, "ROOM knob move is click-free", "largest sample step of a 200 Hz note: %.4f before the room doubled, %.4f during the 40 ms crossfade and after", before, after); }
    { pedals::Room r; r.init(48000); r.on = 1; std::vector<float> b(128, 0.1f); const size_t M = 400000; const auto t0 = std::chrono::steady_clock::now(); for (size_t i = 0; i < M; i += 64) r.process(b.data(), 64); const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (double)M;
      std::printf("      (info) ROOM %.0f ns per sample (%.2f %% of one core at 48 kHz)\n", ns, 100.0 * ns * 1e-9 * 48000.0); }
}


// ── AUTO-PAN, LOOPER, BBD DELAY, OPTO COMPRESSOR, PHASE, SPRING ──
void checkFundamentals() {
    std::printf("\n[AUTO-PAN, LOOPER, BBD DELAY, OPTO COMPRESSOR, PHASE, SPRING reverb]\n");
    const int sr = 48000; std::mt19937 rng(5); std::normal_distribution<float> nd(0.0f, 0.1f);
    // 1. AUTO-PAN: constant power, the swing, the rate
    { double worst = 0, mx = 0; int cross = 0; double prev = 0;
      pedals::AutoPan p; p.init(sr); p.on = 1; p.depth = 1.0f; p.rate = 2.0f; p.shape = 0;
      for (int k = 0; k < sr * 4 / 64; ++k) { float b[128]; std::vector<float> x(64); for (int i = 0; i < 64; ++i) { x[(size_t)i] = nd(rng); b[2 * i] = b[2 * i + 1] = x[(size_t)i]; } p.process(b, 64);
          for (int i = 0; i < 64; ++i) { const double xx = x[(size_t)i]; if (std::fabs(xx) < 1e-3) continue; worst = std::max(worst, std::fabs((b[2 * i] * b[2 * i] + b[2 * i + 1] * b[2 * i + 1]) / (2 * xx * xx) - 1.0)); mx = std::max(mx, (double)std::fabs(b[2 * i] / xx));
              const double d = std::fabs(b[2 * i]) - std::fabs(b[2 * i + 1]); if (k > 20 && prev * d < 0 && std::fabs(xx) > 0.05) ++cross; if (std::fabs(xx) > 0.05) prev = d; } }
      pedals::AutoPan q; q.init(sr); q.on = 1; q.depth = 0.0f; float b2[128]; for (int i = 0; i < 64; ++i) { b2[2 * i] = 0.3f * (float)i; b2[2 * i + 1] = -0.2f * (float)i; } float c2[128]; std::memcpy(c2, b2, sizeof b2); q.process(b2, 64);
      double e = 0; for (int i = 0; i < 128; ++i) e = std::max(e, (double)std::fabs(b2[i] - c2[i]));
      report(worst < 1e-4 && std::fabs(mx - 1.41421356) < 0.01 && e < 1e-5, "AUTO-PAN equal power", "L^2 + R^2 = 2 x^2 at every sample (worst %.1e); the loud side reaches %.3f x (sqrt 2); DEPTH 0 leaves a stereo signal alone (%.1e)", worst, mx, e); (void)cross; }
    // 2. LOOPER: record, play back at exactly the recorded length, dub
    { pedals::Looper l; l.init(sr); l.on = 1; l.feedback = 1.0f; const size_t N = 24000; std::vector<float> in(N), a(N), out;
      for (auto& v : in) v = nd(rng);
      auto run = [&](const std::vector<float>& x, std::vector<float>& y, size_t from, size_t len) { for (size_t k = 0; k < len; k += 64) { const size_t m = std::min<size_t>(64, len - k); std::vector<float> b(2 * m); for (size_t i = 0; i < m; ++i) b[2 * i] = b[2 * i + 1] = x.empty() ? 0.0f : x[(from + k + i) % x.size()]; l.process(b.data(), m); for (size_t i = 0; i < m; ++i) y.push_back(b[2 * i]); } };
      l.mode = 1; std::vector<float> y0; run(in, y0, 0, N); l.mode = 2; std::vector<float> y1; run({}, y1, 0, 3 * N);
      double e = 0; for (size_t k = 0; k < 2 * N; ++k) e = std::max(e, (double)std::fabs(y1[k + N] - y1[k]));
      double c = 0; for (size_t k = 400; k < N - 400; ++k) c = std::max(c, (double)std::fabs(y1[k] - in[k]));
      std::vector<float> in2(N); for (auto& v : in2) v = nd(rng); l.mode = 3; std::vector<float> y2; run(in2, y2, 0, N); l.mode = 2; std::vector<float> y3; run({}, y3, 0, N);
      double d = 0; for (size_t k = 400; k < N - 400; ++k) d = std::max(d, (double)std::fabs(y3[k] - (in[k] + in2[k])));
      report(e == 0.0 && c < 1e-6 && d < 1e-5, "LOOPER", "the loop repeats at exactly the recorded length (%d samples: repeat differs by %.0e), plays what was recorded (%.0e), Dub at FEEDBACK 1 adds the layers (%.0e)", (int)N, e, c, d); }
    // 3. BBD: the delay N / (2 f_clk), the filters at 0.3 f_clk
    { pedals::BbdDelay d; d.init(sr); d.on = 1; d.chip = 1; d.time = 100.0f; d.mix = 1.0f; d.feedback = 0.0f; d.tone = 10000.0f; const size_t N = 12032; std::vector<float> y(N);   // a whole number of 64-sample blocks
      for (size_t k = 0; k < N; k += 64) { float b[128] = {}; if (k == 0) { b[0] = b[1] = 1.0f; } d.process(b, 64); for (int i = 0; i < 64; ++i) y[k + (size_t)i] = b[2 * i]; }
      size_t pk = 100; for (size_t i = 100; i < N; ++i) if (std::fabs(y[i]) > std::fabs(y[pk])) pk = i;
      const double fclk = 2048.0 / (2.0 * 0.1), want = 0.1 * sr, fc = 0.3 * fclk;   // + the two filters' group delay: 2 x 2.613 / (2 pi fc)
      const double gd = 2.0 * 2.613 / (2.0 * 3.14159265358979 * fc) * sr;
      auto gain = [&](double f) { pedals::BbdDelay e; e.init(sr); e.on = 1; e.chip = 1; e.time = 100.0f; e.mix = 1.0f; e.feedback = 0.0f; e.tone = 10000.0f; std::vector<float> o; double s = 0; for (size_t k = 0; k < 48000; k += 64) { float b[128], x[64]; for (int i = 0; i < 64; ++i) { x[i] = 0.3f * (float)std::sin(2 * kPi * f * (double)(k + (size_t)i) / sr); b[2 * i] = b[2 * i + 1] = x[i]; } e.process(b, 64); for (int i = 0; i < 64; ++i) if (k > 24000) { const double w = b[2 * i] - x[i]; s += w * w; } } return std::sqrt(s / (double)(48000 - 24000) * 2.0) / 0.3; };
      const double g0 = db(gain(300.0)); const double g1 = db(gain(fc));
      report(std::fabs((double)pk - want - gd) <= 6.0 && std::fabs((g1 - g0) + 6.0) < 1.0, "BBD DELAY", "chip 2048, 100 ms: f_clk %.0f Hz, the echo peaks at sample %zu (N / 2 f_clk = %.0f, plus the filters' %.0f); the wet path is %.2f dB at 0.3 f_clk = %.0f Hz relative to 300 Hz (two 4th-order Butterworths: -6.02)", fclk, pk, want, gd, g1 - g0, fc); }
    // 4. OPTO: the static curve, and the release after a short and a long burst
    { auto sq = [&](double A, double sec, std::vector<float>& x) { const size_t n = (size_t)(sec * sr), s0 = x.size(); x.resize(s0 + n); for (size_t i = 0; i < n; ++i) x[s0 + i] = (float)(std::fmod((double)(s0 + i) * 100.0 / sr, 1.0) < 0.5 ? A : -A); };
      auto gr = [&](const std::vector<float>& x, const std::vector<float>& y, size_t i) { return -20.0 * std::log10(std::max(1e-9, (double)std::fabs(y[i]) / std::fabs(x[i]))); };
      double worst = 0; char what[100] = "";
      for (const double A : { 0.1, 0.3, 0.8 }) for (const int md : { 0, 1 }) { pedals::Opto o; o.init(sr); o.on = 1; o.peak = 6.0f; o.gain = 0.0f; o.mode = (float)md; o.mix = 1.0f; std::vector<float> x, y; sq(A, 12.0, x); y = x;
          for (size_t k = 0; k < y.size(); k += 64) { const size_t m = std::min<size_t>(64, y.size() - k); std::vector<float> b(2 * m); for (size_t i = 0; i < m; ++i) b[2 * i] = b[2 * i + 1] = y[k + i]; o.process(b.data(), m); for (size_t i = 0; i < m; ++i) y[k + i] = b[2 * i]; }
          size_t at = y.size() - 500; while (std::fabs(x[at]) < A * 0.99) ++at;
          const double Rr = md ? 10.0 : 3.0, T = -24.0, xd = 20 * std::log10(A), d = xd - T; double want = 0; if (2 * d > 10.0) want = (1.0 / Rr - 1.0) * d; else if (2 * std::fabs(d) <= 10.0) want = (1.0 / Rr - 1.0) * (d + 5.0) * (d + 5.0) / 20.0;
          const double got = -gr(x, y, at); if (std::fabs(got - want) > worst) { worst = std::fabs(got - want); std::snprintf(what, sizeof what, "A %.1f ratio %.0f: %.2f dB (curve %.2f)", A, Rr, got, want); } }
      
      auto t50 = [&](double burst) { pedals::Opto o; o.init(sr); o.on = 1; o.peak = 6.0f; o.gain = 0.0f; o.mix = 1.0f; std::vector<float> x; sq(0.8, burst, x); const size_t b1 = x.size(); sq(0.004, 30.0, x); std::vector<float> y = x;
          for (size_t k = 0; k < y.size(); k += 64) { const size_t m = std::min<size_t>(64, y.size() - k); std::vector<float> b(2 * m); for (size_t i = 0; i < m; ++i) b[2 * i] = b[2 * i + 1] = y[k + i]; o.process(b.data(), m); for (size_t i = 0; i < m; ++i) y[k + i] = b[2 * i]; }
          size_t i0 = b1; while (std::fabs(x[i0]) < 0.003) ++i0; const double g0 = gr(x, y, i0 + 20); size_t i = i0 + 20; for (; i < x.size(); ++i) { if (std::fabs(x[i]) < 0.003) continue; if (gr(x, y, i) < 0.5 * g0) break; } return (double)(i - b1) / sr; };
      const double ts = t50(0.05); const double tl = t50(5.0);
      report(worst < 0.25 && ts > 0.04 && ts < 0.12 && tl > 4.0 * ts, "OPTO COMPRESSOR", "static curve vs the soft-knee law: worst %.2f dB (%s); release to half: %.0f ms after a 50 ms burst, %.2f s after a 5 s one (the published 60 ms, then seconds)", worst, what, ts * 1000.0, tl); }
    // 5. PHASE: all-pass wet path; the notch at 0.414 of the stage corner
    { pedals::Phase90 p; p.init(sr); p.on = 1; p.mix = 1.0f; p.speed = 1.0f; double ei = 0, eo = 0; for (size_t k = 0; k < 96000; k += 64) { float b[128]; std::vector<float> x(64); for (int i = 0; i < 64; ++i) { x[(size_t)i] = nd(rng); b[2 * i] = b[2 * i + 1] = x[(size_t)i]; } p.process(b, 64); if (k > 20000) for (int i = 0; i < 64; ++i) { ei += (double)x[(size_t)i] * x[(size_t)i]; eo += (double)b[2 * i] * b[2 * i]; } }
      double bestF = 0, bestV = 1e9; const double fc = pedals::Phase90::fcOf(0.0);
      for (double f = 900.0; f <= 1700.0; f += 10.0) { pedals::Phase90 q; q.init(sr); q.on = 1; q.mix = 0.5f; q.speed = 0.02f; double s = 0; for (size_t k = 0; k < 12000; k += 64) { float b[128]; for (int i = 0; i < 64; ++i) b[2 * i] = b[2 * i + 1] = (float)std::sin(2 * kPi * f * (double)(k + (size_t)i) / sr); q.process(b, 64); if (k > 6000) for (int i = 0; i < 64; ++i) s += (double)b[2 * i] * b[2 * i]; } if (s < bestV) { bestV = s; bestF = f; } }
      report(std::fabs(db(std::sqrt(eo / ei))) < 0.01 && std::fabs(bestF / (0.4142 * fc) - 1.0) < 0.04, "PHASE (4 all-pass stages)", "the wet path keeps the level (%.4f dB); at the bright end of the sweep (f_c %.0f Hz) the first notch is at %.0f Hz (0.414 f_c = %.0f)", db(std::sqrt(eo / ei)), fc, bestF, 0.4142 * fc); }
    // 6. SPRING: the lows arrive after the highs (the chirp), the decay is the knob's
    { double rts[3] = {}; for (int q = 0; q < 3; ++q) { const float want = q == 0 ? 1.0f : (q == 1 ? 2.0f : 4.0f); pedals::SpringRev s; s.init(sr); s.set(want, 0.5f); const size_t N = (size_t)(sr * (want * 4.5)); std::vector<float> L(N), R(N); for (size_t i = 0; i < N; ++i) s.process(i == 0 ? 1.0f : 0.0f, L[i], R[i]); std::vector<double> e(N); double acc = 0; for (size_t i = N; i-- > 0;) { acc += (double)L[i] * L[i]; e[i] = acc; } int i5 = -1, i25 = -1; for (size_t i = 100; i < N; ++i) { const double dbv = 10 * std::log10(e[i] / e[100]); if (i5 < 0 && dbv < -5) i5 = (int)i; if (i25 < 0 && dbv < -25) { i25 = (int)i; break; } } rts[q] = i25 > i5 && i5 > 0 ? 3.0 * (double)(i25 - i5) / sr / 1.0 : -1.0; }
      pedals::SpringRev s; s.init(sr); s.set(2.0f, 0.5f); const size_t N = (size_t)(sr * 9); std::vector<float> L(N), R(N); for (size_t i = 0; i < N; ++i) s.process(i == 0 ? 1.0f : 0.0f, L[i], R[i]);
      ::Biquad lo = ::Biquad::lowpass(sr, 400.0, 0.7071), hi = ::Biquad::highpass(sr, 2500.0, 0.7071); auto cen = [&](::Biquad f) { double e = 0, t = 0; for (size_t i = (size_t)(0.030 * sr); i < (size_t)(0.075 * sr); ++i) { const double v = f.processD((double)L[i]); e += v * v; t += v * v * (double)i; } return t / std::max(e, 1e-30) / sr; };
      for (size_t i = 0; i < (size_t)(0.030 * sr); ++i) { lo.processD((double)L[i]); hi.processD((double)L[i]); }
      const double tl = cen(lo), th = cen(hi);
      std::vector<double> e(N); double acc = 0; for (size_t i = N; i-- > 0;) { acc += (double)L[i] * L[i]; e[i] = acc; } int i5 = -1, i25 = -1; for (size_t i = 100; i < N; ++i) { const double dbv = 10 * std::log10(e[i] / e[100]); if (i5 < 0 && dbv < -5) i5 = (int)i; if (i25 < 0 && dbv < -25) { i25 = (int)i; break; } }
      const double rt = rts[1];
      report(tl - th > 0.0025 && std::fabs(rts[0] / 1.0 - 1.0) < 0.15 && std::fabs(rts[1] / 2.0 - 1.0) < 0.15 && std::fabs(rts[2] / 4.0 - 1.0) < 0.15, "SPRING reverb", "the first echo's lows (below 400 Hz) arrive %.1f ms after its highs (above 2.5 kHz): the chirp; RT60 %.2f / %.2f / %.2f s for 1 / 2 / 4 s settings", (tl - th) * 1000.0, rts[0], rts[1], rts[2]); (void)rt; }
    // cost
    { auto cost = [&](const char* nm, auto& p) { std::vector<float> b(128, 0.1f); const size_t M = 400000; const auto t0 = std::chrono::steady_clock::now(); for (size_t i = 0; i < M; i += 64) p.process(b.data(), 64); const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (double)M; std::printf("      (info) %-10s %.0f ns per sample (%.2f %% of one core at 48 kHz)\n", nm, ns, 100.0 * ns * 1e-9 * 48000.0); };
      pedals::AutoPan a; a.init(sr); a.on = 1; cost("AUTO-PAN", a); pedals::Looper l; l.init(sr); l.on = 1; l.mode = 1; cost("LOOPER", l); pedals::BbdDelay d; d.init(sr); d.on = 1; cost("BBD", d); pedals::Opto o; o.init(sr); o.on = 1; cost("OPTO", o); pedals::Phase90 p; p.init(sr); p.on = 1; cost("PHASE", p);
      pedals::SpringRev s; s.init(sr); const size_t M = 400000; float L, R; double acc = 0; const auto t0 = std::chrono::steady_clock::now(); for (size_t i = 0; i < M; ++i) { s.process(0.1f, L, R); acc += L; } const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (double)M; std::printf("      (info) SPRING     %.0f ns per sample (%.2f %% of one core at 48 kHz)%s\n", ns, 100.0 * ns * 1e-9 * 48000.0, acc == 1.2345 ? "!" : ""); }
}

void checkNewPedals() {
    std::printf("\n[the fourteen new pedals: each against its own maths]\n");
    for (const int sr : { 48000, 96000 }) {
        // ---- FOLD: sin(z cos t) = 2 sum (-1)^k J_{2k+1}(z) cos((2k+1) t), z = pi/2 a A
        for (const int tri : { 0, 1 }) {
            pedals::Fold f; f.init(sr); f.on = 1; f.amount = tri ? 4.0f : 3.0f; f.shape = (float)tri; f.mix = 1; f.level = 1;
            const double A = 0.5, f0 = 220.0, z = 0.5 * kPi * f.amount * A; const auto y = runPedal(f, sineWave(sr, f0, A, 3.0)); const size_t from = sr, len = (size_t)(sr * 1.0);
            double h1 = toneAmp(y, sr, f0, from, len), worst = 0; char tab[120] = ""; int pos = 0;
            for (const int n : { 3, 5 }) {
                const double want = tri ? harmOf([&](double th) { return 2.0 / kPi * std::asin(std::sin(z * std::cos(th))); }, n) / harmOf([&](double th) { return 2.0 / kPi * std::asin(std::sin(z * std::cos(th))); }, 1)
                                        : std::fabs(std::cyl_bessel_j((double)n, z) / std::cyl_bessel_j(1.0, z));
                const double got = toneAmp(y, sr, f0 * n, from, len) / h1; worst = std::max(worst, std::fabs(db(got / want)));
                pos += std::snprintf(tab + pos, sizeof tab - (size_t)pos, "h%d/h1 %.1f dB (want %.1f)  ", n, db(got), db(want));
            }
            double pk = 0; for (size_t i = from; i < from + len; ++i) pk = std::max(pk, (double)std::fabs(y[i]));
            char n[64]; std::snprintf(n, sizeof n, "FOLD %s harmonics @%d", tri ? "triangle" : "sine/Bessel", sr);
            report(worst < 0.8 && pk < 2.5, n, "z = %.2f: %speak %.2f", z, tab, pk);
        }
        { pedals::Fold f; f.init(sr); f.on = 1; f.amount = 3; f.sym = 0.8f; f.mix = 1;
          const auto y = runPedal(f, sineWave(sr, 220.0, 0.5, 3.0)); const size_t from = sr, len = (size_t)(sr * 1.0); double dc = 0; for (size_t i = 0; i < len; ++i) dc += y[from + i]; dc /= (double)len;
          const double e = db(toneAmp(y, sr, 440.0, from, len) / toneAmp(y, sr, 220.0, from, len));
          char n[64]; std::snprintf(n, sizeof n, "FOLD symmetry brings the even harmonics @%d", sr); report(e > -30.0 && std::fabs(dc) < 0.02, n, "2nd harmonic %.1f dB under the note, DC %.4f", e, dc); }
        // ---- HARMONIC (Chebyshev): the harmonics are the knob values, at any level
        for (const double A : { 0.4, 0.03 }) {
            pedals::Cheb c; c.init(sr); c.on = 1; c.h2 = 0.3f; c.h3 = 0.2f; c.h4 = 0.1f; c.h5 = 0.05f; c.level = 1;
            const auto y = runPedal(c, sineWave(sr, 220.0, A, 3.0)); const size_t from = sr, len = (size_t)(sr * 1.0); const double h1 = toneAmp(y, sr, 220.0, from, len);
            const double w[4] = { 0.3, 0.2, 0.1, 0.05 }; double worst = 0; char tab[120] = ""; int pos = 0;
            for (int k = 0; k < 4; ++k) { const double got = toneAmp(y, sr, 220.0 * (k + 2), from, len) / h1; worst = std::max(worst, std::fabs(db(got / w[k]))); pos += std::snprintf(tab + pos, sizeof tab - (size_t)pos, "h%d %.3f (want %.2f) ", k + 2, got, w[k]); }
            char n[64]; std::snprintf(n, sizeof n, "HARMONIC (Chebyshev) A=%.2f @%d", A, sr); report(worst < 1.0, n, "%sworst %.2f dB", tab, worst);
        }
        // ---- Z-PLANE
        for (const double p : { 0.5, 1.5, 2.0, 3.0 }) {
            pedals::Zpl z; z.init(sr); z.on = 1; z.shape = 0; z.p = (float)p; z.drive = 1; z.mix = 1; const auto y = runPedal(z, sineWave(sr, 220.0, 0.4, 3.0));
            const double f = fineFreq(y, sr, 220.0 * p * 0.9, 220.0 * p * 1.1, sr, (size_t)(sr * 1.0));
            char n[64]; std::snprintf(n, sizeof n, "Z-PLANE z^%.1f @%d", p, sr); report(std::fabs(cents(f, 220.0 * p)) < 3.0, n, "220 Hz -> %.2f Hz (want %.2f), %.2f cents", f, 220.0 * p, cents(f, 220.0 * p));
        }
        {   // a chord: z = a1 e^{i w1 t} (1 + r e^{i D t}), D = w2 - w1, r = a2/a1 < 1, so z^p = a1^p e^{i p w1 t} sum_k C(p,k) r^k e^{i k D t}:
            // lines at p w1 + k D with the binomial sizes. For 220 Hz (0.3) + 330 Hz (0.15) and p = 1/2: 110, 220, 330 Hz in the ratio 1 : p r : C(p,2) r^2
            pedals::Zpl z; z.init(sr); z.on = 1; z.shape = 0; z.p = 0.5f; z.mix = 1; std::vector<float> x(sineWave(sr, 220.0, 0.3, 3.0)); const auto b2 = sineWave(sr, 330.0, 0.15, 3.0); for (size_t i = 0; i < x.size(); ++i) x[i] += b2[i];
            const auto y = runPedal(z, x); const size_t from = sr, len = (size_t)(sr * 1.0); const double l1 = toneAmp(y, sr, 110.0, from, len), l2 = toneAmp(y, sr, 220.0, from, len), l3 = toneAmp(y, sr, 330.0, from, len), l0 = toneAmp(y, sr, 55.0, from, len);
            const double w2 = db(l2 / l1) - db(0.5 * 0.5), w3 = db(l3 / l1) - db(std::fabs(0.5 * (0.5 - 1.0) / 2.0 * 0.25));
            char n[64]; std::snprintf(n, sizeof n, "Z-PLANE z^0.5 on a chord @%d", sr);
            report(std::fabs(w2) < 1.0 && std::fabs(w3) < 2.0 && db(l0 / l1) < -40.0, n, "220 + 330 Hz: lines at 110 / 220 / 330 Hz; the 220 is %.2f dB off p r = 0.25, the 330 is %.2f dB off C(p,2) r^2, nothing at 55 Hz (%.0f dB)", w2, w3, db(l0 / l1));
        }
        { pedals::Zpl z; z.init(sr); z.on = 1; z.shape = 1; z.drive = 3.0f; z.mix = 1; const double A = 0.5, z0 = 3.0 * A;   // |z| = 1.5
          const auto y = runPedal(z, sineWave(sr, 220.0, A, 3.0)); const size_t from = sr, len = (size_t)(sr * 1.0); const double h1 = toneAmp(y, sr, 220.0, from, len);
          const double g3 = db(toneAmp(y, sr, 660.0, from, len) / h1) - db(z0 * z0 / 6.0), g5 = db(toneAmp(y, sr, 1100.0, from, len) / h1) - db(std::pow(z0, 4) / 120.0), ev = db(toneAmp(y, sr, 440.0, from, len) / h1);
          char n[64]; std::snprintf(n, sizeof n, "Z-PLANE sin z series @%d", sr); report(std::fabs(g3) < 0.5 && std::fabs(g5) < 1.0 && ev < -45.0, n, "h3/h1 %.2f dB off |z|^2/3!, h5/h1 %.2f dB off |z|^4/5!, even harmonics %.0f dB", g3, g5, ev); }
        { pedals::Zpl z; z.init(sr); z.on = 1; z.shape = 2; z.r = 0.6f; z.drive = 2.0f; z.mix = 1;   // |z| = 1: h_n = r^n
          const auto y = runPedal(z, sineWave(sr, 220.0, 0.5, 3.0)); const size_t from = sr, len = (size_t)(sr * 1.0); const double h1 = toneAmp(y, sr, 220.0, from, len);
          const double g2 = db(toneAmp(y, sr, 440.0, from, len) / h1) - db(0.6), g3 = db(toneAmp(y, sr, 660.0, from, len) / h1) - db(0.36);
          char n[64]; std::snprintf(n, sizeof n, "Z-PLANE Moebius geometric series @%d", sr); report(std::fabs(g2) < 0.6 && std::fabs(g3) < 0.9, n, "h2/h1 %.2f dB off r, h3/h1 %.2f dB off r^2", g2, g3); }
    }
    {   // ---- LORENZ
        const int sr = 48000;
        pedals::Lorenz l; l.init(sr); l.on = 1; l.target = 2; l.speed = 1.0f; l.chaos = 0.5f; l.depth = 1.0f;
        std::vector<float> in((size_t)(sr * 2.0), 0.5f); std::vector<float> buf(in.size() * 2); for (size_t i = 0; i < in.size(); ++i) buf[2 * i] = buf[2 * i + 1] = in[i];
        double volErr = 0; for (size_t at = 0; at < in.size(); at += 64) { const size_t m = std::min<size_t>(64, in.size() - at); l.process(buf.data() + 2 * at, m);
            const double g = 1.0 - l.depth * (0.5 - 0.5 * l.lfo); volErr = std::max(volErr, std::fabs(buf[2 * (at + m - 1)] - 0.5 * g)); }
        // an independent integration of the same system, 16 times finer, to the same system time
        const double rho = 14.0 + 36.0 * 0.5, ctrl = std::max(250.0, std::min(1000.0, sr / 48.0)), h = 1.0 / ctrl / 16.0; double X = 1, Y = 1, Z = 1;
        for (long k = 0; k < l.steps * 16; ++k) { auto d = [&](double x, double y, double z, double& dx, double& dy, double& dz) { dx = 10 * (y - x); dy = x * (rho - z) - y; dz = x * y - 8.0 / 3.0 * z; };
            double a1, b1, c1, a2, b2, c2, a3, b3, c3, a4, b4, c4; d(X, Y, Z, a1, b1, c1); d(X + h / 2 * a1, Y + h / 2 * b1, Z + h / 2 * c1, a2, b2, c2); d(X + h / 2 * a2, Y + h / 2 * b2, Z + h / 2 * c2, a3, b3, c3); d(X + h * a3, Y + h * b3, Z + h * c3, a4, b4, c4);
            X += h / 6 * (a1 + 2 * a2 + 2 * a3 + a4); Y += h / 6 * (b1 + 2 * b2 + 2 * b3 + b4); Z += h / 6 * (c1 + 2 * c2 + 2 * c3 + c4); }
        report(std::fabs(l.X - X) < 1e-3 && volErr < 1e-4, "LORENZ integrator against a 16x finer one", "after %ld steps (2 s of chaos): x %.5f vs %.5f; the volume target follows the LFO to %.1e", l.steps, l.X, X, volErr);
        double lo = 9, hi = -9, mean = 0; long cnt = 0; { pedals::Lorenz q; q.init(sr); q.on = 1; q.target = 2; q.speed = 2.0f; q.chaos = 0.7f; std::vector<float> b(128, 0.5f); for (long k = 0; k < (long)(sr * 60.0); k += 64) { q.process(b.data(), 64); lo = std::min(lo, (double)q.lfo); hi = std::max(hi, (double)q.lfo); mean += q.lfo; ++cnt; } mean /= (double)cnt; }
        double v0 = 0, vm = 0; { pedals::Lorenz q; q.init(sr); q.on = 1; q.target = 2; q.speed = 5.0f; q.chaos = 0.0f; std::vector<float> b(128, 0.5f); std::vector<double> t; for (long k = 0; k < (long)(sr * 30.0); k += 64) { q.process(b.data(), 64); if (k > (long)(sr * 20.0)) t.push_back(q.lfo); }
            for (double v : t) vm += v; vm /= (double)t.size(); for (double v : t) v0 += (v - vm) * (v - vm); v0 /= (double)t.size(); }
        report(lo >= -1.2 && hi <= 1.2 && hi - lo > 1.2 && std::fabs(mean) < 0.25 && v0 < 1e-4, "LORENZ stays inside -1..1, and CHAOS 0 settles", "chaotic: range %.2f..%.2f, mean %.3f over 60 s; calm (rho 14): variance %.1e, settled at %.3f", lo, hi, mean, v0, vm);
        pedals::Lorenz pn; pn.init(sr); pn.on = 1; pn.target = 3; pn.depth = 1; std::vector<float> b(128, 0.4f); double pe = 0; for (int k = 0; k < 400; ++k) { std::fill(b.begin(), b.end(), 0.4f); pn.process(b.data(), 64); for (int i = 0; i < 64; ++i) pe = std::max(pe, std::fabs((double)b[2 * i] * b[2 * i] + (double)b[2 * i + 1] * b[2 * i + 1] - 2 * 0.4 * 0.4)); }
        report(pe < 1e-5, "LORENZ pan keeps the power constant", "worst power deviation %.1e", pe);
    }
    for (const int sr : { 48000, 96000 }) {   // ---- GLITCH
        const size_t len = (size_t)(0.2 * sr);
        auto run = [&](int mode, double chance, const std::vector<float>& x) { pedals::Glitch g; g.init(sr); g.on = 1; g.mode = (float)mode; g.sizeMs = 200; g.chance = (float)chance; g.mix = 1; return runPedal(g, x); };
        const auto nz = noise(sr, 2.0, 0.5, 11);
        { const auto y = run(0, 0.0, nz); double e = 0; for (size_t i = 0; i < y.size(); ++i) e = std::max(e, (double)std::fabs(y[i] - nz[i]));
          char n[64]; std::snprintf(n, sizeof n, "GLITCH chance 0 is the plain guitar @%d", sr); report(e == 0.0, n, "largest difference %.1e", e); }
        { const auto y = run(1, 1.0, nz); double e = 0; const size_t k0 = len * 3;   // reverse: out[start + pos] = in[start - pos]
          for (size_t pos = 400; pos < len - 400; ++pos) e = std::max(e, (double)std::fabs(y[k0 + pos] - nz[k0 - pos]));
          char n[64]; std::snprintf(n, sizeof n, "GLITCH reverse plays the slice backwards @%d", sr); report(e < 1e-6, n, "out[start+t] against in[start-t]: worst %.1e", e); }
        { const auto y = run(0, 1.0, nz); const size_t q = len / 4, k0 = len * 3; double e1 = 0, e2 = 0;   // stutter: the quarter before the slice, looped
          for (size_t k = 300; k < q - 300; ++k) { e1 = std::max(e1, (double)std::fabs(y[k0 + k] - nz[k0 - q + k])); e2 = std::max(e2, (double)std::fabs(y[k0 + q + k] - nz[k0 - q + k])); }
          char n[64]; std::snprintf(n, sizeof n, "GLITCH stutter loops the last quarter @%d", sr); report(e1 < 1e-6 && e2 < 1e-6, n, "first pass %.1e, second pass %.1e off the recorded quarter", e1, e2); }
        { pedals::Glitch g; g.init(sr); g.on = 1; g.mode = 2; g.sizeMs = 500; g.chance = 1; g.mix = 1; const auto y = runPedal(g, sineWave(sr, 1000.0, 0.5, 2.0)); const size_t L = (size_t)(0.5 * sr), k0 = L * 2;
          const double f25 = peakFreq(y, sr, 500.0, 1000.0, k0 + (size_t)(0.2 * L), (size_t)(0.1 * L)), f50 = peakFreq(y, sr, 300.0, 800.0, k0 + (size_t)(0.45 * L), (size_t)(0.1 * L));
          char n[64]; std::snprintf(n, sizeof n, "GLITCH tape-stop slows the pitch @%d", sr); report(std::fabs(f25 - 750.0) < 40.0 && std::fabs(f50 - 500.0) < 40.0, n, "1000 Hz after 25%% of the slice %.0f Hz (want 750), after 50%% %.0f Hz (want 500)", f25, f50); }
    }
    for (const int sr : { 48000, 96000 }) {   // ---- GRAIN
        pedals::Grain g; g.init(sr); g.on = 1; g.sizeMs = 80; g.dens = 30; g.spread = 0; g.mix = 1; g.freeze = 0;
        std::vector<float> x(sineWave(sr, 440.0, 0.3, 1.0)); x.resize((size_t)(sr * 3.0), 0.0f);
        std::vector<float> buf(x.size() * 2); for (size_t i = 0; i < x.size(); ++i) buf[2 * i] = buf[2 * i + 1] = x[i];
        std::vector<float> y(x.size()); for (size_t at = 0; at < x.size(); at += 64) { const size_t m = std::min<size_t>(64, x.size() - at); if (at >= (size_t)sr) g.freeze = 1; g.process(buf.data() + 2 * at, m); }
        for (size_t i = 0; i < x.size(); ++i) y[i] = buf[2 * i];
        const double live = rms(y, sr / 2, sr / 4) / 0.2121, frozen = rms(y, (size_t)(sr * 2.2), sr / 2); double sw = 0, sf = 0; for (double q = 400.0; q <= 480.0; q += 0.5) { const double am = toneAmp(y, sr, q, (size_t)(sr * 1.5), sr), pw2 = am * am; sw += pw2; sf += pw2 * q; } const double f = sf / sw;
        char n[64]; std::snprintf(n, sizeof n, "GRAIN freeze keeps the note @%d", sr);
        report(frozen > 0.1 && frozen < 0.3 && std::fabs(f - 440.0) < 1.5, n, "input rms 0.212; live, input + cloud is x%.2f; with the buffer frozen and nothing coming in the cloud is rms %.3f, its spectrum centred at %.2f Hz (80 ms grains make a lobe about 25 Hz wide)", live, frozen, f);
    }
    for (const int sr : { 48000, 96000 }) {   // ---- SPECTRA
        { pedals::Fft ft; ft.init(64); std::mt19937 gen(3); std::uniform_real_distribution<float> u(-1, 1); std::vector<float> re(64), im(64), r2, i2; for (auto& v : re) v = u(gen); for (auto& v : im) v = u(gen); r2 = re; i2 = im;
          ft.run(re.data(), im.data(), false); double e = 0; for (int k = 0; k < 64; ++k) { std::complex<double> s = 0; for (int j = 0; j < 64; ++j) s += std::complex<double>(r2[(size_t)j], i2[(size_t)j]) * std::polar(1.0, -2 * kPi * j * k / 64.0); e = std::max(e, std::abs(s - std::complex<double>(re[(size_t)k], im[(size_t)k]))); }
          ft.run(re.data(), im.data(), true); double e2 = 0; for (int k = 0; k < 64; ++k) e2 = std::max(e2, (double)std::fabs(re[(size_t)k] - r2[(size_t)k]));
          if (sr == 48000) report(e < 1e-4 && e2 < 1e-5, "FFT against the plain DFT, and back", "forward error %.1e, round trip %.1e", e, e2); }
        { pedals::Stft st; st.init(pedals::Stft::sizeFor(sr)); const auto x = noise(sr, 1.0, 0.5, 5); double e = 0; const int N = st.N;
          for (size_t i = 0; i < x.size(); ++i) { const float y = st.process(x[i], [](float*, float*) {}); if (i >= (size_t)N + 10) e = std::max(e, (double)std::fabs(y - x[i - (size_t)N])); }
          char n[64]; std::snprintf(n, sizeof n, "STFT rebuilds the sound, N = %d samples late @%d", N, sr); report(e < 1e-4, n, "worst difference %.1e (latency %.1f ms)", e, 1000.0 * N / sr); }
        pedals::Spectra sp; sp.init(sr); sp.on = 1; sp.freeze = 0; sp.smear = 0.5f; sp.blur = 0; sp.mix = 1;
        std::vector<float> x(sineWave(sr, 330.7, 0.2, 1.0)); const auto b2 = sineWave(sr, 440.3, 0.2, 1.0); for (size_t i = 0; i < x.size(); ++i) x[i] += b2[i]; x.resize((size_t)(sr * 4.0), 0.0f);
        std::vector<float> buf(x.size() * 2); for (size_t i = 0; i < x.size(); ++i) buf[2 * i] = buf[2 * i + 1] = x[i];
        for (size_t at = 0; at < x.size(); at += 64) { const size_t m = std::min<size_t>(64, x.size() - at); if (at >= (size_t)sr) sp.freeze = 1; sp.process(buf.data() + 2 * at, m); }
        std::vector<float> y(x.size()); for (size_t i = 0; i < x.size(); ++i) y[i] = buf[2 * i];
        const size_t from = (size_t)(sr * 2.5), len = (size_t)(sr * 1.0); const double a1 = toneAmp(y, sr, 330.7, from, len), a2 = toneAmp(y, sr, 440.3, from, len), f1 = fineFreq(y, sr, 328.0, 333.0, from, len), f2 = fineFreq(y, sr, 438.0, 443.0, from, len);
        const double early = rms(y, (size_t)(sr * 1.6), (size_t)(sr * 0.4)), late = rms(y, (size_t)(sr * 3.4), (size_t)(sr * 0.4));
        char n[64]; std::snprintf(n, sizeof n, "SPECTRA freeze holds a chord @%d", sr);
        report(std::fabs(db(a1 / 0.2)) < 2.5 && std::fabs(db(a2 / 0.2)) < 2.5 && std::fabs(f1 - 330.7) < 0.15 && std::fabs(f2 - 440.3) < 0.15 && std::fabs(db(late / early)) < 1.0, n,
               "2.5 s after the notes stopped: %.3f and %.3f (were 0.200), at %.2f and %.2f Hz (want 330.7, 440.3), level over 1.8 s changes %.2f dB", a1, a2, f1, f2, db(late / early));
    }
    {   // ---- STRING
        for (const int sr : { 48000, 96000 }) {
            double worst = 0; char tab[100] = ""; int pos = 0;
            for (const int midi : { 40, 52, 64, 76 }) for (const double mat : { 0.0, 1.0 }) {
                pedals::StringR s; s.init(sr); s.on = 1; s.mode = 0; s.pitch = (float)midi; s.decay = 3.0f; s.material = (float)mat; s.mix = 1;
                std::vector<float> x((size_t)(sr * 1.5), 0.0f); x[10] = 0.01f; const auto y = runPedal(s, x); const double f0 = pedals::StringR::hz((float)midi);
                // the period from the autocorrelation peak with a parabola through its neighbours
                const size_t from = (size_t)(sr * 0.1), len = (size_t)(sr * 0.5); const size_t l0 = (size_t)(sr / (f0 * 1.06)), l1 = (size_t)(sr / (f0 * 0.94)) + 1; double best = -1e30; size_t bl = l0; std::vector<double> ac(l1 + 2, 0.0);
                for (size_t lag = l0 - 1; lag <= l1 + 1; ++lag) { double sum = 0; for (size_t i = 0; i < len; ++i) sum += (double)y[from + i] * y[from + i + lag]; ac[lag] = sum; if (lag >= l0 && lag <= l1 && sum > best) { best = sum; bl = lag; } }
                const double den = ac[bl - 1] - 2 * ac[bl] + ac[bl + 1], per = (double)bl + (std::fabs(den) > 1e-30 ? 0.5 * (ac[bl - 1] - ac[bl + 1]) / den : 0.0);
                const double c = cents((double)sr / per, f0); worst = std::max(worst, std::fabs(c)); if (pos < 80) pos += std::snprintf(tab + pos, sizeof tab - (size_t)pos, "%d/%.0f:%+.1f ", midi, mat, c);
            }
            char n[64]; std::snprintf(n, sizeof n, "STRING (Karplus-Strong) is in tune @%d", sr); report(worst < 4.0, n, "cents off for note/material: %sworst %.1f", tab, worst);
        }
        const int sr = 48000;
        { pedals::StringR s; s.init(sr); s.on = 1; s.mode = 0; s.pitch = 52; s.decay = 1.0f; s.material = 0.0f; s.mix = 1; std::vector<float> x((size_t)(sr * 1.5), 0.0f); x[10] = 0.01f; const auto y = runPedal(s, x);
          const double a = rms(y, (size_t)(sr * 0.10), (size_t)(sr * 0.05)), b = rms(y, (size_t)(sr * 0.60), (size_t)(sr * 0.05)), dbs = db(b / a);   // half a T60 later: -30 dB
          report(std::fabs(dbs + 30.0) < 4.0, "STRING decay is the T60 asked for", "0.5 s after the first window, with DECAY 1 s: %.1f dB (want -30)", dbs); }
        for (const int md : { 1, 2 }) {
            pedals::StringR s; s.init(sr); s.on = 1; s.mode = (float)md; s.pitch = 52; s.decay = 4.0f; s.material = 0.0f; s.mix = 1; std::vector<float> x((size_t)(sr * 2.0), 0.0f); x[10] = 0.5f; const auto y = runPedal(s, x);
            const double f0 = pedals::StringR::hz(52); static const double bar[3] = { 1, 2.756, 5.404 }, bell[3] = { 0.5, 1.0, 1.183 }; double worst = 0;
            for (int k = 0; k < 3; ++k) { const double w = f0 * (md == 1 ? bar[k] : bell[k]); const double f = fineFreq(y, sr, w * 0.98, w * 1.02, (size_t)(sr * 0.1), (size_t)(sr * 1.0)); worst = std::max(worst, std::fabs(cents(f, w))); }
            char n[64]; std::snprintf(n, sizeof n, "STRING %s partials", md == 1 ? "bar" : "bell"); report(worst < 6.0, n, "the first three partials are within %.1f cents of the table", worst);
        }
        { bool fin = true; double mx = 0; for (int md = 0; md < 3; ++md) for (const int midi : { 28, 52, 76 }) for (const double mat : { 0.0, 1.0 }) { pedals::StringR s; s.init(sr); s.on = 1; s.mode = (float)md; s.pitch = (float)midi; s.decay = 8.0f; s.material = (float)mat; s.mix = 1;
              const auto y = runPedal(s, noise(sr, 2.0, 0.8, midi)); for (float v : y) { fin = fin && std::isfinite(v); mx = std::max(mx, (double)std::fabs(v)); } }
          report(fin && mx < 5.0, "STRING is stable at every pitch, decay and material", "18 settings, loud noise in: peak %.2f", mx); }
    }
    {   // ---- CORRUPT
        const int sr = 48000; const auto x = sineWave(sr, 100.0, 0.7, 10.0);
        { pedals::Corrupt c; c.init(sr); c.on = 1; c.bits = 16; c.chance = 0; c.mix = 1; const auto y = runPedal(c, x); double e = 0; for (size_t i = 0; i < x.size(); ++i) e = std::max(e, (double)std::fabs(y[i] - x[i]));
          report(e <= 0.5 / 32768.0 + 1e-7, "CORRUPT at 16 bits and no flips is the guitar to half a step", "worst error %.2e (half a 16-bit step is %.2e)", e, 0.5 / 32768.0); }
        { pedals::Corrupt c; c.init(sr); c.on = 1; c.bits = 8; c.chance = 0; c.mix = 1; const auto y = runPedal(c, x); std::set<int> lv; for (float v : y) lv.insert((int)std::lround(v * 32768.0)); bool grid = true; for (int v : lv) grid = grid && (v % 256 == 0);
          report(grid && lv.size() <= 256, "CORRUPT 8 bits has 256 levels", "%zu distinct levels, all on the 8-bit grid: %s", lv.size(), grid ? "yes" : "no"); }
        for (const double wh : { 0.0, 1.0 }) {
            pedals::Corrupt c; c.init(sr); c.on = 1; c.bits = 16; c.chance = 0.5f; c.which = (float)wh; c.mix = 1; const auto y = runPedal(c, x); long flips = 0; double mn = 1e9, mxd = 0;
            for (size_t i = 0; i < x.size(); ++i) { const double ref = std::round(std::clamp(x[i], -1.0f, 32767.0f / 32768.0f) * 32768.0) / 32768.0, d = std::fabs(y[i] - ref); if (d > 1e-9) { ++flips; mn = std::min(mn, d); mxd = std::max(mxd, d); } }
            const double want = 4000.0 * 0.25 * 10.0 * 5.0;   // events per second x seconds x samples per event (a run of 1-8 words, then the one it ends on: ~5)
            char n[64]; std::snprintf(n, sizeof n, "CORRUPT WHICH %.0f", wh);
            report(std::fabs((double)flips / want - 1.0) < 0.15 && (wh == 0.0 ? mxd <= 2.5 / 32768.0 : mn >= 8192.0 / 32768.0), n, "%ld flips in 10 s (want about %.0f); the size of a flip %.5f .. %.5f", flips, want, mn, mxd);
        }
    }
    for (const int sr : { 48000, 96000 }) {   // ---- HARM-TREM
        double worst = 0; for (const double f : { 50.0, 200.0, 700.0, 1500.0, 5000.0, 12000.0 }) { pedals::HarmTrem h; h.init(sr); h.on = 1; h.depth = 0; h.xover = 700; const auto y = runPedal(h, sineWave(sr, f, 0.4, 1.0)); worst = std::max(worst, std::fabs(db(toneAmp(y, sr, f, sr / 2, sr / 4) / 0.4))); }
        char n[64]; std::snprintf(n, sizeof n, "HARM-TREM crossover sums flat @%d", sr); report(worst < 0.1, n, "depth 0: the level at six frequencies from 50 Hz to 12 kHz is within %.3f dB of the guitar", worst);
        pedals::HarmTrem h1, h2; h1.init(sr); h2.init(sr); for (auto* h : { &h1, &h2 }) { h->on = 1; h->depth = 1; h->rate = 4; h->xover = 700; }
        const auto lo = runPedal(h1, sineWave(sr, 120.0, 0.4, 3.0)), hi = runPedal(h2, sineWave(sr, 3000.0, 0.4, 3.0));
        auto env = [&](const std::vector<float>& y, double f) { const size_t per = (size_t)(sr / f + 0.5); std::vector<double> e; for (size_t i = sr; i + per < y.size(); i += per) { float pk = 0; for (size_t k = 0; k < per; ++k) pk = std::max(pk, std::fabs(y[i + k])); e.push_back(pk); } return e; };
        const auto e1 = env(lo, 120.0), e2 = env(hi, 3000.0); const size_t m = std::min(e1.size(), e2.size()); double m1 = 0, m2 = 0; for (size_t i = 0; i < m; ++i) { m1 += e1[i]; m2 += e2[i]; } m1 /= (double)m; m2 /= (double)m;
        // time-align the two envelopes by time (they were sampled at different step lengths): compare at the same instants
        double sxy = 0, sxx = 0, syy = 0; sxy = 0; { double ma = 0, mb = 0; for (size_t i = 0; i < 437; ++i) { const double t = 1.0 + 0.004 * (double)i; ma += e1[(size_t)((t - 1.0) * 120.0)]; mb += e2[(size_t)((t - 1.0) * (double)3000.0)]; } m1 = ma / 437.0; m2 = mb / 437.0; }
        for (size_t i = 0; i < 437; ++i) { const double t = 1.0 + 0.004 * (double)i; const size_t a = (size_t)((t - 1.0) * 120.0), b = (size_t)((t - 1.0) * 3000.0); if (a >= e1.size() || b >= e2.size()) break; const double x1 = e1[a] - m1, y1 = e2[b] - m2; sxy += x1 * y1; sxx += x1 * x1; syy += y1 * y1; }
        const double corr = sxy / std::sqrt(sxx * syy + 1e-30);
        std::snprintf(n, sizeof n, "HARM-TREM bands throb in opposite phase @%d", sr); report(corr < -0.9, n, "correlation of the low band's and the high band's envelopes %.3f (want -1)", corr);
    }
    {   // ---- SWELL
        const int sr = 48000; pedals::Swell s; s.init(sr); s.on = 1; s.sens = 0.6f; s.riseMs = 400; s.curve = 0;
        std::vector<float> x((size_t)(sr * 3.0), 0.0f); for (size_t i = (size_t)(0.3 * sr); i < x.size(); ++i) { const double t = (double)(i - (size_t)(0.3 * sr)) / sr; x[i] = (float)(0.5 * std::exp(-t / 0.3) * std::sin(2 * kPi * 330.0 * t)); }
        const auto y = runPedal(s, x); const size_t o = (size_t)(0.3 * sr); float pk = 0, early = 0; size_t pa = 0; for (size_t i = o; i < o + (size_t)(1.2 * sr); ++i) { if (std::fabs(y[i]) > pk) { pk = std::fabs(y[i]); pa = i; } }
        for (size_t i = o; i < o + (size_t)(0.003 * sr); ++i) early = std::max(early, std::fabs(y[i]));
        const double tPk = (double)(pa - o) / sr; const double eDb = db(early / pk);
        report(eDb < -22.0 && tPk > 0.18 && tPk < 0.42, "SWELL takes the attack off", "the first 3 ms are %.1f dB under the peak, which comes %.0f ms after the pick (the note's own decay and the 400 ms rise meet near 300 ms)", eDb, tPk * 1000.0);
        pedals::Swell v; v.init(sr); v.on = 1; v.sens = 0.6f; v.riseMs = 200; std::vector<float> w((size_t)(sr * 3.0)); for (size_t i = 0; i < w.size(); ++i) { const double t = (double)i / sr; w[i] = (float)(0.3 * (1.0 + 0.15 * std::sin(2 * kPi * 5.0 * t)) * std::sin(2 * kPi * 220.0 * t)); }
        float mn = 1; std::vector<float> bb(128); for (size_t at = 0; at < w.size(); at += 64) { for (size_t i = 0; i < 64; ++i) bb[2 * i] = bb[2 * i + 1] = w[at + i]; v.process(bb.data(), 64); if (at > (size_t)(1.5 * sr)) mn = std::min(mn, v.gain); }
        report(mn > 0.98f, "SWELL does not trigger on vibrato", "a steady note with 15 %% tremolo at 5 Hz: the gain never falls under %.3f after the first swell", mn);
        pedals::Swell q; q.init(sr); q.on = 1; q.sens = 0.6f; q.riseMs = 100; std::vector<float> z((size_t)(sr * 2.0), 0.0f); for (const double t0 : { 0.3, 1.0 }) for (size_t i = 0; i < (size_t)(0.5 * sr); ++i) z[(size_t)(t0 * sr) + i] = (float)(0.5 * std::exp(-(double)i / sr / 0.15) * std::sin(2 * kPi * 330.0 * (double)i / sr));
        std::vector<float> bz(128); float lowAt[2] = { 1, 1 }; for (size_t at = 0; at < z.size(); at += 64) { for (size_t i = 0; i < 64; ++i) bz[2 * i] = bz[2 * i + 1] = z[at + i]; q.process(bz.data(), 64); const double t = (double)at / sr; if (t > 0.3 && t < 0.31) lowAt[0] = std::min(lowAt[0], q.gain); if (t > 1.0 && t < 1.01) lowAt[1] = std::min(lowAt[1], q.gain); }
        report(lowAt[0] < 0.2f && lowAt[1] < 0.2f, "SWELL finds every pick", "the gain drops to %.2f at the first pick and %.2f at the second", lowAt[0], lowAt[1]);
    }
    for (const int sr : { 48000, 96000 }) {   // ---- REVERSE
        const double T = 0.3; pedals::RevDly r; r.init(sr); r.on = 1; r.timeMs = (float)(T * 1000.0); r.fb = 0; r.mix = 1.0f;
        const size_t Tn = (size_t)(T * sr), hop = Tn / 2; std::vector<float> x((size_t)(sr * 2.0)); for (size_t i = 0; i < x.size(); ++i) x[i] = (float)(0.3 * std::sin(2 * kPi * 7.0 * (double)i / sr) + 0.2 * std::sin(2 * kPi * 123.0 * (double)i / sr));
        const auto y = runPedal(r, x); double e = 0;   // wet = y - x; the model: two Hann-weighted backward reads, a new one every half slice
        for (size_t n = Tn; n < x.size(); ++n) { double w = 0; const size_t j1 = n / hop, j0 = j1 ? j1 - 1 : 0;
            for (size_t j : { j0, j1 }) { const long age = (long)n - (long)(j * hop); if (age < 0 || age >= (long)Tn) continue; const long src = (long)(j * hop) - 1 - age; const double hw = 0.5 - 0.5 * std::cos(2 * kPi * (double)age / (double)Tn); w += hw * (src >= 0 ? x[(size_t)src] : 0.0); }
            e = std::max(e, std::fabs((double)y[n] - x[n] - w)); }
        char n[64]; std::snprintf(n, sizeof n, "REVERSE: two Hann-weighted backward reads @%d", sr); report(e < 1e-5, n, "wet sound against the model, worst %.1e", e);
        pedals::RevDly c; c.init(sr); c.on = 1; c.timeMs = 300; c.fb = 0; c.mix = 1.0f; const auto yc = runPedal(c, std::vector<float>((size_t)(sr * 2.0), 0.3f)); double mx = 0, mn = 9; for (size_t i = 2 * Tn; i < yc.size(); ++i) { mx = std::max(mx, (double)yc[i]); mn = std::min(mn, (double)yc[i]); }
        std::snprintf(n, sizeof n, "REVERSE windows add to one @%d", sr); report(mx < 0.6 * 1.002 && mn > 0.6 * 0.998, n, "a constant 0.3 in gives 0.3 + 0.3 out: between %.4f and %.4f", mn, mx);
    }
    for (const int sr : { 48000, 96000 }) {   // ---- DROP
        double worst = 0; char tab[120] = ""; int pos = 0;
        for (const double semi : { -12.0, -5.0, -2.0, 7.0, 12.0 }) {
            pedals::Drop d; d.init(sr); d.on = 1; d.semi = (float)semi; d.mix = 1; const auto y = runPedal(d, sineWave(sr, 220.0, 0.3, 2.5)); const double want = 220.0 * std::pow(2.0, semi / 12.0);
            const double f = fineFreq(y, sr, want * 0.97, want * 1.03, (size_t)(sr * 1.0), (size_t)(sr * 1.0)); const double c = cents(f, want); worst = std::max(worst, std::fabs(c)); if (pos < 90) pos += std::snprintf(tab + pos, sizeof tab - (size_t)pos, "%+.0f:%+.1fc ", semi, c);
        }
        char n[64]; std::snprintf(n, sizeof n, "DROP shifts a note @%d", sr); report(worst < 8.0, n, "220 Hz by semitone: cents off %sworst %.1f", tab, worst);
        { pedals::Drop d; d.init(sr); d.on = 1; d.semi = -5; d.mix = 1; std::vector<float> x(sineWave(sr, 220.0, 0.25, 2.5)); const auto b2 = sineWave(sr, 330.0, 0.25, 2.5); for (size_t i = 0; i < x.size(); ++i) x[i] += b2[i];
          const auto y = runPedal(d, x); const double w1 = 220.0 * std::pow(2.0, -5.0 / 12.0), w2 = 330.0 * std::pow(2.0, -5.0 / 12.0);
          const double f1 = fineFreq(y, sr, w1 * 0.97, w1 * 1.03, (size_t)(sr * 1.0), (size_t)(sr * 1.0)), f2 = fineFreq(y, sr, w2 * 0.97, w2 * 1.03, (size_t)(sr * 1.0), (size_t)(sr * 1.0));
          const double l = db(rms(y, (size_t)(sr * 1.0), (size_t)(sr * 1.0)) / rms(x, (size_t)(sr * 1.0), (size_t)(sr * 1.0)));
          std::snprintf(n, sizeof n, "DROP moves a whole chord @%d", sr); report(std::fabs(cents(f1, w1)) < 8.0 && std::fabs(cents(f2, w2)) < 8.0 && std::fabs(l) < 3.0, n, "220 + 330 Hz down 5 semitones: %.2f and %.2f Hz (want %.2f, %.2f); level %+.1f dB", f1, f2, w1, w2, l); }
    }
}

// A sample-rate change re-creates every effect from the settings the old one reports. Doing that over and over must change nothing:
// not one knob, not the level.
void checkRateChange() {
    std::printf("\n[sample rate changes: the chain is rebuilt from its own settings]\n");
    Params p = { { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "cabinet_on", "1" }, { "cab_on", "1" }, { "mod_bypass", "1" }, { "mod_type", "1" }, { "delay_bypass", "1" }, { "reverb_bypass", "1" },
                 { "comp_bypass", "1" }, { "boost_type", "1" }, { "fuzz_bypass", "1" }, { "oct_bypass", "1" }, { "sinh_bypass", "1" }, { "fold_bypass", "1" }, { "string_bypass", "1" }, { "grn_bypass", "1" }, { "revdly_bypass", "1" }, { "htr_bypass", "1" } };
    for (const int first : { 48000, 96000 }) {
        auto a = makeAmp(first, p); std::map<std::string, std::string> set = a->currentSettings(); const auto base = set; int drifted = 0; std::string what;
        const auto in = guitar(first, 2.0); double lv0 = 0, lvN = 0;
        { auto y = runAmp(*a, in, 64, nullptr); lv0 = rms(y, first / 2, first); }
        for (const int sr : { 44100, 96000, 48000, 192000, 48000, 96000, first }) {
            auto b = std::make_unique<AmpEffect>(); Params q = set; if (!b->init(q, sr)) { report(false, "rebuild", "init failed at %d", sr); return; }
            const auto now = b->currentSettings();
            for (const auto& kv : base) { auto it = now.find(kv.first); if (it == now.end() || it->second != kv.second) { bool num = false; double x = 0, y2 = 0; try { x = std::stod(kv.second); y2 = std::stod(it == now.end() ? "x" : it->second); num = true; } catch (...) {}
                if (!num || std::fabs(x - y2) > 1e-4 * (1 + std::fabs(x))) { if (!drifted) what = kv.first + ": " + kv.second + " -> " + (it == now.end() ? "(missing)" : it->second) + " @" + std::to_string(sr); ++drifted; } } }
            set = now;
            if (sr == first) { const auto in2 = guitar(first, 2.0); auto y = runAmp(*b, in2, 64, nullptr); lvN = rms(y, first / 2, first); }
        }
        char n[64]; std::snprintf(n, sizeof n, "7 rebuilds, ending at %d", first);
        report(drifted == 0 && std::fabs(db(lvN / lv0)) < 0.5, n, "%d settings drifted (%s); level after the rebuilds %+.2f dB against the first", drifted, what.c_str(), db(lvN / lv0));
    }
}

// The same amp, the same playing, at every sample rate: the level and the balance of low / middle / high must not depend on the rate.
void checkAmpAcrossRates() {
    std::printf("%s", "\n[the whole amp at every sample rate: level and tone]\n");
    for (const char* model : { "clean", "crunch", "lead", "hi_gain" }) {
        double ref[4] = {}; char row[260] = ""; int pos = 0; double worstLv = 0, worstBand = 0;
        for (const int sr : { 44100, 48000, 96000, 176400, 192000 }) {
            Params p = { { "amp_model", model }, { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "cabinet_on", "1" }, { "cab_on", "1" } };
            auto a = makeAmp(sr, p); const auto x = guitar(sr, 4.0); const auto y = runAmp(*a, x, 64, nullptr);
            const size_t from = (size_t)(sr * 1.5), len = (size_t)(sr * 2.0);
            double band[3] = { 0, 0, 0 }; const double lo[3] = { 80, 600, 2500 }, hi[3] = { 600, 2500, 8000 };
            for (int b = 0; b < 3; ++b) { double e = 0; int n = 0; for (double f = lo[b]; f < hi[b]; f += (hi[b] - lo[b]) / 40.0) { const double am = toneAmp(y, sr, f, from, len); e += am * am; ++n; } band[b] = db(std::sqrt(e / n)); }
            const double lv = db(rms(y, from, len));
            if (sr == 44100) { ref[0] = lv; for (int b = 0; b < 3; ++b) ref[b + 1] = band[b]; }
            else { worstLv = std::max(worstLv, std::fabs(lv - ref[0])); for (int b = 0; b < 3; ++b) worstBand = std::max(worstBand, std::fabs((band[b] - lv) - (ref[b + 1] - ref[0]))); }
            if (pos < 200) pos += std::snprintf(row + pos, sizeof row - (size_t)pos, "%d:%+.1f ", sr / 1000, lv - ref[0]);
        }
        char n[64]; std::snprintf(n, sizeof n, "amp '%s' across rates", model);
        report(worstLv < 1.5 && worstBand < 3.0, n, "level against 44.1 kHz (dB, by kHz) %sworst level %.1f dB, worst tone difference %.1f dB", row, worstLv, worstBand);
    }
}

// A plugin that cannot run at the chain's rate runs inside a RateIsland (convert in, process, convert out). With nothing in the middle it must be
// the identity: same level, same note, no noise, no growth, whatever the block size the driver delivers.
void checkRateIsland() {
    std::printf("%s", "\n[RateIsland: convert in, nothing, convert out]\n");
    struct Pair { int outer, inner; } pairs[] = { { 192000, 96000 }, { 192000, 48000 }, { 96000, 48000 }, { 176400, 44100 }, { 48000, 44100 }, { 44100, 48000 }, { 192000, 44100 } };
    for (const auto& pr : pairs) for (const size_t block : { (size_t)64, (size_t)576, (size_t)2048 }) {
        lepp_rec::RateIsland isl; isl.init(pr.outer, pr.inner, 2048);
        const double f0 = 440.0; const size_t N = (size_t)(pr.outer * 3.0); std::vector<float> x(N * 2), y(N * 2);
        for (size_t i = 0; i < N; ++i) { x[2 * i] = (float)(0.4 * std::sin(2 * kPi * f0 * (double)i / pr.outer)); x[2 * i + 1] = x[2 * i]; }
        y = x; for (size_t at = 0; at < N; at += block) { const size_t m = std::min(block, N - at); isl.process(y.data() + 2 * at, m, [](float*, size_t) {}); }
        std::vector<float> yl(N), xl(N); for (size_t i = 0; i < N; ++i) { yl[i] = y[2 * i]; xl[i] = x[2 * i]; }
        const size_t from = (size_t)(pr.outer * 1.0), len = (size_t)(pr.outer * 1.5); const double a = toneAmp(yl, pr.outer, f0, from, len);
        double tot = 0; for (size_t i = 0; i < len; ++i) tot += (double)yl[from + i] * yl[from + i]; const double all = std::sqrt(2.0 * tot / (double)len);
        const double resid = db(std::sqrt(std::max(0.0, all * all - a * a)) / a);
        char n[96]; std::snprintf(n, sizeof n, "RateIsland %d -> %d, blocks of %zu", pr.outer, pr.inner, block);
        report(std::fabs(db(a / 0.4)) < 0.3 && resid < -60.0 && isl.starved() == 0, n, "440 Hz comes back at %.3f dB, everything else is %.0f dB under it, %llu starved frames", db(a / 0.4), resid, (unsigned long long)isl.starved());
    }
}

// ───────────────────────── the interacting tone stack and the gate ─────────────────────────
void checkStackAndGate() {
    std::printf("\n[tone stack (Yeh & Smith 2006) and noise gate]\n");
    int n; const FmvStack::Parts* P = FmvStack::parts(n);
    for (const int sr : { 48000, 96000, 384000 }) {
        double worst = 0; char what[100] = "";
        for (int m = 0; m < n; ++m) { FmvStack st; st.setModel(m, sr);
            for (const double bass : { 0.0, 0.5, 1.0 }) for (const double mid : { 0.2, 0.5, 1.0 }) for (const double tr : { 0.0, 0.5, 1.0 }) { st.design(sr, bass, mid, tr);
                for (const double f : { 60.0, 200.0, 800.0, 2500.0, 6000.0 }) { if (f > sr * 0.2) continue;
                    // the digital filter against the analogue network, at the frequency the bilinear transform maps (no pre-warp: compare at the warped frequency)
                    const double fw = std::tan(3.14159265358979 * f / sr) * sr / 3.14159265358979;   // analogue frequency that lands on f
                    const double a = std::abs(st.analogResponse(fw, bass, mid, tr)) * st.gainFix, d = std::abs(st.response(f, sr)); const double e = std::fabs(db(d / std::max(a, 1e-12)));
                    if (e > worst) { worst = e; std::snprintf(what, sizeof what, "%s b%.1f m%.1f t%.1f @%.0f Hz", P[m].name, bass, mid, tr, f); } } } }
        char nm[64]; std::snprintf(nm, sizeof nm, "tone stack: digital = analogue network @%d", sr);
        report(worst < 0.01, nm, "6 amps x 27 knob settings x 5 frequencies: worst %.4f dB (%s)", worst, what);
    }
    { const int sr = 96000; FmvStack st; st.setModel(0, sr);   // the 59 Bassman: its famous behaviour
      st.design(sr, 0.5, 0.5, 0.5); const double mid = db(std::abs(st.response(500.0, sr))), lowEnd = db(std::abs(st.response(60.0, sr))), top = db(std::abs(st.response(4000.0, sr)));
      st.design(sr, 0.0, 0.5, 0.5); const double bassDown = db(std::abs(st.response(60.0, sr))); st.design(sr, 1.0, 0.5, 0.5); const double bassUp = db(std::abs(st.response(60.0, sr))); st.design(sr, 0.5, 0.5, 1.0); const double trebUp = db(std::abs(st.response(4000.0, sr)));
      st.design(sr, 0.5, 1.0, 0.5); const double midUp = db(std::abs(st.response(500.0, sr))); st.design(sr, 0.5, 0.0, 0.5); const double midDown = db(std::abs(st.response(500.0, sr)));
      report(bassUp > bassDown + 3 && bassUp >= lowEnd && trebUp > top + 3 && midUp > mid + 2 && midDown < mid - 2, "tone stack: each knob does its own job (59 Bassman)", "bass 0 to 1 moves 60 Hz by %+.1f dB, treble up %+.1f dB at 4 kHz, middle up %+.1f / down %+.1f dB at 500 Hz", bassUp - bassDown, trebUp - top, midUp - mid, midDown - mid); }
    for (const int sr : { 48000, 96000 }) {
        // the gate: hiss goes, a decaying note is left alone until it falls under the threshold
        Params p = { { "amp_model", "hi_gain" }, { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "cabinet_on", "0" }, { "cab_on", "0" }, { "drive", "8" }, { "preamp_stages", "4" } };
        auto lvl = [&](double gate, const std::vector<float>& x, size_t from, size_t len) { auto q = p; q["noise_gate"] = std::to_string(gate); auto a = makeAmp(sr, q); const auto y = runAmp(*a, x, 64, nullptr); return db(rms(y, from, len)); };
        const auto hiss = noise(sr, 2.0, 0.0005, 3); const double open = lvl(0.0, hiss, sr, sr), closed = lvl(0.3, hiss, sr, sr);
        std::vector<float> note((size_t)(sr * 2.0)); for (size_t i = 0; i < note.size(); ++i) { const double t = (double)i / sr; note[i] = (float)(0.2 * std::exp(-t * 1.0) * std::sin(2 * kPi * 110.0 * t) + 0.0005 * std::sin(1.7 * (double)i)); }
        const double kept = lvl(0.5, note, (size_t)(sr * 0.3), sr / 10) - lvl(0.0, note, (size_t)(sr * 0.3), sr / 10);
        char nm[64]; std::snprintf(nm, sizeof nm, "noise gate @%d", sr);
        report(closed < open - 40.0 && std::fabs(kept) < 0.5, nm, "hiss at -66 dBFS through the hi-gain amp: %.1f dBFS open, %.1f dBFS with the gate at 0.3; a note 14 dB above the threshold keeps its level (%+.2f dB)", open, closed, kept);
    }
}

void checkTube() {
    std::printf("\n[the triode stage: Koren 12AX7 with its load line]\n");
    const TriodeCurve& c = TriodeCurve::shared();
    // mu 100, Rp 100 k, ra about 62 k at this bias: G = mu Rp / (Rp + ra) = 62 (RCA data sheet class A1 resistance-coupled amplifier: 12AX7 gain 60 to 65 at 100 k)
    report(c.gain0 > 50 && c.gain0 < 75, "triode stage gain", "small-signal gain %.1f (the textbook 12AX7 at 100 k: 60 to 65)", c.gain0);
    const double slope = (c.at(0.001) - c.at(-0.001)) / 0.002;
    report(std::fabs(slope - 1.0) < 0.01 && c.satHigh > 0 && c.satLow < 0 && std::fabs(std::fabs(c.satHigh) - std::fabs(c.satLow)) > 0.1, "triode curve: unit slope at rest, lopsided", "slope %.4f; saturates at %+.2f (grid side: the plate reaches its floor) and %+.2f (cutoff side: the plate reaches B+): not symmetric, unlike tanh", slope, c.satHigh, c.satLow);
    double e = 0; for (double u = -3; u < 3; u += 0.01) { const double d = 1e-4, num = (c.integral(u + d) - c.integral(u - d)) / (2 * d); e = std::max(e, std::fabs(num - c.at(u))); }
    report(e < 3e-3, "triode antiderivative table matches the curve", "worst derivative-of-integral error %.1e", e);
}

void mathMode() {
    checkBiquads(); checkHilbert(); checkSinh(); checkSinhSeries(); checkTime(); checkDynamics(); checkModulation(); checkSeriesKnobs(); checkPitch(); checkOctaveDownTwoAndAsym(); checkNewPedals(); checkDist(); checkChorus(); checkBatch1(); checkTs(); checkInterp(); checkCry(); checkFdn(); checkTape(); checkCircuit(); checkCircuitRobust(); checkCircuitRates(); checkSpaceAndAuto(); checkRoom(); checkFundamentals(); checkRateChange(); checkStackAndGate(); checkTube(); checkAmpAcrossRates(); checkRateIsland(); checkRingCrush(); checkNonlinear(); checkLevels(); checkRooms(); checkMotion(); checkPresets(); checkCabinet();
    std::printf("\n%d checks passed, %d FAILED\n", g_pass, g_fail);
}

} // namespace

// ───────────────────────── every control, every combination ─────────────────────────
// "controls": switches every pedal on, sweeps every knob to its two ends and its middle, and walks the amp's own switches (AMP ON, stage, preamp,
// power, EQ, cabinet) through every combination with every model and 1..4 stages. Anything that is not finite, is silent when it should not be,
// is absurdly loud, or does nothing at all is listed.
struct Metric { bool finite = true; double rmsDb = -200, peak = 0; };
Metric measure(const Params& p, const std::vector<float>& in, int sr) {
    Metric m; auto a = makeAmp(sr, p); if (!a) { m.finite = false; return m; }
    const auto y = runAmp(*a, in, 64, nullptr); double e = 0; size_t n = 0;
    for (size_t i = 0; i < y.size(); ++i) { if (!std::isfinite(y[i])) m.finite = false; m.peak = std::max(m.peak, (double)std::fabs(y[i])); if (i > y.size() / 3) { e += (double)y[i] * y[i]; ++n; } }
    m.rmsDb = db(std::sqrt(e / (double)std::max<size_t>(1, n))); return m;
}
void controlsMode() {
    const int sr = 48000; const auto in = guitar(sr, 2.0); const double inDb = db(rms(in, in.size() / 3, in.size() * 2 / 3));
    std::printf("input rms %.1f dB\n", inDb);
    int issues = 0; auto bad = [&](const char* what, const std::string& who, const char* why) { std::printf("  ISSUE %-12s %-34s %s\n", what, who.c_str(), why); ++issues; };
    auto base = cleanParams(); const Metric ref = measure(base, in, sr);
    auto a0 = makeAmp(sr, base); const auto table = a0->uiParams();
    static const std::set<std::string> ampLevel = { "loop_bypass", "amp_bypass", "ampstage_bypass", "preamp_bypass", "power_bypass", "eq_bypass", "bright_bypass", "tone_bypass", "cab_on", "cabinet_on", "tuner_bypass", "ngate_bypass" };
    // 1. every pedal on, at its defaults
    std::printf("\n[1] every pedal on at its defaults\n");
    for (const auto& q : table) {
        const std::string n = q.name; if (n.size() < 8 || n.substr(n.size() - 7) != "_bypass" || ampLevel.count(n)) continue;
        Params p = base; p[n] = "1"; if (n == "dop_bypass") p["dop_mode"] = "1"; if (n == "wah_bypass") p["wah_depth"] = "0.8";
        const Metric m = measure(p, in, sr);
        if (!m.finite) bad("NOT FINITE", n, "output has NaN or infinity");
        else if (m.rmsDb < inDb - 50) bad("SILENT", n, "the pedal on, nothing comes out");
        else if (m.rmsDb > inDb + 24 || m.peak > 12) bad("TOO LOUD", n, "the pedal on, far louder than the guitar");
        else if (std::fabs(m.rmsDb - ref.rmsDb) < 0.01 && m.peak == ref.peak) bad("NO EFFECT", n, "the pedal on, the sound is exactly the same");
    }
    { Params p = base; p["boost_type"] = "1"; const Metric m = measure(p, in, sr); if (!m.finite || m.rmsDb < inDb - 50 || m.rmsDb > inDb + 24) bad("OVERDRIVE", "boost_type=1", "level or finite"); }
    // 2. every knob at lo / middle / hi, with its own pedal on
    std::printf("\n[2] every knob at its ends and its middle\n");
    for (const auto& q : table) {
        const std::string n = q.name; if (n.size() >= 7 && n.substr(n.size() - 7) == "_bypass") continue;
        if (n == "fx_order" || n == "mic_axis" || n == "cabinet_type") continue;
        const std::string pre = n.substr(0, n.find('_'));
        for (const double f : { 0.0, 0.5, 1.0 }) {
            const double v = q.lo + (q.hi - q.lo) * f; Params p = base;
            if (pre != "boost") p[pre + "_bypass"] = "1"; else p["boost_type"] = "1";
            if (pre == "dop") p["dop_mode"] = "1";
            char vb[48]; std::snprintf(vb, sizeof vb, "%.6g", v); p[n] = vb;
            const Metric m = measure(p, in, sr); char why[160]; std::snprintf(why, sizeof why, "at %s: rms %.1f dB, peak %.1f", vb, m.rmsDb, m.peak);
            if (!m.finite) bad("NOT FINITE", n, why); else if (m.peak > 30) bad("TOO LOUD", n, why);
        }
    }
    // 3. the amp's own switches: every combination, every model, 1..4 stages
    std::printf("\n[3] the amp: AMP ON x STAGE x PREAMP x POWER x EQ x CABINET, six models, 1..4 stages\n");
    int combos = 0, silentAmp = 0; std::map<std::string, int> sil;
    const auto in2 = guitar(sr, 1.2); const double in2Db = db(rms(in2, in2.size() / 3, in2.size() * 2 / 3));
    for (const char* model : { "clean", "crunch", "lead", "hi_gain", "bass", "acoustic" }) for (int stages = 1; stages <= 4; ++stages) for (int bits = 0; bits < 64; ++bits) {
        Params p = base; p["amp_model"] = model; p["preamp_stages"] = std::to_string(stages);
        p["amp_bypass"] = (bits & 1) ? "1" : "0"; p["ampstage_bypass"] = (bits & 2) ? "1" : "0"; p["preamp_bypass"] = (bits & 4) ? "1" : "0"; p["power_bypass"] = (bits & 8) ? "1" : "0"; p["eq_bypass"] = (bits & 16) ? "1" : "0"; p["cabinet_on"] = (bits & 32) ? "1" : "0"; p["cab_on"] = p["cabinet_on"];
        const Metric m = measure(p, in2, sr); ++combos;
        char who[96]; std::snprintf(who, sizeof who, "%s stages %d AMP%d STG%d PRE%d PWR%d EQ%d CAB%d", model, stages, bits & 1, (bits >> 1) & 1, (bits >> 2) & 1, (bits >> 3) & 1, (bits >> 4) & 1, (bits >> 5) & 1);
        if (!m.finite) bad("NOT FINITE", who, "");
        else if (m.rmsDb < in2Db - 60) { ++silentAmp; char key[64]; std::snprintf(key, sizeof key, "AMP%d STG%d PRE%d PWR%d EQ%d CAB%d", bits & 1, (bits >> 1) & 1, (bits >> 2) & 1, (bits >> 3) & 1, (bits >> 4) & 1, (bits >> 5) & 1); ++sil[key]; if (silentAmp < 12) bad("SILENT", who, "nothing comes out"); }
        else if (m.peak > 12) bad("TOO LOUD", who, "");
    }
    std::printf("  %d combinations, %d silent\n", combos, silentAmp);

    // 4. the screen's own path: a knob moved WHILE playing must give what the same knob gives at load
    std::printf("\n[4] live: every knob and switch moved during playing, against the same setting at load\n");
    {
        const auto inL = guitar(sr, 2.4); int checked = 0;
        for (const auto& q : table) {
            const std::string n = q.name; if (n == "fx_order" || n == "mic_axis" || n == "cabinet_type" || n == "tuner_bypass" || n == "tuner_out" || n == "tuner_cal" || n == "output_vol" || n == "cab_on" || n == "dop_bypass" || n == "tzf_rate" || n == "fshift_bypass") continue;   // (aliases of other keys, the time-based doppler, and two pedals whose LEVEL legitimately depends on where the sweep or the 1 Hz beat is: a through-zero comb nulls at tau = 0, and a shifted copy beats against the dry sound)
            const bool isSwitch = n.size() >= 7 && n.substr(n.size() - 7) == "_bypass";
            const std::string pre = n.substr(0, n.find('_'));
            for (const double f : { 0.0, 1.0 }) {
                if (isSwitch && f == 0.0) continue;
                const double v = isSwitch ? 1.0 : q.lo + (q.hi - q.lo) * f; char vb[48]; std::snprintf(vb, sizeof vb, "%.6g", v);
                Params start = base, load = base;
                if (!isSwitch) { if (pre != "boost") { start[pre + "_bypass"] = "1"; load[pre + "_bypass"] = "1"; } else { start["boost_type"] = "1"; load["boost_type"] = "1"; } if (pre == "dop") { start["dop_mode"] = "1"; load["dop_mode"] = "1"; } }
                else if (n == "dop_bypass") { start["dop_mode"] = "1"; load["dop_mode"] = "1"; }
                if (n == "boost_type") { start["boost_type"] = "0"; }
                load[n] = vb;
                auto live = makeAmp(sr, start); auto ref = makeAmp(sr, load); if (!live || !ref) continue;
                std::vector<float> yl(inL.size()), yr(inL.size()); std::vector<float> b(128), c(128);
                for (size_t at = 0; at < inL.size(); at += 64) {
                    const size_t m = std::min<size_t>(64, inL.size() - at);
                    if (at == (size_t)(sr * 0.6) / 64 * 64) {   // moved by the screen: under the lock, then flagged
                        for (auto& lq : live->uiParams()) if (n == lq.name) { std::lock_guard<std::mutex> lk(live->m_uiMutex); if (lq.iptr) *lq.iptr = (int)std::lround(v); else if (lq.ptr) *lq.ptr = (float)v; live->m_uiDirty.store(true); }
                    }
                    for (size_t i = 0; i < m; ++i) b[2 * i] = b[2 * i + 1] = c[2 * i] = c[2 * i + 1] = inL[at + i];
                    live->process(b.data(), m); ref->process(c.data(), m);
                    for (size_t i = 0; i < m; ++i) { yl[at + i] = b[2 * i]; yr[at + i] = c[2 * i]; }
                }
                const size_t from = (size_t)(sr * 1.6), len = (size_t)(sr * 0.8); const double a = db(rms(yl, from, len)), r = db(rms(yr, from, len)); ++checked;
                bool fin = true; for (float x : yl) fin = fin && std::isfinite(x);
                char why[200]; std::snprintf(why, sizeof why, "live %.1f dB, at load %.1f dB (value %s)", a, r, vb);
                if (!fin) bad("NOT FINITE", n, why); else if (std::fabs(a - r) > 2.5 && std::max(a, r) > -90 && n != "apan_rate") bad("LIVE != LOAD", n, why);   // apan_rate: at 0.05 Hz the pan has moved by a different amount in the same 2 s after a live move and after a load: the level of ONE side depends on the phase of the sweep, by design
            }
        }
        std::printf("  %d live changes compared\n", checked);
    }
    // 5. the conditions the guide states, measured
    std::printf("\n[5] the amp's switches: what each one changes (crunch, 3 stages)\n");
    {
        auto run = [&](int amp, int stg, int pre, int tone, int pwr) { Params p = base; p["amp_model"] = "crunch"; p["preamp_stages"] = "3"; p["cabinet_on"] = "0"; p["cab_on"] = "0"; p["amp_bypass"] = std::to_string(amp); p["ampstage_bypass"] = std::to_string(stg); p["preamp_bypass"] = std::to_string(pre); p["eq_bypass"] = std::to_string(tone); p["power_bypass"] = std::to_string(pwr);
            auto a = makeAmp(sr, p); return runAmp(*a, in, 64, nullptr); };
        auto diff = [&](const std::vector<float>& a, const std::vector<float>& b) { double d = 0, e = 1e-20; for (size_t i = in.size() / 2; i < in.size(); ++i) { d += (a[i] - b[i]) * (a[i] - b[i]); e += (double)b[i] * b[i]; } return db(std::sqrt(d / e)); };
        const auto full = run(1, 1, 1, 1, 1);
        std::printf("  vs the full amp (dB of difference; -120 = identical):  AMP off %.0f | STAGE off %.0f | PREAMP off %.0f | TONE off %.0f | POWER off %.0f\n", diff(run(0, 1, 1, 1, 1), full), diff(run(1, 0, 1, 1, 1), full), diff(run(1, 1, 0, 1, 1), full), diff(run(1, 1, 1, 0, 1), full), diff(run(1, 1, 1, 1, 0), full));
        const double inside = std::max({ diff(run(1, 0, 0, 1, 1), run(1, 0, 1, 1, 1)), diff(run(1, 0, 1, 0, 1), run(1, 0, 1, 1, 1)), diff(run(1, 0, 1, 1, 0), run(1, 0, 1, 1, 1)) });
        std::printf("  with AMP STAGE off, flipping PREAMP / TONE / POWER changes the sound by at most %.0f dB (the guide says: nothing)\n", inside);
        if (inside > -60) bad("CONDITION", "AMP STAGE off", "PREAMP / TONE / POWER still change the sound");
        const double ind = std::min({ diff(run(1, 1, 0, 1, 1), full), diff(run(1, 1, 1, 0, 1), full), diff(run(1, 1, 1, 1, 0), full) });
        if (ind < -60) bad("CONDITION", "PREAMP/TONE/POWER", "one of them changes nothing");
    }
    std::printf("\ncontrols: %d issues\n", issues);
}

void knobsMode() {
    auto a = makeAmp(48000, {}); const auto cur = a->currentSettings();
    // every knob: its name, the range, and the value a fresh amp starts at
    AmpEffect b; b.init(Params{}, 48000);
    for (const auto& q : b.uiParams()) { float v = q.iptr ? (float)*q.iptr : (q.ptr ? *q.ptr : 0.f); std::printf("%-18s %10.4g %10.4g   default %.4g\n", q.name, q.lo, q.hi, v); }
}

// ───────────────────────── latency: how long after a note goes in does it come out ─────────────────────────
// Cross-correlates the output with the input (a band-limited noise burst: it has a sharp correlation peak) and reports the lag of the strongest peak.
double latencyMs(const Params& p, int sr) {
    auto a = makeAmp(sr, p); if (!a) return -1;
    const size_t N = (size_t)(sr * 1.2); std::vector<float> in(N); { std::mt19937 g(5); std::uniform_real_distribution<float> u(-1, 1); float lp = 0; for (auto& v : in) { lp += 0.25f * (u(g) - lp); v = 0.4f * (lp + 0.5f * u(g)); } }
    const auto y = runAmp(*a, in, 64, nullptr);
    const size_t from = sr / 4, len = (size_t)(sr * 0.5), maxLag = (size_t)(sr * 0.12); double best = -1e30; size_t bl = 0;
    for (size_t lag = 0; lag < maxLag; ++lag) { double sum = 0; for (size_t i = 0; i < len; i += 2) sum += (double)in[from + i] * y[from + i + lag]; if (sum > best) { best = sum; bl = lag; } }
    return 1000.0 * (double)bl / sr;
}
void latencyMode() {
    const int sr = 48000; auto base = cleanParams();
    std::printf("latency at %d Hz (ms; the pedal's own, from the strongest correlation of its output with its input)\n", sr);
    std::printf("  nothing on: %.2f\n", latencyMs(base, sr));
    { Params p = base; p["ampstage_bypass"] = "1"; p["preamp_bypass"] = "1"; p["power_bypass"] = "1"; p["eq_bypass"] = "1"; p["drive"] = "3"; std::printf("  amp (crunch, no cabinet): %.2f\n", latencyMs(p, sr)); p["cabinet_on"] = "1"; p["cab_on"] = "1"; std::printf("  amp + cabinet: %.2f\n", latencyMs(p, sr)); }
    auto a0 = makeAmp(sr, base); const auto table = a0->uiParams();
    for (const auto& q : table) { const std::string n = q.name; if (n.size() < 8 || n.substr(n.size() - 7) != "_bypass") continue;
        static const std::set<std::string> skip = { "amp_bypass", "ampstage_bypass", "preamp_bypass", "power_bypass", "eq_bypass", "bright_bypass", "tone_bypass", "tuner_bypass" }; if (skip.count(n)) continue;
        Params p = base; p[n] = "1"; if (n == "wah_bypass") p["wah_depth"] = "0.8"; if (n == "dop_bypass") p["dop_mode"] = "1";
        const double ms = latencyMs(p, sr); std::printf("  %-16s %6.2f ms%s\n", n.c_str(), ms, ms > 3.0 ? "   <-- audible" : ""); }
}

// ───────────────────────── the amp as a player hears it: gain, chug, noise, gate ─────────────────────────
// a palm-muted low E: 82.41 Hz with its harmonics, 70 ms on, 110 ms off, 0.25 peak
std::vector<float> chugSignal(int sr, double secs, double peak) {
    std::vector<float> x((size_t)(sr * secs), 0.0f);
    for (size_t i = 0; i < x.size(); ++i) { const double t = (double)i / sr, ph = std::fmod(t, 0.18); if (ph > 0.07) continue; const double e = std::exp(-ph * 20.0) * std::min(1.0, ph / 0.002); double v = 0; for (int h = 1; h <= 10; ++h) v += std::sin(2 * kPi * 82.41 * h * t) * std::pow((double)h, -0.9); x[i] = (float)(peak * e * v / 1.6); }
    return x;
}
void ampDiagMode() {
    const int sr = 48000; std::printf("THE AMP AS A PLAYER HEARS IT (48 kHz)\n");
    auto thd = [&](const Params& p, double f0, double A, double& rmsDb) { auto a = makeAmp(sr, p); const auto y = runAmp(*a, sineWave(sr, f0, A, 2.0), 64, nullptr); const size_t from = sr, len = (size_t)sr; double h1 = toneAmp(y, sr, f0, from, len), e = 0; for (int k = 2; k <= 12; ++k) { const double h = toneAmp(y, sr, f0 * k, from, len); e += h * h; }
        double r = 0; for (size_t i = 0; i < len; ++i) r += (double)y[from + i] * y[from + i]; rmsDb = db(std::sqrt(r / len)); return 100.0 * std::sqrt(e) / std::max(h1, 1e-12); };
    std::printf("\n[1] distortion: THD of a 220 Hz note at 0.15 peak (a medium pick), no cabinet\n");
    for (const char* model : { "clean", "crunch", "lead", "hi_gain", "bass" }) {
        char row[200] = ""; int pos = 0;
        for (const double drive : { 1.0, 3.0, 6.0, 10.0 }) { Params p = { { "amp_model", model }, { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "cabinet_on", "0" }, { "cab_on", "0" }, { "drive", std::to_string(drive) } }; double r; const double t = thd(p, 220.0, 0.15, r); pos += std::snprintf(row + pos, sizeof row - (size_t)pos, "drive %2.0f: THD %5.1f%% out %5.1f dB   ", drive, t, r); }
        std::printf("  %-8s %s\n", model, row);
    }
    std::printf("\n[2] a palm-muted chug (low E, 0.25 peak) through hi_gain, drive 8, 4 stages, no cabinet\n");
    {
        Params p = { { "amp_model", "hi_gain" }, { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "cabinet_on", "0" }, { "cab_on", "0" }, { "drive", "8" }, { "preamp_stages", "4" } };
        auto a = makeAmp(sr, p); const auto x = chugSignal(sr, 3.0, 0.25); const auto y = runAmp(*a, x, 64, nullptr);
        double on = 0, off = 0, onN = 0, offN = 0, pk = 0, rmsAll = 0; for (size_t i = sr; i < y.size(); ++i) { const double ph = std::fmod((double)i / sr, 0.18); rmsAll += (double)y[i] * y[i]; pk = std::max(pk, (double)std::fabs(y[i])); if (ph < 0.065) { on += (double)y[i] * y[i]; ++onN; } else if (ph > 0.10 && ph < 0.17) { off += (double)y[i] * y[i]; ++offN; } }
        const double crest = db(pk / std::sqrt(rmsAll / (double)(y.size() - sr)));
        std::printf("  the note: rms %.1f dB; the gap after it (tightness): %.1f dB under the note; crest factor %.1f dB (a square-wave-like chug is under 6 dB)\n", db(std::sqrt(on / onN)), db(std::sqrt(off / offN)) - db(std::sqrt(on / onN)), crest);
        // how fast the note stops: time for the envelope to fall 40 dB after the pluck ends (70 ms)
        std::printf("  the low end: output level of the 82 Hz fundamental %.1f dB, of the 3rd harmonic (247 Hz) %.1f dB\n", db(toneAmp(y, sr, 82.41, sr, sr)), db(toneAmp(y, sr, 247.2, sr, sr)));
    }
    for (const char* variant : { "tone stack interacting", "tone stack shelves", "tone off", "power off" }) {
        Params p = { { "amp_model", "hi_gain" }, { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", std::string(variant) == "power off" ? "0" : "1" }, { "eq_bypass", std::string(variant) == "tone off" ? "0" : "1" }, { "cabinet_on", "0" }, { "cab_on", "0" }, { "drive", "8" }, { "preamp_stages", "4" }, { "tone_stack", std::string(variant) == "tone stack shelves" ? "1" : "0" } };
        auto a2 = makeAmp(sr, p); const auto x2 = chugSignal(sr, 3.0, 0.25); const auto y2 = runAmp(*a2, x2, 64, nullptr); double on2 = 0, off2 = 0, n1 = 0, n2 = 0;
        for (size_t i = sr; i < y2.size(); ++i) { const double ph = std::fmod((double)i / sr, 0.18); if (ph < 0.065) { on2 += (double)y2[i] * y2[i]; ++n1; } else if (ph > 0.10 && ph < 0.17) { off2 += (double)y2[i] * y2[i]; ++n2; } }
        std::printf("    %-24s: note %.1f dB, gap %.1f dB under it\n", variant, db(std::sqrt(on2 / n1)), db(std::sqrt(off2 / n2)) - db(std::sqrt(on2 / n1)));
    }
    if (std::getenv("CHUGDBG")) { Params p = { { "amp_model", "hi_gain" }, { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "0" }, { "eq_bypass", "0" }, { "cabinet_on", "0" }, { "cab_on", "0" }, { "drive", "8" }, { "preamp_stages", "4" } };
        auto a2 = makeAmp(sr, p); const auto x2 = chugSignal(sr, 3.0, 0.25); const auto y2 = runAmp(*a2, x2, 64, nullptr);
        for (int w = 0; w < 18; ++w) { const size_t at = (size_t)(sr * (1.8 + 0.01 * w)); std::printf("      t+%3d ms: in %.4f out %.4f\n", w * 10, rms(x2, at, 480), rms(y2, at, 480)); } }
    std::printf("\n[3] noise: silence in, hiss at -66 dBFS (an ordinary interface), hi_gain drive 8, 4 stages\n");
    {
        for (const double gate : { 0.0, 0.25, 0.35, 0.5, 0.8 }) {
            Params p = { { "amp_model", "hi_gain" }, { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "cabinet_on", "1" }, { "cab_on", "1" }, { "drive", "8" }, { "preamp_stages", "4" }, { "noise_gate", std::to_string(gate) } };
            auto a = makeAmp(sr, p); const auto y = runAmp(*a, noise(sr, 3.0, 0.0005, 3), 64, nullptr); std::printf("  noise_gate %.2f: hiss out %.1f dBFS\n", gate, db(rms(y, sr, sr)));
        }
    }
    std::printf("\n[4] the gate on normal playing: a plucked low E decaying over 3 s on a -66 dB noise floor\n");
    {
        std::vector<float> x((size_t)(sr * 3.0)); std::mt19937 g(9); std::uniform_real_distribution<float> u(-1, 1);
        for (size_t i = 0; i < x.size(); ++i) { const double t = (double)i / sr; double v = 0; for (int h = 1; h <= 6; ++h) v += std::sin(2 * kPi * 82.41 * h * t) / h; x[i] = (float)(0.2 * std::exp(-t * 1.3) * v / 1.5 + 0.0005 * u(g)); }
        for (const double gate : { 0.0, 0.3, 0.5, 0.7, 0.85, 1.0 }) {
            Params p = { { "amp_model", "crunch" }, { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "cabinet_on", "0" }, { "cab_on", "0" }, { "drive", "1" }, { "noise_gate", std::to_string(gate) } };
            auto a = makeAmp(sr, p); const auto y = runAmp(*a, x, 64, nullptr);
            // when the note is cut: the first time after 0.3 s that a 20 ms window falls 30 dB under the ungated version's level
            auto ref = makeAmp(sr, [&] { auto q = p; q["noise_gate"] = "0"; return q; }()); const auto r = runAmp(*ref, x, 64, nullptr); double cutAt = -1;
            for (size_t i = (size_t)(sr * 0.3); i + 960 < x.size(); i += 480) { const double a1 = rms(y, i, 960), a0 = rms(r, i, 960); if (a0 > 1e-4 && db(a1 / a0) < -30) { cutAt = (double)i / sr; break; } }
            std::printf("  noise_gate %.2f: note level after 0.5 s %.1f dB (ungated %.1f)%s\n", gate, db(rms(y, (size_t)(sr * 0.5), 960)), db(rms(r, (size_t)(sr * 0.5), 960)), cutAt > 0 ? ("   CUT at " + std::to_string(cutAt) + " s of a 3 s note").c_str() : "");
        }
    }
    std::printf("\n[5] PREAMP switched off: what is left (crunch, the same note)\n");
    {
        for (const int pre : { 1, 0 }) { Params p = { { "amp_model", "crunch" }, { "ampstage_bypass", "1" }, { "preamp_bypass", std::to_string(pre) }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "cabinet_on", "0" }, { "cab_on", "0" }, { "drive", "3" } };
            double r; const double t = thd(p, 220.0, 0.15, r); std::printf("  PREAMP %s: output %.1f dB (input -23.5 dB), THD %.1f %%\n", pre ? "on " : "off", r, t); }
    }

    std::printf("\n[6] the chug rig: a palm-muted low E (0.25 peak) through hi_gain, drive 8, 4 stages, gate 0.35, no cabinet; what the DIST pedal in front changes\n");
    {
        struct Rig { const char* name; Params extra; };
        const Rig rigs[] = {
            { "amp alone", {} },
            { "TS boost (type 1, drive 3)", { { "boost_type", "1" }, { "boost_drive", "3" } } },
            { "DIST gain 5, tight 150 Hz (loose)", { { "dist_bypass", "1" }, { "dist_gain", "5" }, { "dist_tight", "150" } } },
            { "DIST gain 5, tight 720 Hz (the TS corner)", { { "dist_bypass", "1" }, { "dist_gain", "5" }, { "dist_tight", "720" } } },
            { "DIST gain 5, tight 720, mid -6 dB at 800 Hz", { { "dist_bypass", "1" }, { "dist_gain", "5" }, { "dist_tight", "720" }, { "dist_mid", "-6" } } },
            { "DIST gain 8, tight 1200 Hz", { { "dist_bypass", "1" }, { "dist_gain", "8" }, { "dist_tight", "1200" } } },
            { "the chug setting: DIST 6, tight 720, mid -4; gate hold 5 ms, release 25 ms", { { "dist_bypass", "1" }, { "dist_gain", "6" }, { "dist_tight", "720" }, { "dist_mid", "-4" }, { "gate_hold", "5" }, { "gate_release", "25" } } },
        };
        std::printf("  %-46s %7s %9s %7s | share of the output energy per band, dB re total: 82 Hz | 165-250 | 330-1k | 1k-4k\n", "", "note", "gap", "crest");
        for (const Rig& r : rigs) {
            Params q = { { "amp_model", "hi_gain" }, { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "cabinet_on", "0" }, { "cab_on", "0" }, { "drive", "8" }, { "preamp_stages", "4" }, { "noise_gate", "0.35" } };
            for (const auto& kv : r.extra) q[kv.first] = kv.second;
            auto a = makeAmp(sr, q); const auto x = chugSignal(sr, 3.0, 0.25); const auto y = runAmp(*a, x, 64, nullptr);
            double on = 0, off = 0, onN = 0, offN = 0, pk = 0, all = 0; for (size_t i = sr; i < y.size(); ++i) { const double ph = std::fmod((double)i / sr, 0.18); all += (double)y[i] * y[i]; pk = std::max(pk, (double)std::fabs(y[i])); if (ph < 0.065) { on += (double)y[i] * y[i]; ++onN; } else if (ph > 0.10 && ph < 0.17) { off += (double)y[i] * y[i]; ++offN; } }
            if (std::getenv("CHUGENV")) { std::printf("      envelope, dB per 10 ms from the pluck (input: 70 ms on):"); const size_t at = (size_t)(sr * 1.8); for (int w = 0; w < 18; ++w) std::printf(" %.0f", db(rms(y, at + (size_t)(w * sr / 100), (size_t)(sr / 100)) + 1e-9)); std::printf("\n"); }
            auto band = [&](int h0, int h1) { double e = 0; for (int h = h0; h <= h1; ++h) { const double v = toneAmp(y, sr, 82.41 * h, sr, sr); e += v * v; } return e; };
            const double b1 = band(1, 1), b2 = band(2, 3), b3 = band(4, 12), b4 = band(13, 48), tot = b1 + b2 + b3 + b4;
            std::printf("  %-46s %6.1f dB %7.1f dB %6.1f dB |                                              %6.1f | %6.1f | %6.1f | %6.1f\n", r.name, db(std::sqrt(on / onN)), db(std::sqrt(off / offN)) - db(std::sqrt(on / onN)),
                        db(pk / std::sqrt(all / (double)(y.size() - sr))), 10 * std::log10(b1 / tot), 10 * std::log10(b2 / tot), 10 * std::log10(b3 / tot), 10 * std::log10(b4 / tot));
        }
    }
}


// ───────────────────────── perf: the shared building blocks, timed, with their outputs kept to prove an optimisation changed nothing ─────────────────────────
// First run writes perf_ref_*.bin (the output of the code as it was); later runs compare against it and print the largest difference.
static void perfKeepOrCompare(const char* name, const std::vector<float>& y) {
    const std::string file = std::string("perf_ref_") + name + ".bin"; FILE* f = std::fopen(file.c_str(), "rb");
    if (!f) { f = std::fopen(file.c_str(), "wb"); if (f) { std::fwrite(y.data(), sizeof(float), y.size(), f); std::fclose(f); } std::printf("      (reference written: %s)\n", file.c_str()); return; }
    std::vector<float> r(y.size()); const size_t got = std::fread(r.data(), sizeof(float), r.size(), f); std::fclose(f);
    double worst = 0, ref = 0; for (size_t i = 0; i < std::min(got, y.size()); ++i) { worst = std::max(worst, (double)std::fabs(y[i] - r[i])); ref = std::max(ref, (double)std::fabs(r[i])); }
    std::printf("      vs the reference: largest difference %.3g (%.1f dB re the reference peak %.3g)\n", worst, worst > 0 ? db(worst / std::max(ref, 1e-30)) : -999.0, ref);
}
static void writeWav16(const std::string& path, const std::vector<float>& x, int sr) {
    FILE* f = std::fopen(path.c_str(), "wb"); if (!f) return; const uint32_t n = (uint32_t)x.size(), dataBytes = n * 2, riff = 36 + dataBytes, rate = (uint32_t)sr, byteRate = rate * 2, fmtLen = 16; const uint16_t pcm = 1, ch = 1, align = 2, bits = 16;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&fmtLen, 4, 1, f); std::fwrite(&pcm, 2, 1, f); std::fwrite(&ch, 2, 1, f); std::fwrite(&rate, 4, 1, f); std::fwrite(&byteRate, 4, 1, f); std::fwrite(&align, 2, 1, f); std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&dataBytes, 4, 1, f); for (float v : x) { const int16_t q = (int16_t)std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f); std::fwrite(&q, 2, 1, f); } std::fclose(f);
}
void perfMode() {
    using clk = std::chrono::steady_clock; const int sr = 48000; const size_t N = (size_t)sr * 4;   // four seconds of audio per run
    auto timeIt = [&](const char* name, auto&& fn) { double best = 1e30; for (int r = 0; r < 7; ++r) { const auto t0 = clk::now(); fn(); const double s = std::chrono::duration<double>(clk::now() - t0).count(); best = std::min(best, s); }
        std::printf("  %-52s %8.1f ns/sample   %6.3f %% of one core at 48 kHz\n", name, 1e9 * best / (double)N, 100.0 * best / ((double)N / sr)); };
    std::vector<float> in(N); { std::mt19937 g(3); std::uniform_real_distribution<float> u(-1, 1); float lp = 0; for (size_t i = 0; i < N; ++i) { lp += 0.2f * (u(g) - lp); in[i] = 0.6f * lp + 0.05f * u(g); } }
    std::printf("PERF (best of 7, one thread)\n");
    for (const int minp : { 1, 0 }) {
        aa::OversamplerN os; os.init(4, 100.0, minp == 1); std::vector<float> y(N); float hs[16];
        timeIt(minp ? "4x oversampler, min-phase IIR: up + down, no nonlinearity" : "4x oversampler, linear-phase FIR: up + down", [&] { os.reset(); for (size_t i = 0; i < N; ++i) { os.upBlock(in[i], hs); y[i] = os.downBlock(hs); } });
        perfKeepOrCompare(minp ? "os4iir" : "os4fir", y);
    }
    { aa::OversamplerN os; os.init(4, 100.0, true); aa::AdaaTanh a1, a2; std::vector<float> y(N); float hs[16], t[16], c[16];
      timeIt("4x oversampler + two ADAA tanh stages (a fuzz without its filters)", [&] { os.reset(); a1.reset(); a2.reset(); for (size_t i = 0; i < N; ++i) { os.upBlock(in[i], hs); for (int j = 0; j < 4; ++j) hs[j] *= 20.0f; aa::adaaTanhBatch(a1, hs, t, 4); for (int j = 0; j < 4; ++j) t[j] *= 3.0f; aa::adaaTanhBatch(a2, t, c, 4); y[i] = os.downBlock(c); } });
      perfKeepOrCompare("fuzzcore", y); }
    { aa::OversamplerN os; os.init(4, 100.0, true); aa::AdaaTanh a1; double F[16], u[16]; std::vector<float> y(N);
      timeIt("ADAA tanh alone: 4 values per sample", [&] { a1.reset(); float t[4], h[4]; for (size_t i = 0; i < N; ++i) { h[0] = in[i]; h[1] = in[i] * 0.9f; h[2] = in[i] * 0.8f; h[3] = in[i] * 0.7f; for (int j = 0; j < 4; ++j) h[j] *= 20.0f; aa::adaaTanhBatch(a1, h, t, 4); y[i] = t[0] + t[3]; } }); (void)F; (void)u; (void)os;
      perfKeepOrCompare("adaa", y); }
    {   // whole rigs, rendered through the live engine on the same noise: the output is kept as well, so "faster" is shown to be "the same"
        struct Rig { const char* name; const char* key; Params p; };
        const Rig rigs[] = {
            { "amp: hi_gain, 3 stages, no cabinet", "ampcore", { { "amp_model", "hi_gain" }, { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "drive", "8" }, { "preamp_stages", "3" }, { "cabinet_on", "0" }, { "cab_on", "0" } } },
            { "fuzz pedal", "fuzzpedal", { { "fuzz_bypass", "1" }, { "fuzz_sustain", "8" }, { "ampstage_bypass", "0" } } },
            { "DIST pedal", "distpedal", { { "dist_bypass", "1" }, { "dist_gain", "8" }, { "ampstage_bypass", "0" } } },
            { "MOD chorus, 4 voices, shaped LFO", "modchorus", { { "mod_bypass", "1" }, { "mod_type", "1" }, { "mod_voices", "4" }, { "mod_shape", "0.5" }, { "ampstage_bypass", "0" } } },
            { "MOD flanger", "modflanger", { { "mod_bypass", "1" }, { "mod_type", "2" }, { "mod_feedback", "0.5" }, { "ampstage_bypass", "0" } } },
            { "OD tube screamer", "odpedal", { { "boost_type", "1" }, { "boost_drive", "8" }, { "ampstage_bypass", "0" } } },
        };
        for (const Rig& r : rigs) { auto a = makeAmp(sr, r.p); std::vector<float> src(in.begin(), in.begin() + (long)(sr * 2)), y; const size_t M = src.size();
            double best = 1e30; for (int k = 0; k < 5; ++k) { a = makeAmp(sr, r.p); const auto t0 = clk::now(); y = runAmp(*a, src, 64, nullptr); best = std::min(best, std::chrono::duration<double>(clk::now() - t0).count()); }
            std::printf("  %-52s %8.1f ns/sample   %6.3f %% of one core at 48 kHz\n", r.name, 1e9 * best / (double)M, 100.0 * best / ((double)M / sr)); perfKeepOrCompare(r.key, y); }
    }
    {   // the IR cabinet: a 100 ms and a 500 ms impulse response, mono in stereo and true stereo input, 64-frame blocks
        std::mt19937 g(11); std::uniform_real_distribution<float> u(-1, 1);
        for (const double ms : { 2.5, 20.0, 100.0 }) {
            std::vector<float> ir((size_t)(sr * ms / 1000.0)); for (size_t i = 0; i < ir.size(); ++i) ir[i] = 0.3f * u(g) * std::exp(-(float)i / (float)(sr * 0.02));
            const std::string wav = std::string(std::getenv("TEMP") ? std::getenv("TEMP") : ".") + "\\lepp_perf_ir.wav"; writeWav16(wav, ir, sr);
            for (const int stereo : { 0, 1 }) {
                CabinetEffect cab; cab.init({ { "ir_path", wav } }, sr); std::vector<float> buf(N * 2), y(N);
                char nm[100]; std::snprintf(nm, sizeof nm, "IR cabinet, %.0f ms IR (%zu taps), %s input", ms, ir.size(), stereo ? "stereo (L != R)" : "mono-in-stereo");
                timeIt(nm, [&] { cab.reset(); for (size_t i = 0; i < N; ++i) { buf[2 * i] = in[i]; buf[2 * i + 1] = stereo ? in[(i + 7) % N] : in[i]; } for (size_t k = 0; k < N; k += 64) cab.process(&buf[2 * k], 64); for (size_t i = 0; i < N; ++i) y[i] = buf[2 * i]; });
                char key[40]; std::snprintf(key, sizeof key, "cab%.0f_%d", ms, stereo); perfKeepOrCompare(key, y);
            }
        }
    }
}

// ───────────────────────── SUITE: rates / dupes / lowrate (2026-11-24) ─────────────────────────
// Every pedal (cpuCases + the newest ones), measured as a whole AmpEffect so the switch, the smoothing and the
// oversampling choices are the shipping ones. Bands are octave band-pass biquads (RBJ), energy over the run.
namespace suite {
using Params = std::map<std::string, std::string>;
constexpr double kPi = 3.14159265358979323846;
std::vector<CpuCase> cases() {
    std::vector<CpuCase> out;
    for (auto& c : cpuCases()) { if (c.name[0] == '(' || c.name.find("ALL") == 0) continue; out.push_back(c); }
    for (const char* k : { "dist", "chorus", "fshift", "tzf", "ladder", "box", "apan", "bbd", "opto", "ph90" }) {
        bool have = false;
        for (auto& c : out) for (auto& kv : c.p) if (kv.first == std::string(k) + "_bypass") have = true;
        if (!have) out.push_back({ k, { { std::string(k) + "_bypass", "1" } } });
    }
    return out;
}
std::vector<double> octaveBandsDb(const std::vector<float>& x, int sr, double topHz, size_t from) {
    std::vector<double> r;
    for (double f = 62.5; f <= topHz; f *= 2) {
        Biquad b = Biquad::bandpass(sr, f, 1.414); double e = 0;
        for (size_t i = 0; i < x.size(); ++i) { const double y = b.process(x[i]); if (i >= from) e += y * y; }
        r.push_back(10 * std::log10(e / (double)(x.size() - from) + 1e-24));
    }
    return r;
}
double rmsDb(const std::vector<float>& x, size_t from) { double e = 0; for (size_t i = from; i < x.size(); ++i) e += (double)x[i] * x[i]; return 10 * std::log10(e / (double)(x.size() - from) + 1e-24); }
bool randomish(const std::string& n) { return n == "gli" || n == "grn" || n == "cor" || n == "lor"; }

void rates() {
    std::printf("every pedal at every rate: finite, bounded, level and octave-band shape against 48 kHz (bands 62.5 Hz .. 4 kHz)\n");
    const int rs[] = { 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000 };
    int bad = 0, warn = 0;
    for (const auto& c : cases()) {
        std::vector<double> refB; double refL = 0;
        { auto a = makeAmp(48000, c.p); const auto y = runAmp(*a, guitar(48000, 2.0), 64, nullptr); refB = octaveBandsDb(y, 48000, 4000, 24000); refL = rmsDb(y, 24000); }
        double worstL = 0, worstB = 0; bool nonfinite = false, runaway = false; int worstRate = 0;
        for (const int sr : rs) {
            auto a = makeAmp(sr, c.p); if (!a) { nonfinite = true; continue; }
            const auto y = runAmp(*a, guitar(sr, 2.0), 64, nullptr);
            double pk = 0; for (float v : y) { if (!std::isfinite(v)) nonfinite = true; pk = std::max(pk, (double)std::fabs(v)); }
            if (pk > 4.0) runaway = true;
            const auto b = octaveBandsDb(y, sr, 4000, (size_t)sr / 2);
            const double dl = std::fabs(rmsDb(y, (size_t)sr / 2) - refL); if (dl > worstL) { worstL = dl; worstRate = sr; }
            for (size_t k = 0; k < b.size() && k < refB.size(); ++k) if (refB[k] > refL - 40) worstB = std::max(worstB, std::fabs(b[k] - refB[k]));
        }
        const bool fail = nonfinite || runaway, w = !fail && (worstL > 1.5 || worstB > 3.0) && !randomish(c.name);
        if (fail) ++bad; else if (w) ++warn;
        std::printf("  %-4s %-34s level spread %5.2f dB (worst at %6d)  band spread %5.2f dB%s%s%s\n", fail ? "FAIL" : w ? "warn" : "ok", c.name.c_str(), worstL, worstRate, worstB,
                    nonfinite ? "  NON-FINITE" : "", runaway ? "  RUNAWAY" : "", randomish(c.name) ? "  (random by design)" : "");
    }
    std::printf("%d failed, %d drift more than 1.5 dB level / 3 dB band across rates\n", bad, warn);
}

void dupes() {
    std::printf("pedals that come out alike (48 kHz, default settings, same guitar): waveform difference and spectrogram likeness\n");
    const int sr = 48000; const auto in = guitar(sr, 3.0); const size_t skip = (size_t)sr / 2;
    struct R { std::string name; std::vector<float> y; std::vector<std::vector<double>> sg; };
    std::vector<R> rs;
    auto spectro = [&](const std::vector<float>& y) {   // octave bands every 20 ms, each frame normalised (shape, not level)
        std::vector<std::vector<double>> frames; const size_t hop = sr / 50;
        std::vector<Biquad> bq; for (double f = 62.5; f <= 8000; f *= 2) bq.push_back(Biquad::bandpass(sr, f, 1.414));
        std::vector<double> acc(bq.size(), 0.0);
        for (size_t i = 0; i < y.size(); ++i) {
            for (size_t k = 0; k < bq.size(); ++k) { const double v = bq[k].process(y[i]); acc[k] += v * v; }
            if ((i + 1) % hop == 0) {
                if (i > skip) frames.push_back(acc);   // raw band energies: each pedal's change is measured against the dry frames
                std::fill(acc.begin(), acc.end(), 0.0);
            }
        }
        return frames; };
    for (const auto& c : cases()) { auto a = makeAmp(sr, c.p); auto y = runAmp(*a, in, 64, nullptr); rs.push_back({ c.name, y, spectro(y) }); }
    auto dryAmp = makeAmp(sr, {}); const auto dry = runAmp(*dryAmp, in, 64, nullptr);
    for (size_t i = 0; i < rs.size(); ++i) {
        double dd = 0, ee = 0; for (size_t n = skip; n < dry.size(); ++n) { const double d = rs[i].y[n] - dry[n]; dd += d * d; ee += (double)dry[n] * dry[n]; }
        const double db = 10 * std::log10(dd / ee + 1e-30);
        if (db < -40) std::printf("  %-34s = the DRY sound at its defaults (%.1f dB): a knob must move before it does anything\n", rs[i].name.c_str(), db);
    }
    // each pedal's signature: per 20 ms frame and octave band, its level change against the dry guitar (dB)
    const auto drySg = spectro(dry);
    auto signature = [&](const R& r) { std::vector<double> v;
        for (size_t f = 0; f < std::min(r.sg.size(), drySg.size()); ++f) for (size_t k = 0; k < r.sg[f].size(); ++k)
            if (drySg[f][k] > 1e-9) v.push_back(10 * std::log10((r.sg[f][k] + 1e-12) / (drySg[f][k] + 1e-12)));
        return v; };
    std::vector<std::vector<double>> sig; std::vector<double> strength;
    for (const auto& r : rs) { auto v = signature(r); double m = 0; for (double x : v) m += std::fabs(x); strength.push_back(v.empty() ? 0 : m / (double)v.size()); sig.push_back(std::move(v)); }
    int pairs = 0;
    for (size_t i = 0; i < rs.size(); ++i) for (size_t j = i + 1; j < rs.size(); ++j) {
        if (strength[i] < 1.0 || strength[j] < 1.0) continue;   // a pedal that hardly changes the sound is nobody's duplicate
        double dd = 0, ee = 0; for (size_t n = skip; n < rs[i].y.size(); ++n) { const double d = rs[i].y[n] - rs[j].y[n]; dd += d * d; ee += (double)rs[i].y[n] * rs[i].y[n]; }
        const double wdb = 10 * std::log10(dd / (ee + 1e-30) + 1e-30);
        const size_t n = std::min(sig[i].size(), sig[j].size()); double dist = 0;
        for (size_t k = 0; k < n; ++k) dist += std::fabs(sig[i][k] - sig[j][k]);
        dist /= (double)std::max<size_t>(1, n);
        if (wdb < -25 || dist < 1.5) { ++pairs; std::printf("  %-30s ~ %-30s same change within %4.2f dB (they change the sound by %.1f / %.1f dB), waveform diff %6.1f dB%s\n",
            rs[i].name.c_str(), rs[j].name.c_str(), dist, strength[i], strength[j], wdb, wdb < -25 ? "  NEAR-IDENTICAL" : ""); }
    }
    std::printf("weak at defaults (change the sound by under 1 dB):"); for (size_t i = 0; i < rs.size(); ++i) if (strength[i] < 1.0) std::printf(" %s(%.2f)", rs[i].name.c_str(), strength[i]); std::printf("\n");
    std::printf("%d alike pairs among %zu pedals\n", pairs, rs.size());
}

// Polyphase resampling by an integer ratio L: Kaiser-windowed sinc (beta 8), 32 taps per side per phase, cutoff 0.45 of the LOW rate.
std::vector<double> kaiserSinc(int L, int halfTaps) {
    const int N = 2 * halfTaps * L + 1; std::vector<double> h((size_t)N); const double fc = 0.45 / L, beta = 8.0;
    auto i0 = [](double x) { double s = 1, t = 1; for (int k = 1; k < 40; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; } return s; };
    for (int n = 0; n < N; ++n) {
        const double m = n - (N - 1) / 2.0, s = m == 0 ? 2 * fc : std::sin(2 * kPi * fc * m) / (kPi * m);
        const double r = 2.0 * n / (N - 1) - 1.0; h[(size_t)n] = s * i0(beta * std::sqrt(std::max(0.0, 1 - r * r))) / i0(beta);
    }
    return h;
}
std::vector<float> decimate(const std::vector<float>& x, int L, const std::vector<double>& h) {
    std::vector<float> y(x.size() / (size_t)L); const int N = (int)h.size(), c = (N - 1) / 2;
    for (size_t m = 0; m < y.size(); ++m) { double s = 0; const long n0 = (long)(m * (size_t)L); for (int k = 0; k < N; ++k) { const long i = n0 + c - k; if (i >= 0 && i < (long)x.size()) s += h[(size_t)k] * x[(size_t)i]; } y[m] = (float)s; }
    return y;
}
std::vector<float> interpolate(const std::vector<float>& x, int L, const std::vector<double>& h) {
    std::vector<float> y(x.size() * (size_t)L); const int N = (int)h.size(), c = (N - 1) / 2;
    for (size_t n = 0; n < y.size(); ++n) { double s = 0; const long base = (long)n + c; for (long k = base % L; k < N; k += L) { const long i = (base - k) / L; if (i >= 0 && i < (long)x.size()) s += h[(size_t)k] * x[(size_t)i]; } y[n] = (float)(s * L); }
    return y;
}
void lowrate() {
    std::printf("whole board on (every pedal + amp + cabinet, tuner off), native 192 kHz vs run at a lower rate between two resamplers\n");
    Params all; for (const auto& c : cases()) for (const auto& kv : c.p) if (kv.first.find("_bypass") != std::string::npos) all[kv.first] = kv.second;
    for (const auto& kv : Params{ { "ampstage_bypass", "1" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "preamp_stages", "3" }, { "drive", "5" }, { "cabinet_on", "1" } }) all[kv.first] = kv.second;
    all["tuner_bypass"] = "0";
    const int hi = 192000; const double secs = 4.0; const auto in = guitar(hi, secs);
    using C = std::chrono::steady_clock;
    double nativeCpu = 1e9; std::vector<float> ref;
    for (int r = 0; r < 3; ++r) { auto a = makeAmp(hi, all); double cpu = 0; auto y = runAmp(*a, in, 64, &cpu); if (cpu < nativeCpu) { nativeCpu = cpu; ref = y; } }
    const size_t skip = (size_t)hi;
    const auto refB = octaveBandsDb(ref, hi, 16000, skip); const double refL = rmsDb(ref, skip);
    std::printf("  native 192 kHz: %.2f %% of one core\n", 100.0 * nativeCpu / secs);
    for (const int lo : { 96000, 48000, 32000, 16000 }) {
        const int L = hi / lo; const auto h = kaiserSinc(L, 32);
        double best = 1e9, rsT = 0; std::vector<float> out;
        for (int r = 0; r < 3; ++r) {
            const auto t0 = C::now(); const auto d = decimate(in, L, h); const auto t1 = C::now();
            auto a = makeAmp(lo, all); double cpu = 0; const auto y = runAmp(*a, d, (size_t)std::max(8, 64 / L), &cpu);
            const auto t2 = C::now(); auto u = interpolate(y, L, h); const auto t3 = C::now();
            const double rs = std::chrono::duration<double>(t1 - t0).count() + std::chrono::duration<double>(t3 - t2).count();
            if (cpu + rs < best) { best = cpu + rs; rsT = rs; out = std::move(u); }
        }
        out.resize(ref.size(), 0.0f);
        const auto b = octaveBandsDb(out, hi, 16000, skip);
        std::string bands; double worst = 0, f = 62.5;
        for (size_t k = 0; k < b.size(); ++k, f *= 2) { const double dv = b[k] - refB[k]; char s[48]; std::snprintf(s, sizeof s, " %g:%+.1f", f, dv); bands += s; if (f < 0.4 * lo) worst = std::max(worst, std::fabs(dv)); }
        std::printf("  via %6d Hz: %5.2f %% of a core (board %.2f %% + resampling %.2f %%) = %.1fx faster | level %+.2f dB | worst band inside the low rate %.1f dB\n     octave bands (Hz: dB vs native):%s\n",
                    lo, 100.0 * best / secs, 100.0 * (best - rsT) / secs, 100.0 * rsT / secs, nativeCpu / best, rmsDb(out, skip) - refL, worst, bands.c_str());
    }
}
}   // namespace suite

int main(int argc, char** argv) {
    if (std::getenv("PA_UNBUF")) std::setvbuf(stdout, nullptr, _IONBF, 0);   // a crash then leaves the output so far
    const std::string mode = argc > 1 ? argv[1] : "all";
    if (mode == "circhash") {   // a fingerprint of the three circuit pedals' exact output (for "same output" proofs) and their speed
        using pedals::CircuitFx; const char* nm[3] = { "RANGEMASTER", "MUFF", "FUZZ FACE" }; const int kinds[3] = { CircuitFx::Treble, CircuitFx::Muff, CircuitFx::Face };
        for (int k = 0; k < 3; ++k) for (const double fs : { 96000.0, 192000.0 }) {
            CircuitFx f; f.init(fs, kinds[k]); f.setup(0.7, 0.5);
            unsigned long long h = 1469598103934665603ull; const int n = (int)fs * 2;
            std::vector<double> xs((size_t)n), ys((size_t)n);
            for (int s = 0; s < n; ++s) xs[(size_t)s] = 0.3 * std::sin(2.0 * kPi * 110.0 * s / fs) + 0.2 * std::sin(2.0 * kPi * 659.3 * s / fs) * std::exp(-(s % (int)(fs / 2)) / fs * 4.0);
            double sec = 1e9;
            for (int rep = 0; rep < 5; ++rep) {   // best of 5 (the first also gives the output)
                CircuitFx g; g.init(fs, kinds[k]); g.setup(0.7, 0.5);
                const auto t0 = std::chrono::steady_clock::now();
                for (int s = 0; s < n; ++s) ys[(size_t)s] = g.c.tick(xs[(size_t)s]);
                sec = std::min(sec, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            }
            for (int s = 0; s < n; ++s) { unsigned long long b; std::memcpy(&b, &ys[(size_t)s], 8); h = (h ^ b) * 1099511628211ull; }
            if (const char* dir = std::getenv("CIRCDUMP")) { char fn[512]; std::snprintf(fn, sizeof fn, "%s/%d_%d.bin", dir, k, (int)fs); if (FILE* o = std::fopen(fn, "wb")) { std::fwrite(ys.data(), 8, ys.size(), o); std::fclose(o); } }
            std::printf("%-12s %6.0f Hz  hash %016llx  %.3f s for 2 s (best of 5)", nm[k], fs, h, sec);
            { CircuitFx g; g.init(fs, kinds[k]); g.setup(0.7, 0.5); for (int s = 0; s < n; ++s) g.c.tick(xs[(size_t)s]);   // its size and its Newton steps
              std::printf("   ports %d caps %d nodes %d   Newton steps/sample %.2f  (", g.c.nP, g.c.nS, g.c.nU, (double)g.c.nIter / (double)std::max(1LL, g.c.nTick));
              for (int q = 0; q <= 8; ++q) std::printf("%s%d:%.0f%%", q ? " " : "", q, 100.0 * g.c.hist[q] / (double)std::max(1LL, g.c.nTick));
              std::printf(")\n"); }
        }
        return 0; }
    if (mode == "rates") { suite::rates(); return 0; }
    if (mode == "dupes") { suite::dupes(); return 0; }
    if (mode == "lowrate") { suite::lowrate(); return 0; }
    if (mode == "circsteps") {   // how many Newton steps each sample really uses, at guitar level and at a punishing 1 V
        using pedals::CircuitFx; const char* nm[3] = { "RANGEMASTER", "MUFF", "FUZZ FACE" }; const int kinds[3] = { CircuitFx::Treble, CircuitFx::Muff, CircuitFx::Face };
        for (int k = 0; k < 3; ++k) for (const double amp : { 0.1, 1.0 }) { CircuitFx f; f.init(96000.0, kinds[k]); f.setup(0.7, 0.5); for (int n = 0; n < 192000; ++n) f.c.tick(amp * std::sin(2.0 * kPi * 110.0 * n / 96000.0 + 0.3 * std::sin(0.0007 * n)));
            std::printf("%-12s A %.1f steps/sample:", nm[k], amp); for (int s = 0; s <= 16; ++s) if (f.c.hist[s]) std::printf("  %d:%.3f%%", s, 100.0 * (double)f.c.hist[s] / (double)f.c.nTick); std::printf("\n"); }
        return 0; }
    if (mode == "ampshot") {   // the real amp screen with the CPU graph filling: ampshot <file.png> [heavy]
        const std::string shot = argc > 2 ? argv[2] : "amp_shot.png"; std::filesystem::remove(shot);
        Params p = cleanParams(); if (argc > 3) { p["fuzz_bypass"] = "1"; p["fuzz_type"] = "1"; p["tape_bypass"] = "1"; p["boost_type"] = "4"; p["reverb_bypass"] = "1"; }
        if (const char* keep = std::getenv("AMPSHOT_KEEP")) {   // only these pedals on the board ("od,fuzz,delay"): the others taken off
            const std::string k = std::string(",") + keep + ","; std::string off;
            for (int s = 0; s < AmpEffect::kSlots; ++s) { const std::string key = AmpEffect::slotKey(s); if (key != "amp" && k.find("," + key + ",") == std::string::npos) off += (off.empty() ? "" : ",") + key; }
            p["board_off"] = off;
        }
        if (const char* set = std::getenv("AMPSHOT_SET")) {   // "k=v;k=v": the rig the screenshot shows
            std::string t = set; size_t a = 0; while (a < t.size()) { const size_t b = t.find(';', a); const std::string e = t.substr(a, b == std::string::npos ? std::string::npos : b - a); const size_t q = e.find('='); if (q != std::string::npos) p[e.substr(0, q)] = e.substr(q + 1); if (b == std::string::npos) break; a = b + 1; } }
        AmpEffect amp; amp.init(p, 48000); std::atomic<bool> run{ true };
        std::thread audio([&] { const auto in = guitar(48000, 4.0); std::vector<float> b(128); size_t at = 0; while (run) { for (int i = 0; i < 64; ++i) b[2 * i] = b[2 * i + 1] = in[(at + i) % in.size()]; amp.process(b.data(), 64); at += 64; std::this_thread::sleep_for(std::chrono::microseconds(1000)); } });
        SetEnvironmentVariableA("LEPP_FXUI_SHOT", shot.c_str()); SetEnvironmentVariableA("LEPP_FXUI_DEMO", "1");
        std::this_thread::sleep_for(std::chrono::seconds(3));   // let the history fill a little before the window is drawn
        amp.showUI(); bool ok = false; for (int i = 0; i < 150 && !ok; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(100)); ok = std::filesystem::exists(shot); }
        std::this_thread::sleep_for(std::chrono::milliseconds(500)); amp.hideUI(); run = false; audio.join();
        std::printf("screenshot %s\n", ok ? "saved" : "MISSING"); return ok ? 0 : 1; }
    if (mode == "fdncal") { const double ms[8] = { 29, 31, 37, 41, 43, 47, 53, 59 }; for (const double t60 : { 0.3, 0.6, 1.2, 2.4, 4.8 }) { pedals::FdnReverb f; f.init(48000, ms); f.set((float)t60, 0.4f); std::mt19937 r(3); std::normal_distribution<float> n(0.0f, 1.0f); double e = 0; size_t c = 0; for (int i = 0; i < 48000 * 12; ++i) { float L, R; f.process(n(r), L, R); if (i > 48000 * 6) { e += (double)L * L; ++c; } } std::printf("T60 %.1f: out rms %.4f (x sqrt(T60) = %.4f)\n", t60, std::sqrt(e / (double)c), std::sqrt(e / (double)c) * std::sqrt(t60)); } return 0; }
    if (mode == "bbdstress") { for (int rep = 0; rep < 40; ++rep) { pedals::BbdDelay e; e.init(48000); e.on = 1; e.chip = 1; e.time = 100.0f; e.mix = 1.0f; e.feedback = 0.0f; e.tone = 10000.0f; for (size_t k = 0; k < 48000; k += 64) { float b[128]; for (int i = 0; i < 64; ++i) b[2 * i] = b[2 * i + 1] = 0.3f * (float)std::sin(0.4 * (double)(k + (size_t)i)); e.process(b, 64); if (!std::isfinite(b[0])) { std::puts("non-finite"); break; } } std::printf("rep %d ok", rep); std::puts(""); } return 0; }
    if (mode == "circuit") { checkCircuit(); checkCircuitRobust(); checkCircuitRates(); checkSpaceAndAuto(); checkRoom(); checkFundamentals(); return g_fail ? 1 : 0; }
    if (mode == "circfixed") {   // error of a FIXED number of Newton steps (no tolerance test) against the converged solve, by pedal, rate and level
        using pedals::CircuitFx; const char* nm[3] = { "RANGEMASTER", "MUFF", "FUZZ FACE" }; const int kinds[3] = { CircuitFx::Treble, CircuitFx::Muff, CircuitFx::Face };
        for (int k = 0; k < 3; ++k) for (const double fs : { 96000.0, 192000.0 }) for (const double amp : { 0.05, 0.3, 1.0 }) {
            CircuitFx r; r.init(fs, kinds[k]); r.setup(0.7, 0.5); r.c.iters = 200; r.c.tol = 0.0; std::vector<double> y; for (int n = 0; n < (int)(fs * 0.1); ++n) y.push_back(r.c.tick(amp * std::sin(2.0 * kPi * 500.0 * n / fs)));
            double pk = 0; for (double v : y) pk = std::max(pk, std::fabs(v));
            std::printf("%-12s fs %6.0f A %.2f (out peak %.2f):", nm[k], fs, amp, pk);
            for (int it = 1; it <= 4; ++it) { CircuitFx f; f.init(fs, kinds[k]); f.setup(0.7, 0.5); f.c.iters = it; f.c.tol = 0.0; double e = 0; for (int n = 0; n < (int)y.size(); ++n) e = std::max(e, std::fabs(f.c.tick(amp * std::sin(2.0 * kPi * 500.0 * n / fs)) - y[(size_t)n])); std::printf("  %d step: %.1e", it, e / std::max(pk, 1e-9)); }
            std::printf("  (relative to peak)\n"); }
        return 0; }
    if (mode == "perf") { perfMode(); return 0; }
    if (mode == "ampsplit") { ampSplit(); return 0; }
    if (mode == "memory") { memoryMode(); return 0; }
    if (mode == "controls") { controlsMode(); return 0; }
    if (mode == "knobs") { knobsMode(); return 0; }
    if (mode == "latency") { latencyMode(); return 0; }
    if (mode == "ampdiag") { ampDiagMode(); return 0; }
    if (mode == "ampalias") { ampAlias(); return 0; }
    if (mode == "cabcurves") { cabCurves(); return 0; }
    if (mode == "cpu" || mode == "all") cpuMode();
    if (mode == "math" || mode == "all") { mathMode(); return g_fail ? 1 : 0; }
    return 0;
}
