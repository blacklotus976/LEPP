// RateIsland.h
// Run a piece of processing (a sound effect, a VST3) at ITS OWN sample rate
// inside a chain that runs at another: the chain's audio is converted to the
// inner rate, processed there, and converted back -- with the engine's own
// converter (LiveClockBridge: band-limited, measured -90 dB or better, any rate
// pair). Both sides share one clock, so the ratio is fixed: no drift logic.
//
// Delay: the two filters plus a small cushion that absorbs the +-1 frame the
// fixed ratio produces per block. Constant, reported by latencyFrames().
//
// Real-time: init() allocates everything; process() never allocates or locks.
#pragma once
#include "../LiveClockBridge.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <vector>

namespace lepp_rec {

class RateIsland {
public:
    // outer = the chain's rate, inner = the rate the processing needs.
    // maxBlock = the largest block process() will be given (outer frames).
    // quality: zero crossings per side (LiveClockBridge). 12 = live use (half the delay
    // of 24, measured -70 dB or better through both conversions); 24 = best.
    void init(int outer, int inner, size_t maxBlock, int quality = 12) {
        m_outer = std::max(1, outer); m_inner = std::max(1, inner);
        m_max = std::max<size_t>(maxBlock, 64);
        const size_t innerMax = (size_t)std::ceil((double)m_max * m_inner / m_outer) + 64;
        for (auto* b : { &m_dnL, &m_dnR }) b->configure(m_outer, m_inner, quality, m_max, false);
        for (auto* b : { &m_upL, &m_upR }) b->configure(m_inner, m_outer, quality, innerMax, false);
        m_inL.assign(m_max, 0.0f); m_inR.assign(m_max, 0.0f);
        m_midL.assign(m_dnL.maxOut(m_max) + 16, 0.0f); m_midR.assign(m_midL.size(), 0.0f);
        m_mid.assign(2 * m_midL.size(), 0.0f);
        m_upOutL.assign(m_upL.maxOut(m_midL.size()) + 16, 0.0f); m_upOutR.assign(m_upOutL.size(), 0.0f);
        // the output FIFO: a cushion of silence so a block that comes out 1-2 frames
        // short never runs dry; then it stays at that depth (fixed ratio).
        m_cushion = 4;   // a fixed ratio gives +-1 frame per block: 4 frames of cushion never run dry (tested)
        m_fifo.assign(2 * (m_max * 2 + m_upOutL.size() + 256), 0.0f);
        m_rd = 0; m_wr = 2 * m_cushion;   // m_cushion frames of silence in hand
        std::fill(m_fifo.begin(), m_fifo.end(), 0.0f);
        m_starved = 0;
    }
    int outerRate() const { return m_outer; }
    int innerRate() const { return m_inner; }
    bool converting() const { return m_outer != m_inner; }
    double latencyFrames() const {   // in outer frames
        return m_dnL.latencySamplesIn() + m_upL.latencySamplesIn() * m_outer / m_inner + m_cushion;
    }
    uint64_t starved() const { return m_starved; }

    // In place on interleaved stereo `buf` (outer rate). `inner(buf, frames)`
    // processes interleaved stereo at the inner rate, in place.
    template <class F>
    void process(float* buf, size_t n, F&& inner) {
        for (size_t at = 0; at < n;) {
            const size_t k = std::min(n - at, m_max);
            block(buf + 2 * at, k, inner);
            at += k;
        }
    }

private:
    template <class F>
    void block(float* buf, size_t n, F& inner) {
        for (size_t i = 0; i < n; ++i) { m_inL[i] = buf[2 * i]; m_inR[i] = buf[2 * i + 1]; }
        const size_t m = std::min(m_dnL.process(m_inL.data(), n, m_midL.data()), m_dnR.process(m_inR.data(), n, m_midR.data()));
        if (m) {
            for (size_t i = 0; i < m; ++i) { m_mid[2 * i] = m_midL[i]; m_mid[2 * i + 1] = m_midR[i]; }
            inner(m_mid.data(), m);
            for (size_t i = 0; i < m; ++i) { m_midL[i] = m_mid[2 * i]; m_midR[i] = m_mid[2 * i + 1]; }
            const size_t u = std::min(m_upL.process(m_midL.data(), m, m_upOutL.data()), m_upR.process(m_midR.data(), m, m_upOutR.data()));
            for (size_t i = 0; i < u; ++i) {
                if (m_wr + 2 > m_fifo.size()) compact();
                m_fifo[m_wr] = m_upOutL[i]; m_fifo[m_wr + 1] = m_upOutR[i]; m_wr += 2;
            }
        }
        for (size_t i = 0; i < n; ++i) {
            if (m_rd + 2 <= m_wr) { buf[2 * i] = m_fifo[m_rd]; buf[2 * i + 1] = m_fifo[m_rd + 1]; m_rd += 2; }
            else { buf[2 * i] = buf[2 * i + 1] = 0.0f; ++m_starved; }   // never expected: counted, not hidden
        }
        if (m_rd > m_fifo.size() / 2) compact();
    }
    void compact() {
        const size_t live = m_wr - m_rd;
        std::memmove(m_fifo.data(), m_fifo.data() + m_rd, live * sizeof(float));
        m_rd = 0; m_wr = live;
    }

    int m_outer = 48000, m_inner = 48000;
    size_t m_max = 2048, m_cushion = 16, m_rd = 0, m_wr = 0;
    uint64_t m_starved = 0;
    LiveClockBridge m_dnL, m_dnR, m_upL, m_upR;
    std::vector<float> m_inL, m_inR, m_midL, m_midR, m_mid, m_upOutL, m_upOutR, m_fifo;
};

} // namespace lepp_rec
