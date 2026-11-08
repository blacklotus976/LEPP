// GuitarStringEngine.h
// A from-scratch IMusicEngine: N independent plucked-string voices modeled as
// extended Karplus-Strong waveguides. NO amplifier / pickup yet — this is the
// BARE string signal (the "unplugged electric" metallic clang) so Part A
// (pluck/charge/decay) and Part B (live fret retune with energy carry-over)
// can be tested on their own. Part C (amp) layers on later.
//
// It consumes guitar::PlayEvent payloads via the std::any noteOn/noteOff
// overrides (see IMusicEngine). Each string is monophonic; polyphony is the sum
// of all strings. Pitch lives in the delay-line length, energy lives in the
// delay-line samples, so retuning mid-ring carries energy over for free.
#pragma once
#include "IMusicEngine.h"
#include "GuitarProtocol.h"
#include "FxPanel.h"
#include <vector>
#include <string>
#include <cstdint>
#include <mutex>
#include <atomic>

// One string's current state for a visualizer — unlike SoundFontEngine/
// VoiceManager's discrete on/off event history, a guitar string is a
// continuously-bending/retuning thing, so what's useful here is "where is
// it RIGHT NOW" per string, not a log of past events.
struct GuitarStringGraphicsState {
    double freqHz = 0.0;
    bool engaged = false; // key/fret currently held
    bool active = false;  // still audibly ringing (may be true after release, during decay)
    double openHz = 0.0;  // the open string this pitch is fretted from (0 = not known yet)
    float level = 0.0f;   // current amplitude
};



// Forward declaration
class GuitarStringEngine;

class GuitarStringPanel : public ImGuiPanel {
public:
    GuitarStringPanel(GuitarStringEngine* eng) : m_engine(eng) {}
protected:
    void onFrame(ImGuiIO&, int W, int H) override;
private:
    GuitarStringEngine* m_engine;
};

class GuitarStringEngine : public IMusicEngine {
public:
    int maxSampleRate() const override { return 48000; }   // measured: above this the strings ring on too long
    // Plain public accessor (not gated by any on/off flag here -- enabling/
    // disabling whether anyone reads this lives entirely in
    // gi::GraphicsInformationsWrapper, which is what actually polls it; see
    // GraphicsInformationsWrapper.h). Current per-string state, one entry
    // per active voice slot. Safe to call from another thread — copies out
    // under stringsMutex.
    std::vector<GuitarStringGraphicsState> graphicsStringStates() const;

    bool init(const std::map<std::string, std::string>& params) override;
    
    // Plain note path (fallback): pluck string 0 at the parsed pitch.
    bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote) override;
    void noteOff(const std::string& noteName) override;

    // Rich path: interpret a guitar::PlayEvent carried in `extra`.
    // bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote,
    //             const std::any& extra) override;
    // void noteOff(const std::string& noteName, const std::any& extra) override;
    bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote,
            const std::any& extra);
    void noteOff(const std::string& noteName, const std::any& extra);

    void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override;



        // --- IChannel overrides ---
    int getChannelCount() const override { return 1; }
    std::string getChannelName(int) const override { return "Guitar"; }
    void setChannelPreset(int, int) override {}
    int  getChannelPreset(int) const override { return 0; }
    void setChannelVolume(int, float) override {}
    float getChannelVolume(int) const override { return 1.0f; }
    void setChannelMute(int, bool) override {}
    bool getChannelMute(int) const override { return false; }



    // --- Extended note events (forward to the rich path so a guitar::PlayEvent
    //     in `extra` survives -- Runtime/bridge always call THESE overloads) ---
    bool noteOn(const std::string& noteName, float velocity, int channel,
                std::optional<double> timeToNextNote = std::nullopt,
                const std::any& extra = {}) override {
        return noteOn(noteName, timeToNextNote, extra);
    }
    void noteOff(const std::string& noteName, int channel,
                 const std::any& extra = {}) override {
        noteOff(noteName, extra);
    }

    void shutdown() override;

    



protected:
    // ─── Custom screen ──────────────────────────────────────────────────────
    bool createScreen() override;
    void destroyScreen() override;

    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;

    // ─── Channel screen (not supported) ──────────────────────────────────
    void drawCustomChannelUI() override;
    friend class GuitarStringPanel;

private:

    std::unique_ptr<GuitarStringPanel> m_panel;


    // One physical string = one resizable delay loop holding its own energy.
    struct GtString {
        std::vector<float> buf;          // delay line, sized to maxN
        int    N        = 256;           // active length (samples) = sr / freq
        int    pos      = 0;             // running index
        float  lpState  = 0.0f;          // loop low-pass state (high-harmonic damping)
        bool   engaged  = false;         // string key held → swell/charge active
        bool   active   = false;         // currently producing sound
        float  env      = 0.0f;          // cheap amplitude envelope (for auto-deactivate)
        float  openHz   = 0.0f;          // open pitch of the last pluck (for the screen)
        
        // ─── NEW: Smooth gain transition ──────────────────────────────────
        float  currentGain = 0.997f;     // Current applied gain (smoothly transitions)
        float  targetGain  = 0.997f;     // Target gain (sustain or decay)
        int    sustainCounter = 0;       // Counts how long the string has been sustained
        float  fretNoiseLevel = 0.0f;    // For fret click/contact noise
        // ─── NEW: physical accuracy ────────────────────────────────────────
        float  tunC = 0.0f, tunX = 0.0f, tunY = 0.0f;  // fractional-delay tuning allpass
        float  dispX = 0.0f, dispY = 0.0f;             // dispersion (stiffness) allpass state
    };

    void  setFreq(GtString& s, double freq);   // resize loop, preserving energy
    void  ensureString(int idx);                // grow the voice bank for panel-added strings (lock held)
    void  pluck(const guitar::PlayEvent& ev);   // inject excitation (+ re-hit damp, pinch harmonic)
    void  keepHarmonic(GtString& s, int n, float amount);   // pinch: thumb at a node of harmonic n
    void  release(int idx);                     // stop charging → natural decay
    void  retune(int idx, double freq);         // live pitch change, energy carries
    float tick(GtString& s);                    // one output sample
    inline float noise();                       // fast white noise [-1,1]
    
    // ─── NEW: Mute all strings ────────────────────────────────────────────
    void muteAll();

    static double noteNameToFreq(const std::string& name);

    std::vector<GtString> strings;
    std::vector<float> scratch;                 // maxN, preallocated: retune/pinch never allocate on the audio thread
    std::string m_plainNote[6];                 // the plain note each string plays
    int    sampleRate = 44100;
    int    maxN       = 2048;

    // ─── NEW: Thread safety ───────────────────────────────────────────────
    mutable std::mutex stringsMutex;

    // ─── Re-strike energy policy (toggled live from the fretboard UI) ──────
    //   false → every pluck is normalised to the same loudness (no build-up);
    //   true  → plucks accumulate energy but are hard-capped so they can't
    //           run away. Frets (retune) never inject energy either way.
    std::atomic<bool> cumulativeHits{false};
    static constexpr int kMaxStrings = 64;   // cap for dynamically-added strings

    // ─── String/excitation parameters (electric, bright; no body) ──────────
    float loopGain    = 0.997f;    // RELEASE decay gain (<1): how fast it dies after key-up
    float sustainGain = 0.9992f;   // HELD sustain gain (≈1): rings cleanly while the key is down
    float brightness  = 0.30f;     // loop low-pass amount (0=brightest .. <1 darker)
    float pluckLevel  = 0.5f;      // pluck excitation amplitude
    float pluckColor  = 0.5f;      // pluck-noise low-pass (0=bright/harsh .. 1=dark)
    float rehitDamp   = 0.30f;     // buffer scale on a re-strike (the fast-picking "chnk")
    float masterVol   = 0.6f;
    float softClip    = 0.8f;
    
    // ─── NEW: Physical parameters ─────────────────────────────────────────
    float pluckPosition = 0.22f;   // pick spot: distance from the BRIDGE as a fraction of the
                                   // full scale. Sets the pluck comb (which partials are missing)
                                   // and, for pinch harmonics, which harmonic squeals.
    float pinchAmount   = 0.97f;   // how completely the thumb kills non-node partials (1 = pure harmonic)
    float fretNoiseAmplitude = 0.02f; // Amplitude of fret contact noise
    float stringDamping = 0.001f;  // Frequency-dependent damping factor
    float maxSustainSeconds = 2.0f; // Max sustain time before natural decay
    float gainSmoothing = 0.01f;   // How fast gain transitions (0=instant, 1=never)
    // ─── NEW: string stiffness → inharmonic (stretched) partials, like a real
    //          wound string. 0 = ideal harmonic string (old behaviour preserved). ─
    float stiffness = 0.0f;        // 0..1
    float dispC     = 0.0f;        // dispersion allpass coefficient (derived from stiffness)

    uint32_t rng = 0x1234567u;    // xorshift state


};