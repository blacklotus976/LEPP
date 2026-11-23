// HeadlessFloydModel.cpp -- see HeadlessFloydModel.h.
// The numbers come from the guitar studies (MuJoCo trigger model, the body and
// spring checks): a 25.5" scale, 10-46 strings, a Floyd with 12 mm saddle
// height and a 20 mm spring arm.
#include "HeadlessFloydModel.h"
#include <algorithm>
#include <cmath>
#include <complex>

namespace hfloyd {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kL = kScaleMm / 1000.0;   // m
constexpr double kH = 0.012;               // saddle height above the knife edge, m
constexpr double kArm = 0.020;             // spring arm below it, m
constexpr double kSpringK = 3600.0;        // main springs, N/m
constexpr double kInertia = 3e-4;          // bridge, kg m^2
constexpr double kDamp = 0.0028;           // knife edges + springs, N m s
constexpr double kDiveMax = 0.089;         // stops, rad (5.1 deg each way: past this the low E goes slack)
constexpr double kPullMax = 0.089;
constexpr double kHandK = 400.0, kHandC = 0.6;   // a hand holding the bar: stiff, no wobble
constexpr int    kSub = 16;                // physics every 16 samples
constexpr double kDcHz = 1.5;              // DC blocker inside each string loop (pitch effect < 1 cent)

// The six real strings, low E first: 46 36 26w 17 13 10.
constexpr double kOpen[kStrings]  = { 82.41, 110.0, 146.83, 196.0, 246.94, 329.63 };
constexpr double kMu[kStrings]    = { 5.7e-3, 3.5e-3, 1.94e-3, 1.018e-3, 4.81e-4, 3.22e-4 };   // kg/m
constexpr double kCore[kStrings]  = { 0.46, 0.36, 0.30, 0.4064, 0.2794, 0.2286 };              // steel core, mm
constexpr double kT60[kStrings]   = { 9, 8, 7, 6, 6, 5 };                                       // s, open string
constexpr double kBright[kStrings] = { 0.32, 0.28, 0.22, 0.18, 0.12, 0.10 };                    // loop low-pass
constexpr bool   kFretted[kStrings] = { false, false, false, true, true, true };                // frets under G B E

// Pickup coils, mm from the bridge, for each lever position (H, S, Sus, H).
constexpr double kCoil[4][2] = { { 29.3, 46.7 }, { 72.0, 72.0 }, { 29.3, 46.7 }, { 127.3, 144.7 } };
constexpr double kRes[4][2]  = { { 2800, 1.6 }, { 4800, 2.2 }, { 2800, 1.6 }, { 3300, 1.5 } };   // coil resonance Hz, Q

inline float smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
inline float noise(uint32_t& r) {
    r ^= r << 13; r ^= r >> 17; r ^= r << 5;
    return (float)(int32_t)r / 2147483648.0f;
}
} // namespace

double fretMm(double n) { return kScaleMm * (1.0 - std::pow(2.0, -n / 12.0)); }
double fretAt(double mm) {
    mm = std::clamp(mm, 0.0, kScaleMm - 1.0);
    return -12.0 * std::log2(1.0 - mm / kScaleMm);
}

void Model::init(double sr, int strings) {
    m_sr = std::max(8000.0, sr);
    m_dt = kSub / m_sr;
    m_count = std::clamp(strings, 1, kMaxStrings);
    m_mask = m_sr > 100000 ? 32767 : 16383;
    m_w = 0; m_ctr = 0;
    double pull = 0;
    for (int i = 0; i < kMaxStrings; ++i) {
        Str& s = m_str[i];
        s = Str{};
        if (i < kStrings) {
            s.openHz = kOpen[i]; s.mu = kMu[i]; s.t60 = kT60[i]; s.bright = kBright[i]; s.fretted = kFretted[i];
            s.EA = 200e9 * kPi * std::pow(kCore[i] * 5e-4, 2);
            s.breakN = kPi * kCore[i] * kCore[i] / 4.0 * 2800.0;   // 2800 MPa plain steel
        } else {   // a string the fretboard input added: generic, 70 N, fretted
            s.openHz = 110.0; s.mu = 70.0 / std::pow(2 * kL * s.openHz, 2); s.t60 = 7; s.bright = 0.2; s.fretted = true;
            s.EA = 200e9 * kPi * std::pow(0.35 * 5e-4, 2);
            s.breakN = kPi * 0.35 * 0.35 / 4.0 * 2800.0;
        }
        s.T0 = s.T = s.mu * std::pow(2 * kL * s.openHz, 2);
        s.hz = s.openHz;
        s.buf.assign((size_t)m_mask + 1, 0.f);
        s.P = s.Pt = m_sr / s.openHz;
        s.a = (float)s.bright;
        s.rng = 0x12345u + 7919u * (uint32_t)i;
        if (i < m_count) pull += s.T0;
    }
    m_x0 = pull * kH / (kArm * kSpringK);   // springs stretched to balance the strings at rest
    m_th = m_om = 0; m_bar = 0; m_barHeld = false; m_pull = pull;
    for (Key& k : m_keys) k = Key{};
    m_scratch.assign((size_t)m_mask + 1, 0.f);
    m_lastSel = -1;
    b0 = b1 = b2 = a1 = a2 = z1 = z2 = dp = tz = hpz = hpo = c1 = c2 = 0;
    physics(0);
    for (int i = 0; i < m_count; ++i) m_str[i].P = m_str[i].Pt;
}

// ── Where the string is stopped ──────────────────────────────────────────────
void Model::stopOf(Str& s) {
    float pos = -1.f;
    for (const Finger& f : s.fingers) if (f.down && f.mm > 0.5f) pos = std::max(pos, f.mm);
    s.buzz = 0; s.extraBright = 0; s.t60Scale = 1; s.fret = 0;
    if (pos < 0) { s.stopMm = 0; s.contact = Contact::Open; return; }
    pos = std::min(pos, (float)kScaleMm - 60.f);
    if (!s.fretted) {
        // The fingertip is the stop. Flesh on the string: darker, shorter.
        s.stopMm = pos; s.contact = Contact::Fretless; s.extraBright = 0.20f; s.t60Scale = 0.55f;
        s.fret = (int)std::floor(fretAt(pos) + 0.5);
        return;
    }
    const double last = fretMm(kFrets);
    if (pos > last + kWireHalfMm) {   // past the last fret: the string is pushed onto bare wood
        s.stopMm = pos; s.contact = Contact::PastBoard; s.extraBright = 0.25f; s.t60Scale = 0.3f; s.fret = kFrets;
        return;
    }
    int n = (int)std::ceil(fretAt(std::max(0.0, (double)pos - kWireHalfMm)) - 1e-9);
    n = std::clamp(n, 1, kFrets);
    const double wire = fretMm(n), d = wire - pos;
    s.stopMm = wire; s.fret = n;
    if (std::fabs(d) <= kWireHalfMm) {
        // Right on the metal: the note is the fret's, but the finger now touches
        // the vibrating side of the wire and damps it.
        s.contact = Contact::OnWire; s.extraBright = 0.12f; s.t60Scale = 0.45f;
        return;
    }
    // Behind the wire. Close to it rings clean; far back in the slot the
    // finger cannot hold the string down on the fret and it rattles.
    const double slot = wire - fretMm(n - 1);
    const float frac = (float)std::clamp(d / slot, 0.0, 1.0);
    s.buzz = smoothstep(0.62f, 0.97f, frac);
    s.contact = s.buzz > 0.25f ? Contact::Buzz : Contact::Fret;
    s.t60Scale = 1.f - 0.35f * s.buzz;
}

// ── Mechanics: strings, bend, triggers, bridge ───────────────────────────────
void Model::physics(double dt) {
    const float kTrig = (float)std::min(1.0, dt * 40.0), kBend = (float)std::min(1.0, dt * 30.0);
    double sum = 0;
    for (int i = 0; i < m_count; ++i) {
        Str& s = m_str[i];
        if (dt > 0) {
            if (s.trigRate > 0) s.trig += std::clamp(s.trigGoal - s.trig, -s.trigRate * (float)dt, s.trigRate * (float)dt);
            for (Finger& f : s.fingers)
                if (f.down && f.speed > 0) { f.mm += std::clamp(f.goal - f.mm, -f.speed * (float)dt, f.speed * (float)dt); if (f.mm == f.goal) f.speed = 0; }
        }
        s.trigNow += (s.trig - s.trigNow) * (dt > 0 ? kTrig : 0.f);
        stopOf(s);
        if (s.bendMusical) {
            // semitones -> mm from the real tension now (bar, trigger, finger all count)
            if (dt > 0) {
                s.bendSemi += s.bendRate > 0 ? std::clamp(s.bendGoal - s.bendSemi, -s.bendRate * (float)dt, s.bendRate * (float)dt) : s.bendGoal - s.bendSemi;
                s.vibPh += (float)(2 * kPi * s.vibRate * dt);
                if (s.vibPh > 2 * kPi) s.vibPh -= (float)(2 * kPi);
            }
            const float semi = s.bendSemi + s.vibDepth * 0.5f * (1.f - std::cos(s.vibPh));
            s.bendMm = semi > 0.001f ? bendMmFor(s, semi) : 0.f;
            s.bendNow = s.bendMm;   // a hand that already knows where it is going: no extra lag
            if (s.bendGoal == 0.f && s.bendSemi == 0.f && s.vibDepth == 0.f) s.bendMusical = false;
        } else s.bendNow += (s.bendMm - s.bendNow) * (dt > 0 ? kBend : 0.f);
        const double Lv = vibratingMm(s) / 1000.0;
        double dLbend = 0;
        if (s.stopMm > 1.0 && s.bendNow != 0.f) {
            const double b = s.bendNow / 1000.0;
            dLbend = 0.5 * b * b * (1.0 / Lv + 1.0 / (s.stopMm / 1000.0));
        }
        double x = 0;   // saddle travel from the trigger, m (+ = tighter)
        if (i < kStrings) {
            // A weak trigger spring lets the bar drag the parked saddle a little
            // (fit to the MuJoCo knob study).
            x = s.trigNow * s.range * 1e-3
              + (0.16e-3 / s.strength) * (m_th / kDiveMax) * (1.0 - std::min(1.0, (double)std::fabs(s.trigNow)));
        }
        s.T = std::max(0.0, s.T0 + s.EA * (x - kH * m_th + dLbend) / kL);
        // The trigger saddles carry their own pull on balance springs (the study:
        // other strings move < 0.5 cent), but a bend pulls through the locked saddle.
        sum += std::max(0.0, s.T0 + s.EA * (-kH * m_th + dLbend) / kL);
        const double f = s.T > 0.05 ? std::sqrt(s.T / s.mu) / (2.0 * Lv) * (1.0 + 0.0015 * s.env * s.env) : 0.0;
        s.hz = f;
        s.Pt = std::clamp(m_sr / std::max(f, 12.0), 8.0, (double)m_mask - 8.0);
        const float damp = std::max(s.mute, s.relax);
        s.a = std::clamp((float)s.bright + s.extraBright + 0.45f * damp, 0.f, 0.93f);
        double t60 = s.t60 * s.t60Scale * (1.0 - 0.97 * damp);
        s.g = (float)std::pow(10.0, -3.0 / (std::max(0.02, t60) * std::max(f, 12.0)));
        if (s.T < 3.0) s.g *= 0.97f;   // slack: it flaps and dies
        // The loop low-pass delays the wave: take its phase delay at this pitch off
        // the line, or every note is flat by it. (The DC blocker's lead only moves
        // the fundamental of the lowest notes, by under a cent at 1.5 Hz: the
        // partials that set the heard pitch are untouched, so it stays uncorrected.)
        {
            const double w = 2 * kPi / s.Pt;
            const std::complex<double> z1 = std::polar(1.0, -w);
            s.dly = -std::arg((1.0 - (double)s.a) / (1.0 - (double)s.a * z1)) / w;
        }
    }
    m_pull = sum;
    if (dt <= 0) return;
    if (m_barRate > 0) m_bar += std::clamp(m_barGoal - m_bar, -m_barRate * (float)dt, m_barRate * (float)dt);
    else m_bar = m_barGoal;
    float bar = m_bar;
    if (m_wobDepth > 0) {   // the hand shakes the bar around where it is
        m_wobPh += (float)(2 * kPi * m_wobRate * dt);
        if (m_wobPh > 2 * kPi) m_wobPh -= (float)(2 * kPi);
        bar = std::clamp(bar + m_wobDepth * std::sin(m_wobPh), -1.f, 1.f);
    }
    const bool held = m_barHeld || m_wobDepth > 0;
    const double target = bar > 0 ? bar * kDiveMax : bar * kPullMax;
    const double hand = held ? kHandK * (target - m_th) - kHandC * m_om : 0.0;
    const double spring = std::max(0.0, kSpringK * (m_x0 + kArm * m_th));
    m_barT = hand;
    m_om += (kH * sum - kArm * spring + hand - kDamp * m_om) / kInertia * dt;
    m_th += m_om * dt;
    if (m_th > kDiveMax) { m_th = kDiveMax; m_om *= -0.3; }
    if (m_th < -kPullMax) { m_th = -kPullMax; m_om *= -0.3; }
}

// ── Waveguide helpers ────────────────────────────────────────────────────────
float Model::rd(const Str& s, double delay) const {
    delay = std::max(2.0, delay);
    const double r = (double)m_w - delay;
    const double fl = std::floor(r);
    const int i = (int)fl;
    const float f = (float)(r - fl);
    const float* b = s.buf.data();
    const int m = m_mask;
    const float p0 = b[(i - 1) & m], p1 = b[i & m], p2 = b[(i + 1) & m], p3 = b[(i + 2) & m];
    return p1 + 0.5f * f * (p2 - p0 + f * (2.f * p0 - 5.f * p1 + 4.f * p2 - p3 + f * (3.f * (p1 - p2) + p3 - p0)));
}

// The string's shape the instant the pick (or finger) lets go: a triangle with
// its apex at the pick point, as one round trip of the loop. The pick spot sets
// the comb (partials with a node there are missing); smooth is pick softness.
void Model::excite(Str& s, float vel, float fromBridgeMm, float smooth, float click) {
    const int P = std::max(4, (int)std::lround(s.Pt));
    const float be = std::clamp(fromBridgeMm / (float)vibratingMm(s), 0.04f, 0.5f);
    float z = 0;
    for (int n = 0; n < P; ++n) {
        const float t = (float)n / P, u = t < 0.5f ? 2 * t : 2 - 2 * t;
        const float sh = (u < be ? u / be : (1 - u) / (1 - be)) * (t < 0.5f ? 1.f : -1.f);
        z += (sh + 0.04f * noise(s.rng) - z) * (1 - smooth);
        s.buf[(size_t)((m_w - P + n) & m_mask)] += z * vel * 0.8f;
    }
    // A hard contact (a finger hitting fret metal) adds a short broadband tick.
    for (int n = 0; n < std::min(P, 24) && click > 0; ++n)
        s.buf[(size_t)((m_w - P + n) & m_mask)] += click * vel * noise(s.rng) * (1.f - n / 24.f);
    s.env = std::max(s.env, vel * 0.6f);
}

// Keep only the partials that are multiples of n: average one period with itself
// shifted by P/n, 2P/n ... Every other partial cancels. amount < 1 leaves a trace.
void Model::keepHarmonic(Str& s, int n, float amount) {
    const int P = std::max(4, (int)std::lround(s.Pt));
    if (n < 2 || P < 2 * n) return;
    auto at = [&](double k) {   // the loop sample k (fractional) back from the write head
        k -= P * std::floor(k / P);
        const int i0 = (int)k; const float fr = (float)(k - i0);
        const float a = s.buf[(size_t)((m_w - P + i0) & m_mask)], b = s.buf[(size_t)((m_w - P + (i0 + 1) % P) & m_mask)];
        return a + fr * (b - a);
    };
    double before = 0, after = 0;
    for (int k = 0; k < P; ++k) {
        float acc = 0;
        for (int j = 0; j < n; ++j) acc += at(k + (double)P * j / n);
        m_scratch[(size_t)k] = acc / n;
        const float v = s.buf[(size_t)((m_w - P + k) & m_mask)];
        before += (double)v * v;
    }
    for (int k = 0; k < P; ++k) {
        float& v = s.buf[(size_t)((m_w - P + k) & m_mask)];
        v = amount * m_scratch[(size_t)k] + (1 - amount) * v;
        after += (double)v * v;
    }
    // A squealie is played hot: bring the level back (the amp's gain does the rest).
    if (after > 1e-12) {
        const float g = (float)std::min(4.0, std::sqrt(before / after) * 0.8);
        for (int k = 0; k < P; ++k) s.buf[(size_t)((m_w - P + k) & m_mask)] *= g;
    }
}

// ── Right hand ───────────────────────────────────────────────────────────────
void Model::pluck(int i, float vel, float pickMm) {
    if (i < 0 || i >= m_count) return;
    Str& s = m_str[i];
    vel = std::clamp(vel, 0.02f, 1.f);
    s.relax = 0;
    physics(0);
    const float spot = pickMm > 0 ? pickMm : knobs.pickMm;
    // The pick lands on a ringing string first: it stops most of what was there.
    if (s.env > 1e-4f) for (int k = 0; k <= m_mask; ++k) s.buf[(size_t)k] *= 0.35f;
    excite(s, vel, spot, 0.25f + 0.5f * (1 - vel));
}

void Model::pinch(int i, float vel, float pickMm, int harmonic) {
    if (i < 0 || i >= m_count) return;
    pluck(i, vel, pickMm);
    Str& s = m_str[i];
    const float spot = pickMm > 0 ? pickMm : knobs.pickMm;
    const int n = harmonic >= 2 ? harmonic : std::clamp((int)std::lround(vibratingMm(s) / spot), 2, 16);
    keepHarmonic(s, n, 0.97f);
}

void Model::mute(int i, float amount) { if (i >= 0 && i < m_count) m_str[i].mute = std::clamp(amount, 0.f, 1.f); }
void Model::release(int i, float amount) { if (i >= 0 && i < m_count) m_str[i].relax = std::clamp(amount, 0.f, 1.f); }

// ── Left hand ────────────────────────────────────────────────────────────────
void Model::press(int i, int finger, float mm) {
    if (i < 0 || i >= m_count || finger < 0 || finger >= kMaxFingers) return;
    mm = std::clamp(mm, 0.f, (float)kScaleMm - 60.f);
    m_str[i].fingers[finger] = Finger{ true, mm, mm, 0.f };
    m_str[i].relax = 0;
}

float Model::fingerSpot(int i, float fret) const {
    if (fret <= 0.02f) return 0.f;
    if (i >= 0 && i < m_count && m_str[i].fretted) {
        const int n = std::max(1, (int)std::ceil(fret - 1e-4f));
        return (float)(fretMm(n) - (fretMm(n) - fretMm(n - 1)) * 0.33);
    }
    return (float)fretMm(fret);
}

void Model::pressFret(int i, int finger, float fret) {
    if (i < 0 || i >= m_count) return;
    if (fret <= 0.02f) { lift(i, finger); return; }
    press(i, finger, fingerSpot(i, fret));
}

void Model::lift(int i, int finger, float snap) {
    if (i < 0 || i >= m_count || finger < 0 || finger >= kMaxFingers) return;
    Str& s = m_str[i];
    if (!s.fingers[finger].down) return;
    const double oldStop = s.stopMm;
    s.fingers[finger].down = false;
    if (snap > 0) {
        physics(0);
        // A pull-off plucks the string where the finger was, sideways.
        const float from = (float)(vibratingMm(s) - std::max(4.0, oldStop - s.stopMm));
        excite(s, std::clamp(snap, 0.f, 1.f) * 0.6f, std::max(8.f, from), 0.4f);
    }
}

void Model::liftAll(int i) {
    if (i < 0 || i >= m_count) return;
    for (Finger& f : m_str[i].fingers) f.down = false;
    m_str[i].bendMm = 0; m_str[i].bendMusical = false; m_str[i].vibDepth = 0; m_str[i].bendGoal = m_str[i].bendSemi = 0;
}

void Model::tap(int i, int finger, float mm, float vel) {
    if (i < 0 || i >= m_count) return;
    press(i, finger, mm);
    Str& s = m_str[i];
    physics(0);
    vel = std::clamp(vel, 0.05f, 1.f);
    const float Lv = (float)vibratingMm(s);
    switch (s.contact) {
        case Contact::OnWire:   excite(s, vel * 0.75f, Lv - 6.f, 0.12f, 0.35f); break;    // finger hits the metal: sharp, bright
        case Contact::Fret:     excite(s, vel * 0.55f, Lv - 14.f, 0.40f); break;   // flesh pushes the string onto the wire
        case Contact::Buzz:     excite(s, vel * 0.35f, Lv - 20.f, 0.55f); break;   // too far back: weak, rattles
        case Contact::Fretless: excite(s, vel * 0.40f, Lv - 10.f, 0.60f); break;   // onto wood: a thud
        default:                excite(s, vel * 0.30f, Lv - 10.f, 0.60f); break;
    }
}

void Model::bend(int i, float mm) { if (i >= 0 && i < m_count) { m_str[i].bendMusical = false; m_str[i].vibDepth = 0; m_str[i].bendMm = std::clamp(mm, -25.f, 25.f); } }

float Model::bendMmFor(const Str& s, float st) const {
    if (st <= 0 || s.stopMm <= 1.0) return 0.f;   // an open string has nothing to push against
    const double Lv = vibratingMm(s) / 1000.0, stop = s.stopMm / 1000.0;
    const double geo = 0.5 * (1.0 / Lv + 1.0 / stop);
    // A player bends by ear: to the note it had BEFORE the bend pulled the floating
    // bridge forward. So aim at that, and push as far as it takes now the bridge leans.
    double sumEA = 0;
    for (int k = 0; k < m_count; ++k) sumEA += m_str[k].EA;
    const double Krot = kH * kH * sumEA / kL + kArm * kArm * kSpringK;            // bridge stiffness, N m / rad
    const double bNow = s.bendNow / 1000.0, dLnow = 0.5 * bNow * bNow * (1.0 / Lv + 1.0 / stop);
    const double thRef = m_th - kH * s.EA * dLnow / kL / Krot;                     // where it sat without this bend
    auto tension = [&](double th) {
        double x = 0;
        if (&s - m_str < kStrings)
            x = s.trigNow * s.range * 1e-3 + (0.16e-3 / s.strength) * (th / kDiveMax) * (1.0 - std::min(1.0, (double)std::fabs(s.trigNow)));
        return std::max(0.05, s.T0 + s.EA * (x - kH * th) / kL);
    };
    const double Twant = tension(thRef) * std::pow(2.0, st / 6.0);
    const double dL = (Twant - tension(m_th)) * kL / s.EA;
    return (float)(std::sqrt(std::max(0.0, dL / geo)) * 1000.0);
}

float Model::bendForSemitones(int i, float st) {
    if (i < 0 || i >= m_count || st <= 0) return 0.f;
    Str& s = m_str[i];
    stopOf(s);   // the fingers may have moved since the last physics step
    return bendMmFor(s, st);
}

void Model::setOpenHz(int i, float hz) {
    if (i < 0 || i >= m_count || hz < 15.f) return;
    Str& s = m_str[i];
    s.openHz = hz;
    s.T0 = s.mu * std::pow(2 * kL * hz, 2);
    // The player re-zeroes the claw after a retune, as on any Floyd.
    double pull = 0;
    for (int k = 0; k < m_count; ++k) pull += m_str[k].T0;
    m_x0 = pull * kH / (kArm * kSpringK);
}

// ── Tremolo ──────────────────────────────────────────────────────────────────
void Model::setBar(float push, bool held, float seconds) {
    m_barGoal = std::clamp(push, -1.f, 1.f); m_barHeld = held;
    m_barRate = seconds > 0 ? std::max(0.05f, std::fabs(m_barGoal - m_bar)) / seconds : 0.f;
    if (!held) { m_bar = m_barGoal = 0; m_barRate = 0; }   // let go: the springs do the rest
}
void Model::barWobble(float depth, float rate) { m_wobDepth = std::clamp(depth, 0.f, 1.f); m_wobRate = std::clamp(rate, 0.5f, 15.f); }
void Model::setTrigger(int i, float pull, float seconds) {
    if (i < 0 || i >= kStrings || i >= m_count) return;
    Str& s = m_str[i];
    s.trigGoal = std::clamp(pull, -1.f, 1.f);
    if (seconds > 0) s.trigRate = std::max(0.05f, std::fabs(s.trigGoal - s.trig)) / seconds;
    else { s.trigRate = 0; s.trig = s.trigGoal; }
}
void Model::bendTo(int i, float semi, float seconds) {
    if (i < 0 || i >= m_count) return;
    Str& s = m_str[i];
    if (!s.bendMusical) { s.bendMusical = true; s.bendSemi = 0; }
    s.bendGoal = std::clamp(semi, 0.f, 4.f);
    s.bendRate = seconds > 0 ? std::max(0.05f, std::fabs(s.bendGoal - s.bendSemi)) / seconds : 0.f;
}
void Model::vibrato(int i, float depth, float rate) {
    if (i < 0 || i >= m_count) return;
    Str& s = m_str[i];
    if (!s.bendMusical) { s.bendMusical = true; s.bendSemi = 0; s.bendGoal = 0; }
    s.vibDepth = std::clamp(depth, 0.f, 2.f); s.vibRate = std::clamp(rate, 0.5f, 12.f);
}
void Model::slideTo(int i, int finger, float mm, float seconds) {
    if (i < 0 || i >= m_count || finger < 0 || finger >= kMaxFingers) return;
    Finger& f = m_str[i].fingers[finger];
    mm = std::clamp(mm, 0.f, (float)kScaleMm - 60.f);
    if (!f.down || seconds <= 0) { press(i, finger, mm); return; }
    f.goal = mm; f.speed = std::max(1.f, std::fabs(mm - f.mm)) / seconds;
    m_str[i].relax = 0;
}
void Model::setTriggerRange(int i, float mm) { if (i >= 0 && i < kStrings) m_str[i].range = std::clamp(mm, 0.3f, 1.5f); }
void Model::setTriggerStrength(int i, float n) { if (i >= 0 && i < kStrings) m_str[i].strength = std::clamp(n, 0.3f, 4.f); }

// ── Piano ────────────────────────────────────────────────────────────────────
void Model::pianoKey(int k, bool down, float vel) {
    if (k < 0 || k >= kPianoKeys) return;
    Key& K = m_keys[k];
    if (down) {
        K.hz = (float)(261.63 * std::pow(2.0, k / 12.0 + std::clamp(knobs.pianoOct, -2, 2)));
        K.vel = std::clamp(vel, 0.05f, 1.f); K.t = 0; K.down = true; K.on = true; K.damp = 1;
        for (float& p : K.ph) p = 0;
    } else K.down = false;
}

void Model::setRes(int sel) {
    const double f0 = kRes[sel][0], Q = kRes[sel][1], wn = 2 * kPi * f0 / m_sr, al = std::sin(wn) / (2 * Q), cs = std::cos(wn), a0 = 1 + al;
    b0 = (1 - cs) / 2 / a0; b1 = (1 - cs) / a0; b2 = b0; a1 = -2 * cs / a0; a2 = (1 - al) / a0;
    m_lastSel = sel;
}

// ── Audio ────────────────────────────────────────────────────────────────────
void Model::render(float* out, int frames) {
    const int sel = m_pickup;
    if (sel != m_lastSel) setRes(sel);
    const bool sus = knobs.sustain || sel == Sus;
    const double rate = 48000.0 / m_sr;   // per-sample constants were tuned at 48 kHz
    const double tcut = 800.0 * std::pow(20.0, (double)std::clamp(knobs.tone, 0.f, 1.f));
    const double ta = std::exp(-2 * kPi * tcut / m_sr);
    const double gn = std::clamp(knobs.gain[sel], 0.f, 1.f), dr = 1 + gn * gn * 24;
    const double level = std::clamp(knobs.amp[sel], 0.f, 1.f) * std::clamp(knobs.volume, 0.f, 1.f) * 1.6 / std::sqrt(dr);
    const double hpa = std::exp(-2 * kPi * 80 / m_sr), cab = std::exp(-2 * kPi * (knobs.cab ? 5500.0 : 14000.0) / m_sr);
    const float target = 0.1f + 0.5f * std::clamp(knobs.susDrive, 0.f, 1.f), hm = sus ? std::clamp(knobs.susHarmonic, 0.f, 1.f) : 0.f;
    const float kP = (float)(1.0 - std::exp(-1.0 / (m_sr * 0.0012)));
    const float envUp = (float)(0.01 * rate), envDown = (float)(0.0004 * rate), couple = (float)(0.0006 * rate);
    const double pd = 1 + knobs.pianoGain * knobs.pianoGain * 16;
    const int ncoil = sel == Single ? 1 : 2;
    const float dcR = (float)std::exp(-2 * kPi * kDcHz / m_sr);
    for (int j = 0; j < frames; ++j) {
        if (--m_ctr <= 0) { m_ctr = kSub; physics(m_dt); }
        float sum = 0, e2 = 0;
        for (int i = 0; i < m_count; ++i) { sum += m_str[i].last; e2 += m_str[i].env * m_str[i].env; }
        // Sustainer: ONE driver coil fed by the pickup, so every string gets the
        // same push in time with its own motion, set by the level of all of them.
        // Below a gate (the strings are muted) it stops: it never lifts the hiss.
        const float allLevel = std::sqrt(e2);
        const bool drive = sus && allLevel > 0.02f;
        const float push = drive ? (target - allLevel) * (hm > 0.02f ? 0.4f : 0.04f) : 0.f;
        double mix = 0;
        for (int i = 0; i < m_count; ++i) {
            Str& s = m_str[i];
            s.P += (s.Pt - s.P) * kP;
            // The loop low-pass delays the wave too: take its phase delay at this
            // pitch off the line, or every note is flat by it.
            const float x = rd(s, std::max(4.0, s.P - s.dly));
            s.lp = (1 - s.a) * x + s.a * s.lp;
            float y = s.lp;
            if (hm > 0.02f) y = (1 - hm) * y + hm * 0.5f * (y + rd(s, s.P * 0.5));
            float g = s.g;
            if (drive && s.hz > 0 && s.mute < 0.5f && s.relax < 0.5f)
                g = std::min(hm > 0.02f ? 1.03f : 1.004f, s.g + push);
            float o = y * g + (sum - s.last) * couple;
            // No DC in a string: with the sustainer's gain above 1 it would grow.
            { const float h = o - s.hx + dcR * s.hy; s.hx = o; s.hy = h; o = h; }
            if (s.buzz > 0.f) {
                // The string slaps the next fret on its way down: one-sided clip + rattle.
                constexpr float lim = 0.05f;
                if (o < -lim) {
                    const float over = -lim - o;
                    o = -lim - over * (1.f - 0.85f * s.buzz) + s.buzz * over * 0.6f * noise(s.rng);
                }
            }
            o = std::clamp(o, -1.5f, 1.5f);
            s.buf[(size_t)(m_w & m_mask)] = o;
            s.last = o;
            const float ab = std::fabs(o);
            s.env += (ab - s.env) * (ab > s.env ? envUp : envDown);
            // Magnetic pickup: senses the string a coil's distance from the bridge.
            const double Lv = vibratingMm(s);
            for (int q = 0; q < ncoil; ++q) {
                const double c = std::min(kCoil[sel][q], Lv * 0.95);
                mix += (o - rd(s, std::max(2.0, c / Lv * s.P))) / ncoil;
            }
        }
        m_w = (m_w + 1) & m_mask;
        const double df = (mix - dp) * 14.0 / rate;   // the coil reads velocity
        dp = mix;
        const double br = b0 * df + z1; z1 = b1 * df - a1 * br + z2; z2 = b2 * df - a2 * br;
        tz = (1 - ta) * br + ta * tz;

        // Mini piano: hammer, eight stretched partials, each dying at its own rate.
        double pn = 0;
        for (Key& K : m_keys) {
            if (!K.on) continue;
            const double t = K.t;
            double v = 0;
            for (int n = 1; n <= 8; ++n) {
                const double fn = K.hz * n * std::sqrt(1 + 3e-4 * n * n);
                if (fn > m_sr * 0.45) break;
                K.ph[n - 1] += (float)(2 * kPi * fn / m_sr);
                if (K.ph[n - 1] > 2 * kPi) K.ph[n - 1] -= (float)(2 * kPi);
                const double amp = std::pow((double)n, -1.3) * std::exp(-(n - 1) * (1.15 - K.vel));
                const double tau = 1.6 / (1 + 0.45 * n);
                v += amp * std::sin(K.ph[n - 1]) * (0.75 * std::exp(-t / tau) + 0.25 * std::exp(-t / (tau * 6)));
            }
            v += K.vel * 0.15 * noise(m_rng) * std::exp(-t / 0.004);   // felt on string
            if (!K.down) K.damp *= (float)std::exp(-1.0 / (0.05 * m_sr));
            pn += v * K.vel * K.damp;
            K.t += 1.0 / m_sr;
            if (K.damp < 1e-4f || K.t > 12) K.on = false;
        }
        const double pre = std::tanh(tz * dr) * level + std::tanh(pn * 0.35 * pd) * knobs.pianoAmp * 0.7 / std::sqrt(pd);
        hpo = hpa * (hpo + pre - hpz); hpz = pre;
        c1 = (1 - cab) * hpo + cab * c1; c2 = (1 - cab) * c1 + cab * c2;
        out[j] = (float)std::tanh(c2);
    }
}

View Model::view() const {
    View v;
    v.barInput = m_bar; v.barDeg = (float)(m_th * 180.0 / kPi);
    v.springMm = (float)((m_x0 + kArm * m_th) * 1000.0);
    v.springN = (float)std::max(0.0, kSpringK * (m_x0 + kArm * m_th));
    v.stringPullN = (float)m_pull;
    v.pickup = m_pickup; v.sustainOn = knobs.sustain || m_pickup == Sus; v.pianoOct = knobs.pianoOct;
    v.stringCount = m_count;
    for (int k = 0; k < kPianoKeys; ++k) if (m_keys[k].down) v.pianoKeys |= 1u << k;
    for (int i = 0; i < m_count; ++i) {
        const Str& s = m_str[i];
        StringView& o = v.s[i];
        o.hz = (float)s.hz; o.openHz = (float)s.openHz; o.tension = (float)s.T; o.breakPct = (float)(s.T / s.breakN * 100.0);
        o.level = s.env; o.stopMm = (float)s.stopMm; o.contact = (int32_t)s.contact; o.fret = s.fret; o.buzz = s.buzz;
        o.bendMm = s.bendNow; o.trigger = s.trigNow; o.saddleMm = s.trigNow * s.range; o.mute = std::max(s.mute, s.relax); o.vibrato = s.vibDepth;
        o.fretted = s.fretted; o.active = s.env > 1e-4f;
        for (const Finger& f : s.fingers) if (f.down && o.fingerCount < kMaxFingers) o.fingers[o.fingerCount++] = f.mm;
    }
    return v;
}

} // namespace hfloyd
