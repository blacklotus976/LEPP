// PickupModel.h
// Simulates an electric guitar's magnetic pickup acting on ONE string's
// already-synthesised vibration signal (the EMA engine's output stands in for
// "the string's physical motion"; this stage is what a real pickup coil does
// to that motion before it ever reaches the amp):
//
//   1. Position comb filter — a pickup sitting at fraction `posFrac` of the
//      string length nulls harmonics whose node lands under the coil. This is
//      THE reason neck vs. bridge pickups sound different (bridge = thinner/
//      brighter because it's close to a node-dense region; neck = fuller).
//   2. LC resonance peak — the pickup coil + cable/pot capacitance forms a
//      resonant tank circuit with a characteristic boost, typically ~2-5kHz
//      for a single coil, lower/broader for a humbucker.
//   3. Velocity tilt — magnetic pickups respond to string VELOCITY (rate of
//      flux change), not displacement, which is a mild +high-frequency tilt
//      relative to a microphone/acoustic capture of the same string.
#pragma once
#include "AmpDsp.h"
#include <vector>
#include <cstddef>
#include <cmath>
#include <algorithm>

class PickupModel {
public:
    // posFrac      : 0..1, distance from the bridge as a fraction of scale
    //                length (~0.08-0.12 typical bridge pickup, ~0.30-0.36
    //                typical neck pickup).
    // resonanceHz/Q/gainDb : the pickup's LC resonant peak.
    void init(double sampleRate, double posFrac,
              double resonanceHz, double resonanceQ, double resonanceGainDb,
              double velocityTiltDb = 3.0) {
        sr = sampleRate;
        position = std::clamp(posFrac, 0.01, 0.49);
        resPeak  = Biquad::peaking(sr, resonanceHz, resonanceGainDb, resonanceQ);
        tilt     = Biquad::highShelf(sr, 2000.0, velocityTiltDb, 1.0);
        // Comb null spacing is re-derived per note (setStringFreq) since the
        // node positions move with the fundamental's wavelength on the string.
        setStringFreq(110.0); // sane default (A2) until the engine tells us better
    }

    // Call once when a new note starts on this string so the comb null tracks
    // the actual fundamental (the position-dependent null sits at a FIXED
    // fraction of the string's vibrating length, i.e. a fixed delay relative
    // to the period of whichever note is currently ringing).
    void setStringFreq(double fundamentalHz) {
        double period = 1.0 / std::max(20.0, fundamentalHz);
        int n = (int)std::round(position * period * sr);
        combSamples = std::max(1, n);
        if ((int)delayLine.size() != combSamples) {
            delayLine.assign((size_t)combSamples, 0.0f);
            dlPos = 0;
        }
    }

    inline float processSample(float x) {
        float delayed = delayLine[dlPos];
        delayLine[dlPos] = x;
        dlPos = (dlPos + 1) % delayLine.size();
        // feedforward comb: nulls the harmonic whose half-period == combSamples
        float comb = 0.5f * (x + delayed);
        float r = resPeak.process(comb);
        return tilt.process(r);
    }

    void process(float* buf, size_t n) {
        for (size_t i = 0; i < n; ++i) buf[i] = processSample(buf[i]);
    }

    void reset() { resPeak.reset(); tilt.reset(); std::fill(delayLine.begin(), delayLine.end(), 0.0f); }

private:
    double sr = 44100.0;
    double position = 0.12;
    int    combSamples = 8;
    std::vector<float> delayLine;
    size_t dlPos = 0;
    Biquad resPeak, tilt;
};
