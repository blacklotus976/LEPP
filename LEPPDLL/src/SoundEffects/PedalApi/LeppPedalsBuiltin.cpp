// LeppPedalsBuiltin.cpp -- every LEPP pedal behind the C interface of LeppPedal.h: lepp_pedals.dll.
// The amp and the cabinet are not pedals and stay in the amp; everything else lives here. The DSP is the pedal structs
// of AmpPedals*.h and AmpCorePedals.h, unchanged (tests/amp_bench.cpp golden / goldencheck holds them to the old output).
// First written by a script from the amp tables of the time; this file is now the one to edit: one namespace per pedal.
#include <xmmintrin.h>
#include "LeppPedal.h"
#include "../GuitarAmp/AmpXmas.h"
#include "../GuitarAmp/AmpDrums.h"
#include "../GuitarAmp/AmpEngine.h"
#include "../GuitarAmp/AmpRain.h"
#include <cstring>
#include <new>
#ifndef LEPP_EXPORT   // a test can include this file and define it as static
#if defined(_WIN32)
#define LEPP_EXPORT extern "C" __declspec(dllexport)
#else
#define LEPP_EXPORT extern "C" __attribute__((visibility("default")))
#endif
#endif

namespace {
template <class T> auto busyOf(T& t, int) -> decltype(t.busy(), int32_t()) { return t.busy() ? 1 : 0; }
template <class T> int32_t busyOf(T&, long) { return 0; }
// The rate each pedal NEEDS (LeppPedal.h: the host converts, the pedal never does). These are the inner rates the pedals
// used to reach with their own oversamplers, so at 44.1 and 48 kHz everything runs where it always did:
//   (TAPE runs at any rate: its hysteresis oversamples itself to 352.8 kHz; the classic FUZZ and the Tube Screamer OD oversample their clippers to 176.4 kHz)
//   at least 176.4 kHz  the clippers and folders: SINH(z), FOLD, DIST, OCTAVE, the classic FUZZ, the Tube Screamer OD
//   at least  88.2 kHz  the gentler ones: HARMONIC, Z-PLANE, LADDER, the other OD types, the circuit fuzzes (Muff, Face)
//   any rate            everything else
template <class T> void needOf(const float*, int32_t& k, float& v) { k = LEPP_RATE_ANY; v = 0.0f; }
inline void atLeast(int32_t& k, float& v, float hz) { k = LEPP_RATE_AT_LEAST; v = hz; }
template <> void needOf<pedals::Tape>(const float*, int32_t& k, float& v) { k = LEPP_RATE_ANY; v = 0.0f; }   // its hysteresis oversamples itself (352.8 kHz inside)
template <> void needOf<pedals::SinhZ>(const float*, int32_t& k, float& v) { k = LEPP_RATE_ANY; v = 0.0f; }   // its shaper oversamples itself to 176.4 kHz
template <> void needOf<pedals::Shimmer>(const float*, int32_t& k, float& v) { k = LEPP_RATE_EXACT; v = 48000.0f; }   // (2026-12-11) its loop is voiced at 48 kHz: above it the octaves climb out of the loop and the tail dies early (measured -31 dB at 96 kHz, -39 at 192)
template <> void needOf<pedals::Fold>(const float*, int32_t& k, float& v) { atLeast(k, v, 176400.0f); }
template <> void needOf<pedals::Dist>(const float*, int32_t& k, float& v) { atLeast(k, v, 176400.0f); }
template <> void needOf<pedals::Octave>(const float*, int32_t& k, float& v) { atLeast(k, v, 176400.0f); }
template <> void needOf<pedals::Cheb>(const float*, int32_t& k, float& v) { atLeast(k, v, 88200.0f); }
template <> void needOf<pedals::Zpl>(const float*, int32_t& k, float& v) { atLeast(k, v, 88200.0f); }
template <> void needOf<pedals::Ladder>(const float*, int32_t& k, float& v) { atLeast(k, v, 88200.0f); }
// OD: control 0 is TYPE (0 off, 1 the Tube Screamer circuit, 2..4 the others); FUZZ: control 1 is TYPE (0 classic, 1 Muff, 2 Face)
// a constant per pedal: the most any of its types needs (the overdrive's mid-hump clipper and the classic fuzz: 176.4 kHz)
template <> void needOf<pedals::Overdrive>(const float*, int32_t& k, float& v) { atLeast(k, v, 88200.0f); }
template <> void needOf<pedals::OverdriveT>(const float*, int32_t& k, float& v) { atLeast(k, v, 88200.0f); }   // (2026-12-16) the same pedal with its tone stage   // the Tube Screamer's clipper oversamples itself to 176.4 kHz
template <> void needOf<pedals::Fuzz>(const float*, int32_t& k, float& v) { atLeast(k, v, 88200.0f); }
template <> void needOf<pedals::FuzzT>(const float*, int32_t& k, float& v) { atLeast(k, v, 88200.0f); }   // (2026-12-16) the same pedal with BASS CUT on every type   // the classic type's clippers oversample themselves to 176.4 kHz
template <class T> float readoutOf(T&, int32_t) { return 0.0f; }
template <> float readoutOf<pedals::DrumMachine>(pedals::DrumMachine& t, int32_t w) { return t.readout(w); }
template <> float readoutOf<pedals::DrumRpm>(pedals::DrumRpm& t, int32_t w) { return t.readout(w); }
template <> float readoutOf<pedals::Looper>(pedals::Looper& t, int32_t w) {   // (2026-12-15) for the screen: 0 what it does (0 stop, 1 rec, 2 play, 3 dub), 1 the loop's length, 2 where it is (s)
    return w == 0 ? (float)t.st : w == 1 ? (float)(t.len / t.sr) : w == 2 ? (float)(t.pos / t.sr) : 0.0f; }
template <> float readoutOf<pedals::Tuner>(pedals::Tuner& t, int32_t w) { return w == 0 ? t.hz.load() : w == 1 ? (t.held.load() ? 1.0f : 0.0f) : 0.0f; }
// One function table for every pedal type: T is the DSP struct, Ptr maps a control index to its float.
template <class T, class = void> struct HasKey : std::false_type {};
template <class T> struct HasKey<T, std::void_t<decltype(std::declval<T&>().keyIn)>> : std::true_type {};
template <class T, float* (*Ptr)(T&, int32_t)> struct Fns {
    struct Inst { T t; double sr = 48000; const float* key = nullptr; };
    static LeppPedal* create(double sr, int32_t) { Inst* i = new (std::nothrow) Inst(); if (i) { i->sr = sr; i->t.init(sr); } return reinterpret_cast<LeppPedal*>(i); }
    static void destroy(LeppPedal* p) { delete reinterpret_cast<Inst*>(p); }
    static T& of(LeppPedal* p) { return reinterpret_cast<Inst*>(p)->t; }
    static void reset(LeppPedal* p) { of(p).reset(); }
    static void setControl(LeppPedal* p, int32_t i, float v) { if (float* f = Ptr(of(p), i)) *f = v; }
    static float getControl(LeppPedal* p, int32_t i) { const float* f = Ptr(of(p), i); return f ? *f : 0.0f; }
    static void setRunning(LeppPedal* p, int32_t r) { of(p).force = r != 0; }
    static int32_t busy(LeppPedal* p) { return busyOf(of(p), 0); }
    static void process(LeppPedal* p, const float* in, float* out, int32_t n) {
        if (in != out) std::memcpy(out, in, sizeof(float) * 2 * (size_t)n);
        // (2026-12-15) denormals flushed while the pedal runs, whatever the host set (the amp sets this already: no change there): a tail
        // decaying into denormals cost 10-100x the CPU and leaked them into the output (pedal_check: 0.5 M of them after the OD's tail)
        struct Ftz { unsigned c = _mm_getcsr(); Ftz() { _mm_setcsr(c | 0x8040u); } ~Ftz() { _mm_setcsr(c); } } ftz;
        Inst* inst = reinterpret_cast<Inst*>(p);
        if constexpr (HasKey<T>::value) inst->t.keyIn = inst->key;   // the side-chain, for this call only
        of(p).process(out, (size_t)n);
        if constexpr (HasKey<T>::value) inst->t.keyIn = nullptr;
        inst->key = nullptr;
    }
    static void setKey(LeppPedal* p, const float* key, int32_t) { reinterpret_cast<Inst*>(p)->key = key; }
    static void rateNeed(const float* c, int32_t* k, float* v) { int32_t kk = LEPP_RATE_ANY; float vv = 0.0f; needOf<T>(c, kk, vv); if (k) *k = kk; if (v) *v = vv; }
    static float readout(LeppPedal* p, int32_t which) { return readoutOf<T>(of(p), which); }
    static constexpr LeppPedalFuncs table{ create, destroy, reset, setControl, getControl, setRunning, busy, process, nullptr, nullptr, rateNeed, readout, HasKey<T>::value ? setKey : nullptr };
};

namespace p_comp {
using T = pedals::Compressor;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.threshold;
    case 2: return &t.ratio;
    case 3: return &t.attack;
    case 4: return &t.release;
    case 5: return &t.mix;
    case 6: return &t.makeup;
    case 7: return &t.autoMk;
    case 8: return &t.knee;
    default: return nullptr;
    }
}
const char* const opt_comp_auto[] = { "Off", "On" };
LeppControl controls[] = {
    { "comp_bypass", "COMP", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "comp_thresh", "THRESH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "comp_ratio", "RATIO", 1.0f, 20.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "comp_attack", "ATK", 0.1f, 50.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "comp_release", "REL", 10.0f, 1000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "comp_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "comp_makeup", "MAKEUP", 0.0f, 18.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "comp_auto", "AUTO", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_comp_auto },
    { "comp_knee", "KNEE dB", 0.0f, 36.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "comp", "COMP", "DYNAMICS", 0x285aaau, 0, 9, controls };
using F = Fns<T, ptr>;
}

namespace p_wah {
using T = pedals::Wah;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.depth;
    case 2: return &t.rate;
    case 3: return &t.autoMode;
    case 4: return &t.wMax;
    case 5: return &t.lvl;
    default: return nullptr;
    }
}
const char* const opt_wah_auto[] = { "LFO", "Pick" };
const char* const opt_level[] = { "Vintage", "Matched" };
LeppControl controls[] = {
    { "wah_bypass", "WAH", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "wah_depth", "DEPTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "wah_rate", "RATE", 0.1f, 8.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "wah_auto", "MODE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_wah_auto },
    { "wah_high", "TOP", 800.0f, 2200.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "wah_lvl", "LEVEL", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_level },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "wah", "WAH", "FILTER", 0x1e1e22u, 0, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_od {
using T = pedals::OverdriveT;   // (2026-12-16) Overdrive + the TS808 tone stage (Overdrive::process itself unchanged)
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.type;
    case 1: return &t.gain;
    case 2: return &t.drive;
    case 3: return &t.asym;
    case 4: return &t.lvl;
    case 5: return &t.tstage;
    case 6: return &t.tone;
    case 7: return &t.kdiode;
    default: return nullptr;
    }
}
const char* const opt_od_tstage[] = { "None", "Circuit", "All types" };   // (2026-12-16) All types: the tone stage after Blues / Distort / Treble too
const char* const opt_od_kdiode[] = { "Germanium", "Silicon" };
const char* const opt_boost_type[] = { "Off", "Mid-hump", "Blues", "Distort", "Treble", "Klon", "RAT" };   // (2026-12-16) Klon = 5, RAT = 6: past the old types
const char* const opt_od_level[] = { "Vintage", "Matched" };
LeppControl controls[] = {
    { "boost_type", "TYPE", 0.0f, 6.0f, 0.0f, LEPP_SELECTOR, 7, opt_boost_type },
    { "boost_gain", "BOOST", 1.0f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "boost_drive", "DRIVE", 0.0f, 20.0f, 0.0f, LEPP_KNOB, 0, nullptr },   // (2026-12-16) 10..20 = past the stock pot (a gain mod); 0..10 as before
    { "boost_asym", "ASYM", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "boost_lvl", "LEVEL", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_od_level },
    { "boost_tstage", "TONE STAGE", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_od_tstage },   // (2026-12-16) None = as before; Circuit = the TS808 tone stage (Mid-hump)
    { "boost_tone", "TONE", 0.0f, 12.0f, 0.0f, LEPP_KNOB, 0, nullptr },   // (2026-12-16) 10..12: the RAT's FILTER past fully open (a smaller cap); the other circuits stop at 10
    { "boost_kdiode", "KLON DIODES", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_od_kdiode },   // (2026-12-16) Klon only: Germanium = the original; Silicon = the 1N914 mod
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "od", "OVERDRIVE", "DRIVE", 0x1e8c46u, 0, 8, controls };
using F = Fns<T, ptr>;
}

namespace p_fuzz {
using T = pedals::FuzzT;   // (2026-12-16) Fuzz + BASS CUT on every type (Fuzz::process itself unchanged)
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.type;
    case 2: return &t.sustain;
    case 3: return &t.tone;
    case 4: return &t.level;
    case 5: return &t.bass;
    case 6: return &t.clipK;
    case 7: return &t.asym;
    case 8: return &t.lvl;
    case 9: return &t.bpre;
    default: return nullptr;
    }
}
const char* const opt_fuzz_bpre[] = { "Classic", "All types" };
const char* const opt_fuzz_type[] = { "Classic", "Sustain", "Germanium", "Face Ge", "Face Si" };   // (2026-12-17) 3, 4: the stock Fuzz Face (Germanium = 2 stays as it was)
const char* const opt_fuzz_level[] = { "Vintage", "Matched" };
LeppControl controls[] = {
    { "fuzz_bypass", "FUZZ", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "fuzz_type", "TYPE", 0.0f, 4.0f, 0.0f, LEPP_SELECTOR, 5, opt_fuzz_type },
    { "fuzz_sustain", "SUSTAIN", 0.0f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fuzz_tone", "TONE", 0.0f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fuzz_level", "LEVEL", 0.0f, 1.5f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fuzz_bass", "BASS CUT", 10.0f, 400.0f, 0.0f, LEPP_KNOB, 0, nullptr },   // (2026-12-16) down to 10 Hz (was 40): the real Fuzz Faces keep more low end
    { "fuzz_clip", "CLIP", 1.0f, 8.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fuzz_asym", "ASYM", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fuzz_lvl", "LEVEL", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_fuzz_level },
    { "fuzz_bpre", "BASS CUT ON", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_fuzz_bpre },   // (2026-12-16) Classic = as before; All types = the Muff and Face get it too
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "fuzz", "FUZZ", "DRIVE", 0xaa2828u, 0, 10, controls };
using F = Fns<T, ptr>;
}

namespace p_oct {
using T = pedals::Octave;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.down;
    case 2: return &t.down2;
    case 3: return &t.up;
    case 4: return &t.dry;
    case 5: return &t.trackHz;
    case 6: return &t.toneHz;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "oct_bypass", "OCTAVE", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "oct_down", "-1", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "oct_down2", "-2", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "oct_up", "+1", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "oct_dry", "DRY", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "oct_track", "TRACK", 120.0f, 600.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "oct_tone", "SUB TONE", 300.0f, 3000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "oct", "OCTAVE", "PITCH", 0xc8961eu, 0, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_mod {
using T = pedals::Modulation;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.type;
    case 2: return &t.rate;
    case 3: return &t.depth;
    case 4: return &t.feedback;
    case 5: return &t.mix;
    case 6: return &t.stages;
    case 7: return &t.spread;
    case 8: return &t.voices;
    case 9: return &t.shape;
    default: return nullptr;
    }
}
const char* const opt_mod_type[] = { "Tremolo", "Chorus", "Flanger", "Phaser", "Vibrato" };
LeppControl controls[] = {
    { "mod_bypass", "MOD", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "mod_type", "TYPE", 0.0f, 4.0f, 0.0f, LEPP_SELECTOR, 5, opt_mod_type },
    { "mod_rate", "RATE", 0.1f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "mod_depth", "DEPTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "mod_feedback", "FDBK", 0.0f, 0.9f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "mod_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "mod_stages", "STAGES", 2.0f, 12.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "mod_spread", "SPRD", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "mod_voices", "VOICE", 1.0f, 4.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "mod_shape", "SHAPE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "mod", "MOD", "MODULATION", 0x783ca0u, 0, 10, controls };
using F = Fns<T, ptr>;
}

namespace p_delay {
using T = pedals::Delay;
const char* const opt_delay_tlaw[] = { "Repeats", "Every" };   // Repeats: only from the 2nd repeat on (saved presets); Every: the first one too
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.time;
    case 2: return &t.feedback;
    case 3: return &t.mix;
    case 4: return &t.toneHz;
    case 5: return &t.taps;
    case 6: return &t.tlaw;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "delay_bypass", "DELAY", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "delay_time", "TIME", 10.0f, 2000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "delay_fb", "RPT", 0.0f, 0.9f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "delay_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "delay_tone", "TONE", 500.0f, 12000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "delay_taps", "TAPS", 1.0f, 4.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "delay_tlaw", "TONE ON", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_delay_tlaw },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "delay", "DELAY", "DELAY & SPACE", 0x1ea0aau, 0, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_reverb {
using T = pedals::Reverb;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.type;
    case 2: return &t.decay;
    case 3: return &t.preDelay;
    case 4: return &t.mix;
    case 5: return &t.tone;
    case 6: return &t.tlaw;
    default: return nullptr;
    }
}
const char* const opt_reverb_type[] = { "Spring", "Hall", "Plate", "Room" };
const char* const opt_reverb_tlaw[] = { "Classic", "Even" };
LeppControl controls[] = {
    { "reverb_bypass", "REVERB", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "reverb_type", "TYPE", 0.0f, 3.0f, 0.0f, LEPP_SELECTOR, 4, opt_reverb_type },
    { "reverb_decay", "DECAY", 0.5f, 5.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "reverb_predelay", "PRE", 0.0f, 100.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "reverb_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "reverb_tone", "TONE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "reverb_tlaw", "TONE LAW", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_reverb_tlaw },   // (2026-12-15) Classic: Hall / Room TONE ran backwards; Even: fixed and wider
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "reverb", "REVERB", "DELAY & SPACE", 0x5a5a64u, 0, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_gate {
using T = pedals::Gate;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.threshDb;
    case 2: return &t.releaseMs;
    case 3: return &t.hystDb;
    case 4: return &t.attackMs;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "ngate_bypass", "GATE", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "ngate_thresh", "THRESH", -80.0f, -20.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "ngate_release", "REL", 10.0f, 500.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "ngate_hyst", "HYST dB", 0.0f, 12.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "ngate_attack", "ATTACK", 0.1f, 20.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "ngate", "GATE", "DYNAMICS", 0x3c3c42u, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_boost {
using T = pedals::Boost;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.db;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "cboost_bypass", "BOOST", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "cboost_db", "dB", 0.0f, 20.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "cboost", "BOOST", "DRIVE", 0xd2c83cu, 0, 2, controls };
using F = Fns<T, ptr>;
}

namespace p_tuner {
using T = pedals::Tuner;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.out;
    case 2: return &t.cal;
    default: return nullptr;
    }
}
const char* const opt_tuner_out[] = { "Thru", "Mute" };
LeppControl controls[] = {
    { "tuner_bypass", "TUNER", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "tuner_out", "OUTPUT", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_tuner_out },
    { "tuner_cal", "CAL", -50.0f, 50.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "tuner", "TUNER", "UTILITY", 0x18181cu, 0, 3, controls };
using F = Fns<T, ptr>;
}

namespace p_vol {
using T = pedals::Volume;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.level;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "vol_bypass", "VOLUME", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "vol_level", "LEVEL", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "vol", "VOLUME", "UTILITY", 0x46464cu, 0, 2, controls };
using F = Fns<T, ptr>;
}

namespace p_whammy {
using T = pedals::Whammy;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.shift;
    case 2: return &t.mix;
    case 3: return &t.windowMs;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "whammy_bypass", "PITCH", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "whammy_shift", "SHIFT", -12.0f, 12.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "whammy_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "whammy_window", "WINDOW", 15.0f, 80.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "whammy", "PITCH", "PITCH", 0xbe1e3cu, 0, 4, controls };
using F = Fns<T, ptr>;
}

namespace p_harm {
using T = pedals::Harmony;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.interval;
    case 2: return &t.mix;
    case 3: return &t.windowMs;
    case 4: return &t.pan;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "harm_bypass", "HARMONY", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "harm_interval", "STEP", -12.0f, 12.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "harm_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "harm_window", "WINDOW", 15.0f, 80.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "harm_pan", "PAN", -1.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "harm", "HARMONY", "PITCH", 0x3c78c8u, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_envf {
using T = pedals::EnvFilter;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.sens;
    case 2: return &t.range;
    case 3: return &t.q;
    case 4: return &t.decayMs;
    case 5: return &t.low;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "envf_bypass", "ENV FILTER", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "envf_sens", "SENS", 0.0f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "envf_range", "RANGE", 0.0f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "envf_q", "PEAK", 0.5f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "envf_decay", "DECAY", 30.0f, 600.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "envf_low", "LOW Hz", 80.0f, 800.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "envf", "ENV FILTER", "FILTER", 0xdc6e1eu, 0, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_vibe {
using T = pedals::Vibe;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.rate;
    case 2: return &t.depth;
    case 3: return &t.mix;
    case 4: return &t.shape;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "vibe_bypass", "VIBE", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "vibe_rate", "RATE", 0.2f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "vibe_depth", "DEPTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "vibe_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "vibe_shape", "SHAPE", 1.0f, 3.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "vibe", "VIBE", "MODULATION", 0x6e2878u, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_rotary {
using T = pedals::Rotary;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.fast;
    case 2: return &t.drive;
    case 3: return &t.mix;
    case 4: return &t.rampS;
    case 5: return &t.hornFast;
    default: return nullptr;
    }
}
const char* const opt_rotary_fast[] = { "Slow", "Fast" };
LeppControl controls[] = {
    { "rotary_bypass", "ROTARY", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "rotary_fast", "SPEED", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_rotary_fast },
    { "rotary_drive", "DRIVE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "rotary_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "rotary_ramp", "RAMP s", 0.2f, 5.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "rotary_horn", "HORN Hz", 4.0f, 9.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "rotary", "ROTARY", "MODULATION", 0x8c5a32u, 0, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_ring {
using T = pedals::Ring;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.freq;
    case 2: return &t.mix;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "ring_bypass", "RING MOD", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "ring_freq", "FREQ", 20.0f, 2000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "ring_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "ring", "RING MOD", "MODULATION", 0x288c78u, 0, 3, controls };
using F = Fns<T, ptr>;
}

namespace p_crush {
using T = pedals::Crush;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.bits;
    case 2: return &t.down;
    case 3: return &t.mix;
    case 4: return &t.hold;
    default: return nullptr;
    }
}
const char* const opt_crush_hold[] = { "Whole", "Exact" };
LeppControl controls[] = {
    { "crush_bypass", "CRUSHER", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "crush_bits", "BITS", 2.0f, 16.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "crush_down", "DOWN", 1.0f, 32.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "crush_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "crush_hold", "HOLD", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_crush_hold },   // (2026-12-15) Whole: the old whole-sample hold; Exact: the same held rate at every rate
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "crush", "CRUSHER", "DRIVE", 0x788c28u, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_tape {
using T = pedals::Tape;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.time;
    case 2: return &t.fb;
    case 3: return &t.wow;
    case 4: return &t.mix;
    case 5: return &t.tone;
    case 6: return &t.drive;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "tape_bypass", "TAPE ECHO", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "tape_time", "TIME", 40.0f, 1500.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "tape_fb", "RPT", 0.0f, 0.95f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "tape_wow", "WOW", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "tape_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "tape_tone", "TONE", 1000.0f, 8000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "tape_drive", "SAT", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "tape", "TAPE ECHO", "DELAY & SPACE", 0x967850u, 0, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_shim {
using T = pedals::Shimmer;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.decay;
    case 2: return &t.amount;
    case 3: return &t.mix;
    case 4: return &t.tone;
    case 5: return &t.shift;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "shim_bypass", "SHIMMER", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "shim_decay", "DECAY", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "shim_amount", "OCT UP", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "shim_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "shim_tone", "TONE", 1000.0f, 12000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "shim_shift", "SHIFT", -12.0f, 24.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "shim", "SHIMMER", "DELAY & SPACE", 0x6e96d2u, 0, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_acou {
using T = pedals::Acoustic;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.scoop;
    case 1: return &t.room;
    case 2: return &t.on;
    case 3: return &t.body;
    case 4: return &t.top;
    case 5: return &t.level;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "acou_scoop", "SCOOP dB", 0.0f, 12.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "acou_room", "ROOM", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "acou_bypass", "ACOUSTIC", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "acou_body", "BODY", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "acou_top", "TOP", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "acou_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "acou", "ACOUSTIC", "FILTER", 0xb07c48u, 2, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_talk {
using T = pedals::TalkBox;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.speedMs;
    case 1: return &t.on;
    case 2: return &t.vowel;
    case 3: return &t.talk;
    case 4: return &t.mouth;
    case 5: return &t.level;
    case 6: return &t.edge;
    default: return nullptr;
    }
}
const char* const opt_talk_edge[] = { "Stop", "Bounce" };   // (2026-12-15) VOWEL near the top left TALK nowhere to go: Stop (saved presets) or Bounce back
LeppControl controls[] = {
    { "talk_speed", "SPEED", 5.0f, 200.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "talk_bypass", "TALK BOX", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "talk_vowel", "VOWEL", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "talk_talk", "TALK", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "talk_mouth", "MOUTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "talk_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "talk_edge", "EDGE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_talk_edge },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "talk", "TALK BOX", "FILTER", 0xc83c82u, 1, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_sinh {
using T = pedals::SinhZ;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.mode;
    case 2: return &t.type;
    case 3: return &t.drive;
    case 4: return &t.harm;
    case 5: return &t.tame;
    case 6: return &t.mix;
    case 7: return &t.level;
    default: return nullptr;
    }
}
const char* const opt_sinh_mode[] = { "x", "z" };
const char* const opt_sinh_type[] = { "odd sinh", "even cosh", "all e^z" };
LeppControl controls[] = {
    { "sinh_bypass", "SINH-Z", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "sinh_mode", "MODE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_sinh_mode },
    { "sinh_type", "SERIES", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_sinh_type },
    { "sinh_drive", "A", 0.1f, 6.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "sinh_harm", "HARM", 1.0f, 8.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "sinh_tame", "TAME", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "sinh_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "sinh_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "sinh", "SINH-Z", "MATH", 0x18224eu, 0, 8, controls };
using F = Fns<T, ptr>;
}

namespace p_dop {
using T = pedals::Doppler;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.mode;
    case 2: return &t.lenMs;
    case 3: return &t.farM;
    case 4: return &t.speed;
    case 5: return &t.nearM;
    case 6: return &t.mix;
    default: return nullptr;
    }
}
const char* const opt_dop_mode[] = { "Capture by", "Follow by", "Capture hold", "Follow hold" };
LeppControl controls[] = {
    { "dop_bypass", "DOPPLER", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "dop_mode", "MODE", 0.0f, 3.0f, 0.0f, LEPP_SELECTOR, 4, opt_dop_mode },
    { "dop_len", "LEN", 50.0f, 2000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "dop_far", "FAR", 10.0f, 200.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "dop_speed", "SPEED", 2.0f, 60.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "dop_near", "NEAR", 0.5f, 20.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "dop_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "dop", "DOPPLER", "MODULATION", 0x50c4deu, 0, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_fshift {
using T = pedals::FreqShift;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.shift;
    case 2: return &t.feedback;
    case 3: return &t.mode;
    case 4: return &t.mix;
    case 5: return &t.level;
    default: return nullptr;
    }
}
const char* const opt_fshift_mode[] = { "Up", "Down", "Both" };
LeppControl controls[] = {
    { "fshift_bypass", "FREQ SHIFT", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "fshift_shift", "SHIFT", -1.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fshift_feedback", "FEEDBACK", 0.0f, 0.9f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fshift_mode", "MODE", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_fshift_mode },
    { "fshift_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fshift_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "fshift", "FREQ SHIFT", "MODULATION", 0x6e3ca0u, 0, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_tzf {
using T = pedals::ThroughZero;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.rate;
    case 2: return &t.depth;
    case 3: return &t.manual;
    case 4: return &t.feedback;
    case 5: return &t.width;
    case 6: return &t.shape;
    case 7: return &t.polarity;
    case 8: return &t.blend;
    case 9: return &t.level;
    default: return nullptr;
    }
}
const char* const opt_tzf_shape[] = { "Sine", "Triangle" };
const char* const opt_tzf_polarity[] = { "In-phase", "Inverted" };
LeppControl controls[] = {
    { "tzf_bypass", "T-ZERO FLANGE", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "tzf_rate", "RATE", 0.05f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "tzf_depth", "DEPTH", 0.1f, 4.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "tzf_manual", "MANUAL", -4.0f, 4.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "tzf_feedback", "FEEDBACK", -0.95f, 0.95f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "tzf_width", "WIDTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "tzf_shape", "SHAPE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_tzf_shape },
    { "tzf_polarity", "POLARITY", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_tzf_polarity },
    { "tzf_blend", "BLEND", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "tzf_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "tzf", "T-ZERO FLANGE", "MODULATION", 0x965a14u, 0, 10, controls };
using F = Fns<T, ptr>;
}

namespace p_ladder {
using T = pedals::Ladder;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.cutoff;
    case 2: return &t.resonance;
    case 3: return &t.drive;
    case 4: return &t.mode;
    case 5: return &t.mix;
    case 6: return &t.level;
    default: return nullptr;
    }
}
const char* const opt_ladder_mode[] = { "LP 24", "LP 12", "BP", "HP 24" };
LeppControl controls[] = {
    { "ladder_bypass", "LADDER", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "ladder_cutoff", "CUTOFF", 0.0f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "ladder_resonance", "RESONANCE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "ladder_drive", "DRIVE", 0.0f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "ladder_mode", "MODE", 0.0f, 3.0f, 0.0f, LEPP_SELECTOR, 4, opt_ladder_mode },
    { "ladder_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "ladder_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "ladder", "LADDER", "FILTER", 0xaa3c28u, 0, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_box {
using T = pedals::Room;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.w;
    case 2: return &t.d;
    case 3: return &t.h;
    case 4: return &t.absorb;
    case 5: return &t.mix;
    case 6: return &t.level;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "box_bypass", "ROOM", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "box_w", "WIDTH m", 3.0f, 40.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "box_d", "DEPTH m", 3.0f, 40.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "box_h", "HEIGHT m", 2.5f, 15.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "box_absorb", "ABSORB", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "box_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "box_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "box", "ROOM", "DELAY & SPACE", 0x788060u, 0, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_apan {
using T = pedals::AutoPan;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.rate;
    case 2: return &t.depth;
    case 3: return &t.shape;
    case 4: return &t.level;
    default: return nullptr;
    }
}
const char* const opt_apan_shape[] = { "Sine", "Triangle", "Square" };
LeppControl controls[] = {
    { "apan_bypass", "AUTO-PAN", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "apan_rate", "RATE", 0.05f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "apan_depth", "DEPTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "apan_shape", "SHAPE", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_apan_shape },
    { "apan_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "apan", "AUTO-PAN", "MODULATION", 0x286e96u, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_loop {
using T = pedals::Looper;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.mode;
    case 2: return &t.feedback;
    case 3: return &t.level;
    default: return nullptr;
    }
}
const char* const opt_loop_mode[] = { "Stop", "Rec", "Play", "Dub" };
LeppControl controls[] = {
    { "loop_bypass", "LOOPER", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "loop_mode", "MODE", 0.0f, 3.0f, 0.0f, LEPP_SELECTOR, 4, opt_loop_mode },
    { "loop_fb", "FEEDBACK", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "loop_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "loop", "LOOPER", "UTILITY", 0x96283cu, 0, 4, controls };
using F = Fns<T, ptr>;
}

namespace p_bbd {
using T = pedals::BbdDelay;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.chip;
    case 2: return &t.time;
    case 3: return &t.feedback;
    case 4: return &t.mix;
    case 5: return &t.tone;
    case 6: return &t.mod;
    case 7: return &t.level;
    default: return nullptr;
    }
}
const char* const opt_bbd_chip[] = { "1024", "2048", "4096" };
LeppControl controls[] = {
    { "bbd_bypass", "BBD DELAY", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "bbd_chip", "CHIP", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_bbd_chip },
    { "bbd_time", "TIME ms", 5.0f, 410.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "bbd_fb", "REPEATS", 0.0f, 0.95f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "bbd_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "bbd_tone", "TONE", 1000.0f, 10000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "bbd_mod", "MOD", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "bbd_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "bbd", "BBD DELAY", "DELAY & SPACE", 0x64461eu, 0, 8, controls };
using F = Fns<T, ptr>;
}

namespace p_opto {
using T = pedals::Opto;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.peak;
    case 2: return &t.gain;
    case 3: return &t.mode;
    case 4: return &t.mix;
    default: return nullptr;
    }
}
const char* const opt_opto_mode[] = { "Compress", "Limit" };
LeppControl controls[] = {
    { "opto_bypass", "OPTO COMP", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "opto_peak", "PEAK RED.", 0.0f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "opto_gain", "GAIN", 0.0f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "opto_mode", "MODE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_opto_mode },
    { "opto_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "opto", "OPTO COMP", "DYNAMICS", 0xbeaf8cu, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_ph90 {
using T = pedals::Phase90;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.speed;
    case 2: return &t.depth;
    case 3: return &t.mix;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "ph90_bypass", "PHASE", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "ph90_speed", "SPEED", 0.05f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "ph90_depth", "DEPTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "ph90_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "ph90", "PHASE", "MODULATION", 0xdc7814u, 0, 4, controls };
using F = Fns<T, ptr>;
}

namespace p_chorus {
using T = pedals::Chorus;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.rate;
    case 2: return &t.depth;
    case 3: return &t.delay;
    case 4: return &t.voices;
    case 5: return &t.width;
    case 6: return &t.shape;
    case 7: return &t.mode;
    case 8: return &t.tone;
    case 9: return &t.mix;
    case 10: return &t.angle;
    case 11: return &t.dist;
    case 12: return &t.level;
    default: return nullptr;
    }
}
const char* const opt_chorus_shape[] = { "Sine", "Triangle" };
const char* const opt_chorus_mode[] = { "Hi-Fi", "BBD lite", "Vintage" };   // (2026-12-15) Vintage: the wet under 4.5 kHz both sides of the line, a soft compander limit
LeppControl controls[] = {
    { "chorus_bypass", "CHORUS", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "chorus_rate", "RATE", 0.05f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "chorus_depth", "DEPTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "chorus_delay", "DELAY", 5.0f, 30.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "chorus_voices", "VOICES", 1.0f, 4.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "chorus_width", "WIDTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "chorus_shape", "SHAPE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_chorus_shape },
    { "chorus_mode", "MODE", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_chorus_mode },
    { "chorus_tone", "TONE", 2000.0f, 16000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "chorus_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "chorus_angle", "ANGLE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "chorus_dist", "DIST", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "chorus_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "chorus", "CHORUS", "MODULATION", 0x14788cu, 0, 13, controls };
using F = Fns<T, ptr>;
}

namespace p_dist {
using T = pedals::Dist;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.gain;
    case 2: return &t.tight;
    case 3: return &t.mid;
    case 4: return &t.midf;
    case 5: return &t.hicut;
    case 6: return &t.diode;
    case 7: return &t.level;
    case 8: return &t.cap;
    default: return nullptr;
    }
}
const char* const opt_dist_diode[] = { "Silicon", "Germanium" };
const char* const opt_dist_cap[] = { "Off", "On" };
LeppControl controls[] = {
    { "dist_bypass", "DIST", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "dist_gain", "GAIN", 0.0f, 10.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "dist_tight", "TIGHT", 60.0f, 1500.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "dist_mid", "MID", -12.0f, 12.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "dist_midf", "MID Hz", 300.0f, 2000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "dist_hicut", "HI CUT", 2000.0f, 12000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "dist_diode", "DIODE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_dist_diode },
    { "dist_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "dist_cap", "OUT CAP", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_dist_cap },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "dist", "DIST", "DRIVE", 0x961818u, 0, 9, controls };
using F = Fns<T, ptr>;
}

namespace p_fold {
using T = pedals::Fold;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.amount;
    case 2: return &t.sym;
    case 3: return &t.stages;
    case 4: return &t.shape;
    case 5: return &t.mix;
    case 6: return &t.level;
    default: return nullptr;
    }
}
const char* const opt_fold_shape[] = { "Sine", "Triangle" };
LeppControl controls[] = {
    { "fold_bypass", "FOLD", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "fold_amount", "FOLD", 1.0f, 16.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fold_sym", "SYMM", -1.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fold_stages", "STAGES", 1.0f, 4.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fold_shape", "SHAPE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_fold_shape },
    { "fold_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "fold_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "fold", "FOLD", "MATH", 0x1e5078u, 0, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_cheb {
using T = pedals::Cheb;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.h2;
    case 2: return &t.h3;
    case 3: return &t.h4;
    case 4: return &t.h5;
    case 5: return &t.level;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "cheb_bypass", "HARMONIC", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "cheb_h2", "H2", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "cheb_h3", "H3", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "cheb_h4", "H4", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "cheb_h5", "H5", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "cheb_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "cheb", "HARMONIC", "MATH", 0x34408cu, 0, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_zpl {
using T = pedals::Zpl;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.shape;
    case 2: return &t.p;
    case 3: return &t.r;
    case 4: return &t.drive;
    case 5: return &t.mix;
    case 6: return &t.dyn;
    default: return nullptr;
    }
}
const char* const opt_zpl_shape[] = { "z^p", "sin z", "Moebius" };
const char* const opt_zpl_dyn[] = { "z^p", "Even" };
LeppControl controls[] = {
    { "zpl_bypass", "Z-PLANE", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "zpl_shape", "MAP", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_zpl_shape },
    { "zpl_p", "P", 0.5f, 3.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "zpl_r", "R", 0.0f, 0.95f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "zpl_drive", "A", 0.2f, 3.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "zpl_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "zpl_dyn", "DYN", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_zpl_dyn },   // (2026-12-15) the z^p map's loudness: z^p (|z|^p, the old law) or Even (as played)
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "zpl", "Z-PLANE", "MATH", 0x166480u, 0, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_lor {
using T = pedals::Lorenz;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.target;
    case 2: return &t.speed;
    case 3: return &t.chaos;
    case 4: return &t.depth;
    default: return nullptr;
    }
}
const char* const opt_lor_target[] = { "Filter", "Pitch", "Volume", "Pan" };
LeppControl controls[] = {
    { "lor_bypass", "LORENZ", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "lor_target", "TARGET", 0.0f, 3.0f, 0.0f, LEPP_SELECTOR, 4, opt_lor_target },
    { "lor_speed", "SPEED", 0.05f, 5.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "lor_chaos", "CHAOS", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "lor_depth", "DEPTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "lor", "LORENZ", "MATH", 0x962c60u, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_gli {
using T = pedals::Glitch;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.mode;
    case 2: return &t.sizeMs;
    case 3: return &t.chance;
    case 4: return &t.mix;
    default: return nullptr;
    }
}
const char* const opt_gli_mode[] = { "Stutter", "Reverse", "Tape stop" };
LeppControl controls[] = {
    { "gli_bypass", "GLITCH", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "gli_mode", "MODE", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_gli_mode },
    { "gli_size", "SIZE", 30.0f, 500.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "gli_chance", "CHANCE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "gli_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "gli", "GLITCH", "TEXTURE", 0xcd5428u, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_grn {
using T = pedals::Grain;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.sizeMs;
    case 2: return &t.dens;
    case 3: return &t.spread;
    case 4: return &t.freeze;
    case 5: return &t.mix;
    default: return nullptr;
    }
}
const char* const opt_grn_freeze[] = { "Live", "Freeze" };
LeppControl controls[] = {
    { "grn_bypass", "GRAIN", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "grn_size", "SIZE", 10.0f, 200.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "grn_dens", "DENS", 1.0f, 60.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "grn_spread", "SPREAD", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "grn_freeze", "FREEZE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_grn_freeze },
    { "grn_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "grn", "GRAIN", "TEXTURE", 0x408a54u, 0, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_spc {
using T = pedals::Spectra;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.freeze;
    case 2: return &t.smear;
    case 3: return &t.blur;
    case 4: return &t.mix;
    default: return nullptr;
    }
}
const char* const opt_spc_freeze[] = { "Live", "Freeze" };
LeppControl controls[] = {
    { "spc_bypass", "SPECTRA", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "spc_freeze", "FREEZE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_spc_freeze },
    { "spc_smear", "SMEAR", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "spc_blur", "BLUR", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "spc_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "spc", "SPECTRA", "TEXTURE", 0x5e9cb0u, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_str {
using T = pedals::StringR;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.mode;
    case 2: return &t.pitch;
    case 3: return &t.decay;
    case 4: return &t.material;
    case 5: return &t.mix;
    default: return nullptr;
    }
}
const char* const opt_string_mode[] = { "String", "Bar", "Bell" };
LeppControl controls[] = {
    { "string_bypass", "STRING", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "string_mode", "MODE", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_string_mode },
    { "string_pitch", "PITCH", 28.0f, 76.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "string_decay", "DECAY", 0.2f, 8.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "string_material", "MATRL", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "string_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "string", "STRING", "TEXTURE", 0x7c5e36u, 0, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_cor {
using T = pedals::Corrupt;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.bits;
    case 2: return &t.chance;
    case 3: return &t.which;
    case 4: return &t.mix;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "cor_bypass", "CORRUPT", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "cor_bits", "BITS", 4.0f, 16.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "cor_chance", "CHANCE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "cor_which", "WHICH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "cor_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "cor", "CORRUPT", "TEXTURE", 0xa6a43eu, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_htr {
using T = pedals::HarmTrem;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.rate;
    case 2: return &t.depth;
    case 3: return &t.xover;
    case 4: return &t.shape;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "htr_bypass", "HARM-TREM", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "htr_rate", "RATE", 0.5f, 12.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "htr_depth", "DEPTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "htr_xover", "XOVER", 300.0f, 1500.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "htr_shape", "SHAPE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "htr", "HARM-TREM", "MODULATION", 0x7a5034u, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_swl {
using T = pedals::Swell;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.sens;
    case 2: return &t.riseMs;
    case 3: return &t.curve;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "swl_bypass", "SWELL", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "swl_sens", "SENS", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "swl_rise", "RISE", 50.0f, 2000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "swl_curve", "CURVE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "swl", "SWELL", "DYNAMICS", 0x487098u, 0, 4, controls };
using F = Fns<T, ptr>;
}

namespace p_rev {
using T = pedals::RevDly;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.timeMs;
    case 2: return &t.fb;
    case 3: return &t.mix;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "revdly_bypass", "REVERSE", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "revdly_time", "TIME", 100.0f, 1000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "revdly_fb", "RPT", 0.0f, 0.8f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "revdly_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "revdly", "REVERSE", "DELAY & SPACE", 0x685290u, 0, 4, controls };
using F = Fns<T, ptr>;
}

namespace p_drop {
using T = pedals::Drop;
float* ptr(T& t, int32_t i) {
    switch (i) {
    case 0: return &t.on;
    case 1: return &t.semi;
    case 2: return &t.mix;
    case 3: return &t.tight;
    default: return nullptr;
    }
}
LeppControl controls[] = {
    { "drop_bypass", "DROP", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "drop_semi", "SEMI", -12.0f, 12.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drop_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drop_tight", "TIGHT", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "drop", "DROP", "PITCH", 0x3e3e72u, 0, 4, controls };
using F = Fns<T, ptr>;
}

// ── the undertone pedal and the Christmas pedals (AmpXmas.h) ──
template <> void needOf<pedals::DrumMachine>(const float*, int32_t& k, float& v) { atLeast(k, v, 176400.0f); }   // metals, snare wires, pops: room above the band, resampled out
template <> void needOf<pedals::Engine>(const float*, int32_t& k, float& v) { atLeast(k, v, 176400.0f); }        // pops, the turbo's whistle, the tanh
template <> void needOf<pedals::Bells>(const float*, int32_t& k, float& v) { atLeast(k, v, 88200.0f); }   // the ring is a square (z^2): its octave and intermodulation need room

namespace p_under {
using T = pedals::Undertone;
float* ptr(T& t, int32_t i) { switch (i) { case 0: return &t.on; case 1: return &t.add; case 2: return &t.level; case 3: return &t.envelope; case 4: return &t.tone; default: return nullptr; } }
const char* const opt_add[] = { "Octave", "+ 1/3", "+ 1/4", "+ 1/5" };
LeppControl controls[] = {
    { "under_bypass", "UNDERTONE", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "under_add", "ADD", 0.0f, 3.0f, 0.0f, LEPP_SELECTOR, 4, opt_add },
    { "under_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "under_env", "ENVELOPE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "under_tone", "TONE", 200.0f, 12000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "under", "UNDERTONE", "PITCH", 0x2a2440u, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_bells {
using T = pedals::Bells;
float* ptr(T& t, int32_t i) { switch (i) { case 0: return &t.on; case 1: return &t.ring; case 2: return &t.bell; case 3: return &t.type; case 4: return &t.decay; case 5: return &t.bright; case 6: return &t.strikeMode; default: return nullptr; } }
const char* const opt_type[] = { "Handbell", "Church", "Celesta" };
const char* const opt_strike[] = { "Quick", "Exact" };
LeppControl controls[] = {
    { "bells_bypass", "BELLS", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "bells_ring", "RING", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "bells_bell", "BELL", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "bells_type", "TYPE", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_type },
    { "bells_decay", "DECAY s", 0.2f, 8.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "bells_bright", "BRIGHT", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "bells_strike", "STRIKE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_strike },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "bells", "BELLS", "CHRISTMAS", 0xb81d2au, 0, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_sleigh {
using T = pedals::Sleigh;
float* ptr(T& t, int32_t i) { switch (i) { case 0: return &t.on; case 1: return &t.mode; case 2: return &t.shake; case 3: return &t.tempo; case 4: return &t.tone; case 5: return &t.level; default: return nullptr; } }
const char* const opt_mode[] = { "Picking", "Trot", "Both" };
LeppControl controls[] = {
    { "sleigh_bypass", "SLEIGH", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "sleigh_mode", "MODE", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_mode },
    { "sleigh_shake", "SHAKE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "sleigh_tempo", "BPM", 40.0f, 240.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "sleigh_tone", "BELLS", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "sleigh_level", "LEVEL", 0.0f, 1.5f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "sleigh", "SLEIGH", "CHRISTMAS", 0x7a1414u, 0, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_crooner {
using T = pedals::Crooner;
float* ptr(T& t, int32_t i) { switch (i) { case 0: return &t.on; case 1: return &t.color; case 2: return &t.mode; case 3: return &t.key; case 4: return &t.mix; case 5: return &t.warmth; default: return nullptr; } }
const char* const opt_color[] = { "6", "7", "9", "6+9", "7+9", "6+7", "6+7+9", "Triads" };
const char* const opt_mode[] = { "Parallel", "In key" };
const char* const opt_key[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B", "Any" };
LeppControl controls[] = {
    { "crooner_bypass", "CROONER", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "crooner_color", "COLOR", 0.0f, 7.0f, 0.0f, LEPP_SELECTOR, 8, opt_color },
    { "crooner_mode", "MODE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_mode },
    { "crooner_key", "KEY", 0.0f, 12.0f, 0.0f, LEPP_SELECTOR, 13, opt_key },
    { "crooner_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "crooner_warmth", "WARMTH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "crooner", "CROONER", "CHRISTMAS", 0x1f4a2eu, 0, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_snow {
using T = pedals::Snowfall;
float* ptr(T& t, int32_t i) { switch (i) { case 0: return &t.on; case 1: return &t.rate; case 2: return &t.mix; case 3: return &t.octave; case 4: return &t.pattern; default: return nullptr; } }
const char* const opt_oct[] = { "Down", "Unison", "Up" };
const char* const opt_pat[] = { "1 7 b7 6", "5 #5 6 #5" };
LeppControl controls[] = {
    { "snow_bypass", "SNOWFALL", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "snow_rate", "STEP ms", 80.0f, 2000.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "snow_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "snow_octave", "VOICE", 0.0f, 2.0f, 0.0f, LEPP_SELECTOR, 3, opt_oct },
    { "snow_pattern", "LINE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_pat },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "snow", "SNOWFALL", "CHRISTMAS", 0xd8e6f2u, 0, 5, controls };
using F = Fns<T, ptr>;
}

namespace p_frost {
using T = pedals::Frost;
float* ptr(T& t, int32_t i) { switch (i) { case 0: return &t.on; case 1: return &t.decay; case 2: return &t.sparkle; case 3: return &t.chill; case 4: return &t.mix; case 5: return &t.sparkVol; default: return nullptr; } }
LeppControl controls[] = {
    { "frost_bypass", "FROST", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "frost_decay", "DECAY", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "frost_sparkle", "SPARKLE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "frost_chill", "CHILL", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "frost_mix", "MIX", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "frost_spark_vol", "SPARK VOL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },   // the sparkles' own volume (1 = as tuned)
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "frost", "FROST", "CHRISTMAS", 0x6fb7d6u, 0, 6, controls };
using F = Fns<T, ptr>;
}

namespace p_drums {   // DRUMS: a kit and a metronome in time, after the amp. Each drum: KIND (0 = empty slot), NOTE, HITS, PATTERN, LEVEL
using T = pedals::DrumMachine;
float* ptr(T& t, int32_t i) { return i >= 0 && i < T::kControls ? &t.ctl[i] : nullptr; }
#define LEPP_DRUM(n)     { "drum" #n "_kind", "KIND " #n, 0.0f, 16.0f, 0.0f, LEPP_KNOB, 0, nullptr },     { "drum" #n "_note", "NOTE " #n, 24.0f, 96.0f, 0.0f, LEPP_KNOB, 0, nullptr },     { "drum" #n "_hits", "HITS " #n, 0.0f, 16.0f, 0.0f, LEPP_KNOB, 0, nullptr },     { "drum" #n "_pat", "PATTERN " #n, 0.0f, 12869.0f, 0.0f, LEPP_KNOB, 0, nullptr },     { "drum" #n "_level", "LEVEL " #n, 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr }
LeppControl controls[] = {
    { "drums_bypass", "DRUMS", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "drums_bpm", "BPM", 20.0f, 300.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drums_grid", "GRID", 1.0f, 16.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drums_level", "LEVEL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drums_click", "CLICK", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "drums_click_hits", "ACCENTS", 0.0f, 16.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drums_click_pat", "ACCENT PAT", 0.0f, 12869.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drums_click_level", "CLICK LVL", 0.0f, 2.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    LEPP_DRUM(1), LEPP_DRUM(2), LEPP_DRUM(3), LEPP_DRUM(4), LEPP_DRUM(5), LEPP_DRUM(6), LEPP_DRUM(7), LEPP_DRUM(8),
    { "drums_div", "STEPS/BEAT", 1.0f, 4.0f, 1.0f, LEPP_KNOB, 0, nullptr },     // after the drums: kits stored before keep their places
    { "drums_revs", "REVS", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drums_room", "ROOM", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drums_punch", "PUNCH", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drums_bars", "BARS", 0.0f, 64.0f, 0.0f, LEPP_KNOB, 0, nullptr },        // 0: the HITS/PATTERN loops; 1..64: the written song below
    { "drums_exhaust", "EXHAUST", 0.0f, 8.0f, 0.0f, LEPP_KNOB, 0, nullptr },   // with REVS: this drum pops when the revs fall
    { "drum1_decay", "DECAY 1", 0.2f, 4.0f, 1.0f, LEPP_KNOB, 0, nullptr }, { "drum1_tone", "TONE 1", -0.6f, 0.6f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_snap", "SNAP 1", 0.0f, 3.0f, 1.0f, LEPP_KNOB, 0, nullptr },
    { "drum2_decay", "DECAY 2", 0.2f, 4.0f, 1.0f, LEPP_KNOB, 0, nullptr }, { "drum2_tone", "TONE 2", -0.6f, 0.6f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_snap", "SNAP 2", 0.0f, 3.0f, 1.0f, LEPP_KNOB, 0, nullptr },
    { "drum3_decay", "DECAY 3", 0.2f, 4.0f, 1.0f, LEPP_KNOB, 0, nullptr }, { "drum3_tone", "TONE 3", -0.6f, 0.6f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_snap", "SNAP 3", 0.0f, 3.0f, 1.0f, LEPP_KNOB, 0, nullptr },
    { "drum4_decay", "DECAY 4", 0.2f, 4.0f, 1.0f, LEPP_KNOB, 0, nullptr }, { "drum4_tone", "TONE 4", -0.6f, 0.6f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_snap", "SNAP 4", 0.0f, 3.0f, 1.0f, LEPP_KNOB, 0, nullptr },
    { "drum5_decay", "DECAY 5", 0.2f, 4.0f, 1.0f, LEPP_KNOB, 0, nullptr }, { "drum5_tone", "TONE 5", -0.6f, 0.6f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_snap", "SNAP 5", 0.0f, 3.0f, 1.0f, LEPP_KNOB, 0, nullptr },
    { "drum6_decay", "DECAY 6", 0.2f, 4.0f, 1.0f, LEPP_KNOB, 0, nullptr }, { "drum6_tone", "TONE 6", -0.6f, 0.6f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_snap", "SNAP 6", 0.0f, 3.0f, 1.0f, LEPP_KNOB, 0, nullptr },
    { "drum7_decay", "DECAY 7", 0.2f, 4.0f, 1.0f, LEPP_KNOB, 0, nullptr }, { "drum7_tone", "TONE 7", -0.6f, 0.6f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_snap", "SNAP 7", 0.0f, 3.0f, 1.0f, LEPP_KNOB, 0, nullptr },
    { "drum8_decay", "DECAY 8", 0.2f, 4.0f, 1.0f, LEPP_KNOB, 0, nullptr }, { "drum8_tone", "TONE 8", -0.6f, 0.6f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_snap", "SNAP 8", 0.0f, 3.0f, 1.0f, LEPP_KNOB, 0, nullptr },
    { "drum1_s0", "SONG 1.0", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s1", "SONG 1.1", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s2", "SONG 1.2", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s3", "SONG 1.3", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s4", "SONG 1.4", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s5", "SONG 1.5", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s6", "SONG 1.6", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s7", "SONG 1.7", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s8", "SONG 1.8", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s9", "SONG 1.9", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s10", "SONG 1.10", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s11", "SONG 1.11", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s12", "SONG 1.12", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s13", "SONG 1.13", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s14", "SONG 1.14", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s15", "SONG 1.15", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s16", "SONG 1.16", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s17", "SONG 1.17", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s18", "SONG 1.18", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s19", "SONG 1.19", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s20", "SONG 1.20", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s21", "SONG 1.21", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s22", "SONG 1.22", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s23", "SONG 1.23", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s24", "SONG 1.24", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s25", "SONG 1.25", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s26", "SONG 1.26", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s27", "SONG 1.27", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s28", "SONG 1.28", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s29", "SONG 1.29", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s30", "SONG 1.30", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum1_s31", "SONG 1.31", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drum2_s0", "SONG 2.0", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s1", "SONG 2.1", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s2", "SONG 2.2", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s3", "SONG 2.3", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s4", "SONG 2.4", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s5", "SONG 2.5", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s6", "SONG 2.6", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s7", "SONG 2.7", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s8", "SONG 2.8", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s9", "SONG 2.9", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s10", "SONG 2.10", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s11", "SONG 2.11", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s12", "SONG 2.12", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s13", "SONG 2.13", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s14", "SONG 2.14", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s15", "SONG 2.15", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s16", "SONG 2.16", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s17", "SONG 2.17", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s18", "SONG 2.18", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s19", "SONG 2.19", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s20", "SONG 2.20", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s21", "SONG 2.21", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s22", "SONG 2.22", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s23", "SONG 2.23", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s24", "SONG 2.24", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s25", "SONG 2.25", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s26", "SONG 2.26", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s27", "SONG 2.27", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s28", "SONG 2.28", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s29", "SONG 2.29", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s30", "SONG 2.30", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum2_s31", "SONG 2.31", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drum3_s0", "SONG 3.0", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s1", "SONG 3.1", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s2", "SONG 3.2", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s3", "SONG 3.3", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s4", "SONG 3.4", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s5", "SONG 3.5", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s6", "SONG 3.6", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s7", "SONG 3.7", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s8", "SONG 3.8", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s9", "SONG 3.9", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s10", "SONG 3.10", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s11", "SONG 3.11", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s12", "SONG 3.12", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s13", "SONG 3.13", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s14", "SONG 3.14", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s15", "SONG 3.15", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s16", "SONG 3.16", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s17", "SONG 3.17", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s18", "SONG 3.18", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s19", "SONG 3.19", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s20", "SONG 3.20", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s21", "SONG 3.21", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s22", "SONG 3.22", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s23", "SONG 3.23", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s24", "SONG 3.24", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s25", "SONG 3.25", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s26", "SONG 3.26", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s27", "SONG 3.27", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s28", "SONG 3.28", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s29", "SONG 3.29", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s30", "SONG 3.30", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum3_s31", "SONG 3.31", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drum4_s0", "SONG 4.0", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s1", "SONG 4.1", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s2", "SONG 4.2", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s3", "SONG 4.3", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s4", "SONG 4.4", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s5", "SONG 4.5", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s6", "SONG 4.6", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s7", "SONG 4.7", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s8", "SONG 4.8", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s9", "SONG 4.9", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s10", "SONG 4.10", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s11", "SONG 4.11", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s12", "SONG 4.12", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s13", "SONG 4.13", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s14", "SONG 4.14", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s15", "SONG 4.15", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s16", "SONG 4.16", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s17", "SONG 4.17", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s18", "SONG 4.18", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s19", "SONG 4.19", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s20", "SONG 4.20", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s21", "SONG 4.21", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s22", "SONG 4.22", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s23", "SONG 4.23", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s24", "SONG 4.24", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s25", "SONG 4.25", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s26", "SONG 4.26", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s27", "SONG 4.27", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s28", "SONG 4.28", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s29", "SONG 4.29", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s30", "SONG 4.30", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum4_s31", "SONG 4.31", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drum5_s0", "SONG 5.0", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s1", "SONG 5.1", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s2", "SONG 5.2", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s3", "SONG 5.3", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s4", "SONG 5.4", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s5", "SONG 5.5", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s6", "SONG 5.6", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s7", "SONG 5.7", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s8", "SONG 5.8", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s9", "SONG 5.9", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s10", "SONG 5.10", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s11", "SONG 5.11", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s12", "SONG 5.12", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s13", "SONG 5.13", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s14", "SONG 5.14", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s15", "SONG 5.15", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s16", "SONG 5.16", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s17", "SONG 5.17", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s18", "SONG 5.18", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s19", "SONG 5.19", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s20", "SONG 5.20", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s21", "SONG 5.21", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s22", "SONG 5.22", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s23", "SONG 5.23", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s24", "SONG 5.24", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s25", "SONG 5.25", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s26", "SONG 5.26", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s27", "SONG 5.27", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s28", "SONG 5.28", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s29", "SONG 5.29", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s30", "SONG 5.30", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum5_s31", "SONG 5.31", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drum6_s0", "SONG 6.0", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s1", "SONG 6.1", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s2", "SONG 6.2", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s3", "SONG 6.3", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s4", "SONG 6.4", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s5", "SONG 6.5", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s6", "SONG 6.6", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s7", "SONG 6.7", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s8", "SONG 6.8", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s9", "SONG 6.9", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s10", "SONG 6.10", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s11", "SONG 6.11", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s12", "SONG 6.12", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s13", "SONG 6.13", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s14", "SONG 6.14", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s15", "SONG 6.15", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s16", "SONG 6.16", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s17", "SONG 6.17", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s18", "SONG 6.18", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s19", "SONG 6.19", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s20", "SONG 6.20", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s21", "SONG 6.21", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s22", "SONG 6.22", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s23", "SONG 6.23", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s24", "SONG 6.24", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s25", "SONG 6.25", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s26", "SONG 6.26", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s27", "SONG 6.27", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s28", "SONG 6.28", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s29", "SONG 6.29", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s30", "SONG 6.30", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum6_s31", "SONG 6.31", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drum7_s0", "SONG 7.0", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s1", "SONG 7.1", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s2", "SONG 7.2", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s3", "SONG 7.3", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s4", "SONG 7.4", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s5", "SONG 7.5", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s6", "SONG 7.6", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s7", "SONG 7.7", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s8", "SONG 7.8", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s9", "SONG 7.9", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s10", "SONG 7.10", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s11", "SONG 7.11", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s12", "SONG 7.12", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s13", "SONG 7.13", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s14", "SONG 7.14", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s15", "SONG 7.15", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s16", "SONG 7.16", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s17", "SONG 7.17", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s18", "SONG 7.18", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s19", "SONG 7.19", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s20", "SONG 7.20", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s21", "SONG 7.21", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s22", "SONG 7.22", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s23", "SONG 7.23", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s24", "SONG 7.24", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s25", "SONG 7.25", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s26", "SONG 7.26", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s27", "SONG 7.27", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s28", "SONG 7.28", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s29", "SONG 7.29", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s30", "SONG 7.30", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum7_s31", "SONG 7.31", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drum8_s0", "SONG 8.0", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s1", "SONG 8.1", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s2", "SONG 8.2", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s3", "SONG 8.3", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s4", "SONG 8.4", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s5", "SONG 8.5", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s6", "SONG 8.6", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s7", "SONG 8.7", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s8", "SONG 8.8", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s9", "SONG 8.9", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s10", "SONG 8.10", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s11", "SONG 8.11", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s12", "SONG 8.12", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s13", "SONG 8.13", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s14", "SONG 8.14", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s15", "SONG 8.15", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s16", "SONG 8.16", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s17", "SONG 8.17", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s18", "SONG 8.18", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s19", "SONG 8.19", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s20", "SONG 8.20", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s21", "SONG 8.21", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s22", "SONG 8.22", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s23", "SONG 8.23", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s24", "SONG 8.24", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s25", "SONG 8.25", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s26", "SONG 8.26", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s27", "SONG 8.27", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s28", "SONG 8.28", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s29", "SONG 8.29", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s30", "SONG 8.30", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr }, { "drum8_s31", "SONG 8.31", 0.0f, 16777215.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "drums_ext_mult", "RPM MULT", 0.25f, 4.0f, 1.0f, LEPP_KNOB, 0, nullptr },   // set by the RPM pedal (1 without it)
    { "drums_ext_vol", "RPM VOL", 0.0f, 2.0f, 1.0f, LEPP_KNOB, 0, nullptr },
};
#undef LEPP_DRUM
static_assert(sizeof controls / sizeof controls[0] == T::kControls, "one control per DrumMachine::ctl");
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "drums", "DRUMS", "UTILITY", 0x3a3f4au, 0, T::kControls, controls };
using F = Fns<T, ptr>;
}

namespace p_engine {   // ENGINE: the guitar plays a combustion engine (AmpEngine.h)
const char* const opt_bov[] = { "SMOOTH", "FLUTTER" };
using T = pedals::Engine;
float* ptr(T& t, int32_t i) { switch (i) { case 0: return &t.on; case 1: return &t.cyl; case 2: return &t.idle; case 3: return &t.track; case 4: return &t.throttle;
    case 5: return &t.exhaust; case 6: return &t.intake; case 7: return &t.backfire; case 8: return &t.chop; case 9: return &t.mix;
    case 10: return &t.cam; case 11: return &t.turbo; case 12: return &t.shift; case 13: return &t.tone; case 14: return &t.width; case 15: return &t.level; case 16: return &t.bovMode; case 17: return &t.flRate; case 18: return &t.flLen; case 19: return &t.flStu; case 20: return &t.flBreath; case 21: return &t.ext; case 22: return &t.extMult; default: return nullptr; } }
LeppControl controls[] = {
    { "engine_bypass", "ENGINE", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "engine_cyl", "CYL", 1.0f, 12.0f, 8.0f, LEPP_KNOB, 0, nullptr },
    { "engine_idle", "IDLE", 0.0f, 1.0f, 0.35f, LEPP_KNOB, 0, nullptr },
    { "engine_track", "TRACK", 0.0f, 1.0f, 0.6f, LEPP_KNOB, 0, nullptr },
    { "engine_throttle", "THROTTLE", 0.0f, 1.0f, 0.7f, LEPP_KNOB, 0, nullptr },
    { "engine_exhaust", "EXHAUST", 0.0f, 1.0f, 0.7f, LEPP_KNOB, 0, nullptr },
    { "engine_intake", "INTAKE", 0.0f, 1.0f, 0.35f, LEPP_KNOB, 0, nullptr },
    { "engine_backfire", "BACKFIRE", 0.0f, 1.0f, 0.5f, LEPP_KNOB, 0, nullptr },
    { "engine_chop", "CHOP", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "engine_mix", "MIX", 0.0f, 1.0f, 0.6f, LEPP_KNOB, 0, nullptr },
    { "engine_cam", "CAM", 0.0f, 1.0f, 0.3f, LEPP_KNOB, 0, nullptr },
    { "engine_turbo", "TURBO", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "engine_shift", "SHIFT", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },
    { "engine_tone", "TONE", 0.0f, 1.0f, 0.5f, LEPP_KNOB, 0, nullptr },
    { "engine_width", "WIDTH", 0.0f, 1.0f, 0.5f, LEPP_KNOB, 0, nullptr },
    { "engine_level", "LEVEL", 0.0f, 2.0f, 1.0f, LEPP_KNOB, 0, nullptr },
    { "engine_bov", "BOV", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_bov },   // the turbo when the throttle closes: SMOOTH (blow-off) / FLUTTER (surge)
    { "engine_fl_rate", "SURGE RATE", 0.0f, 1.0f, 0.45f, LEPP_KNOB, 0, nullptr },   // FLUTTER: how fast the tus start
    { "engine_fl_len", "SURGE LEN", 0.0f, 1.0f, 0.55f, LEPP_KNOB, 0, nullptr },     // FLUTTER: how long it keeps going
    { "engine_fl_stu", "STU", 0.0f, 1.0f, 0.6f, LEPP_KNOB, 0, nullptr },            // FLUTTER: the first long blow-back
    { "engine_fl_breath", "BREATH", 0.0f, 1.0f, 0.5f, LEPP_KNOB, 0, nullptr },      // FLUTTER: the air's pitch
    { "engine_ext", "RPM LINK", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },          // set by the RPM pedal (its ENGINE switch): 1 = the engine follows it, not the guitar
    { "engine_ext_mult", "RPM IN", 0.25f, 4.0f, 1.0f, LEPP_KNOB, 0, nullptr },      // set by the RPM pedal: its MULT
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "engine", "ENGINE", "TEXTURE", 0xc0392bu, 0, 23, controls };
using F = Fns<T, ptr>;
}

namespace p_rpm {   // RPM: a THROTTLE for the pedals that make sound by themselves (AmpDrums.h DrumRpm). NOT FOR THE VST3 (for now).
const char* const opt_eng[] = { "OFF", "ON" };
using T = pedals::DrumRpm;
float* ptr(T& t, int32_t i) { switch (i) { case 0: return &t.on; case 1: return &t.volume; case 2: return &t.mult; case 3: return &t.engine; case 4: return &t.drums; case 5: return &t.rain; case 6: return &t.throttle; default: return nullptr; } }
LeppControl controls[] = {
    { "rpm_bypass", "RPM", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    { "rpm_volume", "VOLUME", 0.0f, 2.0f, 1.0f, LEPP_KNOB, 0, nullptr },              // the drums' volume
    { "rpm_mult", "TOP", 1.0f, 4.0f, 2.0f, LEPP_KNOB, 0, nullptr },                   // how fast at full revs: x1 .. x4 (the drums' grid played that much faster)
    { "rpm_engine", "ENGINE", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_eng },          // linked: the ENGINE revs with the throttle, not with the guitar
    { "rpm_drums", "DRUMS", 0.0f, 1.0f, 1.0f, LEPP_SELECTOR, 2, opt_eng },            // linked: the DRUMS speed up with the revs
    { "rpm_rain", "RAIN", 0.0f, 1.0f, 0.0f, LEPP_SELECTOR, 2, opt_eng },              // linked: more rain and more frequent thunder with the revs
    { "rpm_throttle", "THROTTLE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },             // the foot switch: held = gas (also automatable / MIDI)
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "rpm", "RPM", "UTILITY", 0x7a1f1fu, 0, 7, controls };
using F = Fns<T, ptr>;
}

namespace p_rain {   // TRÄNEN REGEN: rain and thunder (AmpRain.h); it plays on its own and only ADDS to the guitar (no dry/wet: the guitar passes untouched)
using T = pedals::Rain;
float* ptr(T& t, int32_t i) { switch (i) { case 0: return &t.on;
    case 1: return &t.surface; case 2: return &t.density; case 3: return &t.strength; case 4: return &t.rate; case 5: return &t.dist; case 6: return &t.closest; case 7: return &t.wind; case 8: return &t.width;
    case 9: return &t.thunder; case 10: return &t.heavy; case 11: return &t.thunderDist;
    case 12: return &t.rainVol; case 13: return &t.thunderVol; case 14: return &t.level; case 15: return &t.extMult; default: return nullptr; } }
LeppControl controls[] = {
    { "rain_bypass", "TR\xC3\x84" "NEN REGEN", 0.0f, 1.0f, 0.0f, LEPP_SWITCH, 0, nullptr },
    // RAIN: where, how many, how strong
    { "rain_surface", "SURFACE", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },         // water .. leaves/ground .. window .. tin roof (a smooth morph)
    { "rain_density", "DENSITY", 0.0f, 1.0f, 0.5f, LEPP_KNOB, 0, nullptr },         // how many: 1e-6 .. 10 x real rain's drop flux (S-shaped: the everyday rains in the middle)
    { "rain_strength", "STRENGTH", 0.0f, 1.0f, 0.45f, LEPP_KNOB, 0, nullptr },      // how strong: 0.5 .. 100 mm/h (bigger drops)
    { "rain_rate", "SPEED", 0.0f, 1.0f, 0.5f, LEPP_KNOB, 0, nullptr },              // how fast the drops fall: 0.5 .. 1.3 x terminal speed
    { "rain_dist", "DISTANCE", 0.0f, 1.0f, 0.35f, LEPP_KNOB, 0, nullptr },          // the field: near and bright .. far and dull
    { "rain_near", "CLOSEST", 0.0f, 1.0f, 0.6f, LEPP_KNOB, 0, nullptr },            // how near the nearest drops land: 0.2 m .. 20 m (log)
    { "rain_wind", "WIND", 0.0f, 1.0f, 0.2f, LEPP_KNOB, 0, nullptr },
    { "rain_width", "WIDTH", 0.0f, 1.0f, 0.7f, LEPP_KNOB, 0, nullptr },
    // THUNDER: how often, how strong, where
    { "rain_thunder", "PERIOD", 0.0f, 1.0f, 0.0f, LEPP_KNOB, 0, nullptr },          // 0 = no thunder; then on average every 10 min .. every 3 s (log)
    { "rain_heavy", "STRENGTH", 0.0f, 1.0f, 0.5f, LEPP_KNOB, 0, nullptr },          // how big a strike: a taller channel, more strokes and branches, louder
    { "rain_tdist", "DISTANCE", 0.0f, 1.0f, 0.5f, LEPP_KNOB, 0, nullptr },          // where: 0.3 km (crack and claps) .. 12 km (a dull rumble)
    // VOLUME
    { "rain_rvol", "RAIN", 0.0f, 2.0f, 1.0f, LEPP_KNOB, 0, nullptr },
    { "rain_tvol", "THUNDER", 0.0f, 2.0f, 1.0f, LEPP_KNOB, 0, nullptr },
    { "rain_level", "ALL", 0.0f, 2.0f, 1.0f, LEPP_KNOB, 0, nullptr },
};
LeppPedalInfo info{ LEPP_PEDAL_API_VERSION, "rain", "TR\xC3\x84" "NEN REGEN", "TEXTURE", 0x6a2c91u, 0, 15, controls };
using F = Fns<T, ptr>;
}

struct Entry { LeppPedalInfo* info; const LeppPedalFuncs* fns; LeppControl* ctl; float* (*defs)(int32_t); };
const Entry kAll[] = {
    { &p_comp::info, &p_comp::F::table, p_comp::controls, nullptr },
    { &p_wah::info, &p_wah::F::table, p_wah::controls, nullptr },
    { &p_od::info, &p_od::F::table, p_od::controls, nullptr },
    { &p_fuzz::info, &p_fuzz::F::table, p_fuzz::controls, nullptr },
    { &p_oct::info, &p_oct::F::table, p_oct::controls, nullptr },
    { &p_mod::info, &p_mod::F::table, p_mod::controls, nullptr },
    { &p_delay::info, &p_delay::F::table, p_delay::controls, nullptr },
    { &p_reverb::info, &p_reverb::F::table, p_reverb::controls, nullptr },
    { &p_gate::info, &p_gate::F::table, p_gate::controls, nullptr },
    { &p_boost::info, &p_boost::F::table, p_boost::controls, nullptr },
    { &p_tuner::info, &p_tuner::F::table, p_tuner::controls, nullptr },
    { &p_vol::info, &p_vol::F::table, p_vol::controls, nullptr },
    { &p_whammy::info, &p_whammy::F::table, p_whammy::controls, nullptr },
    { &p_harm::info, &p_harm::F::table, p_harm::controls, nullptr },
    { &p_envf::info, &p_envf::F::table, p_envf::controls, nullptr },
    { &p_vibe::info, &p_vibe::F::table, p_vibe::controls, nullptr },
    { &p_rotary::info, &p_rotary::F::table, p_rotary::controls, nullptr },
    { &p_ring::info, &p_ring::F::table, p_ring::controls, nullptr },
    { &p_crush::info, &p_crush::F::table, p_crush::controls, nullptr },
    { &p_tape::info, &p_tape::F::table, p_tape::controls, nullptr },
    { &p_shim::info, &p_shim::F::table, p_shim::controls, nullptr },
    { &p_acou::info, &p_acou::F::table, p_acou::controls, nullptr },
    { &p_talk::info, &p_talk::F::table, p_talk::controls, nullptr },
    { &p_sinh::info, &p_sinh::F::table, p_sinh::controls, nullptr },
    { &p_dop::info, &p_dop::F::table, p_dop::controls, nullptr },
    { &p_fshift::info, &p_fshift::F::table, p_fshift::controls, nullptr },
    { &p_tzf::info, &p_tzf::F::table, p_tzf::controls, nullptr },
    { &p_ladder::info, &p_ladder::F::table, p_ladder::controls, nullptr },
    { &p_box::info, &p_box::F::table, p_box::controls, nullptr },
    { &p_apan::info, &p_apan::F::table, p_apan::controls, nullptr },
    { &p_loop::info, &p_loop::F::table, p_loop::controls, nullptr },
    { &p_bbd::info, &p_bbd::F::table, p_bbd::controls, nullptr },
    { &p_opto::info, &p_opto::F::table, p_opto::controls, nullptr },
    { &p_ph90::info, &p_ph90::F::table, p_ph90::controls, nullptr },
    { &p_chorus::info, &p_chorus::F::table, p_chorus::controls, nullptr },
    { &p_dist::info, &p_dist::F::table, p_dist::controls, nullptr },
    { &p_fold::info, &p_fold::F::table, p_fold::controls, nullptr },
    { &p_cheb::info, &p_cheb::F::table, p_cheb::controls, nullptr },
    { &p_zpl::info, &p_zpl::F::table, p_zpl::controls, nullptr },
    { &p_lor::info, &p_lor::F::table, p_lor::controls, nullptr },
    { &p_gli::info, &p_gli::F::table, p_gli::controls, nullptr },
    { &p_grn::info, &p_grn::F::table, p_grn::controls, nullptr },
    { &p_spc::info, &p_spc::F::table, p_spc::controls, nullptr },
    { &p_str::info, &p_str::F::table, p_str::controls, nullptr },
    { &p_cor::info, &p_cor::F::table, p_cor::controls, nullptr },
    { &p_htr::info, &p_htr::F::table, p_htr::controls, nullptr },
    { &p_swl::info, &p_swl::F::table, p_swl::controls, nullptr },
    { &p_rev::info, &p_rev::F::table, p_rev::controls, nullptr },
    { &p_drop::info, &p_drop::F::table, p_drop::controls, nullptr },
    { &p_under::info, &p_under::F::table, p_under::controls, nullptr },
    { &p_bells::info, &p_bells::F::table, p_bells::controls, nullptr },
    { &p_sleigh::info, &p_sleigh::F::table, p_sleigh::controls, nullptr },
    { &p_crooner::info, &p_crooner::F::table, p_crooner::controls, nullptr },
    { &p_snow::info, &p_snow::F::table, p_snow::controls, nullptr },
    { &p_frost::info, &p_frost::F::table, p_frost::controls, nullptr },
    { &p_drums::info, &p_drums::F::table, p_drums::controls, nullptr },
    { &p_engine::info, &p_engine::F::table, p_engine::controls, nullptr },
    { &p_rpm::info, &p_rpm::F::table, p_rpm::controls, nullptr },
    { &p_rain::info, &p_rain::F::table, p_rain::controls, nullptr },
};
constexpr int32_t kCount = (int32_t)(sizeof kAll / sizeof kAll[0]);

// The defaults are whatever a fresh pedal starts with: read once from a new instance, so they can never disagree.
void fillDefaults() {
    static bool done = false; if (done) return; done = true;
    for (const Entry& e : kAll) {
        LeppPedal* p = e.fns->create(48000.0, 64); if (!p) continue;
        for (int32_t i = 0; i < e.info->controlCount; ++i) e.ctl[i].def = e.fns->getControl(p, i);
        e.fns->destroy(p);
    }
}
} // namespace

#ifdef LEPP_PEDALS_DIRECT   // the built-in way, for comparison: a switch and a direct call, as inside the amp
inline void lepp_direct_process(int32_t i, LeppPedal* p, float* b, int32_t n) {
    switch (i) {
    case 0: p_comp::F::of(p).process(b, (size_t)n); break;
    case 1: p_wah::F::of(p).process(b, (size_t)n); break;
    case 2: p_od::F::of(p).process(b, (size_t)n); break;
    case 3: p_fuzz::F::of(p).process(b, (size_t)n); break;
    case 4: p_oct::F::of(p).process(b, (size_t)n); break;
    case 5: p_mod::F::of(p).process(b, (size_t)n); break;
    case 6: p_delay::F::of(p).process(b, (size_t)n); break;
    case 7: p_reverb::F::of(p).process(b, (size_t)n); break;
    case 8: p_gate::F::of(p).process(b, (size_t)n); break;
    case 9: p_boost::F::of(p).process(b, (size_t)n); break;
    case 10: p_tuner::F::of(p).process(b, (size_t)n); break;
    case 11: p_vol::F::of(p).process(b, (size_t)n); break;
    case 12: p_whammy::F::of(p).process(b, (size_t)n); break;
    case 13: p_harm::F::of(p).process(b, (size_t)n); break;
    case 14: p_envf::F::of(p).process(b, (size_t)n); break;
    case 15: p_vibe::F::of(p).process(b, (size_t)n); break;
    case 16: p_rotary::F::of(p).process(b, (size_t)n); break;
    case 17: p_ring::F::of(p).process(b, (size_t)n); break;
    case 18: p_crush::F::of(p).process(b, (size_t)n); break;
    case 19: p_tape::F::of(p).process(b, (size_t)n); break;
    case 20: p_shim::F::of(p).process(b, (size_t)n); break;
    case 21: p_acou::F::of(p).process(b, (size_t)n); break;
    case 22: p_talk::F::of(p).process(b, (size_t)n); break;
    case 23: p_sinh::F::of(p).process(b, (size_t)n); break;
    case 24: p_dop::F::of(p).process(b, (size_t)n); break;
    case 25: p_fshift::F::of(p).process(b, (size_t)n); break;
    case 26: p_tzf::F::of(p).process(b, (size_t)n); break;
    case 27: p_ladder::F::of(p).process(b, (size_t)n); break;
    case 28: p_box::F::of(p).process(b, (size_t)n); break;
    case 29: p_apan::F::of(p).process(b, (size_t)n); break;
    case 30: p_loop::F::of(p).process(b, (size_t)n); break;
    case 31: p_bbd::F::of(p).process(b, (size_t)n); break;
    case 32: p_opto::F::of(p).process(b, (size_t)n); break;
    case 33: p_ph90::F::of(p).process(b, (size_t)n); break;
    case 34: p_chorus::F::of(p).process(b, (size_t)n); break;
    case 35: p_dist::F::of(p).process(b, (size_t)n); break;
    case 36: p_fold::F::of(p).process(b, (size_t)n); break;
    case 37: p_cheb::F::of(p).process(b, (size_t)n); break;
    case 38: p_zpl::F::of(p).process(b, (size_t)n); break;
    case 39: p_lor::F::of(p).process(b, (size_t)n); break;
    case 40: p_gli::F::of(p).process(b, (size_t)n); break;
    case 41: p_grn::F::of(p).process(b, (size_t)n); break;
    case 42: p_spc::F::of(p).process(b, (size_t)n); break;
    case 43: p_str::F::of(p).process(b, (size_t)n); break;
    case 44: p_cor::F::of(p).process(b, (size_t)n); break;
    case 45: p_htr::F::of(p).process(b, (size_t)n); break;
    case 46: p_swl::F::of(p).process(b, (size_t)n); break;
    case 47: p_rev::F::of(p).process(b, (size_t)n); break;
    case 48: p_drop::F::of(p).process(b, (size_t)n); break;
    case 49: p_under::F::of(p).process(b, (size_t)n); break;
    case 50: p_bells::F::of(p).process(b, (size_t)n); break;
    case 51: p_sleigh::F::of(p).process(b, (size_t)n); break;
    case 52: p_crooner::F::of(p).process(b, (size_t)n); break;
    case 53: p_snow::F::of(p).process(b, (size_t)n); break;
    case 54: p_frost::F::of(p).process(b, (size_t)n); break;
    case 55: p_drums::F::of(p).process(b, (size_t)n); break;
    case 56: p_engine::F::of(p).process(b, (size_t)n); break;
    case 57: p_rpm::F::of(p).process(b, (size_t)n); break;
    case 58: p_rain::F::of(p).process(b, (size_t)n); break;
    default: break;
    }
}
#endif

LEPP_EXPORT int32_t lepp_pedal_count(void) { fillDefaults(); return kCount; }
LEPP_EXPORT const LeppPedalInfo* lepp_pedal_info(int32_t i) { fillDefaults(); return i >= 0 && i < kCount ? kAll[i].info : nullptr; }
LEPP_EXPORT const LeppPedalFuncs* lepp_pedal_funcs(int32_t i) { return i >= 0 && i < kCount ? kAll[i].fns : nullptr; }
