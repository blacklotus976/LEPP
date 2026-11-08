// CardInput.h
// Whatever comes through the sound card, on its way into a take. A WASAPI
// shared-mode stream (a capture endpoint, or what the computer is playing)
// fills a lock-free ring on its own thread; the audio thread pulls one block at
// a time, runs the input effects and hands it to the take. Windows converts the
// card's format to the output rate.
#pragma once
#include "Studio.h"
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
    uint64_t lostFrames() const { return m_lost.load(); }

    // Audio thread: exactly `frames` stereo frames, silence if the card is behind.
    void pull(float* out, size_t frames);
    void flush() { m_flush.store(true); }     // UI: drop what waited, the next pull is fresh

    std::atomic<float> gain{1.0f};
    std::atomic<float> latencyMs{0.0f};        // how late the input arrives; takes are put back in time
    std::atomic<bool> rawMode{false};          // this card gave its signal without Windows' processing
    std::atomic<bool> monitor{false};          // hear it (off by default: a mic near speakers howls)
    std::atomic<float> peakL{0.0f}, peakR{0.0f};
    FxChain fx;

private:
    void loop();
    static constexpr size_t kCapacity = 1u << 19;   // samples: about 5 s of stereo at 48 kHz
    std::vector<float> m_ring;
    std::atomic<size_t> m_write{0}, m_read{0};
    std::atomic<bool> m_running{false}, m_keep{false}, m_flush{false};
    std::atomic<uint64_t> m_lost{0};
    bool m_primed = false;
    std::thread m_thread;
    Device m_device;
    int m_rate = 48000;
    std::string m_openError;
    std::atomic<int> m_openState{0};   // 1 running, -1 failed
};

} // namespace lepp_rec
