// hotstuff_tubecopy: can this tube say anything, given the right shape?
//   hotstuff_tubecopy <areas.txt> <base tone.wav raw float32 48k mono .f32> <out.f32>
// areas.txt: first line "<sections per frame> <frame ms>"; then per frame a gain and the areas,
// glottis first, from a recording's LPC (Wakita 1973: an all-pole filter IS a lossless tube, closed
// at the glottis and matched at the lips). Every frame section is 3 tube sections at 96 kHz steps.
// The Tract class is used as it is, with its side branches and losses off to match Wakita's tube.
#include "hotstuff/Tract.h"
#include <cstdio>
#include <fstream>
#include <vector>
using namespace hotstuff;
int main(int argc, char** argv) {
    if (argc < 4) return 2;
    std::ifstream a(argv[1]); int nsec; float frameMs; a >> nsec >> frameMs;
    std::vector<std::vector<float>> frames; std::vector<float> gains;
    for (;;) { float g; if (!(a >> g)) break; std::vector<float> f((size_t)nsec); for (auto& v : f) a >> v; frames.push_back(f); gains.push_back(g); }
    std::ifstream in(argv[2], std::ios::binary | std::ios::ate); const size_t n = (size_t)in.tellg() / 4; in.seekg(0);
    std::vector<float> x(n), y(n); in.read((char*)x.data(), (std::streamsize)n * 4);
    TractConfig c; c.sampleRate = 48000; c.oversample = 2; c.fractionalLength = false; c.lengthCm = 3 * nsec * c.soundSpeed / 96000.0;
    c.lipRadiationModel = false; c.lipReflection = 0.0; c.glottalReflection = 0.9995; c.wallLoss = 1.0; c.piriform = false; c.teethBypass = false; c.noseReflection = 0;
    Tract t; t.configure(c); t.setMode(Mode::B_FullTract); t.setRadiation(0.f);
    std::printf("tube: %d sections, %.2f cm\n", t.sections(), t.acousticLengthCm());
    const size_t perFrame = (size_t)(frameMs * 48.f); std::vector<float> A((size_t)t.sections());
    for (size_t i = 0; i < n; ++i) {
        const size_t f = std::min(i / perFrame, frames.size() - 1);
        if (i % perFrame == 0) { for (size_t s = 0; s < A.size(); ++s) A[s] = frames[f][std::min<size_t>(s / 3, (size_t)nsec - 1)]; t.setTargets(A.data(), 1e-4f, i == 0 ? 1 : (int)perFrame * 2); }
        if (i == 0) { Tract::Drive d; t.step(d); }   // the first shape is in place before the first sample
        y[i] = t.processSample(x[i] * 0.3f, 0.f, 0.f, -1) * gains[f];
    }
    std::ofstream o(argv[3], std::ios::binary); o.write((const char*)y.data(), (std::streamsize)n * 4);
}
