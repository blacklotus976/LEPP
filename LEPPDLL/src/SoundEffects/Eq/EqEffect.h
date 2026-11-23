// EqEffect.h
// Stand-alone stereo equalizer -- the graphic EQ that used to live inside the
// amp, now its own ISoundEffect so it can sit BEFORE the amp (shape what hits
// the preamp: tighten lows before distortion) and/or AFTER it (studio polish).
//
//   in -> high-pass (off/20..400 Hz, 24 dB/oct) -> HUM notches (off / 50 / 60 Hz
//      and its harmonics, each ~3 Hz wide) -> 10 constant-Q peaking bands
//      (31 Hz .. 16 kHz, +-15 dB) -> low-pass (off/2..20 kHz) -> output gain -> out
//
// Bands at exactly 0 dB are skipped (bit-identical bypass, zero CPU). Knob
// moves rebuild coefficients on the audio thread via try_lock (never blocks),
// keeping filter state so a move never clicks. Screen: lepp_fxui.exe "eq".
#pragma once
#include "ISoundEffect.h"
#include "AmpDsp.h"
#include "FxUiHost.h"
#include <array>
#include <atomic>
#include <mutex>
#include <vector>

class EqEffect : public ISoundEffect {
public:
    static constexpr int kBands = 10;
    static constexpr float kFreqs[kBands] = { 31.f, 62.f, 125.f, 250.f, 500.f, 1000.f, 2000.f, 4000.f, 8000.f, 16000.f };

    EqEffect() = default;
    ~EqEffect() override { m_ui.close(); }

    bool init(const std::map<std::string, std::string>& params, int sampleRate) override;
    bool init(const std::map<std::string, std::string>& params) override { return init(params, 48000); }
    void process(float* buffer, size_t frameCount) override;
    void reset() override;
    const char* name() const override { return "eq"; }
    std::map<std::string, std::string> currentSettings() const override;

    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    void drawCustomUI() override;
    void drawCustomUIInner();
    std::string m_eqPendingLoad, m_eqPendingDelete;

    // Magnitude response in dB at `hz` for the current settings (UI curve).
    float responseDb(double hz) const;

private:
    void rebuild();                         // audio thread (or init), under m_uiMutex

    double m_sr = 48000.0;
    // Settings (UI writes these under m_uiMutex, then sets m_dirty).
    std::array<float, kBands> m_gainDb{};   // -15..+15
    float m_q = 1.41f;                      // ~1 octave per band
    float m_hpHz = 0.f;                     // 0 = off
    float m_lpHz = 0.f;                     // 0 = off
    float m_outDb = 0.f;
    float m_on = 1.f;                       // 0 = whole EQ bypassed
    float m_humSel = 0.f;                   // HUM: 0 off, 1 = 50 Hz mains, 2 = 60 Hz mains
    float m_humHarm = 6.f;                  // how many multiples of it to remove (1..10)
    static constexpr int kMaxHum = 10;
    Biquad m_notchL[kMaxHum], m_notchR[kMaxHum];
    int m_notchN = 0, m_notchWasN = 0;
    float m_onMix = 1.f;                    // what is heard: 0 dry .. 1 EQ, follows m_on over 12 ms
    std::vector<float> m_dry;
    bool m_inFade = false;                  // the fade runs the EQ once inside itself               // the dry copy while it fades
    // presets (UI thread)
public:
    void applySettings(const std::map<std::string, std::string>& s);
private:
    std::string m_presetStatus, m_presetName;
    bool m_presetsDirty = true;
    std::atomic<bool> m_frozen{false};       // FREEZE: every knob locked except ON

    // Audio state
    std::array<Biquad, kBands> m_bandL, m_bandR;
    Biquad m_hpL[2], m_hpR[2], m_lpL, m_lpR;
    uint32_t m_active = 0;                  // bit i = band i not at 0 dB
    bool m_hpWasOn = false, m_lpWasOn = false;
    float m_outGain = 1.f;
    Smooth m_outSmooth;

    std::mutex m_uiMutex;
    std::atomic<bool> m_dirty{false};
    float m_meterIn = 0.f, m_meterOut = 0.f, m_meterDecay = 0.999f;

    FxUiHost m_ui;
};
