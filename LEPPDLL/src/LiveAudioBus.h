// LiveAudioBus.h
// The live-input AUDIO PLANE: a single-producer / single-consumer lock-free
// ring that carries captured mono audio from an input (producer: the guitar
// input's capture thread / ASIO callback) to the engine (consumer:
// IdentityForwardEngine, on the output's render thread).
//
// THE SAMPLE-RATE CONVERTER LIVES HERE -- one fixed point in the pipeline:
//   producer pushes at the INPUT rate (whatever the sound card runs at,
//            declared with setInputRate()),
//   consumer pulls at the OUTPUT rate (the universal/system rate everything
//            from the engine onward runs at, declared with setOutputRate()).
// pull() converts in between with LiveClockBridge (band-limited, AVX2) and
// keeps the two clocks locked with DriftController. Equal rates = a plain copy
// (zero delay, zero work) until the depth proves two clocks are drifting.
// No component has to know about any of this: every input just pushes, the
// engine just pulls.
//
// Every discontinuity is crossfaded, never a hard jump:
//   - underrun        : fade to silence, wait until the safety depth is back,
//                       fade in (an elastic restart instead of stuttering)
//   - latency cap hit : skip ahead, fade back in
#pragma once
#include "LiveClockBridge.h"
#include "Recording/InputClock.h"
#include <atomic>
#include <vector>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <algorithm>

class LiveAudioBus {
public:
    static LiveAudioBus& instance() {
        static LiveAudioBus bus;
        return bus;
    }

    // Allocates the ring. Re-allocating while a producer/consumer is running is
    // a data race, so a call with the SAME capacity is a no-op (several
    // components call configure() just to "make sure the bus exists").
    void configure(size_t capacityPow2 = 1u << 17) {   // 131072 samples (~0.7 s @ 192k)
        if (buf.size() == capacityPow2) return;
        buf.assign(capacityPow2, 0.0f);
        mask = capacityPow2 - 1;
        head.store(0, std::memory_order_relaxed);
        tail.store(0, std::memory_order_relaxed);
        active.store(false, std::memory_order_relaxed);
    }

    void setActive(bool a) { active.store(a, std::memory_order_release); }
    bool isActive() const  { return active.load(std::memory_order_acquire); }

    // ── Rates (any thread; the consumer re-configures on its next pull) ──────
    void setInputRate(double hz)  { if (hz > 0 && hz != inRate.load())  { inRate.store(hz);  version.fetch_add(1); } }
    void setOutputRate(double hz) { if (hz > 0 && hz != outRate.load()) { outRate.store(hz); version.fetch_add(1); } }
    double inputRate()  const { return inRate.load(); }
    double outputRate() const { return outRate.load(); }

    // ── Converter / safety settings ──────────────────────────────────────────
    void setQuality(int q)          { if (q != quality.load()) { quality.store(q); version.fetch_add(1); } }   // 6 / 12 / 24
    void setAlwaysConvert(bool on)  { if (on != alwaysConvert.load()) { alwaysConvert.store(on); version.fetch_add(1); } }
    void setMarginMs(double ms)     { marginMs.store(std::clamp(ms, 0.0, 50.0)); }
    // Input packets kept in hand, a smooth amount from 1.0 to 4.0. 2.0 = safe (a
    // packet may arrive a whole packet late). Less = less delay, but a packet
    // arriving later than the spare amount is a dropout. Below 1.0 is impossible:
    // the input arrives a packet at a time, so one packet must always be in hand.
    void setPacketsAhead(double n)  { const double c = std::clamp(n, 1.0, 4.0); if (c > packetsAhead.load()) paEff.store(c); packetsAhead.store(c); }   // raising the knob raises what is kept at once
    double packetsAheadValue() const { return packetsAhead.load(); }       // the IN HAND knob: the most the bus will ever keep
    double packetsAheadNow() const { return paEff.load(std::memory_order_relaxed); }   // what it keeps now (adaptive: starts at the knob, falls toward 1 while the input is steady,
                                                                                         // jumps back up by 0.5 packets after a gap)
    double marginMsValue() const    { return marginMs.load(); }
    // Latency cap in INPUT samples (0 = automatic: 2x the safety depth).
    void setMaxDepth(size_t d) { maxDepth.store(d, std::memory_order_relaxed); }
    size_t maxDepthSamples() const { return maxDepth.load(std::memory_order_relaxed); }

    // An API that delivers the guitar in its OWN render callback, right before
    // it renders (ASIO full duplex), owns the bus: same clock, same rate, the
    // block is consumed microseconds later -> no safety depth, no converter.
    void setDirectProducer(bool d) { directProducer.store(d, std::memory_order_release); }
    bool hasDirectProducer() const { return directProducer.load(std::memory_order_acquire); }

    // ── Status (written by the consumer) ─────────────────────────────────────
    size_t depth() const {
        size_t h = head.load(std::memory_order_acquire);
        size_t t = tail.load(std::memory_order_acquire);
        return (h - t) & mask;
    }
    size_t capacity() const { return mask + 1; }
    size_t lastPullSize() const { return lastPull.load(std::memory_order_relaxed); }
    size_t lastPushSize() const { return lastPush.load(std::memory_order_relaxed); }
    size_t targetDepthNow() const { return target.load(std::memory_order_relaxed); }   // input samples
    int    converterMode() const { return convMode.load(std::memory_order_relaxed); } // LiveClockBridge::Mode
    int    converterTaps() const { return convTaps.load(std::memory_order_relaxed); }
    double converterLatencyMs() const { return convLatMs.load(std::memory_order_relaxed); }
    double driftPpm() const { return ppm.load(std::memory_order_relaxed); }

    uint64_t dropCount()     const { return drops.load(std::memory_order_relaxed); }      // producer: ring full
    uint64_t underrunCount() const { return underruns.load(std::memory_order_relaxed); }  // consumer: samples missing
    uint64_t underrunEvents()const { return underrunEv.load(std::memory_order_relaxed); } // ...distinct gaps
    uint64_t capSkipCount()  const { return capSkips.load(std::memory_order_relaxed); }   // consumer: latency-cap skips
    void resetStats() { drops = 0; underruns = 0; underrunEv = 0; capSkips = 0; }

    // ── producer (capture thread), samples at the INPUT rate ─────────────────
    void push(const float* data, size_t n) {
        if (buf.empty()) return;
        lastPush.store(n, std::memory_order_relaxed);
        size_t h = head.load(std::memory_order_relaxed);
        size_t t = tail.load(std::memory_order_acquire);
        size_t room = (t - h - 1) & mask;
        if (n > room) { drops.fetch_add(n - room, std::memory_order_relaxed); n = room; }
        size_t first = std::min(n, (mask + 1) - h);
        std::copy(data, data + first, &buf[h]);
        std::copy(data + first, data + n, &buf[0]);
        head.store((h + n) & mask, std::memory_order_release);
    }

    // ── consumer (render thread): exactly n samples at the OUTPUT rate ──────
    // Returns how many were real audio (the rest is a crossfade to silence).
    size_t pull(float* out, size_t n) {
        if (buf.empty() || n == 0) { std::fill(out, out + n, 0.f); return 0; }
        lastPull.store(n, std::memory_order_relaxed);
        size_t t = tail.load(std::memory_order_relaxed);
        const size_t h = head.load(std::memory_order_acquire);
        size_t avail = (h - t) & mask;

        if (directProducer.load(std::memory_order_acquire)) return pullDirect(out, n, t, avail);

        if (version.load(std::memory_order_acquire) != cfgVersion) reconfigure();

        // latency cap (input samples): skip ahead, fade back in
        const size_t marginIn = (size_t)(marginMs.load(std::memory_order_relaxed) * curIn / 1000.0);
        size_t need = bridge.inputNeededFor(n);
        adaptPackets(n, curOut);
        const size_t tgt = need + (size_t)std::lround(paEff.load(std::memory_order_relaxed) * (double)lastPush.load(std::memory_order_relaxed)) + marginIn;   // depth to keep AFTER this pull: TWO input packets (one was not enough for 10-20 ms WASAPI packets: --torture)
        target.store(tgt, std::memory_order_relaxed);
        size_t cap = maxDepth.load(std::memory_order_relaxed);
        if (cap == 0) cap = 2 * tgt + need;
        cap = std::max(cap, tgt + need + 64);
        if (avail > cap + kFade) {
            const size_t skip = avail - (tgt + need);
            t = (t + skip) & mask; avail -= skip;
            fadeGain = 0.f;                          // fade back in from here
            capSkips.fetch_add(1, std::memory_order_relaxed);
            relearn();
        }

        // elastic restart after a gap: stay silent until the safety depth is back
        if (waiting) {
            if (avail < need + tgt) {
                fadeOutSilence(out, n);
                tail.store(t, std::memory_order_release);
                return 0;
            }
            waiting = false;
            fadeGain = 0.f;
            relearn();
        }

        // feed the converter (ring may wrap: two segments) and generate n
        // Master clock at the same rate: the card's samples copied as they are
        // (bit-identical); the output end corrects the clock (InputClock.h).
        if (curIn == curOut && lepp_rec::inputClock().owner.load(std::memory_order_relaxed) == lepp_rec::InputClock::Bus) {
            const size_t keep = (size_t)std::max<long long>(0, (long long)tgt - (long long)need);
            lepp_rec::inputClock().publish((double)avail, (double)tgt, curIn);
            const size_t got = std::min(n, avail);
            if (got) lepp_rec::inputClock().busAlive.fetch_add(1, std::memory_order_relaxed);
            const size_t first = std::min(got, (mask + 1) - t);
            std::copy(&buf[t], &buf[t] + first, out);
            std::copy(&buf[0], &buf[0] + (got - first), out + first);
            tail.store((t + got) & mask, std::memory_order_release);
            if (fadeGain < 1.f) for (size_t i = 0; i < got; ++i) { fadeGain = std::min(1.f, fadeGain + kStep); out[i] *= fadeGain; }
            if (got) lastSample = out[got - 1];
            (void)keep;
            if (got < n) { underruns.fetch_add(n - got); underrunEv.fetch_add(1); fadeOutSilence(out + got, n - got); waiting = true; gapSeen(); }
            convMode.store((int)LiveClockBridge::Mode::Bypass, std::memory_order_relaxed);
            ppm.store(0.0, std::memory_order_relaxed);
            return got;
        }
        const size_t take = std::min(need, avail);
        if (take) {
            const size_t first = std::min(take, (mask + 1) - t);
            bridge.feed(&buf[t], first);
            if (take > first) bridge.feed(&buf[0], take - first);
            t = (t + take) & mask; avail -= take;
        }
        const size_t got = bridge.generate(out, n);
        if (got) lepp_rec::inputClock().busAlive.fetch_add(1, std::memory_order_relaxed);
        tail.store(t, std::memory_order_release);

        if (fadeGain < 1.f) {
            for (size_t i = 0; i < got; ++i) { fadeGain = std::min(1.f, fadeGain + kStep); out[i] *= fadeGain; }
        }
        if (got) lastSample = out[got - 1];
        if (got < n) {                               // underrun: fade the rest, then wait for depth
            underruns.fetch_add(n - got, std::memory_order_relaxed);
            underrunEv.fetch_add(1, std::memory_order_relaxed);
            fadeOutSilence(out + got, n - got);
            waiting = true; gapSeen();
            return got;
        }

        // clock drift: hold the remaining depth at the target
        const double dt = (double)n / curOut;
        const bool master = lepp_rec::inputClock().owner.load(std::memory_order_relaxed) == lepp_rec::InputClock::Bus;
        if (master) lepp_rec::inputClock().publish((double)avail, (double)tgt, curIn);   // the output end corrects, not us
        const double trim = master ? 0.0 : drift.update((double)avail, (double)tgt, dt, curIn);
        runSeconds += dt;
        if (bridge.mode() == LiveClockBridge::Mode::Bypass) {
            if (!alwaysConvert.load(std::memory_order_relaxed) && runSeconds > learnAt) {
                if (baseline < 0.0) baseline = drift.smoothedDepth();
                else if (std::fabs(drift.smoothedDepth() - baseline) > 0.0002 * curIn) {   // walked 0.2 ms: two clocks (1 ms was as big as the margin: it ran dry first)
                    bridge.engageDrift();
                    convLatMs.store(bridge.latencyMs(), std::memory_order_relaxed);
                }
            }
        } else {
            bridge.setDriftTrim(trim);
        }
        convMode.store((int)bridge.mode(), std::memory_order_relaxed);
        ppm.store(bridge.mode() == LiveClockBridge::Mode::Bypass ? 0.0 : bridge.trim() * 1e6, std::memory_order_relaxed);
        return got;
    }

    // Display-only tap: the most-recent `n` INPUT-rate samples ending at the
    // write head, WITHOUT consuming them (visuals never steal audio).
    size_t peekLatest(float* out, size_t n) {
        size_t cap = mask + 1;
        if (buf.empty()) { std::fill(out, out + n, 0.f); return 0; }
        if (n > cap) n = cap;
        size_t h = head.load(std::memory_order_acquire);
        for (size_t i = 0; i < n; ++i) out[i] = buf[(h - n + i) & mask];
        return n;
    }

private:
    static constexpr size_t kFade = 64;
    static constexpr float  kStep = 1.0f / (float)kFade;
    static constexpr size_t kMaxPull = 8192;   // largest block any output API asks for

    LiveAudioBus() { configure(); }

    // Same callback, same clock, same rate: whatever was just pushed is pulled.
    size_t pullDirect(float* out, size_t n, size_t t, size_t avail) {
        const size_t got = std::min(n, avail);
        const size_t first = std::min(got, (mask + 1) - t);
        std::copy(&buf[t], &buf[t] + first, out);
        std::copy(&buf[0], &buf[0] + (got - first), out + first);
        tail.store((t + got) & mask, std::memory_order_release);
        if (fadeGain < 1.f) for (size_t i = 0; i < got; ++i) { fadeGain = std::min(1.f, fadeGain + kStep); out[i] *= fadeGain; }
        if (got) lastSample = out[got - 1];
        if (got < n) { underruns.fetch_add(n - got); underrunEv.fetch_add(1); fadeOutSilence(out + got, n - got); }
        convMode.store((int)LiveClockBridge::Mode::Bypass, std::memory_order_relaxed);
        return got;
    }

    // Consumer thread only. Builds the converter tables (allocates): runs only
    // when a rate / quality setting changed, i.e. when streams are (re)started.
    void reconfigure() {
        cfgVersion = version.load(std::memory_order_acquire);
        curIn  = inRate.load();
        curOut = outRate.load();
        const double step = curIn / curOut;
        // Never start as a plain copy: switching from the copy to the drift filter
        // later costs taps/2 samples at once -- a gap (measured in --torture). The
        // filter from the start costs ~0.13 ms of delay and never switches.
        bridge.configure(curIn, curOut, quality.load(), (size_t)(kMaxPull * step) + 4096, false);
        drift.reset(5000.0);   // 500 was too little: a Realtek output measured 1300 ppm faster than the UGM -> gaps
        convMode.store((int)bridge.mode(), std::memory_order_relaxed);
        convTaps.store(bridge.taps(), std::memory_order_relaxed);
        convLatMs.store(bridge.latencyMs(), std::memory_order_relaxed);
        runSeconds = 0.0;
        waiting = true;                              // start by building the safety depth
        relearn();
    }

    void relearn() { baseline = -1.0; learnAt = runSeconds + 3.0; }   // after the 2x0.3 s smoothing settles

    void fadeOutSilence(float* out, size_t n) {
        for (size_t i = 0; i < n; ++i) { fadeGain = std::max(0.f, fadeGain - kStep); out[i] = lastSample * fadeGain; }
        if (fadeGain <= 0.f) lastSample = 0.f;
    }

    std::vector<float> buf;
    size_t mask = 0;
    std::atomic<size_t> head{0}, tail{0};
    std::atomic<bool> active{false};
    std::atomic<bool> directProducer{false};
    std::atomic<size_t> lastPull{0}, lastPush{0}, maxDepth{0}, target{0};
    std::atomic<uint64_t> drops{0}, underruns{0}, underrunEv{0}, capSkips{0};

    // settings (any thread) -> consumer
    std::atomic<double> inRate{48000.0}, outRate{48000.0}, marginMs{1.0};
    std::atomic<int>    quality{12};
    std::atomic<bool>   alwaysConvert{false};
    std::atomic<double> packetsAhead{2.0};
    std::atomic<uint64_t> version{1};

    // status (consumer -> UI)
    std::atomic<int>    convMode{0}, convTaps{0};
    std::atomic<double> convLatMs{0.0}, ppm{0.0};

    // consumer-thread-only state
    uint64_t        cfgVersion = 0;
    double          curIn = 48000.0, curOut = 48000.0;
    LiveClockBridge bridge;
    DriftController drift;
    double runSeconds = 0.0, baseline = -1.0, learnAt = 3.0;
    bool   waiting = true;
    // ADAPTIVE DEPTH. Two packets in hand was the safe worst case (a packet may arrive a whole packet late), and it is 6 ms of delay with 3 ms packets. A steady input
    // needs one. So: the depth starts at the knob, creeps down 0.1 packet every 4 s without a gap (to 1.0), and a gap puts back 0.5 packet (to the knob) and
    // holds it for 30 s. The knob stays the ceiling, so 1.0 there still means "always the floor".
    std::atomic<double> paEff{2.0}; double paQuiet = 0.0, paHold = 0.0;
    void gapSeen() { if (runSeconds < 2.0) return;   /* the first fill is not a gap */ const double top = packetsAhead.load(std::memory_order_relaxed); paEff.store(std::min(top, paEff.load(std::memory_order_relaxed) + 0.5), std::memory_order_relaxed); paQuiet = 0.0; paHold = 15.0; }
    void adaptPackets(size_t n, double outRate) {
        const double top = packetsAhead.load(std::memory_order_relaxed), dt = (double)n / std::max(1.0, outRate); double cur = paEff.load(std::memory_order_relaxed);
        if (cur > top) cur = top;
        if (paHold > 0.0) paHold -= dt;
        else { paQuiet += dt; if (paQuiet >= 2.0) { paQuiet = 0.0; cur = std::max(1.25, cur - 0.05); } }
        paEff.store(cur, std::memory_order_relaxed);
    }
    float  fadeGain = 0.f, lastSample = 0.f;
};
