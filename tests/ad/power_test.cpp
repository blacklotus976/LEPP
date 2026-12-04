// power_test.cpp -- the templated power amp (AmpPowerT.h):
//  1. as float/double it is bit-identical to the shipped PowerAmp (AmpPower.h), over several settings;
//  2. as Dual its derivatives d(output)/d(knob) match central differences of the double version.
#include "old_AmpPower.h"   // the PowerAmp before the template (a frozen copy, to prove the template identical)
#include "../../LEPPDLL/src/SoundEffects/GuitarAmp/AmpPowerT.h"
#include <chrono>
#include <cstdio>
#include <vector>
static std::vector<float> sig(int n, double fs) { std::vector<float> x(n); for (int i = 0; i < n; ++i) { const double t = i / fs; x[i] = (float)((0.9 * std::sin(2 * 3.14159 * 82.4 * t) + 0.4 * std::sin(2 * 3.14159 * 247 * t)) * (1.0 + 2.0 * (t > 0.05))); } return x; }
template <class PA, class PP> static void setp(PP& p, const double* k) {
    p.fs = 96000; p.bias = (float)k[0]; p.sag = (float)k[1]; p.bplusMs = (float)k[2]; p.biasX = (float)k[3]; p.piBalance = (float)k[4]; p.xfmrDrive = (float)k[5];
    p.xfmrLowHz = (float)k[6]; p.xfmrHighHz = (float)k[7]; p.nfb = (float)k[8]; p.presence = (float)k[9]; p.depth = (float)k[10]; p.spkPeak = (float)k[11]; p.ripple = 0.3f; p.cathode = k[12] > 0.5; p.tube = (int)k[13];
}
constexpr int NK = 12; const char* names[NK] = { "bias", "sag", "bplusMs", "biasX", "piBalance", "xfmrDrive", "xfmrLowHz", "xfmrHighHz", "nfb", "presence", "depth", "spkPeak" };
template <class T> static T run(const std::vector<float>& x, const T* k, const double* rest) {   // a loss: the weighted energy of the output
    using PA = power::PowerAmpT<T, T>; PA pa; typename PA::Params p; p.fs = 96000;
    p.bias = k[0]; p.sag = k[1]; p.bplusMs = k[2]; p.biasX = k[3]; p.piBalance = k[4]; p.xfmrDrive = k[5]; p.xfmrLowHz = k[6]; p.xfmrHighHz = k[7]; p.nfb = k[8]; p.presence = k[9]; p.depth = k[10]; p.spkPeak = k[11];
    p.ripple = 0.3; p.cathode = rest[0] > 0.5; p.tube = (int)rest[1];
    pa.design(p); pa.reset(); T L = 0.0;
    for (size_t i = 0; i < x.size(); ++i) { const T y = pa.process(T((double)x[i] * 1.5)); L += y * y * (1.0 + 0.5 * std::sin(0.001 * i)); }
    return L / (double)x.size();
}
int main() {
    const double fs = 96000; const auto x = sig(19200, fs); int bad = 0;
    const double sets[4][14] = { { 0.5, 0.25, 15, 0.3, 0.2, 0.3, 28, 16000, 0.5, 5, 5, 5, 0, 0 }, { 0.8, 0.7, 40, 0.9, 0.6, 0.8, 60, 8000, 0.9, 9, 2, 8, 1, 4 },
                                 { 0.2, 0.05, 5, 0.0, 0.0, 0.0, 15, 20000, 0.0, 0, 10, 3, 0, 1 }, { 0.6, 0.4, 25, 0.5, 0.3, 0.5, 40, 12000, 0.7, 7, 6, 6, 1, 3 } };
    for (const auto& k : sets) {   // 1. bit-identical
        power_old::PowerAmp a; power_old::Params pa; setp<power_old::PowerAmp>(pa, k); a.design(pa); a.reset();
        power::PowerAmpT<float, double> b; power::ParamsT<float, double> pb; setp<void>(pb, k); pb.xfmrQ = pa.xfmrQ; pb.piHz = pa.piHz; pb.presHz = pa.presHz; b.design(pb); b.reset();
        int diff = 0; for (float v : x) { const float ya = a.process(v * 1.5f), yb = b.process(v * 1.5f); if (std::memcmp(&ya, &yb, 4)) ++diff; }
        std::printf("bit-identical: %s (%d of %zu samples differ)\n", diff ? "NO" : "yes", diff, x.size()); bad += diff != 0;
    }
    for (int si = 0; si < 1; ++si) { const auto& k = sets[si];   // 2. gradients
        using D = ad::Dual<NK>; D kd[NK]; double kv[NK]; for (int i = 0; i < NK; ++i) { kv[i] = k[i]; kd[i] = D::var(k[i], i); }
        const auto t0 = std::chrono::steady_clock::now(); const D r = run<D>(x, kd, k + 12); const double tad = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const auto t1 = std::chrono::steady_clock::now(); const double r0 = run<double>(x, kv, k + 12); const double t1s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
        std::printf("set: value %.8g vs %.8g   one dual pass %.0f ms = %.1f plain passes (finite differences need %d)\n", r.v, r0, tad * 1e3, tad / t1s, 2 * NK);
        for (int i = 0; i < NK; ++i) {
            const double h = 1e-5 * std::max(1.0, std::fabs(kv[i])); double up[NK], dn[NK]; std::copy(kv, kv + NK, up); std::copy(kv, kv + NK, dn); up[i] += h; dn[i] -= h;
            const double fd = (run<double>(x, up, k + 12) - run<double>(x, dn, k + 12)) / (2 * h);
            double fdh[3]; for (int j = 0; j < 3; ++j) { const double hh = h * std::pow(30.0, j - 1); double u2[NK], d2[NK]; std::copy(kv, kv + NK, u2); std::copy(kv, kv + NK, d2); u2[i] += hh; d2[i] -= hh; fdh[j] = (run<double>(x, u2, k + 12) - run<double>(x, d2, k + 12)) / (2 * hh); }
            std::printf("     FD at h/30, h, 30h: %+.6e %+.6e %+.6e\n", fdh[0], fdh[1], fdh[2]);
            const double err = std::fabs(r.d[i] - fd) / (1e-6 + std::fabs(fd) + 1e-3 * std::fabs(r0)); const bool ok = err < 2e-3;
            std::printf("  %-11s AD %+.6e   FD %+.6e   %s\n", names[i], r.d[i], fd, ok ? "ok" : "DIFFERS"); bad += !ok;
        }
    }
    std::printf(bad ? "FAIL (%d)\n" : "PASS\n", bad); return bad ? 1 : 0;
}
