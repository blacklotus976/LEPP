#include "../../LEPPDLL/src/SoundEffects/GuitarAmp/AmpPowerT.h"
#include <cstdio>
template <class T> T g(int which, T v) { using PA = power::PowerAmpT<T, T>; PA pa; typename PA::Params p; p.fs = 96000; p.presence = 5.0; p.depth = 5.0; p.spkPeak = 5.0; p.xfmrLowHz = 28.0; p.nfb = 0.5;
    if (which == 0) p.spkPeak = v; if (which == 1) p.presence = v; if (which == 2) p.depth = v; if (which == 3) p.xfmrLowHz = v; pa.design(p); return pa.gainOut(); }
int main() { const double v0[4] = { 5, 5, 5, 28 }; const char* n[4] = { "spkPeak", "presence", "depth", "xfmrLowHz" };
    for (int w = 0; w < 4; ++w) { using D = ad::Dual<1>; const D r = g<D>(w, D::var(v0[w], 0)); const double h = 1e-4;
        std::printf("%-10s outGain %.9f  AD %+.9e  FD %+.9e\n", n[w], r.v, r.d[0], (g<double>(w, v0[w] + h) - g<double>(w, v0[w] - h)) / (2 * h)); } }
