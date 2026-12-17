#include <xmmintrin.h>
#include <complex>
// pedal_dll_bench: every pedal of lepp_pedals.dll against the very same code built in (a switch and a direct call, the
// way the amp calls its pedals today). For each pedal: is the output identical, bit for bit, and what does going through
// the DLL's function table cost?  Usage: pedal_dll_bench [block frames, default 64]
#define LEPP_EXPORT static
#define LEPP_PEDALS_DIRECT
#include "SoundEffects/PedalApi/LeppPedalsBuiltin.cpp"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <map>
#include <set>

namespace {
double now() { LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart / (double)f.QuadPart; }

// A guitar-ish test signal: plucked notes (decaying harmonics) and a little noise, stereo, 6 s at 48 kHz.
std::vector<float> testSignal(int frames, double sr) {
    std::vector<float> s((size_t)frames * 2);
    const double notes[] = { 82.41, 110.0, 146.83, 196.0, 246.94, 329.63 };
    uint32_t r = 12345;
    for (int i = 0; i < frames; ++i) {
        const double t = i / sr; const int k = (int)(t * 2.0) % 6; const double tn = std::fmod(t, 0.5);
        double v = 0; for (int h = 1; h <= 6; ++h) v += std::sin(2 * 3.141592653589793 * notes[k] * h * t) / (h * h);
        v *= 0.35 * std::exp(-tn * 4.0);
        r = r * 1664525u + 1013904223u; v += ((r >> 9) / 8388608.0 - 1.0) * 0.002;
        s[(size_t)i * 2] = (float)v; s[(size_t)i * 2 + 1] = (float)(v * 0.97);
    }
    return s;
}

void setup(const LeppPedalInfo* info, const LeppPedalFuncs* f, LeppPedal* p) {
    bool sw = false;
    for (int32_t c = 0; c < info->controlCount; ++c) {
        const LeppControl& k = info->controls[c];
        f->setControl(p, c, k.def);
        if (!sw && k.kind == LEPP_SWITCH) { f->setControl(p, c, 1.0f); sw = true; }   // its footswitch on
    }
    // a pedal that is near silent at its defaults would hide differences: mix and level up where they exist
    for (int32_t c = 0; c < info->controlCount; ++c) {
        const std::string key = info->controls[c].key;
        if (key.size() > 4 && key.compare(key.size() - 4, 4, "_mix") == 0) f->setControl(p, c, std::max(info->controls[c].def, 0.5f));
    }
}
} // namespace


// The SOUND of two outputs, not their samples: third-octave band levels (40 Hz .. 16 kHz) of the whole take, averaged
// Hann-windowed 8192-point spectra. Returns the largest band difference in dB among bands within 50 dB of the loudest.
// (Two builds of a pitch tracker may lock onto a period a sample apart at a different moment: different samples, same sound.)
static double bandDiffDb(const std::vector<float>& a, const std::vector<float>& b, double sr) {
    const int N = 8192; std::vector<double> ea(N / 2), eb(N / 2);
    auto spec = [&](const std::vector<float>& x, std::vector<double>& e) {
        const size_t fr = x.size() / 2; std::vector<std::complex<double>> z(N);
        for (size_t o = 0; o + N <= fr; o += N / 2) {
            for (int i = 0; i < N; ++i) z[i] = 0.5 * (x[(o + i) * 2] + x[(o + i) * 2 + 1]) * (0.5 - 0.5 * std::cos(2 * 3.14159265358979 * i / N));
            for (int i = 1, j = 0; i < N; ++i) { int bit = N >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap(z[i], z[j]); }
            for (int len = 2; len <= N; len <<= 1) { const std::complex<double> wl = std::polar(1.0, -2 * 3.14159265358979 / len);
                for (int i = 0; i < N; i += len) { std::complex<double> w = 1; for (int k = 0; k < len / 2; ++k) { const auto u = z[i + k], v = z[i + k + len / 2] * w; z[i + k] = u + v; z[i + k + len / 2] = u - v; w *= wl; } } }
            for (int k = 0; k < N / 2; ++k) e[k] += std::norm(z[k]);
        }
    };
    spec(a, ea); spec(b, eb);
    std::vector<double> la, lb;
    for (double fc = 40.0; fc < 16000.0; fc *= std::pow(2.0, 1.0 / 3.0)) {
        const int k0 = std::max(1, (int)(fc / std::pow(2.0, 1.0 / 6.0) * N / sr)), k1 = std::max(k0 + 1, (int)(fc * std::pow(2.0, 1.0 / 6.0) * N / sr));
        double sa = 1e-30, sb = 1e-30; for (int k = k0; k < k1 && k < N / 2; ++k) { sa += ea[k]; sb += eb[k]; }
        la.push_back(10 * std::log10(sa)); lb.push_back(10 * std::log10(sb));
    }
    const double top = std::max(*std::max_element(la.begin(), la.end()), *std::max_element(lb.begin(), lb.end()));
    double worst = 0; for (size_t q = 0; q < la.size(); ++q) if (std::max(la[q], lb[q]) > top - 50) worst = std::max(worst, std::fabs(la[q] - lb[q]));
    return worst;
}

int main(int argc, char** argv) {
    _putenv_s("LEPP_NO_AUDIO_IN", "1");
    _mm_setcsr(_mm_getcsr() | 0x8040u);   // flush-to-zero and denormals-are-zero, as the amp's audio thread runs (ampEnableFTZ)   // tests never open the sound card's input (the RPM pedal's foot switch)
    const int block = argc > 1 ? std::max(1, std::atoi(argv[1])) : 64;
    HMODULE dll = LoadLibraryA("lepp_pedals.dll");
    if (!dll) { std::printf("lepp_pedals.dll not found\n"); return 1; }
    const auto dCount = (LeppPedalCountFn)GetProcAddress(dll, "lepp_pedal_count");
    const auto dInfo = (LeppPedalInfoFn)GetProcAddress(dll, "lepp_pedal_info");
    const auto dFuncs = (LeppPedalFuncsFn)GetProcAddress(dll, "lepp_pedal_funcs");
    if (!dCount || !dInfo || !dFuncs) { std::printf("the DLL does not export the pedal interface\n"); return 1; }
    if (const auto core = (int32_t(*)(void))GetProcAddress(dll, "lepp_pedal_core")) std::printf("pedal core: %s\n", core() == 2 ? "AVX2" : core() == 1 ? "plain x64 (no AVX)" : "none");
    if (dCount() == 0) { std::printf("lepp_pedals.dll offers 0 pedals: no pedal core could be loaded\n"); return 2; }
    if (argc > 1 && std::string(argv[1]) == "knobs" && std::setvbuf(stdout, nullptr, _IONBF, 0) == 0) {   // every control of every pedal, lowest vs highest, on guitar playing: is it heard?
        // each pedal at the rate it prefers (its rateNeed), the guitar made at that rate
        auto rateOf = [&](int i) { int32_t k = 0; float v = 0; if (dFuncs(i)->rateNeed) dFuncs(i)->rateNeed(nullptr, &k, &v); double r = 48000.0; if (k == LEPP_RATE_AT_LEAST) while (r < v * 0.999) r *= 2; return r; };
        auto guitar = [&](double sr) {
            const int N = (int)(4.0 * sr) / 256 * 256; std::vector<float> g((size_t)N * 2, 0.0f);
            uint32_t r = 7; auto rnd = [&] { r = r * 1664525u + 1013904223u; return (float)((r >> 9) / 4194304.0 - 1.0); };
            auto pl = [&](double t0, double hz, double dur, float amp) { const int M = (int)std::lround(sr / hz); std::vector<float> d((size_t)M); for (auto& x : d) x = rnd();
                const float loss = (float)(0.5 * std::pow(0.997, 48000.0 / sr));   // the same decay in seconds at any rate
                float prev = 0; const int s0 = (int)(t0 * sr); for (int i = 0; i < (int)(dur * sr) && s0 + i < N; ++i) { const int k = i % M; const float y = d[(size_t)k]; d[(size_t)k] = loss * (y + prev); prev = y; g[2 * (size_t)(s0 + i)] += amp * y; g[2 * (size_t)(s0 + i) + 1] += amp * y; } };
            const double nn[6] = { 196, 247, 294, 330, 392, 440 }; for (int k = 0; k < 6; ++k) pl(0.05 + k * 0.3, nn[k], 0.6, 0.3f);
            const double ch[4] = { 110, 165, 220, 277 }; for (int k = 0; k < 4; ++k) pl(2.0 + k * 0.01, ch[k], 1.6, 0.2f);
            return g; };
        std::map<double, std::vector<float>> gCache;
        // the mode a knob needs to be heard in (it does nothing in the others, by design)
        std::map<std::string, std::vector<std::pair<std::string, float>>> context = { { "dist_midf", { { "dist_mid", 12 } } } };   // a parametric EQ's frequency needs its gain off zero
        // KNOBS_CTX="knob=other:value/other:value,knob2=...": more contexts from the command line (to find what a knob needs)
        if (const char* cx = std::getenv("KNOBS_CTX")) { std::string s(cx); size_t at = 0; while (at < s.size()) { size_t e = s.find(',', at); if (e == std::string::npos) e = s.size(); const std::string it = s.substr(at, e - at); at = e + 1;
            const size_t eq = it.find('='); if (eq == std::string::npos) continue; auto& v = context[it.substr(0, eq)]; std::string rest = it.substr(eq + 1); size_t a2 = 0;
            while (a2 < rest.size()) { size_t e2 = rest.find('/', a2); if (e2 == std::string::npos) e2 = rest.size(); const std::string kv = rest.substr(a2, e2 - a2); a2 = e2 + 1; const size_t c = kv.find(':'); if (c != std::string::npos) v.push_back({ kv.substr(0, c), std::stof(kv.substr(c + 1)) }); } } }
        const std::set<std::string> notSound = { "tuner_cal", "ngate_hyst", "rotary_ramp", "loop_mode", "loop_fb", "loop_level" };   // the display; the edge of a threshold; a speed CHANGE; a recording
        auto render = [&](int i, int ctl, float v) {
            const LeppPedalInfo* info = dInfo(i); const LeppPedalFuncs* f = dFuncs(i);
            const double sr = rateOf(i); if (!gCache.count(sr)) gCache[sr] = guitar(sr); const std::vector<float>& g = gCache[sr]; const int N = (int)g.size() / 2;
            LeppPedal* p = f->create(sr, 256); setup(info, f, p);
            for (int32_t c = 0; c < info->controlCount; ++c) if (std::string(info->controls[c].key) == "boost_type") f->setControl(p, c, 1.0f);
            if (std::string(info->key) == "drums") {   // the drums start as an EMPTY kit at level 0: give them a beat to hear (a kick, a snare, the click)
                const std::map<std::string, float> kit = { { "drums_bpm", 120 }, { "drums_grid", 16 }, { "drums_level", 1 }, { "drums_click", 1 }, { "drums_click_level", 1 }, { "drums_click_hits", 4 },
                    { "drum1_kind", 1 }, { "drum1_note", 36 }, { "drum1_hits", 4 }, { "drum1_level", 1 }, { "drum2_kind", 3 }, { "drum2_note", 40 }, { "drum2_hits", 2 }, { "drum2_level", 1 } };
                for (int32_t c = 0; c < info->controlCount; ++c) { const auto it = kit.find(info->controls[c].key); if (it != kit.end()) f->setControl(p, c, it->second); } }
            if (ctl >= 0) { const auto cx = context.find(info->controls[ctl].key);
                if (cx != context.end()) for (const auto& kv : cx->second) for (int32_t c = 0; c < info->controlCount; ++c) if (kv.first == info->controls[c].key) f->setControl(p, c, kv.second);
                f->setControl(p, ctl, v); }
            std::vector<float> b = g; for (int o = 0; o + 256 <= N; o += 256) f->process(p, b.data() + (size_t)o * 2, b.data() + (size_t)o * 2, 256);
            f->destroy(p); return b; };
        int dead = 0, weak = 0, total = 0;
        for (int32_t i = 0; i < dCount(); ++i) {
            const LeppPedalInfo* info = dInfo(i);
            for (int32_t c = 0; c < info->controlCount; ++c) {
                const LeppControl& k = info->controls[c];
                if (k.kind == LEPP_SWITCH && c == info->footswitch) continue;   // the footswitch itself
                if (const char* only = std::getenv("KNOBS_PEDAL")) if (std::string(info->name) != only) continue;
                if (notSound.count(k.key)) continue;
                if (std::getenv("KNOBS_TRACE")) std::printf("  ... %s %s\n", info->name, k.key);
                ++total;
                const auto lo = render(i, c, k.lo), hi = render(i, c, k.hi);
                double dd = 0, d0 = 0; for (size_t s = 0; s < lo.size(); ++s) { const double e = (double)hi[s] - lo[s]; dd += e * e; d0 += (double)lo[s] * lo[s] + (double)hi[s] * hi[s]; }
                const double nullDb = 10 * std::log10(dd / std::max(1e-24, 0.5 * d0) + 1e-24);
                const char* v = nullDb < -40 ? "DEAD" : nullDb < -24 ? "weak" : "ok";
                if (nullDb < -40) ++dead; else if (nullDb < -24) ++weak;
                if (nullDb < -24 || std::getenv("KNOBS_ALL")) std::printf("%-14s %-16s %9.4g .. %-9.4g  null %6.1f dB  %s\n", info->name, k.key, k.lo, k.hi, nullDb, v);
            }
        }
        std::printf("%d controls: %d dead, %d weak (the rest change the sound by more than -24 dB of difference)\n", total, dead, weak);
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "one" && std::setvbuf(stdout, nullptr, _IONBF, 0) == 0) {   // one pedal, one control at one value, step by step (to find a crash): pedal_dll_bench one <name> <control index> <value>
        for (int32_t i = 0; i < dCount(); ++i) {
            const LeppPedalInfo* info = dInfo(i); const LeppPedalFuncs* f = dFuncs(i);
            if (argc < 5 || std::string(info->name) != argv[2]) continue;
            std::printf("create\n"); LeppPedal* p = f->create(48000.0, 256);
            std::printf("setup\n"); setup(info, f, p);
            for (int32_t c = 0; c < info->controlCount; ++c) std::printf("  %s = %g\n", info->controls[c].key, f->getControl(p, c));
            const int ci = std::atoi(argv[3]); const float v = (float)std::atof(argv[4]);
            std::printf("set %s = %g\n", info->controls[ci].key, v); f->setControl(p, ci, v);
            std::vector<float> b(512, 0.1f);
            float pk = 0; for (int k = 0; k < 400; ++k) { static const std::vector<float> gtr = testSignal(48000 * 6, 48000.0); for (int q = 0; q < 256; ++q) { const size_t at = ((size_t)k * 256 + q) % (gtr.size() / 2); b[2 * q] = b[2 * q + 1] = std::getenv("ONE_GUITAR") ? gtr[2 * at] : 0.3f * (float)std::sin(0.0654 * (k * 256 + q)); } f->process(p, b.data(), b.data(), 256); for (float x : b) pk = std::max(pk, std::fabs(x)); if (k % 50 == 49) { std::printf("block %d peak %.3f\n", k, pk); pk = 0; } }
            std::printf("done\n"); f->destroy(p);
        }
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "glitch") {   // every pedal on a steady tone for 3 s: any single jump far beyond its own usual sample-to-sample motion is a glitch
        const double sr = 48000.0; const int N = 256 * 562; int bad = 0;   // a whole number of blocks (3 s)
        for (int32_t i = 0; i < dCount(); ++i) {
            const LeppPedalInfo* info = dInfo(i); const LeppPedalFuncs* f = dFuncs(i);
            LeppPedal* p = f->create(sr, 256); setup(info, f, p);
            for (int32_t c = 0; c < info->controlCount; ++c) if (std::string(info->controls[c].key) == "boost_type") f->setControl(p, c, 1.0f);
            std::vector<float> b((size_t)N * 2); for (int k = 0; k < N; ++k) b[2 * (size_t)k] = b[2 * (size_t)k + 1] = 0.25f * (float)std::sin(2 * 3.14159265 * 196.0 * k / sr);
            for (int o = 0; o + 256 <= N; o += 256) f->process(p, b.data() + (size_t)o * 2, b.data() + (size_t)o * 2, 256);
            f->destroy(p);
            std::vector<double> d; d.reserve((size_t)N); size_t at = 0; double mx = 0;
            for (int k = (int)(0.05 * sr); k < N; ++k) { const double v = std::fabs(b[2 * (size_t)k] - 2 * b[2 * (size_t)k - 2] + b[2 * (size_t)k - 4]); d.push_back(v); if (v > mx) { mx = v; at = (size_t)k; } }
            std::vector<double> q = d; std::nth_element(q.begin(), q.begin() + (ptrdiff_t)(q.size() * 999 / 1000), q.end()); const double p999 = q[q.size() * 999 / 1000];
            const bool g = mx > 8.0 * p999 + 1e-4;
            if (g) { ++bad; std::printf("%-14s GLITCH: a jump of %.3f at %.3f s (its 99.9th percentile is %.4f)\n", info->name, mx, at / sr, p999); }
        }
        std::printf("%d pedals with a glitch\n", bad);
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "startup") {   // a fresh pedal on a steady tone: does it start where it will settle (no burst, no slow climb)?
        const double sr = std::getenv("STARTUP_SR") ? std::atof(std::getenv("STARTUP_SR")) : 48000.0; const int N = (int)(1.6 * sr); int bad = 0;
        for (int32_t i = 0; i < dCount(); ++i) {
            const LeppPedalInfo* info = dInfo(i); const LeppPedalFuncs* f = dFuncs(i);
            LeppPedal* p = f->create(sr, 256); setup(info, f, p);
            for (int32_t c = 0; c < info->controlCount; ++c) if (std::string(info->controls[c].key) == "boost_type") f->setControl(p, c, 1.0f);   // the overdrive: its first type, not Off
            std::vector<float> b((size_t)N * 2); for (int k = 0; k < N; ++k) b[2 * (size_t)k] = b[2 * (size_t)k + 1] = 0.25f * (float)std::sin(2 * 3.14159265 * 220.0 * k / sr);
            for (int o = 0; o + 256 <= N; o += 256) f->process(p, b.data() + (size_t)o * 2, b.data() + (size_t)o * 2, 256);
            f->destroy(p);
            auto rms = [&](double t0, double t1) { double s = 0; int c = 0; for (int k = (int)(t0 * sr); k < (int)(t1 * sr); ++k) { s += (double)b[2 * (size_t)k] * b[2 * (size_t)k]; ++c; } return 10 * std::log10(s / std::max(1, c) + 1e-20); };
            float pk0 = 0, pkS = 0; for (int k = 0; k < (int)(0.2 * sr); ++k) pk0 = std::max(pk0, std::fabs(b[2 * (size_t)k])); for (int k = (int)(1.1 * sr); k < N; ++k) pkS = std::max(pkS, std::fabs(b[2 * (size_t)k]));
            const double st = rms(1.1, 1.6), a = rms(0.0, 0.05) - st, c = rms(0.05, 0.2) - st, d = rms(0.2, 0.5) - st;
            const bool burst = pk0 > 1.6f * pkS + 1e-3f, climb = std::max({ std::fabs(a), std::fabs(c), std::fabs(d) }) > 4.0;
            if (burst || climb) ++bad;
            std::printf("%-14s first 50 ms %+6.1f, 50-200 ms %+6.1f, 200-500 ms %+6.1f dB vs settled; peak %.2f vs %.2f  %s\n", info->name, a, c, d, pk0, pkS, burst ? "BURST" : climb ? "SLOW START" : "ok");
        }
        std::printf("%d to look at\n", bad);
        return 0;
    }
    const double sr = 48000.0; const int frames = 6 * 48000;
    const std::vector<float> in = testSignal(frames, sr);
    const int n = dCount();
    std::printf("lepp_pedals.dll: %d pedals, interface v%u, block %d frames, %d s of audio at 48 kHz\n\n", n, dInfo(0)->apiVersion, block, frames / 48000);
    std::printf("%-14s %8s %12s %12s %9s   %s\n", "pedal", "controls", "built-in us", "via DLL us", "DLL cost", "output");
    double totS = 0, totD = 0; int same = 0;
    for (int32_t i = 0; i < n; ++i) {
        const LeppPedalInfo* info = dInfo(i); const LeppPedalFuncs* fd = dFuncs(i);
        const LeppPedalFuncs* fs = lepp_pedal_funcs(i);
        // 1) identical output: the DLL through its table, the built-in through the direct switch
        LeppPedal* pd = fd->create(sr, block); LeppPedal* ps = fs->create(sr, block);
        setup(info, fd, pd); setup(lepp_pedal_info(i), fs, ps);
        std::vector<float> a = in, b = in;
        if (std::getenv("BENCH_NUDGE"))   // the DLL side gets the input changed in its last bit only: how much does the pedal itself care?
            for (size_t k = 0; k < a.size(); k += 7) a[k] = std::nextafter(a[k], 1.0f);
        for (int o = 0; o + block <= frames; o += block) {
            fd->process(pd, a.data() + (size_t)o * 2, a.data() + (size_t)o * 2, block);
            lepp_direct_process(i, ps, b.data() + (size_t)o * 2, block);
        }
        double maxd = 0, peak = 0; bool bits = std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
        for (size_t k = 0; k < a.size(); ++k) { maxd = std::max(maxd, (double)std::fabs(a[k] - b[k])); peak = std::max(peak, (double)std::fabs(a[k])); }
        fd->destroy(pd); fs->destroy(ps);
        // 2) time: five runs each, interleaved, the fastest of each kept
        double tS = 1e9, tD = 1e9;
        for (int run = 0; run < 5; ++run) {
            for (int which = 0; which < 2; ++which) {
                LeppPedal* p = which ? fd->create(sr, block) : fs->create(sr, block);
                setup(info, which ? fd : fs, p);
                std::vector<float> w = in;
                const double t0 = now();
                if (which) for (int o = 0; o + block <= frames; o += block) fd->process(p, w.data() + (size_t)o * 2, w.data() + (size_t)o * 2, block);
                else       for (int o = 0; o + block <= frames; o += block) lepp_direct_process(i, p, w.data() + (size_t)o * 2, block);
                const double t = now() - t0;
                (which ? tD : tS) = std::min(which ? tD : tS, t);
                (which ? fd : fs)->destroy(p);
            }
        }
        totS += tS; totD += tD; if (bits) ++same;
        const double us = 1e6 / (frames / (double)block);   // per block
        char out[96]; if (bits) sprintf_s(out, "identical (peak %.2f)", peak); else sprintf_s(out, "DIFFERS by %.2e (peak %.2f), sound %.2f dB", maxd, peak, bandDiffDb(a, b, sr));
        std::printf("%-14s %8d %12.3f %12.3f %+8.1f%%   %s\n", info->name, info->controlCount, tS * us, tD * us, 100.0 * (tD - tS) / tS, out);
    }
    std::printf("\nall %d pedals together: built-in %.1f ms, via the DLL %.1f ms for %d s of audio  ->  %+.2f%%\n", n, totS * 1e3, totD * 1e3, frames / 48000, 100.0 * (totD - totS) / totS);
    std::printf("identical output: %d of %d\n", same, n);
    // 3) the call itself: an empty pedal through the table, per call
    {
        LeppPedal* p = dFuncs(0)->create(sr, block); const LeppPedalFuncs* f = dFuncs(0);
        float buf[2] = {}; const int calls = 20000000;
        const double t0 = now(); for (int k = 0; k < calls; ++k) f->getControl(p, 0); const double t = now() - t0;
        f->destroy(p);
        std::printf("one call through the DLL's table: %.2f ns (a 64-frame block at 48 kHz lasts 1,333,333 ns)\n", t * 1e9 / calls); (void)buf;
    }
    return same == n ? 0 : 2;
}
