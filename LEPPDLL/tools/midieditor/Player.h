// Player.h -- plays the song on its own thread, never tied to the drawing. The
// song is compiled once per edit into a time-sorted list, so a frame costs nothing
// and a long, dense song plays exactly like a short one.
#pragma once
#include "Doc.h"
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace med {

struct RouteInfo { int group, channels; };

struct Compiled {
    struct Ev { double sec; uint16_t layer; uint8_t pitch, vel; bool on; };
    struct Span { double start, end; uint16_t layer; uint8_t pitch, vel; };
    std::vector<Ev> events;
    std::vector<Span> spans;     // by start: what is already sounding when you start mid-note
    double maxSpan = 0.0, lengthSec = 0.0;
    std::vector<int> routeOfLayer;
    struct R { int group, channel; };
    std::vector<R> routes;
};
std::shared_ptr<Compiled> compileSong(const Doc& doc, const std::vector<RouteInfo>& available);

class Player {
public:
    using Sink = std::function<void(int group, int channel, int pitch, float vel)>;   // vel <= 0: off
    static constexpr int kMaxLayers = 1024;

    void start(Sink sink);
    void stop();
    void setSong(std::shared_ptr<Compiled> song);    // keeps playing from the same place
    void play();
    void pause();
    void seek(double sec);
    bool playing() const { return m_playing.load(); }
    double positionSec() const { return m_pos.load(); }
    void setSpeed(double s) { m_speed.store(s); }
    double speed() const { return m_speed.load(); }
    void setLayerLive(int layer, bool audible, float gain);
    bool layerSounding(int layer) const { return layer >= 0 && layer < kMaxLayers && m_activity[layer].load(std::memory_order_relaxed) > 0; }

private:
    void run();
    struct Sounding { uint16_t layer; int route; uint8_t pitch; };
    void noteOn(const Compiled& c, int layer, int pitch, int vel);
    void noteOff(const Compiled& c, int layer, int pitch);
    void silenceLayer(const Compiled& c, int layer);
    void chase(const Compiled& c, double sec, int onlyLayer);
    void allOff(const Compiled& c);

    Sink m_sink;
    std::thread m_thread;
    std::atomic<bool> m_run{false}, m_playing{false};
    std::atomic<double> m_pos{0.0}, m_speed{1.0}, m_seek{-1.0};
    std::mutex m_songMutex;
    std::shared_ptr<Compiled> m_pending;
    std::atomic<bool> m_hasPending{false}, m_wantStop{false}, m_wantStart{false};
    std::atomic<uint32_t> m_live[kMaxLayers];        // 0 = silent, else gain * 1000 + 1
    std::atomic<int> m_activity[kMaxLayers];
    std::vector<Sounding> m_sounding;
    std::vector<int> m_count;                        // route * 128 + pitch -> notes holding it
};

} // namespace med
