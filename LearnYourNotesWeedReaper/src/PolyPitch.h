// PolyPitch.h -- fast polyphonic pitch detection for a raw mono signal.
//
// Not YIN (that finds ONE pitch). This finds every note that is sounding:
//   1. Hann-windowed FFT (zero padded) -> spectral peaks, parabolic-refined.
//   2. For each semitone candidate, a harmonic-sum salience over the peak
//      list (with a small string-stiffness stretch and a completeness factor
//      that stops octave / twelfth ghosts winning).
//   3. Iterative cancellation: take the best note, subtract ITS partials from
//      the peak list (partially, so a real note hidden under a harmonic of a
//      louder one survives), and repeat until nothing significant is left.
// A frame costs ~0.2 ms, so it runs comfortably on the GraphicsInfo worker
// thread. NoteTracker then turns per-frame detections into note on/off/
// re-pluck events with hysteresis.
//
// Pure C++, no dependencies -- shared by the plugin and the self-test.
#pragma once
#include <cstdint>
#include <vector>

namespace wr {

struct PolyConfig {
    float sampleRate    = 48000.f;
    int   frame         = 4096;      // analysis window (newest samples)
    int   fftSize       = 8192;      // zero padded
    int   midiLo        = 38;        // D2 (drop-D)
    int   midiHi        = 88;        // E6
    int   maxVoices     = 8;
    float sensitivity   = 0.5f;      // 0..1
    float inharmonicity = 1.0e-4f;   // string stiffness
};

struct PolyNote {
    int   midi     = 0;
    float strength = 0;   // 0..1 relative to the strongest note this frame
    float amp      = 0;   // summed partial amplitude
    float low      = 0;   // amplitude of just the two lowest partials (re-pluck detection)
    float hz       = 0;
};

class PolyPitch {
public:
    explicit PolyPitch(const PolyConfig& c = PolyConfig());
    void configure(const PolyConfig& c);
    const PolyConfig& config() const { return cfg_; }

    // `x` holds the newest cfg.frame samples (oldest first). Result is
    // strongest-first, at most one entry per pitch class.
    void analyze(const float* x, std::vector<PolyNote>& out);

    // Notes that were sounding on the previous frame: their candidates get a
    // small score bonus, so a pitch class does not flip between octaves
    // (D3 / D4) from one frame to the next.
    void setPreferred(const std::vector<int>& midi);
    // Thresholds only (does not rebuild the dictionary), so it is cheap to call per frame.
    void setSensitivity(float s) { cfg_.sensitivity = s < 0.f ? 0.f : (s > 1.f ? 1.f : s); }

    float lastRms() const  { return rms_; }
    float gate() const;    // the RMS below which nothing is reported

private:
    struct Peak { float freq, amp; };
    static constexpr float kEnvExp = 0.9f;        // dictionary envelope: harmonic h weighs h^-0.9
    static constexpr int   kMaxTerms = 26;
    static constexpr int   kTimbres = 4;
    struct Col { int n = 0; int bin[kMaxTerms]; float w[kMaxTerms]; };
    void fft(float* re, float* im) const;
    float peakAmpNear(float f) const;

    PolyConfig cfg_;
    float prior_[128];
    float rms_ = 0;
    std::vector<float> win_, re_, im_, mag_, cosT_, sinT_, tmp_;
    std::vector<int> rev_;
    float winSum_ = 1;
    std::vector<Peak> peaks_;
    // note dictionary + NNLS workspace
    int nBins_ = 0, nNotes_ = 0, nAtoms_ = 0, note0_ = 0;
    std::vector<Col> cols_;
    std::vector<float> G_, y_, bvec_, x_, nx_, grad_;
};

struct NoteEvent {
    int   midi = 0;
    bool  on = false;
    float strength = 0;
};

// Turns per-frame detections into events: a note turns on after it has been
// seen for onFrames frames, off after offFrames frames without it, and a
// note that is still ringing but suddenly gets much louder is re-triggered
// (off + on) -- that is what makes "A A B" distinguishable from "A B".
// Keyed by PITCH CLASS (12 states): the game judges by pitch class, and a
// detector that is unsure between D3 and D4 must not produce an off/on pair
// for what is one note. Events carry a representative MIDI note.
class NoteTracker {
public:
    struct Params {
        int   onFrames       = 2;
        int   offFrames      = 5;
        float onStrength     = 0.07f;  // a pitch class must reach this to be considered at all ...
        float holdStrength   = 0.03f;  // ... and only drops out below this (hysteresis)
        float confirmStrength = 0.35f; // an On is announced as soon as the note reaches this ...
        int   confirmFrames  = 6;      // ... or after this many frames with whatever it reached
        float retrigger      = 1.4f;   // amp rise vs the recent minimum
        int   lockFrames     = 10;     // no second retrigger for this long
    };
    explicit NoteTracker(const Params& p = Params()) : p_(p) {}
    void setParams(const Params& p) { p_ = p; }
    void reset();
    // `silent` = the frame was below the gate (everything decays to off faster).
    // allowNew=false: the signal is still ramping up (pick attack / strum), so spectral junk must not
    // start NEW notes; notes already sounding are still tracked.
    void update(const std::vector<PolyNote>& det, bool silent, std::vector<NoteEvent>& events, bool allowNew = true);
    // The fast YIN path announces a note before the spectral model has had its 4096 samples. The note then
    // gets a grace period in which the spectral model's silence does not switch it off again.
    void inject(int midi, float strength, std::vector<NoteEvent>& events);
    bool isOn(int pc) const { return pc >= 0 && pc < 12 && st_[pc].on; }
    void activeMidis(std::vector<int>& out) const;

private:
    struct State {
        bool  on = false;            // announced (or about to be)
        bool  pending = false;       // seen long enough, waiting for the strength to settle
        int   pendFrames = 0;
        float maxStr = 0;
        int   present = 0, absent = 0, lock = 0;
        int   grace = 0;
        int   midi = -1, lastMidi = -1;
        float hist[3] = {0, 0, 0};
    };
    Params p_;
    State  st_[12];
};


// -- fast dominant-pitch path: YIN on a short window ------------------------
// YIN (difference function, cumulative-mean normalisation, absolute threshold, parabolic refinement)
// over the newest ~32 ms. It sees a plucked note about two periods after the attack, far sooner than
// an 85 ms spectral window, but only ever reports the DOMINANT periodicity.
class YinFast {
public:
    struct Result { bool ok = false; int midi = 0; float hz = 0, clarity = 0; };
    void configure(float fs, int window = 1536, float minHz = 78.f, float maxHz = 1050.f);
    Result analyze(const float* newest);          // newest = the last `window` samples, oldest first
    int window() const { return n_; }
private:
    float fs_ = 48000.f; int n_ = 1536; int tauMin_ = 40, tauMax_ = 600;
    std::vector<float> x_, d_, cm_;
};

// The whole live chain used by the game's analyser AND the self-test: spectral multi-note model +
// YIN fast path + onset-ramp guard + note tracker.
class LivePoly {
public:
    explicit LivePoly(const PolyConfig& c = PolyConfig()) { configure(c); }
    void configure(const PolyConfig& c);
    void setSensitivity(float s) { pp_.setSensitivity(s); }
    // x = newest cfg.frame samples, oldest first. Appends note events.
    void process(const float* x, std::vector<NoteEvent>& events);
    PolyPitch& model() { return pp_; }
    const std::vector<PolyNote>& detections() const { return det_; }
    float rms() const { return pp_.lastRms(); }
    bool silent() const { return pp_.lastRms() < pp_.gate(); }
    bool useYin = true, useRamp = true;
private:
    PolyPitch pp_; YinFast yin_; NoteTracker tr_;
    std::vector<PolyNote> det_; std::vector<int> act_;
    float rmsHist_[16] = {}; int rmsPos_ = 0;
    int yinPc_ = -1, yinStable_ = 0;
};

} // namespace wr
