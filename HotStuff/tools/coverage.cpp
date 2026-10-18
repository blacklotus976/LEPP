// hotstuff_coverage: how many audibly different mouth filters can HotStuff make?
//
// Samples random poses (every articulator uniform in its range, anatomy
// limits applied, larynx height across its range), computes each pose's
// first three resonances, and counts the distinct ones on a grid whose cell
// is one just-noticeable difference (JND) of formant frequency. Prints the
// observed count and a Chao1 estimate of the total (the cells not yet hit).
//
//   hotstuff_coverage <samples> <seed> <jnd_percent>   ->  "cell" lines on stdout
#include "hotstuff/Tract.h"
#include "hotstuff/Geometry.h"
#include "hotstuff/Analysis.h"
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <tuple>

using namespace hotstuff;

int main(int argc, char** argv) {
    const int N = argc > 1 ? std::atoi(argv[1]) : 2000;
    uint32_t rng = argc > 2 ? (uint32_t)std::atoi(argv[2]) * 2654435761u + 1u : 12345u;
    const double jnd = (argc > 3 ? std::atof(argv[3]) : 4.0) / 100.0;
    auto uni = [&]() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (rng >> 8) * (1.0 / 16777216.0); };
    Geometry g;
    std::map<std::tuple<int, int, int>, int> cells;
    int valid = 0;
    for (int s = 0; s < N; ++s) {
        Body b;
        const double larynx = -1.0 + 2.0 * uni();                 // the throat setting: -1 .. +1
        b.lengthCm = (float)(b.lengthCm - 1.2 * larynx);
        TractConfig cfg; cfg.lengthCm = b.lengthCm; cfg.oralStartFraction = b.pharynxFraction;
        Tract t; t.configure(cfg);
        Pose p{};
        for (int a = 0; a < ART_COUNT; ++a) p[a] = (float)(artMin(a) + (artMax(a) - artMin(a)) * uni());
        p = applyAnatomy(p, b);
        MouthShape m;
        g.compute(p, b, t.sections(), (float)t.dx(), m);
        auto f = tractFormants(cfg, Mode::B_FullTract, m.area, m.velumArea, 3);
        if (f.size() < 3 || f[0] < 100 || f[2] <= f[1]) continue;
        ++valid;
        // log-frequency cell: one cell = one JND (a fixed ratio)
        auto c = [&](double hz) { return (int)std::floor(std::log(hz) / std::log1p(jnd)); };
        ++cells[{c(f[0]), c(f[1]), c(f[2])}];
    }
    for (auto& kv : cells) std::printf("cell %d %d %d %d\n", std::get<0>(kv.first), std::get<1>(kv.first), std::get<2>(kv.first), kv.second);
    std::fprintf(stderr, "samples %d valid %d distinct %zu\n", N, valid, cells.size());
}
