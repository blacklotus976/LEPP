// Engine.h -- the whole effect, host-independent: guitar in -> mouth -> out.
//
//   guitar ─┬─► envelope follower ─► pedal state machine (IDLE/ARMED/RUNNING/HOLDING)
//           │                              │ event clock
//           │                              ▼
//           │                  gestures (task dynamics) ─► Pose ─► Geometry ─► areas
//           │                                                                   │
//           └─► voicing gate ──► Tract (Mode A: back of mouth / Mode B: glottis) ◄┘
//                                   ▲ frication at the constriction, bursts, aspiration
//                                   └─ noise amplitude follows the guitar's envelope
//
// Real-time rules: process() never allocates, never locks (UI <-> audio go
// through atomics and a lock-free library swap), deterministic for a given
// input (seeded noise).
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "hotstuff/Tract.h"
#include "hotstuff/Geometry.h"
#include "hotstuff/Script.h"

namespace hotstuff {

enum class PedalState : int { Idle = 0, Armed, Running, Holding };
enum class Retrigger : int { Restart = 0, Next, Stop };

struct Settings {
    Mode  mode = Mode::B_FullTract;
    Body  body{};
    float wet = 1.0f;              // speak amount: 1 = all mouth, < 1 blends a latency-aligned dry guitar
    float outputGainDb = 0.0f;
    float makeupDb = 18.0f;        // tract gain compensation (keeps the mouth near the input level)
    float character = 0.85f;      // 1 = full lip radiation (brightest, most voice); lower keeps more instrument body
    float triggerDb = -42.0f;      // guitar level that starts an armed event
    float releaseDb = -54.0f;      // below this the guitar counts as silent
    float holdMs = 400.0f;         // silent this long while running -> event ends
    float noiseGain = 0.0f;        // synthetic hiss (frication / burst / aspiration); 0 = the guitar is the only air
    bool  guitarIsAir = true;      // consonants never mute the guitar: F/S/T/K shape it (near-sealed lips, closures)
    float brightness = 0.0f;       // -1 glottal-dark .. 0 raw guitar .. +1 pre-emphasised
    float speed = 1.0f;            // event clock multiplier
    bool  autoNext = true;         // after an event ends, select the next one (skit mode)
    Retrigger retrigger = Retrigger::Restart;
    bool  livePose = false;        // free play: mouth follows the live sliders, always on
    float autoPedalSec = 0.0f;     // > 0: the pedal presses itself every N seconds (timed show)

    // â”€â”€ Neck / larynx â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
    // Larynx height moves the whole tube: lowered = longer tract, darker
    // (classical / "opera" covering); raised = shorter, brighter (belting,
    // screaming). Default 0 = the body's resting position.
    float larynx = 0.0f;           // -1 lowered (+1.2 cm) .. +1 raised (-1.2 cm)
    // Extreme-vocal throat ("metal"): 0 = off. Applies what research on
    // growl/scream finds above the vocal folds:
    //   * the aryepiglottic sphincter narrows the epilarynx -> a bright
    //     "ring" (a strong resonance near 3 kHz);
    //   * the pharynx tightens;
    //   * the false (ventricular) folds vibrate with the source, closing on
    //     every other cycle -> period doubling, a sub-octave growl, and
    //     cycle-to-cycle jitter -> roughness;
    //   * turbulence at the narrowed throat, driven by your playing.
    float metal = 0.0f;            // 0..1
    // Contact: a tongue hitting a lip corner or the lips meeting make a short,
    // wet transient (scaled by your playing -- never a sound of its own).
    float contact = 0.0f;          // 0..1 (opt-in: a contact IS a click, by design)
    // Air pushed through the mouth (0 = the guitar alone, no breath) and how
    // much loud passages lose at the tightest point (Bernoulli kinetic loss:
    // narrow shapes damp and compress, like a real constriction).
    float airflow = 0.0f;          // 0..1 (up to ~300 cm^3/s)
    float pressureDrive = 0.0f;    // 0..1
    // Puffed cheeks: the cheek walls bulge out, the oral cavity grows (up to
    // ~2.5x its cross-section behind the teeth): a bigger, lower resonator.
    float cheekPuff = 0.0f;        // 0..1
    // A living mouth never holds perfectly still: tongue, jaw and lips drift a
    // little (slow, smooth, a few Hz). 0 = frozen (robotic), 1 = loose.
    float liveliness = 0.35f;      // 0..1
    // Whistle: breath through the lip gap (0 = off). The pitch is the mouth's
    // own resonance: tongue forward / smaller cavity = higher.
    float whistle = 0.0f;          // 0..1
    // Formant tuning, as singers do: high notes -> jaw opens, lips spread and
    // show the teeth (the mouth's first resonance stays above the note); low
    // notes -> rounded. The note is found from your playing (no latency).
    float formantTune = 0.0f;      // 0..1
    // Sibilance: turbulence at the constriction during fricatives (S, SH, F,
    // Z...), its air taken from your playing -- the hiss pulses with the
    // guitar's own waveform and is silent when you stop. Independent of
    // noiseGain (that one adds breath everywhere).
    float sibilance = 0.7f;        // 0..1
    // Natural timing: consonants take their real durations (a stop ~70 ms,
    // a fricative ~110 ms...), vowels share the rest -- instead of every
    // letter lasting the same, which is what sounds robotic. Scripts keep
    // their own time units; this only warps how they are played.
    bool  naturalTiming = true;
    // Consonant air: stop bursts, the breath of H, the hiss of F/TH, all made
    // from your playing (its own top harmonics, never synthetic noise). It used
    // to ride on noiseGain, whose default 0 left every consonant but S silent.
    float consonants = 1.0f;       // 0..1
    // Throat on (Mode B): the input is the vocal folds' buzz, so it gets what
    // real folds do to it (Fant's LF model, Klatt & Klatt 1990):
    //   * spectral tilt: a glottal pulse falls ~12 dB/oct, a sawtooth only 6
    //     -- the extra -6 dB/oct above ~500 Hz is most of "robotic" vs human;
    //   * flutter: real folds never hold a pitch exactly. Klatt's flutter,
    //     three slow sines (4.7, 7.1, 12.7 Hz), up to ~1.5% at 1 -- the input
    //     itself is re-timed, nothing is added.
    float folds = 0.6f;            // 0 = the raw input .. 1 = fully glottal
};

// What the UI shows (published by the audio thread, read lock-free).
struct EngineView {
    PedalState state = PedalState::Idle;
    int   eventIndex = -1;
    int   phoneme = -1;
    float eventTimeMs = 0, eventDurationMs = 0;
    float inputDb = -120, outputDb = -120;
    float voicing = 0, frication = 0;
    Pose  pose{};
};

class Engine {
public:
    Engine();
    void prepare(double sampleRate);
    void reset();

    // Settings: written by the UI thread; picked up at the next block.
    void setSettings(const Settings& s);
    Settings settings() const;

    // Events: swapped atomically; the old library is freed on the UI thread.
    void setLibrary(std::shared_ptr<const EventLibrary> lib);
    std::shared_ptr<const EventLibrary> library() const;
    void selectEvent(int index);                  // which event the pedal fires
    int  selectedEvent() const { return m_selected.load(); }

    // Pedal (any thread): a press. Releases are not needed (latch behaviour).
    void pedal();
    void panic();                                 // stop now, back to dry

    // Free play: live articulator targets (used when settings.livePose).
    void setLivePose(const Pose& p);

    // Mono in -> mono out, any block size. in == out allowed.
    void process(const float* in, float* out, size_t n);

    EngineView view() const;

    // For tests/tools.
    const Tract& tract() const { return m_tract; }
    const MouthShape& shape() const { return m_shape; }
    static constexpr int kControlEvery = 32;      // samples per control update

private:
    void control();                               // every kControlEvery samples
    void startEvent(int idx, bool fromSilence);
    void endEvent();
    void targetsAt(float tMs, Pose& tgt, uint32_t& mask, int& segIdx);
    float lfoValue(const Lfo& l, float tSec) const;
    float noise();

    double m_fs = 48000;
    Tract m_tract;
    Geometry m_geo;
    MouthShape m_shape;
    std::vector<float> m_areas;

    // cross-thread
    mutable std::mutex m_settingsMx;
    Settings m_pending;
    std::atomic<bool> m_settingsDirty{true};
    std::shared_ptr<const EventLibrary> m_libPending;
    std::atomic<bool> m_libDirty{false};
    mutable std::mutex m_libMx;
    std::atomic<int> m_selected{0};
    std::atomic<int> m_pedalCount{0};
    std::atomic<bool> m_panic{false};
    std::array<std::atomic<float>, ART_COUNT> m_live{};
    mutable std::mutex m_viewMx;
    EngineView m_view;

    // audio-thread state
    Settings m_s;
    std::shared_ptr<const EventLibrary> m_lib;
    int   m_pedalSeen = 0;
    PedalState m_state = PedalState::Idle;
    int   m_event = -1;
    float m_t = 0;                 // event clock (ms)
    float m_silentMs = 0;
    int   m_seg = -1, m_prevSeg = -1;
    Pose  m_pos{}, m_vel{};
    float m_act = 0, m_actVel = 0; // constriction activation (tract variable)
    int   m_actPlaceIdx = -1;
    float m_actArea = 1;
    float m_voice = 0, m_voiceTgt = 0;
    float m_fricTgt = 0, m_fric = 0;
    float m_burstEnv = 0, m_aspEnv = 0, m_aspMsLeft = 0, m_aspAmp = 0;
    int   m_burstIdx = -1;
    float m_wetMix = 0, m_wetTgt = 0;
    float m_env = 0, m_envSlow = 0;
    float m_preState = 0, m_tiltLp = 0, m_hfLp = 0;
    std::vector<float> m_flBuf; size_t m_flPos = 0, m_flCenter = 22; double m_flT = 0, m_flD = -1, m_flDInc = 0; int m_flLeft = 0;   // folds: flutter delay line
    float m_glotLp = 0;
    float m_fricScale = 1;                                                // fricative strength by place                                                  // folds: glottal tilt
    std::vector<float> m_dryDelay; size_t m_dryPos = 0;   // aligns the dry guitar with the mouth (no comb)
    float m_hpState = 0, m_hpPrev = 0, m_hp2State = 0, m_hp2Prev = 0, m_aspLp = 0;
    uint32_t m_rng = 0x1234567u;
    int   m_ctl = 0;
    float m_autoPedalMs = 0;
    float m_trillPh = 0;           // trill oscillator phase (cycles)
    std::vector<float> m_areasSmooth; float m_velSmooth = 1e-3f;   // slew-limited cross-sections
    float m_outPeak = 0;
    int   m_fricIdx = -1;
    float m_envAtk = 0, m_envRel = 0;
    // metal throat: false-fold period doubling
    float m_ffLp = 0, m_ffPrev = 0, m_ffGain = 1, m_ffTarget = 1;
    int   m_ffToggle = 0;
    // contact transient
    bool  m_hitPrev = false;
    float m_contactEnv = 0.f;
    int   m_contactIdx = -1;
    // liveliness: per-articulator slow wander (two cascaded one-poles of noise)
    std::array<float, ART_COUNT> m_wander1{}, m_wander2{};
    float m_oralVolPrev = -1.f;    // bellows: last oral volume (cm^3)
    float m_bellowsLp = 0.f;       // bellows: slow (static) part, removed
    float m_oralVolSmooth = 20.f;  // bellows: oral volume (cm^3), smoothed
    float m_puffSmooth = 0.f;      // cheek puff, gliding like tissue
    float m_sibLp1 = 0.f, m_sibLp2 = 0.f;   // jet turbulence spectrum
    float m_airPrev = 0.f, m_airPrev2 = 0.f; // "air" from the guitar: previous folded samples
    std::vector<float> m_warpT1;            // natural timing: segment ends for the current event
    void  buildTimeWarp();
    float m_sibCoef = 0.48f;                // its corner (set per fricative from the constriction)
    // note finder for formant tuning: positive zero crossings of a low-passed input
    float m_ptLp = 0.f, m_ptPrev = 0.f, m_f0Est = 0.f; int m_ptSince = 0;
};

// Tube length for a body + larynx height.
inline float tractLengthCm(const Settings& s) { return s.body.lengthCm - 1.2f * s.larynx; }

const char* stateName(PedalState s);

} // namespace hotstuff
