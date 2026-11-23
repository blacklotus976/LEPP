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
#include "AmpPedals2.h"
#include "AmpPedals3.h"
#include "AmpStack.h"
#include "AmpTube.h"
#include "AmpPlate.h"
#include "CabMic.h"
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
    void process(float* buffer, size_t frameCount) override;   // times itself (the CPU graph), then processTimed()
    void processTimed(float* buffer, size_t frameCount);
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
    enum Slot : int { SComp, SWah, SOd, SFuzz, SOct, SAmp, SMod, SDelay, SReverb, SGate, SBoost, STuner, SVol, SWhammy, SHarm, SEnvf, SVibe, SRotary, SRing, SCrush, STape, SShim, SAcou, STalk, SSinh, SDop, SFold, SCheb, SFnx, SZpl, SLor, SGli, SGrn, SSpc, SStr, SCor, SHtr, SSwl, SRev, SDrop, SDist, SChorus, SFshift, STzf, SLadder, SBox, SApan, SLoop, SBbd, SOpto, SPhase, kSlots };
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
    float gateThreshold = 0.0f;     // the GATE knob, 0..1: 0 = off; otherwise the threshold is -78 dB + 58 dB x knob (so 0.5 = -49 dB, 1 = -20 dB)
    float gateGain = 1.0f; bool gateOpen = true; int gateHold = 0; float m_gateDec = 0.0f, m_gateOpenMul = 1.0f; int m_gateHoldN = 0;   // the gate's state machine
    float tightKnob = 3.5f;         // TIGHT 0..10: the high-pass in front of the first gain stage (30 Hz .. 300 Hz): the low end the amp lets in to be clipped
    float toneStackMode = 0.0f;     // 0 the interacting Fender / Marshall network (Yeh & Smith), 1 the old independent shelves
    FmvStack m_fmv; bool m_fmvOn = true;
    float tubeModel = 0.0f;   // 0 the Koren 12AX7 stage (AmpTube.h), 1 the old tanh soft clip
    TubeAdaa m_tubeAdaa[5]; float m_tubeBias = 0.0f, m_tubeNorm = 1.0f, m_tubeD = -1.0f;
    // per-block constants of the per-sample core (set at the top of process())
    bool  m_blockCore = true;   // the AVX block core (0 = the per-sample reference)
    bool  m_adaa = true;        // antiderivative anti-aliasing on the preamp stages (on top of oversampling)
    float m_tanhBias = 0.0f, m_gateAtk = 1.0f, m_gateRel = 1.0f;
    float m_normD = -1.0f, m_norm = 1.0f;   // softClip normaliser cached per drive value
    bool  m_classA = false;
    float gateHoldMs = 40.0f;       // 0..200 ms: how long the gate stays open after the signal falls under half the threshold (short = a tight chug, long = no chatter on a decaying note)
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
    // The cabinet and the microphones (CabMic.h): an enclosure (1x12 / 2x12 / 4x12 / open back / 8x10), a speaker, and up to two
    // microphones placed in space: type, position on the cone (0 cap .. 1 edge), distance (cm), angle (degrees), the second one's level.
    int    cabEnc = 2, cabSpeaker = 0, micType = 0, mic2Mode = 0, mic2Type = 2;   // speaker 0 = the enclosure's own; mic 2: off / blend / stereo
    float  micPos = 0.35f, micDist = 5.0f, micAngle = 0.0f, mic2Dist = 20.0f, mic2Angle = 25.0f, mic2Level = 0.7f;
    float  lowCut = 80.0f, highCut = 5200.0f;
    float  roomAmount = 0.0f;       // 0..1 how reflective the room is (the four reflections come from the distances)
    float  width = 0.25f;           // stereo spread at the cab
    cabmic::CabMic m_cab;
    void buildCab();                // knobs -> the cabinet model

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
    float  wahBypass = 0.0f;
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
    float compAuto     = 0.0f;    // 1: the paper's automatic make-up, -T (1 - 1/R) dB: a full-scale input leaves at full scale, whatever THRESH and RATIO are
    float compKnee     = 6.0f;    // dB: the width of the soft knee around the threshold (0 = a hard corner)
    float compGr       = 0.0f;    // the smoothed gain change, dB (<= 0)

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
    float modStages   = 6.0f;     // phaser: all-pass stages in series, 2..12 (each pair is one more notch)
    float modSpread   = 0.0f;     // phaser: 0 = every stage at one frequency, 1 = the stages fanned out over ~2 octaves
    float modVoices   = 1.0f;     // chorus/flanger: voices read from the one delay line, 1..4
    float modShape    = 0.0f;     // LFO shape: 0 sine, 1 = the first odd harmonics added (a squarer, choppier sweep)
    float m_lfoPeak = 1.0f, m_lfoKey = -1.0f, m_tremKey = -1.0f;   // cached normalisations of the shaped LFO
    std::array<Allpass1, 12> phaserL, phaserR;   // real phaser stages (6 default, up to 12)
    std::array<float, 12> m_phCs{};              // each stage's own coefficient, refreshed every 16 samples
    float phaserZL = 0.f, phaserZR = 0.f;       // phaser feedback state

    // ── Delay (Echo) ────────────────────────────────────────────────────────────
    float delayTime    = 500.0f;  // ms
    float delayFeedback= 0.3f;    // 0..0.9
    float delayMix     = 0.3f;    // 0..1
    float delayToneHz  = 4000.0f; // the repeats' tone
    float delayTaps    = 1.0f;    // 1..4 taps read from the same line at k/N of the time: 1 = the plain echo
    std::vector<float> delayBufL, delayBufR;
    int   delayPosL = 0, delayPosR = 0;
    float delaySmS = -1.0f;          // delay time in samples, glided toward the knob (< 0 = snap on first block)
    Biquad delayToneL, delayToneR;   // gentle LP in the feedback (natural repeats)

    // Fractional read `d` samples behind `pos` (the slot at `pos` is not yet written: the newest sample is 1 behind): 3rd-order Lagrange on the four samples around the point
    // (Laakso et al. 1996; Dattorro 1997). The nearest tap is d_int - 1 behind, so a delay under 2 samples falls back to linear interpolation.
    static inline float readFrac(const std::vector<float>& buf, int pos, float d) {
        const int   n  = (int)buf.size();
        const int   di = (int)d;
        const float fr = d - (float)di;
        int i0 = pos - di; while (i0 < 0) i0 += n;       // no division: the delay is always shorter than the ring
        int i1 = i0 - 1;   if (i1 < 0) i1 += n;
        if (d < 2.0f) return buf[(size_t)i0] + fr * (buf[(size_t)i1] - buf[(size_t)i0]);
        const int ip = i0 + 1 >= n ? i0 + 1 - n : i0 + 1, i2 = i1 == 0 ? n - 1 : i1 - 1;   // the samples one nearer and one further than the pair
        const float c0 = -fr * (fr - 1.0f) * (fr - 2.0f) * (1.0f / 6.0f), c1 = (fr + 1.0f) * (fr - 1.0f) * (fr - 2.0f) * 0.5f, c2 = -(fr + 1.0f) * fr * (fr - 2.0f) * 0.5f, c3 = (fr + 1.0f) * fr * (fr - 1.0f) * (1.0f / 6.0f);
        return c0 * buf[(size_t)ip] + c1 * buf[(size_t)i0] + c2 * buf[(size_t)i1] + c3 * buf[(size_t)i2];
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
    DattorroPlate m_plate;           // the PLATE reverb type (Dattorro 1997)
    int   prePosL = 0, prePosR = 0;
    float rvGain = 0.015f;           // fixed input gain into the tank

    // ── Bright cap / cut / tube / OD-pedal ────────────────────────────────────
    // (The 5-band graphic EQ moved out to its own effect, EqEffect "eq", so it
    // can sit before and/or after the amp.)
    float brightBypass = 1.0f;    // 1=bright cap on
    float cut = 5.0f;             // 0..10 high-cut (Vox-style)
    Biquad cutFilt;
    int   tubeType = 0;           // 0:6L6 1:EL34 2:KT88 3:6V6
    int   boostType = 0;          // 0:Clean 1:TubeScreamer 2:BluesBreaker 3:Distortion 4:Treble booster (the OC44 circuit)
    int   fuzzType  = 0;          // 0:Classic (two stages) 1:Muff (the four-transistor circuit) 2:Face (the germanium two-transistor circuit)
    float boostDrive = 5.0f;      // 0..10

    // ── Tap tempo ────────────────────────────────────────────────────────────────
    std::vector<float> tapTimes;
    bool tapTempoEnabled = false;

    // ── Per-effect ENABLE (1 = on). Names kept for config back-compat. ────────
    float compBypass   = 0.0f;
    float fuzzBypass   = 0.0f;     // FUZZ: two stacked hard-driven stages, tone tilt
    float fuzzSustain  = 6.0f, fuzzTone = 5.0f, fuzzLevel = 0.25f, fuzzBass = 120.0f, fuzzClip = 3.0f;
    // Each drive pedal has its own oversampler (4x at ordinary rates, 2x from 88.2 kHz, none from 176.4 kHz: the base rate already
    // leaves room for the harmonics there, and a 4x of 192 kHz was 768 kHz of wasted work). The fuzz's two tanh stages and the
    // overdrive are also antiderivative-antialiased (ADAA), on top of the oversampling.
    aa::OversamplerN m_fuzzOs, m_octOs, m_odOs, m_tsOs;   // m_tsOs: the Tube Screamer circuit needs an internal rate of about 192 kHz (a stiff diode edge)
    aa::AdaaTanh m_fuzzAdaa1, m_fuzzAdaa2;
    int m_octFac = 4;
    void applyBoostBlock(float* v, int n);
    Biquad fuzzHp, fuzzLo, fuzzHi;
    float octBypass    = 0.0f;     // OCTAVE: analog-style -1 (flip-flop divider) and +1 (rectifier)
    float octDown = 0.6f, octUp = 0.0f, octDry = 0.7f, octTrackHz = 280.0f, octToneHz = 900.0f;
    Biquad octTrack, octSmooth, octUpHp;
    float octEnv = 0.0f; int octSign = 0; bool octFlip = false;
    // -2: a second flip-flop that changes side on every second change of the first, so it runs at a quarter of the note's rate
    float octDown2 = 0.0f; Biquad octSmooth2; bool octFlip2 = false;
    // ASYM: a DC bias before the clipping curve. A symmetric curve makes odd harmonics only; the bias breaks the symmetry and the
    // curve's even-order terms (the 2nd, 4th ...) appear in proportion to it, as in a real stage that sits off-centre.
    float boostAsym = 0.0f, fuzzAsym = 0.0f;
    struct Dc1 { float x1 = 0, y1 = 0; inline float process(float x, float R) { const float y = x - x1 + R * y1; x1 = x; y1 = std::fabs(y) < 1e-20f ? 0.0f : y; return y; } void reset() { x1 = y1 = 0; } };
    Dc1 m_odDc, m_fuzzDc;
    float modBypass    = 0.0f;
    float delayBypass  = 0.0f;
    float reverbBypass = 0.0f;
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
    pedals::Fold m_fold; pedals::Cheb m_cheb; pedals::Fnx m_fnx; pedals::Zpl m_zpl; pedals::Lorenz m_lor; pedals::Glitch m_gli; pedals::Grain m_grn;
    pedals::Spectra m_spc; pedals::StringR m_str; pedals::Corrupt m_cor; pedals::HarmTrem m_htr; pedals::Swell m_swl; pedals::RevDly m_rev; pedals::Drop m_drop; pedals::Dist m_dist; pedals::Chorus m_chorus; pedals::CryBaby m_cry; pedals::FdnReverb m_fdnHall, m_fdnRoom; pedals::TsCore m_ts; int m_tsFac = 0; pedals::FreqShift m_fshift; pedals::ThroughZero m_tzf; pedals::Ladder m_ladder; pedals::Room m_box; pedals::AutoPan m_apan; pedals::Looper m_loop; pedals::BbdDelay m_bbd; pedals::Opto m_opto; pedals::Phase90 m_ph90; pedals::SpringRev m_spring; pedals::CircuitFx m_cirFuzz, m_cirBoost; aa::OversamplerN m_cirOs; int m_cirFuzzKind = -1;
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
    int  m_phTick = 0; float m_phC = 0.6f;
    float shapedLfo(float phase) const;
    float shapedLfoSC(float s, float c) const;   // the same, from the sine and cosine of the phase (the chorus gets those by angle addition, not by a call per voice)   // the LFO with the series shape knob, -1..1   // the phaser's coefficient, refreshed every 16 samples
    std::atomic<bool> m_chainDirty{false};
    // CPU of this module: the audio thread adds up the time spent and the audio time made; the UI tick turns the difference into a load. One writer each, no locks.
    std::atomic<double> m_cpuBusy{0.0}, m_cpuWall{0.0}; std::atomic<float> m_cpuPeak{0.0f}; double m_cpuBusy0 = 0.0, m_cpuWall0 = 0.0; int m_cpuTick = 0;

    // ── Screen (separate raylib process, see FxUiShared.h) ──────────────────────
    long long m_silentFrames = 0;
    FxUiHost m_ui;
    std::vector<UIParam> m_uiTable;   // uiParams() snapshot, same order as the screen's table
};
