#include "SoundEffects/GuitarAmp/AmpPower.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <xmmintrin.h>
#include <pmmintrin.h>
int main(int argc, char** argv) {
    if (argc > 1 && argv[1][0] == 'f') { _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON); _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON); }
    power::PowerAmp pa; power::Params pp; pp.fs = 384000; if (std::getenv("NOLOAD")) pp.load = false; if (std::getenv("NOX")) pp.xfmrDrive = 0; if (std::getenv("NONFB")) pp.nfb = 0; if (std::getenv("NOBX")) pp.biasX = 0; pa.design(pp); pa.reset();
    const int N = 384000 * 2; std::vector<float> x(N); for (int i = 0; i < N; ++i) x[i] = 0.8f * (float)std::sin(2 * 3.14159265 * 110 * i / 384000.0);
    double best = 1e9, sum = 0;
    for (int rep = 0; rep < 7; ++rep) { std::vector<float> y = x; auto t0 = std::chrono::steady_clock::now();
        for (int at = 0; at < N; at += 8) pa.processBlock(y.data() + at, 8);
        double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); if (t < best) best = t; for (int i = 0; i < N; i += 97) sum += y[i]; }
    std::printf("%.1f ns/sample (check %.6f)\n", best / N * 1e9, sum);
}
