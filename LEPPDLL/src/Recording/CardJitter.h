// CardJitter.h
// The sound card's input on its way to the audio thread: a lock-free ring, a
// safety margin and clock-drift correction -- what recording programs do
// between a capture device and the output clock.
//
// Why: Windows hands the captured sound over in packets (about 10 ms each),
// while the output asks for small blocks (1-5 ms). The ring must always hold
// more than one packet, or a block that comes just before the next packet
// finds it empty and a gap (a crack) goes into the take. The two devices'
// clocks also differ a little, so the ring slowly fills or empties; instead of
// throwing away or inserting sound when that happens, the reader is resampled
// by a few ppm (LiveClockBridge + DriftController) so the ring stays at its
// margin for ever.
//
// Threads: push() from the capture thread only, pull() from the audio thread
// only. init() from neither (it allocates).
#pragma once
#include "../LiveClockBridge.h"
#include "InputClock.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace lepp_rec {

class CardJitter {
public:
    static constexpr size_t kCapacity = 1u << 20;   // samples: about 10 s of stereo at 48 kHz
    static constexpr size_t kSub = 4096;            // frames converted per step

    // rate = the output's rate; inRate = the card's (0 = the same). Different
    // rates go through LiveClockBridge's converter (measured -90..-147 dB).
    void init(int rate, int inRate = 0) {
        m_rate = rate > 0 ? rate : 48000;
        m_in = inRate > 0 ? inRate : m_rate;
        const size_t inMax = (size_t)std::ceil((double)kSub * m_in / m_rate) + 256;   // input needed for kSub outputs
        m_ring.assign(kCapacity, 0.0f);
        m_inL.assign(inMax, 0.0f); m_inR.assign(inMax, 0.0f);
        m_outL.assign(kSub, 0.0f); m_outR.assign(kSub, 0.0f);
        m_bl.configure(m_in, m_rate, 12, inMax, false);
        m_br.configure(m_in, m_rate, 12, inMax, false);
        m_ctl.reset(5000.0);
        m_write.store(0); m_read.store(0); m_lost.store(0); m_underruns.store(0);
        m_period.store((size_t)m_in / 100);
        m_primed = false; m_last[0] = m_last[1] = 0.0f;
    }
    // Capture thread: the packet size the device works in (frames).
    void setPeriod(size_t frames) { if (frames > 0) m_period.store(frames); }
    // Capture thread: `in` = nullptr is a silent packet.
    void push(const float* in, size_t frames) {
        if (frames > m_maxPacket.load(std::memory_order_relaxed)) m_maxPacket.store(frames, std::memory_order_relaxed);
        const size_t n = frames * 2, w = m_write.load(std::memory_order_relaxed);
        const size_t room = kCapacity - (w - m_read.load(std::memory_order_acquire));
        if (n > room) { m_lost.fetch_add(frames); return; }
        for (size_t i = 0; i < n; ++i) m_ring[(w + i) & (kCapacity - 1)] = in ? in[i] : 0.0f;
        m_write.store(w + n, std::memory_order_release);
    }
    void flush() { m_flush.store(true); }

    // The margin kept in the ring (CARD frames): two of the device's packets,
    // plus this block. Two because a packet can arrive late by up to one packet.
    size_t target(size_t frames) const {
        const size_t p = std::max(m_period.load(std::memory_order_relaxed), std::min(m_maxPacket.load(std::memory_order_relaxed), (size_t)m_in / 20));   // one huge packet (after a stall) never sets the margin
        return 2 * p + (size_t)std::ceil((double)frames * m_in / m_rate);
    }
    int inputRate() const { return m_in; }

    // Audio thread: exactly `frames` stereo frames into `out`.
    void pull(float* out, size_t frames) {
        for (size_t at = 0; at < frames;) {
            const size_t k = std::min(frames - at, kSub);
            pullSub(out + 2 * at, k, frames);
            at += k;
        }
    }

    uint64_t lostFrames() const { return m_lost.load(); }
    uint64_t underruns() const { return m_underruns.load(); }
    double driftPpm() const { return m_ctl.ppm(); }
    double latencyFrames() const { return m_ctl.smoothedDepth() * m_rate / m_in; }   // in OUTPUT frames

private:
    void pullSub(float* out, size_t n, size_t block) {
        const size_t w = m_write.load(std::memory_order_acquire);
        size_t r = m_read.load(std::memory_order_relaxed);
        if (m_flush.exchange(false, std::memory_order_relaxed)) { r = w; m_primed = false; }
        size_t avail = (w - r) / 2;
        const size_t tgt = target(block);
        if (!m_primed) {
            if (avail < tgt + n) { silence(out, n); m_read.store(r, std::memory_order_release); return; }
            // Start exactly at the margin; what came before it is dropped once.
            const size_t drop = avail - tgt;
            r += drop * 2; avail -= drop;
            m_primed = true; m_ctl.reset(5000.0);
        }
        // Far too much waiting (the output stopped for a while): back to the margin.
        if (avail > tgt + (size_t)m_in / 4) {
            const size_t drop = avail - tgt;
            m_lost.fetch_add(drop); r += drop * 2; avail -= drop;
        }
        const double dt = (double)n / m_rate;
        double trim;
        const bool master = inputClock().owner.load(std::memory_order_relaxed) == InputClock::Card;
        if (master && m_in == m_rate) {
            // Master clock, same rate: the card's samples, copied as they are -- no
            // filter at all, so the take is bit-identical to what the card sent.
            inputClock().publish((double)avail, (double)tgt, (double)m_in);
            const size_t got = std::min(n, avail);
            if (got) inputClock().cardAlive.fetch_add(1, std::memory_order_relaxed);
            for (size_t i = 0; i < 2 * got; ++i) out[i] = m_ring[(r + i) & (kCapacity - 1)];
            r += 2 * got;
            m_read.store(r, std::memory_order_release);
            if (got) { m_last[0] = out[2 * got - 2]; m_last[1] = out[2 * got - 1]; }
            if (got < n) {
                m_underruns.fetch_add(1); m_lost.fetch_add(n - got);
                for (size_t i = got; i < n; ++i) { const float g = std::max(0.0f, 1.0f - (float)(i - got + 1) / 48.0f); out[2 * i] = m_last[0] * g; out[2 * i + 1] = m_last[1] * g; }
                m_last[0] = m_last[1] = 0.0f; m_primed = false;
            }
            return;
        }
        if (master) {
            // This card is the master clock: its samples go in untouched; the
            // output end absorbs the difference (CoreSynthesisBridge::render).
            trim = 0.0;
            inputClock().publish((double)avail, (double)tgt, (double)m_in);
        } else {
            trim = m_ctl.update((double)avail, (double)tgt, dt, (double)m_in);
        }
        m_bl.setDriftTrim(trim); m_br.setDriftTrim(trim);
        const size_t need = m_bl.inputNeededFor(n);
        const size_t take = std::min(std::min(need, avail), m_inL.size());
        for (size_t i = 0; i < take; ++i) {
            m_inL[i] = m_ring[(r + 2 * i) & (kCapacity - 1)];
            m_inR[i] = m_ring[(r + 2 * i + 1) & (kCapacity - 1)];
        }
        r += take * 2;
        m_read.store(r, std::memory_order_release);
        m_bl.feed(m_inL.data(), take); m_br.feed(m_inR.data(), take);
        const size_t got = std::min(m_bl.generate(m_outL.data(), n), m_br.generate(m_outR.data(), n));
        if (got) inputClock().cardAlive.fetch_add(1, std::memory_order_relaxed);
        for (size_t i = 0; i < got; ++i) { out[2 * i] = m_outL[i]; out[2 * i + 1] = m_outR[i]; }
        if (got > 0) { m_last[0] = out[2 * got - 2]; m_last[1] = out[2 * got - 1]; }
        if (got < n) {
            // The card fell behind anyway (the computer stalled): fade out from the
            // last sample instead of a step, wait for the margin again.
            m_underruns.fetch_add(1); m_lost.fetch_add(n - got);
            for (size_t i = got; i < n; ++i) {
                const float g = std::max(0.0f, 1.0f - (float)(i - got + 1) / 48.0f);
                out[2 * i] = m_last[0] * g; out[2 * i + 1] = m_last[1] * g;
            }
            m_last[0] = m_last[1] = 0.0f;
            m_primed = false;
        }
    }
    void silence(float* out, size_t n) { std::memset(out, 0, n * 2 * sizeof(float)); }

    std::vector<float> m_ring, m_inL, m_inR, m_outL, m_outR;
    std::atomic<size_t> m_write{0}, m_read{0}, m_period{480}, m_maxPacket{0};
    std::atomic<bool> m_flush{false};
    std::atomic<uint64_t> m_lost{0}, m_underruns{0};
    LiveClockBridge m_bl, m_br;
    DriftController m_ctl;
    bool m_primed = false;
    float m_last[2] = { 0.0f, 0.0f };
    int m_rate = 48000, m_in = 48000;
};

} // namespace lepp_rec
