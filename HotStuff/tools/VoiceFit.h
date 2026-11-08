// VoiceFit.h -- measure the mouth exactly, and fit it to a voice.
// measureTube(): the tube's own impulse response with the anatomy applied and
// the teeth bypass attached, as the engine runs it. Peaks and -3 dB widths of
// the volume velocity at the lips: exact, ~2 ms, no LPC guesswork.
#pragma once
#include "hotstuff/Geometry.h"
#include "hotstuff/Tract.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace hotstuff_fit {
using namespace hotstuff;

struct Meas { int n = 0; float F[6] = {}, B[6] = {}; };

inline void fftInPlace(std::vector<std::complex<double>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) { size_t bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap(a[i], a[j]); }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2 * 3.14159265358979323846 / (double)len;
        const std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1);
            for (size_t j = 0; j < len / 2; ++j) { const auto u = a[i + j], v = a[i + j + len / 2] * w; a[i + j] = u + v; a[i + j + len / 2] = u - v; w *= wl; }
        }
    }
}

// One tube per thread and body: configure() is the slow part.
class TubeMeter {
public:
    TractConfig base;                 // copied into every tube (lip model, losses...)
    Mode mode = Mode::B_FullTract;
    Meas measure(const Pose& rawPose, const Body& b) {
        ensure(b);
        const Pose p = applyAnatomy(rawPose, b);
        m_geo.compute(p, b, m_t.sections(), (float)m_t.dx(), m_ms);
        return measureAreas(m_ms.area, m_ms.velumArea, m_ms.teethFrom, m_ms.teethTo, p[LIP_SPREAD], b);
    }
    Meas measureAreas(const std::vector<float>& areas, float velum, int teethFrom, int teethTo, float spread, const Body& b) {
        ensure(b);
        m_t.setMode(mode);
        m_t.setTargets(areas.data(), velum, 1);
        Tract::Drive d;
        if (teethFrom > 0 && teethTo > teethFrom) { m_t.setTeethBypass(teethFrom + 1, teethTo, 0.08f + 0.35f * std::clamp(spread, 0.f, 1.f), 2.5f); m_t.snapTeethBypass(); }
        m_t.step(d);
        m_t.reset();
        const size_t Nimp = 1 << 13, Nfft = 1 << 15;
        m_h.assign(Nfft, {0.0, 0.0});
        for (size_t i = 0; i < Nimp; ++i) { d.source = i == 0 ? 1.f : 0.f; m_h[i] = m_t.step(d); }
        fftInPlace(m_h);
        const double hz = base.sampleRate * base.oversample / (double)Nfft;
        const int lo = (int)(100 / hz), hi = (int)(6000 / hz);
        m_db.resize((size_t)hi + 2);
        for (int i = 0; i < hi + 2; ++i) m_db[(size_t)i] = 20 * std::log10(std::abs(m_h[(size_t)i]) + 1e-15);
        Meas M;
        for (int i = lo; i <= hi && M.n < 6; ++i) {
            if (m_db[i] <= m_db[i - 1] || m_db[i] < m_db[i + 1]) continue;
            const double a = m_db[i - 1], c = m_db[i], e = m_db[i + 1], off = 0.5 * (a - e) / (a - 2 * c + e);
            // -3 dB width, walking out from the peak (a nearby peak cuts it short: then double the good side).
            const double lvl = c - 3.0;
            int L = i, R = i; while (L > 1 && m_db[L] > lvl && m_db[L - 1] < m_db[L] + 1e-9) --L; while (R < hi && m_db[R] > lvl && m_db[R + 1] < m_db[R] + 1e-9) ++R;
            const bool okL = m_db[L] <= lvl, okR = m_db[R] <= lvl;
            double w = 0.0;
            if (okL && okR) w = (R - L) * hz; else if (okL) w = 2 * (i - L) * hz; else if (okR) w = 2 * (R - i) * hz;
            M.F[M.n] = (float)((i + off) * hz); M.B[M.n] = (float)w; ++M.n;
        }
        return M;
    }
    const MouthShape& shape() const { return m_ms; }
private:
    void ensure(const Body& b) {
        if (m_ready && m_len == b.lengthCm && m_pf == b.pharynxFraction) return;
        TractConfig c = base; c.lengthCm = b.lengthCm; c.oralStartFraction = b.pharynxFraction;
        m_t.configure(c); m_t.setMode(mode); m_len = b.lengthCm; m_pf = b.pharynxFraction; m_ready = true;
    }
    Tract m_t; Geometry m_geo; MouthShape m_ms; bool m_ready = false; float m_len = 0, m_pf = 0;
    std::vector<std::complex<double>> m_h; std::vector<double> m_db;
};

// Percent error of the first three formants; a missing formant counts as far off.
inline double formantError(const Meas& m, const float* tgt, int nT = 3) {
    double e = 0;
    for (int k = 0; k < nT; ++k) e += k < m.n ? std::fabs(std::log(m.F[k] / tgt[k])) : 0.5;
    return 100.0 * e / nT;
}
// A formant must be a real resonance, not a ripple: real bandwidths stay under
// ~300 Hz (Fant 1972). Anything wider counts against the fit.
inline double bandwidthCost(const Meas& m, int nT = 3) {
    double c = 0;
    for (int k = 0; k < nT && k < m.n; ++k) { const double B = m.B[k] <= 0 ? 500.0 : m.B[k]; if (B > 300.0) c += 0.02 * (B - 300.0); }
    return c;
}
} // namespace hotstuff_fit
