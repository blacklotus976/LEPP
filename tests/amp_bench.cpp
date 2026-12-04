#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// amp_bench.cpp -- the guitar amp, measured offline at every sample rate:
//   latency : how many samples (and ms) from a sound going in to it coming out,
//             found by cross-correlating a quiet noise burst with the output;
//   CPU     : time spent per audio block, as a share of the block's own length;
//   health  : no NaN/inf, nothing over full scale, a note keeps its pitch.
// Run: amp_bench.exe [out.txt]
#include "SoundEffects/GuitarAmp/AmpEffect.h"
#include "SoundEffects/GuitarAmp/AmpXmas.h"
#include "SoundEffects/Eq/EqEffect.h"
#include "Recording/LookaheadLimiter.h"
#include "FxPresets.h"
#include <chrono>
#include <array>
#include <complex>
#include <fstream>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>
#include <atomic>
#include <filesystem>
#include <thread>

namespace {
using Params = std::map<std::string, std::string>;

std::unique_ptr<AmpEffect> makeAmp(int sr, const Params& extra) {
    Params p = { { "amp_model", "crunch" } };
    for (const auto& kv : extra) p[kv.first] = kv.second;
    auto a = std::make_unique<AmpEffect>();
    if (!a->init(p, sr)) return nullptr;
    return a;
}

// Samples of delay between x and y: the lag with the strongest correlation.
int latencyOf(const std::vector<float>& x, const std::vector<float>& y, int maxLag) {
    double best = -1; int lag = 0;
    for (int L = 0; L <= maxLag; ++L) {
        double s = 0;
        for (size_t i = 0; i + (size_t)L < y.size() && i < x.size(); ++i) s += (double)x[i] * y[i + (size_t)L];
        if (std::fabs(s) > best) { best = std::fabs(s); lag = L; }
    }
    return lag;
}

// Runs a mono signal through, as stereo blocks; returns the left channel.
std::vector<float> run(AmpEffect& a, const std::vector<float>& in, size_t block, double* cpu) {
    std::vector<float> out(in.size()), buf(block * 2);
    using C = std::chrono::steady_clock;
    double spent = 0;
    for (size_t at = 0; at < in.size(); at += block) {
        const size_t n = std::min(block, in.size() - at);
        for (size_t i = 0; i < n; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
        const auto t0 = C::now();
        a.process(buf.data(), n);
        spent += std::chrono::duration<double>(C::now() - t0).count();
        for (size_t i = 0; i < n; ++i) out[at + i] = buf[2 * i];
    }
    if (cpu) *cpu = spent;
    return out;
}

double peakHz(const std::vector<float>& y, int sr, size_t from, size_t len, double lo, double hi) {
    double best = 0, bestHz = 0;
    for (double f = lo; f <= hi; f += 0.5) {   // a plain DFT scan: slow, exact enough
        double re = 0, im = 0;
        for (size_t i = 0; i < len; ++i) { const double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / len); const double ph = 2 * M_PI * f * (double)i / sr; re += y[from + i] * w * std::cos(ph); im += y[from + i] * w * std::sin(ph); }
        const double m = re * re + im * im;
        if (m > best) { best = m; bestHz = f; }
    }
    return bestHz;
}
} // namespace

int main(int argc, char** argv) {
    if (argc > 2 && std::string(argv[2]) == "limitsame") {   // the constant-cost limiter vs the old full scan: bit-identical?
        struct Ref {   // the previous LookaheadLimiter, verbatim maths
            int L; size_t sz, pos = 0, xpos = 0; unsigned blocks = 0; float ceil, rel, g = 1; double sum; std::vector<float> x, r, m;
            void init(int rate) { L = std::max(1, (int)std::lround(1.5e-3 * rate)); ceil = 0.98f; rel = 1.0f - (float)std::exp(-1.0 / (80e-3 * rate));
                sz = (size_t)L + 1; x.assign(2 * (size_t)L, 0); r.assign(sz, 1); m.assign(sz, 1); sum = (double)sz; }
            void process(float* io, size_t n) { for (size_t i = 0; i < n; ++i) {
                float l = io[2*i], rr = io[2*i+1]; if (!std::isfinite(l)) l = 0; if (!std::isfinite(rr)) rr = 0;
                const float pk = std::max(std::fabs(l), std::fabs(rr)); const float need = pk > ceil ? ceil / pk : 1.0f;
                const size_t p = pos, q = xpos; const float ol = x[2*q], orr = x[2*q+1]; x[2*q] = l; x[2*q+1] = rr; xpos = (q + 1) % (size_t)L;
                r[p] = need; float mn = 1; for (size_t k = 0; k < sz; ++k) mn = std::min(mn, r[k]);
                sum += (double)mn - (double)m[p]; m[p] = mn; const float b = std::min(1.0f, (float)(sum / (double)sz));
                g = b < g ? b : g + (b - g) * rel; if (g > 0.99999f && b >= 1.0f) g = 1.0f;
                io[2*i] = ol * g; io[2*i+1] = orr * g; pos = (p + 1) % sz; }
                if (++blocks % 256 == 0) { double t = 0; for (float v : m) t += v; sum = t; } }
        };
        std::mt19937 rng(7); std::uniform_real_distribution<float> u(-1, 1); bool all = true;
        for (const int sr : { 44100, 48000, 96000, 192000 }) {
            lepp_rec::LookaheadLimiter a; a.init(sr); Ref b; b.init(sr); long long diffs = 0, n = 0;
            for (int blk = 0; blk < 4000; ++blk) {
                const int frames = 1 + (int)(rng() % 512); std::vector<float> x(2 * (size_t)frames);
                const float amp = (blk / 50) % 3 == 0 ? 0.3f : (blk / 50) % 3 == 1 ? 3.0f : 1.2f;   // quiet, crushing, near the ceiling
                for (auto& v : x) v = amp * u(rng) * (rng() % 97 == 0 ? 4.0f : 1.0f);
                if (blk == 1234) x[0] = NAN;
                auto y = x; a.process(x.data(), frames); b.process(y.data(), frames);
                for (size_t i = 0; i < x.size(); ++i, ++n) if (std::memcmp(&x[i], &y[i], 4)) ++diffs;
            }
            std::printf("%6d Hz: %lld samples, %lld differ\n", sr, n, diffs); all = all && diffs == 0;
        }
        std::printf("%s\n", all ? "IDENTICAL" : "DIFFERENT"); return all ? 0 : 1;
    }
    if (argc > 2 && std::string(argv[2]) == "limiter") {   // the master look-ahead limiter: delay and CPU at each rate
        for (const int sr : { 44100, 48000, 96000, 192000 }) {
            lepp_rec::LookaheadLimiter lim; lim.init(sr);
            std::vector<float> buf(256);
            for (size_t i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = 0.5f * (float)std::sin(i * 0.05);
            using C = std::chrono::steady_clock; const auto t0 = C::now();
            const long long blocks = 10LL * sr / 128;
            for (long long b = 0; b < blocks; ++b) lim.process(buf.data(), 128);
            const double s = std::chrono::duration<double>(C::now() - t0).count();
            std::printf("%6d Hz: delay %d samples = %.2f ms   CPU %.2f %% of one core\n", sr, lim.latency(), 1000.0 * lim.latency() / sr, 100.0 * s / 10.0);
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "heap") {   // the old suite's extreme settings, with the heap checked after each
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        const std::vector<std::map<std::string, std::string>> presets = {
            {},
            {{"amp_model","lead"},{"input_gain","10"},{"master","10"},{"preamp_stages","5"},{"bass","10"},{"treble","10"},{"mid","0"},{"presence","10"},{"resonance","10"},{"boost_type","3"},{"boost_drive","10"},{"sag","1"}},
            {{"low_cut","0"},{"high_cut","99999"},{"wah_q","0"},{"wah_min_hz","5000"},{"wah_max_hz","100"},{"wah_depth","1"},{"output_volume","50"}},
            {{"mod_type","2"},{"mod_feedback","0.9"},{"mod_mix","1"},{"delay_fb","0.9"},{"delay_mix","1"},{"delay_time","10"},{"reverb_decay","5"},{"reverb_mix","1"},{"reverb_type","1"}},
            {{"comp_ratio","10"},{"comp_thresh","0.333"},{"comp_mix","1"},{"noise_gate","0.5"},{"bias","0"},{"mod_type","3"},{"mod_mix","1"}} };
        int idx = 0;
        for (const auto& p : presets) { ++idx; for (int sr : { 44100, 48000, 96000 }) {
            { AmpEffect amp; amp.init(p, sr); std::vector<float> buf(1024);
              for (long long n = 0; n < 2LL * sr; n += 512) { for (int i = 0; i < 512; ++i) buf[2 * i] = buf[2 * i + 1] = 0.6f * (float)std::sin(2 * M_PI * 110.0 * (n + i) / sr); amp.process(buf.data(), 512); }
              std::printf("preset %d @ %d processed, heap %s\n", idx, sr, HeapValidate(GetProcessHeap(), 0, nullptr) ? "ok" : "CORRUPT"); }
            std::printf("   after destroying it: heap %s\n", HeapValidate(GetProcessHeap(), 0, nullptr) ? "ok" : "CORRUPT");
        } }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "eq") {
        std::setvbuf(stdout, nullptr, _IONBF, 0);   // EQ: rates, the ON fade, flat = untouched, presets, before and after the amp
        int bad = 0;
        std::fprintf(stderr, "eq test start\n");
        for (const int sr : { 22050, 44100, 48000, 96000, 192000 }) {
            std::vector<float> in(((size_t)sr * 2 / 128) * 128);   // whole blocks
            for (size_t i = 0; i < in.size(); ++i) { const double t = (double)i / sr; in[i] = (float)(0.25 * (std::sin(2 * M_PI * 110 * t) + 0.5 * std::sin(2 * M_PI * 1500 * t) + 0.25 * std::sin(2 * M_PI * 7000 * t))); }
            std::fprintf(stderr, "rate %d\n", sr);
            EqEffect flat; flat.init({}, sr); std::fprintf(stderr, "flat ok\n");
            EqEffect e; e.init({ { "band0", "6" }, { "band5", "-8" }, { "band9", "10" }, { "low_cut_hz", "60" }, { "high_cut_hz", "9000" } }, sr); std::fprintf(stderr, "e ok\n");
            std::vector<float> a(in.size()), b(in.size()), buf(256);
            double flatDiff = 0, pk = 0, steady = 0, sw = 0; bool fin = true;
            for (size_t at = 0; at < in.size(); at += 128) {
                if (at == (size_t)sr / 128 * 128) e.applySettings({ { "on", "0" } });   // switched off mid-note
                for (int pass = 0; pass < 2; ++pass) {
                    for (size_t i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
                    if (at == 0) std::fprintf(stderr, "pass %d\n", pass);
                    (pass ? e : flat).process(buf.data(), 128);
                    for (size_t i = 0; i < 128; ++i) (pass ? b : a)[at + i] = buf[2 * i];
                }
            }
            for (size_t i = 0; i < in.size(); ++i) { flatDiff = std::max(flatDiff, (double)std::fabs(a[i] - in[i])); pk = std::max(pk, (double)std::fabs(b[i])); fin = fin && std::isfinite(b[i]); }
            for (size_t i = 1; i < (size_t)(0.9 * sr); ++i) steady = std::max(steady, (double)std::fabs(b[i] - b[i - 1]));
            for (size_t i = (size_t)(1.3 * sr); i < in.size(); ++i) steady = std::max(steady, (double)std::fabs(b[i] - b[i - 1]));
            for (size_t i = (size_t)sr - 200; i < (size_t)(1.05 * sr); ++i) sw = std::max(sw, (double)std::fabs(b[i] - b[i - 1]));
            const bool ok = fin && flatDiff == 0.0 && sw <= steady * 1.0001 + 1e-9;
            bad += !ok;
            std::printf("%6d  flat EQ changes nothing: %s   ON->OFF step / steady %.2f   peak %.3f  %s\n", sr, flatDiff == 0.0 ? "yes" : "NO", sw / std::max(steady, 1e-9), pk, ok ? "ok" : "BAD");
        }
        // presets
        EqEffect p; p.init({ { "band3", "4.5" }, { "q", "2" } }, 48000);
        std::string msg; const auto before = p.currentSettings();
        bad += !fxpresets::store("eq", "bench eq", before, msg);
        p.applySettings({ { "band3", "-9" }, { "q", "0.5" } });
        std::map<std::string, std::string> s; bad += !fxpresets::load("eq", "bench eq", s, msg); p.applySettings(s);
        const bool back = p.currentSettings() == before; bad += !back;
        bad += !fxpresets::remove("eq", "bench eq", msg);
        std::printf("EQ preset round trip: %s\n", back ? "yes" : "NO");
        return bad;
    }
    if (argc > 2 && std::string(argv[2]) == "presets") {   // store, change, load back, delete
        int bad = 0; std::string msg;
        auto a = makeAmp(48000, {});
        auto get = [&](const char* n) { for (const auto& p : a->uiParams()) if (std::string(p.name) == n) return p.iptr ? (float)*p.iptr : *p.ptr; return -999.f; };
        auto set = [&](const char* n, float v) { for (const auto& p : a->uiParams()) if (std::string(p.name) == n) { if (p.iptr) *p.iptr = (int)v; else *p.ptr = v; } };
        set("bass", 7.5f); set("fuzz_bypass", 1.0f); set("tuner_cal", -12.0f); a->moveSlot(a->chainOrder().size() - 1, 0);
        const auto order = a->chainOrder();
        bad += !a->storePreset("bench test preset", msg); std::printf("store: %s\n", msg.c_str());
        set("bass", 2.0f); set("fuzz_bypass", 0.0f); set("tuner_cal", 30.0f); a->moveSlot(0, 5);
        bad += !a->loadPreset("bench test preset", msg); std::printf("load: %s\n", msg.c_str());
        const bool same = get("bass") == 7.5f && get("fuzz_bypass") == 1.0f && get("tuner_cal") == -12.0f && a->chainOrder() == order;
        bad += !same; std::printf("knobs and order back: %s\n", same ? "yes" : "NO");
        const auto names = a->presetNames(); const bool listed = std::find(names.begin(), names.end(), "bench test preset") != names.end();
        bad += !listed; std::printf("listed: %s\n", listed ? "yes" : "NO");
        bad += !a->deletePreset("bench test preset", msg); std::printf("delete: %s\n", msg.c_str());
        const auto after = a->presetNames(); bad += std::find(after.begin(), after.end(), "bench test preset") != after.end();
        std::printf("folder: %s\n", AmpEffect::presetDir().c_str());
        return bad;
    }
    if (argc > 2 && std::string(argv[2]) == "knobclick") {   // turning the head's knobs mid-chord must not click
        int bad = 0;
        for (const char* k : { "bass", "mid", "treble", "presence", "resonance", "scoop", "cut", "drive", "master", "low_cut", "high_cut", "mic_axis" }) {
            const int sr = 48000;
            std::vector<float> in((size_t)sr * 2);
            for (size_t i = 0; i < in.size(); ++i) { const double t = (double)i / sr; in[i] = (float)(0.2 * (std::sin(2 * M_PI * 110 * t) + 0.5 * std::sin(2 * M_PI * 165 * t))); }
            auto a = makeAmp(sr, {});
            std::vector<float> out(in.size()), buf(256);
            const size_t at1 = (size_t)sr;
            for (size_t at = 0; at < in.size(); at += 128) {
                if (at == (at1 / 128) * 128) for (const auto& p : a->uiParams()) if (std::string(p.name) == k) { std::lock_guard<std::mutex> lk(a->m_uiMutex); *p.ptr = p.lo + (p.hi - p.lo) * 0.8f; a->m_uiDirty.store(true); }
                for (size_t i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
                a->process(buf.data(), 128);
                for (size_t i = 0; i < 128; ++i) out[at + i] = buf[2 * i];
            }
            double steady = 0, sw = 0;
            for (size_t i = (size_t)(0.5 * sr); i < (size_t)(0.95 * sr); ++i) steady = std::max(steady, (double)std::fabs(out[i] - out[i - 1]));
            for (size_t i = (size_t)(1.6 * sr); i < (size_t)(1.95 * sr); ++i) steady = std::max(steady, (double)std::fabs(out[i] - out[i - 1]));
            for (size_t i = at1 - 256; i < at1 + 4800; ++i) sw = std::max(sw, (double)std::fabs(out[i] - out[i - 1]));
            const bool ok = sw <= steady * 1.5;
            bad += !ok;
            std::printf("%-10s step at the move / steady: %.2f  %s\n", k, sw / std::max(steady, 1e-9), ok ? "ok" : "CLICK");
        }
        return bad;
    }
    if (argc > 2 && std::string(argv[2]) == "xmasdebug") {   // the tracker inside a pedal, and the undertone's level against frequency
        const int sr = 48000;
        { pedals::Crooner c; c.init(sr); c.on = 1; std::vector<float> b(256); double t = 0;
          for (int blk = 0; blk < 200; ++blk) { for (int i = 0; i < 128; ++i, t += 1.0 / sr) b[2 * i] = b[2 * i + 1] = (float)(0.08 * std::sin(2 * 3.141592653589793 * 329.63 * t)); c.process(b.data(), 128); if (blk % 40 == 39) std::printf("crooner tracker after %.2f s: %.1f Hz, voices aimed %+.0f %+.0f\n", t, c.track.hz.load(), c.tv[0], c.tv[1]); } }
        for (const int R : { 2, 3, 4, 8 }) {   // the amp's converter: a 440 Hz sine at 0.1 up by R: its level at the high rate, and after coming back down
            ratec::RateConv cv(R, 1); const int n = 4800; std::vector<float> in(2 * n), hi(2 * n * R), back(2 * n);
            for (int i = 0; i < n; ++i) in[2 * i] = in[2 * i + 1] = (float)(0.1 * std::sin(2 * 3.141592653589793 * 440.0 * i / sr));
            cv.upBlock(in.data(), n, hi.data()); cv.downBlock(hi.data(), n, back.data());
            double eh = 0, eb = 0; for (int i = n * R / 2; i < n * R; ++i) eh += (double)hi[2 * i] * hi[2 * i]; for (int i = n / 2; i < n; ++i) eb += (double)back[2 * i] * back[2 * i];
            std::printf("RateConv up %d: rms at the high rate %.4f, back %.4f (the input's rms 0.0707)\n", R, std::sqrt(eh / (n * R / 2)), std::sqrt(eb / (n / 2)));
        }
        for (int withBells = 0; withBells < 2; ++withBells) {   // BELLS in the amp: the handbell's 1320 Hz on a plucked A3
            Params pv = { { "preamp_bypass", "0" }, { "power_bypass", "0" }, { "eq_bypass", "0" }, { "cabinet_on", "0" }, { "ampstage_bypass", "0" } }; if (withBells) pv["bells_bypass"] = "1";
            auto a = makeAmp(sr, pv); const size_t N = (size_t)(sr * 1.5); std::vector<float> o(N), b(256);
            for (size_t at = 0; at + 128 <= N; at += 128) { for (int i = 0; i < 128; ++i) { const double t = (at + i) / (double)sr; double v = 0; if (t > 0.1) for (int k = 1; k <= 8; ++k) v += std::sin(2 * 3.141592653589793 * 220.0 * k * (t - 0.1)) / (k * k) * std::exp(-(t - 0.1) * 0.8) * std::min(1.0, (t - 0.1) * 500); b[2 * i] = b[2 * i + 1] = (float)(0.08 * v); } a->process(b.data(), 128); for (int i = 0; i < 128; ++i) o[at + i] = b[2 * i]; }
            double re = 0, im = 0, pk = 0; for (size_t i = (size_t)(0.3 * sr); i < (size_t)(1.3 * sr); ++i) { re += o[i] * std::cos(2 * 3.141592653589793 * 1320.0 * i / sr); im += o[i] * std::sin(2 * 3.141592653589793 * 1320.0 * i / sr); pk = std::max(pk, (double)std::fabs(o[i])); }
            std::printf("amp %s bells: 1320 Hz %.5f, peak %.3f, bells made %d, runs at %d\n", withBells ? "with" : "without", 2 * std::sqrt(re * re + im * im) / sr, pk, a->pedalsMade(), a->slotOwnRate(AmpEffect::SBells));
        }
        {   // BELLS alone, fed what the amp gives it: the pluck at 48 kHz sent up by 2, 128 frames in (256 at 96 kHz), and the DLL's copy beside the header's
            ratec::RateConv cv(2, 1); pedals::Bells bl; bl.init(96000); bl.on = 1; int strikes = 0;
            HMODULE dll = LoadLibraryA("lepp_pedals.dll"); const auto fInfo = (LeppPedalInfoFn)GetProcAddress(dll, "lepp_pedal_info"); const auto fFns = (LeppPedalFuncsFn)GetProcAddress(dll, "lepp_pedal_funcs"); const auto fCnt = (LeppPedalCountFn)GetProcAddress(dll, "lepp_pedal_count");
            int idx = -1; for (int i = 0; fCnt && i < fCnt(); ++i) if (std::string(fInfo(i)->key) == "bells") idx = i;
            const LeppPedalFuncs* F = idx >= 0 ? fFns(idx) : nullptr; LeppPedal* P = F ? F->create(96000, 4096) : nullptr;
            if (P) { const LeppPedalInfo* I = fInfo(idx); for (int c = 0; c < I->controlCount; ++c) F->setControl(P, c, I->controls[c].def); F->setControl(P, 0, 1.0f); }
            std::vector<float> lo(256), hi(512), hi2(512); double eDll = 0, eHdr = 0;
            for (size_t at = 0; at + 128 <= (size_t)(sr * 1.5); at += 128) {
                for (int i = 0; i < 128; ++i) { const double t = (at + i) / (double)sr; double v = 0; if (t > 0.1) for (int k = 1; k <= 8; ++k) v += std::sin(2 * 3.141592653589793 * 220.0 * k * (t - 0.1)) / (k * k) * std::exp(-(t - 0.1) * 0.8) * std::min(1.0, (t - 0.1) * 500); lo[2 * i] = lo[2 * i + 1] = (float)(0.08 * v); }
                cv.upBlock(lo.data(), 128, hi.data()); hi2 = hi;
                const int before = bl.nextV; bl.process(hi.data(), 256); if (bl.nextV != before) ++strikes;
                if (P) F->process(P, hi2.data(), hi2.data(), 256);
                for (int i = 0; i < 256; ++i) { const double d1 = hi[2 * i], d2 = hi2[2 * i]; eHdr += d1 * d1; eDll += d2 * d2; }
            }
            std::printf("bells fed like the amp: header copy %d strikes (energy %.3f); DLL copy energy %.3f\n", strikes, eHdr, eDll);
        }
        for (const double fsB : { 48000.0, 96000.0 }) {   // BELLS alone: a plucked A3; when does it strike, and what does the bell add?
            pedals::Bells bl; bl.init(fsB); bl.on = 1; const size_t N = (size_t)(fsB * 1.5); std::vector<float> s(N * 2); int strikes = 0;
            for (size_t i = 0; i < N; ++i) { const double t = i / fsB; double v = 0; if (t > 0.1) for (int k = 1; k <= 8; ++k) v += std::sin(2 * 3.141592653589793 * 220.0 * k * (t - 0.1)) / (k * k) * std::exp(-(t - 0.1) * 0.8) * std::min(1.0, (t - 0.1) * 500); s[2 * i] = s[2 * i + 1] = (float)(0.08 * v); }
            for (size_t at = 0; at + 512 <= N; at += 512) { const int before = bl.nextV; bl.process(s.data() + 2 * at, 512); if (bl.nextV != before) { ++strikes; std::printf("  bells @%.0f: strike at %.3f s, tracker %.1f Hz\n", fsB, at / fsB, bl.track.hz.load()); } }
            std::printf("bells @%.0f Hz: %d strikes; envF %.4f envS %.4f at the end\n", fsB, strikes, bl.envF, bl.envS);
        }
        for (int variant = 0; variant < 3; ++variant) {   // the pitch shifter alone: +3 semitones on an E4
            pedals::PitchShift ps; ps.init(sr); if (variant >= 1) ps.setPeriod((float)(sr / 329.63)); if (variant == 2) ps.baseWin = (float)(sr * 0.028);
            ps.setSemis(3.0f); double re = 0, im = 0, re0 = 0, im0 = 0;
            for (int i = 0; i < sr * 2; ++i) { const float y = ps.process((float)(0.1 * std::sin(2 * 3.141592653589793 * 329.63 * i / sr))); if (i > sr) { re += y * std::cos(2 * 3.141592653589793 * 392.0 * i / sr); im += y * std::sin(2 * 3.141592653589793 * 392.0 * i / sr); re0 += y * std::cos(2 * 3.141592653589793 * 329.63 * i / sr); im0 += y * std::sin(2 * 3.141592653589793 * 329.63 * i / sr); } }
            if (variant == 0) { pedals::PitchShift q; q.init(sr); q.setSemis(3.0f); double e = 0, best = 0, bf = 0; std::vector<float> o; for (int i = 0; i < sr * 2; ++i) { const float y = q.process((float)(0.1 * std::sin(2 * 3.141592653589793 * 329.63 * i / sr))); if (i > sr) { e += y * y; o.push_back(y); } }
              for (double f = 300; f < 450; f += 0.5) { double r2 = 0, i2 = 0; for (size_t k = 0; k < o.size(); ++k) { r2 += o[k] * std::cos(2 * 3.141592653589793 * f * k / sr); i2 += o[k] * std::sin(2 * 3.141592653589793 * f * k / sr); } const double a = 2 * std::sqrt(r2 * r2 + i2 * i2) / o.size(); if (a > best) { best = a; bf = f; } }
              std::printf("  PitchShift output rms %.4f, strongest at %.1f Hz (%.4f)\n", std::sqrt(e / sr), bf, best); }
            std::printf("PitchShift +3 (variant %d): G4 %.4f, E4 left %.4f (input 0.1)\n", variant, 2 * std::sqrt(re * re + im * im) / sr, 2 * std::sqrt(re0 * re0 + im0 * im0) / sr);
        }
        { pedals::Crooner c; c.init(sr); c.on = 1; c.mix = 0.6f; std::vector<float> b(256); double t = 0; std::vector<float> out;
          for (int blk = 0; blk < 700; ++blk) { for (int i = 0; i < 128; ++i, t += 1.0 / sr) { double s = 0; for (int k = 1; k <= 8; ++k) s += std::sin(2 * 3.141592653589793 * 329.63 * k * t) / (k * k); b[2 * i] = b[2 * i + 1] = (float)(0.08 * s * std::exp(-t * 0.8)); } c.process(b.data(), 128); for (int i = 0; i < 128; ++i) out.push_back(b[2 * i]); if (blk % 140 == 139) std::printf("crooner on a plucked E4, %.2f s: tracker %.1f Hz, aimed %+.0f %+.0f, voices now %+.2f %+.2f\n", t, c.track.hz.load(), c.tv[0], c.tv[1], c.sv[0], c.sv[1]); }
          auto amp = [&](double f) { double re = 0, im = 0; for (size_t i = 24000; i < 72000; ++i) { re += out[i] * std::cos(2 * 3.141592653589793 * f * i / sr); im += out[i] * std::sin(2 * 3.141592653589793 * f * i / sr); } return 20 * std::log10(2 * std::sqrt(re * re + im * im) / 48000 + 1e-12); };
          std::printf("  standalone output: E4 %.1f dB, G4 %.1f dB, D5 %.1f dB\n", amp(329.63), amp(392.0), amp(587.33)); }
        for (const double f : { 82.4, 110.0, 165.0, 220.0, 440.0, 880.0 }) {
            pedals::Undertone u; u.init(sr); u.on = 1; u.add = 0; u.level = 1; const size_t N = sr * 2; std::vector<float> s(N * 2); for (size_t i = 0; i < N; ++i) s[2 * i] = s[2 * i + 1] = (float)(0.1 * std::sin(2 * 3.141592653589793 * f * i / sr));
            std::vector<float> dry(s); for (size_t at = 0; at < N; at += 256) u.process(s.data() + 2 * at, 256);
            double re = 0, im = 0; for (size_t i = N / 2; i < N; ++i) { const double d = s[2 * i] - dry[2 * i]; re += d * std::cos(2 * 3.141592653589793 * f / 2 * i / sr); im += d * std::sin(2 * 3.141592653589793 * f / 2 * i / sr); }
            std::printf("undertone of a %.1f Hz sine at 0.1: %.4f (wanted 0.1)\n", f, 2 * std::sqrt(re * re + im * im) / (N / 2));
        }
        {   // the same decaying A2 through the whole amp (everything else off): the undertone against the fundamental, and what the amp made of the rates
          for (int variant = 0; variant < 3; ++variant) {
            Params pv = { { "preamp_bypass", "0" }, { "power_bypass", "0" }, { "eq_bypass", "0" }, { "cab_on", "0" }, { "ampstage_bypass", "0" } };
            if (variant == 1) { pv["under_bypass"] = "1"; pv["under_level"] = "1"; } if (variant == 2) pv["bells_bypass"] = "1";
            std::printf("variant %d (%s): ", variant, variant == 0 ? "nothing on" : variant == 1 ? "undertone" : "bells");
            auto a = makeAmp(sr, pv);
            const size_t N = sr * 2; std::vector<float> s(N * 2), o(N), dr(N); for (size_t i = 0; i < N; ++i) { const double t = i / (double)sr; double v = 0; for (int k = 1; k <= 8; ++k) v += std::sin(2 * 3.141592653589793 * 110.0 * k * t) / (k * k); dr[i] = (float)(0.08 * v * std::exp(-t * 0.8)); }
            std::vector<float> b(256); for (size_t at = 0; at < N; at += 128) { for (int i = 0; i < 128; ++i) b[2 * i] = b[2 * i + 1] = dr[at + i]; a->process(b.data(), 128); for (int i = 0; i < 128; ++i) o[at + i] = b[2 * i]; }
            auto amp = [&](const std::vector<float>& y, double f) { double re = 0, im = 0; for (size_t i = N / 4; i < N * 3 / 4; ++i) { re += y[i] * std::cos(2 * 3.141592653589793 * f * i / sr); im += y[i] * std::sin(2 * 3.141592653589793 * f * i / sr); } return 2 * std::sqrt(re * re + im * im) / (N / 2); };
            std::printf("in the amp: input 110 Hz %.4f; output 110 Hz %.4f, 55 Hz %.4f; under runs at %d Hz, bells at %d Hz\n", amp(dr, 110), amp(o, 110), amp(o, 55), a->slotOwnRate(AmpEffect::SUnder), a->slotOwnRate(AmpEffect::SBells));
          }
        }
        for (int harm = 0; harm < 2; ++harm) {   // a string-like A2 (harmonics 1/k^2) without and with decay: the octave below against the fundamental
            pedals::Undertone u; u.init(sr); u.on = 1; u.add = 0; u.level = 1; const size_t N = sr * 2; std::vector<float> s(N * 2);
            for (size_t i = 0; i < N; ++i) { const double t = i / (double)sr; double v = 0; for (int k = 1; k <= 8; ++k) v += std::sin(2 * 3.141592653589793 * 110.0 * k * t) / (k * k); s[2 * i] = s[2 * i + 1] = (float)(0.08 * v * (harm ? std::exp(-t * 0.8) : 1.0)); }
            std::vector<float> dry(s); for (size_t at = 0; at < N; at += 256) u.process(s.data() + 2 * at, 256);
            auto amp = [&](const std::vector<float>& y, double f, bool diff) { double re = 0, im = 0; for (size_t i = N / 4; i < N * 3 / 4; ++i) { const double d = diff ? y[2 * i] - dry[2 * i] : y[2 * i]; re += d * std::cos(2 * 3.141592653589793 * f * i / sr); im += d * std::sin(2 * 3.141592653589793 * f * i / sr); } return 2 * std::sqrt(re * re + im * im) / (N / 2); };
            std::printf("string A2 %s: fundamental %.4f, its undertone at 55 Hz %.4f\n", harm ? "decaying" : "steady  ", amp(dry, 110, false), amp(s, 55, true));
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "xmascheck") {   // does each new pedal add what it should? (quiet input: nothing near the limiter)
        const int sr = 48000; int fails = 0;
        auto pluckS = [&](std::vector<float>& v, double t0, double hz, double dur, float amp) {   // a string: harmonics 1..8, decaying
            for (size_t i = (size_t)(t0 * sr); i < v.size() && i < (size_t)((t0 + dur) * sr); ++i) { const double t = i / (double)sr - t0; double s = 0; for (int k = 1; k <= 8; ++k) s += std::sin(2 * 3.141592653589793 * hz * k * t) / (k * k); v[i] += (float)(amp * s * std::exp(-t * 0.8) * std::min(1.0, t * 500)); } };
        auto run = [&](Params p, const std::vector<float>& in) {
            for (const auto& kv : Params{ { "preamp_bypass", "0" }, { "power_bypass", "0" }, { "eq_bypass", "0" }, { "cabinet_on", "0" }, { "output_vol", "1" }, { "noise_gate", "0" }, { "ampstage_bypass", "0" } }) if (!p.count(kv.first)) p[kv.first] = kv.second;
            auto a = makeAmp(sr, p); std::vector<float> out(in.size()), b(256);
            for (size_t at = 0; at < in.size(); at += 128) { const size_t n = std::min<size_t>(128, in.size() - at); for (size_t i = 0; i < n; ++i) b[2 * i] = b[2 * i + 1] = in[at + i]; a->process(b.data(), n); for (size_t i = 0; i < n; ++i) out[at + i] = b[2 * i]; }
            return out; };
        auto tone = [&](const std::vector<float>& y, double f, double t0, double t1) { double re = 0, im = 0; const size_t a = (size_t)(t0 * sr), b = std::min(y.size(), (size_t)(t1 * sr)); for (size_t i = a; i < b; ++i) { const double w = 0.5 - 0.5 * std::cos(2 * 3.141592653589793 * (i - a) / (b - a)); re += w * y[i] * std::cos(2 * 3.141592653589793 * f * i / sr); im += w * y[i] * std::sin(2 * 3.141592653589793 * f * i / sr); } return 20 * std::log10(2 * std::sqrt(re * re + im * im) / ((b - a) * 0.5) + 1e-12); };
        auto band = [&](const std::vector<float>& y, double t0, double t1) { double e = 0; size_t c = 0; for (size_t i = (size_t)(t0 * sr); i < y.size() && i < (size_t)(t1 * sr); ++i) { e += (double)y[i] * y[i]; ++c; } return 10 * std::log10(e / std::max<size_t>(1, c) + 1e-20); };
        auto check = [&](bool ok, const char* what, const char* detail) { std::printf("  %s %-30s %s\n", ok ? "ok  " : "FAIL", what, detail); if (!ok) ++fails; };
        char d[200];
        {   // BELLS: an A3 pluck; the ring adds the octave (440 Hz), the handbell adds its partials over the octave (440, and 3 x 440 = 1320 Hz)
            std::vector<float> x((size_t)(sr * 2.5)); pluckS(x, 0.1, 220.0, 2.4, 0.08f);
            const auto dry = run({}, x), y = run({ { "bells_bypass", "1" }, { "bells_type", "0" } }, x);
            const double r440 = tone(y, 440, 0.3, 1.3) - tone(dry, 440, 0.3, 1.3), r1320 = tone(y, 2217.6, 0.3, 1.3) - tone(dry, 2217.6, 0.3, 1.3);   // 5.04 x 440: a handbell partial that is no harmonic of the string
            std::snprintf(d, sizeof d, "octave 440 Hz %+.1f dB, the handbell's 5.04 partial (2217.6 Hz) %+.1f dB over the dry string", r440, r1320); check(r440 > 6 && r1320 > 6, "BELLS adds bells", d); }
        {   // SLEIGH: trotting with no input at all: jingles (2..10 kHz) and the trot's pulse
            std::vector<float> x((size_t)(sr * 3.0)); const auto y = run({ { "sleigh_bypass", "1" }, { "sleigh_mode", "1" }, { "sleigh_tempo", "120" } }, x);
            int peaks = 0; double prev = -200; for (double t = 0.2; t < 2.9; t += 0.02) { const double e = band(y, t, t + 0.02); if (e > -60 && prev < e - 6) ++peaks; prev = e; }
            std::snprintf(d, sizeof d, "level %.1f dB with no input; %d jingle onsets in 2.7 s (the trot at 120: about 8)", band(y, 0.2, 2.9), peaks); check(band(y, 0.2, 2.9) > -50 && peaks >= 4, "SLEIGH trots", d); }
        {   // CROONER, key C, sevenths: an E4 (the 3rd degree) gets G4 and D5 (iii7: E G B D, shell 3rd + 7th)
            std::vector<float> x((size_t)(sr * 2.0)); pluckS(x, 0.1, 329.63, 1.9, 0.08f);
            const auto y = run({ { "crooner_bypass", "1" }, { "crooner_key", "0" }, { "crooner_mode", "1" }, { "crooner_color", "7" }, { "crooner_mix", "0.6" } }, x);
            const double e = tone(y, 329.63, 0.5, 1.5), g = tone(y, 392.0, 0.5, 1.5), dd = tone(y, 493.88, 0.5, 1.5), wrong = tone(y, 415.3, 0.5, 1.5);   // in key, Triads: E gets G and B
            std::snprintf(d, sizeof d, "E4 %.1f dB; G4 %.1f, B4 %.1f dB (wanted, in key); G#4 %.1f dB (must not be)", e, g, dd, wrong); check(g > e - 15 && dd > e - 20 && wrong < g - 15, "CROONER in key: 3rd + 5th", d);
          const auto y2 = run({ { "crooner_bypass", "1" }, { "crooner_mode", "0" }, { "crooner_color", "6" }, { "crooner_mix", "0.6" } }, x);   // PARALLEL 6+7+9 on E4: C#5, D#5, F#5
          const double c6 = tone(y2, 554.37, 0.5, 1.5), c7 = tone(y2, 622.25, 0.5, 1.5), c9 = tone(y2, 739.99, 0.5, 1.5), cw = tone(y2, 587.33, 0.5, 1.5);
          std::snprintf(d, sizeof d, "6+7+9 parallel on E4: C#5 %.1f, D#5 %.1f, F#5 %.1f dB; D5 %.1f dB (must not be)", c6, c7, c9, cw); check(c6 > e - 20 && c7 > e - 20 && c9 > e - 20 && cw < c6 - 12, "CROONER parallel 6+7+9", d); }
        {   // SNOWFALL: a held G4: after the first moment the voice walks G4, F#4, F4, E4 (600 ms a step)
            std::vector<float> x((size_t)(sr * 3.4)); pluckS(x, 0.1, 392.0, 3.3, 0.1f);
            const auto y = run({ { "snow_bypass", "1" }, { "snow_rate", "600" }, { "snow_octave", "1" } }, x);
            const double s1 = tone(y, 369.99, 1.15, 1.6), s2 = tone(y, 349.23, 1.75, 2.2), s3 = tone(y, 329.63, 2.35, 2.9), off3 = tone(y, 329.63, 0.15, 0.5);
            std::snprintf(d, sizeof d, "F#4 %.1f, F4 %.1f, E4 %.1f dB in their steps; E4 before the walk %.1f dB", s1, s2, s3, off3); check(s1 > -55 && s2 > -55 && s3 > -55 && s3 > off3 + 10, "SNOWFALL walks down", d); }
        {   // FROST: one chord stab, then silence: a long icy tail, and sparkle two octaves up
            std::vector<float> x((size_t)(sr * 4.0)); pluckS(x, 0.1, 261.63, 0.4, 0.08f); pluckS(x, 0.1, 392.0, 0.4, 0.06f);
            const auto dry = run({}, x), y = run({ { "frost_bypass", "1" }, { "frost_sparkle", "0.8" } }, x);
            std::snprintf(d, sizeof d, "1.5 s after the stab: %.1f dB (dry %.1f dB)", band(y, 2.0, 2.5), band(dry, 2.0, 2.5)); check(band(y, 2.0, 2.5) > band(dry, 2.0, 2.5) + 20, "FROST rings on", d); }
        {   // UNDERTONE: a sustained A2: the octave below (55 Hz) at about the string's level; ADD 4 also 36.7 Hz (f/3); the A2 itself untouched
            std::vector<float> x((size_t)(sr * 2.0)); pluckS(x, 0.1, 110.0, 1.9, 0.08f);
            const auto dry = run({}, x), y1 = run({ { "under_bypass", "1" }, { "under_add", "0" }, { "under_level", "1" } }, x), y4 = run({ { "under_bypass", "1" }, { "under_add", "3" }, { "under_level", "1" } }, x);
            const double f0 = tone(dry, 110, 0.4, 1.4), u1 = tone(y1, 55, 0.4, 1.4), kept = tone(y1, 110, 0.4, 1.4), t3 = tone(y4, 36.67, 0.4, 1.4), none = tone(dry, 55, 0.4, 1.4);
            std::snprintf(d, sizeof d, "A2 %.1f dB (kept: %.1f); 55 Hz %.1f dB (dry had %.1f); f/3 with ADD 4 %.1f dB", f0, kept, u1, none, t3); check(u1 > f0 - 6 && u1 > none + 30 && std::fabs(kept - f0) < 2.0 && t3 > f0 - 15, "UNDERTONE adds, keeps the note", d); }
        std::printf("%s\n", fails ? "SOME FAILED" : "all ok");
        return fails ? 2 : 0;
    }
    if (argc > 2 && std::string(argv[2]) == "xmas") {   // demos of the Christmas pedals and the undertone: amp_bench.exe <outdir> xmas
        const int sr = 48000; const std::string dir = argv[1];
        auto pluck = [&](std::vector<float>& v, double t0, double hz, double dur, float amp) {   // Karplus-Strong: a plucked string
            const int N = std::max(2, (int)std::lround(sr / hz)); std::vector<float> d((size_t)N); std::mt19937 rng((unsigned)(hz * 100 + t0 * 7));
            std::uniform_real_distribution<float> u(-1.f, 1.f); for (auto& x : d) x = u(rng);
            const size_t s0 = (size_t)(t0 * sr), n = (size_t)(dur * sr); float prev = 0;
            for (size_t i = 0; i < n && s0 + i < v.size(); ++i) { const size_t k = i % (size_t)N; const float y = d[k]; d[k] = 0.4993f * (y + prev); prev = y; const float fade = i + 400 > n ? (float)(n - i) / 400.f : 1.f; v[s0 + i] += amp * y * fade; }
        };
        auto mhz = [](int m) { return 440.0 * std::pow(2.0, (m - 69) / 12.0); };
        auto writeWav = [&](const std::string& name, const std::vector<float>& L, const std::vector<float>& R) {
            float pk = 1e-9f; bool finite = true; for (size_t i = 0; i < L.size(); ++i) { pk = std::max({ pk, std::fabs(L[i]), std::fabs(R[i]) }); finite = finite && std::isfinite(L[i]) && std::isfinite(R[i]); }
            FILE* f = std::fopen((dir + "/" + name).c_str(), "wb"); if (!f) { std::printf("cannot write %s\n", name.c_str()); return; }
            const uint32_t n = (uint32_t)L.size(), bytes = n * 4, rate = sr, br = sr * 4; const uint16_t fmt = 1, ch = 2, al = 4, bits = 16; const uint32_t sz = 36 + bytes, f16 = 16;
            std::fwrite("RIFF", 1, 4, f); std::fwrite(&sz, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&f16, 4, 1, f); std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f);
            std::fwrite(&rate, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(&al, 2, 1, f); std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
            const float g = pk > 0.9f ? 0.9f / pk : 1.0f;   // only turned down when it would clip; otherwise as it came out
            for (size_t i = 0; i < L.size(); ++i) { const int16_t a = (int16_t)(L[i] * g * 32767), b = (int16_t)(R[i] * g * 32767); std::fwrite(&a, 2, 1, f); std::fwrite(&b, 2, 1, f); }
            std::fclose(f); std::printf("%-34s peak %.3f %s\n", name.c_str(), pk, finite ? "" : "NOT FINITE");
        };
        auto render = [&](Params p, const std::vector<float>& in, const std::string& name) {
            for (const auto& kv : Params{ { "preamp_bypass", "0" }, { "power_bypass", "0" }, { "eq_bypass", "0" }, { "cab_on", "0" }, { "output_vol", "1" }, { "noise_gate", "0" } }) if (!p.count(kv.first)) p[kv.first] = kv.second;
            auto a = makeAmp(sr, p); std::vector<float> L(in.size()), R(in.size()), buf(256);
            for (size_t at = 0; at < in.size(); at += 128) { const size_t n = std::min<size_t>(128, in.size() - at); for (size_t i = 0; i < n; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i]; a->process(buf.data(), n); for (size_t i = 0; i < n; ++i) { L[at + i] = buf[2 * i]; R[at + i] = buf[2 * i + 1]; } }
            writeWav(name, L, R);
        };
        // the takes: Jingle Bells (its first phrase, C major), a held note, a Cmaj7 strum, a low riff and chords
        std::vector<float> jingle((size_t)(sr * 6.5)), held((size_t)(sr * 7)), strum((size_t)(sr * 6)), riff((size_t)(sr * 7));
        { const int m[] = { 64, 64, 64, 64, 64, 64, 64, 67, 60, 62, 64 }; const double d[] = { 1, 1, 2, 1, 1, 2, 1, 1, 1.5, 0.5, 4 }; double t = 0.2; const double q = 0.36;
          for (int k = 0; k < 11; ++k) { pluck(jingle, t, mhz(m[k]), d[k] * q + 0.25, 0.35f); t += d[k] * q; } }
        { pluck(held, 0.2, mhz(67), 3.2, 0.4f); pluck(held, 3.6, mhz(64), 3.2, 0.4f); }
        { const int ch[] = { 48, 52, 55, 59, 64 }; for (int r = 0; r < 2; ++r) for (int k = 0; k < 5; ++k) pluck(strum, 0.2 + r * 2.8 + k * 0.03, mhz(ch[k]), 2.7, 0.22f); }
        { const int rf[] = { 40, 43, 45, 43, 40 }; for (int k = 0; k < 5; ++k) pluck(riff, 0.2 + k * 0.45, mhz(rf[k]), 0.5, 0.4f);
          const int c1[] = { 40, 47, 52, 56, 59, 64 }, c2[] = { 45, 52, 57, 60, 64 }; for (int k = 0; k < 6; ++k) pluck(riff, 2.6 + k * 0.03, mhz(c1[k]), 2.0, 0.2f); for (int k = 0; k < 5; ++k) pluck(riff, 4.7 + k * 0.03, mhz(c2[k]), 2.2, 0.2f); }
        const Params room = { { "reverb_bypass", "1" }, { "reverb_type", "2" }, { "reverb_mix", "0.2" } };
        auto with = [&](Params p) { for (const auto& kv : room) if (!p.count(kv.first)) p[kv.first] = kv.second; return p; };
        render(with({}), jingle, "xmas_00_jingle_dry.wav");
        render(with({ { "bells_bypass", "1" }, { "bells_type", "0" } }), jingle, "xmas_01_bells_handbell.wav");
        render(with({ { "bells_bypass", "1" }, { "bells_type", "2" }, { "bells_ring", "0.2" } }), jingle, "xmas_02_bells_celesta.wav");
        render(with({ { "bells_bypass", "1" }, { "bells_type", "1" }, { "bells_decay", "5" } }), jingle, "xmas_03_bells_church.wav");
        render(with({ { "sleigh_bypass", "1" }, { "sleigh_mode", "2" }, { "sleigh_tempo", "167" } }), jingle, "xmas_04_sleigh_trot.wav");
        render(with({ { "crooner_bypass", "1" }, { "crooner_color", "0" } }), jingle, "xmas_05_crooner_6.wav");
        render(with({ { "crooner_bypass", "1" }, { "crooner_color", "1" } }), jingle, "xmas_05b_crooner_maj7.wav");
        render(with({ { "crooner_bypass", "1" }, { "crooner_color", "2" } }), jingle, "xmas_05c_crooner_9.wav");
        render(with({ { "crooner_bypass", "1" }, { "crooner_color", "3" } }), jingle, "xmas_06_crooner_6+9.wav");
        render(with({ { "crooner_bypass", "1" }, { "crooner_color", "6" } }), jingle, "xmas_06b_crooner_6+7+9.wav");
        render(with({ { "snow_bypass", "1" } }), held, "xmas_07_snowfall_down.wav");
        render(with({ { "snow_bypass", "1" }, { "snow_pattern", "1" } }), held, "xmas_08_snowfall_up.wav");
        render(with({ { "frost_bypass", "1" } }), strum, "xmas_09_frost_chord.wav");
        render(with({ { "frost_bypass", "1" }, { "frost_sparkle", "0.9" } }), jingle, "xmas_10_frost_jingle.wav");
        render(with({ { "bells_bypass", "1" }, { "bells_type", "2" }, { "sleigh_bypass", "1" }, { "sleigh_mode", "2" }, { "sleigh_tempo", "167" }, { "sleigh_level", "0.35" }, { "frost_bypass", "1" }, { "frost_mix", "0.3" } }), jingle, "xmas_11_whole_sleigh_ride.wav");
        render(with({}), riff, "under_00_riff_dry.wav");
        render(with({ { "under_bypass", "1" }, { "under_add", "0" }, { "under_level", "0.8" } }), riff, "under_01_octave.wav");
        render(with({ { "under_bypass", "1" }, { "under_add", "3" }, { "under_level", "0.8" } }), riff, "under_02_four_undertones.wav");
        render(with({ { "under_bypass", "1" }, { "under_add", "0" }, { "under_level", "0.8" }, { "under_env", "0.7" } }), riff, "under_03_octave_bloom.wav");
        render(with({ { "under_bypass", "1" }, { "under_add", "0" }, { "under_level", "0.8" }, { "boost_type", "3" }, { "boost_drive", "7" } }), riff, "under_04_octave_then_drive.wav");
        render(with({ { "under_bypass", "1" }, { "under_add", "0" }, { "under_level", "1.0" } }), jingle, "under_05_jingle_octave_down.wav");
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "padrive") {   // how hard each voicing drives the power amp, by MASTER
        const int sr = 48000; std::vector<float> in((size_t)sr * 2); std::mt19937 rng(3); std::uniform_real_distribution<float> u(-1.f, 1.f);
        { const int M = sr / 82; std::vector<float> d((size_t)M); for (auto& x : d) x = u(rng); float prev = 0; for (size_t i = 0; i < in.size(); ++i) { const size_t k = i % M; const float y = d[k]; d[k] = 0.4995f * (y + prev); prev = y; in[i] = 0.3f * y; } }
        for (const char* m : { "clean", "crunch", "lead", "hi_gain" }) { std::printf("%-8s", m); for (const char* ms : { "2", "5", "8", "10" }) {
            auto a = makeAmp(sr, { { "amp_model", m }, { "master", ms } }); std::vector<float> buf(256);
            for (size_t at = 0; at + 128 <= in.size(); at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i]; a->process(buf.data(), 128); }
            std::printf("  master %s: %.2f", ms, a->paInPeak()); } std::printf("\n"); }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "paunit") {   // the power amp alone: a 65 Hz tone at three levels; its output level and harmonics, per knob
        auto meas = [&](power::Params p, float amp) { power::PowerAmp pa; pa.design(p); pa.reset(); const int N = (int)p.fs; double s1 = 0, c1 = 0, tot = 0; int cnt = 0;
            for (int i = 0; i < N; ++i) { const double ph = 2 * 3.14159265 * 65.0 * i / p.fs; const float y = pa.process(amp * (float)std::sin(ph));
                if (i > N / 2) { s1 += y * std::sin(ph); c1 += y * std::cos(ph); tot += (double)y * y; ++cnt; } }
            const double f = 2 * std::sqrt(s1 * s1 + c1 * c1) / cnt, rmsAll = std::sqrt(tot / cnt), h = std::sqrt(std::max(0.0, rmsAll * rmsAll - f * f / 2));
            return std::make_pair(20 * std::log10(f + 1e-12), 20 * std::log10(h / (f / std::sqrt(2.0)) + 1e-12)); };
        for (float amp : { 0.3f, 1.0f, 3.0f }) {
            power::Params b; b.fs = 192000;
            auto pr = [&](const char* what, power::Params p) { auto r = meas(p, amp); std::printf("in %.1f %-14s fund %6.1f dB  THD %6.1f dB\n", amp, what, r.first, r.second); };
            pr("default", b);
            { auto p = b; p.sag = 1; pr("sag 1", p); }   { auto p = b; p.sag = 0; pr("sag 0", p); }
            { auto p = b; p.xfmrDrive = 1; pr("xfmr 1", p); } { auto p = b; p.xfmrDrive = 0; pr("xfmr 0", p); }
            { auto p = b; p.rectifier = 1; pr("tube rect", p); } { auto p = b; p.ripple = 1; pr("ripple 1", p); }
            { auto p = b; p.tube = 1; pr("EL34", p); } { auto p = b; p.tube = 3; pr("6V6", p); }
            { auto p = b; p.nfb = 0; pr("nfb 0", p); } { auto p = b; p.nfb = 1; pr("nfb 1", p); }
            { auto p = b; p.piBalance = 1; pr("pi 1", p); }
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "pamicro") {   // the physical power amp alone at 384 kHz: cycles per sample
        power::PowerAmp pa; power::Params pp; pp.fs = 384000; pp.ripple = std::getenv("PA_RIP") ? 1.0f : 0.0f; pa.design(pp); pa.reset();
        const int N = 384000 * 4; std::vector<float> x(N); for (int i = 0; i < N; ++i) x[i] = 0.8f * (float)std::sin(2 * 3.14159265 * 110 * i / 384000.0);
        std::vector<double> t; double sum = 0;
        for (int rep = 0; rep < 7; ++rep) { std::vector<float> y = x; const auto t0 = std::chrono::steady_clock::now();
            for (int at = 0; at < N; at += 8) pa.processBlock(y.data() + at, 8);
            t.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); for (int i = 0; i < N; i += 97) sum += y[i]; }
        std::sort(t.begin(), t.end());
        std::printf("power amp alone: %.1f ns per sample at 384 kHz = %.2f %% of a core (check %.6f)\n", t[3] / N * 1e9, t[3] / 4.0 * 100.0, sum);
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "costsplit") {   // what each block of the amp costs: the amp with one block taken out at a time
        const int sr = 48000; const size_t N = (size_t)sr * 4;
        std::vector<float> in(N); { std::mt19937 rng(2); std::uniform_real_distribution<float> u(-1.f, 1.f); for (size_t i = 0; i < N; ++i) in[i] = 0.3f * (float)std::sin(2 * 3.14159265 * 110 * i / sr) + 0.01f * u(rng); }
        auto cpu = [&](Params p) { std::vector<double> t; for (int rep = 0; rep < 7; ++rep) { auto a = makeAmp(sr, p); std::vector<float> buf(256);
                const auto t0 = std::chrono::steady_clock::now();
                for (size_t at = 0; at + 128 <= N; at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i]; a->process(buf.data(), 128); }
                t.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 4.0 * 100.0); }
            std::sort(t.begin(), t.end()); return t[3]; };
        Params base = { { "amp_model", "hi_gain" }, { "cabinet_on", "0" } };
        if (const char* cb = std::getenv("COST_BASE")) { std::string s(cb); size_t at = 0; while (at < s.size()) { size_t e = s.find(',', at); if (e == std::string::npos) e = s.size(); const std::string kv = s.substr(at, e - at); base[kv.substr(0, kv.find('='))] = kv.substr(kv.find('=') + 1); at = e + 1; } }
        const double full = cpu(base);
        std::printf("amp, hi-gain, no cab: %.2f %%\n", full);
        for (const char* kv : { "power_bypass=0", "power_model=0", "eq_bypass=0", "preamp_stages=1", "preamp_bypass=0", "ampstage_bypass=0", "oversample=1", "tube_model=1", "bloom=0", "cf_comp=0", "pick=0", "clarity=0", "bright=0", "noise_gate=0", "nfb=0", "spk_load=0", "xfmr_drive=0", "ripple=0", "comp_bypass=0", "delay_bypass=0", "reverb_bypass=0", "mod_bypass=0", "level_match=0", "output_vol=1", "boost_type=0" }) {
            const std::string k(kv); Params p = base; p[k.substr(0, k.find('='))] = k.substr(k.find('=') + 1);
            const double c = cpu(p); std::printf("  %-18s %5.2f %%  (saves %+5.2f)\n", kv, c, full - c); }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "perf") {   // CPU per part (median of 5 runs, % of one core at 48 kHz) and aliasing per oversampling
        const int sr = 48000; const size_t N = (size_t)sr * 4;
        std::vector<float> in(N); { std::mt19937 rng(2); std::uniform_real_distribution<float> u(-1.f, 1.f); const int M = sr / 110; std::vector<float> d((size_t)M); for (auto& x : d) x = u(rng); float prev = 0;
            for (size_t i = 0; i < N; ++i) { if (i % (size_t)(sr / 2) == 0) for (auto& x : d) x = u(rng); const size_t k = i % M; const float y = d[k]; d[k] = 0.498f * (y + prev); prev = y; in[i] = 0.3f * y; } }
        auto cpu = [&](Params p) { std::vector<double> t; for (int rep = 0; rep < 5; ++rep) { auto a = makeAmp(sr, p); std::vector<float> buf(256);
                const auto t0 = std::chrono::steady_clock::now();
                for (size_t at = 0; at + 128 <= N; at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i]; a->process(buf.data(), 128); }
                t.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 4.0 * 100.0); }
            std::sort(t.begin(), t.end()); return t[2]; };
        const double full = cpu({ { "amp_model", "hi_gain" } });
        const double noCab = cpu({ { "amp_model", "hi_gain" }, { "cabinet_on", "0" } });
        const double cabOnly = cpu({ { "amp_model", "hi_gain" }, { "ampstage_bypass", "0" } });
        const double classic = cpu({ { "amp_model", "hi_gain" }, { "power_model", "0" }, { "cabinet_on", "0" } });
        const double os4 = cpu({ { "amp_model", "hi_gain" }, { "cabinet_on", "0" }, { "oversample", "4" } });
        const double os2 = cpu({ { "amp_model", "hi_gain" }, { "cabinet_on", "0" }, { "oversample", "2" } });
        const double twoMic = cpu({ { "amp_model", "hi_gain" }, { "ampstage_bypass", "0" }, { "mic2_mode", "1" }, { "room", "0.5" }, { "air", "0.5" } });
        std::printf("CPU (%% of one core at 48 kHz):\n  amp + cab (hi-gain, defaults)   %5.2f\n  amp, no cab                     %5.2f\n  cab only                        %5.2f\n  cab, 2 mics + room + air        %5.2f\n  amp, classic power, no cab      %5.2f\n  amp at 4x oversampling          %5.2f\n  amp at 2x oversampling          %5.2f\n",
            full, noCab, cabOnly, twoMic, classic, os4, os2);
        // aliasing: a high sine (3.7 kHz) through hi-gain, no cab: what lands off its harmonics, by oversampling
        std::printf("aliasing (hi-gain, a 3.7 kHz sine, no cab): energy that is NOT a harmonic of it, relative to the whole:\n");
        const char* only = std::getenv("ALIAS_VARIANTS");
        for (const char* variant : { "physical", "classic", "power off", "bloom 0", "bias_x 0", "bloom 0 bias_x 0", "sag 0", "all memory off", "nfb 0", "xfmr 0", "load 0", "pi 0", "ripple 0", "master 2.3", "master 1", "tube 0", "tube 1", "tube 2", "tube 3", "bias 1" }) for (const char* os : { "2", "4", "8", "16" }) {
            if (const char* oo = std::getenv("ALIAS_OS")) if (std::string(oo) != os) continue;
            if (only && std::string(only).find(std::string(",") + variant + ",") == std::string::npos) continue;
            Params pv = { { "amp_model", "hi_gain" }, { "cabinet_on", "0" }, { "oversample", os }, { "drive", "8" }, { "output_volume", std::getenv("ALIAS_VOL") ? std::getenv("ALIAS_VOL") : "1" } };
            if (const char* ex = std::getenv("ALIAS_EXTRA")) { std::string s(ex); size_t at = 0; while (at < s.size()) { size_t e = s.find(',', at); if (e == std::string::npos) e = s.size(); const std::string kv = s.substr(at, e - at); pv[kv.substr(0, kv.find('='))] = kv.substr(kv.find('=') + 1); at = e + 1; } }
            if (std::string(variant) == "classic") pv["power_model"] = "0"; if (std::string(variant) == "power off") pv["power_bypass"] = "0";
            const std::string vv(variant);
            if (vv.find("bloom 0") != std::string::npos || vv == "all memory off") pv["bloom"] = "0";
            if (vv.find("bias_x 0") != std::string::npos || vv == "all memory off") pv["bias_x"] = "0";
            if (vv == "sag 0" || vv == "all memory off") pv["sag"] = "0";
            if (vv.rfind("master ", 0) == 0) pv["master"] = vv.substr(7);
            if (vv.rfind("tube ", 0) == 0) pv["tube_type"] = vv.substr(5); if (vv == "bias 1") pv["power_bias"] = "1";
            if (vv == "nfb 0") pv["negative_feedback"] = "0"; if (vv == "xfmr 0") pv["xfmr_drive"] = "0"; if (vv == "load 0") pv["spk_load"] = "0"; if (vv == "pi 0") pv["pi_balance"] = "0";
            std::printf("  %-10s", variant);
            auto a = makeAmp(sr, pv);
            const size_t M = (size_t)sr * 2; std::vector<float> y(M), buf(256); const double f0 = 3700.0;
            for (size_t at = 0; at + 128 <= M; at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = 0.3f * (float)std::sin(2 * 3.14159265 * f0 * (at + i) / sr); a->process(buf.data(), 128); for (int i = 0; i < 128; ++i) y[at + i] = buf[2 * i]; }
            // the strongest single tone that is NOT a harmonic (that is what aliasing is: tones folded back to unrelated frequencies),
            // against the fundamental. A Hann-windowed scan every 10 Hz from 40 Hz to 23.9 kHz, skipping 80 Hz round each harmonic.
            const size_t L = (size_t)sr; const float* yy = y.data() + (M - L);
            auto lineDb = [&](double f) { double s = 0, c = 0; for (size_t i = 0; i < L; ++i) { const double w = 0.5 - 0.5 * std::cos(2 * 3.14159265 * i / L), ph = 2 * 3.14159265 * f * i / sr; s += w * yy[i] * std::sin(ph); c += w * yy[i] * std::cos(ph); } return 10 * std::log10(s * s + c * c + 1e-30); };
            const double fund = lineDb(f0); double worst = -300, at = 0;
            for (double f = 40; f < sr * 0.4979; f += 10) { const double h = f / f0; if (std::fabs(h - std::round(h)) * f0 < 80) continue; const double d = lineDb(f); if (d > worst) { worst = d; at = f; } }
            std::printf("  %2sx: strongest alias %6.1f dB under the fundamental (at %.0f Hz)\n", os, fund - worst, at);
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "cabcurve") {   // the cabinet's response at a microphone place, as a curve file: amp_bench <dir> cabcurve <pos> <distcm> <out.csv>
        //   ... cabcurve <pos> <distcm> <out.csv> [enclosure 0..7] [speaker 0 = its own, 1..9] [mic type 0..3] [angle deg]
        if (argc < 6) return 1;
        { int ns = 0; cabmic::speakerTable(ns);   // every fitted speaker file that is there
          for (int i = 0; i < ns; ++i) { std::ifstream f("speakers/spk" + std::to_string(i + 1) + ".txt"); cabmic::FittedVoicing v;
              if (f) { const std::string t((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); if (cabmic::parseVoicing(t, v)) cabmic::fittedTable()[i] = v; } } }
        for (int i = 0; i < 4; ++i) { std::ifstream f("mics/mic" + std::to_string(i + 1) + ".txt"); cabmic::FittedMic v;   // and every fitted microphone
            if (f) { const std::string t((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); if (cabmic::parseMic(t, v)) cabmic::fittedMicTable()[i] = v; } }
        cabmic::CabMic c; c.init(48000.0); cabmic::CabMic::Params pp; pp.enclosure = argc > 6 ? std::atoi(argv[6]) : 0; pp.speaker = argc > 7 ? std::atoi(argv[7]) : 0;
        if (argc > 8) pp.micType = std::atoi(argv[8]); if (argc > 9) pp.micAngle = (float)std::atof(argv[9]);
        pp.micPos = (float)std::atof(argv[3]); pp.micDistCm = (float)std::atof(argv[4]); pp.room = 0; pp.lowCut = 20; pp.highCut = 20000; c.design(pp);
        const int L = 8192; std::vector<float> buf((size_t)L * 2, 0.0f); buf[0] = buf[1] = 1.0f;
        for (int at = 0; at < L; at += 256) c.process(buf.data() + 2 * at, 256);
        FILE* o = std::fopen(argv[5], "w");
        for (int g = 0; g < 300; ++g) { const double f = 40.0 * std::pow(12000.0 / 40.0, g / 299.0), w = 2 * 3.14159265358979 * f / 48000.0; double re = 0, im = 0;
            for (int i = 0; i < L; ++i) { re += buf[2 * (size_t)i] * std::cos(w * i); im -= buf[2 * (size_t)i] * std::sin(w * i); } std::fprintf(o, "%.2f,%.3f\n", f, 10 * std::log10(re * re + im * im + 1e-30)); }
        std::fclose(o); return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "spkresp") {   // the cabinet's response (1x12, its own speaker, mic on axis at 30 cm) at a few frequencies: amp_bench <dir> spkresp <speaker 1..6>
        const int sr = 48000; const int spk = argc > 3 ? std::atoi(argv[3]) : 1;
        std::printf("speaker %d:", spk);
        for (const double hz : { 100.0, 300.0, 1000.0, 2000.0, 2500.0, 3000.0, 4000.0, 5000.0, 7000.0 }) {
            Params p = { { "ampstage_bypass", "0" }, { "cabinet_on", "1" }, { "output_volume", "0.3" }, { "cab_enclosure", "0" }, { "cab_speaker", std::to_string(spk) }, { "mic_dist", "30" }, { "mic_pos", "0" } };
            auto a = makeAmp(sr, p); const int N = sr / 2; std::vector<float> buf(256); double si = 0, co = 0; int cnt = 0;
            for (int at = 0; at < N; at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = 0.2f * (float)std::sin(2 * 3.14159265 * hz * (at + i) / sr);
                a->process(buf.data(), 128); if (at > N / 2) for (int i = 0; i < 128; ++i) { const double ph = 2 * 3.14159265 * hz * (at + i) / sr; si += buf[2 * i] * std::sin(ph); co += buf[2 * i] * std::cos(ph); ++cnt; } }
            std::printf("  %5.0f:%6.1f", hz, 20 * std::log10(2 * std::sqrt(si * si + co * co) / cnt / 0.2));
        }
        std::printf("\n"); return 0;
    }
    if (argc > 2 && (std::string(argv[2]) == "fitspeaker" || std::string(argv[2]) == "fitselftest" || std::string(argv[2]) == "fitrange")) {
        // Fits a speaker voicing (the cabinet's speaker chain: resonance high-pass and hump, a 4th-order roll-off, up to 24 peaks/dips) to
        // measured magnitude responses.
        //   amp_bench <dir> fitspeaker <out spkN.txt> <curve.csv>[@pos,distcm] [<curve2.csv>@pos,distcm ...]
        //     one curve: fitted as it is. Several, each with the microphone's place (pos 0 cap .. 1 edge, distance in cm): the WHOLE-CABINET
        //     fit: what our microphone geometry adds at each place (computed by the cabinet itself, with a flat speaker) is taken off each
        //     curve, and the speaker is fitted to what they agree on: the model then matches at every measured place, not only one.
        //   fitselftest: a made-up speaker (known resonance, roll-off and 15 peaks) is measured and fitted back.
        //   fitrange: 60 random realistic speaker curves NOT made by this model (other roll-off orders, irregular bumps) are fitted: the error
        //     says how much of the space of real speakers the cabinet can take on.
        using cabmic::FSpec; const double fsr = 48000.0; const int G = 240;
        std::vector<double> fq(G); for (int g = 0; g < G; ++g) fq[(size_t)g] = 50.0 * std::pow(13000.0 / 50.0, (double)g / (G - 1));
        struct Model { double fs = 80, resDb = 4, resQ = 1.2, lp = 5000; std::vector<FSpec> pk; };
        auto respDb = [&](const Model& m, double f) {
            std::complex<double> h = cabmic::response(Biquad::highpass(fsr, std::max(20.0, 0.8 * m.fs), 0.9), f, fsr) * cabmic::response(Biquad::peaking(fsr, 1.15 * m.fs, m.resDb, std::max(0.3, m.resQ)), f, fsr)
                                   * cabmic::response(Biquad::lowpass(fsr, m.lp, 0.5412), f, fsr) * cabmic::response(Biquad::lowpass(fsr, m.lp, 1.3066), f, fsr);
            for (const FSpec& p : m.pk) h *= cabmic::response(Biquad::peaking(fsr, p.f, p.db, std::max(0.3, p.q)), f, fsr);
            return 20.0 * std::log10(std::abs(h) + 1e-12); };
        auto norm = [&](std::vector<double>& v) { double m = 0; int c = 0; for (int g = 0; g < G; ++g) if (fq[(size_t)g] > 300 && fq[(size_t)g] < 3000) { m += v[(size_t)g]; ++c; } m /= std::max(1, c); for (auto& x : v) x -= m; };
        auto curve = [&](const Model& m) { std::vector<double> v(G); for (int g = 0; g < G; ++g) v[(size_t)g] = respDb(m, fq[(size_t)g]); norm(v); return v; };
        // the fitter: a target curve -> the model; its error in dB RMS
        auto fit = [&](const std::vector<double>& tgt, double& errOut) {
            auto err = [&](const Model& m) { const auto v = curve(m); double e = 0; for (int g = 0; g < G; ++g) { const double d = v[(size_t)g] - tgt[(size_t)g]; e += d * d; } return std::sqrt(e / G); };
            Model m; { int gb = 0; for (int g = 0; g < G; ++g) if (fq[(size_t)g] < 200 && tgt[(size_t)g] > tgt[(size_t)gb]) gb = g; m.fs = std::clamp(fq[(size_t)gb] / 1.15, 50.0, 160.0);
                       m.lp = 8000; for (int g = G - 1; g >= 0; --g) if (fq[(size_t)g] > 2000 && tgt[(size_t)g] > -6.0) { m.lp = fq[(size_t)g]; break; } }
            auto refine = [&](Model& md, int passes) {
                for (int pass = 0; pass < passes; ++pass) {
                    const double sc = 1.0 / (1 + pass);
                    auto tryv = [&](double& v, double step, double lo, double hi) { double best = err(md); for (const double s : { step, -step }) { const double o = v; v = std::clamp(o + s, lo, hi); const double e = err(md); if (e < best) best = e; else v = o; } };
                    tryv(md.fs, 8 * sc, 40, 180); tryv(md.resDb, 1.5 * sc, -3, 12); tryv(md.resQ, 0.3 * sc, 0.4, 4); tryv(md.lp, 400 * sc, 1500, 12000);
                    for (auto& p : md.pk) { tryv(p.f, p.f * 0.04 * sc, 150, 12000); tryv(p.db, 1.0 * sc, -18, 18); tryv(p.q, p.q * 0.2 * sc, 0.4, 16); }
                }
            };
            refine(m, 10);
            for (int k = 0; k < cabmic::kMaxFit; ++k) {
                const auto v = curve(m); int gw = -1; double w = 0;
                for (int g = 0; g < G; ++g) if (fq[(size_t)g] > 200 && fq[(size_t)g] < 12500) { const double d = tgt[(size_t)g] - v[(size_t)g]; if (std::fabs(d) > std::fabs(w)) { w = d; gw = g; } }
                if (gw < 0 || std::fabs(w) < 0.3) break;
                int a = gw, b = gw; while (a > 0 && std::fabs(tgt[(size_t)a] - v[(size_t)a]) > std::fabs(w) * 0.5) --a; while (b < G - 1 && std::fabs(tgt[(size_t)b] - v[(size_t)b]) > std::fabs(w) * 0.5) ++b;
                const double bw = std::max(fq[(size_t)b] - fq[(size_t)a], fq[(size_t)gw] * 0.05);
                m.pk.push_back(FSpec{ cabmic::kPeak, fq[(size_t)gw], w, std::clamp(fq[(size_t)gw] / bw, 0.5, 14.0) });
                refine(m, 4);
            }
            refine(m, 12);
            errOut = err(m); return m;
        };
        auto readCurve = [&](const std::string& path, std::vector<double>& tgt) {
            std::ifstream f(path); std::vector<std::pair<double, double>> pts; std::string line;
            while (std::getline(f, line)) { double a, b; if (std::sscanf(line.c_str(), "%lf%*[,; \t]%lf", &a, &b) == 2 && a > 0) pts.push_back({ a, b }); }
            if (pts.size() < 10) return false;
            std::sort(pts.begin(), pts.end()); tgt.assign(G, 0.0);
            for (int g = 0; g < G; ++g) {   // on the grid (log-frequency interpolation), smoothed to 1/12 octave
                double acc = 0; int c = 0;
                for (const auto& p : pts) if (std::fabs(std::log2(p.first / fq[(size_t)g])) < 1.0 / 24.0) { acc += p.second; ++c; }
                if (c) tgt[(size_t)g] = acc / c;
                else { auto it = std::lower_bound(pts.begin(), pts.end(), std::make_pair(fq[(size_t)g], -1e9)); if (it == pts.begin()) tgt[(size_t)g] = pts.front().second; else if (it == pts.end()) tgt[(size_t)g] = pts.back().second;
                    else { const auto& a = *(it - 1); const auto& b = *it; const double t = std::log(fq[(size_t)g] / a.first) / std::log(b.first / a.first); tgt[(size_t)g] = a.second + t * (b.second - a.second); } }
            }
            norm(tgt); return true; };
        // what the cabinet's microphone geometry adds at a place (1x12, a flat speaker, the default dynamic), in dB on the grid
        auto micGeometry = [&](double pos, double distCm) {
            // FIT_ENC=<0..7>: the cabinet the measurements were made in (default the 1x12); its own speaker slot is made flat, so what is
            // left is everything but the speaker: the box, the cones' spacing, the microphone, its place
            int ne = 0; const cabmic::Enclosure* E = cabmic::enclosureTable(ne);
            const int encI = std::clamp(std::getenv("FIT_ENC") ? std::atoi(std::getenv("FIT_ENC")) : 0, 0, ne - 1), slot = E[encI].speaker;
            cabmic::FittedVoicing keep = cabmic::fittedTable()[slot]; cabmic::FittedVoicing flat; flat.valid = true; flat.fs = 20; flat.resDb = 0; flat.resQ = 1; flat.lpHz = 20000; flat.n = 0;
            cabmic::fittedTable()[slot] = flat;
            cabmic::CabMic c; c.init(fsr); cabmic::CabMic::Params pp; pp.enclosure = encI; pp.speaker = 0; pp.micPos = (float)pos; pp.micDistCm = (float)distCm; pp.room = 0; pp.lowCut = 20; pp.highCut = 12000; c.design(pp);
            const int L = 8192; std::vector<float> buf((size_t)L * 2, 0.0f); buf[0] = buf[1] = 1.0f;
            for (int at = 0; at < L; at += 256) c.process(buf.data() + 2 * at, 256);
            cabmic::fittedTable()[slot] = keep;
            Model fl; fl.fs = 20; fl.resDb = 0; fl.lp = 12000;   // the flat speaker's own (high-pass, roll-off) part: taken back off
            std::vector<double> v(G);
            for (int g = 0; g < G; ++g) { double re = 0, im = 0; const double w = 2 * 3.14159265358979 * fq[(size_t)g] / fsr; for (int i = 0; i < L; ++i) { re += buf[2 * (size_t)i] * std::cos(w * i); im -= buf[2 * (size_t)i] * std::sin(w * i); }
                v[(size_t)g] = 10 * std::log10(re * re + im * im + 1e-30) - respDb(fl, fq[(size_t)g]); }
            norm(v); return v; };
        if (std::string(argv[2]) == "fitselftest") {
            Model truth; std::mt19937 rng(17); std::uniform_real_distribution<double> u(0, 1);
            truth.fs = 78; truth.resDb = 5; truth.resQ = 1.4; truth.lp = 5200;
            for (int k = 0; k < 15; ++k) truth.pk.push_back(FSpec{ cabmic::kPeak, 900.0 * std::pow(6.0, u(rng)), (u(rng) - 0.45) * 12.0, 1.5 + 5.0 * u(rng) });
            double e = 0; const Model m = fit(curve(truth), e);
            std::printf("fitted: resonance %.1f Hz (hump %+.1f dB, Q %.2f), roll-off %.0f Hz, %zu peaks/dips; error %.2f dB RMS\ntruth:  resonance %.1f Hz (hump %+.1f dB, Q %.2f), roll-off %.0f Hz, %zu peaks/dips\n",
                m.fs, m.resDb, m.resQ, m.lp, m.pk.size(), e, truth.fs, truth.resDb, truth.resQ, truth.lp, truth.pk.size());
            std::printf("%s (the fitted curve within %.2f dB RMS of the true one)\n", e < 0.6 ? "ok" : "FAIL", e); return e < 0.6 ? 0 : 1;
        }
        if (std::string(argv[2]) == "fitrange") {   // the range: curves this model did not make
            std::mt19937 rng(99); std::uniform_real_distribution<double> u(0, 1); std::vector<double> errs;
            for (int t = 0; t < 60; ++t) {
                const double fs0 = 55 + 70 * u(rng), lp0 = 3500 + 4500 * u(rng); const int ord = 2 + (int)(u(rng) * 5);   // a 2nd..6th-order top (the model's is 4th)
                const double q0 = 0.6 + 2.5 * u(rng);
                std::vector<double> bumps; for (int k = 0; k < 40; ++k) { bumps.push_back(std::log2(300.0) + u(rng) * std::log2(9000.0 / 300.0)); bumps.push_back((u(rng) - 0.5) * 10.0); bumps.push_back(0.03 + 0.25 * u(rng)); }
                std::vector<double> tgt(G);
                for (int g = 0; g < G; ++g) { const double f = fq[(size_t)g], lf = std::log2(f);
                    double db = 10 * std::log10(1.0 / (1.0 + std::pow(fs0 * 0.8 / f, 4))) + 6.0 * std::exp(-std::pow(std::log2(f / (fs0 * 1.15)), 2) * q0 * 4) + 10 * std::log10(1.0 / (1.0 + std::pow(f / lp0, 2 * ord)));
                    for (size_t k = 0; k < bumps.size(); k += 3) db += bumps[k + 1] * std::exp(-std::pow((lf - bumps[k]) / bumps[k + 2], 2));
                    tgt[(size_t)g] = db; }
                norm(tgt); double e = 0; fit(tgt, e); errs.push_back(e);
            }
            std::sort(errs.begin(), errs.end()); double mean = 0; for (double e : errs) mean += e; mean /= errs.size();
            std::printf("60 random speaker curves (not made by this model): fitted to %.2f dB RMS on average; median %.2f, 90%% under %.2f, worst %.2f dB\n", mean, errs[errs.size() / 2], errs[errs.size() * 9 / 10], errs.back());
            std::printf("%s (the range: under 1 dB for 90%% of them)\n", errs[errs.size() * 9 / 10] < 1.0 ? "ok" : "FAIL"); return errs[errs.size() * 9 / 10] < 1.0 ? 0 : 1;
        }
        if (argc < 5) { std::printf("usage: amp_bench <dir> fitspeaker <out.txt> <curve.csv>[@pos,distcm] ...\n"); return 1; }
        std::vector<double> sum(G, 0.0); int nCurves = 0; std::string from;
        for (int a = 4; a < argc; ++a) {
            std::string arg = argv[a], path = arg; double pos = -1, dist = 0; const size_t at = arg.rfind('@');
            if (at != std::string::npos) { path = arg.substr(0, at); std::sscanf(arg.c_str() + at + 1, "%lf,%lf", &pos, &dist); }
            std::vector<double> t; if (!readCurve(path, t)) { std::printf("cannot read %s (need at least 10 'Hz, dB' lines)\n", path.c_str()); return 1; }
            if (pos >= 0) { const auto gm = micGeometry(pos, std::max(1.0, dist)); for (int g = 0; g < G; ++g) t[(size_t)g] -= gm[(size_t)g]; }   // the place's own part taken off
            for (int g = 0; g < G; ++g) sum[(size_t)g] += t[(size_t)g]; ++nCurves; from += (from.empty() ? "" : ", ") + arg;
        }
        for (auto& x : sum) x /= nCurves; norm(sum);
        double e = 0; const Model m = fit(sum, e);
        std::printf("fitted from %d curve%s: resonance %.1f Hz (hump %+.1f dB, Q %.2f), roll-off %.0f Hz, %zu peaks/dips; error %.2f dB RMS over 50 Hz - 13 kHz\n", nCurves, nCurves > 1 ? "s (whole cabinet)" : "", m.fs, m.resDb, m.resQ, m.lp, m.pk.size(), e);
        FILE* o = std::fopen(argv[3], "w"); if (!o) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::fprintf(o, "# fitted by amp_bench fitspeaker from %s: error %.2f dB RMS (50 Hz - 13 kHz)\nfs %.2f\nres %.3f %.3f\nlp %.1f\n", from.c_str(), e, m.fs, m.resDb, m.resQ, m.lp);
        for (const FSpec& p : m.pk) std::fprintf(o, "peak %.1f %.3f %.3f\n", p.f, p.db, p.q);
        std::fclose(o); std::printf("written %s\n", argv[3]);
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "latency" && std::setvbuf(stdout, nullptr, _IONBF, 0) == 0) {   // the delay from the guitar to the speaker, by the pedals on (cross-correlation of a noise burst)
        const int sr = 48000; const int N = 128 * 188; std::vector<float> in(N, 0.0f); std::mt19937 rng(4); std::uniform_real_distribution<float> u(-1.f, 1.f);   // N: whole blocks
        for (int i = 0; i < 2048; ++i) in[(size_t)i] = 0.05f * u(rng);
        for (const char* set : { "amp only", "od+fuzz+dist+fold (high-rate pedals)", "tape+sinh+cheb", "all of them, HQ", "all of them, ECO", "amp off, cabinet only" }) {
            const std::string s(set); Params p = { { "amp_model", "clean" } };
            if (const char* only = std::getenv("LAT_ON")) { std::string o(only); size_t q = 0; while (q < o.size()) { size_t e = o.find(',', q); if (e == std::string::npos) e = o.size(); p[o.substr(q, e - q)] = "1"; q = e + 1; } }
            else if (s.find("od") != std::string::npos || s.find("all") != std::string::npos) { p["boost_type"] = "1"; p["fuzz_bypass"] = "1"; p["dist_bypass"] = "1"; p["fold_bypass"] = "1"; }
            if (s.find("tape") != std::string::npos || s.find("all") != std::string::npos) { p["tape_bypass"] = "1"; p["tape_mix"] = "0"; p["sinh_bypass"] = "1"; p["cheb_bypass"] = "1"; }
            if (s.find("ECO") != std::string::npos) p["quality"] = "eco";
            if (s.find("amp off") != std::string::npos) p["ampstage_bypass"] = "0";
            std::printf("%s ...\n", set); auto a = makeAmp(sr, p); std::vector<float> out(N), buf(256);
            for (int at = 0; at < N; at += 128) { a->serviceTick(); for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[(size_t)(at + i)]; a->process(buf.data(), 128); for (int i = 0; i < 128; ++i) out[(size_t)(at + i)] = buf[2 * i]; }
            const int lag = latencyOf(in, out, 4800);
            std::printf("%-40s %4d samples = %.2f ms\n", set, lag, lag * 1000.0 / sr);
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "placement") {   // every pedal before the amp and after it (high gain): how much of its effect is left in each place
        const int sr = 48000; const size_t N = (size_t)sr * 3;
        std::vector<float> in(N, 0.0f);
        { std::mt19937 rng(9); std::uniform_real_distribution<float> u(-1.f, 1.f);
          auto pl = [&](double t0, double hz, double dur, float amp) { const int M = (int)std::lround(sr / hz); std::vector<float> d((size_t)M); for (auto& x : d) x = u(rng);
              float prev = 0; const size_t s0 = (size_t)(t0 * sr); for (size_t i = 0; i < (size_t)(dur * sr) && s0 + i < N; ++i) { const size_t k = i % M; const float y = d[k]; d[k] = 0.4985f * (y + prev); prev = y; in[s0 + i] += amp * y; } };
          const double nn[4] = { 196, 247, 294, 330 }; for (int k = 0; k < 4; ++k) pl(0.05 + k * 0.35, nn[k], 0.5, 0.25f);
          const double ch[3] = { 110, 165, 220 }; for (int k = 0; k < 3; ++k) pl(1.6 + k * 0.01, ch[k], 1.2, 0.18f); }
        const auto& dc = AmpEffect::defaultChain();
        auto chainWith = [&](const std::string& key, bool before) { std::string o; for (int s : dc) { const std::string k = AmpEffect::slotKey(s); if (k == key) continue;
                if (k == "amp") { if (before) o += key + ",amp,"; else o += "amp," + key + ","; } else o += k + ","; } return o; };
        auto run = [&](Params p) { auto a = makeAmp(sr, p); std::vector<float> L(N), buf(256); a->serviceTick();
            for (size_t at = 0; at < N; at += 128) { a->serviceTick(); for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i]; a->process(buf.data(), 128); for (int i = 0; i < 128; ++i) L[at + i] = buf[2 * i]; }
            return L; };
        auto nullDb = [](const std::vector<float>& a, const std::vector<float>& b) { double d = 0, e = 0; for (size_t i = 0; i < a.size(); ++i) { d += (double)(a[i] - b[i]) * (a[i] - b[i]); e += (double)b[i] * b[i]; } return 10 * std::log10(d / std::max(1e-20, e) + 1e-20); };
        const char* model = std::getenv("PLACE_MODEL") ? std::getenv("PLACE_MODEL") : "hi_gain";
        std::printf("%-8s %12s %12s   (effect left: on vs off at that place, dB of difference; model %s)\n", "pedal", "before amp", "after amp", model);
        for (int s : dc) {
            const std::string key = AmpEffect::slotKey(s); if (key == "amp" || key == "tuner" || key == "loop" || key == "vol") continue;
            if (const char* only = std::getenv("PLACE_ONLY")) if (std::string(only).find("," + key + ",") == std::string::npos) continue;
            const std::string sw = key == "od" ? "boost_type" : key + "_bypass";
            double res[2];
            for (int pos = 0; pos < 2; ++pos) {
                Params base = { { "amp_model", model }, { "chain_order", chainWith(key, pos == 0) }, { "output_volume", "0.5" } };
                Params on = base; on[sw] = "1";
                res[pos] = nullDb(run(on), run(base));
            }
            std::printf("%-8s %12.1f %12.1f   %s\n", key.c_str(), res[0], res[1], res[0] > res[1] + 6 ? "stronger BEFORE" : res[1] > res[0] + 6 ? "stronger AFTER" : "");
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "chorustrace") {   // where does the chorus's jump in the amp come from?
        const int sr = 48000; const size_t N = (size_t)sr;
        for (const char* var : { "plain", "cab off", "amp stage off", "fx post-cab", "chorus mode bbd" }) {
            Params p = { { "amp_model", "clean" }, { "chorus_bypass", "1" } };
            if (std::string(var) == "cab off") p["cabinet_on"] = "0";
            if (std::string(var) == "amp stage off") p["ampstage_bypass"] = "0";
            if (std::string(var) == "fx post-cab") p["fx_order"] = "1";
            if (std::string(var) == "chorus mode bbd") p["chorus_mode"] = "1";
            auto a = makeAmp(sr, p); std::vector<float> L(N), buf(256);
            for (size_t at = 0; at < N; at += 128) { a->serviceTick(); for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = 0.25f * (float)std::sin(2 * 3.14159265 * 196.0 * (at + i) / sr); a->process(buf.data(), 128); for (int i = 0; i < 128; ++i) L[at + i] = buf[2 * i]; }
            size_t w = 0; double m = 0; for (size_t i = 4800; i < N; ++i) { const double d = std::fabs(L[i] - 2 * L[i - 1] + L[i - 2]); if (d > m) { m = d; w = i; } }
            std::printf("%-16s worst jump %.3f at %.4f s (sample %zu, block %zu + %zu)\n", var, m, (double)w / sr, w, w / 128, w % 128);
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "fsclick") {   // footswitching pedals that run at their own rate (their converters come in and out): no click
        const int sr = 48000; const size_t N = (size_t)sr * 3; int bad = 0;
        std::vector<float> in(N); for (size_t i = 0; i < N; ++i) in[i] = 0.25f * (float)std::sin(2 * 3.14159265 * 196.0 * i / sr);
        for (const char* fx : { "fuzz", "dist", "fold", "tape", "sinh", "cheb", "delay", "chorus" }) {
            const std::string key = std::string(fx) + "_bypass";
            auto run = [&](int mode) { Params p = { { "amp_model", "clean" } }; p[key] = mode == 1 ? "1" : "0"; auto a = makeAmp(sr, p); std::vector<float> L(N), buf(256); int st = mode == 1;
                for (size_t at = 0; at < N; at += 128) {
                    if (mode == 2 && at % (size_t)(sr / 2) < 128 && at > 0) { st ^= 1; a->applySettings({ { key, st ? "1" : "0" } }); }
                    a->serviceTick();
                    for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
                    a->process(buf.data(), 128); for (int i = 0; i < 128; ++i) L[at + i] = buf[2 * i]; }
                return L; };
            auto rough = [](const std::vector<float>& x) { double m = 0; for (size_t i = (size_t)4800; i < x.size(); ++i) m = std::max(m, (double)std::fabs(x[i] - 2 * x[i - 1] + x[i - 2])); return m; };
            const auto off = run(0), on = run(1), sw = run(2);
            const double r = rough(sw) / std::max(1e-9, std::max(rough(on), rough(off)));
            const bool click = r > 2.0 && rough(sw) > 0.02;   // a click: rougher than either steady sound AND a real step (a smooth 12 ms fade of a chorus or an echo is neither)
            if (click) ++bad;
            if (std::getenv("FS_TRACE")) { size_t at = 0; double m = 0; for (size_t i = 4800; i < sw.size(); ++i) { const double d = std::fabs(sw[i] - 2 * sw[i - 1] + sw[i - 2]); if (d > m) { m = d; at = i; } }
                std::printf("   worst at %.4f s:", (double)at / sr); for (size_t i = at - 4; i <= at + 4; ++i) std::printf(" %.3f", sw[i]); std::printf(" | on:"); for (size_t i = at - 4; i <= at + 4; ++i) std::printf(" %.3f", on[i]); std::printf(" ##\n"); }
            if (std::getenv("FS_TRACE")) { size_t at = 0; double m = 0; for (size_t i = 4800; i < on.size(); ++i) { const double d = std::fabs(on[i] - 2 * on[i - 1] + on[i - 2]); if (d > m) { m = d; at = i; } }
                std::printf("   steady on: worst at %.4f s (%.3f):", (double)at / sr, m); for (size_t i = at - 4; i <= at + 4; ++i) std::printf(" %.3f", on[i]); std::printf("\n"); }
            std::printf("%-7s footswitch on/off while playing: roughness x%.2f (step %.3f)  %s\n", fx, r, rough(sw), click ? "CLICK" : "ok");
        }
        std::printf("%s\n", bad ? "FAILED" : "all ok");
        return bad;
    }
    if (argc > 2 && std::string(argv[2]) == "rateswap") {   // HQ -> ECO -> HQ while playing through rate-hungry pedals: no click, the effect stays on
        const int sr = 48000; const size_t N = (size_t)sr * 5; int bad = 0;
        std::vector<float> in(N); for (size_t i = 0; i < N; ++i) in[i] = 0.25f * (float)std::sin(2 * 3.14159265 * 196.0 * i / sr) * (float)(0.6 + 0.4 * std::sin(2 * 3.14159265 * 1.3 * i / sr));
        for (const char* fx : { "fuzz", "dist", "tape", "fold", "od" }) {
            Params p = { { "amp_model", "clean" } }; p[fx == std::string("od") ? "boost_type" : std::string(fx) + "_bypass"] = fx == std::string("od") ? "1" : "1";
            auto run = [&](bool swap, bool eco = false) { auto a = makeAmp(sr, p); if (eco) a->applySettings({ { "quality", "eco" } }); std::vector<float> L(N), buf(256); a->serviceTick();
                for (size_t at = 0; at < N; at += 128) {
                    if (swap && at == (size_t)sr) a->applySettings({ { "quality", "eco" } });
                    if (swap && at == (size_t)sr * 2.5) a->applySettings({ { "quality", "hq" } });
                    a->serviceTick();
                    for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
                    a->process(buf.data(), 128); for (int i = 0; i < 128; ++i) L[at + i] = buf[2 * i]; }
                return L; };
            const auto st = run(false), sw = run(true), se = run(false, true);
            auto rough = [](const std::vector<float>& x) { double m = 0; for (size_t i = 2; i < x.size(); ++i) m = std::max(m, (double)std::fabs(x[i] - 2 * x[i - 1] + x[i - 2])); return m; };
            double e0 = 0, e1 = 0; for (size_t i = (size_t)(sr * 4.2); i < N; ++i) { e0 += (double)st[i] * st[i]; e1 += (double)sw[i] * sw[i]; }
            const double r = rough(sw) / std::max(1e-9, std::max(rough(st), rough(se))), back = 10 * std::log10(e1 / std::max(1e-20, e0));
            if (std::getenv("SWAP_TRACE")) { for (int k = 0; k < 30; ++k) { double a0 = 0, a1 = 0; for (size_t i = k * N / 30; i < (k + 1) * N / 30; ++i) { a0 += (double)st[i] * st[i]; a1 += (double)sw[i] * sw[i]; } std::printf(" %+.1f", 10 * std::log10(a1 / std::max(1e-20, a0))); } std::printf("\n"); }
            if (std::getenv("SWAP_TRACE")) { size_t at = 0; double m = 0; for (size_t i = 2; i < sw.size(); ++i) { const double d = std::fabs(sw[i] - 2 * sw[i - 1] + sw[i - 2]); if (d > m) { m = d; at = i; } }
                std::printf("   worst at %.4f s (%.4f), around:", (double)at / sr, m); for (size_t i = at - 3; i <= at + 3; ++i) std::printf(" %.4f/%.4f", sw[i], st[i]); std::printf("\n"); }
            const bool ok = r < 2.0 && std::fabs(back) < 1.0;
            if (!ok) ++bad;
            std::printf("%-5s HQ->ECO->HQ while playing: roughness x%.2f, level after it %+.2f dB  %s\n", fx, r, back, ok ? "ok" : "FAIL");
        }
        std::printf("%s\n", bad ? "FAILED" : "all ok");
        return bad;
    }
    if (argc > 2 && std::string(argv[2]) == "loopcheck") {   // switching the power amp and the preamp, and the pedals after the amp
        const int sr = 48000; const size_t N = (size_t)sr * 3;
        std::vector<float> in(N, 0.0f);
        { std::mt19937 rng(5); std::uniform_real_distribution<float> u(-1.f, 1.f);
          auto pl = [&](double t0, double hz, double dur, float amp) { const int M = (int)std::lround(sr / hz); std::vector<float> d((size_t)M); for (auto& x : d) x = u(rng);
              float prev = 0; const size_t s0 = (size_t)(t0 * sr); for (size_t i = 0; i < (size_t)(dur * sr) && s0 + i < N; ++i) { const size_t k = i % M; const float y = d[k]; d[k] = 0.4985f * (y + prev); prev = y; in[s0 + i] += amp * y; } };
          const double ch[4] = { 110, 164.8, 220, 277.2 }; for (int r = 0; r < 3; ++r) for (int k = 0; k < 4; ++k) pl(0.05 + r * 0.6 + k * 0.01, ch[k], 0.55, 0.2f); }   // three strums, then silence (the tails)
        auto run = [&](Params p, const char* togKey, std::vector<float>* out = nullptr) {
            auto a = makeAmp(sr, p); std::vector<float> L(N), buf(256); int st = 0;
            for (size_t at = 0; at < N; at += 128) {
                if (togKey && at % (size_t)(sr / 4) < 128 && at > 0) { st ^= 1; a->applySettings({ { togKey, st ? "0" : "1" } }); }
                for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
                a->process(buf.data(), 128); for (int i = 0; i < 128; ++i) L[at + i] = buf[2 * i]; }
            if (out) *out = L; return L; };
        auto rms = [](const std::vector<float>& x, size_t a, size_t b) { double s = 0; for (size_t i = a; i < b; ++i) s += (double)x[i] * x[i]; return 10 * std::log10(s / (b - a) + 1e-24); };
        auto rough = [](const std::vector<float>& x) { double m = 0; for (size_t i = 2; i < x.size(); ++i) m = std::max(m, (double)std::fabs(x[i] - 2 * x[i - 1] + x[i - 2])); return m; };
        for (const char* model : { "clean", "crunch", "hi_gain" }) for (const char* key : { "power_bypass", "preamp_bypass", "eq_bypass", "ampstage_bypass", "cabinet_on" }) {
            Params p = { { "amp_model", model }, { "output_vol", "1" } };
            Params pOff = p; pOff[key] = "0";
            const auto on = run(p, nullptr), off = run(pOff, nullptr), sw = run(p, key);
            const double lvl = rms(off, 0, sr * 2) - rms(on, 0, sr * 2), r = rough(sw) / std::max(rough(on), rough(off));
            std::printf("%-8s %-16s on %6.1f dBFS, off vs on %+6.1f dB   switching roughness x%.2f %s\n", model, key, rms(on, 0, sr * 2), lvl, r, std::fabs(lvl) > 6.0 || r > 2.5 ? "<-- CHECK" : "");
        }
        // the pedals after the amp: what level the amp hands them (peak), whether they are heard (their effect's energy after the music stops)
        for (const char* model : { "clean", "hi_gain" }) {
            Params base = { { "amp_model", model }, { "output_vol", "1" } };
            const auto dry = run(base, nullptr);
            for (const char* fx : { "delay", "reverb", "mod", "tape", "chorus", "shim" }) {
                Params p = base; p[std::string(fx) + "_bypass"] = "1";
                const auto y = run(p, nullptr);
                const double tailFx = rms(y, (size_t)(sr * 1.9), (size_t)(sr * 2.6)), tailDry = rms(dry, (size_t)(sr * 1.9), (size_t)(sr * 2.6));
                const double body = rms(y, 0, sr * 1.7) - rms(dry, 0, sr * 1.7);
                float pk = 0; for (float v : y) pk = std::max(pk, std::fabs(v));
                std::printf("%-8s %-7s after the amp: level %+5.1f dB, its tail %+6.1f dB over the dry tail, peak %.2f\n", model, fx, body, tailFx - tailDry, pk);
            }
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "weakprobe") {   // the controls the knob audit calls weak: each measured where it physically acts
        const int sr = 48000;
        auto runP = [&](const Params& p, const std::vector<float>& in) { auto a = makeAmp(sr, p); std::vector<float> L(in.size()), buf(256);
            for (size_t at = 0; at + 128 <= in.size(); at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i]; a->process(buf.data(), 128); for (int i = 0; i < 128; ++i) L[at + i] = buf[2 * i]; } return L; };
        auto rmsDb = [](const std::vector<float>& x, double t0, double t1) { const size_t a = (size_t)(t0 * 48000), b = std::min(x.size(), (size_t)(t1 * 48000)); double s = 0; for (size_t i = a; i < b; ++i) s += (double)x[i] * x[i]; return 10 * std::log10(s / std::max<size_t>(1, b - a) + 1e-24); };
        auto tone = [](const std::vector<float>& x, double f, double t0, double t1) { const size_t a = (size_t)(t0 * 48000), b = (size_t)(t1 * 48000); double c = 0, s = 0; for (size_t i = a; i < b; ++i) { const double w = 2 * 3.14159265358979 * f * i / 48000.0, h = 0.5 - 0.5 * std::cos(2 * 3.14159265358979 * (i - a) / (b - a)); c += x[i] * std::cos(w) * h; s += x[i] * std::sin(w) * h; } return 20 * std::log10(4 * std::sqrt(c * c + s * s) / (b - a) + 1e-12); };
        std::mt19937 rng(3); std::uniform_real_distribution<float> u(-1.f, 1.f);
        const size_t N = sr * 3;
        // A: two loud chugs, then only hiss (for the gate)
        std::vector<float> chug(N, 0.f); for (size_t i = 0; i < N; ++i) chug[i] = 3e-4f * u(rng);
        for (int k = 0; k < 2; ++k) for (size_t i = 0; i < (size_t)(0.25 * sr); ++i) { const double t = (double)i / sr; chug[(size_t)((0.1 + 0.5 * k) * sr) + i] += (float)(0.4 * std::exp(-t * 6) * (std::sin(2 * 3.14159265 * 41.2 * t) + 0.5 * std::sin(2 * 3.14159265 * 82.4 * t))); }
        // B: a held loud chord-like tone (for the supply: sag, ripple, rectifier)
        std::vector<float> held(N, 0.f); for (size_t i = 0; i < N; ++i) { const double t = (double)i / sr; held[i] = (float)(0.45 * (std::sin(2 * 3.14159265 * 110 * t) + 0.6 * std::sin(2 * 3.14159265 * 165 * t)) * (t < 2.5 ? 1.0 : 0.0)); }
        // C: a clean sine (for the phase inverter's even harmonics)
        std::vector<float> sine(N, 0.f); for (size_t i = 0; i < N; ++i) sine[i] = (float)(0.1 * std::sin(2 * 3.14159265 * 200.0 * i / sr));
        const Params cab0 = { { "cab_on", "0" }, { "cabinet_on", "0" }, { "output_vol", "1" } };
        auto with = [&](Params p, std::initializer_list<std::pair<const char*, const char*>> kv) { for (auto& e : cab0) p[e.first] = e.second; for (auto& e : kv) p[e.first] = e.second; return p; };
        { const auto g0 = runP(with({ { "amp_model", "hi_gain" } }, { { "noise_gate", "0" } }), chug), g3 = runP(with({ { "amp_model", "hi_gain" } }, { { "noise_gate", "0.3" } }), chug);
          std::printf("noise_gate  hiss after the chugs: off %.1f dBFS, 0.3 %.1f dBFS (gate closes by %.1f dB)\n", rmsDb(g0, 1.6, 2.9), rmsDb(g3, 1.6, 2.9), rmsDb(g0, 1.6, 2.9) - rmsDb(g3, 1.6, 2.9)); }
        { for (const char* h : { "0", "40", "200" }) { const auto y = runP(with({ { "amp_model", "hi_gain" } }, { { "noise_gate", "0.3" }, { "gate_hold", h } }), chug); double tc = 0; for (double t = 0.65; t < 2.9; t += 0.005) if (rmsDb(y, t, t + 0.01) < -53.0) { tc = t; break; }
              std::printf("gate_hold %-4s the gate shuts %.0f ms after the second chug starts\n", h, (tc - 0.6) * 1000); } }
        for (const char* m : { "crunch", "hi_gain" }) {
            for (const char* bt : { "2", "100" }) { const auto y = runP(with({ { "amp_model", m } }, { { "sag", "0.8" }, { "bplus_time", bt } }), held);
                std::printf("%-8s bplus_time %-4s level 0-20 ms %.1f, 20-100 ms %.1f, 1-2 s %.1f dBFS (sag %.1f dB)\n", m, bt, rmsDb(y, 0.0, 0.02), rmsDb(y, 0.02, 0.1), rmsDb(y, 1, 2), rmsDb(y, 0.0, 0.02) - rmsDb(y, 1, 2)); }
            for (const char* rc : { "0", "1" }) { const auto y = runP(with({ { "amp_model", m } }, { { "sag", "0.8" }, { "rectifier", rc } }), held);
                std::printf("%-8s rectifier %s  start %.1f, held %.1f dBFS (sag %.1f dB)\n", m, rc, rmsDb(y, 0.0, 0.02), rmsDb(y, 1, 2), rmsDb(y, 0.0, 0.02) - rmsDb(y, 1, 2)); }
            for (const char* rp : { "0", "1" }) { const auto y = runP(with({ { "amp_model", m } }, { { "sag", "0.8" }, { "ripple", rp } }), held);
                std::printf("%-8s ripple %s  sidebands 110+-100 Hz: %.1f / %.1f dB, 120 Hz hum %.1f dB (note %.1f)\n", m, rp, tone(y, 10, 1, 2), tone(y, 210, 1, 2), tone(y, 120, 1, 2), tone(y, 110, 1, 2)); }
            for (const char* pb : { "0", "1" }) { const auto y = runP(with({ { "amp_model", m } }, { { "pi_balance", pb }, { "master", "3" } }), sine);
                std::printf("%-8s pi_balance %s  2nd harmonic %.1f dB, 3rd %.1f dB under the note\n", m, pb, tone(y, 200, 1, 2) - tone(y, 400, 1, 2), tone(y, 200, 1, 2) - tone(y, 600, 1, 2)); }
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "knobaudit") {   // every amp, preamp and cabinet setting: does it change the sound, and does it move smoothly?
        const int sr = 48000; const size_t N = (size_t)sr * 4;
        std::vector<float> in(N, 0.0f);
        {   // the playing: palm-muted low chugs, an open chord ringing, single notes, then a decaying tail and a quiet hiss (for the gate)
            std::mt19937 rng(11); std::uniform_real_distribution<float> u(-1.f, 1.f);
            auto pl = [&](double t0, double hz, double dur, float amp, float loss) { const int M = (int)std::lround(sr / hz); std::vector<float> d((size_t)M); for (auto& x : d) x = u(rng);
                float prev = 0; const size_t s0 = (size_t)(t0 * sr); for (size_t i = 0; i < (size_t)(dur * sr) && s0 + i < N; ++i) { const size_t k = i % M; const float y = d[k]; d[k] = loss * (y + prev); prev = y; in[s0 + i] += amp * y; } };
            for (int k = 0; k < 8; ++k) { pl(0.05 + k * 0.15, 65.4, 0.12, 0.35f, 0.493f); pl(0.054 + k * 0.15, 98.0, 0.12, 0.25f, 0.493f); }
            const double ch[6] = { 82.4, 123.5, 164.8, 207.7, 246.9, 329.6 }; for (int k = 0; k < 6; ++k) pl(1.35 + k * 0.012, ch[k], 1.3, 0.18f, 0.4985f);
            const double nn[5] = { 330, 392, 440, 494, 587 }; for (int k = 0; k < 5; ++k) pl(2.7 + k * 0.18, nn[k], 0.4, 0.25f, 0.498f);
            for (size_t i = 0; i < N; ++i) in[i] += 3e-4f * u(rng);
        }
        auto render = [&](const Params& p, const char* sweepKey, float a0, float a1) {
            auto amp = makeAmp(sr, p); std::vector<float> L(N), buf(256);
            for (size_t at = 0; at < N; at += 128) {
                if (sweepKey) { const float t = (float)at / (float)N; char v[32]; sprintf_s(v, "%.6g", a0 + (a1 - a0) * t); amp->applySettings({ { sweepKey, v } }); }
                for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
                amp->process(buf.data(), 128); for (int i = 0; i < 128; ++i) L[at + i] = buf[2 * i]; }
            return L; };
        constexpr int NB = 24; double fc[NB]; for (int b = 0; b < NB; ++b) fc[b] = 63.0 * std::pow(2.0, b / 3.0);   // 1/3 octaves, 63 Hz .. 12.7 kHz
        auto bands = [&](const std::vector<float>& x) { std::array<double, NB> e{};
            for (int b = 0; b < NB; ++b) { const double w = 2 * 3.14159265 * fc[b] / sr, al = std::sin(w) / (2 * 4.3), a0 = 1 + al, b0 = al / a0, b2 = -al / a0, a1 = -2 * std::cos(w) / a0, a2 = (1 - al) / a0;
                double z1 = 0, z2 = 0, s = 0; for (float v : x) { const double y = b0 * v + z1; z1 = -a1 * y + z2; z2 = b2 * v - a2 * y; s += y * y; } e[(size_t)b] = 10 * std::log10(s / x.size() + 1e-24); }
            return e; };
        auto env = [&](const std::vector<float>& x) { std::vector<double> e; const int W = sr / 100; for (size_t i = 0; i + W <= x.size(); i += W) { double s = 0; for (int k = 0; k < W; ++k) s += (double)x[i + k] * x[i + k]; e.push_back(10 * std::log10(s / W + 1e-24)); } return e; };
        auto rough = [&](const std::vector<float>& x) { double m = 0; for (size_t i = 2; i < x.size(); ++i) m = std::max(m, (double)std::fabs(x[i] - 2 * x[i - 1] + x[i - 2])); return m; };
        // the settings to try, each with the context it needs to be heard
        AmpEffect probe; probe.init({ { "amp_model", "crunch" } }, sr);
        std::vector<AmpEffect::UIParam> ps; for (const auto& p : probe.uiParams()) { ps.push_back(p); if (std::string(p.name) == "power_bypass") break; }
        const std::set<std::string> skip = { "amp_bypass", "ampstage_bypass", "output_vol", "fx_order", "cab_on" };
        int weak = 0, dead = 0, bumpy = 0;
        std::printf("%-16s %10s %10s %8s %8s %7s  %s\n", "setting", "lo", "hi", "spec dB", "env dB", "null dB", "smooth");
        for (const auto& p : ps) {
            const std::string n = p.name; if (skip.count(n)) continue;
            if (const char* only = std::getenv("KNOB_ONLY")) if (std::string(only).find("," + n + ",") == std::string::npos) continue;
            Params base = { { "amp_model", std::getenv("KNOB_MODEL") ? std::getenv("KNOB_MODEL") : "crunch" }, { "drive", "6" }, { "cabinet_on", "1" }, { "output_volume", std::getenv("KNOB_VOL") ? std::getenv("KNOB_VOL") : "1" } };
            if (n.rfind("mic2", 0) == 0 || n == "mic_align" || n == "mic1_pan") base["mic2_mode"] = n == "mic1_pan" || n == "mic2_pan" ? "2" : "1";
            if (n == "bright_bypass") base["drive"] = "2";
            if (n.rfind("gate", 0) == 0) base["noise_gate"] = "0.3";
            if (n == "bplus_time" || n == "ripple" || n == "rectifier") base["sag"] = "0.8";   // they shape the supply's sag: heard with some
            if (n == "mic1_flip") { base["mic2_mode"] = "1"; base["mic2_dist"] = "8"; }      // a polarity is heard against another microphone
            if (n == "room") base["room"] = "0";
            if (n == "room_size") base["air"] = "0.6";
            if (n == "width") base["mic2_mode"] = "2";
            if (n == "ir_blend" || n == "ir_mix" || n == "cab_mode") continue;   // need IR files (cabcheck covers the slots)
            if (n == "mid" || n == "bass" || n == "treble" || n == "scoop") base["eq_bypass"] = "1";
            float lo = p.lo, hi = p.hi;
            if (n == "noise_gate") { lo = 0.0f; hi = 0.5f; }
            char sl[32], sh[32]; sprintf_s(sl, "%.6g", lo); sprintf_s(sh, "%.6g", hi);
            static const std::map<std::string, std::string> initKey = { { "neg_feedback", "negative_feedback" }, { "output_vol", "output_volume" }, { "cab_on", "cabinet_on" } };
            const std::string key = initKey.count(n) ? initKey.at(n) : n;
            Params pl = base, ph = base; pl[key] = sl; ph[key] = sh;
            const auto yl = render(pl, nullptr, 0, 0), yh = render(ph, nullptr, 0, 0);
            const auto bl = bands(yl), bh = bands(yh); double spec = 0; for (int b = 0; b < NB; ++b) spec = std::max(spec, std::fabs(bh[(size_t)b] - bl[(size_t)b]));
            const auto el = env(yl), eh = env(yh); double ed = 0; int cnt = 0; for (size_t i = 0; i < el.size(); ++i) if (std::max(el[i], eh[i]) > -70) { ed += std::fabs(eh[i] - el[i]); ++cnt; } ed /= std::max(1, cnt);
            // smooth: the knob swept from lo to hi while playing, against the roughness of the two static ends
            Params ps0 = base; ps0[key] = sl; const auto ys = render(ps0, n.c_str(), lo, hi);
            const double r = rough(ys) / std::max(1e-9, std::max(rough(yl), rough(yh)));
            // the null test: what is left when one is taken from the other (any audible change shows, even one no band or envelope sees)
            double dd = 0, d0 = 0; for (size_t i = 0; i < yl.size(); ++i) { const double e = (double)yh[i] - yl[i]; dd += e * e; d0 += (double)yl[i] * yl[i]; }
            const double nullDb = 10 * std::log10(dd / std::max(1e-24, d0) + 1e-24);
            const double impact = std::max({ spec, ed, nullDb > -18 ? 2.0 : nullDb > -28 ? 1.0 : 0.0 });
            const char* verdict = impact < 0.5 ? "DEAD" : impact < 1.5 ? "weak" : "ok";
            if (impact < 0.5) ++dead; else if (impact < 1.5) ++weak;
            if (r > 2.5) ++bumpy;
            std::printf("%-16s %10s %10s %8.1f %8.1f %7.1f  %s %.2f  %s\n", n.c_str(), sl, sh, spec, ed, nullDb, r > 2.5 ? "BUMPY" : "ok", r, verdict);
        }
        std::printf("dead %d, weak %d, bumpy %d\n", dead, weak, bumpy);
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "cabcheck") {   // the cabinet's new behaviour, measured: amp_bench.exe <dir> cabcheck
        const int sr = 48000; int bad = 0;
        auto levelAt = [&](Params p, double hz, float amp = 0.2f, int ch = 0) {   // the cabinet's gain at one frequency (sine in, its amplitude out)
            p["ampstage_bypass"] = "0"; p["cabinet_on"] = "1"; p["output_volume"] = "0.3";   // clear of the output limiter
            auto a = makeAmp(sr, p); const int N = sr / 2; std::vector<float> buf(256); double si = 0, co = 0; int cnt = 0;
            for (int at = 0; at < N; at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = amp * (float)std::sin(2 * 3.14159265 * hz * (at + i) / sr);
                a->process(buf.data(), 128);
                if (at > N / 2) for (int i = 0; i < 128; ++i) { const double ph = 2 * 3.14159265 * hz * (at + i) / sr; si += buf[2 * i + ch] * std::sin(ph); co += buf[2 * i + ch] * std::cos(ph); ++cnt; } }
            return 20 * std::log10(std::max(1e-9, 2 * std::sqrt(si * si + co * co) / cnt / amp)); };
        auto check = [&](const char* what, bool ok, const std::string& detail) { std::printf("  %s  %-40s %s\n", ok ? "ok  " : "FAIL", what, detail.c_str()); if (!ok) ++bad; };
        char b[256];
        {   // POSITION: off the centre the cone zones put notches in the 2-6 kHz region (Case, AES 2010: 4-14 dB)
            double c[5], e[5]; const double f[5] = { 2000, 2800, 3600, 4500, 5500 };
            for (int k = 0; k < 5; ++k) { c[k] = levelAt({ { "mic_pos", "0" } }, f[k]); e[k] = levelAt({ { "mic_pos", "0.6" } }, f[k]); }
            double mx = 0; for (int k = 0; k < 5; ++k) mx = std::max(mx, c[k] - e[k]);
            sprintf_s(b, "cap vs 0.6: 2k %+.1f 2.8k %+.1f 3.6k %+.1f 4.5k %+.1f 5.5k %+.1f dB", e[0] - c[0], e[1] - c[1], e[2] - c[2], e[3] - c[3], e[4] - c[4]);
            check("moving off the cap darkens / notches", mx > 3.0 && mx < 20.0, b);
        }
        {   // ANGLE: the microphone turned 45 degrees loses top
            const double a0 = levelAt({ { "mic_angle", "0" } }, 4000), a45 = levelAt({ { "mic_angle", "45" } }, 4000);
            sprintf_s(b, "4 kHz: 0 deg %+.1f, 45 deg %+.1f dB", a0, a45); check("angle darkens (by a few dB, as a 57 does)", a45 < a0 - 2.0 && a45 > a0 - 14.0, b);
        }
        {   // POLARITY on one microphone, two in blend at the same place: they cancel
            const Params two = { { "mic2_mode", "1" }, { "mic2_type", "0" }, { "mic2_dist", "5" }, { "mic2_angle", "0" }, { "mic2_level", "1" }, { "mic_dist", "5" } };
            Params flip = two; flip["mic2_flip"] = "1";
            const double s0 = levelAt(two, 1000), s1 = levelAt(flip, 1000);
            sprintf_s(b, "1 kHz: in phase %+.1f, one flipped %+.1f dB", s0, s1); check("polarity flip cancels a twin", s1 < s0 - 30.0, b);
        }
        {   // DISTANCE between the microphones: 5 cm and 39.3 cm (1 ms apart) in blend: a comb with its first notch at 500 Hz; AUTO lines them up (no notch)
            const Params comb = { { "mic2_mode", "1" }, { "mic2_type", "0" }, { "mic2_dist", "39.3" }, { "mic2_angle", "0" }, { "mic2_level", "1" }, { "mic_dist", "5" }, { "mic_angle", "0" } };
            Params al = comb; al["mic_align"] = "1";
            const double n0 = levelAt(comb, 500) - levelAt(comb, 1000), n1 = levelAt(al, 500) - levelAt(al, 1000);
            sprintf_s(b, "500 Hz vs 1 kHz: by distance %+.1f, auto-aligned %+.1f dB", n0, n1); check("arrival time makes the comb; AUTO removes it", n0 < n1 - 6.0, b);
        }
        {   // SPKR COMP: a loud signal comes out relatively quieter than a soft one
            const double soft = levelAt({ { "spk_comp", "1" } }, 1000, 0.05f), loud = levelAt({ { "spk_comp", "1" } }, 1000, 0.9f), none = levelAt({ { "spk_comp", "0" } }, 1000, 0.9f) - levelAt({ { "spk_comp", "0" } }, 1000, 0.05f);
            sprintf_s(b, "loud vs soft: comp %+.1f dB, none %+.1f dB", loud - soft, none); check("speaker compression", loud - soft < -1.0 && loud - soft > -8.0 && std::fabs(none) < 0.3, b);
        }
        {   // LOW SHIFT moves the resonance: up = less at 60 Hz
            const double lo = levelAt({ { "low_shift", "-1" } }, 60), hi = levelAt({ { "low_shift", "1" } }, 60);
            sprintf_s(b, "60 Hz: shift down %+.1f, up %+.1f dB", lo, hi); check("low shift", lo > hi + 2.0, b);
        }
        {   // the IR slot: a synthetic IR (a 1 ms-delayed impulse at -6 dB) through CAB MODE 1 gives -6 dB at any frequency
            const std::string path = std::string(argv[1]) + "/test_ir.wav";
            { FILE* f = std::fopen(path.c_str(), "wb"); const int n = 480; const uint32_t bytes = n * 4, rate = sr, br = sr * 4, sz = 36 + bytes, f16 = 16; const uint16_t fmt = 3, ch = 1, al = 4, bits = 32;
              std::fwrite("RIFF", 1, 4, f); std::fwrite(&sz, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&f16, 4, 1, f); std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f);
              std::fwrite(&rate, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(&al, 2, 1, f); std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
              for (int i = 0; i < n; ++i) { const float v = i == 48 ? 0.5f : 0.0f; std::fwrite(&v, 4, 1, f); } std::fclose(f); }
            const double g1 = levelAt({ { "cab_mode", "1" }, { "ir_a", path } }, 1000), g2 = levelAt({ { "cab_mode", "1" }, { "ir_a", path } }, 3000);
            const double m = levelAt({ { "cab_mode", "0" } }, 3000) - levelAt({ { "cab_mode", "0" } }, 1000);   // the model is not flat; a delayed impulse is
            sprintf_s(b, "IR A at 1 kHz %+.1f, 3 kHz %+.1f dB (flat; the convolver normalises IRs to unit energy); the model's 3k-1k %+.1f", g1, g2, m);
            check("IR slot loads and convolves", std::fabs(g1 - g2) < 0.3 && g1 > -12.0 && std::fabs(m) > 0.5, b);
        }
        {   // TIME-ALIGNED IR BLEND: two IRs that start 1 ms apart, blended half and half: without alignment a comb (a notch at 500 Hz); aligned, flat
            const std::string pa = std::string(argv[1]) + "/test_ir_a.wav", pb = std::string(argv[1]) + "/test_ir_b.wav";
            auto writeIr = [&](const std::string& path, int at) { FILE* f = std::fopen(path.c_str(), "wb"); const int n = 480; const uint32_t bytes = n * 4, rate = sr, br = sr * 4, sz = 36 + bytes, f16 = 16; const uint16_t fmt = 3, ch = 1, al = 4, bits = 32;
                std::fwrite("RIFF", 1, 4, f); std::fwrite(&sz, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&f16, 4, 1, f); std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f);
                std::fwrite(&rate, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(&al, 2, 1, f); std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
                for (int i = 0; i < n; ++i) { const float v = i == at ? 0.5f : 0.0f; std::fwrite(&v, 4, 1, f); } std::fclose(f); };
            writeIr(pa, 10); writeIr(pb, 58);   // 48 samples = 1 ms apart
            const Params p = { { "cab_mode", "1" }, { "ir_a", pa }, { "ir_b", pb }, { "ir_blend", "0.5" } };
            const double l500 = levelAt(p, 500), l1k = levelAt(p, 1000);
            sprintf_s(b, "two IRs 1 ms apart, blended: 500 Hz %+.1f, 1 kHz %+.1f dB (flat = aligned; a deep 500 Hz notch = not)", l500, l1k); check("IR blend is time-aligned", std::fabs(l500 - l1k) < 1.0, b);
        }
        {   // the three new speaker knobs: each changes the sound
            const double d0 = levelAt({ { "spk_drive", "0" } }, 70, 0.9f), d1 = levelAt({ { "spk_drive", "1" } }, 70, 0.9f);
            const double t0 = levelAt({ { "thump", "0" } }, 100), t1 = levelAt({ { "thump", "1" } }, 100);
            const double x0 = levelAt({ { "box_res", "0" } }, 476), x1 = levelAt({ { "box_res", "1" } }, 476);
            sprintf_s(b, "SPKR DRIVE 70 Hz loud %+.1f -> %+.1f; THUMP 100 Hz %+.1f -> %+.1f; BOX 476 Hz %+.1f -> %+.1f dB", d0, d1, t0, t1, x0, x1);
            check("SPKR DRIVE, THUMP, BOX are heard", d1 < d0 - 1.0 && t1 > t0 + 2.0 && x1 > x0 + 1.5, b);
        }
        {   // AIR: the tail is there after the sound stops, and it dies
            Params p = { { "air", "1" }, { "room_size", "1" }, { "ampstage_bypass", "0" }, { "cabinet_on", "1" } };
            auto a = makeAmp(sr, p); std::vector<float> buf(256); double late = 0, end = 0; bool fin = true;
            for (int at = 0; at < sr * 4; at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = at + i < sr / 4 ? 0.3f * (float)std::sin(0.13 * (at + i)) : 0.0f;
                a->process(buf.data(), 128); for (int i = 0; i < 256; ++i) { fin = fin && std::isfinite(buf[i]); if (at > sr / 4 + sr / 10 && at < sr / 2) late = std::max(late, (double)std::fabs(buf[i])); if (at > sr * 3) end = std::max(end, (double)std::fabs(buf[i])); } }
            sprintf_s(b, "100-250 ms after: %.4f, after 3 s: %.2e", late, end); check("room tail rings and dies", fin && late > 1e-3 && end < 1e-4, b);
        }
        std::printf("%s (%d failed)\n", bad ? "FAILED" : "all ok", bad);
        return bad ? 1 : 0;
    }
    if (argc > 2 && std::string(argv[2]) == "parsp") {   // the power amp's small-signal response (preamp off = a clean stage, tone stack flat, no cabinet)
        const int sr = 48000;
        for (const char* pm : { "0", "1" }) for (const char* res : { "0", "5", "10" }) for (const char* pres : { "5" }) {
            std::printf("power %-9s depth %2s pres %s:", pm[0] == '1' ? "physical" : "classic", res, pres);
            for (const double hz : { 40.0, 70.0, 100.0, 150.0, 300.0, 1000.0, 3000.0, 6000.0, 10000.0 }) {
                Params p = { { "amp_model", "clean" }, { "power_model", pm }, { "cabinet_on", "0" }, { "output_vol", "1" }, { "preamp_bypass", "0" }, { "eq_bypass", "0" }, { "resonance", res }, { "presence", pres }, { "master", "3" } };
                auto a = makeAmp(sr, p); const int N = sr / 2; std::vector<float> buf(256); double si = 0, co = 0; int cnt = 0;
                for (int at = 0; at < N; at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = 0.01f * (float)std::sin(2 * 3.14159265 * hz * (at + i) / sr);
                    a->process(buf.data(), 128);
                    if (at > N / 2) for (int i = 0; i < 128; ++i) { const double ph = 2 * 3.14159265 * hz * (at + i) / sr; si += buf[2 * i] * std::sin(ph); co += buf[2 * i] * std::cos(ph); ++cnt; } }
                std::printf(" %5.0f:%6.1f", hz, 20 * std::log10(2 * std::sqrt(si * si + co * co) / cnt / 0.01));
            }
            std::printf("\n");
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "voicecmp") {   // the classic and the physical power amp, same playing, per voicing: level and tone balance in octave bands
        const int sr = 48000; std::vector<float> in((size_t)sr * 4);
        { std::mt19937 rng(7); std::uniform_real_distribution<float> u(-1.f, 1.f);   // a strummed E5 power chord, then single notes (Karplus-Strong)
          auto pl = [&](double t0, double hz, double dur, float amp) { const int N = (int)std::lround(sr / hz); std::vector<float> d((size_t)N); for (auto& x : d) x = u(rng);
              float prev = 0; const size_t s0 = (size_t)(t0 * sr); for (size_t i = 0; i < (size_t)(dur * sr) && s0 + i < in.size(); ++i) { const size_t k = i % N; const float y = d[k]; d[k] = 0.4985f * (y + prev); prev = y; in[s0 + i] += amp * y; } };
          for (int r = 0; r < 4; ++r) { pl(0.1 + r * 0.5, 82.4, 0.45, 0.3f); pl(0.104 + r * 0.5, 123.5, 0.45, 0.25f); pl(0.108 + r * 0.5, 164.8, 0.45, 0.2f); }
          const double nn[6] = { 196, 220, 247, 262, 294, 330 }; for (int k = 0; k < 6; ++k) pl(2.2 + k * 0.28, nn[k], 0.5, 0.3f); }
        const double bands[7] = { 100, 250, 500, 1000, 2000, 4000, 8000 };
        const char* only = std::getenv("VOICE_ONLY"); const char* xk = std::getenv("VOICE_KEY"); const char* xv = std::getenv("VOICE_VAL");
        for (const char* model : { "clean", "crunch", "lead", "hi_gain" }) for (const char* pm : { "0", "1" }) {
            if (only && std::string(only) != model) continue;
            Params p = { { "amp_model", model }, { "power_model", pm }, { "cabinet_on", "0" }, { "output_vol", "1" } };
            if (xk && xv && pm[0] == '1') p[xk] = xv;
            auto a = makeAmp(sr, p); std::vector<float> L(in.size()), buf(256);
            for (size_t at = 0; at < in.size(); at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i]; a->process(buf.data(), 128); for (int i = 0; i < 128; ++i) L[at + i] = buf[2 * i]; }
            double tot = 0; for (float v : L) tot += (double)v * v; tot = 10 * std::log10(tot / L.size() + 1e-20);
            std::printf("%-8s %-9s rms %6.1f dB |", model, pm[0] == '1' ? "physical" : "classic", tot);
            for (double f0 : bands) {   // octave band power (a bandpass, Q 1.4)
                const double w = 2 * 3.14159265 * f0 / sr, al = std::sin(w) / 2.8, a0 = 1 + al, b0 = al / a0, b2 = -al / a0, a1 = -2 * std::cos(w) / a0, a2 = (1 - al) / a0;
                double z1 = 0, z2 = 0, e = 0; for (float x : L) { const double y = b0 * x + z1; z1 = -a1 * y + z2; z2 = b2 * x - a2 * y; e += y * y; }
                std::printf(" %5.0f:%6.1f", f0, 10 * std::log10(e / L.size() + 1e-20) - tot);
            }
            std::printf("\n");
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "powerbeta") {   // how much of the NFB the stability margin keeps
        for (double fs : { 48000.0, 96000.0, 192000.0 }) for (float nfb : { 0.25f, 0.5f, 0.75f, 1.0f }) for (float pr : { 0.f, 5.f, 10.f }) {
            power::Params p; p.fs = fs; p.nfb = nfb; p.presence = pr; p.depth = 5; power::PowerAmp pa; pa.design(p);
            std::printf("fs %6.0f nfb %.2f pres %2.0f: asked %.2f kept %.2f\n", fs, nfb, pr, 2.4f * nfb * (fs < 80000 ? 0.6f : 1.f), pa.loopBeta()); }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "powerstress") {   // the physical power amp at every rate and every extreme: finite, bounded, and silent after the music stops
        int bad = 0;
        for (const int sr : { 44100, 48000, 96000, 192000 }) for (const char* os : { "1", "2", "4", "8", "16" }) {
            for (int combo = 0; combo < 8; ++combo) {
                Params p = { { "amp_model", "hi_gain" }, { "cabinet_on", "1" }, { "oversample", os }, { "drive", combo & 1 ? "10" : "5" }, { "master", combo & 2 ? "10" : "5" },
                             { "negative_feedback", combo & 4 ? "1" : "0" }, { "presence", combo & 1 ? "10" : "0" }, { "resonance", combo & 2 ? "10" : "0" },
                             { "bias_x", "1" }, { "xfmr_drive", combo & 4 ? "1" : "0" }, { "ripple", "1" }, { "sag", combo & 1 ? "1" : "0" }, { "bplus_time", combo & 2 ? "100" : "2" },
                             { "rectifier", combo & 4 ? "1" : "0" }, { "pi_balance", "1" }, { "spk_imp", "2" }, { "bloom", "1" }, { "cf_comp", "1" }, { "power_bias", combo & 1 ? "0" : "1" },
                             { "pick", "1" }, { "clarity", "1" }, { "hum", "0" } };
                auto a = makeAmp(sr, p); std::vector<float> buf(256); float pk = 0, tail = 0; bool fin = true;
                const int N = sr * 2;
                for (int at = 0; at < N; at += 128) {
                    for (int i = 0; i < 128; ++i) { const int k = at + i; const float x = k < N / 2 ? 0.8f * (float)std::sin(2 * 3.14159265 * 41.2 * k / sr) * ((k / (sr / 8)) % 2 ? 1.0f : 0.2f) : 0.0f; buf[2 * i] = buf[2 * i + 1] = x; }
                    a->process(buf.data(), 128);
                    for (int i = 0; i < 256; ++i) { fin = fin && std::isfinite(buf[i]); pk = std::max(pk, std::fabs(buf[i])); if (at > N * 9 / 10) tail = std::max(tail, std::fabs(buf[i])); }
                }
                const bool ok = fin && pk < 4.0f && tail < 1e-3f;
                if (!ok) { ++bad; std::printf("BAD sr %d os %s combo %d: finite %d peak %.3f tail %.2e\n", sr, os, combo, (int)fin, pk, tail); }
            }
        }
        std::printf("%s (%d bad)\n", bad ? "FAILED" : "all ok", bad);
        return bad ? 1 : 0;
    }
    if (argc > 2 && std::string(argv[2]) == "chug") {   // can it chug? palm-muted low riffs through the high-gain amp: amp_bench.exe <outdir> chug
        const int sr = 48000; const std::string dir = argv[1];
        // a palm-muted string: Karplus-Strong with the palm's damping (a fast decay and a dark loop filter); open notes ring longer
        auto pluck = [&](std::vector<float>& v, double t0, double hz, double dur, float amp, bool palm) {
            const int N = std::max(2, (int)std::lround(sr / hz)); std::vector<float> d((size_t)N); std::mt19937 rng((unsigned)(hz * 100 + t0 * 7));
            std::uniform_real_distribution<float> u(-1.f, 1.f); for (auto& x : d) x = u(rng);
            float lp = 0; for (auto& x : d) { lp += 0.35f * (x - lp); x = palm ? lp * 1.6f : x; }   // the pick's attack, darker under the palm
            const float loss = palm ? 0.4925f : 0.4995f;
            const size_t s0 = (size_t)(t0 * sr), n = (size_t)(dur * sr); float prev = 0;
            for (size_t i = 0; i < n && s0 + i < v.size(); ++i) { const size_t k = i % (size_t)N; const float y = d[k]; d[k] = loss * (y + prev); prev = y; const float fade = i + 240 > n ? (float)(n - i) / 240.f : 1.f; v[s0 + i] += amp * y * fade; }
        };
        auto mhz = [](int m) { return 440.0 * std::pow(2.0, (m - 69) / 12.0); };
        auto power = [&](std::vector<float>& v, double t, int root, double dur, bool palm, float amp = 0.35f) {   // a power chord: root, 5th, octave
            pluck(v, t, mhz(root), dur, amp, palm); pluck(v, t + 0.004, mhz(root + 7), dur, amp * 0.8f, palm); pluck(v, t + 0.008, mhz(root + 12), dur, amp * 0.6f, palm); };
        // the riffs: drop C gallops and 16ths at 150 BPM, a 7-string low B chug with an open ring at the end
        const double q = 60.0 / 150.0, s16 = q / 4;
        std::vector<float> dropC((size_t)(sr * 7.0)), sevenB((size_t)(sr * 7.0));
        std::vector<double> hits;   // where each palm-muted hit lands (for the measures)
        { double t = 0.2; for (int bar = 0; bar < 3; ++bar) { for (int g = 0; g < 4; ++g) { const double at[3] = { 0, s16 * 2, s16 * 3 }; for (double a : at) { power(dropC, t + a, 36, s16 * 0.9, true); hits.push_back(t + a); } t += q; } }
          for (int k = 0; k < 16; ++k) { power(dropC, t, 36, s16 * 0.9, true); t += s16; }
          power(dropC, t, 39, q * 2, false); }
        { double t = 0.2; for (int k = 0; k < 40; ++k) { const int pat[8] = { 1, 1, 0, 1, 1, 1, 0, 1 }; if (pat[k % 8]) power(sevenB, t, 35, s16 * 0.9, true); t += s16; }
          power(sevenB, t, 35, q * 4, false); }
        // the measures
        auto bandRms = [&](const std::vector<float>& x, double lo, double hi) {   // 4th-order band (two RBJ band-passes), then 5 ms RMS
            auto bp = [&](double f0, double Q) { const double w = 2 * 3.14159265 * f0 / sr, al = std::sin(w) / (2 * Q), a0 = 1 + al; return std::array<double, 5>{ al / a0, 0, -al / a0, -2 * std::cos(w) / a0, (1 - al) / a0 }; };
            const double f0 = std::sqrt(lo * hi), Q = f0 / (hi - lo); const auto c = bp(f0, Q); std::vector<float> y(x.size()); double z1 = 0, z2 = 0, w1 = 0, w2 = 0;
            for (size_t i = 0; i < x.size(); ++i) { double v = c[0] * x[i] + z1; z1 = c[1] * x[i] - c[3] * v + z2; z2 = c[2] * x[i] - c[4] * v; double u = c[0] * v + w1; w1 = c[1] * v - c[3] * u + w2; w2 = c[2] * v - c[4] * u; y[i] = (float)u; }
            const int W = sr / 200; std::vector<float> e(x.size() / W); for (size_t b = 0; b < e.size(); ++b) { double a = 0; for (int i = 0; i < W; ++i) a += (double)y[b * W + i] * y[b * W + i]; e[b] = (float)std::sqrt(a / W); }
            return e; };
        auto db = [](double v) { return 20.0 * std::log10(std::max(v, 1e-9)); };
        auto run = [&](Params p, const std::vector<float>& in, const std::string& name, bool measure) {
            for (const auto& kv : Params{ { "amp_model", "hi_gain" }, { "cabinet_on", "1" }, { "output_vol", "1" } }) if (!p.count(kv.first)) p[kv.first] = kv.second;
            auto a = makeAmp(sr, p); std::vector<float> L(in.size()), R(in.size()), buf(256);
            const auto t0 = std::chrono::steady_clock::now();
            for (size_t at = 0; at < in.size(); at += 128) { const size_t n = std::min<size_t>(128, in.size() - at); for (size_t i = 0; i < n; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i]; a->process(buf.data(), n); for (size_t i = 0; i < n; ++i) { L[at + i] = buf[2 * i]; R[at + i] = buf[2 * i + 1]; } }
            const double cpu = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / (in.size() / (double)sr) * 100.0;
            float pk = 1e-9f; bool fin = true; for (size_t i = 0; i < L.size(); ++i) { pk = std::max(pk, std::fabs(L[i])); fin = fin && std::isfinite(L[i]) && std::isfinite(R[i]); }
            // write it
            FILE* f = std::fopen((dir + "/" + name).c_str(), "wb");
            if (f) { const uint32_t n = (uint32_t)L.size(), bytes = n * 4, rate = sr, br = sr * 4; const uint16_t fmt = 1, ch = 2, al = 4, bits = 16; const uint32_t sz = 36 + bytes, f16 = 16;
                std::fwrite("RIFF", 1, 4, f); std::fwrite(&sz, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&f16, 4, 1, f); std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f);
                std::fwrite(&rate, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(&al, 2, 1, f); std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
                const float g = 0.89f / pk; for (size_t i = 0; i < L.size(); ++i) { const int16_t x = (int16_t)(L[i] * g * 32767), y = (int16_t)(R[i] * g * 32767); std::fwrite(&x, 2, 1, f); std::fwrite(&y, 2, 1, f); } std::fclose(f); }
            if (!measure) { std::printf("%-30s peak %.2f cpu %.1f%% %s\n", name.c_str(), pk, cpu, fin ? "" : "NOT FINITE"); return; }
            // articulation: between the gallop's hits, how far the whole signal falls (dB) -- a chug must stop between hits
            const auto full = bandRms(L, 30, 8000), low = bandRms(L, 35, 110), body = bandRms(L, 110, 600);
            double dipSum = 0; int dipN = 0;
            for (size_t h = 0; h + 1 < hits.size(); ++h) { const double gap = hits[h + 1] - hits[h]; if (gap < s16 * 1.5) continue;   // the long gaps of the gallop (the 8th)
                const size_t b0 = (size_t)((hits[h] + 0.005) * 200), b1 = (size_t)((hits[h + 1] - 0.002) * 200); float pkE = 0, mnE = 1e9f;
                for (size_t b = b0; b < b1 && b < full.size(); ++b) { pkE = std::max(pkE, full[b]); mnE = std::min(mnE, full[b]); } dipSum += db(pkE) - db(mnE); ++dipN; }
            // low end: the lows' share, and how long the lows hang on after a hit (the "flub"): the time for 35-110 Hz to fall 20 dB
            double hang = 0; int hangN = 0; for (size_t h = 0; h + 1 < hits.size(); ++h) { if (hits[h + 1] - hits[h] < s16 * 1.5) continue;
                const size_t b0 = (size_t)(hits[h] * 200), b1 = (size_t)(hits[h + 1] * 200); float pkE = 0; size_t pb = b0; for (size_t b = b0; b < b1 && b < low.size(); ++b) if (low[b] > pkE) { pkE = low[b]; pb = b; }
                size_t b = pb; while (b < b1 && low[b] > pkE * 0.1f) ++b; hang += (b - pb) * 5.0; ++hangN; }
            double lowE = 0, bodyE = 0; for (size_t b = 0; b < low.size(); ++b) { lowE += low[b] * low[b]; bodyE += body[b] * body[b]; }
            std::printf("%-30s dip between hits %5.1f dB | lows hang %5.1f ms | lows vs body %+5.1f dB | peak %.2f cpu %.1f%% %s\n", name.c_str(), dipSum / std::max(1, dipN), hang / std::max(1, hangN), 10 * std::log10(lowE / std::max(bodyE, 1e-12)), pk, cpu, fin ? "" : "NOT FINITE");
        };
        run({ { "cabinet_on", "0" }, { "preamp_bypass", "1" }, { "power_bypass", "1" }, { "eq_bypass", "1" }, { "amp_bypass", "1" } }, dropC, "chug_00_di.wav", false);
        for (const char* tk : { "0", "3", "5.5", "8" }) run({ { "drive", "8" }, { "tight", tk }, { "noise_gate", "0.25" } }, dropC, std::string("chug_dropC_tight") + tk + ".wav", true);
        run({ { "drive", "10" }, { "tight", "5.5" }, { "noise_gate", "0.25" } }, dropC, "chug_dropC_gain10.wav", true);
        run({ { "drive", "8" }, { "tight", "5.5" }, { "noise_gate", "0" } }, dropC, "chug_dropC_nogate.wav", true);
        run({ { "drive", "8" }, { "tight", "5.5" }, { "noise_gate", "0.25" }, { "boost_type", "1" }, { "boost_drive", "0" }, { "boost_gain", "6" } }, dropC, "chug_dropC_tsboost.wav", true);
        hits.clear(); { double t = 0.2; for (int k = 0; k < 40; ++k) { const int pat[8] = { 1, 1, 0, 1, 1, 1, 0, 1 }; if (pat[k % 8]) hits.push_back(t); t += s16; } }
        for (const char* tk : { "0", "5.5", "8" }) run({ { "drive", "8" }, { "tight", tk }, { "noise_gate", "0.25" } }, sevenB, std::string("chug_7B_tight") + tk + ".wav", true);
        for (const char* kv : { "spk_load=0", "xfmr_drive=0", "sag=0", "bloom=0", "resonance=3", "spk_imp=0.5" }) { const std::string k(kv); Params q = { { "drive", "8" }, { "tight", "5.5" }, { "noise_gate", "0.25" } }; q[k.substr(0, k.find('='))] = k.substr(k.find('=') + 1); run(q, sevenB, "chug_7B_" + k.substr(0, k.find('=')) + ".wav", true); }
        for (const char* ms : { "2", "3.5" }) run({ { "drive", "8" }, { "tight", "5.5" }, { "noise_gate", "0.25" }, { "master", ms } }, sevenB, std::string("chug_7B_master") + ms + ".wav", true);
        for (const char* bx : { "0", "0.15", "0.3" }) run({ { "drive", "8" }, { "tight", "5.5" }, { "noise_gate", "0.25" }, { "bias_x", bx } }, sevenB, std::string("chug_7B_biasx") + bx + ".wav", true);
        for (int rep = 0; rep < 2; ++rep) {   // the classic power section against the physical one, same riff, same settings
            run({ { "drive", "8" }, { "tight", "5.5" }, { "noise_gate", "0.25" }, { "power_model", "0" } }, sevenB, "chug_7B_classic_power.wav", true);
            run({ { "drive", "8" }, { "tight", "5.5" }, { "noise_gate", "0.25" }, { "power_model", "1" } }, sevenB, "chug_7B_physical_power.wav", true); }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "sinhdop") {   // voice messages of the SINH(z) and DOPPLER pedals: amp_bench.exe <outdir> sinhdop
        const int sr = 48000; const std::string dir = argv[1];
        auto pluck = [&](std::vector<float>& v, double t0, double hz, double dur, float amp) {   // Karplus-Strong: a plucked string
            const int N = std::max(2, (int)std::lround(sr / hz)); std::vector<float> d((size_t)N); std::mt19937 rng((unsigned)(hz * 100 + t0 * 7));
            std::uniform_real_distribution<float> u(-1.f, 1.f); for (auto& x : d) x = u(rng);
            const size_t s0 = (size_t)(t0 * sr), n = (size_t)(dur * sr); float prev = 0;
            for (size_t i = 0; i < n && s0 + i < v.size(); ++i) {
                const size_t k = i % (size_t)N; const float y = d[k]; d[k] = 0.4985f * (y + prev); prev = y;
                const float fade = i + 400 > n ? (float)(n - i) / 400.f : 1.f;
                v[s0 + i] += amp * y * fade;
            }
        };
        auto mhz = [](int m) { return 440.0 * std::pow(2.0, (m - 69) / 12.0); };
        auto writeWav = [&](const std::string& name, const std::vector<float>& L, const std::vector<float>& R) {
            float pk = 1e-9f; for (size_t i = 0; i < L.size(); ++i) pk = std::max({ pk, std::fabs(L[i]), std::fabs(R[i]) });
            FILE* f = std::fopen((dir + "/" + name).c_str(), "wb"); if (!f) return;
            const uint32_t n = (uint32_t)L.size(), bytes = n * 4, rate = sr, br = sr * 4; const uint16_t fmt = 1, ch = 2, al = 4, bits = 16; const uint32_t sz = 36 + bytes, f16 = 16;
            std::fwrite("RIFF", 1, 4, f); std::fwrite(&sz, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&f16, 4, 1, f); std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f);
            std::fwrite(&rate, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(&al, 2, 1, f); std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
            for (size_t i = 0; i < L.size(); ++i) { const int16_t a = (int16_t)(L[i] / pk * 0.9f * 32767), b = (int16_t)(R[i] / pk * 0.9f * 32767); std::fwrite(&a, 2, 1, f); std::fwrite(&b, 2, 1, f); }
            std::fclose(f); std::printf("wrote %s (peak before normalising %.3f)\n", name.c_str(), pk);
        };
        // run with a hook between blocks (the footswitch), stereo out
        auto render = [&](const Params& p, const std::vector<float>& in, const std::vector<std::pair<double, float>>& press, const std::string& name) {
            auto a = makeAmp(sr, p); std::vector<float> L(in.size()), R(in.size()), buf(256); size_t k = 0;
            for (size_t at = 0; at < in.size(); at += 128) {
                const size_t n = std::min<size_t>(128, in.size() - at);
                while (k < press.size() && press[k].first * sr <= at) { for (const auto& q : a->uiParams()) if (std::string(q.name) == "dop_bypass") *q.ptr = press[k].second; ++k; }
                for (size_t i = 0; i < n; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
                a->process(buf.data(), n);
                for (size_t i = 0; i < n; ++i) { L[at + i] = buf[2 * i]; R[at + i] = buf[2 * i + 1]; }
            }
            writeWav(name, L, R);
        };
        const Params clean = { { "preamp_bypass", "0" }, { "power_bypass", "0" }, { "eq_bypass", "0" }, { "cab_on", "0" }, { "output_vol", "1" },
                               { "comp_bypass", "0" }, { "wah_bypass", "0" }, { "mod_bypass", "0" }, { "delay_bypass", "0" }, { "reverb_bypass", "1" }, { "reverb_mix", "0.15" },
                               { "noise_gate", "0" }, { "boost_type", "0" } };
        // SINH(z): a lead line, then a chord, at A = 0.5, 1.5, 3, 5 (then 3 untamed), and the plain-x mode at 3
        std::vector<float> lead((size_t)sr * 5);
        const int line[] = { 68, 71, 73, 75, 76, 75, 79, 80 };
        for (int i = 0; i < 8; ++i) pluck(lead, i * 0.45, mhz(line[i]), i == 7 ? 1.6 : 0.45, 0.25f);
        std::vector<float> chord((size_t)sr * 3);
        const int chm[] = { 44, 51, 56, 59, 63 }; for (int i = 0; i < 5; ++i) pluck(chord, i * 0.012, mhz(chm[i]), 2.8, 0.15f);
        for (const char* A : { "0.5", "1.5", "3", "5" }) {
            Params p = clean; p["sinh_bypass"] = "1"; p["sinh_drive"] = A;
            render(p, lead, {}, std::string("sinhz_lead_A") + A + ".wav"); render(p, chord, {}, std::string("sinhz_chord_A") + A + ".wav");
        }
        { Params p = clean; p["sinh_bypass"] = "1"; p["sinh_tame"] = "0"; render(p, chord, {}, "sinhz_chord_A3_untamed.wav"); }
        { Params p = clean; p["sinh_bypass"] = "1"; p["sinh_harm"] = "2"; render(p, lead, {}, "sinhz_lead_A3_harm2.wav"); }
        { Params p = clean; p["sinh_bypass"] = "1"; p["sinh_mode"] = "0"; render(p, chord, {}, "sinhx_chord_A3.wav"); }
        { render(clean, lead, {}, "clean_lead.wav"); render(clean, chord, {}, "clean_chord.wav"); }
        // DOPPLER: all four modes. A G#4 held (re-plucked every 1.4 s so the follow modes have something live),
        // PRESS at 0.5 s; the hold modes are released at 5 s.
        std::vector<float> held((size_t)sr * 12);
        for (int i = 0; i < 4; ++i) pluck(held, i * 1.4, mhz(68), 1.4, 0.3f);
        const char* names[4] = { "doppler_0_capture_flyby.wav", "doppler_1_follow_flyby.wav", "doppler_2_capture_hold.wav", "doppler_3_follow_hold.wav" };
        for (int m = 0; m < 4; ++m) {
            Params p = clean; p["dop_bypass"] = "0"; p["dop_mode"] = std::to_string(m);   // the footswitch is pressed at 0.5 s
            std::vector<float> once((size_t)sr * 12); pluck(once, 0.45, mhz(68), 2.5, 0.3f);   // capture: one pluck, so the ghost is heard alone
            std::vector<std::pair<double, float>> pr = { { 0.5, 1.f } };
            if (m >= 2) pr.push_back({ 5.0, 0.f }); else pr.push_back({ 11.5, 0.f });
            render(p, (m == 0 || m == 2) ? once : held, pr, names[m]);
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "pedalcpu") {   // the new pedals alone: CPU per real second and the delay they add
        const Params clean = { { "preamp_bypass", "0" }, { "power_bypass", "0" }, { "eq_bypass", "0" }, { "cab_on", "0" }, { "output_vol", "1" },
                               { "comp_bypass", "0" }, { "wah_bypass", "0" }, { "mod_bypass", "0" }, { "delay_bypass", "0" }, { "reverb_bypass", "0" },
                               { "noise_gate", "0" }, { "boost_type", "0" } };
        for (const int sr : { 48000, 96000 }) {
            std::vector<float> in((size_t)sr * 4);
            for (size_t i = 0; i < in.size(); ++i) { const double t = (double)i / sr; in[i] = (float)(0.3 * std::exp(-std::fmod(t, 0.7) * 3) * (std::sin(2 * M_PI * 207.65 * t) + 0.4 * std::sin(2 * M_PI * 311.1 * t))); }
            struct C { const char* name; Params p; };
            const std::vector<C> cs = { { "bare amp (pedals off)", {} }, { "sinh(z)", { { "sinh_bypass", "1" } } }, { "sinh(x)", { { "sinh_bypass", "1" }, { "sinh_mode", "0" } } },
                                        { "doppler (follow, running)", { { "dop_bypass", "1" }, { "dop_mode", "1" } } } };
            double base = 0;
            for (const C& c : cs) {
                Params p = clean; for (const auto& kv : c.p) p[kv.first] = kv.second;
                double best = 1e9; for (int rep = 0; rep < 5; ++rep) { double cpu = 0; auto a = makeAmp(sr, p); run(*a, in, 64, &cpu); best = std::min(best, cpu); }
                if (base == 0) base = best;
                // delay: a click in, where the biggest answer comes out (sinh only; the doppler's delay IS the effect)
                std::vector<float> imp((size_t)sr / 10, 0.0f); imp[100] = 0.5f;
                auto a = makeAmp(sr, p); const auto y = run(*a, imp, 64, nullptr);
                size_t at = 0; for (size_t i = 0; i < y.size(); ++i) if (std::fabs(y[i]) > std::fabs(y[at])) at = i;
                std::printf("%6d  %-26s cpu %6.3f %% of real time (%+.3f %% vs bare)   delay %3d samples (%.2f ms)\n", sr, c.name, 100.0 * best / 4.0, 100.0 * (best - base) / 4.0,
                            (int)at - 100, ((int)at - 100) * 1000.0 / sr);
            }
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "shot") {   // the amp screen, with the new pedals on, saved as a picture: amp_bench.exe <file.png> shot [key=value ...]
        Params sp = { { "sinh_bypass", "1" }, { "dop_bypass", "1" }, { "dop_mode", "2" } };
        for (int k = 3; k < argc; ++k) { const std::string kv = argv[k]; const size_t e = kv.find('='); if (e != std::string::npos) sp[kv.substr(0, e)] = kv.substr(e + 1); }
        auto a = makeAmp(48000, sp);
        std::atomic<bool> go{ true };
        std::thread audio([&] { std::vector<float> buf(512 * 2, 0.0f); while (go) { a->process(buf.data(), 512); std::this_thread::sleep_for(std::chrono::milliseconds(10)); } });
        std::filesystem::remove(argv[1]);
        SetEnvironmentVariableA("LEPP_FXUI_SHOT", argv[1]);
        a->createRaylibScreen();
        bool ok = false;
        for (int t = 0; t < 600 && !ok; ++t) { std::this_thread::sleep_for(std::chrono::milliseconds(100)); ok = std::filesystem::exists(argv[1]); }   // up to 60 s: scripted tests take a picture late
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        a->destroyRaylibScreen(); go = false; audio.join();
        std::printf("screenshot %s\n", ok ? "saved" : "MISSING");
        return ok ? 0 : 1;
    }
    if (argc > 2 && std::string(argv[2]) == "tunertest") {   // the tuner against strings of exactly known pitch: cents error over time
        const Params p0 = { { "tuner_bypass", "1" }, { "tuner_out", "0" } };
        const double notes[] = { 77.78, 82.41, 103.83, 110.0, 146.83, 196.0, 246.94, 329.63, 415.30, 659.26, 880.0, 1174.66 };
        double worstAll = 0; int wrongNote = 0, silent = 0, total = 0;
        for (const int sr : { 44100, 48000, 96000, 192000 }) for (const double B : { 0.0, 1.5e-4 }) for (const double f0n : notes) for (const double det : { -23.0, 0.0, 11.0 }) {
            const double f0 = f0n * std::pow(2.0, det / 1200.0);
            std::vector<float> in((size_t)(sr * 2.5));
            for (size_t i = 0; i < in.size(); ++i) {   // a plucked string: 12 partials, higher ones decay faster, slightly stretched (B)
                const double t = (double)i / sr; double s = 0;
                // real: a bridge pickup's comb (partial k weighted by |sin(pi k 0.12)|: the 2nd-4th louder than the 1st),
                // the fundamental cut further (small speaker / thin low end) when B > 0, 50 Hz hum, a little noise
                for (int k = 1; k <= 24; ++k) { const double fk = k * f0 * std::sqrt(1 + B * k * k); if (fk > sr * 0.45) break;
                    double ak = B > 0 ? std::fabs(std::sin(M_PI * k * 0.12)) / std::sqrt((double)k) * (k == 1 ? 0.35 : 1.0) : 1.0 / k;
                    s += ak * std::sin(2 * M_PI * fk * t + k) * std::exp(-t * (0.8 + 0.5 * k)); }
                if (B > 0) s += 0.005 * std::sin(2 * M_PI * 50 * t) + 0.004 * ((double)std::rand() / RAND_MAX - 0.5);   // hum about -54 dB, as a decent rig
                in[i] = (float)(0.4 * s * std::min(1.0, t * 300));
            }
            auto a = makeAmp(sr, p0); std::vector<float> buf(256 * 2); std::vector<double> errs;
            for (size_t at = 0; at < in.size(); at += 256) {
                const size_t n = std::min<size_t>(256, in.size() - at);
                for (size_t i = 0; i < n; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
                a->process(buf.data(), n);
                const double t = (double)at / sr; const float hz = a->tunerHz();
                if (t > 0.3 && t < 1.6) {   /* while the note is clearly sounding */ if (hz > 20) errs.push_back(1200.0 * std::log2(hz / f0)); else errs.push_back(1e9); }
            }
            double worst = 0, sum = 0; int bad = 0, nos = 0;
            for (const double e : errs) { if (e > 1e8) { ++nos; continue; } if (std::fabs(e) > 50) ++bad; worst = std::max(worst, std::fabs(e)); sum += e; }
            const double mean = errs.size() > (size_t)nos ? sum / (errs.size() - nos) : 0;
            ++total; if (bad) ++wrongNote; if (nos > (int)errs.size() / 4) ++silent;
            if (bad || std::fabs(mean) > 2 || worst > 5 || nos > (int)errs.size() / 4)
                std::printf("%6d B=%.4f %7.2f Hz (%+3.0fc): mean %+6.2f c, worst %7.1f c, wrong-note reads %d, no reading %d of %zu\n", sr, B, f0n, det, mean, worst, bad, nos, errs.size());
            worstAll = std::max(worstAll, std::fabs(mean));
        }
        std::printf("cases %d: wrong note in %d, mostly silent in %d, worst mean error %.2f cents\n", total, wrongNote, silent, worstAll);
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "ondemand") {   // pedals are made when on the board and switched on, freed 2 s after going off
        auto a = makeAmp(48000, {}); std::vector<float> b(256 * 2, 0.1f);
        auto run = [&](double sec) { const auto t0 = std::chrono::steady_clock::now(); while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < sec) { for (auto& v : b) v = 0.1f; a->process(b.data(), 256); a->serviceTick(); } };
        std::printf("fresh amp, every pedal off:        %d pedals made\n", a->pedalsMade());
        a->applySettings({ { "chorus_bypass", "1" }, { "tape_bypass", "1" } }); run(0.2);
        std::printf("chorus and tape switched on:       %d pedals made\n", a->pedalsMade());
        a->applySettings({ { "delay_time", "123" } }); run(0.1);
        std::printf("a knob of a pedal that is off:     %d pedals made (DELAY TIME kept: %s)\n", a->pedalsMade(), a->currentSettings()["delay_time"].c_str());
        a->applySettings({ { "delay_bypass", "1" } }); run(0.1);
        std::printf("delay switched on:                 %d pedals made\n", a->pedalsMade());
        a->applySettings({ { "chorus_bypass", "0" } }); run(1.0);
        std::printf("chorus off, after 1 s:             %d pedals made\n", a->pedalsMade());
        run(1.5);
        std::printf("chorus off, after 2.5 s:           %d pedals made\n", a->pedalsMade());
        a->applySettings({ { "chorus_bypass", "1" } }); run(0.1);
        std::printf("chorus on again:                   %d pedals made\n", a->pedalsMade());
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "hilbert") {   // the 90-degree pair at each rate: the phase error and the level match, 20 Hz .. 18 kHz
        for (const double sr : { 44100.0, 48000.0, 96000.0, 192000.0, 384000.0 }) {
            pedals::Hilbert h; h.init(sr); double worstDeg = 0, worstDb = 0;
            for (const double f : { 20.0, 30.0, 50.0, 100.0, 1000.0, 5000.0, 10000.0, 15000.0, 18000.0 }) {
                h.reset(); const int N = (int)(sr * 4.0); double rr = 0, ii = 0, ri = 0;
                for (int i = 0; i < N; ++i) { float re, im; h.process((float)std::sin(2 * 3.141592653589793 * f * i / sr), re, im); if (i > N * 3 / 4) { rr += (double)re * re; ii += (double)im * im; ri += (double)re * im; } }
                const double ph = std::acos(std::clamp(ri / std::sqrt(rr * ii), -1.0, 1.0)) * 180.0 / 3.141592653589793;
                worstDeg = std::max(worstDeg, std::fabs(ph - 90.0)); worstDb = std::max(worstDb, std::fabs(10.0 * std::log10(rr / ii)));
            }
            std::printf("%6.0f Hz: %2d + %2d sections, 20 Hz .. 18 kHz: worst %.4f degrees from 90, levels within %.4f dB\n", sr, h.n, h.nB, worstDeg, worstDb);
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "tapeecho2") {   // the TAPE at 48 kHz in the amp's way (8x through RateConv): the echo's envelope, 1 ms steps
        const int host = 48000, R = 8; pedals::Tape t; t.init(host * R); t.on = 1; t.time = 300; t.fb = 0; t.wow = 0; t.mix = 1; t.drive = 0; t.tone = 8000;
        ratec::RateConv cv(R, 1); const size_t B = (size_t)(0.005 * host), N = (size_t)(0.4 * host); std::vector<float> y(N), io(2 * 64), hi(2 * 64 * R);
        for (size_t o = 0; o + 64 <= N; o += 64) {
            for (int i = 0; i < 64; ++i) { const size_t k = o + i; io[2 * i] = io[2 * i + 1] = k >= 500 && k < 500 + B ? (float)(0.1 * std::sin(2 * 3.141592653589793 * 1000.0 * (k - 500) / host) * (0.5 - 0.5 * std::cos(2 * 3.141592653589793 * (k - 500) / (double)B))) : 0.0f; }
            float dry[128]; std::copy(io.begin(), io.end(), dry);
            cv.upBlock(io.data(), 64, hi.data()); t.process(hi.data(), 64 * R); cv.downBlock(hi.data(), 64, io.data());
            for (int i = 0; i < 64; ++i) y[o + i] = io[2 * i] - dry[2 * i];
        }
        for (int ms = 270; ms <= 320; ms += 2) { double e = 0; for (size_t k = (size_t)(500 + ms * 48); k < (size_t)(500 + (ms + 2) * 48) && k < N; ++k) e += y[k] * y[k]; std::printf("%3d ms %8.2e %s\n", ms, e, std::string((size_t)std::min(60.0, e * 2e6), '#').c_str()); }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "tapeecho") {   // where the TAPE's echo lands, piece by piece (debugging the 4 ms)
        for (int variant = 0; variant < 4; ++variant) {
            const int sr = 384000; pedals::Tape t; t.init(sr); t.on = 1; t.time = 300; t.fb = 0; t.wow = 0; t.mix = 1; t.drive = 0; t.tone = 8000;
            float blk[2 * 256]; t.process(blk, 0);   // design the FIR for TONE
            if (variant & 1) t.debias = false;
            if (variant & 2) { std::fill(t.firF.begin(), t.firF.end(), 0.0f); t.firF[(size_t)(t.kTaps / 2)] = 1.0f; }
            const size_t B = (size_t)(0.005 * sr), N = (size_t)(0.4 * sr); std::vector<float> y(N);
            for (size_t o = 0; o < N; o += 256) { for (int i = 0; i < 256; ++i) { const size_t k = o + i; const double v = k >= 500 && k < 500 + B ? 0.1 * std::sin(2 * 3.141592653589793 * 1000.0 * (k - 500) / sr) * (0.5 - 0.5 * std::cos(2 * 3.141592653589793 * (k - 500) / (double)B)) : 0.0; blk[2 * i] = blk[2 * i + 1] = (float)v; }
                t.process(blk, 256); for (int i = 0; i < 256 && o + i < N; ++i) y[o + i] = blk[2 * i] - (o + i >= 500 && o + i < 500 + B ? (float)(0.1 * std::sin(2 * 3.141592653589793 * 1000.0 * (o + i - 500) / sr) * (0.5 - 0.5 * std::cos(2 * 3.141592653589793 * (o + i - 500) / (double)B))) : 0.0f); }
            size_t at = 0; double pk = 0; for (size_t k = 0; k < N; ++k) if (std::fabs(y[k]) > pk) { pk = std::fabs(y[k]); at = k; }
            double e = 0, c = 0; for (size_t k = 0; k < N; ++k) { e += y[k] * y[k] * k; c += y[k] * y[k]; }
            std::printf("debias %s, FIR %s: echo peak at %.3f ms (want 300 + 2.5 for the burst's middle), energy centre %.3f ms, kTaps %d\n", (variant & 1) ? "off" : "on ", (variant & 2) ? "identity" : "head   ",
                        1000.0 * ((double)at - 500.0) / sr, 1000.0 * (e / std::max(1e-30, c) - 500.0) / sr, t.kTaps);
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "slotcpu") {   // each pedal alone inside the amp at 48 kHz: its CPU (share of one core) over the amp alone
        const int sr = 48000, n = sr * 4; std::vector<float> b(128 * 2);
        auto cost = [&](const Params& p) { double best = 1e9; for (int rep = 0; rep < 3; ++rep) { auto a = makeAmp(sr, p); const auto t0 = std::chrono::steady_clock::now();
            for (int o = 0; o < n; o += 128) { for (int i = 0; i < 128; ++i) b[(size_t)i * 2] = b[(size_t)i * 2 + 1] = 0.3f * (float)std::sin(0.02 * (o + i)) * (float)std::exp(-std::fmod((o + i) / (double)sr, 0.5) * 4.0); a->process(b.data(), 128); }
            best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); } return best / 4.0; };
        const char* q = std::getenv("BENCH_QUALITY");   // BENCH_QUALITY=eco: the same in ECO
        auto costQ = [&](Params p) { if (q) p["quality"] = q; return cost(p); };
        const double base = costQ({});
        std::printf("amp alone: %.2f %% of a core\n", base * 100);
        for (const char* k : { "od", "fuzz", "oct", "tape", "sinh", "fold", "cheb", "zpl", "dist", "ladder", "delay", "chorus", "reverb", "under", "bells", "sleigh", "crooner", "snow", "frost", "whammy", "harm" }) {
            Params p = { { std::string(k) == "od" ? "boost_type" : std::string(k) + "_bypass", "1" } };
            std::printf("%-8s %+6.2f %%\n", k, (costQ(p) - base) * 100);
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "lowrate") {   // a host at a LOW rate: every pedal (amp and cab on), health, its own inner rate, loudness against 48 kHz
        const int rates[] = { 8000, 11025, 16000, 22050, 48000 };
        struct Row { std::string name; double rms[5]; bool ok[5]; int own[5]; };
        std::vector<Row> rows;
        auto run = [&](int sr, const Params& p, double& rms, bool& ok, int& own, int slot) {
            auto a = makeAmp(sr, p); const int n = sr * 3; std::vector<float> b(256 * 2); double e = 0; long cnt = 0; ok = true;
            for (int o = 0; o < n; o += 256) {
                for (int i = 0; i < 256; ++i) { const double t = (o + i) / (double)sr; const double v = 0.25 * std::sin(2 * 3.14159265 * 110.0 * t) * std::exp(-std::fmod(t, 0.75) * 3.0) + 0.1 * std::sin(2 * 3.14159265 * 330.0 * t) * std::exp(-std::fmod(t, 0.75) * 4.0); b[(size_t)i * 2] = b[(size_t)i * 2 + 1] = (float)v; }
                a->process(b.data(), 256);
                for (float v : b) { if (!std::isfinite(v)) ok = false; if (o > sr) { e += (double)v * v; ++cnt; } }
            }
            rms = std::sqrt(e / std::max(1L, cnt)); own = slot >= 0 ? a->slotOwnRate(slot) : sr;
        };
        rows.push_back({ "amp + cab only", {}, {}, {} });
        for (int r = 0; r < 5; ++r) run(rates[r], {}, rows.back().rms[r], rows.back().ok[r], rows.back().own[r], AmpEffect::SAmp);
        for (int s = 0; s < AmpEffect::kSlots; ++s) {
            const std::string k = AmpEffect::slotKey(s); if (k == "amp") continue;
            Params p = { { k == "od" ? "boost_type" : k + "_bypass", "1" } }; if (k == "wah") p["wah_depth"] = "0.8";
            rows.push_back({ k, {}, {}, {} });
            for (int r = 0; r < 5; ++r) run(rates[r], p, rows.back().rms[r], rows.back().ok[r], rows.back().own[r], s);
        }
        std::printf("%-15s", "pedal");
        for (int r = 0; r < 4; ++r) std::printf("  %6d Hz: inner rate, vs 48k", rates[r]);
        std::printf("\n");
        int bad = 0;
        for (const Row& w : rows) {
            std::printf("%-15s", w.name.c_str());
            for (int r = 0; r < 4; ++r) {
                const double db = 20.0 * std::log10(std::max(1e-9, w.rms[r]) / std::max(1e-9, w.rms[4]));
                const bool good = w.ok[r] && w.rms[r] > 1e-5 && std::fabs(db) < 6.0; if (!good) ++bad;
                std::printf("  %s %7d %+6.1f dB     ", good ? "  " : "!!", w.own[r], db);
            }
            std::printf("\n");
        }
        std::printf("\n%d cells outside: not finite, silent, or more than 6 dB from the same pedal at 48 kHz\n", bad);
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "srdefaults") {   // the rate unit's defaults: each pedal's own (oversampled) rate
        for (const int sr : { 44100, 48000, 96000, 192000 }) {
            auto a = makeAmp(sr, { { "boost_type", "1" }, { "fuzz_type", "1" } });
            float b[256 * 2] = {}; a->process(b, 256);   // one block: the pedals have their knobs
            std::printf("%6d Hz:", sr);
            for (int s = 0; s < AmpEffect::kSlots; ++s) if (a->slotOwnRate(s) != sr) std::printf("  %s %d", AmpEffect::slotKey(s), a->slotOwnRate(s));
            std::printf("\n");
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "coredelay") {   // the DELAY pedal alone, a mono input: the echoes must stay mono
        pedals::Delay d; d.init(48000); d.on = 1; d.taps = 3;
        std::vector<float> b(256 * 2); double worst = 0; int at = -1;
        for (int blk = 0; blk < 400; ++blk) {
            for (int i = 0; i < 256; ++i) { const float v = (blk * 256 + i) < 4800 ? (float)std::sin(0.05 * (blk * 256 + i)) * 0.5f : 0.0f; b[(size_t)i * 2] = v; b[(size_t)i * 2 + 1] = v; }
            d.process(b.data(), 256);
            for (int i = 0; i < 256; ++i) { const double e = std::fabs(b[(size_t)i * 2] - b[(size_t)i * 2 + 1]); if (e > worst) { worst = e; at = blk * 256 + i; } }
        }
        { auto am = makeAmp(48000, { { "delay_bypass", "1" } }); auto cs = am->currentSettings(); std::printf("chain: %s\ndelay_taps %s delay_time %s delay_bypass %s\n", cs["chain_order"].c_str(), cs["delay_taps"].c_str(), cs["delay_time"].c_str(), cs["delay_bypass"].c_str()); }
        std::printf("delay alone: largest L-R difference %.3g at sample %d (pL %d pR %d, sizes %zu %zu)\n", worst, at, d.pL, d.pR, d.bL.size(), d.bR.size());
        return 0;
    }
    if (argc > 2 && (std::string(argv[2]) == "golden" || std::string(argv[2]) == "goldencheck")) {
        // Every pedal (and every type of the multi-type ones) through the whole amp: the output saved (golden), or compared
        // with what was saved (goldencheck). amp_bench.exe <file> golden | goldencheck
        const bool check = std::string(argv[2]) == "goldencheck";
        struct Case { std::string name; Params p; Params later; };
        std::vector<Case> cases;
        cases.push_back({ "amp alone", {}, {} });
        for (int s = 0; s < AmpEffect::kSlots; ++s) {
            const std::string k = AmpEffect::slotKey(s);
            if (k == "amp" || k == "under" || k == "bells" || k == "sleigh" || k == "crooner" || k == "snow" || k == "frost" || k == "engine" || k == "rpm") continue;   // newer than the recording
            if (k == "od") { for (int t = 1; t <= 4; ++t) cases.push_back({ "od type " + std::to_string(t), { { "boost_type", std::to_string(t) }, { "boost_asym", "0.3" } }, {} }); continue; }
            if (k == "fuzz") { for (int t = 0; t <= 2; ++t) cases.push_back({ "fuzz type " + std::to_string(t), { { "fuzz_bypass", "1" }, { "fuzz_type", std::to_string(t) }, { "fuzz_asym", "0.2" } }, {} }); continue; }
            if (k == "mod") { for (int t = 0; t <= 4; ++t) cases.push_back({ "mod type " + std::to_string(t), { { "mod_bypass", "1" }, { "mod_type", std::to_string(t) }, { "mod_voices", "3" }, { "mod_shape", "0.4" }, { "mod_spread", "0.5" } }, {} }); continue; }
            if (k == "reverb") { for (int t = 0; t <= 3; ++t) cases.push_back({ "reverb type " + std::to_string(t), { { "reverb_bypass", "1" }, { "reverb_type", std::to_string(t) } }, {} }); continue; }
            Params p = { { k + "_bypass", "1" } };
            if (k == "delay") p["delay_taps"] = "3";
            if (k == "comp") p["comp_auto"] = "1";
            if (k == "oct") { p["oct_up"] = "0.5"; p["oct_down2"] = "0.4"; }
            cases.push_back({ k, p, {} });
        }
        cases.push_back({ "wah pick", { { "wah_bypass", "1" }, { "wah_auto", "1" } }, {} });
        cases.push_back({ "knobs moved while playing", { { "delay_bypass", "1" }, { "mod_bypass", "1" }, { "mod_type", "1" }, { "fuzz_bypass", "1" }, { "tape_bypass", "1" } },
                          { { "delay_time", "220" }, { "mod_rate", "5" }, { "fuzz_tone", "8" }, { "tape_time", "300" }, { "fuzz_bass", "200" }, { "delay_tone", "2500" } } });
        cases.push_back({ "pedal switched on while playing", {}, { { "chorus_bypass", "1" }, { "comp_bypass", "1" }, { "delay_bypass", "1" } } });
        const int sr = 48000, frames = sr * 3 / 2, blk = 128;
        std::vector<float> in((size_t)frames * 2);
        { const double notes[] = { 82.41, 110.0, 146.83, 196.0 }; uint32_t r = 7;
          for (int i = 0; i < frames; ++i) { const double t = i / (double)sr; const int kk = (int)(t * 3.0) % 4; const double tn = std::fmod(t, 1.0 / 3.0);
              double v = 0; for (int h = 1; h <= 6; ++h) v += std::sin(2 * 3.141592653589793 * notes[kk] * h * t) / (h * h);
              v *= 0.3 * std::exp(-tn * 5.0); r = r * 1664525u + 1013904223u; v += ((r >> 9) / 8388608.0 - 1.0) * 0.001;
              in[(size_t)i * 2] = (float)v; in[(size_t)i * 2 + 1] = (float)(v * 0.98); } }
        std::FILE* f = std::fopen(argv[1], check ? "rb" : "wb"); if (!f) { std::printf("cannot open %s\n", argv[1]); return 1; }
        int bad = 0, same = 0;
        for (const auto& c : cases) {
            Params cp = c.p;   // GOLDEN_EXTRA=key=value: one more setting for every case (a debugging aid)
            if (const char* ex = std::getenv("GOLDEN_EXTRA")) { const std::string e = ex; const size_t eq = e.find('='); if (eq != std::string::npos) cp[e.substr(0, eq)] = e.substr(eq + 1); }
            auto a = makeAmp(sr, cp); std::vector<float> out = in;
            for (int o = 0; o + blk <= frames; o += blk) {
                if (o == frames / 2 && !c.later.empty()) a->applySettings(c.later);
                a->process(out.data() + (size_t)o * 2, blk);
            }
            if (!check) { std::fwrite(out.data(), sizeof(float), out.size(), f); continue; }
            std::vector<float> ref(out.size());
            if (std::fread(ref.data(), sizeof(float), ref.size(), f) != ref.size()) { std::printf("the golden file is shorter\n"); return 1; }
            double md = 0, pk = 0; for (size_t i = 0; i < out.size(); ++i) { md = std::max(md, (double)std::fabs(out[i] - ref[i])); pk = std::max(pk, (double)std::fabs(ref[i])); }
            const bool bits = std::memcmp(out.data(), ref.data(), out.size() * sizeof(float)) == 0;
            if (bits) ++same; else if (md > 1e-6) ++bad;
            size_t first = 0; while (first < out.size() && out[first] == ref[first]) ++first;
            std::printf("%-34s %s  max diff %.3g  (peak %.3f)", c.name.c_str(), bits ? "identical" : (md > 1e-6 ? "DIFFERENT" : "last bits"), md, pk);
            size_t at = 0;
            if (!bits) { for (size_t q = 0; q < out.size(); ++q) if (std::fabs(out[q] - ref[q]) > std::fabs(out[at] - ref[at])) at = q;
                         double er = 0, rr = 0, oo = 0; for (size_t q = (size_t)sr; q < out.size(); ++q) { er += (double)(out[q] - ref[q]) * (out[q] - ref[q]); rr += (double)ref[q] * ref[q]; oo += (double)out[q] * out[q]; }   // after the first half second
                         std::printf("  from %.4f s, largest at %.4f s   difference %5.1f dB under the sound, level %+.2f dB", (double)(first / 2) / sr, (double)(at / 2) / sr,
                                     10.0 * std::log10(std::max(1e-30, rr) / std::max(1e-30, er)), 10.0 * std::log10(std::max(1e-30, oo) / std::max(1e-30, rr))); }
            if (std::getenv("GOLDEN_SPECTRUM") && !bits && md > 1e-3) {   // what the ear hears: energy per third-octave band, old against new
                double worst = 0, wf = 0; const int N = 32768; const size_t st = (size_t)sr / 2;   // from 0.5 s (frames), left channel
                auto fft = [](std::vector<std::complex<double>>& a) {
                    const size_t n = a.size();
                    for (size_t i = 1, j = 0; i < n; ++i) { size_t bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap(a[i], a[j]); }
                    for (size_t len = 2; len <= n; len <<= 1) { const std::complex<double> wl = std::polar(1.0, -2 * 3.141592653589793 / (double)len);
                        for (size_t i = 0; i < n; i += len) { std::complex<double> w(1); for (size_t j = 0; j < len / 2; ++j) { const auto u = a[i + j], v = a[i + j + len / 2] * w; a[i + j] = u + v; a[i + j + len / 2] = u - v; w *= wl; } } }
                };
                std::vector<std::complex<double>> fo((size_t)N), fn((size_t)N);
                for (int q = 0; q < N; ++q) { const double w = 0.5 - 0.5 * std::cos(2 * 3.141592653589793 * q / N); fo[(size_t)q] = w * ref[2 * (st + (size_t)q)]; fn[(size_t)q] = w * out[2 * (st + (size_t)q)]; }
                fft(fo); fft(fn);
                double tot = 0; for (int kk = 1; kk < N / 2; ++kk) tot += std::norm(fo[(size_t)kk]);
                for (double fc = 50.0; fc < 16000.0; fc *= 1.2599) {
                    double eo = 0, en = 0;
                    for (int kk = (int)(fc / 1.122 * N / sr); kk <= (int)(fc * 1.122 * N / sr); ++kk) { eo += std::norm(fo[(size_t)kk]); en += std::norm(fn[(size_t)kk]); }
                    const double d = 10.0 * std::log10((en + 1e-12) / (eo + 1e-12)); if (eo > 1e-4 * tot && std::fabs(d) > std::fabs(worst)) { worst = d; wf = fc; }
                }
                std::printf("   spectrum: largest band difference %+.2f dB at %.0f Hz", worst, wf);
            }
            if (const char* dn = std::getenv("GOLDEN_DUMP")) if (c.name == dn && !bits) {   // a debugging aid: the samples around the largest difference
                const size_t q0 = (at & ~(size_t)1) > 24 ? (at & ~(size_t)1) - 24 : 0;
                for (size_t q = q0; q < std::min(out.size(), q0 + 48); q += 2) std::printf("\n   %8zu  new %+.6f %+.6f   golden %+.6f %+.6f", q / 2, out[q], out[q + 1], ref[q], ref[q + 1]); }
            std::printf("\n");
        }
        std::fclose(f);
        if (check) std::printf("\n%zu cases: %d identical bit for bit, %d differ in the last bits only, %d DIFFERENT\n", cases.size(), same, (int)cases.size() - same - bad, bad);
        else std::printf("%zu cases saved to %s\n", cases.size(), argv[1]);
        return bad ? 2 : 0;
    }
    if (argc > 2 && std::string(argv[2]) == "lattest") {   // the rate unit TEST: the chain's delay, against a known delay
        for (const int sr : { 48000, 96000 }) {
            struct Case { const char* name; Params p; };
            const std::vector<Case> cases = { { "amp only (8x / 4x oversampling)", {} }, { "amp + tape + fuzz", { { "tape_bypass", "1" }, { "fuzz_bypass", "1" } } },
                                              { "delay 300 ms, dry kept", { { "delay_bypass", "1" }, { "delay_time", "300" }, { "delay_mix", "0.8" } } } };
            for (const auto& c : cases) {
                auto a = makeAmp(sr, c.p); std::vector<float> buf(256 * 2, 0.0f);
                for (int i = 0; i < 40; ++i) a->process(buf.data(), 256);   // settle
                a->startLatencyTest(); int lag = 0; float ms = 0; bool done = false; double heard = 0;
                for (int i = 0; i < 2000 && !done; ++i) {
                    for (auto& v : buf) v = 0.3f;                                  // the player's sound: must be paused and muted
                    a->process(buf.data(), 256);
                    for (float v : buf) heard = std::max(heard, (double)std::fabs(v));
                    done = a->latencyResult(lag, ms);
                }
                std::printf("%6d Hz  %-34s latency %5d samples = %6.2f ms   output during the test %s\n", sr, c.name, lag, ms, heard == 0.0 ? "muted" : "NOT MUTED");
            }
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "srroute") {   // the rate unit's choices survive the settings (presets, FREEZE, export, autosave)
        auto a = makeAmp(48000, { { "sr_route", "fuzz:96000,tape:192000,nonsense:1,od:5" } });
        const std::string got = a->currentSettings()["sr_route"];
        std::printf("loaded 'fuzz:96000,tape:192000,nonsense:1,od:5' -> saved '%s' %s\n", got.c_str(), got == "fuzz:96000,tape:192000" ? "ok" : "WRONG");
        a->applySettings({ { "sr_route", "" } });
        const std::string reset = a->currentSettings()["sr_route"];
        std::printf("applied an empty route (reset) -> '%s' %s\n", reset.c_str(), reset.empty() ? "ok" : "WRONG");
        return (got == "fuzz:96000,tape:192000" && reset.empty()) ? 0 : 1;
    }
    if (argc > 2 && std::string(argv[2]) == "chainshuffle") {   // the WHOLE chain on, several orders, compared to the first
        const int sr = 48000;
        std::vector<float> in((size_t)(sr * 3.5));
        for (size_t i = 0; i < in.size(); ++i) {
            const double t = (double)i / sr - 0.5; double s = 0;
            if (t >= 0) { const double st[3] = { 0.0, 0.8, 1.6 }, f0[3] = { 110, 196, 82.4 };
                for (int n = 0; n < 3; ++n) { const double u = t - st[n]; if (u < 0) continue;
                    for (int k = 1; k <= 12; ++k) s += 0.3 / k * std::sin(2 * M_PI * k * f0[n] * u) * std::exp(-u * (1.5 + 0.4 * k)) * std::min(1.0, u * 400); } }
            in[i] = (float)(0.5 * s);
        }
        const Params on = { { "comp_bypass", "1" }, { "comp_ratio", "4" }, { "comp_thresh", "0.667" }, { "comp_mix", "1" },
                            { "boost_type", "1" }, { "boost_drive", "4" }, { "mod_bypass", "1" }, { "mod_type", "1" }, { "mod_mix", "0.4" },
                            { "vol_bypass", "1" }, { "vol_level", "0.7" }, { "acou_bypass", "1" }, { "acou_room", "0" },
                            { "delay_bypass", "1" }, { "delay_mix", "0.4" }, { "delay_fb", "0.4" }, { "reverb_bypass", "1" }, { "reverb_mix", "0.4" }, { "cab_on", "0" } };
        auto render = [&](const std::string& order) { Params p = on; p["chain_order"] = order; auto a = makeAmp(sr, p); return run(*a, in, 256, nullptr); };
        const std::string base = "comp,od,amp,mod,vol,acou,delay,reverb";
        const std::vector<std::pair<const char*, std::string>> orders = {
            { "the 4 order-free ones shuffled among themselves", "comp,od,amp,mod,reverb,delay,acou,vol" },
            { "...shuffled again", "comp,od,amp,mod,acou,reverb,vol,delay" },
            { "volume moved before the chorus (both linear)", "comp,od,amp,vol,mod,acou,delay,reverb" },
            { "delay moved before the chorus (chorus moves)", "comp,od,amp,delay,mod,vol,acou,reverb" },
            { "reverb moved before the amp (amp distorts)", "comp,od,reverb,amp,mod,vol,acou,delay" },
            { "comp after the OD (comp reacts to level)", "od,comp,amp,mod,vol,acou,delay,reverb" },
        };
        const auto ref = render(base);
        std::printf("reference order: %s\n", base.c_str());
        for (const auto& o : orders) {
            const auto y = render(o.second);
            double e = 0, d = 0; for (size_t i = 0; i < y.size(); ++i) { e += (double)ref[i] * ref[i]; d += (double)(ref[i] - y[i]) * (ref[i] - y[i]); }
            const double db = 10 * std::log10(std::max(d, 1e-30) / std::max(e, 1e-30));
            std::printf("  %-50s %-40s %7.1f dB  %s\n", o.first, o.second.c_str(), db, db < -90 ? "IDENTICAL" : db < -50 ? "inaudible" : "DIFFERENT");
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "commute") {   // does A->B sound exactly like B->A? (the real pedals, amp off)
        const int sr = 48000;
        std::vector<float> in((size_t)(sr * 3.5));
        std::srand(3);
        for (size_t i = 0; i < in.size(); ++i) {   // three plucked notes and a chord: guitar-like partials, decays
            const double t = (double)i / sr - 0.5; double s = 0;   // 0.5 s of silence first: switch fades and smoothers settle
            if (t < 0) { in[i] = 0; continue; }
            const double starts[4] = { 0.0, 0.7, 1.4, 2.0 }; const double f0s[4][3] = { { 110, 0, 0 }, { 196, 0, 0 }, { 329.6, 0, 0 }, { 82.4, 123.5, 164.8 } };
            for (int n = 0; n < 4; ++n) { const double u = t - starts[n]; if (u < 0) continue;
                for (int v = 0; v < 3; ++v) { const double f0 = f0s[n][v]; if (f0 <= 0) continue;
                    for (int k = 1; k <= 12; ++k) s += 0.3 / k * std::sin(2 * M_PI * k * f0 * u) * std::exp(-u * (1.5 + 0.4 * k)) * std::min(1.0, u * 400); } }
            in[i] = (float)(0.5 * s);
        }
        const std::vector<std::string> keys = { "comp","wah","od","fuzz","oct","amp","mod","delay","reverb","ngate","cboost","tuner","vol","whammy","harm","envf","vibe","rotary","ring","crush","tape","shim","acou","talk","sinh","dop" };
        auto render = [&](const std::string& A, const std::string& B, const Params& on) {
            std::string order = A + "," + B;
            for (const auto& k : keys) if (k != A && k != B) order += "," + k;
            Params p = { { "ampstage_bypass", "0" }, { "cab_on", "0" }, { "chain_order", order } };   // the amp STAGE off (amp_bypass is the whole effect)
            for (const auto& kv : on) p[kv.first] = kv.second;
            auto a = makeAmp(sr, p); return run(*a, in, 256, nullptr);
        };
        struct Case { const char* name; std::string A, B; Params on; };
        const Params parkedWah = { { "wah_bypass", "1" }, { "wah_auto", "0" }, { "wah_rate", "0" }, { "wah_depth", "0.8" } };
        const Params movingWah = { { "wah_bypass", "1" }, { "wah_auto", "0" }, { "wah_rate", "1.5" }, { "wah_depth", "0.8" } };
        auto join = [](Params a, const Params& b) { for (auto& kv : b) a[kv.first] = kv.second; return a; };
        const Params dly = { { "delay_bypass", "1" }, { "delay_mix", "0.5" }, { "delay_fb", "0.4" } }, rev = { { "reverb_bypass", "1" }, { "reverb_mix", "0.5" } };
        const Params aco = { { "acou_bypass", "1" } }, vol = { { "vol_bypass", "1" }, { "vol_level", "0.6" } }, cb = { { "cboost_bypass", "1" }, { "cboost_db", "9" } };
        const std::vector<Case> cases = {
            { "delay  <-> reverb", "delay", "reverb", join(dly, rev) },
            { "delay  <-> acoustic", "delay", "acou", join(dly, aco) },
            { "reverb <-> acoustic", "reverb", "acou", join(rev, aco) },
            { "reverb <-> acoustic, no body reflections", "reverb", "acou", join(rev, { { "acou_bypass", "1" }, { "acou_room", "0" } }) },
            { "volume <-> reverb", "vol", "reverb", join(vol, rev) },
            { "volume <-> acoustic", "vol", "acou", join(vol, aco) },
            { "boost  <-> delay", "cboost", "delay", join(cb, dly) },
            { "PARKED wah <-> reverb", "wah", "reverb", join(parkedWah, rev) },
            { "PARKED wah <-> delay", "wah", "delay", join(parkedWah, dly) },
            { "MOVING wah <-> reverb", "wah", "reverb", join(movingWah, rev) },
            { "octave <-> parked wah", "oct", "wah", join(parkedWah, { { "oct_bypass", "1" }, { "oct_down", "1" } }) },
            { "OD     <-> reverb", "od", "reverb", join(rev, { { "boost_type", "1" }, { "boost_drive", "8" } }) },
            { "chorus <-> reverb", "mod", "reverb", join(rev, { { "mod_bypass", "1" }, { "mod_type", "1" }, { "mod_mix", "0.5" } }) },
            { "chorus <-> acoustic", "mod", "acou", join(aco, { { "mod_bypass", "1" }, { "mod_type", "1" }, { "mod_mix", "0.5" } }) },
            { "tremolo<-> acoustic", "mod", "acou", join(aco, { { "mod_bypass", "1" }, { "mod_type", "0" }, { "mod_depth", "0.7" } }) },
            { "comp   <-> delay", "comp", "delay", join(dly, { { "comp_bypass", "1" }, { "comp_ratio", "6" }, { "comp_thresh", "0.566" }, { "comp_mix", "1" } }) },
            { "comp   <-> parked wah", "comp", "wah", join(parkedWah, { { "comp_bypass", "1" }, { "comp_ratio", "6" }, { "comp_thresh", "0.566" }, { "comp_mix", "1" } }) },
            { "boost  <-> OD", "cboost", "od", join(cb, { { "boost_type", "1" }, { "boost_drive", "5" } }) },
            { "tape   <-> reverb", "tape", "reverb", join(rev, { { "tape_bypass", "1" } }) },
            { "sinh   <-> reverb", "sinh", "reverb", join(rev, { { "sinh_bypass", "1" } }) },
        };
        for (const auto& c : cases) {
            const auto x = render(c.A, c.B, c.on), y = render(c.B, c.A, c.on);
            double e = 0, d = 0; for (size_t i = 0; i < x.size(); ++i) { e += (double)x[i] * x[i]; d += (double)(x[i] - y[i]) * (x[i] - y[i]); }
            const double db = 10 * std::log10(std::max(d, 1e-30) / std::max(e, 1e-30));
            std::printf("%-42s difference %7.1f dB   %s\n", c.name, db, db < -90 ? "IDENTICAL (float rounding)" : db < -50 ? "inaudible" : db < -30 ? "faint" : "DIFFERENT");
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "tunerfeel") {   // what a player sees: jitter on a held note, time to a reading, the tail
        double jitSum = 0, lockSum = 0, tailSum = 0, attackWorst = 0; int n = 0;
        const double notes[] = { 82.41, 110.0, 146.83, 196.0, 246.94, 329.63 };
        for (const int sr : { 48000, 96000 }) for (const double f0 : notes) for (int seed = 0; seed < 3; ++seed) {
            std::srand(seed + 1);
            std::vector<float> in((size_t)(sr * 4.0));
            const double B = 1.5e-4;
            for (size_t i = 0; i < in.size(); ++i) {   // a real pluck: sharp at the attack (+12 cents falling to 0 in 0.15 s), long decay, hum, noise
                const double t = (double)i / sr, sharp = 12.0 * std::exp(-t / 0.05), f = f0 * std::pow(2.0, sharp / 1200.0);
                double s = 0;
                for (int k = 1; k <= 20; ++k) { const double fk = k * f * std::sqrt(1 + B * k * k); if (fk > sr * 0.45) break;
                    s += std::fabs(std::sin(M_PI * k * 0.12)) / std::sqrt((double)k) * (k == 1 ? 0.35 : 1.0) * std::sin(2 * M_PI * fk * t + k) * std::exp(-t * (0.9 + 0.45 * k)); }
                s += 0.004 * std::sin(2 * M_PI * 50 * t) + 0.01 * ((double)std::rand() / RAND_MAX - 0.5);
                in[i] = (float)(0.4 * s * std::min(1.0, t * 300));
            }
            auto a = makeAmp(sr, { { "tuner_bypass", "1" }, { "tuner_out", "0" } }); std::vector<float> buf(512);
            std::vector<double> held; double lockAt = -1, tailHave = 0, tailN = 0;
            for (size_t at = 0; at < in.size(); at += 256) {
                const size_t m = std::min<size_t>(256, in.size() - at);
                for (size_t i = 0; i < m; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
                a->process(buf.data(), m);
                const double t = (double)at / sr; const float hz = a->tunerHz();
                const double c = hz > 20 ? 1200.0 * std::log2(hz / f0) : 1e9;
                if (lockAt < 0 && std::fabs(c) < 5) lockAt = t;
                if (t > 0.05 && t < 0.25 && c < 1e8) attackWorst = std::max(attackWorst, std::fabs(c));
                if (t > 0.6 && t < 2.0 && c < 1e8) held.push_back(c);
                if (t > 2.5 && t < 3.8) { tailN++; if (c < 1e8) tailHave++; }
            }
            double mu = 0; for (double v : held) mu += v; mu /= std::max<size_t>(1, held.size());
            double var = 0; for (double v : held) var += (v - mu) * (v - mu); var /= std::max<size_t>(1, held.size());
            jitSum += std::sqrt(var); lockSum += lockAt < 0 ? 4.0 : lockAt; tailSum += tailN ? tailHave / tailN : 0; ++n;
        }
        std::printf("held-note jitter %.2f cents (std)   first good reading after %.0f ms   worst reading in the attack %.1f cents   tail still shown %.0f %%\n",
                    jitSum / n, 1000 * lockSum / n, attackWorst, 100 * tailSum / n);
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "stress") {   // the new pedals and the tuner against hostile input, at every rate
        const Params clean = { { "preamp_bypass", "0" }, { "power_bypass", "0" }, { "eq_bypass", "0" }, { "cab_on", "0" }, { "output_vol", "1" },
                               { "comp_bypass", "0" }, { "wah_bypass", "0" }, { "mod_bypass", "0" }, { "delay_bypass", "0" }, { "reverb_bypass", "0" },
                               { "noise_gate", "0" }, { "boost_type", "0" } };
        struct Ped { const char* name; Params p; };
        const std::vector<Ped> peds = {
            { "sinh(z) A6 raw", { { "sinh_bypass", "1" }, { "sinh_drive", "6" }, { "sinh_tame", "0" } } },
            { "sinh(x) A6 raw", { { "sinh_bypass", "1" }, { "sinh_drive", "6" }, { "sinh_tame", "0" }, { "sinh_mode", "0" } } },
            { "sinh(z) default", { { "sinh_bypass", "1" } } },
            { "doppler capture", { { "dop_bypass", "1" }, { "dop_mode", "0" }, { "dop_speed", "60" }, { "dop_near", "0.5" }, { "dop_far", "200" } } },
            { "doppler follow", { { "dop_bypass", "1" }, { "dop_mode", "1" }, { "dop_speed", "60" }, { "dop_near", "0.5" } } },
            { "doppler hold", { { "dop_bypass", "1" }, { "dop_mode", "3" }, { "dop_len", "2000" } } },
            { "tuner (thru)", { { "tuner_bypass", "1" }, { "tuner_out", "0" } } } };
        const char* kinds[] = { "silence", "noise 0dBFS", "square 0dBFS", "DC +1", "sweep 0dBFS", "+12 dB over", "clicks", "tiny 1e-30" };
        int bad = 0;
        for (const int sr : { 44100, 48000, 88200, 96000, 176400, 192000, 384000 }) for (const auto& pd : peds) {
            double worst = 0; bool fin = true; double cpuMax = 0;
            for (int kd = 0; kd < 8; ++kd) {
                std::vector<float> in((size_t)sr * 3); std::mt19937 rng(7); std::uniform_real_distribution<float> u(-1.f, 1.f);
                for (size_t i = 0; i < in.size(); ++i) {
                    const double t = (double)i / sr; float v = 0;
                    switch (kd) {
                        case 1: v = u(rng); break;
                        case 2: v = std::fmod(t * 1000.0, 1.0) < 0.5 ? 1.f : -1.f; break;
                        case 3: v = 1.f; break;
                        case 4: v = (float)std::sin(2 * M_PI * 20.0 * (std::pow(1000.0, t / 3.0) - 1) * 3.0 / std::log(1000.0)); break;
                        case 5: v = 4.f * (float)std::sin(2 * M_PI * 220.0 * t); break;
                        case 6: v = (i % (size_t)(sr / 7) == 0) ? 1.f : 0.f; break;
                        case 7: v = 1e-30f * (float)std::sin(2 * M_PI * 110.0 * t); break;
                        default: break;
                    }
                    in[i] = v;
                }
                double cpu = 0; auto a = makeAmp(sr, [&] { Params p = clean; for (const auto& kv : pd.p) p[kv.first] = kv.second; return p; }());
                const auto y = run(*a, in, 256, &cpu); cpuMax = std::max(cpuMax, cpu / 3.0);
                for (const float v : y) { fin = fin && std::isfinite(v); worst = std::max(worst, (double)std::fabs(v)); }
            }
            const bool ok = fin && worst <= 1.0;
            bad += !ok;
            std::printf("%6d  %-16s  finite %s  peak %.3f  cpu %.2f %%  %s\n", sr, pd.name, fin ? "yes" : "NO ", worst, 100 * cpuMax, ok ? "ok" : "BAD");
        }
        std::printf(bad ? "%d FAILED\n" : "all ok (%d)\n", bad);
        return bad;
    }
    if (argc > 2 && std::string(argv[2]) == "knobs") {   // every new knob at both ends: still finite, never over full scale
        const std::vector<std::pair<const char*, const char*>> knobs = {
            { "comp_makeup", "comp_bypass" }, { "wah_auto", "wah_bypass" }, { "wah_high", "wah_bypass" }, { "fuzz_bass", "fuzz_bypass" }, { "fuzz_clip", "fuzz_bypass" },
            { "oct_track", "oct_bypass" }, { "oct_tone", "oct_bypass" }, { "delay_tone", "delay_bypass" }, { "reverb_tone", "reverb_bypass" },
            { "ngate_hyst", "ngate_bypass" }, { "ngate_attack", "ngate_bypass" }, { "tuner_a4", "tuner_bypass" }, { "whammy_window", "whammy_bypass" },
            { "harm_window", "harm_bypass" }, { "harm_pan", "harm_bypass" }, { "envf_decay", "envf_bypass" }, { "envf_low", "envf_bypass" },
            { "vibe_shape", "vibe_bypass" }, { "rotary_ramp", "rotary_bypass" }, { "rotary_horn", "rotary_bypass" }, { "tape_tone", "tape_bypass" },
            { "tape_drive", "tape_bypass" }, { "shim_tone", "shim_bypass" }, { "shim_shift", "shim_bypass" }, { "acou_scoop", "acou_bypass" },
            { "acou_room", "acou_bypass" }, { "talk_speed", "talk_bypass" },
            { "sinh_drive", "sinh_bypass" }, { "sinh_harm", "sinh_bypass" }, { "sinh_tame", "sinh_bypass" }, { "sinh_mode", "sinh_bypass" },
            { "dop_far", "dop_bypass" }, { "dop_speed", "dop_bypass" }, { "dop_near", "dop_bypass" }, { "dop_len", "dop_bypass" }, { "dop_mode", "dop_bypass" } };
        int bad = 0;
        for (const int sr : { 44100, 96000 }) for (const auto& k : knobs) for (const bool top : { false, true }) {
            std::vector<float> in((size_t)sr * 2);
            for (size_t i = 0; i < in.size(); ++i) { const double t = (double)i / sr, e = std::exp(-std::fmod(t, 0.5) * 4.0);
                in[i] = (float)(0.3 * e * (std::sin(2 * M_PI * 110 * t) + 0.5 * std::sin(2 * M_PI * 330 * t))); }
            auto a = makeAmp(sr, { { "preamp_bypass", "0" }, { "power_bypass", "0" }, { "eq_bypass", "0" }, { "cab_on", "0" }, { "output_vol", "1" }, { k.second, "1" }, { "wah_depth", "0.7" } });
            for (const auto& p : a->uiParams()) if (std::string(p.name) == k.first) { const float v = top ? p.hi : p.lo; if (p.iptr) *p.iptr = (int)v; else *p.ptr = v; }
            a->m_uiDirty.store(true);
            const auto y = run(*a, in, 128, nullptr);
            double pk = 0, r = 0; bool fin = true;
            for (const float v : y) { fin = fin && std::isfinite(v); pk = std::max(pk, (double)std::fabs(v)); r += (double)v * v; }
            const bool ok = fin && pk <= 1.0;
            bad += !ok;
            if (!ok || sr == 44100) std::printf("%6d %-14s %s  peak %.3f  rms %.4f  %s\n", sr, k.first, top ? "max" : "min", pk, std::sqrt(r / y.size()), ok ? "ok" : "BAD");
        }
        return bad;
    }
    if (argc > 2 && std::string(argv[2]) == "pedals") {   // every pedal: level, peak, DC, tone, footswitch click, at several rates
        FILE* o = std::fopen(argv[1], "w"); if (!o) o = stdout;
        const Params ampOff = { { "preamp_bypass", "0" }, { "power_bypass", "0" }, { "eq_bypass", "0" }, { "cab_on", "0" }, { "output_vol", "1" },
                                { "comp_bypass", "0" }, { "wah_bypass", "0" }, { "mod_bypass", "0" }, { "delay_bypass", "0" }, { "reverb_bypass", "0" },
                                { "noise_gate", "0" }, { "boost_type", "0" } };
        struct Ped { const char* name; const char* sw; std::vector<std::pair<std::string, std::string>> extra; };
        const std::vector<Ped> peds = {
            { "comp", "comp_bypass", {} }, { "wah", "wah_bypass", { { "wah_depth", "0.7" } } }, { "overdrive", "boost_type", {} }, { "fuzz", "fuzz_bypass", {} },
            { "octave", "oct_bypass", {} }, { "tremolo", "mod_bypass", { { "mod_type", "0" } } }, { "chorus", "mod_bypass", { { "mod_type", "1" } } },
            { "flanger", "mod_bypass", { { "mod_type", "2" } } }, { "phaser", "mod_bypass", { { "mod_type", "3" } } }, { "vibrato", "mod_bypass", { { "mod_type", "4" } } },
            { "delay", "delay_bypass", {} }, { "reverb", "reverb_bypass", {} }, { "gate", "ngate_bypass", {} }, { "clean boost", "cboost_bypass", {} },
            { "tuner (thru)", "tuner_bypass", { { "tuner_out", "0" } } }, { "volume", "vol_bypass", {} }, { "whammy", "whammy_bypass", {} },
            { "harmony", "harm_bypass", {} }, { "env filter", "envf_bypass", {} }, { "vibe", "vibe_bypass", {} }, { "rotary", "rotary_bypass", {} },
            { "ring mod", "ring_bypass", {} }, { "crusher", "crush_bypass", {} }, { "tape echo", "tape_bypass", {} }, { "shimmer", "shim_bypass", {} },
            { "acoustic", "acou_bypass", {} }, { "talk box", "talk_bypass", {} },
            { "sinh(z)", "sinh_bypass", {} }, { "sinh(x)", "sinh_bypass", { { "sinh_mode", "0" } } },
            { "doppler", "dop_bypass", { { "dop_mode", "1" } } } };
        auto setParam = [](AmpEffect& a, const std::string& n, float v) {
            for (const auto& p : a.uiParams()) if (n == p.name) { if (p.iptr) *p.iptr = (int)v; else if (p.ptr) *p.ptr = v; }
        };
        std::fprintf(o, "%-13s %7s %9s %8s %8s %9s %10s %8s\n", "pedal", "rate", "level dB", "peak", "DC", "centroid", "click x", "health");
        for (const Ped& pd : peds) for (const int sr : { 44100, 48000, 96000, 192000 }) {
            // a strummed chord: decaying notes with harmonics, struck every 0.75 s
            std::vector<float> in((size_t)sr * 3);
            const double hz[4] = { 82.41, 123.47, 164.81, 207.65 };
            for (size_t i = 0; i < in.size(); ++i) {
                const double t = (double)i / sr, tt = std::fmod(t, 0.75), env = std::exp(-tt * 3.0) * std::min(1.0, tt * 400.0);
                double s = 0; for (const double f : hz) for (int h = 1; h <= 6; ++h) s += std::sin(2 * M_PI * f * h * t) / (h * h);
                in[i] = (float)(0.09 * env * s);
            }
            Params on = ampOff; on[pd.sw] = "1"; for (const auto& e : pd.extra) on[e.first] = e.second;
            Params off = on; off[pd.sw] = "0";
            auto A = makeAmp(sr, off), B = makeAmp(sr, on);
            const auto dry = run(*A, in, 128, nullptr), wet = run(*B, in, 128, nullptr);
            double rd = 0, rw = 0, pk = 0, dc = 0; bool fin = true;
            for (size_t i = 0; i < wet.size(); ++i) { rd += (double)dry[i] * dry[i]; rw += (double)wet[i] * wet[i]; pk = std::max(pk, (double)std::fabs(wet[i])); dc += wet[i]; fin = fin && std::isfinite(wet[i]); }
            const double level = 10 * std::log10(std::max(rw, 1e-30) / std::max(rd, 1e-30));
            dc /= (double)wet.size();
            // centroid of the wet sound, from a 16384-point DFT of the middle
            size_t M = 16384; while ((double)M * 2 <= 0.37 * sr * 1.45) M *= 2;   // ~0.37 s at any rate
            const size_t from = (size_t)sr;
            std::vector<std::complex<double>> X(M);
            for (size_t i = 0; i < M; ++i) X[i] = wet[from + i] * (0.5 - 0.5 * std::cos(2 * M_PI * i / M));
            for (size_t i = 1, j = 0; i < M; ++i) { size_t bit = M >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap(X[i], X[j]); }
            for (size_t len = 2; len <= M; len <<= 1) { const std::complex<double> wl(std::cos(-2 * M_PI / len), std::sin(-2 * M_PI / len));
                for (size_t a0 = 0; a0 < M; a0 += len) { std::complex<double> w(1, 0); for (size_t k = 0; k < len / 2; ++k) { const auto u = X[a0 + k], v2 = X[a0 + k + len / 2] * w; X[a0 + k] = u + v2; X[a0 + k + len / 2] = u - v2; w *= wl; } } }
            double num = 0, den = 0;
            for (size_t b = 1; b < M / 2; ++b) { const double f = (double)b * sr / M; if (f > 20000) break; const double m = std::abs(X[b]); num += f * m; den += m; }
            // footswitch: on at 1.0 s, off at 2.0 s, in the middle of notes; the biggest sample-to-sample jump there
            // against the biggest anywhere in the steady parts
            auto C = makeAmp(sr, off);
            std::vector<float> out(in.size()), buf(256);
            const size_t on1 = (size_t)(sr * 1.1), off1 = (size_t)(sr * 2.1);
            for (size_t at = 0; at < in.size(); at += 128) {
                if (at == (on1 / 128) * 128) setParam(*C, pd.sw, 1.0f);
                if (at == (off1 / 128) * 128) setParam(*C, pd.sw, 0.0f);
                const size_t n = std::min<size_t>(128, in.size() - at);
                for (size_t i = 0; i < n; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
                C->process(buf.data(), n);
                for (size_t i = 0; i < n; ++i) out[at + i] = buf[2 * i];
            }
            auto jump = [&](const std::vector<float>& y, size_t a, size_t b) { double m = 0; for (size_t i = a + 1; i < b && i < y.size(); ++i) m = std::max(m, (double)std::fabs(y[i] - y[i - 1])); return m; };
            const size_t w = (size_t)(sr * 0.03);
            const double sw = std::max(jump(out, (on1 / 128) * 128 - w, (on1 / 128) * 128 + w), jump(out, (off1 / 128) * 128 - w, (off1 / 128) * 128 + w));
            if (std::getenv("WHERE") && std::string(pd.name) == std::getenv("WHERE")) {
                for (const size_t c0 : { (on1 / 128) * 128, (off1 / 128) * 128 }) {
                    double m = 0; size_t at = 0;
                    for (size_t i = c0 - w + 1; i < c0 + w; ++i) if (std::fabs(out[i] - out[i - 1]) > m) { m = std::fabs(out[i] - out[i - 1]); at = i; }
                    std::fprintf(o, "  switch at %zu: biggest step %.5f at %zu (%+.2f ms), values %.5f %.5f %.5f\n", c0, m, at, 1000.0 * ((double)at - (double)c0) / sr, out[at - 2], out[at - 1], out[at]);
                }
            }
            const double steady = std::max({ jump(dry, 0, dry.size()), jump(wet, 0, wet.size()), 1e-9 });
            std::fprintf(o, "%-13s %7d %9.2f %8.3f %8.4f %9.0f %10.2f %8s\n", pd.name, sr, level, pk, dc, den > 0 ? num / den : 0.0, sw / steady,
                         fin && pk <= 1.0 && std::fabs(dc) < 0.01 ? "ok" : "BAD");
            std::fflush(o);
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "same") {   // the AVX block core against the per-sample reference
        int bad = 0;
        for (const int sr : { 44100, 48000, 96000, 192000 })
        for (const char* model : { "clean", "crunch", "hi_gain" })
        for (const char* osf : { "1", "2", "8", "16" }) {
            std::vector<float> s((size_t)sr);
            for (size_t i = 0; i < s.size(); ++i) s[i] = (float)(0.3 * std::sin(2 * M_PI * 196.0 * i / sr) + 0.2 * std::sin(2 * M_PI * 1318.5 * i / sr));
            const Params p = { { "amp_model", model }, { "drive", "7" }, { "oversample", osf } };
            Params q = p; q["core_block"] = "0";
            auto a = makeAmp(sr, p); auto b = makeAmp(sr, q);
            const auto ya = run(*a, s, 128, nullptr), yb = run(*b, s, 128, nullptr);
            double diff = 0, sig = 0;
            for (size_t i = 0; i < ya.size(); ++i) { diff = std::max(diff, (double)std::fabs(ya[i] - yb[i])); sig = std::max(sig, (double)std::fabs(yb[i])); }
            const bool ok = diff <= 1e-4 * std::max(sig, 1e-3);
            bad += !ok;
            std::printf("%6d %-8s %2sx  max difference %.2e of %.3f  %s\n", sr, model, osf, diff, sig, ok ? "same" : "DIFFERENT");
        }
        return bad;
    }
    if (argc > 2 && std::string(argv[2]) == "alias") {   // how clean the distortion is: aliases, in dB under the signal
        FILE* o = std::fopen(argv[1], "w"); if (!o) o = stdout;
        for (const int sr : { 48000, 96000 })
        for (const char* model : { "crunch", "hi_gain", "clean" })
        for (const int osf : { 2, 4, 8, 16 })
        for (const char* adaa : { "1", "0" }) {
            const double f0 = 2489.0;   // a high note: its harmonics run far past Nyquist
            std::vector<float> s((size_t)sr * 3);
            for (size_t i = 0; i < s.size(); ++i) s[i] = (float)(0.4 * std::sin(2 * M_PI * f0 * i / sr));
            auto a = makeAmp(sr, { { "amp_model", model }, { "drive", "8" }, { "oversample", std::to_string(osf) }, { "stage_adaa", adaa },
                                   { "cab_on", "0" }, { "reverb_bypass", "0" }, { "delay_bypass", "0" }, { "mod_bypass", "0" }, { "comp_bypass", "0" }, { "noise_gate", "0" } });
            double cpu = 0; const auto y = run(*a, s, 128, &cpu);
            // power at harmonics k*f0 (below Nyquist) vs everything else: a DFT of one second
            const size_t N = (size_t)sr, from = (size_t)sr / 2;
            // A 65536-point FFT; only what is heard (20 Hz .. 16 kHz) counts.
            const size_t M = 65536;
            std::vector<std::complex<double>> X(M);
            for (size_t i = 0; i < M; ++i) { const double ph = 2 * M_PI * i / M; X[i] = y[from + i] * (0.35875 - 0.48829 * std::cos(ph) + 0.14128 * std::cos(2 * ph) - 0.01168 * std::cos(3 * ph)); }   // Blackman-Harris: leakage under -92 dB
            for (size_t i = 1, jj = 0; i < M; ++i) { size_t bit = M >> 1; for (; jj & bit; bit >>= 1) jj ^= bit; jj ^= bit; if (i < jj) std::swap(X[i], X[jj]); }
            for (size_t len = 2; len <= M; len <<= 1) {
                const std::complex<double> wl(std::cos(-2 * M_PI / len), std::sin(-2 * M_PI / len));
                for (size_t a0 = 0; a0 < M; a0 += len) { std::complex<double> w(1, 0); for (size_t k = 0; k < len / 2; ++k) { const auto u = X[a0 + k], v2 = X[a0 + k + len / 2] * w; X[a0 + k] = u + v2; X[a0 + k + len / 2] = u - v2; w *= wl; } }
            }
            double harm = 0, rest = 0;
            for (size_t b = 1; b < M / 2; ++b) {
                const double hz = (double)b * sr / M; if (hz < 20 || hz > 16000) continue;
                const double p = std::norm(X[b]), k = hz / f0;
                (std::fabs(k - std::round(k)) * f0 < 8.0 ? harm : rest) += p;
            }
            std::fprintf(o, "%6d %-8s %dx adaa=%s  aliases %7.1f dB   cpu %5.2f %%\n", sr, model, osf, adaa, 10 * std::log10(rest / harm), 100.0 * cpu / 2.0);
            std::fflush(o);
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "logcosh") {   // the fast logCosh against the C library
        double worst = 0, worstD = 0;
        for (int i = 0; i <= 4000000; ++i) {
            const double x = -40.0 + 80.0 * i / 4000000.0;
            const double ref = std::fabs(x) + std::log1p(std::exp(-2.0 * std::fabs(x))) - 0.69314718055994530942;
            worst = std::max(worst, std::fabs(aa::logCosh(x) - ref));
            const double y = x + 1e-5, refD = ((std::fabs(y) + std::log1p(std::exp(-2.0 * std::fabs(y))) - 0.69314718055994530942) - ref) / 1e-5;
            worstD = std::max(worstD, std::fabs((aa::logCosh(y) - aa::logCosh(x)) / 1e-5 - refD));
        }
        std::printf("logCosh max error %.3g, ADAA quotient max error %.3g\n", worst, worstD);
        {   // speed, same inputs, the same dependency chain as in an amp stage
            using C = std::chrono::steady_clock; volatile double sink = 0; double acc = 0, x = 0.3;
            auto t0 = C::now(); for (int i = 0; i < 20000000; ++i) { x = std::sin(i * 0.001) * 6.0; acc += std::fabs(x) + std::log1p(std::exp(-2.0 * std::fabs(x))); } sink = acc;
            auto t1 = C::now(); acc = 0; for (int i = 0; i < 20000000; ++i) { x = std::sin(i * 0.001) * 6.0; acc += aa::logCosh(x); } sink = acc;
            auto t2 = C::now(); acc = 0; for (int i = 0; i < 20000000; ++i) { x = std::sin(i * 0.001) * 6.0; acc += x; } sink = acc;
            auto t3 = C::now(); (void)sink;
            const double base = std::chrono::duration<double>(t3 - t2).count();
            std::printf("per call: C library %.1f ns, fast %.1f ns\n", (std::chrono::duration<double>(t1 - t0).count() - base) * 50.0, (std::chrono::duration<double>(t2 - t1).count() - base) * 50.0);
        }
        return worst < 1e-13 && worstD < 1e-7 ? 0 : 1;
    }
    if (argc > 2 && std::string(argv[2]) == "profile") {   // where the time goes, at 48 kHz
        FILE* o = std::fopen(argv[1], "w"); if (!o) o = stdout;
        const int sr = 48000;
        std::vector<float> chord((size_t)sr * 10);
        for (size_t i = 0; i < chord.size(); ++i) { const double t = (double)i / sr, env = std::exp(-std::fmod(t, 2.0) * 1.5);
            chord[i] = (float)(0.3 * env * (std::sin(2 * M_PI * 82.41 * t) + std::sin(2 * M_PI * 123.47 * t) + std::sin(2 * M_PI * 164.81 * t))); }
        const std::pair<const char*, Params> cases[] = {
            { "per-sample reference", { { "core_block", "0" } } }, { "default (8x, 2 stages)", {} }, { "reference 5 stages", { { "core_block", "0" }, { "preamp_stages", "5" } } }, { "1x", { { "oversample", "1" } } }, { "2x", { { "oversample", "2" } } }, { "4x", { { "oversample", "4" } } },
            { "8x 5 stages", { { "preamp_stages", "5" } } }, { "preamp off", { { "preamp_bypass", "0" } } }, { "power off", { { "power_bypass", "0" } } },
            { "cab off", { { "cab_on", "0" } } }, { "tone stack off", { { "eq_bypass", "0" } } }, { "1 stage", { { "preamp_stages", "1" } } }, { "gate off", { { "noise_gate", "0" } } }, { "reverb on", { { "reverb_bypass", "1" } } }, { "whammy on", { { "whammy_bypass", "1" } } },
            { "harmony on", { { "harm_bypass", "1" } } }, { "tuner on", { { "tuner_bypass", "1" }, { "tuner_out", "0" } } }, { "shimmer on", { { "shim_bypass", "1" } } },
            { "rotary on", { { "rotary_bypass", "1" } } }, { "tape on", { { "tape_bypass", "1" } } } };
        for (const auto& c : cases) {
            double best = 1e9;   // the fastest of three runs: the machine's noise only ever adds time
            for (int rep = 0; rep < 3; ++rep) { double cpu = 0; auto a = makeAmp(sr, c.second); run(*a, chord, 128, &cpu); best = std::min(best, cpu); }
            std::fprintf(o, "%-26s %6.2f %%\n", c.first, 100.0 * best / 10.0); std::fflush(o);
        }
        return 0;
    }
    FILE* out = argc > 1 ? std::fopen(argv[1], "w") : stdout;
    if (!out) out = stdout;
    const int rates[] = { 8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };
    const Params everything = {
        { "comp_bypass", "1" }, { "wah_bypass", "1" }, { "boost_type", "1" }, { "fuzz_bypass", "1" }, { "oct_bypass", "1" },
        { "mod_bypass", "1" }, { "delay_bypass", "1" }, { "reverb_bypass", "1" }, { "ngate_bypass", "1" }, { "cboost_bypass", "1" },
        { "tuner_bypass", "1" }, { "tuner_out", "0" }, { "vol_bypass", "1" }, { "whammy_bypass", "1" }, { "harm_bypass", "1" },
        { "envf_bypass", "1" }, { "vibe_bypass", "1" }, { "rotary_bypass", "1" }, { "ring_bypass", "1" }, { "crush_bypass", "1" },
        { "tape_bypass", "1" }, { "shim_bypass", "1" } };
    // only the nonlinear amp, no time effects: its latency is the oversampling's and the filters'
    const Params bare = { { "comp_bypass", "0" }, { "wah_bypass", "0" }, { "mod_bypass", "0" }, { "delay_bypass", "0" }, { "reverb_bypass", "0" },
                          { "cab_on", "0" }, { "noise_gate", "0" }, { "drive", "0.3" } };
    std::fprintf(out, "%8s %9s %9s %10s %10s %11s %8s\n", "rate", "lat smp", "lat ms", "amp cpu%", "all cpu%", "pitch A3", "health");
    for (const int sr : rates) {
        // latency: a quiet noise burst, so the amp stays near-linear
        std::mt19937 rng(7); std::normal_distribution<float> nd(0.f, 0.01f);
        std::vector<float> burst((size_t)sr / 2, 0.0f);
        for (size_t i = (size_t)sr / 10; i < (size_t)sr / 10 + (size_t)sr / 50; ++i) burst[i] = nd(rng);
        auto a = makeAmp(sr, bare);
        if (!a) { std::fprintf(out, "%8d  init FAILED\n", sr); continue; }
        const auto y = run(*a, burst, 128, nullptr);
        const int lat = latencyOf(burst, y, sr / 50);
        // CPU: 10 s of a strummed chord, 128-frame blocks
        std::vector<float> chord((size_t)sr * 10);
        for (size_t i = 0; i < chord.size(); ++i) {
            const double t = (double)i / sr, env = std::exp(-std::fmod(t, 2.0) * 1.5);
            chord[i] = (float)(0.3 * env * (std::sin(2 * M_PI * 82.41 * t) + std::sin(2 * M_PI * 123.47 * t) + std::sin(2 * M_PI * 164.81 * t)));
        }
        double cpuAmp = 0, cpuAll = 0;
        auto b = makeAmp(sr, {});
        run(*b, chord, 128, &cpuAmp);
        auto c = makeAmp(sr, everything);
        const auto yAll = run(*c, chord, 128, &cpuAll);
        bool ok = true;
        for (const float v : yAll) if (!std::isfinite(v) || std::fabs(v) > 1.0001f) { ok = false; break; }
        // pitch: an A3 through the clean amp keeps 220 Hz
        std::vector<float> a3((size_t)sr);
        for (size_t i = 0; i < a3.size(); ++i) a3[i] = (float)(0.2 * std::sin(2 * M_PI * 220.0 * i / sr));
        auto d = makeAmp(sr, bare);
        const auto ya = run(*d, a3, 128, nullptr);
        const double hz = peakHz(ya, sr, (size_t)sr / 4, (size_t)sr / 2, 200, 240);
        std::fprintf(out, "%8d %9d %9.3f %10.2f %10.2f %11.1f %8s\n", sr, lat, 1000.0 * lat / sr, 100.0 * cpuAmp / 10.0, 100.0 * cpuAll / 10.0, hz, ok ? "ok" : "BAD");
        std::fflush(out);
    }
    if (out != stdout) std::fclose(out);
    return 0;
}
