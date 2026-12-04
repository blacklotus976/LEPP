// amp_core_check.cpp -- the amp through its front door, lepp_amp.dll, exactly as a host (the VST3) uses it.
// The front door picks the build for this CPU: AVX2 here, the plain x64 build with LEPP_CPU_PRETEND_OLD=1.
//   amp_core_check out.bin                 -> runs every setting, writes the outputs (and the CPU each took)
//   amp_core_check out.bin ref.bin         -> the same, then compares with ref.bin, sample by sample and by SOUND
// Run it once normally (AVX2) and once with LEPP_CPU_PRETEND_OLD=1 against that file: same sound, what each costs.
// This program is built for plain x64 itself, as a host must be. Exit code: 0 = every setting sounds the same.
#include "GuitarAmp/AmpApi/LeppAmp.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>
#include <xmmintrin.h>
#include <pmmintrin.h>

static double bandDiffDb(const std::vector<float>& a, const std::vector<float>& b, double sr) {   // as tests/pedal_dll_bench.cpp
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
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON); _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
    if (argc < 2) { std::printf("usage: amp_core_check out.bin [ref.bin]\n"); return 2; }
    HMODULE dll = LoadLibraryA("lepp_amp.dll");
    if (!dll) { std::printf("lepp_amp.dll not found\n"); return 2; }
    const auto core = (int32_t(*)(void))GetProcAddress(dll, "lepp_amp_core");
    const auto create = (LeppAmpCreateFn)GetProcAddress(dll, "lepp_amp_create");
    const auto apply = (LeppAmpApplyFn)GetProcAddress(dll, "lepp_amp_apply");
    const auto process = (LeppAmpProcessFn)GetProcAddress(dll, "lepp_amp_process");
    const auto settings = (LeppAmpSettingsFn)GetProcAddress(dll, "lepp_amp_settings");
    const auto destroy = (LeppAmpDestroyFn)GetProcAddress(dll, "lepp_amp_destroy");
    if (!core || !create || !apply || !process || !settings || !destroy) { std::printf("lepp_amp.dll does not export the amp interface\n"); return 2; }
    const int kind = core();
    std::printf("amp build: %s\n", kind == 2 ? "AVX2 + FMA" : kind == 1 ? "plain x64 (no AVX)" : "NONE (no core could load)");
    if (kind == 0) return 2;

    const int sr = 48000; const size_t N = (size_t)sr * 3;
    std::vector<float> in(N);   // plucked strings (Karplus-Strong), a new low note every half second: palm-mute chug range and up
    { std::mt19937 rng(7); std::uniform_real_distribution<float> u(-1.f, 1.f); float prev = 0; std::vector<float> d; size_t at = 0;
      const double notes[] = { 82.4, 110.0, 61.7, 146.8, 196.0, 73.4 };
      for (size_t i = 0; i < N; ++i) { if (i % (size_t)(sr / 2) == 0) { d.assign((size_t)(sr / notes[(i / (sr / 2)) % 6]), 0.f); for (auto& x : d) x = u(rng); at = 0; }
          const size_t k = at++ % d.size(); const float y = d[k]; d[k] = 0.497f * (y + prev); prev = y; in[i] = 0.35f * y; } }
    if (std::getenv("AMP_OVERHEAD")) {   // what the switched-off pedals on the board cost: all 55 placed and off (the default) vs none placed
        const char* noBoard = "amp_model=clean;board_off=comp,wah,od,fuzz,oct,mod,delay,reverb,ngate,cboost,tuner,vol,whammy,harm,envf,vibe,rotary,ring,crush,"
                              "tape,shim,acou,talk,sinh,dop,fold,cheb,zpl,lor,gli,grn,spc,string,cor,htr,swl,revdly,drop,dist,chorus,fshift,tzf,ladder,box,apan,loop,bbd,opto,ph90,under,bells,sleigh,crooner,snow,frost,engine,rpm";
        const char* sets[2] = { "amp_model=clean", noBoard }; double best[2] = { 1e9, 1e9 };
        std::vector<float> buf(256);
        for (int rep = 0; rep < 9; ++rep) for (int w = 0; w < 2; ++w) {
            LeppAmp* a = create(sets[w], sr);
            for (size_t at = 0; at + 128 <= (size_t)sr; at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i]; process(a, buf.data(), 128); }   // 1 s to settle
            const auto t0 = std::chrono::steady_clock::now();
            for (size_t at = 0; at + 128 <= N; at += 128) { for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i]; process(a, buf.data(), 128); }
            best[w] = std::min(best[w], std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / (N / (double)sr) * 100.0);
            destroy(a);
        }
        std::printf("clean amp, all 55 pedals on the board and off: %.3f %% CPU;  no pedals on the board: %.3f %%;  the off pedals cost %+.3f %%\n", best[0], best[1], best[0] - best[1]);
        return 0;
    }
    struct Case { const char* name; const char* set; const char* later; };   // later: applied live at 1.5 s
    const std::vector<Case> cases = {
        { "clean, cab",               "amp_model=clean", nullptr },
        { "crunch, cab",              "amp_model=crunch", nullptr },
        { "hi-gain, cab (HQ)",        "amp_model=hi_gain", nullptr },
        { "hi-gain ANTI-ALIAS Fast",  "amp_model=hi_gain;aa_mode=1", nullptr },
        { "hi-gain drive 10, no cab", "amp_model=hi_gain;drive=10;cabinet_on=0", nullptr },
        { "hi-gain classic power",    "amp_model=hi_gain;power_model=0", nullptr },
        { "hi-gain 2x oversampling",  "amp_model=hi_gain;oversample=2", nullptr },
        { "2 mics + room + air",      "amp_model=hi_gain;mic2_mode=1;room=0.5;air=0.5", nullptr },
        { "knobs moved while playing","amp_model=crunch", "amp_model=hi_gain;drive=9;aa_mode=1;sag=0.8" },
    };
    std::vector<std::vector<float>> outs; std::vector<double> times;
    for (const Case& c : cases) {
        std::vector<float> out(N * 2); double best = 1e9;
        for (int rep = 0; rep < 3; ++rep) {
            LeppAmp* a = create(c.set, sr); if (!a) { std::printf("%s: create failed\n", c.name); return 2; }
            std::vector<float> buf(256);
            const auto t0 = std::chrono::steady_clock::now();
            for (size_t at = 0; at + 128 <= N; at += 128) {
                if (c.later && at == (size_t)sr * 3 / 2) apply(a, c.later);
                for (int i = 0; i < 128; ++i) buf[2 * i] = buf[2 * i + 1] = in[at + i];
                process(a, buf.data(), 128);
                std::memcpy(out.data() + at * 2, buf.data(), 256 * sizeof(float));
            }
            best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            destroy(a);
        }
        outs.push_back(out); times.push_back(best / (N / (double)sr) * 100.0);
    }
    { LeppAmp* a = create("amp_model=hi_gain;drive=7", sr); const int need = settings(a, nullptr, 0); std::string s((size_t)need, '\0'); settings(a, &s[0], need);
      std::printf("settings round trip: %d keys read back (drive=7 kept: %s)\n", (int)std::count(s.begin(), s.end(), ';'), s.find("drive=7") != std::string::npos ? "yes" : "NO"); destroy(a); }
    { FILE* f = std::fopen(argv[1], "wb"); if (!f) return 2; for (auto& o : outs) std::fwrite(o.data(), sizeof(float), o.size(), f); std::fwrite(times.data(), sizeof(double), times.size(), f); std::fclose(f); }
    if (argc < 3) { for (size_t k = 0; k < cases.size(); ++k) std::printf("  %-27s %6.2f %% CPU\n", cases[k].name, times[k]); return 0; }
    FILE* f = std::fopen(argv[2], "rb"); if (!f) { std::printf("no reference %s\n", argv[2]); return 2; }
    std::vector<std::vector<float>> refs(cases.size(), std::vector<float>(N * 2)); std::vector<double> rt(cases.size());
    for (auto& r : refs) if (std::fread(r.data(), sizeof(float), r.size(), f) != r.size()) return 2;
    if (std::fread(rt.data(), sizeof(double), rt.size(), f) != rt.size()) return 2; std::fclose(f);
    int bad = 0;
    std::printf("  %-27s %9s %9s   %-10s %s\n", "setting", "ref CPU", "this CPU", "max diff", "sound (worst band)");
    for (size_t k = 0; k < cases.size(); ++k) {
        double md = 0, pk = 0; bool finite = true;
        for (size_t i = 0; i < outs[k].size(); ++i) { if (!std::isfinite(outs[k][i])) finite = false; md = std::max(md, (double)std::fabs(outs[k][i] - refs[k][i])); pk = std::max(pk, (double)std::fabs(refs[k][i])); }
        const double bd = bandDiffDb(outs[k], refs[k], sr); const bool ok = finite && bd < 0.1;
        if (!ok) ++bad;
        std::printf("  %-27s %7.2f %% %7.2f %%   %.2e   %.3f dB (peak %.2f)  %s\n", cases[k].name, rt[k], times[k], md, bd, pk, ok ? "same sound" : "DIFFERENT");
    }
    std::printf("%d of %zu settings differ\n", bad, cases.size());
    return bad ? 1 : 0;
}
