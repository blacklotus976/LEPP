// CabMic.h -- the guitar cabinet and the microphones, built from GEOMETRY and acoustics, not from a stored recording.
//
// What a real miked cabinet is, and what this models (all of it a handful of biquads and a few short delay taps: a few KB
// of memory, no impulse response, no FFT):
//
//   1. THE SPEAKER. A cone driver is a 2nd-order high-pass at its resonance (free air / box), a few breakup peaks in the
//      upper mids where the cone stops moving as one piece, and a steep roll-off (the voice coil's inductance, 4th order).
//      SPEAKER picks one of six voicings. (They are typical of their CLASS, not measurements of a product.)
//   2. THE ENCLOSURE. Cone positions (1, 2, 4 or 8 cones), the baffle step (a baffle of width W loses 6 dB below about
//      115 / W Hz: the sound wraps round it), a closed box's resonance, an open back's rear wave cancelling the bass.
//   3. THE MICROPHONE'S PLACE. The microphone is a point in space in front of the cabinet. Every cone is a source at its
//      own distance r_i: a delay (r_i - r_min)/c and a level r_min/r_i. Those taps summed are the 4x12's comb filter, and they
//      move when you move the microphone. A piston-shaped cone radiates 2 J1(ka sin t)/(ka sin t) at an angle t off its axis:
//      high frequencies fall away off-axis. That one law gives both POSITION (the cap is on the axis, the edge is 45-70
//      degrees off it: darker) and ANGLE. The cone's dust cap adds a presence peak at the centre.
//   4. DISTANCE. A pressure-gradient (cardioid, figure-8) microphone close to a source boosts the bass: its response is
//      1 + beta / (j k r) with k = 2 pi f / c, i.e. sqrt(1 + (beta c / (2 pi f r))^2): +15 dB at 100 Hz at 5 cm for a
//      cardioid (beta = 1/2), more for a ribbon (beta = 1). Far away there is no boost and the ROOM arrives: four
//      reflections (floor, ceiling, back wall, side wall) by the image-source method (Allen & Berkley 1979), delay and
//      level straight from the distances.
//   5. THE MICROPHONE ITSELF. Four types, each a few filters (presence peaks, roll-offs, the pattern).
//   6. A SECOND MICROPHONE. Its own type, distance and angle. BLEND sums the two (their delay difference is the phase
//      interaction every engineer listens for), STEREO puts one in each ear.
//
// Everything is computed from the knobs when a knob moves (design()); the audio path is delays, one-poles and biquads.
// The mid-band level (300 Hz - 3 kHz, as an RMS over 20 log-spaced frequencies) is held at unity whatever you pick, so changing a
// microphone changes the colour, not the loudness. (Not the level at one frequency: a comb filter can put a notch exactly there.)
#pragma once
#include "../AmpDsp.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>

namespace cabmic {

constexpr double kC = 343.0;                       // speed of sound, m/s
constexpr double kPi = 3.14159265358979323846;
constexpr int kGrid = 20;                          // the mid-band grid used to hold the level
inline double gridHz(int k) { return 300.0 * std::pow(10.0, (double)k / (kGrid - 1)); }   // 300 Hz .. 3 kHz

enum Kind { kPeak, kLowShelf, kHighShelf, kLowPass, kHighPass };
struct FSpec { int kind; double f, db, q; };

// ── the speakers: resonance, breakup peaks, roll-off, and the effective radiating radius (for the directivity law) ──
struct SpeakerSpec { const char* name; double fs, resDb, resQ; FSpec pk[3]; double lpHz, aEff; };
inline const SpeakerSpec* speakerTable(int& n) {
    static const SpeakerSpec t[] = {
        { "Vintage 25 (warm)",        95.0, 4.0, 1.2, { { kPeak, 1800, 3.5, 1.0 }, { kPeak, 3100, 2.0, 2.0 }, { kPeak, 4400, -4.0, 2.0 } }, 4600.0, 0.070 },
        { "Modern 60 (bright)",       80.0, 3.5, 1.1, { { kPeak, 2400, 3.0, 1.0 }, { kPeak, 3600, 6.0, 1.6 }, { kPeak, 5000, 3.0, 2.5 } }, 6000.0, 0.065 },
        { "British 75 (mid-forward)", 85.0, 4.0, 1.1, { { kPeak, 2000, 4.0, 0.9 }, { kPeak, 3300, 5.0, 1.5 }, { kPeak, 4800, -3.0, 2.0 } }, 5200.0, 0.068 },
        { "Alnico blue (chimey)",    100.0, 2.5, 1.0, { { kPeak, 2600, 4.0, 1.2 }, { kPeak, 3900, 2.5, 2.0 }, { kPeak, 5200, 0.0, 1.0 } }, 4200.0, 0.070 },
        { "Jazz 12 (clean, wide)",    70.0, 2.0, 0.9, { { kPeak, 3000, 2.0, 0.9 }, { kPeak, 6000, 2.0, 1.0 }, { kPeak, 8000, 0.0, 1.0 } }, 7500.0, 0.075 },
        { "Bass 10 (punchy)",         55.0, 5.0, 1.0, { { kPeak,  900, 3.0, 1.0 }, { kPeak, 2200, 3.0, 1.5 }, { kPeak, 3000, 0.0, 1.0 } }, 3800.0, 0.050 },
    };
    n = (int)(sizeof t / sizeof t[0]); return t;
}

// ── the enclosures: where the cones are (metres, from the front centre), how wide the baffle is, open or closed ──
struct Enclosure { const char* name; int cones; float xy[8][2]; double width; bool open; int speaker; double coneR; };
inline const Enclosure* enclosureTable(int& n) {
    static const Enclosure t[] = {
        { "1x12",      1, { { 0, 0 } }, 0.55, false, 3, 0.15 },
        { "2x12",      2, { { -0.17f, 0 }, { 0.17f, 0 } }, 0.80, false, 0, 0.15 },
        { "4x12",      4, { { -0.17f, 0.17f }, { 0.17f, 0.17f }, { -0.17f, -0.17f }, { 0.17f, -0.17f } }, 0.80, false, 1, 0.15 },
        { "open back", 2, { { -0.17f, 0 }, { 0.17f, 0 } }, 0.75, true, 2, 0.15 },
        { "8x10 bass", 8, { { -0.14f, 0.42f }, { 0.14f, 0.42f }, { -0.14f, 0.14f }, { 0.14f, 0.14f }, { -0.14f, -0.14f }, { 0.14f, -0.14f }, { -0.14f, -0.42f }, { 0.14f, -0.42f } }, 0.62, false, 5, 0.12 },
    };
    n = (int)(sizeof t / sizeof t[0]); return t;
}

// ── the microphones: pattern (beta = the pressure-gradient part: 0.5 cardioid, 1 figure-8) and their own colour ──
struct MicSpec { const char* name; double beta; int n; FSpec f[5]; };
inline const MicSpec* micTable(int& n) {
    static const MicSpec t[] = {
        { "Dynamic cardioid (57-style)", 0.5, 4, { { kHighPass, 70, 0, 0.707 }, { kPeak, 2800, 2.5, 0.9 }, { kPeak, 5600, 5.5, 1.3 }, { kLowPass, 12500, 0, 0.6 } } },
        { "Dynamic large (421-style)",   0.5, 5, { { kHighPass, 45, 0, 0.707 }, { kPeak, 90, 2.0, 0.8 }, { kPeak, 500, -3.0, 0.8 }, { kPeak, 4500, 3.0, 0.8 }, { kLowPass, 15000, 0, 0.6 } } },
        { "Ribbon (121-style)",          1.0, 4, { { kHighPass, 40, 0, 0.707 }, { kPeak, 150, 2.0, 0.7 }, { kPeak, 5200, -2.0, 1.0 }, { kLowPass, 8500, 0, 0.7 } } },
        { "Condenser (large)",           0.5, 3, { { kHighPass, 30, 0, 0.707 }, { kHighShelf, 9000, 2.5, 1.0 }, { kLowPass, 19000, 0, 0.6 } } },
    };
    n = (int)(sizeof t / sizeof t[0]); return t;
}

inline Biquad makeFilter(const FSpec& s, double sr) {
    const double f = std::clamp(s.f, 10.0, sr * 0.45);
    switch (s.kind) {
        case kPeak:      return Biquad::peaking(sr, f, s.db, s.q);
        case kLowShelf:  return Biquad::lowShelf(sr, f, s.db);
        case kHighShelf: return Biquad::highShelf(sr, f, s.db);
        case kLowPass:   return Biquad::lowpass(sr, f, s.q);
        default:         return Biquad::highpass(sr, f, s.q);
    }
}
// H(e^{j 2 pi f / fs}) of a biquad (for the 1 kHz level reference and for the tests)
inline std::complex<double> response(const Biquad& q, double hz, double sr) {
    const double w = 2.0 * kPi * hz / sr; const std::complex<double> z1 = std::polar(1.0, -w), z2 = std::polar(1.0, -2.0 * w);
    return (q.b0 + q.b1 * z1 + q.b2 * z2) / (1.0 + q.a1 * z1 + q.a2 * z2);
}

class CabMic {
public:
    struct Params {
        int enclosure = 2, speaker = 0 /* 0 = the enclosure's own */, micType = 0;
        float micPos = 0.35f /* 0 cap .. 1 edge of the cone */, micDistCm = 5.0f, micAngle = 0.0f /* degrees off the cone's axis */;
        int mic2Mode = 0 /* 0 off, 1 blend, 2 stereo */, mic2Type = 2; float mic2DistCm = 20.0f, mic2Angle = 25.0f, mic2Level = 0.7f;
        float room = 0.0f, width = 0.25f, lowCut = 80.0f, highCut = 5200.0f;
    };

    void init(double sampleRate) {
        sr = sampleRate;
        int sz = 1; while ((double)sz < 0.03 * sr + 8) sz <<= 1;   // the reflections reach 12-15 ms; 30 ms of ring, a power of two
        for (Voice& v : vox) { v.ring.assign((size_t)sz, 0.0f); v.mask = sz - 1; v.w = 0; }
        smoothK = (float)(1.0 - std::exp(-1.0 / (0.03 * sr)));
        reset();
    }
    void reset() {
        for (Voice& v : vox) { std::fill(v.ring.begin(), v.ring.end(), 0.0f); v.w = 0; for (auto& q : v.sp) q.reset(); resetPath(v.pa); resetPath(v.pb); }
        firstDesign = true;
    }
    int ringBytes() const { return (int)(vox[0].ring.size() * 2 * sizeof(float)); }

    // New knobs: recompute every coefficient and tap. Filter memories are kept; the taps glide (30 ms) to their new places.
    void design(const Params& p) {
        int ne, ns, nm; const Enclosure* E = enclosureTable(ne); const SpeakerSpec* S = speakerTable(ns); const MicSpec* M = micTable(nm);
        const Enclosure& enc = E[std::clamp(p.enclosure, 0, ne - 1)];
        const SpeakerSpec& spk = S[std::clamp(p.speaker > 0 ? p.speaker - 1 : enc.speaker, 0, ns - 1)];
        // ── the speaker + enclosure chain ──
        std::array<Biquad, 9> sc; int n = 0;
        sc[(size_t)n++] = Biquad::highpass(sr, std::max(20.0, 0.8 * spk.fs), 0.9);                               // 2nd-order high-pass at the resonance
        sc[(size_t)n++] = Biquad::peaking(sr, 1.15 * spk.fs, spk.resDb + (enc.open ? -1.5 : 0.0), spk.resQ);   // the resonance's hump
        sc[(size_t)n++] = Biquad::highpass(sr, std::clamp((double)p.lowCut, 20.0, 400.0), 0.707);                 // the player's LOW CUT
        { // baffle step: below ~115/W the baffle loses 6 dB (a low shelf; the open back also loses its bass to the rear wave)
            const double fb = std::clamp(115.0 / enc.width, 60.0, 400.0);
            sc[(size_t)n++] = Biquad::lowShelf(sr, fb, enc.open ? -8.0 : -5.0);
        }
        for (const FSpec& f : spk.pk) if (std::fabs(f.db) > 0.05) sc[(size_t)n++] = makeFilter(f, sr);
        const double lp = std::clamp(std::min(spk.lpHz, (double)p.highCut), 1500.0, std::min(12000.0, sr * 0.45));
        sc[(size_t)n++] = Biquad::lowpass(sr, lp, 0.5412); sc[(size_t)n++] = Biquad::lowpass(sr, lp, 1.3066);   // 4th-order Butterworth
        std::array<std::complex<double>, kGrid> spkH;
        for (int g = 0; g < kGrid; ++g) { std::complex<double> h(1.0, 0.0); for (int i = 0; i < n; ++i) h *= response(sc[(size_t)i], gridHz(g), sr); spkH[(size_t)g] = h; }
        for (Voice& v : vox) { for (int i = 0; i < n; ++i) v.sp[(size_t)i].setCoefs(sc[(size_t)i]); for (int i = n; i < 9; ++i) v.sp[(size_t)i] = Biquad::identity(); }
        nsp = n;

        // ── the microphones ──
        const bool two = p.mic2Mode != 0;
        micAmode = p.mic2Mode; blendNorm = 1.0f / std::sqrt(1.0f + std::clamp(p.mic2Level, 0.0f, 1.5f) * std::clamp(p.mic2Level, 0.0f, 1.5f)); solo = !two && p.room <= 0.0005f; width = std::clamp(p.width, 0.0f, 1.0f); level2 = std::clamp(p.mic2Level, 0.0f, 1.5f);
        const double roomRho = 0.85 * std::clamp((double)p.room, 0.0, 1.0);
        for (Voice& v : vox) {
            designPath(v.pa, enc, spk, M[std::clamp(p.micType, 0, nm - 1)], p.micDistCm * 0.01, p.micAngle, p.micPos, roomRho, false, spkH);
            if (two) designPath(v.pb, enc, spk, M[std::clamp(p.mic2Type, 0, nm - 1)], p.mic2DistCm * 0.01, p.mic2Angle, p.micPos, roomRho, false, spkH);
            else     designPath(v.pb, enc, spk, M[std::clamp(p.micType, 0, nm - 1)], p.micDistCm * 0.01, p.micAngle, p.micPos, roomRho, true, spkH);   // the same microphone, the room seen from the other side
        }
        firstDesign = false;
    }

    // buf: interleaved stereo, in place
    void process(float* buf, size_t n) {
        bool mono = true;
        for (size_t i = 0; i < n && mono; ++i) mono = buf[2 * i] == buf[2 * i + 1];
        if (mono) {
            Voice& v = vox[0];
            for (size_t i = 0; i < n; ++i) {
                feed(v, buf[2 * i]);
                const float a = path(v, v.pa);
                if (solo) { buf[2 * i] = buf[2 * i + 1] = a; continue; }              // one microphone, no room: both sides alike (and half the work)
                const float b = path(v, v.pb);
                float L, R;
                if (micAmode == 1) { L = R = (a + level2 * b) * blendNorm; }                         // blend: summed, their phase relationship is the sound
                else {
                    L = a; R = micAmode == 2 ? level2 * b : b;
                    const float mid = 0.5f * (L + R); L = mid + width * (L - mid); R = mid + width * (R - mid);   // WIDTH
                }
                buf[2 * i] = L; buf[2 * i + 1] = R;
            }
            return;
        }
        for (size_t i = 0; i < n; ++i) {   // two different sides (a stereo effect before the cabinet): each its own cabinet, one microphone each
            feed(vox[0], buf[2 * i]); feed(vox[1], buf[2 * i + 1]);
            float L = path(vox[0], vox[0].pa), R = path(vox[1], vox[1].pa);
            const float mid = 0.5f * (L + R); L = mid + width * (L - mid); R = mid + width * (R - mid);
            buf[2 * i] = L; buf[2 * i + 1] = R;
        }
    }

private:
    struct Tap { float cur = 0, target = 0, g = 0, gTarget = 0; Biquad lp; bool lpOn = false; bool active = false; };
    struct Path {
        std::array<Biquad, 7> eq; int neq = 0; Biquad prox; bool proxOn = false;
        std::array<Tap, 8> cone; int nc = 0; std::array<Tap, 4> room; int nr = 0; float gain = 1.0f;
    };
    struct Voice { std::array<Biquad, 9> sp; std::vector<float> ring; int mask = 0, w = 0; Path pa, pb; };

    static void resetPath(Path& p) { for (auto& q : p.eq) q.reset(); p.prox.reset(); for (auto& t : p.cone) { t.lp.reset(); } for (auto& t : p.room) { t.lp.reset(); } }

    inline void feed(Voice& v, float x) {
        double y = x;
        for (int i = 0; i < nsp; ++i) y = v.sp[(size_t)i].processD(y);
        v.w = (v.w + 1) & v.mask;                       // the newest sample is delay 0; every tap of both microphones reads it from here
        v.ring[(size_t)v.w] = (float)y;
    }
    inline float tapRead(const Voice& v, Tap& t) {
        t.cur += smoothK * (t.target - t.cur); t.g += smoothK * (t.gTarget - t.g);
        const int di = (int)t.cur; const float fr = t.cur - (float)di;
        const int i0 = (v.w - di) & v.mask, i1 = (i0 - 1) & v.mask;
        float s = v.ring[(size_t)i0] + fr * (v.ring[(size_t)i1] - v.ring[(size_t)i0]);
        if (t.lpOn) return (float)(t.lp.processD(s) * t.g);
        return s * t.g;
    }
    inline float path(Voice& v, Path& p) {
        double s = 0;
        for (int i = 0; i < p.nc; ++i) s += tapRead(v, p.cone[(size_t)i]);
        for (int i = 0; i < p.nr; ++i) s += tapRead(v, p.room[(size_t)i]);
        if (p.proxOn) s = p.prox.processD(s);
        for (int i = 0; i < p.neq; ++i) s = p.eq[(size_t)i].processD(s);
        return (float)(s * p.gain);
    }

    // set a tap: new taps start where they belong, existing ones glide there
    void setTap(Tap& t, double delaySamples, double gain, double lpHz, bool first) {
        const float d = (float)std::clamp(delaySamples, 0.0, (double)(vox[0].mask - 4));
        if (!t.active || first) { t.cur = d; t.g = (float)gain; }
        t.target = d; t.gTarget = (float)gain; t.active = true;
        if (lpHz > 0 && lpHz < sr * 0.45 && lpHz < 20000.0) { t.lp.setCoefs(Biquad::lowpass(sr, lpHz, 0.6)); t.lpOn = true; } else t.lpOn = false;
    }

    // directivity: the off-axis -3 dB corner of a piston of radius a at angle t (2 J1(x)/x = 0.707 at x = 1.6)
    static double directivityCorner(double aEff, double theta) {
        const double s = std::sin(std::clamp(theta, 0.0, 1.2));
        return s < 0.02 ? 1e9 : 1.6 * kC / (2.0 * kPi * aEff * s);
    }

    void designPath(Path& p, const Enclosure& enc, const SpeakerSpec& spk, const MicSpec& mic, double dist, double angleDeg, double pos01,
                    double roomRho, bool mirrorRoom, const std::array<std::complex<double>, kGrid>& spkH) {
        dist = std::clamp(dist, 0.01, 1.2);
        const double tilt = std::clamp(angleDeg, 0.0, 70.0) * kPi / 180.0;
        const double off = std::clamp(pos01, 0.0, 1.0) * enc.coneR;                        // where on the cone, from its centre
        const double mx = enc.xy[0][0] + off, my = enc.xy[0][1];                              // the microphone, aimed at cone 0 (but over `off`)
        // distances to every cone; the nearest sets the time and level reference
        double r[8], rmin = 1e9;
        for (int i = 0; i < enc.cones; ++i) { const double dx = mx - enc.xy[i][0], dy = my - enc.xy[i][1]; r[i] = std::sqrt(dx * dx + dy * dy + dist * dist); rmin = std::min(rmin, r[i]); }
        p.nc = enc.cones;
        std::array<std::complex<double>, kGrid> sumH; sumH.fill(std::complex<double>(0.0, 0.0));
        for (int i = 0; i < enc.cones; ++i) {
            const double dx = mx - enc.xy[i][0], dy = my - enc.xy[i][1], lat = std::sqrt(dx * dx + dy * dy);
            double th = std::atan2(lat, dist); th = std::sqrt(th * th + (i == 0 ? tilt * tilt : 0.25 * tilt * tilt));   // position and angle both turn the cone away
            const double fc = directivityCorner(spk.aEff, std::min(th, 1.2));
            const double g = rmin / r[i], dly = (r[i] - rmin) / kC * sr;
            setTap(p.cone[(size_t)i], dly, g, fc, firstDesign);
            for (int k = 0; k < kGrid; ++k) {
                std::complex<double> h = std::polar(g, -2.0 * kPi * gridHz(k) * (r[i] - rmin) / kC);
                if (p.cone[(size_t)i].lpOn) h *= response(p.cone[(size_t)i].lp, gridHz(k), sr);
                sumH[(size_t)k] += h;
            }
        }
        // the room: four image sources (floor, ceiling, back wall, side wall) relative to the direct path
        p.nr = 0;
        if (roomRho > 0.001) {
            const double rd = rmin, hc = 0.35, hceil = 2.25, wb = 1.0, ws = mirrorRoom ? 1.15 : 1.7;
            const double path4[4] = { std::sqrt(dist * dist + 4 * hc * hc), std::sqrt(dist * dist + 4 * hceil * hceil), dist + 2 * wb, std::sqrt(dist * dist + 4 * ws * ws) };
            const double rho[4] = { 0.9, 0.7, 1.0, 0.85 };
            for (int k = 0; k < 4; ++k) setTap(p.room[(size_t)k], (path4[k] - rd) / kC * sr, roomRho * rho[k] * rd / path4[k], 6000.0, firstDesign);
            p.nr = 4;
        }
        // the microphone's near-field bass boost: 1 + beta / (j k r), a first-order shelf (corner A = beta c / r), capped at +18 dB
        {
            const double A = 0.75 * mic.beta * kC / std::max(0.015, rmin), G = std::pow(10.0, 18.0 / 20.0), B = A / G;
            if (A > 2.0 * kPi * 15.0) {
                const double wr = std::sqrt(A * B), c = wr / std::tan(std::min(wr / (2.0 * sr), 1.5));
                Biquad q; q.b0 = (c + A) / (c + B); q.b1 = (A - c) / (c + B); q.b2 = 0; q.a1 = (B - c) / (c + B); q.a2 = 0;
                p.prox.setCoefs(q); p.proxOn = true;
            } else p.proxOn = false;
        }
        // the microphone's colour, and the cone's dust-cap presence (strongest at the centre)
        int n = 0;
        for (int i = 0; i < mic.n; ++i) p.eq[(size_t)n++].setCoefs(makeFilter(mic.f[i], sr));
        const double cap = 2.5 * std::max(0.0, 1.0 - off / (0.35 * enc.coneR));
        if (cap > 0.05 && n < 7) p.eq[(size_t)n++].setCoefs(Biquad::peaking(sr, 3800.0, cap, 1.2));
        p.neq = n;
        double ms = 0.0;                                                               // the mid-band power of the whole path (speaker x microphone)
        for (int k = 0; k < kGrid; ++k) {
            std::complex<double> h = sumH[(size_t)k] * spkH[(size_t)k];
            if (p.proxOn) h *= response(p.prox, gridHz(k), sr);
            for (int i = 0; i < n; ++i) h *= response(p.eq[(size_t)i], gridHz(k), sr);
            ms += std::norm(h);
        }
        p.gain = (float)(1.0 / std::max(1e-3, std::sqrt(ms / kGrid)));                // the mid-band stays at unity
    }

    double sr = 48000.0; float smoothK = 0.0007f; int nsp = 0; int micAmode = 0; bool solo = true; float blendNorm = 1.0f; float width = 0.25f, level2 = 0.7f; bool firstDesign = true;
    Voice vox[2];
};

} // namespace cabmic
