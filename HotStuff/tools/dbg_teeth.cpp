// hotstuff_dbg_teeth: reproduce test 16 (band_intro, 220 Hz sine, pedal every
// 2 s) and report where the worst output kink happens and what the mouth and
// the teeth bypass are doing there. Dev aid.
#include "hotstuff/Engine.h"
#include "hotstuff/Script.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
using namespace hotstuff;
int main(int argc, char** argv) {
    const double FS = 48000;
    auto lib = loadLibrary(argc > 1 ? argv[1] : "events/band_intro.hot");
    Engine e; Settings s; s.autoNext = true; s.retrigger = Retrigger::Next; e.setSettings(s); e.prepare(FS);
    e.setLibrary(std::make_shared<EventLibrary>(lib));
    const size_t N = (size_t)(30 * FS);
    std::vector<float> out(N);
    struct Rec { int ph; float bypass; int at; float teethA; };
    std::vector<Rec> rec(N / 32 + 1);
    for (size_t i = 0; i < N; i += 32) {
        if (i % (size_t)(2.0 * FS) == 0) e.pedal();
        float in[32], o[32];
        for (int k = 0; k < 32; ++k) in[k] = (float)(0.3 * std::sin(2 * M_PI * 220.0 * (i + k) / FS));
        e.process(in, o, 32);
        for (int k = 0; k < 32; ++k) out[i + k] = o[k];
        const auto& sh = e.shape();
        const int at = e.tract().teethBypassFrom();
        rec[i / 32] = { e.view().phoneme, e.tract().teethBypassArea(), at, at > 0 && at < (int)sh.area.size() ? sh.area[(size_t)at] : -1.f };
    }
    double worst = 0; size_t wi = 0;
    for (size_t i = (size_t)(0.05 * FS); i + 2 < N; ++i) {
        double d2 = std::fabs(out[i + 2] - 2.0 * out[i + 1] + out[i]);
        double lvl = 0; for (int k = -24; k <= 24; k += 8) { size_t j = i + 24 + k; if (j < N) lvl = std::max(lvl, (double)std::fabs(out[j])); }
        if (lvl > 1e-3 && d2 / lvl > worst) { worst = d2 / lvl; wi = i; }
    }
    const Rec& r = rec[wi / 32];
    std::printf("worst kink %.3f at %.4f s, phoneme %d, bypass area %.3f at junction %d, teeth section area %.4f, level %.5f\n",
                worst, wi / FS, r.ph, r.bypass, r.at, r.teethA, out[wi]);
    for (long k = -6; k <= 6; ++k) std::printf("%+.5f ", out[(size_t)((long)wi + k)]);
    std::printf("\n");
    // Strongest frequencies in a 4096-sample window around it (plain DFT, Hann).
    const int W = 4096; const size_t w0 = wi > W / 2 ? wi - W / 2 : 0;
    std::vector<std::pair<double, double>> pk;
    for (int k = 1; k < W / 2; ++k) {
        double re = 0, im = 0;
        for (int n = 0; n < W; ++n) { const double h = 0.5 - 0.5 * std::cos(2 * M_PI * n / W), x = out[w0 + n] * h;
            re += x * std::cos(2 * M_PI * k * n / W); im -= x * std::sin(2 * M_PI * k * n / W); }
        pk.push_back({ re * re + im * im, k * FS / W });
    }
    std::sort(pk.rbegin(), pk.rend());
    std::printf("strongest:");
    for (int i = 0; i < 8; ++i) std::printf(" %.0fHz(%.1fdB)", pk[i].second, 10 * std::log10(pk[i].first / pk[0].first));
    std::printf("\n");
}
