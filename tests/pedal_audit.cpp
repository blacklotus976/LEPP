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
#include <chrono>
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
    c.push_back({ "comp", { { "comp_bypass", "1" }, { "comp_thresh", "0.05" }, { "comp_ratio", "4" }, { "comp_mix", "1" } } });
    c.push_back({ "wah (lfo)", { { "wah_bypass", "1" }, { "wah_depth", "1" } } });
    c.push_back({ "wah (auto)", { { "wah_bypass", "1" }, { "wah_depth", "1" }, { "wah_mode", "auto" } } });
    c.push_back({ "OD tube screamer", { { "boost_type", "1" } } });
    c.push_back({ "OD distortion (hard)", { { "boost_type", "3" } } });
    c.push_back({ "fuzz", { { "fuzz_bypass", "1" } } });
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
    for (const char* k : { "ngate", "cboost", "tuner", "vol", "whammy", "harm", "envf", "vibe", "rotary", "ring", "crush", "tape", "shim", "acou", "talk", "sinh", "dop" }) {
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
      report(finite && pk <= bound / norm * 1.02, "sinh(z): bounded on hot noise", "peak %.2f, guaranteed bound %.2f", pk, bound / norm); }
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
    for (const int sr : { 44100, 48000, 96000, 192000 }) {   // tape: the mean delay is the knob (the wow only wobbles around it)
        pedals::Tape t; t.init(sr); t.on = 1; t.time = 300; t.fb = 0.0f; t.wow = 0.0f; t.mix = 1.0f; t.drive = 0; t.tone = 8000;
        std::vector<float> in(sr * 2, 0.0f); in[500] = 0.5f; auto y = runPedal(t, in);
        size_t at = 0; for (size_t i = 600; i < y.size(); ++i) if (std::fabs(y[i]) > std::fabs(y[at < 600 ? 600 : at])) at = i;
        char n[48]; std::snprintf(n, sizeof n, "tape 300 ms @%d", sr);
        const double ms = 1000.0 * ((double)at - 500.0) / sr;
        report(std::fabs(ms - 300.0) < 1.0, n, "echo at %.3f ms (want 300)", ms);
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
    for (const int sr : { 44100, 48000, 192000 }) {
        // The law: above the threshold the OUTPUT rises 1 dB per `ratio` dB, so gain = (env/thr)^(1/ratio - 1);
        // env = a one-pole follower of the level with separate attack / release. Simulated here in double, independently.
        double worst = 0; char what[160] = "";
        for (const double A : { 0.2, 0.4, 0.8 }) for (const double ratio : { 2.0, 4.0, 10.0 }) {
            const double thr = 0.1, atkMs = 3.0, relMs = 120.0;
            auto a = makeAmp(sr, { { "comp_bypass", "1" }, { "comp_thresh", "0.1" }, { "comp_ratio", std::to_string(ratio) }, { "comp_mix", "1" }, { "comp_attack", "3" }, { "comp_release", "120" } });
            const auto in = sineWave(sr, 220.0, A, 2.0); const auto y = runAmp(*a, in, 64, nullptr);
            const double atk = 1.0 - std::exp(-1.0 / (atkMs * 0.001 * sr)), rel = 1.0 - std::exp(-1.0 / (relMs * 0.001 * sr));
            double env = 0, errMax = 0, peak = 0;
            for (size_t i = 0; i < in.size(); ++i) {
                const double lvl = std::fabs((double)in[i]); env += (lvl > env ? atk : rel) * (lvl - env);
                const double g = env > thr ? std::pow(env / thr, 1.0 / ratio - 1.0) : 1.0;
                if (i > (size_t)sr) { errMax = std::max(errMax, std::fabs((double)y[i] - in[i] * g)); peak = std::max(peak, std::fabs(in[i] * g)); }
            }
            const double rel2 = db(1.0 + errMax / std::max(peak, 1e-6));
            if (rel2 > worst) { worst = rel2; std::snprintf(what, sizeof what, "worst at A %.1f ratio %.0f: sample error %.5f of %.4f", A, ratio, errMax, peak); }
        }
        char n[56]; std::snprintf(n, sizeof n, "compressor law vs simulation @%d", sr);
        report(worst < 0.01, n, "worst sample difference %.4f dB (%s)", worst, what);
    }
    for (const int sr : { 44100, 48000, 192000 }) {   // and the static curve itself, with a slow release so the follower sits at the peak
        double worst = 0; char what[160] = "";
        for (const double A : { 0.3, 0.9 }) for (const double ratio : { 2.0, 8.0 }) {
            const double thr = 0.1; auto a = makeAmp(sr, { { "comp_bypass", "1" }, { "comp_thresh", "0.1" }, { "comp_ratio", std::to_string(ratio) }, { "comp_mix", "1" }, { "comp_attack", "1" }, { "comp_release", "400" } });
            const auto y = runAmp(*a, sineWave(sr, 100.0, A, 6.0), 64, nullptr);
            const double envPk = A * (1.0 - 0.01), wantPk = A * std::pow(envPk / thr, 1.0 / ratio - 1.0), gotPk = toneAmp(y, sr, 100.0, sr * 3, (size_t)sr * 2);
            const double err = std::fabs(db(gotPk / wantPk)); if (err > worst) { worst = err; std::snprintf(what, sizeof what, "A %.1f ratio %.0f: %.4f want %.4f", A, ratio, gotPk, wantPk); }
        }
        char n[56]; std::snprintf(n, sizeof n, "compressor static curve @%d", sr);
        report(worst < 0.5, n, "worst %.2f dB (%s)", worst, what);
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
          if (std::getenv("FZDBG")) for (const char* v : { "0", "0.25", "0.5", "1" }) { Params q = p; q["fuzz_asym"] = v; double d_, h_; const double e_ = harm(q, 0.2, d_, h_); std::printf("   fuzz_asym %s: h1 %.4f h2 %.5f dc %.5f
", v, h_, e_, d_); }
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
                           { "fuzz", { { "fuzz_bypass", "1" }, { "fuzz_sustain", "10" } } },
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
            const double lim = std::strncmp(pd.name, "fuzz", 4) == 0 ? -38.0 : (std::strncmp(pd.name, "amp", 3) == 0 ? -40.0 : -45.0);   // a fuzz is a near-square wave: it gets a looser bar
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
            auto gains = [&](double deg, double f) { cabmic::CabMic c; c.init(sr); auto p = basePars(); p.micAngle = (float)deg; p.micDistCm = 20; c.design(p); return db(cabGain(c, sr, f) / cabGain(c, sr, 500.0)); };
            double worst = 0, got45 = 0, got60 = 0; char what[100] = "";
            for (const double deg : { 30.0, 45.0, 60.0 }) {
                const double fc = 1.6 * 343.0 / (2 * kPi * a * std::sin(deg * kPi / 180.0));
                if (fc > sr * 0.4) continue;
                const double g = gains(deg, fc) - gains(0.0, fc);          // at the predicted corner: about -3 dB (a 2nd-order Q 0.6 low-pass: -4.4 dB at its corner)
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
                worst = std::max(worst, std::fabs(db(std::sqrt(ms / cabmic::kGrid)))); }
            char n[64]; std::snprintf(n, sizeof n, "mid-band level held @%d", sr);
            report(worst < 1.0, n, "worst deviation from unity over 4 mics x 7 speakers x 3 distances x 3 enclosures: %.2f dB", worst);
        }
        // 5. the microphones' own character, as a DIFFERENCE between microphones (the speaker is the same, so it cancels):
        //    the ribbon falls away at the top, the dynamic has its presence peak
        {
            auto resp = [&](int mic, double f) { cabmic::CabMic c; c.init(sr); auto p = basePars(); p.micType = mic; p.micDistCm = 30; p.speaker = 5; c.design(p); return db(cabGain(c, sr, f)); };
            const double rib = resp(2, 9000) - resp(3, 9000), pres = (resp(0, 5800) - resp(0, 2000)) - (resp(3, 5800) - resp(3, 2000));
            char n[64]; std::snprintf(n, sizeof n, "microphone colour @%d", sr);
            report(rib < -4.5 && pres > 3.0, n, "ribbon 9 kHz is %.1f dB under the condenser; the dynamic's presence (5.8 k over 2 k) is %+.1f dB over the condenser's", rib, pres);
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
                const size_t len = (size_t)(sr * 0.25); const auto x = noise(sr, 0.25, 0.3, 9); const auto y = runAmp(*a, x, 64, nullptr);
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

void mathMode() {
    checkBiquads(); checkHilbert(); checkSinh(); checkSinhSeries(); checkTime(); checkDynamics(); checkModulation(); checkSeriesKnobs(); checkPitch(); checkOctaveDownTwoAndAsym(); checkRingCrush(); checkNonlinear(); checkLevels(); checkRooms(); checkMotion(); checkPresets(); checkCabinet();
    std::printf("\n%d checks passed, %d FAILED\n", g_pass, g_fail);
}

} // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "all";
    if (mode == "ampsplit") { ampSplit(); return 0; }
    if (mode == "memory") { memoryMode(); return 0; }
    if (mode == "ampalias") { ampAlias(); return 0; }
    if (mode == "cabcurves") { cabCurves(); return 0; }
    if (mode == "cpu" || mode == "all") cpuMode();
    if (mode == "math" || mode == "all") { mathMode(); return g_fail ? 1 : 0; }
    return 0;
}
