// hotstuff_dbg_whistle: blow into the whistle shape with no guitar; report
// whether it self-oscillates, at what pitch and how steady. Dev aid.
#include "../tools/Reel.h"
#include <cstdio>
using namespace hotstuff; using namespace hotstuff_reel;
int main(int argc, char** argv) {
    const float blow = argc > 1 ? (float)std::atof(argv[1]) : 0.8f;
    const float tbx = argc > 2 ? (float)std::atof(argv[2]) : 0.3f;
    const float tby = argc > 3 ? (float)std::atof(argv[3]) : 1.0f;
    Scenario s; s.name = "w"; s.seconds = 2.f; s.whistle = blow; s.silentInput = true;
    s.pose = [=](float) { Pose p{}; p[JAW] = 0.1f; p[TB_X] = tbx; p[TB_Y] = tby; p[LIP_ROUND] = 1.f; p[LIP_PROTRUDE] = 1.f; return p; };
    std::vector<float> in((size_t)(2 * FS), 0.f);
    auto y = render(s, Mode::B_FullTract, in);
    // level + zero-crossing pitch over the last second
    double ss = 0; int zc = 0; const size_t a = (size_t)FS;
    for (size_t i = a; i < y.size(); ++i) { ss += (double)y[i] * y[i]; if (y[i - 1] < 0 && y[i] >= 0) ++zc; }
    double pk = 0; for (size_t i = a; i < y.size(); ++i) pk = std::max(pk, (double)std::fabs(y[i]));
    std::printf("blow %.2f tb_x %.2f tb_y %.2f: rms %.1f dB peak %.3f pitch ~%d Hz\n", blow, tbx, tby, 10 * std::log10(ss / (y.size() - a) + 1e-20), pk, zc);
}
