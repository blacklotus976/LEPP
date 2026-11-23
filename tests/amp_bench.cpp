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
#include "SoundEffects/Eq/EqEffect.h"
#include "Recording/LookaheadLimiter.h"
#include "FxPresets.h"
#include <chrono>
#include <complex>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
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
            {{"comp_ratio","10"},{"comp_thresh","0.01"},{"comp_mix","1"},{"noise_gate","0.5"},{"bias","0"},{"mod_type","3"},{"mod_mix","1"}} };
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
    if (argc > 2 && std::string(argv[2]) == "shot") {   // the amp screen, with the new pedals on, saved as a picture: amp_bench.exe <file.png> shot
        auto a = makeAmp(48000, { { "sinh_bypass", "1" }, { "dop_bypass", "1" }, { "dop_mode", "2" } });
        std::atomic<bool> go{ true };
        std::thread audio([&] { std::vector<float> buf(512 * 2, 0.0f); while (go) { a->process(buf.data(), 512); std::this_thread::sleep_for(std::chrono::milliseconds(10)); } });
        std::filesystem::remove(argv[1]);
        SetEnvironmentVariableA("LEPP_FXUI_SHOT", argv[1]);
        a->createRaylibScreen();
        bool ok = false;
        for (int t = 0; t < 150 && !ok; ++t) { std::this_thread::sleep_for(std::chrono::milliseconds(100)); ok = std::filesystem::exists(argv[1]); }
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
        const Params on = { { "comp_bypass", "1" }, { "comp_ratio", "4" }, { "comp_thresh", "0.1" }, { "comp_mix", "1" },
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
            { "comp   <-> delay", "comp", "delay", join(dly, { { "comp_bypass", "1" }, { "comp_ratio", "6" }, { "comp_thresh", "0.05" }, { "comp_mix", "1" } }) },
            { "comp   <-> parked wah", "comp", "wah", join(parkedWah, { { "comp_bypass", "1" }, { "comp_ratio", "6" }, { "comp_thresh", "0.05" }, { "comp_mix", "1" } }) },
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
