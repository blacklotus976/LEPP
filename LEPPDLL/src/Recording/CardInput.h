// CardInput.h
// Whatever comes through the sound card, on its way into a take. A WASAPI
// shared-mode stream (a capture endpoint, or what the computer is playing)
// fills a lock-free ring on its own thread; the audio thread pulls one block at
// a time, runs the input effects and hands it to the take. Windows converts the
// card's format to the output rate.
#pragma once
#include "Studio.h"
#include "CardJitter.h"
#include <string>
#include <vector>

namespace lepp_rec {

class CardInput {
public:
    struct Device { std::string name, id; };   // id "loopback" = what the computer is playing
    static std::vector<Device> list();

    CardInput() = default;
    ~CardInput() { close(); }
    CardInput(const CardInput&) = delete;
    CardInput& operator=(const CardInput&) = delete;

    bool open(const Device& device, int sampleRate, std::string& err);
    void close();
    bool isOpen() const { return m_running.load(); }
    const std::string& deviceName() const { return m_device.name; }
    const Device& device() const { return m_device; }
    int rate() const { return m_rate; }
    uint64_t lostFrames() const { return m_jit.lostFrames(); }
    uint64_t underruns() const { return m_jit.underruns(); }
    double bufferMs() const { return m_jit.latencyFrames() * 1000.0 / m_rate; }   // the safety margin: takes are moved back by it
    double driftPpm() const { return m_jit.driftPpm(); }

    // Audio thread: exactly `frames` stereo frames, silence if the card is behind.
    void pull(float* out, size_t frames);
    void flush() { m_jit.flush(); }           // UI: drop what waited, the next pull is fresh

    std::atomic<float> gain{1.0f};
    std::atomic<float> latencyMs{0.0f};        // how late the input arrives; takes are put back in time
    std::atomic<bool> rawMode{false};          // this card gave its signal without Windows' processing
    std::atomic<bool> exclusiveMode{false};    // LEPP owns the card's input at its own rate (nothing of Windows in between)
    std::atomic<int>  captureRate{0};          // the rate the card actually records at
    // Before open(): the rate to record at (0 = the output's) and whether to try
    // exclusive first. A refused rate falls back to shared + LEPP's converter.
    void setCardRate(int hz) { m_cardRate = hz; }
    int  cardRate() const { return m_cardRate; }
    void setTryExclusive(bool on) { m_tryExclusive = on; }
    void setFormat(int f) { m_format = f; }        // 0 auto, 1 f32, 2 i32, 3 i24-in-32, 4 i24, 5 i16
    int  format() const { return m_format; }
    std::atomic<int> openedBits{0};
    std::atomic<bool> openedFloat{false};
    std::atomic<bool> monitor{false};          // hear it (off by default: a mic near speakers howls)
    std::atomic<float> peakL{0.0f}, peakR{0.0f};
    FxChain fx;

private:
    void loop();
    CardJitter m_jit;   // the ring, its safety margin and the clock-drift correction
    std::atomic<bool> m_running{false}, m_keep{false};
    std::thread m_thread;
    Device m_device;
    int m_rate = 48000;
    int m_cardRate = 0;
    bool m_tryExclusive = true;
    int m_format = 0;
    std::string m_openError;
    std::atomic<int> m_openState{0};   // 1 running, -1 failed
};

} // namespace lepp_rec
