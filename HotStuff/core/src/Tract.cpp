#include "hotstuff/Tract.h"
#include <algorithm>
#include <cmath>

namespace hotstuff {

static constexpr float kMinArea = 1e-3f;   // a "closed" section still has 0.001 cm^2 (numerical safety)
static constexpr float kInvRefArea = 1.f / 3.f;  // output normalised to a 3 cm^2 opening

void Tract::configure(const TractConfig& cfg) {
    m_cfg = cfg;
    const double stepRate = cfg.sampleRate * cfg.oversample;
    const double dxNominal = cfg.soundSpeed / stepRate;
    m_n  = std::max(8, (int)std::lround(cfg.lengthCm / dxNominal));
    m_dx = cfg.lengthCm / m_n;   // tiny length quantisation absorbed here (<1.3%)
    m_nn = std::max(4, (int)std::lround(cfg.noseLengthCm / dxNominal));
    m_vel = std::clamp(indexAtCm(cfg.velumPosCm), 1, m_n - 2);

    auto sz = [](std::vector<float>& v, size_t n, float x = 0.f) { v.assign(n, x); };
    sz(m_R, m_n); sz(m_L, m_n); sz(m_jR, m_n + 1); sz(m_jL, m_n + 1);
    sz(m_A, m_n, 3.0f); sz(m_Atgt, m_n, 3.0f); sz(m_dA, m_n); sz(m_k, m_n + 1);
    sz(m_nR, m_nn); sz(m_nL, m_nn); sz(m_njR, m_nn + 1); sz(m_njL, m_nn + 1);
    sz(m_noseA, m_nn); sz(m_nk, m_nn + 1);

    // Nasal tube (fixed anatomy): port -> nasopharynx widens -> nasal passages
    // narrow to the nostrils. Shape after the classic tube approximations
    // (Fant 1960; Dang, Honda & Suzuki 1994 report ~1-3 cm^2 cross sections).
    for (int j = 0; j < m_nn; ++j) {
        double x = (j + 0.5) / m_nn;
        double a = (x < 0.25) ? 0.6 + 6.0 * x : 2.1 - 1.6 * (x - 0.25);
        m_noseA[j] = (float)std::max(0.6, a);
    }
    m_noseRest0 = m_noseA[0];
    {   // Kaiser-windowed sinc low-pass at 0.45 * fs (audio rate), designed at the step rate.
        const int L = 63; m_h.assign(L, 0.f);
        const double fc = 0.45 / cfg.oversample, beta = 7.0;
        auto i0 = [](double x) { double s = 1, t = 1; for (int k = 1; k < 30; ++k) { t *= (x / 2) / k; s += t * t; } return s; };
        double sum = 0;
        for (int i = 0; i < L; ++i) {
            double k = i - (L - 1) / 2.0, r = 2.0 * i / (L - 1) - 1;
            double sinc = k == 0 ? 2 * fc : std::sin(2 * 3.14159265358979 * fc * k) / (3.14159265358979 * k);
            m_h[i] = (float)(sinc * i0(beta * std::sqrt(1 - r * r)) / i0(beta));
            sum += m_h[i];
        }
        for (auto& v : m_h) v = (float)(v / sum);
        m_upHist.assign(2 * L, 0.f); m_dnHist.assign(2 * L, 0.f);
    }
    m_noseA[0] = kMinArea;          // velum closed
    m_velTgt = kMinArea;
    setMode(m_mode);
    computeK();
    reset();
}

int Tract::indexAtCm(double s) const {
    return std::clamp((int)std::floor(s / m_dx), 0, m_n - 1);
}

void Tract::setMode(Mode m) {
    m_mode = m;
    m_src = (m == Mode::B_FullTract) ? 0 : std::clamp(indexAtCm(m_cfg.modeAInjectCm), 0, m_vel - 1);
}

void Tract::reset() {
    std::fill(m_R.begin(), m_R.end(), 0.f);  std::fill(m_L.begin(), m_L.end(), 0.f);
    std::fill(m_jR.begin(), m_jR.end(), 0.f); std::fill(m_jL.begin(), m_jL.end(), 0.f);
    std::fill(m_nR.begin(), m_nR.end(), 0.f); std::fill(m_nL.begin(), m_nL.end(), 0.f);
    std::fill(m_njR.begin(), m_njR.end(), 0.f); std::fill(m_njL.begin(), m_njL.end(), 0.f);
    m_radPrev = m_radState = 0.f;
    std::fill(m_upHist.begin(), m_upHist.end(), 0.f); std::fill(m_dnHist.begin(), m_dnHist.end(), 0.f);
    m_upPos = m_dnPos = 0;
}

void Tract::setTargets(const float* areas, float velumArea, int rampSteps) {
    rampSteps = std::max(1, rampSteps);
    for (int i = 0; i < m_n; ++i) {
        m_Atgt[i] = std::max(kMinArea, areas[i]);
        m_dA[i] = (m_Atgt[i] - m_A[i]) / rampSteps;
    }
    m_velTgt = std::max(kMinArea, velumArea);
    m_dVel = (m_velTgt - m_noseA[0]) / rampSteps;
    m_rampLeft = rampSteps;
}

void Tract::computeK() {
    for (int i = 1; i < m_n; ++i) {
        float a1 = m_A[i - 1], a2 = m_A[i];
        m_k[i] = (a1 - a2) / (a1 + a2);
    }
    for (int j = 1; j < m_nn; ++j) {
        float a1 = m_noseA[j - 1], a2 = m_noseA[j];
        m_nk[j] = (a1 - a2) / (a1 + a2);
    }
}

float Tract::step(const Drive& d) {
    if (m_rampLeft > 0) {
        for (int i = 0; i < m_n; ++i) m_A[i] += m_dA[i];
        m_noseA[0] += m_dVel;
        if (--m_rampLeft == 0) {
            for (int i = 0; i < m_n; ++i) m_A[i] = m_Atgt[i];
            m_noseA[0] = m_velTgt;
        }
        computeK();
    }

    const int s = m_src, n = m_n, v = m_vel;
    const float backRefl = (float)(m_mode == Mode::B_FullTract ? m_cfg.glottalReflection : m_cfg.cableReflection);

    // Source end (glottis or the Mode-A cable): reflection + injected source
    // + aspiration noise (turbulence at the glottis / back of the tube).
    m_jR[s] = m_L[s] * backRefl + d.source + d.asp;

    // Two-port pressure junctions:  w = k (R_in - L_in);  R_out = R_in + w;  L_out = L_in + w
    // (independent per junction -> the loop vectorises).
    for (int i = s + 1; i < n; ++i) {
        float w = m_k[i] * (m_R[i - 1] - m_L[i]);
        m_jR[i] = m_R[i - 1] + w;
        m_jL[i] = m_L[i] + w;
    }
    // Velopharyngeal 3-port: p = 2 sum(A_i in_i) / sum(A_i);  out_i = p - in_i
    {
        float a1 = m_A[v - 1], a2 = m_A[v], a3 = m_noseA[0];
        float p = 2.f * (a1 * m_R[v - 1] + a2 * m_L[v] + a3 * m_nL[0]) / (a1 + a2 + a3);
        m_jR[v] = p - m_L[v];
        m_jL[v] = p - m_R[v - 1];
        m_njR[0] = p - m_nL[0];
    }
    // Lips.
    const float lipR = (float)m_cfg.lipReflection;
    m_jL[n] = m_R[n - 1] * lipR;
    // Radiation is driven by VOLUME VELOCITY at the lips, U = A (p+ - p-) / rho c
    // = A p+ (1 - r) / rho c -- not by pressure: a closed mouth (A -> 0)
    // radiates nothing even though the pressure behind it is high.
    const float lipOut = m_A[n - 1] * m_R[n - 1] * (1.f - lipR) * kInvRefArea;

    // Frication dipole just downstream of the constriction.
    if (d.fricIndex > s && d.fricIndex < n) {
        m_jR[d.fricIndex] += 0.5f * d.fric;
        m_jL[d.fricIndex] -= 0.5f * d.fric;
    }

    // Nose.
    for (int j = 1; j < m_nn; ++j) {
        float w = m_nk[j] * (m_nR[j - 1] - m_nL[j]);
        m_njR[j] = m_nR[j - 1] + w;
        m_njL[j] = m_nL[j] + w;
    }
    const float noseR = (float)m_cfg.noseReflection;
    m_njL[m_nn] = m_nR[m_nn - 1] * noseR;
    const float noseOut = m_noseA[m_nn - 1] * m_nR[m_nn - 1] * (1.f - noseR) * kInvRefArea;

    // Propagate one section (with wall losses). Losses grow a little in very
    // narrow sections (viscous boundary layer ~ perimeter/area).
    const float loss = (float)m_cfg.wallLoss;
    for (int i = s; i < n; ++i) {
        float g = loss - 0.0015f / (1.f + 8.f * m_A[i]);
        m_R[i] = m_jR[i] * g;
        m_L[i] = m_jL[i + 1] * g;
    }
    const float nl = (float)m_cfg.noseLoss;
    for (int j = 0; j < m_nn; ++j) {
        m_nR[j] = m_njR[j] * nl;
        m_nL[j] = m_njL[j + 1] * nl;
    }

    return lipOut + noseOut;
}

float Tract::processSample(float source, float fric, float asp, int fricIndex) {
    const int L = (int)m_h.size(), os = m_cfg.oversample;
    // Up: zero-stuffed input (x os gain) through the low-pass, one output per step.
    // Noise sources are injected unfiltered (they are already broadband air).
    float out = 0.f;
    for (int k = 0; k < os; ++k) {
        m_upPos = (m_upPos + L - 1) % L;
        m_upHist[m_upPos] = m_upHist[m_upPos + L] = (k == 0) ? source * os : 0.f;
        const float* hist = &m_upHist[m_upPos];
        float src = 0.f;
        for (int i = 0; i < L; ++i) src += m_h[i] * hist[i];
        Drive d{src, fric, asp, fricIndex};
        float y = step(d);
        // Down: low-pass the step-rate output, keep one sample per audio sample.
        m_dnPos = (m_dnPos + L - 1) % L;
        m_dnHist[m_dnPos] = m_dnHist[m_dnPos + L] = y;
        if (k == os - 1) {
            const float* dh = &m_dnHist[m_dnPos];
            for (int i = 0; i < L; ++i) out += m_h[i] * dh[i];
        }
    }
    // Radiation: pressure at a distance ~ d/dt of volume velocity at the lips.
    // A leaky differentiator (zero at 0.97) keeps it stable and bounded.
    float y = out - 0.97f * m_radAmt * m_radPrev;
    m_radPrev = out;
    return y;
}

} // namespace hotstuff
