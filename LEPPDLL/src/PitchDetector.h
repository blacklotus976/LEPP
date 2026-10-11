// PitchDetector.h
// Deterministic, header-only monophonic pitch detector for a guitar tuner —
// no ML, no FFT peak-picking (which readily locks onto a harmonic instead of
// the fundamental on a plucked string). Uses YIN (de Cheveigné & Kawahara,
// 2002): a difference function + cumulative-mean normalization + absolute
// threshold + parabolic interpolation. This is the same family of algorithm
// real hardware/software tuners use, and is what makes it trustworthy down to
// a low guitar E/D/C string instead of just "looks about right".
#pragma once
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>

class PitchDetector {
public:
    // `in`/`n` at sample rate `sr`. minHz/maxHz bound the search window
    // (default covers a 7-string low B through a guitar's upper frets).
    // Returns true and fills outHz on a confident detection; false on
    // silence/noise (caller should just hold the last reading or show "--").
    bool detect(const float* in, size_t n, double sr, float& outHz,
                float minHz = 55.0f, float maxHz = 1200.0f) {
        size_t maxTau = (size_t)std::min<double>((double)(n / 2), sr / (double)minHz);
        size_t minTau = (size_t)std::max(2.0, sr / (double)maxHz);
        if (maxTau < minTau + 2 || maxTau >= n) return false;

        // 1. difference function: d(tau) = sum (x[j] - x[j+tau])^2
        diff.assign(maxTau + 1, 0.0);
        for (size_t tau = 1; tau <= maxTau; ++tau) {
            double sum = 0.0;
            for (size_t j = 0; j + tau < n; ++j) {
                double d = (double)in[j] - (double)in[j + tau];
                sum += d * d;
            }
            diff[tau] = sum;
        }

        // 2. cumulative mean normalized difference function
        cmnd.assign(maxTau + 1, 1.0);
        double runningSum = 0.0;
        for (size_t tau = 1; tau <= maxTau; ++tau) {
            runningSum += diff[tau];
            cmnd[tau] = (runningSum > 1e-12) ? diff[tau] * (double)tau / runningSum : 1.0;
        }

        // 3. absolute threshold: first dip below threshold, walked to its local min
        const double threshold = 0.15;
        size_t tauEst = 0;
        for (size_t tau = minTau; tau <= maxTau; ++tau) {
            if (cmnd[tau] < threshold) {
                while (tau + 1 <= maxTau && cmnd[tau + 1] < cmnd[tau]) ++tau;
                tauEst = tau;
                break;
            }
        }
        if (tauEst == 0) return false;   // no confident periodicity found

        // 4. parabolic interpolation around tauEst for sub-sample precision
        double betterTau = (double)tauEst;
        if (tauEst > minTau && tauEst < maxTau) {
            double s0 = cmnd[tauEst - 1], s1 = cmnd[tauEst], s2 = cmnd[tauEst + 1];
            double denom = 2.0 * (2.0 * s1 - s0 - s2);
            if (std::fabs(denom) > 1e-12) betterTau = (double)tauEst + (s0 - s2) / denom;
        }
        if (betterTau <= 0.0) return false;
        outHz = (float)(sr / betterTau);
        return true;
    }

private:
    std::vector<double> diff, cmnd;
};

// Frequency -> note name/octave/cents, referenced to a chosen A4 pitch (440 Hz
// standard, 432 Hz "old school"/scientific/etc). Changing the reference just
// shifts which frequency counts as "in tune" for every note uniformly — it
// does NOT touch what string is called what (drop D, drop C, ...): a tuner
// only ever reports "this frequency is note X, y cents off", the player still
// decides which string should be which note.
inline void freqToNote(float freqHz, float a4Hz, std::string& name, int& octave, float& cents) {
    static const char* names[12] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
    if (freqHz <= 0.0f || a4Hz <= 0.0f) { name = "--"; octave = 0; cents = 0.0f; return; }
    double n = 12.0 * std::log2((double)freqHz / (double)a4Hz);   // semitones from A4 (fractional)
    long nearest = std::lround(n);
    cents = (float)(100.0 * (n - (double)nearest));
    long midi = nearest + 69;                                     // A4 == MIDI 69 by convention
    long idx = ((midi % 12) + 12) % 12;
    name = names[idx];
    octave = (int)(midi / 12) - 1;
}
