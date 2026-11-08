// TestToneEngine.h -- a steady test tone at one frequency (440 Hz by default).
//
// A built-in engine for testing effects (the HotStuff mouth, the amp...): a
// constant, known input instead of whatever a keyboard or guitar happens to
// play. Its window has PLAY / STOP, the frequency (typed, slider or presets),
// the waveform and the level. Keys still work: a note plays that note's pitch
// until it is released.
//
// Waveforms: saw (default -- every harmonic present, so a filter's resonances
// show clearly; band-limited with polyBLEP, no aliasing), square (odd
// harmonics), sine (a single harmonic: a filter only scales it).
#pragma once
#include "IMusicEngine.h"
#include <atomic>
#include <string>
#include "FxPanel.h"

class TestToneEngine : public IMusicEngine {
public:
    bool init(const std::map<std::string, std::string>& params) override;
    bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote) override;
    void noteOff(const std::string& noteName) override;
    void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override;
    void shutdown() override { m_play.store(false); }
    void drawCustomUI() override;
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;


    // One channel, no presets: the tone is the whole engine.
    int getChannelCount() const override { return 1; }
    std::string getChannelName(int) const override { return "Test tone"; }
    void setChannelPreset(int, int) override {}
    int getChannelPreset(int) const override { return 0; }
    void setChannelVolume(int, float vol) override { m_level.store(vol < 0.f ? 0.f : vol > 1.f ? 1.f : vol); }
    float getChannelVolume(int) const override { return m_level.load(); }
    void setChannelMute(int, bool mute) override { if (mute) m_play.store(false); }
    bool getChannelMute(int) const override { return false; }

    enum Wave { Saw = 0, Square = 1, Sine = 2 };

private:
    static double noteToHz(const std::string& name);    // "A4", "C#3", "note_D#3" -> Hz (0 if not a note)
    std::atomic<bool>  m_play{false};                   // the PLAY button
    std::atomic<float> m_freq{440.f};                   // Hz (PLAY)
    std::atomic<float> m_noteHz{0.f};                   // a held key (0 = none): overrides PLAY's pitch
    std::atomic<int>   m_wave{Saw};
    std::atomic<float> m_level{0.3f};                   // 0..1 peak
    std::string m_heldNote;                             // UI/input thread only
    int    m_rate = 48000;
    // audio thread
    double m_phase = 0.0;
    float  m_gain = 0.f;                                // de-clicked level (5 ms ramp)
    float  m_hz = 440.f;                                // glided frequency
};
