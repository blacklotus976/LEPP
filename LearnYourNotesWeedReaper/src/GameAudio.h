// GameAudio.h -- the game's OWN audio output: metronome, cues, and demo plucks.
//
// It opens its own PortAudio stream (WASAPI shared when available) so none of
// this goes through the LEPP engine: the click can never delay a note, and a
// note can never jitter the click. The metronome is scheduled against the
// device's DAC clock (the time the sample is actually HEARD), so the game can
// judge "on the beat" against what the player really hears.
//
// Everything here is control-thread -> audio-thread via a lock-free ring.
// If no stream can be opened the object stays usable and silent (isOpen()
// is false); the game then just shows the beat visually.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <string>

namespace wr {

class GameAudio {
public:
    GameAudio();
    ~GameAudio();
    GameAudio(const GameAudio&) = delete;
    GameAudio& operator=(const GameAudio&) = delete;

    bool open();
    void close();
    bool isOpen() const { return stream_ != nullptr; }
    int  sampleRate() const { return (int)fs_; }
    double outputLatency() const { return outLat_; }
    const std::string& lastError() const { return err_; }

    // Metronome: beat 0 is HEARD at `startAtSteady` (steadyNow() seconds), then
    // every 60/bpm seconds. Accent on every 4th beat.
    void metronomeStart(double bpm, double startAtSteady);
    void metronomeStop();
    void setAudible(bool audible);
    void setVolume(float v);                          // master 0..1

    void pluck(int midi, float vel, double durSec, double delaySec = 0.0);
    void tick(bool accent);                           // countdown / UI blip
    void chime();
    void buzz();

    static double steadyNow();                        // seconds, same clock the GraphicsInfo cache stamps with

    // Audio-thread entry (called by the PortAudio callback in GameAudio.cpp).
    int render(float* out, unsigned long frames, const void* timeInfo);

private:
    enum class Cmd : uint8_t { MetroStart, MetroStop, Audible, Volume, Pluck, Blip, Chime, Buzz };
    struct Msg { Cmd cmd = Cmd::Blip; double a = 0, b = 0, c = 0; int i = 0; };
    void push(const Msg& m);

    // ── audio-thread state ──
    struct Pluck {
        bool active = false; int n = 0, pos = 0; float buf[4096]; float lp = 0, gain = 0, decay = 0.997f;
        int samplesLeft = 0, delayLeft = 0; bool released = false;
    };
    struct OneShot {
        bool active = false; float f0 = 0, f1 = 0, phase = 0, gain = 0, attack = 0.004f; int len = 0, age = 0, delay = 0; int shape = 0;
    };
    void startOneShot(float f0, float f1, float sec, float gain, float delaySec, int shape);
    void startPluck(int midi, float vel, double dur, double delay);

    static constexpr int kPlucks = 12, kOneShots = 24, kRing = 256;
    std::array<Msg, kRing> ring_;
    std::atomic<uint32_t> w_{0}, r_{0};
    Pluck plucks_[kPlucks];
    OneShot shots_[kOneShots];
    bool   metroOn_ = false, audible_ = true;
    double metroPeriod_ = 0.5, nextBeat_ = 0; int beatNo_ = 0;
    float  clickEnv_ = 0, clickPhase_ = 0, clickFreq_ = 0, vol_ = 0.8f;
    double clockOff_ = 0; bool clockInit_ = false;
    uint32_t rng_ = 22222u;

    void*  stream_ = nullptr;
    bool   paInit_ = false;
    double fs_ = 48000.0, outLat_ = 0.0;
    std::string err_;
};

} // namespace wr
