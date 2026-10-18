// probe: print formants of the uniform tube and of poses (dev aid).
#include "hotstuff/Tract.h"
#include "hotstuff/Geometry.h"
#include "hotstuff/Analysis.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace hotstuff;
int main(int argc, char** argv) {
    if (argc > 1 && !std::strncmp(argv[1], "tube=", 5)) {   // tube=A:len,A:len,... (cm^2:cm, glottis first)
        TractConfig cfg; Tract t; t.configure(cfg);
        std::vector<std::pair<float,float>> segs; const char* q = argv[1] + 5; float a, l; int nch;
        while (std::sscanf(q, "%f:%f%n", &a, &l, &nch) == 2) { segs.push_back({a, l}); q += nch; if (*q == ',') ++q; else break; }
        float tot = 0; for (auto& sg : segs) tot += sg.second;
        std::vector<float> A(t.sections());
        for (int i = 0; i < t.sections(); ++i) { float x = (i + 0.5f) * t.dx() * tot / cfg.lengthCm, acc = 0; for (auto& sg : segs) { acc += sg.second; if (x < acc) { A[i] = sg.first; break; } } }
        auto f = tractFormants(cfg, Mode::B_FullTract, A, 0.f);
        for (float x : f) std::printf("%.0f ", x);
        std::puts(""); return 0;
    }
    TractConfig cfg; cfg.sampleRate = 48000;
    Tract t; t.configure(cfg);
    std::printf("sections %d dx %.3f velum %d\n", t.sections(), t.dx(), t.velumIndex());
    std::vector<float> A(t.sections(), 3.0f);
    auto f = tractFormants(cfg, Mode::B_FullTract, A, 0.f);
    std::printf("uniform 14.5cm: "); for (float x : f) std::printf("%.0f ", x);
    std::printf("  (theory %.0f %.0f %.0f)\n", 35000/(4*14.5), 3*35000/(4*14.5), 5*35000/(4*14.5));
    Pose p{}; Body b; MouthShape m; Geometry g;
    // pose from args: name=value
    for (int i = 1; i < argc; ++i) { char k[64]; float v; if (std::sscanf(argv[i], "%63[^=]=%f", k, &v) == 2) { int a = artFromName(k); if (a >= 0) p[a] = v; } }
    g.compute(p, b, t.sections(), (float)t.dx(), m);
    for (int i = 1; i < argc; ++i) { float v; if (std::sscanf(argv[i], "lar=%f", &v) == 1) for (int k = 0; k < 6; ++k) m.area[k] = v; if (std::sscanf(argv[i], "len=%f", &v) == 1) { cfg.lengthCm = v; b.lengthCm = v; t.configure(cfg); g.compute(p, b, t.sections(), (float)t.dx(), m);} }
    std::printf("areas: "); for (float a : m.area) std::printf("%.2f ", a); std::printf("\n");
    for (int mode = 0; mode < 2; ++mode) {
        auto ff = tractFormants(cfg, (Mode)mode, m.area, m.velumArea);
        std::printf("mode %c: ", mode ? 'B' : 'A'); for (float x : ff) std::printf("%.0f ", x);
        if (ff.size() >= 3) { auto v = classifyVowel(ff[0], ff[1], ff[2]); std::printf(" -> /%s/", v->sym); }
        std::printf("\n");
    }
}
