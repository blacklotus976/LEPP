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
#include <cstdlib>
#include "../AmpDsp.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>
#include <string>
#include <cstdio>

namespace cabmic {

constexpr double kC = 343.0;                       // speed of sound, m/s
constexpr double kPi = 3.14159265358979323846;
constexpr int kGrid = 40;   // (40: fine enough for the cone rings' combs)
constexpr int kChain = 40;                         // the speaker chain's room: its own filters + up to 24 fitted resonances + the box's                          // the mid-band grid used to hold the level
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
        // the three added for the classic cabinets (estimates from published response curves; `amp_bench fitspeaker` refines them)
        { "Fierce 30 (aggressive mids)", 75.0, 4.0, 1.2, { { kPeak, 1200, 2.0, 1.0 }, { kPeak, 2500, 6.0, 1.4 }, { kPeak, 4000, -3.0, 2.0 } }, 5000.0, 0.068 },
        { "Scooped 75 (tight, bright)",  75.0, 3.5, 1.1, { { kPeak,  900, -2.5, 0.8 }, { kPeak, 2800, 4.0, 1.5 }, { kPeak, 5000, 2.0, 2.0 } }, 6000.0, 0.066 },
        { "US alnico (open, sparkly)",   90.0, 3.0, 1.0, { { kPeak, 1500, 2.0, 1.0 }, { kPeak, 3000, 3.0, 1.5 }, { kPeak, 6000, 1.0, 2.0 } }, 6500.0, 0.070 },
        // the cabinet super presets: each fitted (amp_bench fitspeaker, whole cabinet) to one real cabinet's IRs at many mic places
        { "Fierce 30 4x12 (fitted)",     75.0, 4.0, 1.2, { { kPeak, 1200, 2.0, 1.0 }, { kPeak, 2500, 6.0, 1.4 }, { kPeak, 4000, -3.0, 2.0 } }, 5000.0, 0.068 },
        { "Vintage 25 4x12 (fitted)",    75.0, 4.0, 1.2, { { kPeak, 1800, 3.5, 1.0 }, { kPeak, 3100, 2.0, 2.0 }, { kPeak, 4400, -4.0, 2.0 } }, 4600.0, 0.070 },
        { "Ceramic 12 open 2x12 (fitted)", 80.0, 2.0, 0.9, { { kPeak, 3000, 2.0, 0.9 }, { kPeak, 6000, 2.0, 1.0 }, { kPeak, 8000, 0.0, 1.0 } }, 7500.0, 0.075 },
    };
    n = (int)(sizeof t / sizeof t[0]); return t;
}

// ── FITTED VOICINGS: a speaker's own response fitted to measured data (the offline tool `amp_bench fitspeaker` writes them). When a
// file exists for a speaker it replaces the estimate above: its resonance, its roll-off and up to 24 peaks and dips (the fine breakup
// structure a real cone has between 1 and 6 kHz). Without one, the estimate is used (nothing changes).
constexpr int kMaxFit = 24;
constexpr int kMaxMicFit = 16;
// A microphone's own response fitted to its datasheet / a measurement (amp_bench fitspeaker writes the same format; "hp" and "lp" corners,
// "beta" its pattern: 0 omni, 0.5 cardioid, 1 figure-8; "axis" its darkening at 90 degrees, dB). Replaces the estimate for that type.
struct FittedMic { bool valid = false; double hp = 30, lp = 18000, beta = 0.5, axisDb = -6; int n = 0; FSpec pk[kMaxMicFit]; };
inline FittedMic* fittedMicTable() { static FittedMic t[4]; return t; }
inline bool parseMic(const std::string& text, FittedMic& v) {
    FittedMic out; size_t a = 0; bool any = false;
    while (a < text.size()) {
        size_t b = text.find('\n', a); if (b == std::string::npos) b = text.size();
        std::string line = text.substr(a, b - a); a = b + 1;
        const size_t h = line.find('#'); if (h != std::string::npos) line = line.substr(0, h);
        char key[16] = {}; double x = 0, y = 0, z = 0;
        const int k = std::sscanf(line.c_str(), "%15s %lf %lf %lf", key, &x, &y, &z);
        if (k < 2) continue;
        const std::string kk = key; any = true;
        if (kk == "hp") out.hp = x; else if (kk == "lp") out.lp = x; else if (kk == "beta") out.beta = x; else if (kk == "axis") out.axisDb = x;
        else if (kk == "peak" && k >= 4 && out.n < kMaxMicFit) out.pk[out.n++] = FSpec{ kPeak, x, y, z };
    }
    if (!any) return false;
    out.valid = true; v = out; return true;
}
struct FittedVoicing { bool valid = false; double fs = 0, resDb = 0, resQ = 1, lpHz = 0, zfs = 0; int n = 0; FSpec pk[kMaxFit]; };   // zfs: the published electrical Fs (the impedance peak the amp sees); 0 = the table's
inline FittedVoicing* fittedTable() { static FittedVoicing t[12]; return t; }   // index = speaker table index (0..11)
// "fs 75" / "res 4.0 1.2" / "lp 5200" / "peak 2500 4.5 2.0" lines; '#' starts a comment
inline bool parseVoicing(const std::string& text, FittedVoicing& v) {
    FittedVoicing out; size_t a = 0;
    while (a < text.size()) {
        size_t b = text.find('\n', a); if (b == std::string::npos) b = text.size();
        std::string line = text.substr(a, b - a); a = b + 1;
        const size_t h = line.find('#'); if (h != std::string::npos) line = line.substr(0, h);
        char key[16] = {}; double x = 0, y = 0, z = 0;
        const int k = std::sscanf(line.c_str(), "%15s %lf %lf %lf", key, &x, &y, &z);
        if (k < 2) continue;
        const std::string kk = key;
        if (kk == "fs") out.fs = x; else if (kk == "lp") out.lpHz = x; else if (kk == "zfs") out.zfs = x;
        else if (kk == "res" && k >= 3) { out.resDb = x; out.resQ = y; }
        else if (kk == "peak" && k >= 4 && out.n < kMaxFit) out.pk[out.n++] = FSpec{ kPeak, x, y, z };
    }
    if (out.fs < 20.0 || out.lpHz < 500.0) return false;
    out.valid = true; v = out; return true;
}

// ── the enclosures: where the cones are (metres, from the front centre), how wide the baffle is, open or closed ──
struct Enclosure { const char* name; int cones; float xy[8][2]; double width; bool open; int speaker; double coneR; double depth = 0.3; };
inline const Enclosure* enclosureTable(int& n) {
    static const Enclosure t[] = {
        { "1x12",      1, { { 0, 0 } }, 0.55, false, 3, 0.15, 0.25 },
        { "2x12",      2, { { -0.17f, 0 }, { 0.17f, 0 } }, 0.80, false, 0, 0.15, 0.27 },
        { "4x12",      4, { { -0.17f, 0.17f }, { 0.17f, 0.17f }, { -0.17f, -0.17f }, { 0.17f, -0.17f } }, 0.80, false, 1, 0.15, 0.36 },
        { "open back", 2, { { -0.17f, 0 }, { 0.17f, 0 } }, 0.75, true, 2, 0.15, 0.25 },
        { "8x10 bass", 8, { { -0.14f, 0.42f }, { 0.14f, 0.42f }, { -0.14f, 0.14f }, { 0.14f, 0.14f }, { -0.14f, -0.14f }, { 0.14f, -0.14f }, { -0.14f, -0.42f }, { 0.14f, -0.42f } }, 0.62, false, 5, 0.12, 0.45 },
        { "4x12 big",  4, { { -0.17f, 0.17f }, { 0.17f, 0.17f }, { -0.17f, -0.17f }, { 0.17f, -0.17f } }, 0.76, false, 6, 0.15, 0.42 },   // the oversized, deeper box: more low thump
        { "1x12 open", 1, { { 0, 0 } }, 0.55, true, 8, 0.15, 0.22 },                                                                       // the small open combo
        { "4x10 open", 4, { { -0.13f, 0.13f }, { 0.13f, 0.13f }, { -0.13f, -0.13f }, { 0.13f, -0.13f } }, 0.55, true, 8, 0.12, 0.24 },     // the tweed 4x10
    };
    n = (int)(sizeof t / sizeof t[0]); return t;
}

// ── the microphones: pattern (beta = the pressure-gradient part: 0.5 cardioid, 1 figure-8) and their own colour ──
struct MicSpec { const char* name; double beta; int n; FSpec f[5]; };
inline const MicSpec* micTable(int& n) {
    static const MicSpec t[] = {
        { "Dynamic cardioid (57-style)", 0.5, 4, { { kHighPass, 70, 0, 0.707 }, { kPeak, 2800, 2.5, 0.9 }, { kPeak, 5600, 5.5, 1.3 }, { kLowPass, 12500, 0, 0.6 } } },
        { "Dynamic large (421-style)",   0.5, 5, { { kHighPass, 45, 0, 0.707 }, { kPeak, 90, 2.0, 0.8 }, { kPeak, 500, -3.0, 0.8 }, { kPeak, 4500, 3.0, 0.8 }, { kLowPass, 15000, 0, 0.6 } } },
        { "Ribbon (121-style)",          1.0, 4, { { kHighPass, 40, 0, 0.707 }, { kPeak, 150, 2.0, 0.7 }, { kPeak, 5200, -2.0, 1.0 }, { kLowPass, 6500, 0, 0.7 } } },   // 6.5 kHz (was 8.5): a 121 is ~5-6 dB under a condenser at 9 kHz
        { "Condenser (large)",           0.5, 3, { { kHighPass, 30, 0, 0.707 }, { kHighShelf, 9000, 2.5, 1.0 }, { kLowPass, 19000, 0, 0.6 } } },
    };
    n = (int)(sizeof t / sizeof t[0]); return t;
}

// how much a microphone itself darkens when turned away from the speaker: dB at 4 kHz at 90 degrees (the dynamic cardioid's capsule
// loses most; a ribbon's figure-8 stays flat but quieter; a large condenser in between). Estimates from the spec sheets' polar plots.
inline double micAxisDb(int type) { static const double d[4] = { -10.0, -8.0, -3.5, -5.5 }; const int t = std::clamp(type, 0, 3); const auto& f = fittedMicTable()[t]; return f.valid ? f.axisDb : d[t]; }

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
        float roomRef = 0.0f;   // (2026-12-11) ROOM heard from at least this far (m): 0 = from the close mic itself (as every preset was made)
        // what the research added (LEPP/reports/Amp and cabinet modelling papers.md; round 2 notes on mic placement and speakers):
        bool  mic1Flip = false, mic2Flip = false;   // POLARITY of each microphone
        int   align = 0;                            // 0: the second microphone arrives when its distance says; 1 AUTO: lined up with the first
        float mic2DelayMs = 0.0f;                   // DELAY: extra delay on the second microphone (0..3 ms)
        float pan1 = -1.0f, pan2 = 1.0f;            // where each microphone sits in STEREO mode
        float spkComp = 0.3f;                       // SPKR COMP: the voice coil heats up and the speaker gives less (3-6 dB in real ones)
        float lowShift = 0.0f, highShift = 0.0f;    // LOW / HIGH SHIFT: the speaker's resonance / its breakup moved (-1..1 = half an octave down..up)
        float air = 0.0f, roomSize = 0.5f;          // AIR: the room's late tail (the amp in a room, not only its reflections); its size
        bool  zones = true;                         // the cone's breakup zones (off: the plain piston, for testing the directivity law alone)
        float spkDrive = 0.0f;                      // SPKR DRIVE: the cone pushed past its linear travel (its suspension stiffens, Bl falls): the lows squash and the highs riding on them wobble
        float thump = 0.0f;                         // THUMP: extra weight at the box resonance (a closed cab pushed hard)
        float boxRes = 0.0f;                        // BOX: the cabinet's own internal standing waves
        float panel = 0.0f;                         // PANEL: the walls themselves vibrate (plywood plates: their first two modes)
    };

    void init(double sampleRate) {
        sr = sampleRate;
        int sz = 1; while ((double)sz < 0.03 * sr + 8) sz <<= 1;   // the reflections reach 12-15 ms; 30 ms of ring, a power of two
        for (Voice& v : vox) { v.ring.assign((size_t)sz, 0.0f); v.mask = sz - 1; v.w = 0; }
        for (Voice& v : old) { v.ring.assign((size_t)sz, 0.0f); v.mask = sz - 1; v.w = 0; }   // the design before a change, fading out (allocated here, never on the audio thread)
        smoothK = (float)(1.0 - std::exp(-1.0 / (0.03 * sr)));
        for (auto& l : airS.line) l.assign((size_t)(0.0439 * 2.0 * sr) + 16, 0.0f);   // the room tail's lines at their largest: design() only shortens them (no allocation on the audio thread)
        reset();
    }
    void reset() {
        for (Voice& v : vox) { std::fill(v.ring.begin(), v.ring.end(), 0.0f); v.w = 0; for (auto& q : v.sp) q.reset(); resetPath(v.pa); resetPath(v.pb); resetPath(v.paOld); resetPath(v.pbOld); v.heat = 0.0f; v.exc = 0.0f; }
        xfN = 0;
        for (auto& l : airS.line) std::fill(l.begin(), l.end(), 0.0f); airS.lp.fill(0.0f); airS.pos.fill(0);
        firstDesign = true;
    }
    int ringBytes() const { return (int)(vox[0].ring.size() * 2 * sizeof(float)); }

    // New knobs: recompute every coefficient and tap. Filter memories are kept; the taps glide (30 ms) to their new places.
    void design(const Params& p) {
        // (2026-12-11) ANY change of the cabinet while it plays (speaker, mic place or distance, room, shifts...): the whole cabinet as it was
        // (its speaker filters, delay line and microphones) keeps playing beside the new one and fades out over 30 ms. Only the microphone
        // paths used to fade: a speaker change jumped every filter at once (a click 32 dB under the music).
        // A change while a fade still runs (a knob being turned sends many): the cabinet being faded out stays, the fade goes on (copying it
        // again mid-fade would make the sound jump).
        if (!firstDesign && xfN == 0) { copyVoice(old[0], vox[0]); copyVoice(old[1], vox[1]); xfLen = std::max(1, (int)(0.03 * sr)); xfN = xfLen; }
        int ne, ns, nm; const Enclosure* E = enclosureTable(ne); const SpeakerSpec* S = speakerTable(ns); const MicSpec* M = micTable(nm);
        const Enclosure& enc = E[std::clamp(p.enclosure, 0, ne - 1)];
        const int si = std::clamp(p.speaker > 0 ? p.speaker - 1 : enc.speaker, 0, ns - 1);
        SpeakerSpec spk = S[si];
        const FittedVoicing& fv = fittedTable()[si];
        FSpec peaksBuf[kMaxFit]; int np = 0;   // (no allocation: design() can run on the audio thread)
        if (fv.valid) { spk.fs = fv.fs; spk.resDb = fv.resDb; spk.resQ = fv.resQ; spk.lpHz = fv.lpHz; for (int i = 0; i < fv.n; ++i) peaksBuf[np++] = fv.pk[i]; }
        else for (const FSpec& f : spk.pk) peaksBuf[np++] = f;
        {   // LOW SHIFT moves the resonance, HIGH SHIFT the breakup and the roll-off (Kemper's cab controls do this to a profile)
            const double lo = std::pow(2.0, 0.5 * std::clamp((double)p.lowShift, -1.0, 1.0)), hi = std::pow(2.0, 0.5 * std::clamp((double)p.highShift, -1.0, 1.0));
            spk.fs *= lo; for (int i = 0; i < np; ++i) peaksBuf[i].f *= hi; spk.lpHz *= hi; spk.aEff /= hi;
        }
        // ── the speaker + enclosure chain ──
        std::array<Biquad, kChain> sc; int n = 0;
        sc[(size_t)n++] = Biquad::highpass(sr, std::max(20.0, 0.8 * spk.fs), 0.9);                               // 2nd-order high-pass at the resonance
        // the resonance's hump; THUMP: a closed box pushed hard couples back into its resonance (more weight at the bottom)
        sc[(size_t)n++] = Biquad::peaking(sr, 1.15 * spk.fs, spk.resDb + (enc.open ? -1.5 : 0.0) + 6.0 * std::clamp((double)p.thump, 0.0, 1.0) * (enc.open ? 0.4 : 1.0), spk.resQ);
        sc[(size_t)n++] = Biquad::highpass(sr, std::clamp((double)p.lowCut, 20.0, 400.0), 0.707);                 // the player's LOW CUT
        { // baffle step: below ~115/W the baffle loses 6 dB (a low shelf; the open back also loses its bass to the rear wave)
            const double fb = std::clamp(115.0 / enc.width, 60.0, 400.0);
            sc[(size_t)n++] = Biquad::lowShelf(sr, fb, enc.open ? -8.0 : -5.0);
        }
        for (int i = 0; i < np; ++i) if (std::fabs(peaksBuf[i].db) > 0.05 && n < kChain - 6) sc[(size_t)n++] = makeFilter(peaksBuf[i], sr);
        {   // BOX: the air inside a closed cabinet rings at its own standing waves (half a wavelength across each inside dimension): a part of
            // the "boxy" sound of a real cab. Off at 0 (a fitted voicing measured in the box already has some of it).
            const double box = std::clamp((double)p.boxRes, 0.0, 1.0);
            if (box > 0.001 && !enc.open) {
                const double dims[3] = { enc.width - 0.04, enc.width * 0.92 - 0.04, enc.depth };
                for (const double d : dims) if (n < kChain - 2) sc[(size_t)n++] = Biquad::peaking(sr, std::clamp(kC / (2.0 * d), 80.0, 2000.0), 3.5 * box, 7.0);
            }
        }
        {   // PANEL: a wall is a plywood plate (18 mm, E 8 GPa, 600 kg/m3: a bending wave speed sqrt(E/rho) ~ 3650 m/s); its first mode
            // f = 0.453 h sqrt(E/rho) (1/a^2 + 1/b^2) (a simply supported plate), and the (2,1) mode ~2.5 x that. Off at 0.
            const double pn = std::clamp((double)p.panel, 0.0, 1.0);
            if (pn > 0.001) {
                const double a = enc.width, b = enc.width * 0.92, f1 = 0.453 * 0.018 * 3650.0 * (1.0 / (a * a) + 1.0 / (b * b)) * (enc.open ? 1.3 : 1.0);
                if (n < kChain - 2) sc[(size_t)n++] = Biquad::peaking(sr, std::clamp(f1, 50.0, 600.0), 3.0 * pn, 4.0);
                if (n < kChain - 2) sc[(size_t)n++] = Biquad::peaking(sr, std::clamp(2.5 * f1, 100.0, 1500.0), 1.8 * pn, 5.0);
            }
        }
        // HIGH CUT and the speaker's own top roll-off: a SMOOTH minimum (the two corners in series, p-norm 4) -- it was min(): above the
        // speaker's corner the knob did nothing at all, and the corner crossed with a kink. Now it acts over its whole travel.
        const double hc = std::clamp((double)p.highCut, 1500.0, 12000.0), sp = spk.lpHz;
        const double lp = std::clamp(std::pow(std::pow(sp, -4.0) + std::pow(hc, -4.0), -0.25), 1200.0, std::min(12000.0, sr * 0.45));
        sc[(size_t)n++] = Biquad::lowpass(sr, lp, 0.5412); sc[(size_t)n++] = Biquad::lowpass(sr, lp, 1.3066);   // 4th-order Butterworth
        std::array<std::complex<double>, kGrid> spkH;
        for (int g = 0; g < kGrid; ++g) { std::complex<double> h(1.0, 0.0); for (int i = 0; i < n; ++i) h *= response(sc[(size_t)i], gridHz(g), sr); spkH[(size_t)g] = h; }
        for (Voice& v : vox) { for (int i = 0; i < n; ++i) v.sp[(size_t)i].setCoefs(sc[(size_t)i]); for (int i = n; i < kChain; ++i) v.sp[(size_t)i] = Biquad::identity(); }
        drive = std::clamp(p.spkDrive, 0.0f, 1.0f);
        driveA = (float)(1.0 - std::exp(-2.0 * kPi * 1.5 * spk.fs / sr));   // the cone's excursion: the sound below ~1.5 x the resonance
        nsp = n;

        // ── the microphones ──
        const bool two = p.mic2Mode != 0;
        zonesOn = p.zones; flip1 = p.mic1Flip ? -1.0f : 1.0f; flip2 = p.mic2Flip ? -1.0f : 1.0f;
        const auto panG = [](float pan, float& l, float& r) { const float a = (std::clamp(pan, -1.0f, 1.0f) + 1.0f) * 0.25f * 3.14159265f; l = std::cos(a) * 1.41421356f; r = std::sin(a) * 1.41421356f; };
        panG(p.pan1, gL1, gR1); panG(p.pan2, gL2, gR2);
        compAmt = std::clamp(p.spkComp, 0.0f, 1.0f);
        compA = (float)(1.0 - std::exp(-1.0 / (0.25 * sr))); compR = (float)(1.0 - std::exp(-1.0 / (1.5 * sr)));   // the coil heats in ~0.25 s, cools in ~1.5 s
        designAir(p.air, p.roomSize);
        micAmode = p.mic2Mode; blendNorm = 1.0f / std::sqrt(1.0f + std::clamp(p.mic2Level, 0.0f, 1.5f) * std::clamp(p.mic2Level, 0.0f, 1.5f)); solo = !two && p.room <= 0.0005f; width = std::clamp(p.width, 0.0f, 1.0f); level2 = std::clamp(p.mic2Level, 0.0f, 1.5f);
        const double roomRho = 0.85 * std::clamp((double)p.room, 0.0, 1.0); m_roomRef = std::clamp((double)p.roomRef, 0.0, 3.0);
        // the two microphones' arrival times: each path is built relative to its own nearest cone; the farther microphone is then
        // delayed by the difference (the phase interaction between them), unless AUTO lines them up; DELAY adds to the second
        double base1 = 0.0, base2 = 0.0;
        if (two) {
            const double d1 = std::max(0.01, (double)p.micDistCm * 0.01), d2 = std::max(0.01, (double)p.mic2DistCm * 0.01);
            if (p.align == 0) { const double dm = std::min(d1, d2); base1 = (d1 - dm) / kC * sr; base2 = (d2 - dm) / kC * sr; }
            base2 += std::clamp((double)p.mic2DelayMs, 0.0, 3.0) * 1e-3 * sr;
        }
        lastMic1 = p.micType; lastMic2 = p.mic2Type; lastMode = p.mic2Mode;
        for (Voice& v : vox) {
            designPath(v.pa, enc, spk, M[std::clamp(p.micType, 0, nm - 1)], p.micDistCm * 0.01, p.micAngle, p.micPos, roomRho, false, spkH, base1, p.micType);
            if (two) designPath(v.pb, enc, spk, M[std::clamp(p.mic2Type, 0, nm - 1)], p.mic2DistCm * 0.01, p.mic2Angle, p.micPos, roomRho, false, spkH, base2, p.mic2Type);
            else     designPath(v.pb, enc, spk, M[std::clamp(p.micType, 0, nm - 1)], p.micDistCm * 0.01, p.micAngle, p.micPos, roomRho, true, spkH, 0.0, p.micType);   // the same microphone, the room seen from the other side
        }
        solo = solo && airAmt <= 0.0f;
        firstDesign = false;
    }

    // buf: interleaved stereo, in place
private:
    struct Voice; struct Path;
public:
    // one speaker heard by the microphones, as the knobs say (one or two, blend or stereo pans, width): what one input sample gives
    inline void hear(Voice& v, Voice& o, float x, float& L, float& R) {
        feed(v, x);
        listen(v, v.pa, v.pb, L, R);
        if (xfN > 0) {   // the cabinet just changed: the one before fades out under the new one over 30 ms (no jump of filters mid-note)
            feed(o, x); float l0, r0; listen(o, o.pa, o.pb, l0, r0);
            const float g = 0.5f - 0.5f * std::cos(3.14159265f * (float)xfN / (float)xfLen);
            L += g * (l0 - L); R += g * (r0 - R);
        }
    }
    inline void listen(Voice& v, Path& pa, Path& pb, float& L, float& R) {
        const float a = flip1 * path(v, pa);
        if (solo) { L = R = a; return; }                                                  // one microphone, no room: both sides alike (and half the work)
        const float b = (micAmode != 0 ? flip2 : flip1) * path(v, pb);
        if (micAmode == 1) { L = R = (a + level2 * b) * blendNorm; return; }              // blend: summed, their phase relationship is the sound
        if (micAmode == 2) { L = (gL1 * a + gL2 * level2 * b) * 0.7071f; R = (gR1 * a + gR2 * level2 * b) * 0.7071f; }   // each microphone at its PAN
        else { L = a; R = b; }
        const float mid = 0.5f * (L + R); L = mid + width * (L - mid); R = mid + width * (R - mid);   // WIDTH
    }
    // buf: interleaved stereo, in place. A mono input is one speaker; a stereo one (a stereo effect before the cabinet) is two
    // speakers, each heard exactly the same way, the left one giving the left side and the right one the right. When the input turns
    // stereo, the right speaker starts as a copy of the left (its delays, filters, heat), so nothing jumps either way.
    void process(float* buf, size_t n) {
        bool mono = true;
        for (size_t i = 0; i < n && mono; ++i) mono = buf[2 * i] == buf[2 * i + 1];
        if (!mono && wasMono) copyVoice(vox[1], vox[0]);
        wasMono = mono;
        for (size_t i = 0; i < n; ++i) {
            float L, R;
            if (mono) hear(vox[0], old[0], buf[2 * i], L, R);
            else { float l1, r1, l2, r2; hear(vox[0], old[0], buf[2 * i], l1, r1); hear(vox[1], old[1], buf[2 * i + 1], l2, r2); L = l1; R = r2; }
            if (airAmt > 0.0f) { float al, ar; airTick(0.5f * (L + R), al, ar); L += al; R += ar; }
            buf[2 * i] = L; buf[2 * i + 1] = R;
            if (xfN > 0) --xfN;
        }
    }

private:
    struct Tap { float cur = 0, target = 0, g = 0, gTarget = 0; Biquad lp; bool lpOn = false; bool active = false; bool hp = false; };
    struct Path {
        std::array<Biquad, 22> eq; int neq = 0; Biquad prox; bool proxOn = false;
        std::array<Tap, 14> cone; int nc = 0; std::array<Tap, 4> room; int nr = 0; float gain = 1.0f;
    };
    struct Voice { std::array<Biquad, kChain> sp; std::vector<float> ring; int mask = 0, w = 0; Path pa, pb, paOld, pbOld; float heat = 0.0f, exc = 0.0f; };

    static void copyVoice(Voice& dst, const Voice& src) {   // no allocation: the rings are the same size
        dst.sp = src.sp; std::copy(src.ring.begin(), src.ring.end(), dst.ring.begin()); dst.mask = src.mask; dst.w = src.w; dst.pa = src.pa; dst.pb = src.pb; dst.paOld = src.paOld; dst.pbOld = src.pbOld; dst.heat = src.heat; dst.exc = src.exc;
    }
    static void resetPath(Path& p) { for (auto& q : p.eq) q.reset(); p.prox.reset(); for (auto& t : p.cone) { t.lp.reset(); } for (auto& t : p.room) { t.lp.reset(); } }

    inline void feed(Voice& v, float x) {
        if (drive > 0.0f) {   // SPKR DRIVE: the excursion (the low part) is squashed as the suspension stiffens; the rest rides on a cone whose Bl falls
            v.exc += driveA * (x - v.exc);
            // the squash fades in over the first 2 % of the knob (it used to start at full strength the moment the knob left 0: a 0.6 dB
            // step); from 0.02 up it is exactly as before (the fitted cabinets sit at 0.10-0.28)
            const float ramp = std::min(1.0f, drive * 50.0f), e = v.exc * (1.0f + 6.0f * drive), sq = v.exc / (1.0f + ramp * std::fabs(e));
            x = (x - v.exc) * (1.0f - 0.35f * drive * std::min(1.0f, std::fabs(e))) + sq;
        }
        if (compAmt > 0.0f) {   // SPKR COMP: the voice coil's temperature follows the power (fast heating, slow cooling); hotter = more resistance = less level
            const float pw = x * x; v.heat += (pw > v.heat ? compA : compR) * (pw - v.heat);
            x *= 1.0f / std::sqrt(1.0f + compAmt * 6.0f * v.heat);
        }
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
    void setTap(Tap& t, double delaySamples, double gain, double lpHz, bool first, bool hp = false) {
        t.hp = hp;
        const float d = (float)std::clamp(delaySamples, 0.0, (double)(vox[0].mask - 4));
        if (!t.active || first) { t.cur = d; t.g = (float)gain; }
        t.target = d; t.gTarget = (float)gain; t.active = true;
        if (hp) { t.lp.setCoefs(Biquad::highpass(sr, lpHz, 0.7)); t.lpOn = true; }   // a zone tap: only the breakup band
        else if (lpHz > 0 && lpHz < sr * 0.45 && lpHz < 20000.0) { t.lp.setCoefs(Biquad::lowpass(sr, lpHz, 0.6)); t.lpOn = true; } else t.lpOn = false;
    }

    // directivity: the off-axis -3 dB corner of a piston of radius a at angle t (2 J1(x)/x = 0.707 at x = 1.6)
    static double directivityCorner(double aEff, double theta) {
        const double s = std::sin(std::clamp(theta, 0.0, 1.2));
        return s < 0.02 ? 1e9 : 1.6 * kC / (2.0 * kPi * aEff * s);
    }

    // The near-field strengths, fitted to real close-miked IRs of a 2x12 (SM57 touching the grille at four places, centre to edge:
    // tests/tools/near_field_search.py). The fit is flat from 0.7 to 0.9 and from 0.15 to 0.3: the middle is taken. Before (0, 1, the
    // far-field law at every distance) the four places differed from the real ones by 3.2 dB RMS on average; with these, 1.7 dB.
    static constexpr double kNearK() { return 0.8; }
    static constexpr double kProxK() { return 0.25; }
    double m_roomRef = 0.0;   // ROOM REF of the last design (see Params::roomRef)
    void designPath(Path& p, const Enclosure& enc, const SpeakerSpec& spk, const MicSpec& mic, double dist, double angleDeg, double pos01,
                    double roomRho, bool mirrorRoom, const std::array<std::complex<double>, kGrid>& spkH, double base = 0.0, int micType = 0) {
        dist = std::clamp(dist, 0.01, 1.2);
        const double tilt = std::clamp(angleDeg, 0.0, 70.0) * kPi / 180.0;
        const double off = std::clamp(pos01, 0.0, 1.0) * enc.coneR;                        // where on the cone, from its centre
        const double mx = enc.xy[0][0] + off, my = enc.xy[0][1];                              // the microphone, aimed at cone 0 (but over `off`)
        // distances to every cone; the nearest sets the time and level reference
        double r[8], rmin = 1e9;
        for (int i = 0; i < enc.cones; ++i) { const double dx = mx - enc.xy[i][0], dy = my - enc.xy[i][1]; r[i] = std::sqrt(dx * dx + dy * dy + dist * dist); rmin = std::min(rmin, r[i]); }
        p.nc = enc.cones;
        {   // a cone ring can be nearer the microphone than the cap (close, off centre): every tap waits that lead, so no ring needs a negative delay
            const double off2 = off * off, rc0 = std::sqrt(dist * dist + off2); double rnMin = rc0;
            for (const double rf : { 0.35, 0.6, 0.85 }) { const double d = rf * enc.coneR - off; rnMin = std::min(rnMin, std::sqrt(dist * dist + d * d)); }
            base += (rc0 - rnMin) / kC * sr;
        }
        std::array<std::complex<double>, kGrid> sumH; sumH.fill(std::complex<double>(0.0, 0.0));
        for (int i = 0; i < enc.cones; ++i) {
            const double dx = mx - enc.xy[i][0], dy = my - enc.xy[i][1], lat = std::sqrt(dx * dx + dy * dy);
            // NEAR FIELD: the far-field beaming law holds from about a cone's width away; closer, the microphone mostly hears the patch of
            // cone in front of it, so moving across the cone darkens far less. The angle is taken from a point behind the cone by kNearK
            // of its radius (fitted to real close-miked IRs at four places: tests/tools/ir_compare.py)
            double th = std::atan2(lat, std::sqrt(dist * dist + kNearK() * kNearK() * enc.coneR * enc.coneR)); th = std::sqrt(th * th + (i == 0 ? tilt * tilt : 0.25 * tilt * tilt));   // position and angle both turn the cone away
            const double fc = directivityCorner(spk.aEff, std::min(th, 1.2));
            const double g = rmin / r[i], dly = base + (r[i] - rmin) / kC * sr;
            setTap(p.cone[(size_t)i], dly, g, fc, firstDesign);
            for (int k = 0; k < kGrid; ++k) {
                std::complex<double> h = std::polar(g, -2.0 * kPi * gridHz(k) * (r[i] - rmin) / kC);
                if (p.cone[(size_t)i].lpOn) h *= response(p.cone[(size_t)i].lp, gridHz(k), sr);
                sumH[(size_t)k] += h;
            }
        }
        {   // CONE RINGS: above ~1.5 kHz the cone no longer moves as one piece. It is taken as three rings round the cap (at 0.35, 0.6 and 0.85
            // of its radius), each radiating the band it breaks up in (the outer, bigger rings from lower: 1.5, 2.2, 3 kHz the other way round),
            // each heard on its near and its far side, later than the cap by its own path: the notches (4-14 dB from ~2 kHz once the microphone
            // is ~1 inch off the centre: Case, AES 2010) move with POSITION and DISTANCE, as on a real cone; the closer, the more of them.
            static const double ringR[3] = { 0.35, 0.6, 0.85 }, ringHz[3] = { 3000.0, 2200.0, 1500.0 }, ringG[3] = { 0.10, 0.11, 0.11 };
            const double rc = std::sqrt(dist * dist + off * off), ct = std::cos(tilt);
            for (int ring = 0; ring < 3; ++ring) {
                const double rr = ringR[ring] * enc.coneR;
                const double rn = std::sqrt(dist * dist + (rr - off) * (rr - off)), rf = std::sqrt(dist * dist + (rr + off) * (rr + off));
                const double zg = zonesOn ? ringG[ring] * ct : 0.0;   // a narrow ring beams less than the whole cone: its share falls only as cos(angle)
                Tap& tn = p.cone[(size_t)p.nc]; Tap& tf = p.cone[(size_t)p.nc + 1];
                setTap(tn, base + (rn - rc) / kC * sr, zg * rc / rn, ringHz[ring], firstDesign, true);
                setTap(tf, base + (rf - rc) / kC * sr, zg * rc / rf, ringHz[ring], firstDesign, true);
                for (int k = 0; k < kGrid; ++k) {
                    const std::complex<double> hp = response(tn.lp, gridHz(k), sr);
                    sumH[(size_t)k] += hp * (std::polar(zg * rc / rn, -2.0 * kPi * gridHz(k) * (rn - rc) / kC) + std::polar(zg * rc / rf, -2.0 * kPi * gridHz(k) * (rf - rc) / kC));
                }
                p.nc += 2;
            }
        }
        // the room: four image sources (floor, ceiling, back wall, side wall) relative to the direct path
        p.nr = 0;
        if (roomRho > 0.001) {
            const double rd = rmin, hc = 0.35, hceil = 2.25, wb = 1.0, ws = mirrorRoom ? 1.15 : 1.7;
            const double path4[4] = { std::sqrt(dist * dist + 4 * hc * hc), std::sqrt(dist * dist + 4 * hceil * hceil), dist + 2 * wb, std::sqrt(dist * dist + 4 * ws * ws) };
            const double rho[4] = { 0.9, 0.7, 1.0, 0.85 };
            for (int k = 0; k < 4; ++k) setTap(p.room[(size_t)k], base + (path4[k] - rd) / kC * sr, roomRho * rho[k] * std::max(rd, m_roomRef) / path4[k], 6000.0, firstDesign);   /* (2026-12-11) ROOM REF: a room mic's share, the reflections as heard from that far (from the close mic they were 32 dB down) */
            p.nr = 4;
        }
        // the microphone's near-field bass boost: 1 + beta / (j k r), a first-order shelf (corner A = beta c / r), capped at +18 dB
        {
            const FittedMic& fmb = fittedMicTable()[std::clamp(micType, 0, 3)];
            // the distance that sets it: to the cone surface under the microphone, not to the cone's centre (at the edge, a close
            // microphone is still close to the cone): kProxK of the offset counts (fitted with kNearK)
            const double rProx = std::sqrt(dist * dist + kProxK() * kProxK() * off * off);
            const double A = 0.75 * (fmb.valid ? fmb.beta : mic.beta) * kC / std::max(0.015, std::min(rmin, rProx)), G = std::pow(10.0, 18.0 / 20.0), B = A / G;
            if (A > 2.0 * kPi * 15.0) {
                const double wr = std::sqrt(A * B), c = wr / std::tan(std::min(wr / (2.0 * sr), 1.5));
                Biquad q; q.b0 = (c + A) / (c + B); q.b1 = (A - c) / (c + B); q.b2 = 0; q.a1 = (B - c) / (c + B); q.a2 = 0;
                p.prox.setCoefs(q); p.proxOn = true;
            } else p.proxOn = false;
        }
        // the microphone's colour, and the cone's dust-cap presence (strongest at the centre)
        int n = 0;
        if (const FittedMic& fm = fittedMicTable()[std::clamp(micType, 0, 3)]; fm.valid) {   // a fitted microphone: its corners and its own peaks
            p.eq[(size_t)n++].setCoefs(Biquad::highpass(sr, std::clamp(fm.hp, 10.0, 400.0), 0.707));
            p.eq[(size_t)n++].setCoefs(Biquad::lowpass(sr, std::clamp(fm.lp, 2000.0, 0.45 * sr), 0.6));
            for (int i = 0; i < fm.n && n < (int)p.eq.size() - 2; ++i) p.eq[(size_t)n++].setCoefs(makeFilter(fm.pk[i], sr));
        } else for (int i = 0; i < mic.n; ++i) p.eq[(size_t)n++].setCoefs(makeFilter(mic.f[i], sr));
        const double cap = 2.5 * std::max(0.0, 1.0 - off / (0.35 * enc.coneR));
        if (cap > 0.05 && n < (int)p.eq.size()) p.eq[(size_t)n++].setCoefs(Biquad::peaking(sr, 3800.0, cap, 1.2));
        {   // THE CONE'S EDGE: near the rim a close microphone hears the surround and the outer cone (large, slow: more low end) and no
            // longer the centre (less of its upper mids). It fades in from the middle of the cone to the rim (a smoothstep from 0.6 to 1
            // of POSITION). Fitted to real close-miked IRs at the edge (an SM57 and an AT2020 on a V30 2x12: the same shape with both
            // microphones, so it belongs to the place, not the microphone); checked on a third microphone (AT2021) left out of the fit.
            const double t = std::clamp((std::clamp(pos01, 0.0, 1.0) - 0.6) / 0.4, 0.0, 1.0), we = t * t * (3.0 - 2.0 * t);
            const double nearW = std::clamp(1.0 - (dist - 0.03) / 0.12, 0.0, 1.0);   // a close-microphone effect: full to 3 cm, gone by 15 cm
            // first pass (with the speaker fitted to all four places) and a second pass on what was left with the speaker fitted to the
            // three inner places only (where this term is zero): the edge's own shape, not the speaker's
            static const double kEdge[6][3] = { { 110.0, 4.44, 1.0 }, { 1390.0, -2.16, 2.0 }, { 6900.0, -1.27, 2.0 },
                                                { 2469.0, 3.0, 1.4 }, { 1059.0, -3.5, 1.4 }, { 7000.0, -2.25, 1.4 } };
            if (we * nearW > 0.01) for (const auto& e : kEdge) if (n < (int)p.eq.size()) p.eq[(size_t)n++].setCoefs(Biquad::peaking(sr, e[0], e[1] * we * nearW, e[2]));
        }
        {   // the microphone itself turned away (ANGLE): its own capsule darkens off its axis
            const double db = micAxisDb(micType) * std::pow(1.0 - std::cos(tilt), 0.7);   // (the capsule turns away faster than cos: 45 degrees is already ~40 % of the way)
            if (db < -0.05 && n < (int)p.eq.size()) p.eq[(size_t)n++].setCoefs(Biquad::highShelf(sr, 3000.0, db, 0.8));
        }
        for (int i = p.neq; i < n; ++i) p.eq[(size_t)i].reset();   // a filter newly in use starts clean (its memory may be from another microphone)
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

    // AIR: the room's late tail, a 4-line feedback delay network (Hadamard), damped, two decorrelated outputs. It only runs when AIR > 0.
    struct Air { std::array<std::vector<float>, 4> line; std::array<int, 4> len{}, pos{}; std::array<float, 4> lp{}; float g = 0.0f, damp = 0.3f, mix = 0.0f, pre = 0.0f; };
    Air airS; float airAmt = 0.0f;
    void designAir(float amount, float size) {
        airAmt = std::clamp(amount, 0.0f, 1.0f);
        if (airAmt <= 0.0f) return;
        static const double ms[4] = { 23.1, 29.7, 37.3, 43.9 };
        const double sz = 0.5 + 1.5 * std::clamp((double)size, 0.0, 1.0);
        for (int k = 0; k < 4; ++k) {
            const int L = std::max(8, (int)(ms[k] * sz * 1e-3 * sr));
            airS.len[(size_t)k] = std::min(L, (int)airS.line[(size_t)k].size()); if (airS.pos[(size_t)k] >= airS.len[(size_t)k]) airS.pos[(size_t)k] = 0;
        }
        const double rt = 0.25 + 0.9 * sz;   // seconds to fall 60 dB: a small room to a big one
        airS.g = (float)std::pow(10.0, -3.0 * (33.5 * sz * 1e-3) / rt);
        airS.damp = (float)(1.0 - std::exp(-2.0 * kPi * 4500.0 / sr)); airS.mix = 0.35f * airAmt;
    }
    inline void airTick(float x, float& l, float& r) {
        Air& A = airS; float o[4];
        for (int k = 0; k < 4; ++k) o[k] = A.line[(size_t)k][(size_t)A.pos[(size_t)k]];
        const float a = o[0] + o[1], b = o[0] - o[1], c = o[2] + o[3], d = o[2] - o[3];
        const float m[4] = { 0.5f * (a + c), 0.5f * (b + d), 0.5f * (a - c), 0.5f * (b - d) };
        for (int k = 0; k < 4; ++k) {
            float& z = A.lp[(size_t)k]; z += A.damp * (m[k] * A.g + (k < 2 ? x : -x) * 0.5f - z);
            A.line[(size_t)k][(size_t)A.pos[(size_t)k]] = z;
            if (++A.pos[(size_t)k] >= A.len[(size_t)k]) A.pos[(size_t)k] = 0;
        }
        l = A.mix * (o[0] + o[2]); r = A.mix * (o[1] - o[3]);
    }
    float drive = 0.0f, driveA = 0.01f; int xfN = 0, xfLen = 1, lastMic1 = -1, lastMic2 = -1, lastMode = -1;
    bool wasMono = true, zonesOn = true; float flip1 = 1.0f, flip2 = 1.0f, gL1 = 1.41421356f, gR1 = 0.0f, gL2 = 0.0f, gR2 = 1.41421356f, compAmt = 0.0f, compA = 0.0f, compR = 0.0f;

    double sr = 48000.0; float smoothK = 0.0007f; int nsp = 0; int micAmode = 0; bool solo = true; float blendNorm = 1.0f; float width = 0.25f, level2 = 0.7f; bool firstDesign = true;
    Voice vox[2]; Voice old[2];
};

} // namespace cabmic
