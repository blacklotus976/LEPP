// LookaheadLimiter.h
// The safety limiter before the speakers (and in exports): the sound is
// delayed by L samples (1.5 ms), so the limiter sees a peak coming and lowers
// the volume smoothly BEFORE it, instead of chopping into the wave the moment
// it arrives (which is what made overlapping loud parts crunch).
//
// How it is guaranteed never to let a sample over the ceiling:
//   r[n]  = the gain sample n needs (ceiling / |peak|, at most 1)
//   m[n]  = the smallest r over the last L+1 samples
//   b[n]  = the average of m over the last L+1 samples
// The sample that leaves at time n is x[n-L]. Every m in b's window covers
// sample n-L, so every m <= r[n-L], so their average b[n] <= r[n-L]: the
// output never exceeds the ceiling, and the gain moves as a smooth ramp L
// samples long. After the peak the gain comes back over ~80 ms (only slower,
// never faster, so the guarantee holds).
// Below the ceiling it is a pure delay: the sound is untouched.
//
// Real-time: no allocation after init(). The window minimum m[n] comes from a
// monotonic queue (each r enters and leaves once), so the cost per sample is
// constant at any rate -- the same numbers as scanning all L+1 values.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace lepp_rec {

class LookaheadLimiter {
public:
    void init(int rate, double lookMs = 1.5, double releaseMs = 80.0, float ceiling = 0.98f) {
        m_L = std::max(1, (int)std::lround(lookMs * 1e-3 * std::max(1, rate)));
        m_ceiling = ceiling;
        m_rel = 1.0f - (float)std::exp(-1.0 / (releaseMs * 1e-3 * std::max(1, rate)));
        m_size = (size_t)m_L + 1;
        m_x.assign(2 * (size_t)m_L, 0.0f);   // exactly L samples of delay: the window of r below covers the sample leaving
        m_r.assign(m_size, 1.0f);
        m_m.assign(m_size, 1.0f);
        m_qv.assign(m_size, 1.0f); m_qt.assign(m_size, 0);
        m_qh = 0; m_qn = 0; m_t = 0;
        m_pos = 0; m_xpos = 0; m_sum = (double)m_size; m_g = 1.0f; m_min = 1.0f;
    }
    int latency() const { return m_L; }

    // Interleaved stereo, in place. Returns the lowest gain used in this call.
    float process(float* io, size_t frames) {
        float lowest = 1.0f;
        for (size_t i = 0; i < frames; ++i) {
            float l = io[2 * i], r = io[2 * i + 1];
            if (!std::isfinite(l)) l = 0.0f;           // a NaN/inf from an effect becomes silence, not a bang
            if (!std::isfinite(r)) r = 0.0f;
            const float peak = std::max(std::fabs(l), std::fabs(r));
            const float need = peak > m_ceiling ? m_ceiling / peak : 1.0f;
            const size_t p = m_pos;
            // delayed sample out, new sample in
            const size_t q = m_xpos;
            const float ol = m_x[2 * q], orr = m_x[2 * q + 1];
            m_x[2 * q] = l; m_x[2 * q + 1] = r;
            m_xpos = (q + 1) % (size_t)m_L;
            m_r[p] = need;
            // window minimum: drop values that can never be the minimum again, then expired ones
            while (m_qn && m_qv[(m_qh + m_qn - 1) % m_size] >= need) --m_qn;
            { const size_t b = (m_qh + m_qn) % m_size; m_qv[b] = need; m_qt[b] = m_t; ++m_qn; }
            while (m_t - m_qt[m_qh] >= m_size) { m_qh = (m_qh + 1) % m_size; --m_qn; }
            ++m_t;
            const float mn = std::min(1.0f, m_qv[m_qh]);   // the window starts filled with 1.0
            m_sum += (double)mn - (double)m_m[p];
            m_m[p] = mn;
            const float b = std::min(1.0f, (float)(m_sum / (double)m_size));
            m_g = b < m_g ? b : m_g + (b - m_g) * m_rel;
            if (m_g > 0.99999f && b >= 1.0f) m_g = 1.0f;
            io[2 * i] = ol * m_g; io[2 * i + 1] = orr * m_g;
            lowest = std::min(lowest, m_g);
            m_pos = (p + 1) % m_size;
        }
        // the running sum is re-made now and then, so rounding never drifts
        if (++m_blocks % 256 == 0) { double s = 0; for (float v : m_m) s += v; m_sum = s; }
        return lowest;
    }

private:
    int m_L = 72;
    size_t m_size = 73, m_pos = 0, m_xpos = 0;
    unsigned m_blocks = 0;
    float m_ceiling = 0.98f, m_rel = 0.0003f, m_g = 1.0f, m_min = 1.0f;
    double m_sum = 73.0;
    std::vector<float> m_x, m_r, m_m, m_qv;
    std::vector<unsigned long long> m_qt;
    size_t m_qh = 0, m_qn = 0;
    unsigned long long m_t = 0;
};

} // namespace lepp_rec
