// amp_bench.cpp -- the guitar amp, measured offline at every sample rate:
//   latency : how many samples (and ms) from a sound going in to it coming out,
//             found by cross-correlating a quiet noise burst with the output;
//   CPU     : time spent per audio block, as a share of the block's own length;
//   health  : no NaN/inf, nothing over full scale, a note keeps its pitch.
// Run: amp_bench.exe [out.txt]
#include "SoundEffects/GuitarAmp/AmpEffect.h"
#include "SoundEffects/Eq/EqEffect.h"
#include "FxPresets.h"
#include <chrono>
#include <complex>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <vector>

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
    if (argc > 2 && std::string(argv[2]) == "knobs") {   // every new knob at both ends: still finite, never over full scale
        const std::vector<std::pair<const char*, const char*>> knobs = {
            { "comp_makeup", "comp_bypass" }, { "wah_auto", "wah_bypass" }, { "wah_high", "wah_bypass" }, { "fuzz_bass", "fuzz_bypass" }, { "fuzz_clip", "fuzz_bypass" },
            { "oct_track", "oct_bypass" }, { "oct_tone", "oct_bypass" }, { "delay_tone", "delay_bypass" }, { "reverb_tone", "reverb_bypass" },
            { "ngate_hyst", "ngate_bypass" }, { "ngate_attack", "ngate_bypass" }, { "tuner_a4", "tuner_bypass" }, { "whammy_window", "whammy_bypass" },
            { "harm_window", "harm_bypass" }, { "harm_pan", "harm_bypass" }, { "envf_decay", "envf_bypass" }, { "envf_low", "envf_bypass" },
            { "vibe_shape", "vibe_bypass" }, { "rotary_ramp", "rotary_bypass" }, { "rotary_horn", "rotary_bypass" }, { "tape_tone", "tape_bypass" },
            { "tape_drive", "tape_bypass" }, { "shim_tone", "shim_bypass" }, { "shim_shift", "shim_bypass" }, { "acou_scoop", "acou_bypass" },
            { "acou_room", "acou_bypass" }, { "talk_speed", "talk_bypass" } };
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
            { "acoustic", "acou_bypass", {} }, { "talk box", "talk_bypass", {} } };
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
