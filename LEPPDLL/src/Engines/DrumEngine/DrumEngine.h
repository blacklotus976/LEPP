// DrumEngine.h
// A from-scratch IMusicEngine: physically-modeled drums by MODAL SYNTHESIS.
//
// A drum head is a circular MEMBRANE, whose vibration modes are the zeros of
// Bessel functions — so, unlike a string, its partials are INHARMONIC (that's why
// drums sound "un-pitched"). We synthesise each mode as a decaying complex
// resonator (one complex multiply/sample) and sum them. Geometry sets everything:
//
//   • radius (= width/2)  → membrane pitch: bigger radius = lower  (f ∝ 1/radius)
//   • height (shell depth)→ the air-cavity "body"/boom + how long it rings
//   • material            → wave speed (pitch), damping (decay), brightness
//   • shape               → how inharmonic/stretched the mode ratios are
//
// e.g. radius 5 + height 10 = a big, boomy marching bass drum; radius 5 + height 1
// = a thin, tight playing drum. Each drum is bound to a KEY (note name); playing
// that key STRIKES it. Configure/create drums live in the DrumPanel.
#pragma once
#include "IMusicEngine.h"
#include "FxPanel.h"
#include "AmpDsp.h"
#include <Windows.h>
#include <vector>
#include <string>
#include <mutex>
#include <atomic>
#include <memory>
#include <unordered_set>
#include <cstdint>

class DrumPanel;

#include "ENGINES_PARAMS.h"
class DrumEngine : public IMusicEngine {
public:
    int fixedSampleRate() const override { return SAMPLE_RATE; }   // tuning and envelopes use the constant

    DrumEngine();
    ~DrumEngine() override;


    bool init(const std::map<std::string, std::string>& params) override;


    bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote) override;
    void noteOff(const std::string& noteName) override;

    // --- Extended note events (ignore channel/velocity, forward to plain noteOn) ---
    bool noteOn(const std::string& noteName, float velocity, int channel,
                std::optional<double> timeToNextNote = std::nullopt,
                const std::any& extra = {}) override {
        return noteOn(noteName, timeToNextNote);   // velocity and channel ignored
    }
    void noteOff(const std::string& noteName, int channel,
                 const std::any& extra = {}) override {
        noteOff(noteName);
    }

    void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override;
    void shutdown() override;

    // ── Modal drum ────────────────────────────────────────────────────────────
    struct Mode { float cr=0, ci=0, wr=0, wi=0, gain=0; };  // complex resonator
    static constexpr int kNumMaterials = 10;

    struct Drum {
        std::string key = "C3";     // note name (MIDI/keyboard-note trigger)
        int   vk       = -1;        // bound raw keyboard key (VK code), -1 = none
        float radius   = 5.0f;      // 1..12  (width/2)
        float height   = 5.0f;      // 0..12  (shell depth; 0 = flat 2-D plate / cymbal)
        float material = 0.0f;      // 0..kNumMaterials-1 (see materialName)
        float shape    = 0.0f;      // 0 pure circle .. 1 stretched/metallic
        float decayMul = 1.0f;      // extra decay scaler (0.2..3)
        std::vector<Mode> modes;
        float  fundHz  = 0.0f;      // membrane fundamental (for the pitch label)
        // strike attack transient (stick click)
        float  attackEnv = 0.0f;
        Biquad attackBP;
        float  vizEnv = 0.0f;       // display-only: 1 on strike, decays — drives the panel animation
        // ── Thin-plate / cymbal / hi-hat regime (height → 0) ──────────────────
        float  plateness  = 0.0f;   // 0 = hollow drum … 1 = flat 2-D metal plate
        float  noiseEnv   = 0.0f;   // "chhhh / fsss" shimmer envelope (set on strike)
        float  noiseDec   = 0.999f; // per-sample decay of the shimmer
        float  noiseLevel = 0.0f;   // shimmer amount (0 for real hollow drums)
        Biquad noiseBP;             // high-pass on white noise → the metallic hiss
    };

    // ── Panel access (thread-safe) ─────────────────────────────────────────────
    struct DrumInfo { std::string key; int vk; float radius, height, material, shape, decayMul, fundHz, vizEnv; };
    std::vector<DrumInfo> snapshot() const;
    void setGeometry(int idx, float radius, float height, float material, float shape, float decayMul);
    void addDrum();
    void removeDrum(int idx);
    void hit(int idx, float vel = 0.9f);          // test-strike from the panel
    void beginBind(int idx);                      // capture the next key press for drum idx
    int  bindTarget() const { return m_bindTarget.load(); }  // >=0 while listening
    static const char* materialName(int m);
    static std::string vkName(int vk);            // readable name of a bound key
    void handleKey(int vk, bool down);            // from the low-level hook


    // --- IChannel overrides ---
    int getChannelCount() const override { return 1; }
    std::string getChannelName(int) const override { return "Drum Kit"; }
    void setChannelPreset(int, int) override {}
    int  getChannelPreset(int) const override { return 0; }
    void setChannelVolume(int, float) override {}
    float getChannelVolume(int) const override { return 1.0f; }
    void setChannelMute(int, bool) override {}
    bool getChannelMute(int) const override { return false; }


    void toggleChannelMessage() { m_showChannelMessage = !m_showChannelMessage; }
    bool isChannelMessageShown() const { return m_showChannelMessage; }

protected:
    bool createScreen() override;
    void destroyScreen() override;
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;


private:
    int   sr = 44100;
    float masterVol = 0.7f;
    float softClip  = 0.7f;
    uint32_t rng = 0x51ed2701u;


    bool m_showChannelMessage = false;

    std::vector<Drum> drums;
    mutable std::mutex mx;

    // ── Low-level keyboard hook: bound keys strike drums (like the guitar) ─────
    HHOOK m_hook = nullptr;
    std::atomic<int> m_bindTarget{-1};     // >=0 → next key press binds to this drum
    std::unordered_set<DWORD> m_pressed;   // ignore OS auto-repeat
    void startHook();
    void stopHook();

    void  rebuild(Drum& d);
    void  strike(Drum& d, float vel);
    inline float noise();
    static std::string stripPrefix(const std::string& n);
    static int nextKeyMidi(int idx);


    std::unique_ptr<DrumPanel>  m_panel;

    friend LRESULT CALLBACK DrumKeyboardProc(int, WPARAM, LPARAM);
};


