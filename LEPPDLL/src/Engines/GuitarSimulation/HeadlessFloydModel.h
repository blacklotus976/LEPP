// HeadlessFloydModel.h
// The physical model behind GuitarStringEngine: a headless electric guitar with a
// floating Floyd Rose, six per-string trigger levers (small tremolos riding on
// the big one), H / S / Sus / H pickups on a 4-way lever, a sustainer, a
// half-fretted neck (low E A D fretless, G B E fretted) and a 12-key mini piano.
//
// Everything that sets a pitch is mechanics, not a lookup:
//   pitch = sqrt(T / mu) / (2 * vibrating length)
//   T     = T0 + EA * (trigger saddle travel - h * bridge angle + bend stretch) / L
// The bridge is a rigid body on knife edges (inertia, springs, damping, stops),
// pushed by the bar and by every string's pull. Fingers stop strings where they
// really are: on a fretted string the note comes from the next fret toward the
// bridge, and WHERE in the slot the finger sits matters (on the wire, just
// behind it, or far back where it buzzes). On a fretless string the finger is
// the stop, and its flesh damps the note.
//
// No LEPP dependencies: one thread owns a Model (the audio thread in the
// engine); the offline tests drive it directly.
//
// String numbering follows LEPP: 0 = low E ... 5 = high E. Distances are mm.
#pragma once
#include <cstdint>
#include <vector>

namespace hfloyd {

constexpr int    kStrings    = 6;      // the real guitar
constexpr int    kMaxStrings = 12;     // the fretboard input may add generic strings
constexpr int    kMaxFingers = 4;      // fingers on one string at once
constexpr int    kFrets      = 24;
constexpr double kScaleMm    = 648.0;  // nut to saddle
constexpr float  kWireHalfMm = 1.2f;   // half the width of a fret crown
constexpr int    kPianoKeys  = 12;

// What is stopping a string, as the UI shows it.
enum class Contact : int32_t { Open = 0, Fret = 1, OnWire = 2, Buzz = 3, Fretless = 4, PastBoard = 5 };

// Pickup lever, the order on the body from the bridge up.
enum Pickup : int32_t { BridgeH = 0, Single = 1, Sus = 2, NeckH = 3 };

// Distance of fret n from the nut (n may be fractional).
double fretMm(double n);
// The fret number at a distance from the nut (inverse of fretMm).
double fretAt(double mmFromNut);

struct StringView {
    float hz = 0, openHz = 0, tension = 0, breakPct = 0, level = 0;
    float stopMm = 0;          // where the vibrating part starts (0 = nut)
    int32_t contact = 0;       // Contact
    int32_t fret = 0;          // fretted: the fret that stops it (0 = open)
    float buzz = 0;            // 0..1 how much it rattles on the fret
    float bendMm = 0, trigger = 0, saddleMm = 0, mute = 0, vibrato = 0;
    int32_t fretted = 0, active = 0, fingerCount = 0;
    float fingers[kMaxFingers] = {};   // mm from the nut of each finger down
};

struct View {
    float barInput = 0;        // what the hand asks: -1 pull .. +1 push
    float barDeg = 0;          // bridge angle, + = dive
    float springMm = 0, springN = 0, stringPullN = 0;
    int32_t pickup = 0, sustainOn = 0, pianoOct = 0;
    int32_t stringCount = 0;
    uint32_t pianoKeys = 0;    // bit k = key k held
    StringView s[kMaxStrings];
};

struct Knobs {
    float gain[4] = { 0.35f, 0.30f, 0.35f, 0.30f };   // per pickup position, like the page
    float amp[4]  = { 0.70f, 0.75f, 0.70f, 0.75f };
    float volume = 0.8f, tone = 0.75f;
    float susDrive = 0.6f, susHarmonic = 0.0f;
    bool  sustain = false;     // the rocker; the Sus lever position also drives
    float pianoGain = 0.3f, pianoAmp = 0.7f;
    int   pianoOct = 0;        // -2 .. +2
    bool  cab = true;          // gentle speaker roll-off (turn off when an amp chain follows)
    float pickMm = 85.f;       // default pick spot, mm from the bridge
};

class Model {
public:
    void init(double sampleRate, int strings = kStrings);
    int  stringCount() const { return m_count; }
    bool fretted(int s) const { return s >= 0 && s < m_count && m_str[s].fretted; }

    // ── Right hand ────────────────────────────────────────────────────────
    // vel 0..1. pickMm: distance from the bridge (<= 0: the default spot).
    void pluck(int s, float vel, float pickMm = 0.f);
    // Pinch harmonic: the thumb grazes the string right after the pick. harmonic
    // 0 = the one the hand position gives (node at the pick spot), >= 2 forces it.
    void pinch(int s, float vel, float pickMm = 0.f, int harmonic = 0);
    void mute(int s, float amount);          // palm on the strings, 0..1; stays until changed
    // Key-up of a plain note: the fretting finger relaxes without lifting, so
    // the note stops ringing. The next pluck or press clears it.
    void release(int s, float amount = 0.75f);

    // ── Left hand ─────────────────────────────────────────────────────────
    // A finger down at mm from the nut. Calling again with the same finger moves
    // it (a slide): fretted strings step from fret to fret, fretless glide.
    void press(int s, int finger, float mmFromNut);
    // Same, by fret number (fractional allowed). Fretted strings: the finger lands
    // a third of the slot behind the wire, where a player puts it. Fretless: on
    // the line, exactly.
    void pressFret(int s, int finger, float fret);
    // Where a player puts the finger for this fret: a third of the slot behind the wire on
    // a fretted string, on the line on a fretless one. mm from the nut.
    float fingerSpot(int s, float fret) const;
    // A finger comes up. snap > 0 plucks with it (a pull-off).
    void lift(int s, int finger, float snap = 0.f);
    void liftAll(int s);
    // Hammer / tap: a finger lands hard enough to sound the string by itself.
    void tap(int s, int finger, float mmFromNut, float vel);
    // Push the string sideways at the stopping finger, mm. Fretted and fretless alike.
    void bend(int s, float mm);
    // The bend (mm) that raises the stopped note by this many semitones now.
    float bendForSemitones(int s, float semitones);
    void setOpenHz(int s, float hz);         // fine tuner: retension the string

    // ── Moves that take time (a hand is not instant; the MIDI editor and the
    //    keyboard input lean on these) ────────────────────────────────────
    // Bend to a musical amount over `seconds`: the push in mm is worked out every
    // step from the string's real tension, so it stays right when the bar or a
    // trigger moves under it. 0 semitones lets it back down.
    void bendTo(int s, float semitones, float seconds);
    // Finger vibrato: the stopping finger rocks the string sideways, raising the
    // pitch by up to depth semitones (like a real hand: it only goes up). 0 stops.
    void vibrato(int s, float depthSemitones, float rateHz);
    // Slide a finger to mm from the nut in `seconds` (fretted strings step over
    // the wires, fretless strings glide).
    void slideTo(int s, int finger, float mmFromNut, float seconds);

    // ── Tremolo ───────────────────────────────────────────────────────────
    // Bar: -1 full pull (sharp) .. +1 full push (dive). held = false lets go,
    // and the bridge springs back by itself (it flutters).
    void setBar(float push, bool held = true, float seconds = 0.f);   // seconds: how long the hand takes to get there
    void barWobble(float depth, float rateHz);                       // shake the bar: 0..1 of full travel, 0 stops
    // Trigger lever on one string: -1 push (sink, flat) .. +1 pull (tight, sharp).
    void setTrigger(int s, float pull, float seconds = 0.f);
    void setTriggerRange(int s, float saddleMm);    // knob 1: saddle travel at full lever (0.3 .. 1.5)
    void setTriggerStrength(int s, float n);        // knob 2: spring preload felt at the finger (0.6 .. 4 N)
    float triggerRange(int s) const { return m_str[s].range; }
    float triggerStrength(int s) const { return m_str[s].strength; }

    // ── Electrics ─────────────────────────────────────────────────────────
    Knobs knobs;
    void setPickup(int p) { m_pickup = p < 0 ? 0 : p > 3 ? 3 : p; }
    int  pickup() const { return m_pickup; }
    void pianoKey(int key, bool down, float vel = 0.8f);

    void render(float* mono, int frames);
    View view() const;

    // Physical constants of one string, for tests and the screen.
    float tension(int s) const { return (float)m_str[s].T; }
    float breakingN(int s) const { return (float)m_str[s].breakN; }

private:
    struct Finger { bool down = false; float mm = 0.f, goal = 0.f, speed = 0.f; };   // speed mm/s, 0 = there already
    struct Str {
        // physics
        double mu = 0, EA = 0, T0 = 0, T = 0, breakN = 0, openHz = 0, t60 = 6, bright = 0.2;
        bool   fretted = false;
        Finger fingers[kMaxFingers];
        float  bendMm = 0, bendNow = 0;
        bool   bendMusical = false;                // bend set in semitones (bendTo / vibrato)
        float  bendSemi = 0, bendGoal = 0, bendRate = 0, vibDepth = 0, vibRate = 5.5f, vibPh = 0;
        float  trig = 0, trigNow = 0, range = 1.07f, strength = 1.f, trigGoal = 0, trigRate = 0;
        float  mute = 0, relax = 0;
        // what physics() derived
        double stopMm = 0, hz = 0;
        Contact contact = Contact::Open;
        int    fret = 0;
        float  buzz = 0, extraBright = 0, t60Scale = 1;
        // waveguide
        std::vector<float> buf;
        double P = 100, Pt = 100;    // loop delay now / target (samples)
        float  a = 0.2f, lp = 0, env = 0, last = 0, g = 0.999f, hx = 0, hy = 0;
        double dly = 0;              // phase delay of the loop filters at this pitch, samples
        uint32_t rng = 1;
    };
    struct Key { float hz = 0, vel = 0, t = 0; bool down = false, on = false; float damp = 1, ph[8] = {}; };

    void   physics(double dt);
    double vibratingMm(const Str& s) const { return kScaleMm - s.stopMm; }
    float  rd(const Str& s, double delay) const;
    void   excite(Str& s, float vel, float fromBridgeMm, float smooth, float click = 0.f);
    void   keepHarmonic(Str& s, int n, float amount);
    void   stopOf(Str& s);
    float  bendMmFor(const Str& s, float semitones) const;
    void   setRes(int sel);

    double m_sr = 48000, m_dt = 0;
    int    m_count = kStrings, m_mask = 16383, m_w = 0, m_ctr = 0;
    Str    m_str[kMaxStrings];
    // bridge
    double m_th = 0, m_om = 0, m_x0 = 0, m_barT = 0;
    float  m_bar = 0, m_barGoal = 0, m_barRate = 0, m_wobDepth = 0, m_wobRate = 0, m_wobPh = 0; bool m_barHeld = false;
    double m_pull = 0;
    // electrics
    int    m_pickup = BridgeH, m_lastSel = -1;
    double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0, dp = 0, tz = 0, hpz = 0, hpo = 0, c1 = 0, c2 = 0;
    Key    m_keys[kPianoKeys];
    std::vector<float> m_scratch;     // sized in init(): nothing allocates while playing
    uint32_t m_rng = 0x9E3779B9u;
};

} // namespace hfloyd
