// InputClock.h
// Who keeps time: the live input card, not the output.
//
// When a live input runs (the Studio card input, or the guitar bus), it is the
// MASTER CLOCK: its samples go into the engine untouched (no drift correction
// on the way in), so engines, effects, takes and stems all run on the card's
// own clock and the recordings hold exactly what the card captured. The ONE
// correction happens at the very end, just before the speakers
// (CoreSynthesisBridge::render): the engine renders a little more or less
// per output block, steered by how full the input's buffer is.
//
// The input that is master publishes its buffer depth and target here once
// per pull; the bridge reads them once per block. Same audio thread for both.
#pragma once
#include <atomic>
#include <cstdint>

namespace lepp_rec {

struct InputClock {
    enum Owner { None = 0, Card = 1, Bus = 2 };
    std::atomic<int> owner{ None };          // set by the bridge each block
    std::atomic<double> depth{ 0.0 }, target{ 0.0 }, rate{ 48000.0 };   // in the input's samples
    std::atomic<uint64_t> pulls{ 0 };        // bumped by the master on every pull
    std::atomic<uint64_t> cardAlive{ 0 }, busAlive{ 0 };   // bumped by each input whenever it DELIVERED sound, master or not
    void publish(double d, double t, double r) {
        depth.store(d, std::memory_order_relaxed); target.store(t, std::memory_order_relaxed);
        rate.store(r, std::memory_order_relaxed); pulls.fetch_add(1, std::memory_order_relaxed);
    }
};
inline InputClock& inputClock() { static InputClock c; return c; }

} // namespace lepp_rec
