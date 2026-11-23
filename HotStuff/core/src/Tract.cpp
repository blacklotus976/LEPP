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
    // Waves move one section per step, so the ACOUSTIC length is sections x
    // dxNominal. Whole sections alone quantise it to 0.36 cm (formants off by
    // up to ~1.3%, and length changes jump); the remainder becomes a
    // fractional end section, kept in [0.25, 1.25) sections so its round-trip
    // delay suits a first-order Thiran allpass (see lipReflect()).
    const double exact = cfg.lengthCm / dxNominal;
    if (cfg.fractionalLength) {
        m_n    = std::max(8, (int)std::floor(exact - 0.25));
        m_frac = exact - m_n;
        m_dx   = dxNominal;
        double D = 2.0 * m_frac;                  // round trip, in steps: [0.5, 2.5)
        m_fracExtra = D >= 1.5;
        if (m_fracExtra) D -= 1.0;                // one plain unit delay + Thiran in [0.5, 1.5)
        m_tA = (float)((1.0 - D) / (1.0 + D));
    } else {
        m_n    = std::max(8, (int)std::lround(exact));
        m_frac = 0.0;
        m_dx   = cfg.lengthCm / m_n;
    }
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
    m_lipAreaForCoefs = -1.f;
    m_piri = Branch{};
    if (cfg.piriform)
        initBranch(m_piri, std::clamp(indexAtCm(cfg.piriformPosCm), 1, m_vel - 1), -1,
                   (float)cfg.piriformAreaCm2, (float)cfg.piriformDepthCm, 0.98f);
    m_teeth = Branch{};
    m_oralFrom = std::clamp(indexAtCm(cfg.oralStartFraction * cfg.lengthCm), 0, m_n - 1);
    m_wallA = (float)(1.0 - std::exp(-6.283185307 * 350.0 / (cfg.sampleRate * cfg.oversample)));
    computeK();
    reset();
}

// Piston-in-a-baffle radiation (Flanagan 1972), normalised to the tube's own
// impedance rho c / A:  Z(s) = s l r / (r + s l),  r = 128 / (9 pi^2),
// l = 8 a / (3 pi c),  a = sqrt(A / pi). Reflection R = (Z - 1) / (Z + 1)
//   = (s l (r - 1) - r) / (s l (r + 1) + r):  -1 at DC (an open end), and
// (r - 1)/(r + 1) = +0.18 at high frequency, where the mouth radiates.
// Bilinear transform at the step rate. Recomputed when the lip area moves.
void Tract::updateLipFilter() {
    const float A = std::max(m_A[m_n - 1], kMinArea);
    if (std::fabs(A - m_lipAreaForCoefs) < 1e-4f * std::max(1.f, A)) return;
    m_lipAreaForCoefs = A;
    const double pi = 3.14159265358979323846;
    const double a = std::sqrt(A / pi);
    const double l = 8.0 * a / (3.0 * pi * m_cfg.soundSpeed);
    const double r = 128.0 / (9.0 * pi * pi);
    const double K = 2.0 * m_cfg.sampleRate * m_cfg.oversample;
    const double d0 = l * (r + 1.0) * K + r;
    m_lb0 = (float)((l * (r - 1.0) * K - r) / d0);
    m_lb1 = (float)((-l * (r - 1.0) * K - r) / d0);
    m_la1 = (float)((r - l * (r + 1.0) * K) / d0);
}

// The wave arriving at the lips -> the wave sent back into the tube.
// `reflectedAtLips` is the reflection at the lip plane itself (for the
// radiated volume velocity); the return value also crossed the fractional
// end section twice.
float Tract::lipReflect(float x, float& reflectedAtLips) {
    float r;
    if (m_cfg.lipRadiationModel) {
        r = m_lb0 * x + m_lb1 * m_lx1 - m_la1 * m_ly1;
        if (std::fabs(r) < 1e-25f) r = 0.f;
        m_lx1 = x; m_ly1 = r;
    } else {
        r = (float)m_cfg.lipReflection * x;
    }
    reflectedAtLips = r;
    if (!m_cfg.fractionalLength) return r;
    float y = r;
    if (m_fracExtra) { const float t = m_tz; m_tz = y; y = t; }
    // First-order Thiran allpass: delay D in [0.5, 1.5], flat magnitude.
    float o = m_tA * y + m_tx1 - m_tA * m_ty1;
    if (std::fabs(o) < 1e-25f) o = 0.f;
    m_tx1 = y; m_ty1 = o;
    return o;
}

// Ã¢â€â‚¬Ã¢â€â‚¬ Side branches Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬Ã¢â€â‚¬
void Tract::initBranch(Branch& b, int at, int to, float area, float lengthCm, float endRefl) {
    const double stepRate = m_cfg.sampleRate * m_cfg.oversample;
    const int n = std::max(1, (int)std::lround(lengthCm / (m_cfg.soundSpeed / stepRate)));
    b.at = at; b.to = to; b.area = area; b.endRefl = endRefl;
    b.loss = (float)std::pow((double)m_cfg.wallLoss, n);   // same wall loss per section as the main tube
    if ((int)b.fw.size() != n) { b.fw.assign((size_t)n, 0.f); b.bw.assign((size_t)n, 0.f); b.pos = 0; }
    b.inFw = b.inBw = 0.f;
}

// The wave that has travelled the whole branch and now reaches its start
// (atStart) or its far end.
float Tract::branchArrivingAt(const Branch& b, bool atStart) const {
    return atStart ? b.bw[(size_t)b.pos] : b.fw[(size_t)b.pos];
}

void Tract::branchAdvance(Branch& b) {
    const float far = b.fw[(size_t)b.pos];
    float f = b.inFw, r = (b.to < 0 ? far * b.endRefl : b.inBw);   // closed pocket reflects; bypass: far junction sends back
    if (b.lpA > 0.f) { b.lpF += b.lpA * (f - b.lpF); b.lpB += b.lpA * (r - b.lpB); f = b.lpF; r = b.lpB; }
    b.fw[(size_t)b.pos] = f * b.loss;
    b.bw[(size_t)b.pos] = r * b.loss;
    if (++b.pos >= (int)b.fw.size()) b.pos = 0;
}

void Tract::setTeethBypass(int from, int to, float areaCm2, float lengthCm) {
    if (!m_cfg.teethBypass) { m_teeth.areaTgt = 0.f; return; }
    // A pose where the incisors cannot be located keeps the last attachment
    // (switching the branch off and on with waves inside it was a click).
    if (from <= 0 || to <= from || to >= m_n) { if (!m_teeth.fw.empty()) m_teeth.areaTgt = std::max(0.f, areaCm2); return; }
    // Attach once per configuration: re-attaching restarts the branch's delay
    // lines (a click). The jaw moving the teeth a section or so does not move
    // where the gaps are around them; only the area follows the lips.
    if (m_teeth.fw.empty()) {
        initBranch(m_teeth, from, to, areaCm2, lengthCm, 0.f);
        // Narrow, wet channels (gaps between teeth, cheek corridor): viscous
        // loss grows as the channel narrows, far above the main tube's. Without
        // it the open-open 2.5 cm branch rang at c/2L ~ 7 kHz.
        m_teeth.loss = (float)std::pow(0.97, (double)m_teeth.fw.size());
        // ...and it grows with frequency (boundary layer ~ sqrt f): a one-pole
        // per pass, corner ~5 kHz, so its upper modes (14, 21 kHz) die out.
        m_teeth.lpA = (float)(1.0 - std::exp(-6.283185307 * 5000.0 / (m_cfg.sampleRate * m_cfg.oversample)));
        m_teeth.area = 0.f;
    }
    m_teeth.areaTgt = std::max(0.f, areaCm2);   // step() glides toward it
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
    m_lx1 = m_ly1 = m_tx1 = m_ty1 = m_tz = 0.f;
    m_wallLp = 0.f;
    for (Branch* b : { &m_piri, &m_teeth }) { std::fill(b->fw.begin(), b->fw.end(), 0.f); std::fill(b->bw.begin(), b->bw.end(), 0.f); b->lpF = b->lpB = 0.f; }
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
    if (m_cfg.lipRadiationModel) updateLipFilter();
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
    if (d.gArea >= 0.f && m_mode == Mode::B_FullTract) {
        // Orifice flow against the tube's own pressure (Titze 2008): with a wave
        // p- arriving, p_e = 2 p- + Z U, and Ps - p_e = kt rho U|U| / (2 a^2).
        // Solved in closed form; no flow when shut. Waves are in units of 0.8 kPa.
        constexpr float kPref = 8000.f, kRho = 0.00114f, kRhoC = 39.9f, kKt = 1.1f;
        const float pm = m_L[s], Z = kRhoC / std::max(m_gArea > 0.f ? m_gArea : m_A[s], 0.05f), a = d.gArea;
        const float D = kPref * (d.gPs - 2.f * m_gCoupling * pm), absD = std::fabs(D);
        float U = 0.f;
        if (a > 1e-4f) U = 2.f * absD / (Z + std::sqrt(Z * Z + 2.f * kKt * kRho * absD / (a * a)));
        if (D < 0.f) U = -U;
        m_jR[s] = pm + Z * U / kPref + d.asp;
    } else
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
    // Side branches: 3-port junctions (same law as the velum), applied after
    // the two-port loop so they replace the plain junction at their index.
    auto port3 = [&](int j, float a3, float x3) {
        const float a1 = m_A[j - 1], a2 = m_A[j];
        const float p = 2.f * (a1 * m_R[j - 1] + a2 * m_L[j] + a3 * x3) / (a1 + a2 + a3);
        m_jR[j] = p - m_L[j];
        m_jL[j] = p - m_R[j - 1];
        return p - x3;                                   // into the branch
    };
    if (m_piri.at > s && m_piri.at != v && m_piri.area > 0.f)
        m_piri.inFw = port3(m_piri.at, m_piri.area, branchArrivingAt(m_piri, true));
    // Tissue moves in milliseconds: the bypass area glides (~5 ms), never jumps.
    m_teeth.area += 0.0021f * (m_teeth.areaTgt - m_teeth.area);
    if (m_teeth.area > 1e-4f && !m_teeth.fw.empty() && m_teeth.at > s && m_teeth.at != v && m_teeth.to != v) {
        m_teeth.inFw = port3(m_teeth.at, m_teeth.area, branchArrivingAt(m_teeth, true));
        m_teeth.inBw = port3(m_teeth.to, m_teeth.area, branchArrivingAt(m_teeth, false));
    }

    // Lips.
    float atLips;
    m_jL[n] = lipReflect(m_R[n - 1], atLips);
    // Radiation is driven by VOLUME VELOCITY at the lips, U = A (p+ - p-) / rho c
    // -- not by pressure: a closed mouth (A -> 0) radiates nothing even though
    // the pressure behind it is high.
    const float lipOut = m_A[n - 1] * (m_R[n - 1] - atLips) * kInvRefArea;

    // Frication dipole just downstream of the constriction.
    if (d.fricIndex > s && d.fricIndex < n) {
        m_jR[d.fricIndex] += 0.5f * d.fric;
        m_jL[d.fricIndex] -= 0.5f * d.fric;
    }

    // Whistle jet (see setWhistle): acoustic flow at the lips, delayed by the
    // jet's travel across the gap, deflects the jet; the jet saturates (it can
    // only swing so far: tanh) and drives a pressure dipole at the lip edge.
    // The guitar's own signal starts the oscillation (no noise seed).
    if (m_whistle > 0.f) {
        const int L = n - 1;
        const float A = std::max(m_A[L], kMinArea);
        const float speed = std::clamp(m_whistle * 300.f / A, 200.f, 20000.f);   // cm/s, U / A
        const double stepRate = m_cfg.sampleRate * m_cfg.oversample;
        int D = std::clamp((int)std::lround(0.3 / (0.5 * speed) * stepRate), 1, (int)m_jetBuf.size() - 1);
        // Lock: once oscillating, the jet delay follows ~0.45 of the current
        // period, so as the tongue reshapes the cavity the pitch slides with
        // its resonance instead of jumping between modes.
        ++m_jetSince;
        const float sgn = m_jetLp >= 0.f ? 1.f : -1.f;
        if (sgn > 0.f && m_jetPrevSign < 0.f) {
            if (m_jetSince > 8 && m_jetSince < 2000)
                m_jetPeriodSteps = m_jetPeriodSteps <= 0.f ? (float)m_jetSince : m_jetPeriodSteps + 0.2f * ((float)m_jetSince - m_jetPeriodSteps);
            m_jetSince = 0;
        }
        m_jetPrevSign = sgn;
        if (m_jetPeriodSteps > 0.f && std::fabs(m_jetLp) > 1e-4f)
            D = std::clamp((int)std::lround(0.45f * m_jetPeriodSteps), 1, (int)m_jetBuf.size() - 1);
        m_jetBuf[(size_t)m_jetPos] = m_R[L] - m_L[L];
        const float vd = m_jetBuf[(size_t)((m_jetPos - D + (int)m_jetBuf.size()) % (int)m_jetBuf.size())];
        m_jetPos = (m_jetPos + 1) % (int)m_jetBuf.size();
        m_jetLp += 0.35f * (vd - m_jetLp);                                         // a jet's finite bandwidth
        // The guitar (the drive at the source end) is what starts it: no noise.
        const float src = m_whistle * (-0.6f * std::tanh(8.f * m_jetLp) + 0.02f * d.source);
        m_jR[L] += 0.5f * src;
        m_jL[L] -= 0.5f * src;
    }
    // Bellows: cheeks pushing air (a monopole: the same push both ways).
    if (m_volU != 0.f && m_volIdx > s && m_volIdx < n) {
        m_jR[m_volIdx] += 0.5f * m_volU;
        m_jL[m_volIdx] += 0.5f * m_volU;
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
    if (m_piri.at > s && m_piri.area > 0.f) branchAdvance(m_piri);
    if (m_teeth.area > 1e-4f && !m_teeth.fw.empty() && m_teeth.at > s) branchAdvance(m_teeth);

    // Kinetic loss at the tightest constriction: a series resistance
    // normalised to the section's own impedance is r = |v| / 2c (v = particle
    // velocity). The mean flow gives v0 = U0 / A -- large where it is narrow,
    // so a near-closed F or whistle shape damps hardest -- and the AC part
    // makes it level-dependent: loud = more loss = soft compression.
    if (m_kinFlow > 0.f || m_kinDrive > 0.f) {
        int c = s + 1; float amin = 1e9f;
        for (int i = s + 1; i < n; ++i) if (m_A[i] < amin) { amin = m_A[i]; c = i; }
        const float v0 = m_kinFlow * 300.f / std::max(amin, 0.02f);      // up to 300 cm^3/s (speech airflow)
        const float r = v0 / (2.f * (float)m_cfg.soundSpeed) + m_kinDrive * 2.f * std::fabs(m_R[c] - m_L[c]);
        const float g = 1.f / (1.f + r);
        m_R[c] *= g; m_L[c] *= g;
    }
    const float nl = (float)m_cfg.noseLoss;
    for (int j = 0; j < m_nn; ++j) {
        m_nR[j] = m_njR[j] * nl;
        m_nL[j] = m_njL[j + 1] * nl;
    }

    // Wall radiation (see m_oralFrom): mean oral pressure, low-passed.
    float pin = 0.f;
    for (int i = m_oralFrom; i < n; ++i) pin += m_R[i] + m_L[i];
    m_wallLp += m_wallA * (pin / (float)std::max(1, n - m_oralFrom) - m_wallLp);
    if (std::fabs(m_wallLp) < 1e-25f) m_wallLp = 0.f;
    return lipOut + noseOut + 0.03f * m_wallLp;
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
        if (m_glottisOn) { d.gArea = std::max(src, 0.f); d.gPs = m_lungs; d.source = 0.f; }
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
    float y = out - m_radZero * m_radAmt * m_radPrev;
    m_radPrev = out;
    return y;
}

} // namespace hotstuff
