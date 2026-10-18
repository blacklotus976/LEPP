// AntiAlias.h
// Alias-free building blocks for nonlinear stages:
//   * HalfBandFIR  -- linear-phase half-band lowpass (Kaiser-windowed sinc),
//                     designed once at init for a given stopband, run polyphase
//                     so only the non-zero taps cost anything.
//   * OversamplerN -- 1x / 2x / 4x up/down conversion built from cascaded
//                     half-band stages (the standard design: every stage only
//                     has to separate its own band from its own images).
//   * ADAA         -- first-order antiderivative antialiasing for tanh and a
//                     hard clipper (Parker, Zavalishin & Le Bivic, DAFx 2016):
//                         y[n] = (F(x[n]) - F(x[n-1])) / (x[n] - x[n-1])
//                     with F' = f. It suppresses the aliases a memoryless
//                     nonlinearity creates, so oversampling can stay moderate.
//
// Why this replaced Oversampler2x: that one used a 4th-order Butterworth at
// 0.45*fs for both directions, which only attenuates ~5 dB at Nyquist and
// ~21 dB at 40 kHz -- images and aliases came through almost untouched.
// These filters reach the requested stopband (default 100 dB) right at the
// band edge. No allocation after init(); header-only.
#pragma once
#include <cmath>
#include <vector>
#include <algorithm>

namespace aa {

// Zeroth-order modified Bessel function (Kaiser window), series expansion.
inline double besselI0(double x) {
    double sum = 1.0, term = 1.0;
    const double q = x * x / 4.0;
    for (int k = 1; k < 64; ++k) {
        term *= q / ((double)k * (double)k);
        sum += term;
        if (term < sum * 1e-17) break;
    }
    return sum;
}

// Half-band lowpass at the doubled rate. Its centre tap is 0.5, every other
// even-distance tap is exactly 0, so a polyphase implementation only runs the
// odd-distance taps. `pass` is the passband edge as a fraction of the LOWER
// rate's Nyquist (e.g. 0.9 = flat to 0.45 * lower fs); the stopband begins at
// the mirror image (1 - pass of that Nyquist, past the half-band point).
class HalfBandFIR {
public:
    void design(double pass, double stopDb) {
        // Normalised to the HIGH rate (Nyquist = 0.5): passband edge fp,
        // stopband edge fs = 0.5 - fp, cutoff 0.25 (the half-band point).
        const double fp = 0.25 * pass, fsb = 0.5 - fp;
        const double dw = 2.0 * 3.14159265358979323846 * (fsb - fp);
        // Kaiser's formulas: tap count and window shape for the attenuation.
        int n = (int)std::ceil((stopDb - 7.95) / (2.285 * dw)) + 1;
        n = std::max(n, 7);
        // Half-band length must be 4K+3 so that the centre is odd-indexed
        // relative to the outer non-zero taps (centre ± 1, ± 3, ...).
        while ((n - 3) % 4 != 0) ++n;
        const double beta = stopDb > 50.0 ? 0.1102 * (stopDb - 8.7)
                          : stopDb >= 21.0 ? 0.5842 * std::pow(stopDb - 21.0, 0.4) + 0.07886 * (stopDb - 21.0)
                          : 0.0;
        const int c = (n - 1) / 2;
        const double i0b = besselI0(beta);
        m_taps.clear();
        for (int k = 1; k <= c; k += 2) {                  // odd distances from the centre
            const double x = 3.14159265358979323846 * 0.5 * k;
            const double sinc = std::sin(x) / x * 0.5;     // ideal half-band: 0.5*sinc(k/2)
            const double r = (double)k / (double)c;
            const double w = besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0b;
            m_taps.push_back((float)(sinc * w));
        }
        m_half = (int)m_taps.size();         // pairs of symmetric taps
        m_len  = 2 * m_half;                 // history length at the LOW rate
        m_hist.assign((size_t)m_len * 2, 0.0f);
        m_dhist.assign((size_t)(2 * m_len + 1) * 2, 0.0f);
        reset();
    }

    void reset() {
        std::fill(m_hist.begin(), m_hist.end(), 0.0f);
        std::fill(m_dhist.begin(), m_dhist.end(), 0.0f);
        m_pos = 0; m_dpos = 0;
    }

    // Latency in samples at the HIGH rate.
    int latencyHigh() const { return 2 * m_half - 1; }

    // One low-rate sample in, two high-rate samples out (gain-corrected for
    // zero stuffing). Phase 0 is the FIR of the odd taps, phase 1 is the
    // centre tap: a pure delay.
    inline void up(float x, float& out0, float& out1) {
        // Mirrored history: newest at m_pos, readable as a contiguous window.
        m_pos = (m_pos == 0) ? m_len - 1 : m_pos - 1;
        m_hist[(size_t)m_pos] = x;
        m_hist[(size_t)(m_pos + m_len)] = x;
        const float* h = &m_hist[(size_t)m_pos];          // h[i] = x[m - i]
        // Taps at distance k = 2j+1 from the centre sit at low-rate offsets
        // (m_half - 1 - j) and (m_half + j) behind the newest sample.
        float acc = 0.0f;
        for (int j = 0; j < m_half; ++j)
            acc += m_taps[(size_t)j] * (h[m_half - 1 - j] + h[m_half + j]);
        out0 = 2.0f * acc;
        out1 = h[m_half - 1];                              // centre tap: 2 * 0.5 * x[m - (c-1)/2]
    }

    // Two high-rate samples in (s0 first, then s1), one low-rate sample out.
    inline float down(float s0, float s1) {
        push(s0); push(s1);
        // v[i] = high-rate sample i steps back from s0 (s1 is v[-1]). Centring
        // on s0's side keeps the up+down round trip an exact whole number of
        // base-rate samples (centring on s1 left it half a sample off).
        const float* v = &m_dhist[(size_t)m_dpos] + 1;
        const int C = 2 * m_half - 1;
        float acc = 0.5f * v[C];
        for (int j = 0; j < m_half; ++j) {
            const int k = 2 * j + 1;
            acc += m_taps[(size_t)j] * (v[C - k] + v[C + k]);
        }
        return acc;
    }

private:
    inline void push(float s) {
        const int L = 2 * m_len + 1;
        m_dpos = (m_dpos == 0) ? L - 1 : m_dpos - 1;
        m_dhist[(size_t)m_dpos] = s;
        m_dhist[(size_t)(m_dpos + L)] = s;
    }
    std::vector<float> m_taps;   // odd-distance taps, j = 0 is distance 1
    std::vector<float> m_hist;   // low-rate history (mirrored)
    std::vector<float> m_dhist;  // high-rate history (mirrored)
    int m_half = 0, m_len = 0, m_pos = 0, m_dpos = 0;
};

// Minimum-phase half-band: two parallel chains of first-order allpasses in
// z^2 (polyphase IIR, Valenzuela & Constantinides 1983; the design used by
// de Soras' HIIR). Same image rejection as the FIR for a fraction of its
// delay: a few samples instead of ~65. Its phase is not linear, but the
// non-linear part sits near the band edge, far above the guitar's range.
// Coefficients come from the elliptic-filter design for the requested
// stopband and transition width.
class HalfBandIIR {
public:
    // transition: normalised transition width relative to the LOW rate:
    // passband to (0.5 - transition) * fs, stopband from (0.5 + transition) * fs.
    void design(double stopDb, double transition) {
        const double pi = 3.14159265358979323846;
        // Transition parameter k and the elliptic nome q.
        double k = std::tan((1.0 - transition * 2.0) * pi / 4.0);
        k *= k;
        const double kksqrt = std::pow(1.0 - k * k, 0.25);
        const double e = 0.5 * (1.0 - kksqrt) / (1.0 + kksqrt);
        const double e2 = e * e, e4 = e2 * e2;
        const double q = e * (1.0 + e4 * (2.0 + e4 * (15.0 + 150.0 * e4)));
        // Filter order for the attenuation (odd).
        const double ap2 = std::pow(10.0, -stopDb / 10.0);
        const double a = ap2 / (1.0 - ap2);
        int order = (int)std::ceil(std::log(a * a / 16.0) / std::log(q));
        if ((order & 1) == 0) ++order;
        if (order < 3) order = 3;
        const int n = (order - 1) / 2;
        m_c.assign((size_t)n, 0.0f);
        for (int i = 0; i < n; ++i) {
            const double c = i + 1;
            double num = 0.0, den = 0.0, term;
            int j = 0; double sgn = 1.0;
            do { term = std::pow(q, (double)j * (j + 1)) * std::sin((2 * j + 1) * c * pi / order) * sgn;
                 num += term; sgn = -sgn; ++j; } while (std::fabs(term) > 1e-100 && j < 200);
            num *= std::pow(q, 0.25);
            j = 1; sgn = -1.0;
            do { term = std::pow(q, (double)j * j) * std::cos(2 * j * c * pi / order) * sgn;
                 den += term; sgn = -sgn; ++j; } while (std::fabs(term) > 1e-100 && j < 200);
            den = den * 2.0 + 1.0;
            const double ww = num / den * 2.0, wwsq = ww * ww;
            const double x = std::sqrt((1.0 - wwsq * k) * (1.0 - wwsq / k)) / (1.0 + wwsq);
            m_c[(size_t)i] = (float)((1.0 - x) / (1.0 + x));
        }
        m_upA.assign((size_t)n, {}); m_upB.assign((size_t)n, {}); m_dnA.assign((size_t)n, {}); m_dnB.assign((size_t)n, {});
        reset();
    }
    void reset() {
        for (auto* v : { &m_upA, &m_upB, &m_dnA, &m_dnB }) for (auto& s : *v) s = {};
    }
    int coefCount() const { return (int)m_c.size(); }

    inline void up(float x, float& out0, float& out1) {
        out0 = chain(x, 0, m_upA);
        out1 = chain(x, 1, m_upB);
    }
    // H(z) = 1/2 [A0(z^2) + z^-1 A1(z^2)]. With (s0, s1) = (x[2n-1], x[2n]):
    // y[n] = 1/2 (A0 applied to the even samples + A1 applied to the odd ones).
    inline float down(float s0, float s1) {
        return 0.5f * (chain(s1, 0, m_dnA) + chain(s0, 1, m_dnB));
    }

private:
    struct St { float x1 = 0.f, y1 = 0.f; };
    // Even-indexed coefficients form path A, odd-indexed path B. Each stage is
    // A(z) = (c + z^-1) / (1 + c z^-1) at the LOW rate (= z^-2 at the high rate).
    inline float chain(float x, int parity, std::vector<St>& st) {
        size_t s = 0;
        for (size_t i = (size_t)parity; i < m_c.size(); i += 2, ++s) {
            const float y = m_c[i] * (x - st[s].y1) + st[s].x1;
            st[s].x1 = x; st[s].y1 = y; x = y;
        }
        return x;
    }
    std::vector<float> m_c;
    std::vector<St> m_upA, m_upB, m_dnA, m_dnB;
};

// 1x, 2x, 4x, 8x or 16x around a per-sample nonlinear function: a cascade
// of half-band stages. Stage 1 (base <-> 2x) carries the real transition
// band; every later stage only has to reject images above the previous
// stage's passband, so it is far shorter.
class OversamplerN {
public:
    static constexpr int kMaxStages = 4;                 // 16x
    // minPhase: polyphase IIR stages (a few samples of delay) instead of
    // linear-phase FIR stages (~65 samples at the first stage).
    void init(int factor, double stopDb = 100.0, bool minPhase = false) {
        m_stages = 0;
        m_min = minPhase;
        while ((1 << m_stages) < factor && m_stages < kMaxStages) ++m_stages;
        for (int i = 0; i < m_stages; ++i) {
            if (m_min) m_i[i].design(stopDb, i == 0 ? 0.05 : 0.25);   // 0.45..0.55 fs, then wide
            else       m_s[i].design(i == 0 ? 0.90 : 0.45, stopDb);
        }
        reset();
    }
    void reset() { for (auto& s : m_s) s.reset(); for (auto& s : m_i) s.reset(); }
    bool minPhase() const { return m_min; }
    int factor() const { return 1 << m_stages; }
    // Total up+down latency, in base-rate samples (rounded).
    // Linear-phase only (an IIR stage's delay depends on frequency).
    int latency() const {
        if (m_min) return 0;
        double l = 0.0;
        for (int i = 0; i < m_stages; ++i) l += 2.0 * m_s[i].latencyHigh() / (double)(2 << i);
        return (int)std::lround(l);
    }

    template <class F>
    inline float process(float x, F&& f) { return run(0, x, f); }

private:
    template <class F>
    inline float run(int lvl, float x, F& f) {
        if (lvl == m_stages) return f(x);
        float a, b;
        if (m_min) m_i[lvl].up(x, a, b); else m_s[lvl].up(x, a, b);
        const float ya = run(lvl + 1, a, f);
        const float yb = run(lvl + 1, b, f);
        return m_min ? m_i[lvl].down(ya, yb) : m_s[lvl].down(ya, yb);
    }
    int m_stages = 0;
    bool m_min = false;
    HalfBandFIR m_s[kMaxStages];
    HalfBandIIR m_i[kMaxStages];
};

// ── First-order ADAA ─────────────────────────────────────────────────────────
// Each instance holds one stage's previous input. Computed in double: F is a
// large number whose DIFFERENCE is wanted, so float would cancel badly.

// tanh, antiderivative F(x) = log(cosh(x)), evaluated without overflow.
inline double logCosh(double x) {
    const double a = std::fabs(x);
    return a + std::log1p(std::exp(-2.0 * a)) - 0.69314718055994530942;
}

struct AdaaTanh {
    double x1 = 0.0, F1 = 0.0;          // previous input and logCosh(previous input)
    void reset() { x1 = 0.0; F1 = 0.0; }
    inline float operator()(float xf) {
        const double x = xf, d = x - x1, F = logCosh(x);
        double y;
        // Close inputs: the quotient is 0/0-ish; its limit is tanh at the midpoint.
        if (std::fabs(d) < 1e-5) y = std::tanh(0.5 * (x + x1));
        else                     y = (F - F1) / d;
        x1 = x; F1 = F;
        return (float)y;
    }
};

// Hard clip to [-L, L]. F(x) = x^2/2 inside, L|x| - L^2/2 outside.
struct AdaaHardClip {
    double x1 = 0.0;
    void reset() { x1 = 0.0; }
    static inline double F(double x, double L) {
        const double a = std::fabs(x);
        return a <= L ? 0.5 * x * x : L * a - 0.5 * L * L;
    }
    inline float operator()(float xf, float Lf) {
        const double x = xf, L = std::max(1e-6f, Lf), d = x - x1;
        double y;
        if (std::fabs(d) < 1e-5) y = std::clamp(0.5 * (x + x1), -L, L);
        else                     y = (F(x, L) - F(x1, L)) / d;
        x1 = x;
        return (float)y;
    }
};

} // namespace aa
