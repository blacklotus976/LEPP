// AmpEffect.h
// A "superset" guitar amplifier + effects rig as a single ISoundEffect. This is
// general amp-modeling DSP topology (not a clone of any product): a full head +
// cab + power section + pedalboard, so one config dials clean / crunch / lead /
// hi-gain / bass / acoustic-ish and anything between.
//
// PROFESSIONAL PASS (what makes it A-tier, not a toy):
//   • The nonlinear amp core (preamp cascade + tone stack + power amp + NFB) runs
//     2× OVERSAMPLED, so clipping harmonics above Nyquist don't fold back as
//     aliased "digital fizz". Core biquads are built at the oversampled rate.
//   • Real FREEVERB reverb (8 combs + 4 allpass / channel), not a single delay.
//   • Real allpass PHASER (cascaded first-order allpass), proper chorus/flanger.
//   • FLUSH-TO-ZERO denormal guard → no CPU spikes on decaying tails.
//   • SMOOTHED gain params → no zipper noise on live tweaks; no per-instance
//     static state; compressor with independent attack AND release.
//
// SIGNAL FLOW (a real rig): in → boost(pedal) → compressor → [2× core: bright
//   cap → N preamp tube stages+gate → tone stack(bass/mid[sweep+scoop]/treble) →
//   5-band GEQ → cut → OD shaping → master → power section(class A/AB, tube type,
//   bias, SAG, power-scaling) → NFB EQ(presence/resonance)] → [FX order] mod /
//   delay / reverb / cabinet(type, mic axis, room, width) → output volume.
//
// Amp is MONO-summing (a real amp is mono in); it re-spreads to stereo at the cab
// (width) and via the stereo mod/delay/reverb — correct for a guitar source,
// harmless (mono-amp colour) on a stereo engine. Leave it out of the chain to
// bypass entirely.
#pragma once
#include "ISoundEffect.h"
#include "AmpDsp.h"
#include "AntiAlias.h"
#include "AmpPedals.h"
#include <array>
#include <vector>
#include <memory>
#include <mutex>
#include <atomic>
#include <string>
#include <set>
#include "IVisualizable.h"
#include "FxUiHost.h"

class AmpEffect : public ISoundEffect {   // ISoundEffect already IS-A IVisualizable
public:
    AmpEffect();
    ~AmpEffect() override;
    bool init(const std::map<std::string, std::string>& params, int sampleRate) override;
    // IVisualizable's real-init overload (1-arg): AmpEffect's screen is driven
    // through ISoundEffect::init instead, so this just forwards with a sane
    // default — "sample_rate" in params still wins if present.
    bool init(const std::map<std::string, std::string>& params) override { return init(params, 44100); }
    void process(float* buffer, size_t frameCount) override;
    void reset() override;
    const char* name() const override { return "amp"; }
    void tapTempo();

    // ── Live-tweak interface used by the amp screen (lepp_fxui.exe "amp") ─────
    // iptr (when non-null) marks a discrete int-backed selector (mod_type,
    // tube_type, ...). These must NOT be read/written through `ptr` as a float:
    // that reinterprets the int's raw bytes as an IEEE-754 float bit pattern
    // (a real bug the previous version had — selecting anything but option 0
    // silently corrupted the backing int and the DSP stayed stuck on option 0).
    struct UIParam { const char* name; float* ptr; float lo, hi; int* iptr = nullptr; };
    std::vector<UIParam> uiParams();                 // the tweakable knobs
    std::string voicingSummary() const;              // header text
    std::map<std::string, std::string> currentSettings() const override;   // every knob, as init() params
    std::mutex        m_uiMutex;                      // guards a knob write vs. the audio rebuild
    std::atomic<bool> m_uiDirty{false};              // set by the panel; process() rebuilds on it
    // ── The signal chain: every pedal and the amp itself, in the order the sound
    // goes through them. Pedals before AMP feed its input, pedals after it sit in
    // its effects loop. The UI thread changes it; the audio thread picks the new
    // order up at the top of a block, never in the middle of one.
    enum Slot : int { SComp, SWah, SOd, SFuzz, SOct, SAmp, SMod, SDelay, SReverb, SGate, SBoost, STuner, SVol, SWhammy, SHarm, SEnvf, SVibe, SRotary, SRing, SCrush, STape, SShim, SAcou, STalk, SSinh, SDop, kSlots };
    static const std::array<int, kSlots>& defaultChain();
    static const char* slotKey(int s);
    std::array<int, kSlots> chainOrder() const;
    void setChainOrder(const std::array<int, kSlots>& order);      // UI thread
    void moveSlot(int from, int to);                                // UI thread
    // Presets: one JSON file each in %APPDATA%\LEPP\amp_presets, every knob and the pedal order.
    static std::string presetDir();
    std::vector<std::string> presetNames() const;
    bool storePreset(const std::string& name, std::string& msg);
    bool loadPreset(const std::string& name, std::string& msg);
    bool deletePreset(const std::string& name, std::string& msg);
    void applySettings(const std::map<std::string, std::string>& s);   // knobs and order, live, no allocation on the audio side
    std::string m_presetStatus, m_presetNameFromUi;
    bool m_presetsDirty = true;
    std::atomic<bool> m_frozen{false};       // FREEZE: knobs and order locked (the footswitches and the tuner still work)
    static bool freezeExempt(const char* name);
    float tunerHz() const { return m_tuner.hz.load(); }
    float meterIn()  const { return meterInPeak; }    // input peak, for the panel's VU meter
    float meterOut() const { return meterOutPeak; }   // output peak (post-limiter)
    // ─── IVisualizable ──────────────────────────────────────────────────────
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void drawCustomUI() override;
    void destroyRaylibScreen() override;

private:
    double sr     = 44100.0;   // host rate
    int    osFactor = 8;       // core oversampling factor: 1 (off), 2, 4, 8 or 16
    double coreFs = 88200.0;   // sr * osFactor — the rate the nonlinear core runs at
    float  envScale = 0.5f;    // (44.1k/sr)/osFactor — keeps env time-constants right at core rate
    // per-sample decays tuned at 44.1 kHz, rescaled to the real rate in init()
    float  m_meterDecay = 0.999f, m_limDecay = 0.9995f, m_smoothCoef = 0.004f;
    double m_wahBlockRs = 1.0;
    aa::OversamplerN os;       // wraps the nonlinear core (half-band FIR, ~100 dB stopband)
    // ADAA state for every nonlinearity in the core (one per stage: each needs
    // its own previous input). See AntiAlias.h.
    std::array<aa::AdaaTanh, 5> m_stageAdaa;
    aa::AdaaTanh     m_boostAdaa;
    aa::AdaaHardClip m_boostClip;

    Biquad dcBlock;            // sub-rumble guard

    // ── Voicing model ─────────────────────────────────────────────────────────
    std::string model = "crunch";   // clean|crunch|lead|hi_gain|bass|acoustic

    // ── Input / preamp ────────────────────────────────────────────────────────
    float  inputGain   = 1.0f;      // "drive" / "gain"
    Biquad brightCap;               // input bright high-shelf (treble bleed)
    // Stored as float (not int) so it can be a normal live-tweakable UI knob —
    // an earlier version stored this as int and exposed a SEPARATE int as a
    // "selector" through a float* pointer, which corrupted it (see UIParam).
    float  preampStages= 2.0f;      // 1..5 cascaded tube stages
    float  preampBias  = 0.12f;     // asymmetry → even-harmonic tube warmth
    float  stageMakeup = 1.0f;      // per-stage gain comp
    std::array<Biquad, 5> interStageHP;   // highpass between stages (anti-mud)
    float  preampBypass = 1.0f;     // toggle, 1=on — off skips ALL preamp waveshaping (raw signal through)

    // ── Noise gate: soft-knee downward expander, applied PRE-distortion ───────
    // (see preamp() — placed before the drive/waveshaping cascade, same as a
    // real noise-gate pedal sitting in front of the amp, so the nonlinear
    // stages never see the noise floor to amplify/color into audible hiss).
    float gateThreshold = 0.0f;     // 0 = off
    // per-block constants of the per-sample core (set at the top of process())
    bool  m_blockCore = true;   // the AVX block core (0 = the per-sample reference)
    bool  m_adaa = true;        // antiderivative anti-aliasing on the preamp stages (on top of oversampling)
    float m_tanhBias = 0.0f, m_gateAtk = 1.0f, m_gateRel = 1.0f;
    float m_normD = -1.0f, m_norm = 1.0f;   // softClip normaliser cached per drive value
    bool  m_classA = false;
    float gateReleaseMs = 150.0f;   // 10..500ms — how long tails ring before the gate closes
    float gateEnv = 0.0f;

    // ── Tone stack ────────────────────────────────────────────────────────────
    float bass = 5.0f, mid = 5.0f, treble = 5.0f;   // 0..10
    float midFreqHz = 650.0f;       // mid sweep
    float scoop = 0.0f;             // 0..10 extra mid scoop (metal contour)
    std::string toneModel = "american"; // american|british|modern
    Biquad bassFilt, midFilt, scoopFilt, trebleFilt;
    float  eqBypass = 1.0f;         // toggle, 1=on — off skips the whole tone stack (bass/mid/treble/scoop/cut)

    // ── Power amp ─────────────────────────────────────────────────────────────
    float  master       = 5.0f;     // 0..10 → power-amp drive
    std::string powerClass = "AB";  // A|AB
    float  bias         = 0.5f;     // 0=cold(crossover edge) .. 1=hot(smoother)
    float  sagAmount    = 0.25f;    // 0..1 supply sag (touch-sensitive bloom)
    float  sagEnv       = 0.0f;
    float  negFeedback  = 0.5f;     // 0..1 damping (lower = looser/more harmonics)
    float  powerScale   = 1.0f;     // 0..1 "wattage" → breakup at low volume
    float  powerBypass  = 1.0f;     // toggle, 1=on — off skips drive/sag/clipping (still runs presence/resonance)

    // ── Negative-feedback EQ ───────────────────────────────────────────────────
    float presence = 5.0f, resonance = 5.0f;   // 0..10
    Biquad presenceFilt, resonanceFilt;

    // ── Cabinet / speaker ─────────────────────────────────────────────────────
    float  cabOn = 1.0f;            // toggle (like the other *_bypass flags), 1=on
    std::string cabType = "4x12";   // 1x12|2x12|4x12|open_back|bass_8x10
    float  micAxis = 0.5f;          // 0=cap edge(dark) .. 1=on-axis(bright)
    float  lowCut = 80.0f, highCut = 5200.0f;
    float  roomAmount = 0.0f;       // 0..1 early-reflection ambience
    float  width = 0.25f;           // stereo spread at the cab
    Biquad cabResL, cabLowL, cabLow2L, cabHighL, cabResR, cabLowR, cabLow2R, cabHighR;   // LP is 4th order
    // Sized in init() from sr (like delayBufL/preL/etc.) — a fixed 2048-sample
    // array was a silent out-of-bounds read/write waiting to happen once sr
    // went past ~46 kHz (roomDelayL/R = 0.011-0.013 * sr with no clamp).
    std::vector<float> roomL, roomR;
    int roomPosL = 0, roomPosR = 0, roomDelayL = 0, roomDelayR = 0;

    // ── Wah ────────────────────────────────────────────────────────────────────
    std::string wahMode = "lfo";    // lfo | auto
    float  wahRate  = 2.0f;
    float  wahDepth = 0.0f;         // 0 = OFF
    float  wahQ     = 4.0f;
    float  wahMin   = 400.0f, wahMax = 1800.0f;
    float  wahPhase = 0.0f, wahEnv = 0.0f;
    bool   wahActive = false;
    Biquad wahFilt;
    float  m_wahMakeup = 2.5f;
    float  m_mixDry = 0.7071f, m_mixWet = 0.7071f;
    float  m_tremNorm = 1.0f;
    bool   m_presOn = false, m_resOn = false;   // presence / resonance away from 0 dB   // equal-power dry/wet of the modulation pedal
    float  wahBypass = 1.0f;
    float  wahAuto = 0.0f;     // 0 the sweep follows the LFO, 1 your picking   // toggle, 1=on (in addition to wahDepth==0 already disabling it)

    // ── Output ────────────────────────────────────────────────────────────────
    float outputVolume = 0.7f;

    // ── Compressor (feed-forward, separate attack + release) ──────────────────
    float compThreshold = 0.5f;   // 0..1
    float compRatio    = 3.0f;    // 1..10
    float compAttack   = 5.0f;    // ms
    float compRelease  = 80.0f;   // ms  (NEW — was tied to attack)
    float compMix      = 0.5f;    // 0..1
    float compEnv      = 0.0f;
    float compMakeup   = 0.0f;    // dB, after the squeeze

    // ── Boost (clean pre-gain) ─────────────────────────────────────────────────
    float boostGain    = 1.0f;    // 1..10 linear

    // ── Modulation ──────────────────────────────────────────────────────────────
    int   modType      = 0;       // 0:Tremolo 1:Chorus 2:Flanger 3:Phaser 4:Vibrato
    float modRate      = 2.0f;    // Hz
    float modDepth     = 0.5f;    // 0..1
    float modFeedback  = 0.0f;    // 0..0.9
    float modMix       = 0.5f;    // 0..1
    float modPhase     = 0.0f;
    std::vector<float> modDelayL, modDelayR;
    int   modDelayPos = 0;
    std::array<Allpass1, 6> phaserL, phaserR;   // real phaser stages
    float phaserZL = 0.f, phaserZR = 0.f;       // phaser feedback state

    // ── Delay (Echo) ────────────────────────────────────────────────────────────
    float delayTime    = 500.0f;  // ms
    float delayFeedback= 0.3f;    // 0..0.9
    float delayMix     = 0.3f;    // 0..1
    float delayToneHz  = 4000.0f; // the repeats' tone
    std::vector<float> delayBufL, delayBufR;
    int   delayPosL = 0, delayPosR = 0;
    float delaySmS = -1.0f;          // delay time in samples, glided toward the knob (< 0 = snap on first block)
    Biquad delayToneL, delayToneR;   // gentle LP in the feedback (natural repeats)

    // Linear-interpolated read `d` samples (fractional) behind `pos`.
    static inline float readFrac(const std::vector<float>& buf, int pos, float d) {
        const int   n  = (int)buf.size();
        const int   di = (int)d;
        const float fr = d - (float)di;
        const int   i0 = ((pos - di) % n + n) % n;
        const int   i1 = (i0 - 1 + n) % n;
        return buf[(size_t)i0] + fr * (buf[(size_t)i1] - buf[(size_t)i0]);
    }
    double lastTapTime = 0.0;        // member (was a shared static)

    // ── Reverb (Freeverb) ────────────────────────────────────────────────────────
    int   reverbType   = 0;       // 0:Spring 1:Hall 2:Plate 3:Room
    float reverbDecay  = 2.0f;    // 0.5..5
    float reverbPreDelay= 20.0f;  // ms
    float reverbTone = 0.5f;   // 0 darker .. 1 brighter than its type
    float reverbMix    = 0.3f;    // 0..1
    CombBank8 combBankL, combBankR;              // 8 Freeverb combs per side, one AVX2 lane each
    int combSizesL[8] = {}, combSizesR[8] = {};
    uint32_t m_eqOn = 0x1Fu;                     // tone-stack bands that are not 0 dB
    std::array<AllpassFV,4> apL,   apR;
    std::vector<float> preL, preR;   // predelay lines
    int   prePosL = 0, prePosR = 0;
    float rvGain = 0.015f;           // fixed input gain into the tank

    // ── Bright cap / cut / tube / OD-pedal ────────────────────────────────────
    // (The 5-band graphic EQ moved out to its own effect, EqEffect "eq", so it
    // can sit before and/or after the amp.)
    float brightBypass = 1.0f;    // 1=bright cap on
    float cut = 5.0f;             // 0..10 high-cut (Vox-style)
    Biquad cutFilt;
    int   tubeType = 0;           // 0:6L6 1:EL34 2:KT88 3:6V6
    int   boostType = 0;          // 0:Clean 1:TubeScreamer 2:BluesBreaker 3:Distortion
    float boostDrive = 5.0f;      // 0..10

    // ── Tap tempo ────────────────────────────────────────────────────────────────
    std::vector<float> tapTimes;
    bool tapTempoEnabled = false;

    // ── Per-effect ENABLE (1 = on). Names kept for config back-compat. ────────
    float compBypass   = 1.0f;
    float fuzzBypass   = 0.0f;     // FUZZ: two stacked hard-driven stages, tone tilt
    float fuzzSustain  = 6.0f, fuzzTone = 5.0f, fuzzLevel = 0.25f, fuzzBass = 120.0f, fuzzClip = 3.0f;
    aa::OversamplerN m_fuzzOs, m_octOs;   // the fuzz's and the octave's own 4x
    Biquad fuzzHp, fuzzLo, fuzzHi;
    float octBypass    = 0.0f;     // OCTAVE: analog-style -1 (flip-flop divider) and +1 (rectifier)
    float octDown = 0.6f, octUp = 0.0f, octDry = 0.7f, octTrackHz = 280.0f, octToneHz = 900.0f;
    Biquad octTrack, octSmooth, octUpHp;
    float octEnv = 0.0f; int octSign = 0; bool octFlip = false;
    float modBypass    = 1.0f;
    float delayBypass  = 1.0f;
    float reverbBypass = 1.0f;
    int   fxOrder      = 0;        // 0: pre-cab (pedalboard) 1: post-cab (studio)

    // ── Smoothed continuous gains (zipper-free) ───────────────────────────────
    Smooth sDrive, sMaster, sBoost, sOutVol, sSag;
    float  limEnv = 0.0f;   // output soft-limiter envelope (0-latency, fast atk/slow rel)

    // ── Input/output metering for the panel (VU + clip) ───────────────────────
    // Written on the audio thread, read on the UI thread — a benign race on a
    // slow-moving float is fine for a meter (same tolerance as the existing
    // wah/gate envelopes), so plain floats, no atomics needed for a display-only value.
    float meterInPeak = 0.f, meterOutPeak = 0.f;

    // ── Methods ───────────────────────────────────────────────────────────────
    void  applyModel();
    void  rebuildFilters();
    void  buildReverb();
    void  coreBlock(float* v, int n);   // the oversampled core, one base sample's worth at a time
    float gateBase(float x);        // the input gate, base rate
    float preamp(float x);          // bright → N stages → gate (core rate)
    float powerAndStack(float x);   // tone stack → GEQ/cut/OD → power → NFB (core rate)
    inline float ampCore(float x) { return powerAndStack(preamp(x)); }
    float applyBoost(float x);
    void  processCompressor(float* buf, size_t n);
    void  processModulation(float* buf, size_t n);
    void  processDelay(float* buf, size_t n);
    void  processReverb(float* buf, size_t n);
    void  applyCabinet(float* buf, size_t n);
    void  runSlot(int slot, float* buf, size_t n);
    void  processWah(float* buf, size_t n);
    void  processOd(float* buf, size_t n);
    void  processFuzz(float* buf, size_t n);
    void  processOctave(float* buf, size_t n);
    void  runAmp(float* buf, size_t n);
    void  updateWah(const float* buf, size_t start, size_t len);
    std::array<int, kSlots> m_chain = defaultChain();     // audio thread
    std::array<int, kSlots> m_chainUi = defaultChain();   // UI side, under m_uiMutex
    pedals::Gate m_gate; pedals::Boost m_boost; pedals::Tuner m_tuner; pedals::Volume m_vol;
    pedals::Whammy m_whammy; pedals::Harmony m_harm; pedals::EnvFilter m_envf; pedals::Vibe m_vibe;
    pedals::Rotary m_rotary; pedals::Ring m_ring; pedals::Crush m_crush; pedals::Tape m_tape; pedals::Shimmer m_shim;
    pedals::Acoustic m_acou; pedals::TalkBox m_talk; pedals::SinhZ m_sinh; pedals::Doppler m_dop;
    // Footswitches never click: a pedal switched on or off crossfades over 12 ms.
    std::array<float, kSlots> m_fade{};      // 0 off .. 1 on, per slot
    float ampOn = 1.0f;        // AMP ON: 0 = the whole effect passes the input through
    float ampStageOn = 1.0f;   // AMP STAGE: 0 = preamp, tone stack and power skipped; pedals and cabinet still run
    float m_ampFade = 1.0f;
    std::vector<float> m_dryAll;
    void processOn(float* buffer, size_t frameCount);
    std::vector<float> m_dry;                // the dry copy during a crossfade
    bool m_force = false;                    // the built-in pedals run while their switch says off
    bool slotOn(int s) const;
    void setForce(int s, bool on);
    void resetSlot(int s);
    void runSlotSmooth(int s, float* buf, size_t n);
    int  m_phTick = 0; float m_phC = 0.6f;   // the phaser's coefficient, refreshed every 16 samples
    std::atomic<bool> m_chainDirty{false};

    // ── Screen (separate raylib process, see FxUiShared.h) ──────────────────────
    long long m_silentFrames = 0;
    FxUiHost m_ui;
    std::vector<UIParam> m_uiTable;   // uiParams() snapshot, same order as the screen's table
};
