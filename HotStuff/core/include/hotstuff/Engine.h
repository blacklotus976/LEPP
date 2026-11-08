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
#include <array>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "hotstuff/Tract.h"
#include "hotstuff/WordTube.h"
#include "hotstuff/Geometry.h"
#include "hotstuff/Script.h"
#include "hotstuff/VoiceProfile.h"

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
    float folds = 0.3f;            // 0 = the raw input .. 1 = fully glottal. Above ~0.3 the top of /a/ dulls away
    // Perturbations scale with folds. Rated more natural together than either
    // alone (Perturbation Measurements on the Naturalness of Synthesized Vowels,
    // J. Voice 2017). They re-time and re-scale the input; no sound is added.
    float jitterPct = 0.5f;        // cycle-to-cycle pitch, %
    float shimmerDb = 0.3f;        // cycle-to-cycle level, dB
    float vibratoCents = 0.f;      // 0 = a steady tone. Set before prepare().
    float vibratoHz = 5.5f;
    // Sing (throat on): the guitar is levelled and overdriven before the mouth, as a
    // talk-box rig does. A clean plucked string fades and has too few upper
    // harmonics for formants to act on (measured: no F1/F2 until heavy drive).
    // The note's pitch is untouched. The idle and blended dry guitar stay clean.
    float sing = 0.f;              // 0..1
    // Physical throat (throat on only). Your playing moves the vocal folds:
    // their opening follows the note, lung pressure follows how hard you play,
    // and the air is solved through the folds against the sound in the tube.
    // The note's pitch is the only thing taken from the input as is. Lips
    // radiate by Flanagan's model, so formants damp as in a real mouth.
    bool  glottis = false;
    // The defaults are a young woman's: searched against an independent age and gender model,
    // with the words kept, and checked against real women's measures (tools/judge_voice.py). Firmer
    // and shut reads older and more male (Hanson & Chuang 1999); much softer or more open, a child.
    float foldRest = 0.01f;        // cm^2: opening at the middle of the swing (more = longer open, younger)
    float foldSwing = 0.10f;       // cm^2: how far they swing
    float foldSoft = 0.003f;       // cm^2: how gradually they meet: more = softer, less top end, younger
    float foldChink = 0.02f;       // cm^2: the gap at the back that stays open in most women (Sodersten 1990): more = breathier
    float foldQ = 2.5f;            // the folds tune to your note, like a singer's muscles: how sharply they ring
    float foldLowHz = 155.f;       // a woman's folds cannot go lower: notes under this ring an octave up, the same note (0 = never)
    float micCm = 40.f;            // how close the listener is: nearer = more body, as on a directional mic
    // The air behind the words (shape tracks): their tube's areas are relative, so the air through
    // the folds is solved with a fixed load and its own inertia (Titze 2008, Rothenberg 1981).
    float wordInertance = 0.01f;   // g/cm^4: the air column the pulse must push (more = more lean)
    float wordLoadZ = 13.3f;       // the tube's entry, rho c / A (A = 3 cm^2)
    float wordPs = 0.75f;          // lung pressure, in units of 0.8 kPa (6 cm H2O: speech)
    float wordBreath = 0.01f;     // air noise on the pulse, run by the note (no noise at silence)
    float wordAir = 0.2f;          // the jet air of the voiceless sounds
    float wordSustain = 0.35f;     // how much a fading note fades the words (0 = held level, 1 = follows the note)
    float wordLevel = 4.0f;        // and the level of the words
    // Whose mouth (null: the built-in shapes). Set body = voice->body with it.
    std::shared_ptr<const VoiceProfile> voice;
    float topHz = 7000.f;          // where the radiated sound starts to roll off: lower = less metallic ring
};

// One person's voice on the settings: anatomy and folds together.
inline void useVoice(Settings& s, std::shared_ptr<const VoiceProfile> v) {
    s.voice = v;
    if (!v) { s.body = Body{}; return; }
    s.body = v->body; s.glottis = true;
    s.foldRest = v->larynx.rest; s.foldSwing = v->larynx.swing; s.foldSoft = v->larynx.soft; s.foldChink = v->larynx.gap; s.foldLowHz = v->larynx.low;
}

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
    std::vector<float> m_flBuf; size_t m_flPos = 0, m_flCenter = 22; double m_flT = 0, m_flD = -1, m_flDInc = 0; int m_flLeft = 0; int m_flTick = 0, m_flTicksPerCycle = 4; float m_jit = 0, m_jitTgt = 0, m_shim = 0, m_shimTgt = 0;   // folds: flutter delay line
    float m_glotLp = 0, m_singEnv = 0;
    double m_chaos = 0.37;                                               // the jet: deterministic chaos run by the airflow
    float m_trackGain = 1.f;
    float m_foldIc1 = 0.f, m_foldIc2 = 0.f, m_foldUpIc1 = 0.f, m_foldUpIc2 = 0.f, m_foldHz = 220.f, m_foldHzGoal = 220.f, m_foldPk1 = 0.f, m_foldPk = 0.f, m_foldTrim = 1.f; std::array<float, 3> m_ringA{}, m_ringUp{}; bool m_foldUp = false;
    float m_noteLp = 0.f, m_noteAcc = 0.f; int m_noteN = 0, m_notePos = 0, m_noteHop = 0, m_noteDecim = 12; std::array<float, 256> m_noteBuf{}; void findNote();
    float m_folU = 0.f, m_folDc = 0.f, m_breathLp = 0.f, m_jetPre = 0.f;
    // Words from shape tracks: their own tube, shaped frame by frame.
    WordTube m_wordTube;
    float m_wordRadPrev = 0.f;
    float m_cutB0 = 1.f, m_cutB1 = 0.f, m_cutB2 = 0.f, m_cutA1 = 0.f, m_cutA2 = 0.f, m_cutX1 = 0.f, m_cutX2 = 0.f, m_cutY1 = 0.f, m_cutY2 = 0.f;   // low cut, as on a vocal mic
    float m_shapeMix = 0.f, m_shapeOn = 0.f, m_shapeGain = 0.f, m_shapeGainTgt = 0.f, m_shapeVoiced = 0.f, m_shapeVoicedTgt = 0.f;
    float m_jetLp1 = 0.f, m_jetLp2 = 0.f;
    std::vector<float> m_shapeAreas;
    float m_lungEnv = 0;   // physical throat
    const Pose& shapeOf(int phoneme, bool modeA) const;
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
