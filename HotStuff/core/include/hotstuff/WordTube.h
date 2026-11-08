#pragma once
// The tube that says the words: a straight tube of cross-sections, closed at the folds and open
// into the room at the lips. It carries sound as power waves, so each junction is a rotation
// (no energy is made or lost at a junction, however fast the shape moves). A pressure-wave tube
// with the same areas has the same resonances, but moving its areas swings the level.
//
// All of a section's round trip sits in the wave going back: what comes out is the same, only
// earlier. One section is a round trip of one sample at 24 kHz, so 21 sections are 15 cm of throat
// and mouth, and the sound reaches 12 kHz.
#include <algorithm>
#include <array>
#include <cmath>

namespace hotstuff {

class WordTube {
public:
    static constexpr int kSections = 21, kJunctions = kSections - 1;
    static constexpr double kShapeRate = 24000.0;

    void prepare(double fs) {
        const double D = std::max(1.0, fs / kShapeRate);
        m_delay = (int)std::floor(D + 1e-9); double frac = D - m_delay;
        if (frac > 1e-6 && frac < 0.5 && m_delay > 1) { --m_delay; frac += 1.0; }     // a first-order allpass suits 0.5..1.5
        m_allpass = frac > 1e-6 ? (float)((1.0 - frac) / (1.0 + frac)) : 0.f;
        m_useAllpass = frac > 1e-6;
        m_delay = std::min(m_delay, kMaxDelay);
        reset();
    }
    void reset() {
        for (auto& line : m_back) line.fill(0.f);
        m_apX.fill(0.f); m_apY.fill(0.f); m_pos = 0;
        m_k.fill(0.f); m_c.fill(1.f); m_dk.fill(0.f); m_dc.fill(0.f); m_left = 0;
    }
    // A new shape, reached in `samples` (a straight glide). A: kSections areas, any common scale.
    void setAreas(const float* A, int samples) {
        samples = std::max(1, samples);
        for (int j = 0; j < kJunctions; ++j) {
            const float a = std::max(A[j], 1e-4f), b = std::max(A[j + 1], 1e-4f), k = (a - b) / (a + b), c = 2.f * std::sqrt(a * b) / (a + b);
            m_dk[(size_t)j] = (k - m_k[(size_t)j]) / (float)samples; m_dc[(size_t)j] = (c - m_c[(size_t)j]) / (float)samples;
        }
        m_left = samples;
    }
    float process(float in) {
        if (m_left > 0) { for (int j = 0; j < kJunctions; ++j) { m_k[(size_t)j] += m_dk[(size_t)j]; m_c[(size_t)j] += m_dc[(size_t)j]; } --m_left; }
        const int p = m_pos;
        float R = in + readBack(0, p);
        for (int j = 0; j < kJunctions; ++j) {
            const float L = j + 1 < kJunctions ? readBack(j + 1, p) : 0.f;   // the far side of the last junction is the room
            const float k = m_k[(size_t)j], c = m_c[(size_t)j];
            m_next[(size_t)j] = k * R + c * L;
            R = c * R - k * L;
        }
        for (int j = 0; j < kJunctions; ++j) m_back[(size_t)j][(size_t)p] = m_next[(size_t)j];
        m_pos = p + 1 >= m_delay ? 0 : p + 1;
        return R;
    }

private:
    static constexpr int kMaxDelay = 16;
    float readBack(int j, int p) {
        const float v = m_back[(size_t)j][(size_t)p];
        if (!m_useAllpass) return v;
        const float o = m_allpass * v + m_apX[(size_t)j] - m_allpass * m_apY[(size_t)j];
        m_apX[(size_t)j] = v; m_apY[(size_t)j] = o;
        return o;
    }
    std::array<std::array<float, kMaxDelay>, kJunctions> m_back{};
    std::array<float, kJunctions> m_next{}, m_k{}, m_c{}, m_dk{}, m_dc{}, m_apX{}, m_apY{};
    int m_delay = 2, m_pos = 0, m_left = 0;
    float m_allpass = 0.f; bool m_useAllpass = false;
};

} // namespace hotstuff
