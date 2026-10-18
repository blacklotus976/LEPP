// hotstuff_dbg_fric: spectral centroid and peak of each fricative alone, held. Dev aid.
#include "Reel.h"
#include <cstdio>
using namespace hotstuff; using namespace hotstuff_reel;
int main() {
    for (const char* f : { "S", "SH", "F", "TH", "Z", "ZH" }) {
        Scenario s; s.name = f; s.seconds = 1.f; s.say = std::string("[") + f + ":4]";
        auto in = guitarNote(1.0, 130.81);
        auto y = render(s, Mode::B_FullTract, in);
        const int W = 8192; const size_t a = 16000;
        double num = 0, den = 0, best = 0; int bk = 0;
        for (int k = 4; k < W / 2; k += 2) {
            double re = 0, im = 0;
            for (int n = 0; n < W; ++n) { const double h = 0.5 - 0.5 * std::cos(PI2 * n / W), x = y[a + n] * h; re += x * std::cos(PI2 * k * n / W); im -= x * std::sin(PI2 * k * n / W); }
            const double p = re * re + im * im, hz = k * FS / W;
            if (hz > 1500) { num += hz * p; den += p; if (p > best) { best = p; bk = k; } }
        }
        std::printf("%-3s hiss centroid %5.0f Hz   strongest %5.0f Hz\n", f, num / den, bk * FS / W);
    }
}
