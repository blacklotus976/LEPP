// Analysis.h -- classical measurement, no learning:
//   * transfer-function formants (impulse through the tube, FFT, peak pick)
//   * LPC (autocorrelation + Levinson-Durbin, Makhoul 1975) envelope formants
//     of any audio -- the "listener" that measures what the mouth said
//   * nearest-vowel classifier on the Bark-warped F1/F2(/F3) plane against
//     published adult-female means (Hillenbrand, Getty, Clark & Wheeler 1995,
//     JASA 97, Table V).
#pragma once
#include <vector>
#include <string>
#include "hotstuff/Tract.h"

namespace hotstuff {

struct VowelRef { const char* sym; const char* example; float f1, f2, f3; };
const std::vector<VowelRef>& hillenbrandFemale();
const VowelRef* findVowelRef(const std::string& sym);

double hzToBark(double f);   // Traunmueller 1990

// Formants of the tract's current (static) area function from its impulse response.
std::vector<float> tractFormants(const TractConfig& cfg, Mode mode, const std::vector<float>& areas,
                                 float velumArea, int maxFormants = 4);

// LPC formant estimate of audio (pre-emphasised, Hann-windowed).
std::vector<float> lpcFormants(const float* x, size_t n, double fs, int order = 0, int maxFormants = 4);

// What the mouth did to the guitar: per-harmonic gain (out / in, dB) of a
// pitched input at f0, smoothed over neighbouring harmonics, then peak-picked.
// Independent of the guitar's own tilt -- the colour a listener hears as the vowel.
std::vector<float> harmonicFormants(const float* out, const float* in, size_t n, double fs, double f0, int maxFormants = 3);

// Perceptual formants of a static tract: its gain sampled at the harmonics of
// f0 and smoothed exactly like harmonicFormants() -- what a pitched source
// through this tube sounds like, zeros (anti-resonances) included.
std::vector<float> envelopeFormants(const TractConfig& cfg, Mode mode, const std::vector<float>& areas,
                                    float velumArea, double f0 = 110.0, int maxFormants = 3,
                                    float radiation = 1.f);

// Magnitude response of the tract (dB) at the given frequencies.
std::vector<float> tractResponseDb(const TractConfig& cfg, Mode mode, const std::vector<float>& areas,
                                   float velumArea, const std::vector<float>& freqsHz);

// Closest reference vowel in Bark space (F1,F2 weighted, F3 lightly).
const VowelRef* classifyVowel(float f1, float f2, float f3, double* distOut = nullptr);

// Spectral helpers.
double rmsDb(const float* x, size_t n);
double spectralCentroid(const float* x, size_t n, double fs);
double bandEnergyDb(const float* x, size_t n, double fs, double lo, double hi);

} // namespace hotstuff
