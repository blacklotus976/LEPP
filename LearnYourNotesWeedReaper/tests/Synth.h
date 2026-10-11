// Synth.h -- tiny plucked-string synthesiser for tests (additive, decaying
// partials, string stiffness, weak fundamental on low notes, pick noise).
#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

namespace wrtest {

// `damp` > 0: the note is muted `damp` seconds after `start` + `dampAfter` (a following note stopping it).
struct Pluck { int midi; double start; double amp; double stopAt = -1.0; double expo = 0.95; };

inline uint32_t rngNext(uint32_t& s) { s = s * 1664525u + 1013904223u; return s; }
inline double rngUnit(uint32_t& s) { return (rngNext(s) >> 8) * (1.0 / 16777216.0); }

inline void addPluck(std::vector<float>& sig, double fs, const Pluck& p, uint32_t& rng) {
    const double f0 = 440.0 * std::pow(2.0, (p.midi - 69) / 12.0);
    const double B = 1.0e-4;
    const double weak = std::fmax(0.0, std::fmin(0.75, (330.0 - f0) / 330.0));     // low strings: weak fundamental
    const size_t s0 = (size_t)(p.start * fs);
    for (int h = 1; h <= 28; ++h) {
        const double fh = h * f0 * std::sqrt(1.0 + B * h * h);
        if (fh > fs * 0.46) break;
        double a = p.amp * std::pow((double)h, -p.expo);
        if (h == 1) a *= (1.0 - weak);
        if (h == 2) a *= (1.0 + 0.6 * weak);
        const double tau = 2.2 / (1.0 + 0.45 * (h - 1));
        const double ph = rngUnit(rng) * 6.2831853;
        const double w = 2.0 * 3.14159265358979 * fh / fs;
        // decaying phasor: y_n = a * r^n * sin(w n + ph), two multiplies per sample
        const double r = std::exp(-1.0 / (tau * fs));
        const double c = r * std::cos(w), s = r * std::sin(w);
        double x = a * std::cos(ph), y = a * std::sin(ph);
        const double floorAmp = a * 1e-4;
        const size_t stopI = p.stopAt >= 0 ? (size_t)(p.stopAt * fs) : (size_t)-1;
        const double damp = std::exp(-1.0 / (0.025 * fs));            // 25 ms mute
        double g = 1.0;
        for (size_t i = s0; i < sig.size(); ++i) {
            sig[i] += (float)(y * g);
            const double nx = c * x - s * y;
            y = s * x + c * y; x = nx;
            if (i >= stopI) g *= damp;
            if ((i & 255) == 0 && (std::fabs(x) + std::fabs(y)) * g < floorAmp) break;
        }
    }
    // pick transient
    const size_t n = (size_t)(0.008 * fs);
    for (size_t i = 0; i < n && s0 + i < sig.size(); ++i) {
        const double e = std::exp(-(double)i / (0.002 * fs));
        sig[s0 + i] += (float)((rngUnit(rng) * 2.0 - 1.0) * 0.25 * p.amp * e);
    }
}

} // namespace wrtest
