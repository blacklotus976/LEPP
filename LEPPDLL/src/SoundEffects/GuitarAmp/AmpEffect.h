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
#include <filesystem>
#include <chrono>
#include "ISoundEffect.h"
#include "AmpDsp.h"
#include "AntiAlias.h"
#include "AmpPedals3.h"   // shared DSP pieces (the pedals themselves live in lepp_pedals.dll)
#include "AmpPower.h"     // the physical power amp: supply, phase inverter, grid conduction, transformer, speaker load, NFB
#include "../PedalApi/LeppPedal.h"
#include "RateConv.h"
#include "AmpStack.h"
#include "AmpTube.h"
#include "AmpPlate.h"
#include "CabMic.h"
#include <array>
#include <map>
#include <vector>
#include <memory>
#include <mutex>
#include <atomic>
#include <string>
#include <set>
#include "IVisualizable.h"
#include "FxUiHost.h"

class CabinetEffect;   // the IR convolver (CabinetEffect.h)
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
    void startLatencyTest();                       // the rate unit TEST (also callable from tests): 0.75 s, the input paused, the output muted
    bool latencyResult(int& lagSamples, float& ms); // false while it measures; lag -1 = nothing came out   // times itself (the CPU graph), then processTimed()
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
    // (2026-12-05) SECTION LEVERS: each deeper part of the amp can be switched OFF: its knobs go to the plain amp's values (NOISE: silent) and
    // are greyed; what the player set is kept (m_secStash) and comes back when the lever is ON again. The fitters try each lever ON and OFF.
    static constexpr int kSecs = 9;
    float m_sec[kSecs] = { 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };   // NOISE starts OFF
    std::map<std::string, float> m_secStash;
    static int secOfKey(const std::string& key);    // the lever a key belongs to (-1: none)
    static const char* secKey(int s);               // "sec_noise", ...
    void applySecLevers();                          // the fields follow the levers (stash / restore)
    void unstashAll();
    std::vector<UIParam> uiParams();                 // the tweakable knobs
    std::string voicingSummary() const;              // header text
    std::map<std::string, std::string> currentSettings() const override;   // every knob, as init() params
    std::mutex        m_uiMutex;                      // guards a knob write vs. the audio rebuild
    std::atomic<bool> m_uiDirty{false};              // set by the panel; process() rebuilds on it
    // ── The signal chain: every pedal and the amp itself, in the order the sound
    // goes through them. Pedals before AMP feed its input, pedals after it sit in
    // its effects loop. The UI thread changes it; the audio thread picks the new
    // order up at the top of a block, never in the middle of one.
    enum Slot : int { SComp, SWah, SOd, SFuzz, SOct, SAmp, SMod, SDelay, SReverb, SGate, SBoost, STuner, SVol, SWhammy, SHarm, SEnvf, SVibe, SRotary, SRing, SCrush, STape, SShim, SAcou, STalk, SSinh, SDop, SFold, SCheb, SZpl, SLor, SGli, SGrn, SSpc, SStr, SCor, SHtr, SSwl, SRev, SDrop, SDist, SChorus, SFshift, STzf, SLadder, SBox, SApan, SLoop, SBbd, SOpto, SPhase, SUnder, SBells, SSleigh, SCrooner, SSnow, SFrost, SDrums, SEngine, SRpm, SRain, kSlots };
    static const std::array<int, kSlots>& defaultChain();
    std::array<int, kSlots> glueRpm(std::array<int, kSlots> o) const;   // RPM and the pedals it is linked to sit together: RPM, ENGINE, RAIN, DRUMS
    bool rpmLinked(int s) const;   // RPM is on the board and its lever for this pedal is ON
    float m_loopState = 0.0f, m_loopLen = 0.0f, m_loopPos = 0.0f, m_rpmFoot = 1.0f;   // (2026-12-15) the looper's state and the RPM foot switch, for the screen
    float m_rpmNow = 1.0f, m_rpmShow = 800.0f;   // the revs: the multiplier sent, the revs shown
    static const char* slotKey(int s);
    std::array<int, kSlots> chainOrder() const;
    void setChainOrder(const std::array<int, kSlots>& order);      // UI thread
    void moveSlot(int from, int to);                                // UI thread
    // Presets: one JSON file each in %APPDATA%\LEPP\amp_presets, every knob and the pedal order.
    static std::string presetDir();
    std::vector<std::string> presetNames() const;
    bool storePreset(const std::string& name, std::string& msg);
    // TONE PRESETS: a preset of one part only (0 amp, 1 cabinet, 2 pedals, 3 rates). Loading one sets only that part's keys,
    // so parts stack: an amp preset, then a cabinet preset on top, changes only what each holds.
    int partOfKey(const std::string& key) const;
    int pedalOfKey(const std::string& key) const;   // the pedal slot a key belongs to (-1: none)
    std::string partDir(int part) const;
    std::vector<std::string> partNames(int part) const;
    bool storePart(int part, const std::string& name, std::string& msg, int onlySlot = -1);
    bool loadPart(int part, const std::string& name, std::string& msg);
    bool deletePart(int part, const std::string& name, std::string& msg);
    bool loadPreset(const std::string& name, std::string& msg);
    bool deletePreset(const std::string& name, std::string& msg);
    void applySettings(const std::map<std::string, std::string>& s);   // knobs and order, live, no allocation on the audio side
    std::string m_presetStatus, m_presetNameFromUi;
    bool m_presetsDirty = true;
    // SUPER presets: the amp becomes one real amp. Its build is set and locked, and each of the real amp's knobs drives ours through a fitted curve
    // (tests/tools/fit_super.py writes them to amp_presets/super/*.json).
    struct SuperMap { std::string ours; bool log = false; double at0 = 0, at10 = 0, taper = 1; std::vector<double> low; };   // low: a correction at GAIN 0,1,2.. (0 at the next whole number and above)
    struct SuperKnob { std::string name; std::vector<SuperMap> maps; float val = 5.0f; };
    std::vector<SuperKnob> m_superKnobs; int m_superActive = -1; std::string m_superName; bool m_superFitted = false;
    // DELETED presets: 30 days in amp_presets/deleted/<folder>/ before they are erased (TONE PRESETS > DELETED brings them back)
    struct Binned { std::string sub, name; int daysLeft; std::filesystem::file_time_type when; };
    static std::vector<Binned> binList();
    int m_pageOff[6] = {};   // (22) the first preset name sent to the UI, per list (4: whole rigs)
    bool restoreBinned(int index, std::string& msg);
    std::vector<std::string> superNames() const;
    bool loadSuper(int index, std::string& msg);
    // (20) a SUPER's locked ranges: every build key the box found, held inside [lo, hi]; the keys a real knob drives are locked outright
    std::map<std::string, std::pair<float, float>> m_superRange; std::set<std::string> m_superDriven;
    // (20) cabinet SUPER presets (amp_presets/super/cab/*.json, fit_gd_cab's _super files): values, locked selectors, ranges
    std::vector<std::string> cabSuperNames() const;
    bool loadCabSuper(int index, std::string& msg);
    int m_cabSuperActive = -1; std::string m_cabSuperName; std::map<std::string, std::pair<float, float>> m_cabRange; std::set<std::string> m_cabLocked;
    bool superClamp(const std::string& key, float& v) const;   // false: the key is locked (a real knob drives it)
    void superApply();   // the real knobs' values -> our knobs
    std::atomic<bool> m_frozen{false};       // FREEZE: knobs and order locked (the footswitches and the tuner still work)
    // ── The rate unit (top right of the screen) ──
    // Per pedal: the rate the player wants it to run at (0 = its own default, which is the host rate times its own
    // oversampling). Saved in the settings as "sr_route" ("fuzz:192000,tape:96000"), so presets, FREEZE, export and the
    // autosave ("last") carry it. PLAN ONLY for now: the audio does not route through it yet (the pedals still use their own oversampling).
    std::array<int, 64> m_srUser{};
    std::atomic<int> m_lastBlock{0};
    // The pedalboard: which pedals are on it (off it = always off), and the player's own colour for each (0 = the default).
    // Saved as "board_off" (the keys taken off the board: empty = every pedal, as before) and "pedal_colors" ("fuzz:ff8800").
    std::array<bool, 64> m_board = [] { std::array<bool, 64> a{}; a.fill(true); return a; }();
    std::array<uint32_t, 64> m_color{};
    // The latency TEST (rate unit): 0 idle, 1 armed (buffer ready), 2 measuring (audio thread), 3 measured (service thread analyses)
    static constexpr int kTestBurst = 2048;
    static float testSignal(int n);
    std::atomic<int> m_testState{0}; int m_testPos = 0; std::vector<float> m_testOut;
    int m_testLag = -1, m_testRuns = 0; float m_testMs = 0.f;
    int  slotOwnRate(int s) const;                  // the rate this pedal runs at inside, by its own oversampling (Hz)
    std::string srRouteString() const;
    std::string boardString() const; void boardParse(const std::string& v);
    std::string colorString() const; void saveColors() const; void loadColors(); void colorParse(const std::string& v);
    void analyseTest();
    void srRouteParse(const std::string& v);
    static bool freezeExempt(const char* name);
    float tunerHz() const;
    void serviceTick() { maintain(); }        // what the screen does every frame (tests call it without a screen)
    int pedalsMade() const { int n = 0; for (const PedalSlot& p : m_ped) if (p.inst) ++n; return n; }
    float paInPeak() const { return m_pa.inPeak(); }   // tests: the drive into the physical power amp
    float meterIn()  const { return meterInPeak; }    // input peak, for the panel's VU meter
    float meterOut() const { return meterOutPeak; }   // output peak (post-limiter)
    // ─── IVisualizable ──────────────────────────────────────────────────────
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void drawCustomUI() override;
    void destroyRaylibScreen() override;
    void uiChange(int idx, float v);   // what a moved control on the screen does (tests call it too)
    int  uiIndexOf(const std::string& name);   // a control's index on the screen, or -1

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
    std::array<TubeAdaa, 5> m_softAdaa2;   // the soft-clip stages in second-order ADAA (ANTI-ALIAS = FAST)
    float aaMode = 0.0f;                    // ANTI-ALIAS knob: 0 HQ, 1 FAST
    int m_aaOrder = 1;                      // 1: first-order ADAA at the full oversampling; 2: second-order at half of it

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
    std::atomic<float> m_stagesWant{ -1.0f };   // STAGES asked on the screen, applied at the bottom of a 5 ms dip (-1: none)
    float tightUse = -1.0f;         // (2026-12-11) the TIGHT the filters are designed at: glides to tightKnob over ~25 ms (-1: not set yet, snaps)
    float tightKnob = 3.5f;         // TIGHT 0..10: the high-pass in front of the first gain stage (30 Hz .. 300 Hz): the low end the amp lets in to be clipped
    float toneStackMode = 0.0f;     // 0 the interacting Fender / Marshall network (Yeh & Smith), 1 the old independent shelves
    FmvStack m_fmv; bool m_fmvOn = true;
    float stackScale[4] = { 1, 1, 1, 1 };
    float stackMorph = 0.0f, stackTo = 0.0f;   // (2026-12-15) STACK MORPH 0..1 toward the circuit STACK TO (0: the CIRCUIT alone, as before)
    // CABLE / PICKUP: the guitar's own load at the very input. The pickup is an inductor L with its coil resistance Rc, the cable a
    // capacitance C, loaded by R (the guitar's volume and tone pots in parallel with the amp's 1 M input): H(s) = R / ((R + Rc) +
    // s (L + Rc R C) + s^2 L R C): a resonant peak at 1 / (2 pi sqrt(L C)), then -12 dB / octave. CABLE 0 = off (no load at all).
    int ampModelIdx = 1, toneModelIdx = 0;   // AMP MODEL / STACK MODEL as selectors (the strings model / toneModel follow them)
    float cablePf = 0.0f, pickupH = 2.5f, loadK = 200.0f;
    double cbB[3] = {}, cbA[3] = {}, cbZ[2][2] = {}; float cbKey[4] = { -1, -1, -1, -1 };   // STACK C1 / C2 / C3 / R4: the tone stack's parts x (fitted per amp; 1 = the published values)
    float tubeModel = 0.0f;   // 0 the Koren 12AX7 stage (AmpTube.h), 1 the old tanh soft clip
    const TriodeCurve& tcurve() const { return m_tc ? *m_tc : TriodeCurve::shared(); }
    TubeAdaa m_tubeAdaa[5]; float m_tubeBias = 0.0f, m_tubeNorm = 1.0f, m_tubeD = -1.0f, m_tubeBiasKey = -99.0f; bool m_restPending = true; float m_sagG = 1.0f; void restTubes();   // (the resting level follows BIAS too: a preset that moved only BIAS started off-centre: a loud thump)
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

    // ── The physical power amp (AmpPower.h) and what it adds ────────────────────
    // POWER MODEL 1 (the default) is the physical stage; 0 the classic clip + shelves (kept to compare, and for old presets that ask for it).
    float  powerModel  = 1.0f;
    float  bplusMs     = 15.0f;     // B+ TIME: the supply's filter-cap time constant (ms): fast = tight, slow = bloom
    int    rectifier   = 0;         // 0 silicon, 1 tube (more sag, slower)
    float  biasX       = 0.15f;     // BIAS X: grid conduction charging the power-tube coupling caps (the gap after a hard hit)
    float  ripple      = 0.0f;      // RIPPLE: the supply's ripple under load
    float  hum         = 0.0f;      // HUM: heater hum into the first stage (amplified by the gain, like a real amp)
    float  hiss = 0.0f, hissColor = 0.33f;   // HISS: the first tube's noise (before the gain); HISS COLOUR: brown .. pink .. white .. bright
    float  buzz = 0.0f;          // BUZZ: rectifier ripple at twice the mains leaking to the output (more when the supply sags, more with a tube rectifier)
    float  noiseFloor = 0.0f;    // FLOOR: the power amp's own hiss, independent of GAIN
    int    mains = 0;            // MAINS: 0 = 60 Hz, 1 = 50 Hz (HUM, BUZZ, RIPPLE)
    uint32_t m_rng = 0x9E3779B9u; float m_pk[3] = {0, 0, 0}, m_brown = 0, m_brA = 0.99f, m_wPrev = 0, m_pinkPrev = 0, m_buzzPh = 0, m_buzzW = 0, m_flLp = 0, m_flA = 0.5f;
    float  m_humG = 0, m_hissG = 0;   // HUM, HISS as gains (from their dB knobs, in prepare)
    float  noiseW(); float hissSample();
    float  piBalance   = 0.2f;      // PI MISMATCH: the phase inverter's two halves unequal (even harmonics)
    float  xfmrDrive   = 0.12f;     // XFMR DRIVE: output-transformer core saturation (bass)
    float  xfmrHyst    = 0.0f;      // XFMR HYST: the core's hysteresis (2026-12-15; 0 none)
    float  xfmrLowHz   = 28.0f, xfmrHighHz = 16000.0f;   // its primary inductance and leakage: the low and high corners
    // the treble after the last clipping stage (2026-11-30): the transformer's leakage resonance (XFMR Q: 0.6 = the old smooth corner;
    // higher rings like a real output transformer's leakage inductance against its winding capacitance: sharp edges on a clipped
    // wave), the phase inverter's input corner (PI Hz) and the presence network's corner (PRES Hz). The defaults are the old values.
    float  xfmrQ = 0.6f, piHz = 16000.0f, presHz = 3200.0f;
    // PRES POST / DEPTH POST (dB at PRESENCE / RESONANCE 10, re 5; 0 = off, the old amp): the part of the presence and depth networks'
    // effect that is still heard when the power amp is saturated, as shelves on what it hands the speaker (PRES Hz; the speaker's
    // resonance). Measured: in every high-gain fit the saturated loop left PRESENCE doing nothing (-42 dB end to end on the LBX-S) while
    // the real amps' presence moves their top octave ~3 dB per two steps. One biquad each at the base rate, skipped when off.
    float  presPost = 0.0f, resPost = 0.0f;
    Biquad m_presPost, m_resPost; bool m_ppOn = false, m_rpOn = false;
    float  spkLoad     = 1.0f;      // SPKR LOAD: the speaker's impedance loads the power amp (its resonance follows the cabinet)
    float  spkImpScale = 1.0f;      // SPKR IMP: the impedance bump's height (x the cabinet's own)
    power::PowerAmp m_pa; float m_humPh = 0.0f, m_humW = 0.0f;
    // the preamp's memory: grid conduction charging each stage's coupling cap (bloom, and blocking when it is overdone),
    // the Miller capacitance's low-pass at each grid, the cathode follower that drives the tone stack, and the input
    float  bloom       = 0.4f;      // BLOOM: 0 static stages (the old) .. 1 strong grid conduction
    float  cfComp      = 0.3f;      // CF COMP: the cathode follower's compression of the positive peaks
    float  inputTrim   = 0.0f;      // INPUT dB: the guitar's level into the amp (-12..+12)
    float  pick        = 0.0f;      // PICK: the attack restored after the distortion (-1 softer .. +1 harder)
    float  clarity     = 0.0f;      // CLARITY: low-mids out before the distortion, back after it (clearer chords at high gain)
    std::array<float, 5> m_gridV{}, m_gridKd{}, m_millerZ{}; float m_gridKc = 0.0f, m_millerA = 1.0f;
    std::array<float, 5> m_millerAs{ 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };   // each stage's plate low-pass (the last one can differ: LAST MILLER)
    // a stage's input: the grid's coupling cap, charged by grid current when the grid is driven positive (not the first stage: the guitar drives it directly)
    inline float gridIn(int s, float u) { if (s == 0 || m_gridKc <= 0.0f) return u; float& g = m_gridV[(size_t)s]; const float v = u - g; if (v > 0.8f) g += m_gridKc * (v - 0.8f); g -= m_gridKd[(size_t)s] * g; return v; }
    inline float miller(int s, float x) { float& z = m_millerZ[(size_t)s]; z += m_millerAs[(size_t)s] * (x - z); return z; }
    inline float cathodeFollower(float y) const { if (cfComp <= 0.0f) return y; const float t = 1.2f - 0.8f * cfComp; return y > t ? t + (y - t) / (1.0f + (y - t) * cfComp * 3.0f) : y; }
    // ── THE VOICED PREAMP (STAGE VOICE = 1; the fitted presets use it) ───────────────────────────────────────────────────────────────
    // The classic cascade gives every stage the same gain, scales all of them with GAIN and normalises each stage's output. A real preamp
    // has FIXED stage gains and ONE gain pot somewhere in the chain (after V1A on most amps: the first stage hears the guitar at full level
    // whatever GAIN says), stages that INVERT (the curve's hard side alternates from stage to stage), often a COLD last stage, and parts
    // between the stages that decide what each one clips: the cathode bypass cap (lows get less gain: a low shelf), the treble bleed /
    // divider cap into the next grid (highs get more: a high shelf), and the plate's own low-pass. Off (0, the default) every older
    // preset is bit-identical. Costs two first-order sections per stage, and only when their shelves are not flat.
    float  stageVoice  = 0.0f;
    float  gainPos     = 1.0f;      // GAIN POT after stage k (0: in front of the first stage)
    float  inGain      = 2.0f;      // the guitar into the first grid (x)
    float  stageGain   = 8.0f;      // one stage into the next grid (x): its own gain times its divider
    float  stageInvert = 1.0f;      // 1: every stage inverts, as a triode does
    float  lastBias    = 0.0f;      // the last stage's bias offset (negative: a cold clipper sitting near cutoff)
    float  millerHz    = 14000.0f;  // each stage's plate / Miller low-pass (Hz)
    // LAST MILLER (Hz; 0 = miller_hz, as before): the last stage's plate drives the cathode follower, whose input capacitance is tiny
    // (a follower has no Miller multiplication), so a real preamp's last stage hands its clipped edges on far brighter than the stages
    // before it pass theirs to the next grid. With one corner for every stage the fits had no sharp edges left and clipped the power
    // amp instead to get them (master pinned at 10, PRESENCE dead in the saturated loop).
    float  lastMillerHz = 0.0f;
    // THE GAIN POT'S OWN TONE (2026-12-01): a real pot is not a plain attenuator. BRIGHT: a cap across its upper part lets the treble
    // past what the pot cuts (the lower the setting, the brighter: corner pot_bright_hz / (1 - setting)); its wiper's own resistance
    // (largest at noon: R a (1 - a)) into the next grid's Miller capacitance is a low-pass (pot_lp_hz at noon, open at the ends). 0 = off.
    float  potBrightHz = 0.0f, potLpHz = 0.0f;
    float  m_ptPot = -1.0f, m_ptAb = 0.0f, m_ptAl = 1.0f, m_ptZb = 0.0f, m_ptZl = 0.0f;
    void   potTone(float* y, int n, float pot, bool bright);
    float  gainSplit = 0.0f;   // GAIN SPLIT: the share (in dB) of the GAIN pot's cut taken before the first stage (0 = all at GAIN POS, as before)
    float  m_gsPot = -1.0f, m_gsSplit = -1.0f, m_gsPre = 1.0f, m_gsPost = 1.0f;   // GAIN SPLIT's two factors, worked out only when the pot moves
    float  cleanHead = 1.5f;   // CLEAN HEADROOM: the PREAMP-off clean stage's soft limit (1.5 = as before; a clean amp: 6-20)
    // STACK POS: how many of the voiced preamp's LAST stages come AFTER the tone stack (0 = all before it: the old order; at least one stays
    // in front). Measured (2026-11-30): with our power amp clean, the clipped output's odd harmonics came out 6-9 dB under the real amps'
    // (the stack's mid scoop sits on H3-H7 of a low note after the last clipper), so every fit clipped the POWER AMP after the stack to
    // square the wave again, and that clipping sits inside the NFB loop, where it killed PRESENCE. A clipper after the stack does the same
    // squaring outside the loop. POST GAIN: the stack's output into the next grid (0 = STAGE GAIN). The same stages and the same stack
    // either way: no extra cost.
    float  stackPos = 0.0f, postGain = 0.0f;
    int    stackAfter() const { return stageVoice > 0.5f ? std::clamp((int)stackPos, 0, std::clamp((int)preampStages, 1, 5) - 1) : 0; }
    float  cathHz = 250.0f, cathDb = 0.0f;    // cathode bypass: first-order low shelf at each stage's grid (centre Hz; dB, <= 0, below it)
    float  bleedHz = 1500.0f, bleedDb = 0.0f; // treble bleed / divider cap into each grid: first-order high shelf (centre Hz; dB above it)
    struct Sec1 { float b0 = 1.0f, b1 = 0.0f, a1 = 0.0f; };   // a first-order section (transposed direct form II)
    Sec1 m_vCath, m_vBleed; std::array<float, 5> m_vZc{}, m_vZb{}, m_vTb{}; bool m_vCathOn = false, m_vBleedOn = false;
    inline float vShelf(int s, float x) {
        if (m_vCathOn)  { float& z = m_vZc[(size_t)s]; const float y = m_vCath.b0 * x + z;  z = m_vCath.b1 * x - m_vCath.a1 * y;  x = y; }
        if (m_vBleedOn) { float& z = m_vZb[(size_t)s]; const float y = m_vBleed.b0 * x + z; z = m_vBleed.b1 * x - m_vBleed.a1 * y; x = y; }
        return x; }
    void voicedStages(float* y, int n, float pot, int s0 = 0, int s1 = 5);   // y: the guitar in (no GAIN applied), the last stage's output back;
                                                                            // stages [s0, s1) only (the part before or after the tone stack)
    float stageBias(int s) const { return preampBias + (s == (int)preampStages - 1 ? lastBias : 0.0f); }
    Biquad m_clarPre, m_clarPost; float m_trimG = 1.0f, m_trimNow = -1.0f; float m_pickF = 0.0f, m_pickS = 0.0f, m_pickAF = 0.0f, m_pickAS = 0.0f;
    float  cabRes() const;          // the cabinet's speaker resonance (Hz), for the load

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
    float  voiceV2 = 1.0f;          // (2026-12-14) VOICE V2: a fresh amp's stronger controls (SAG, NFB, knob laws); saved presets 0 (as made)
    float  roomRef = 0.75f;         // (2026-12-11) ROOM heard from 0.75 m (a fresh amp); presets that name ROOM without it: 0, as made
    float  roomAmount = 0.0f;       // 0..1 how reflective the room is (the four reflections come from the distances)
    float  width = 0.25f;           // stereo spread at the cab
    cabmic::CabMic m_cab; float m_cabMix = 1.0f;   // the cabinet's share while AMP ON fades it
    // (rate unit) the cabinet model at its own rate: 1x (m_cab), 2x or 4x the host's (m_cabHi[0/1] behind m_cabConv). m_cabUserHz: the
    // player's choice (0 = the host's), m_cabUpWant: the multiple it asks for (set off the audio thread), m_cabUp: the one running
    cabmic::CabMic m_cabHi[2]; std::unique_ptr<ratec::RateConv> m_cabConv[2]; std::vector<float> m_cabWork;
    int m_cabUserHz = 0; std::atomic<int> m_cabUpWant{ 1 }; int m_cabUp = 1;
    void cabModel(float* buf, size_t n);
    int cabUpFor(int hz) const;
    void buildCab();                // knobs -> the cabinet model
    // what the research added to the cabinet: polarity, arrival time, pans, the speaker's heat compression, LOW/HIGH SHIFT, the room's tail
    float  mic1Flip = 0.0f, mic2Flip = 0.0f, micAlign = 0.0f, mic2DelayMs = 0.0f, pan1 = -1.0f, pan2 = 1.0f;
    float  spkComp = 0.3f, lowShift = 0.0f, highShift = 0.0f, airAmt = 0.0f, roomSize = 0.5f;
    float  spkDrive = 0.0f, thump = 0.0f, boxRes = 0.0f, panel = 0.0f;   // SPKR DRIVE, THUMP, BOX (cabmic::CabMic::Params): off at 0
    // LOAD Fc: the speaker-in-box resonance the power amp sees, as a factor on cabRes()'s estimate (free-air Fs x 1.1 for a closed
    // box, which sits low for a closed 4x12: their impedance peaks nearer 100-125 Hz). 1 = the estimate, so every older preset is unchanged
    float  loadFc = 1.0f;
    float  loadQ = 0.0f;   // LOAD Q (2026-12-16): -1..+1, Q = 1.3 x 4^v; 0 = the fixed 1.3
    static void loadFittedVoicings();                      // speakers/spk1..6.txt next to the amp: fitted speaker voicings (the estimates when absent)
    // IMPULSE RESPONSES: the player's own cabinet recordings (two, blended), instead of or with the modelled cabinet.
    // CAB MODE 0 the model, 1 the IRs, 2 both (IR MIX between them). The convolvers are CabinetEffect's (zero latency, FFTW).
    int    cabMode = 0; float irBlend = 0.0f, irMix = 0.5f;
    std::string irPathA, irPathB;
    std::atomic<bool> m_irHasA{ false }, m_irHasB{ false };
    std::atomic<int> m_irShift{ 0 };                        // samples to delay B (> 0) or A (< 0) so the two IRs start together before they are blended
    std::vector<float> m_irDly; int m_irDlyW = 0;           // that delay's line (stereo, 2048 frames)   // the audio thread reads these, never the path strings
    std::unique_ptr<CabinetEffect> m_irA, m_irB; std::vector<float> m_irBufA, m_irBufB, m_irBufM;
public:
    bool loadCabIR(int which, const std::string& path);   // UI side: 0 = A, 1 = B ("" unloads)
    void pickCabIR(int which);                             // UI side: a file picker, on its own thread
    std::string cabIRPath(int which) const { return which ? irPathB : irPathA; }
private:

    bool   m_presOn = false, m_resOn = false;   // presence / resonance away from 0 dB

    // ── Output ────────────────────────────────────────────────────────────────
    float outputVolume = 0.7f;

    double lastTapTime = 0.0;        // member (was a shared static)
    uint32_t m_eqOn = 0x1Fu;                     // tone-stack bands that are not 0 dB

    // ── Bright cap / cut / tube / OD-pedal ────────────────────────────────────
    // (The 5-band graphic EQ moved out to its own effect, EqEffect "eq", so it
    // can sit before and/or after the amp.)
    float brightBypass = 1.0f;    // 1=bright cap on
    float cut = 5.0f;             // 0..10 high-cut (Vox-style)
    Biquad cutFilt;
    int   tubeType = 0;           // 0:6L6 1:EL34 2:KT88 3:6V6 4:EL84
    int   powerMode = 0;          // POWER MODE: 0 class AB fixed bias, 1 class AB cathode bias, 2 class A cathode bias
    float tubeTypeF = 0.0f, powerModeF = 0.0f, rectifierF = 0.0f;   // the same switches, continuous (whole numbers: the switch exactly)
    float pwrSe = 0.0f;           // SINGLE END (2026-12-16): 0 push-pull .. 1 one tube alone
    float smallTri = 0.0f;        // SMALL TRIODE (2026-12-16): 0..1 power tubes -> a 12AU7/12BH7 pair
    float triode = 0.0f;          // TRIODE: power tubes pentode (0) -> triode-wired (1): less gain, softer knee, less power, low output impedance
    float stageHp = 0.0f;         // STAGE LOW CUT Hz: the later preamp stages' coupling-cap floor (0 = the model's own 25 / 35 Hz) (2026-12-16)
    float trebTaper = 0.0f;       // TREB TAPER: the tone stack's treble pot, linear (0) .. audio taper (1) (2026-12-16)
    float bassTaper = 0.0f;       // BASS TAPER: the tone stack's bass pot, linear (0) .. audio taper (1)
    float damping = 1.0f, pwrHard = 1.0f;   // DAMPING: the power stage's damping factor x (1 = the tube's own); PWR HARD: x its knee sharpness
    float variac = 1.0f;          // VARIAC: the mains voltage x nominal (0.5 .. 1.3): every rail of the power supply follows it
    // BRIGHT (0..1): the bright cap's share; 1 = the cap (bit-identical to the old switch), 0 = none, between: the two mixed (smooth)
    inline float brightMix(float q) { if (brightBypass >= 1.0f) return brightCap.process(q); const float b = brightCap.process(q); return q + brightBypass * (b - q); }

    // ── Tap tempo ────────────────────────────────────────────────────────────────
    std::vector<float> tapTimes;
    bool tapTempoEnabled = false;

    int   fxOrder      = 0;        // 0: pre-cab (pedalboard) 1: post-cab (studio)

    // ── Smoothed continuous gains (zipper-free) ───────────────────────────────
    Smooth sDrive, sMaster, sOutVol, sSag;
    float  limEnv = 0.0f;   // output soft-limiter envelope (0-latency, fast atk/slow rel)

    // ── Input/output metering for the panel (VU + clip) ───────────────────────
    // Written on the audio thread, read on the UI thread — a benign race on a
    // slow-moving float is fine for a meter (same tolerance as the existing
    // wah/gate envelopes), so plain floats, no atomics needed for a display-only value.
    float meterInPeak = 0.f, meterOutPeak = 0.f;

    // ── Methods ───────────────────────────────────────────────────────────────
    void  applyModel();
    void  rebuildFilters();
    void  buildFlags();   // which tone-stack bands are not flat
    void  coreBlock(float* v, int n);   // the oversampled core, one base sample's worth at a time
    float gateBase(float x);        // the input gate, base rate
    float preamp(float x);          // bright → N stages → gate (core rate)
    float powerAndStack(float x);   // tone stack → GEQ/cut/OD → power → NFB (core rate)
    float toneStack(float x);       // the tone stack alone
    int   m_paStep = 1, m_paCnt = 0; float m_paAcc = 0.0f, m_paHold = 0.0f;   // the physical power amp runs every m_paStep core samples
    inline float ampCore(float x) { if (variac != 1.0f) return powerAndStack(preamp(x / variac) * variac); return powerAndStack(preamp(x)); }   // VARIAC: as in coreBlock
    void  applyCabinet(float* buf, size_t n);
    void  runSlot(int slot, float* buf, size_t n);
    void  runAmp(float* buf, size_t n);
    std::array<int, kSlots> m_chain = defaultChain();     // audio thread
    std::array<int, kSlots> m_chainUi = defaultChain();   // UI side, under m_uiMutex
    // ── The pedals: every slot but the amp is a pedal from lepp_pedals.dll (LeppPedal.h). The amp keeps each pedal's knob
    // values (val: what the screen, presets and settings read and write, as before) and hands a changed one to the pedal
    // at the top of its next block (sent: what the pedal has).
    struct PedalSlot {
        const LeppPedalInfo* info = nullptr; const LeppPedalFuncs* fn = nullptr; LeppPedal* inst = nullptr;
        std::unique_ptr<float[]> val, sent; int n = 0;
        int find(const char* key) const;   // a control's index by its key, -1 if it has none
        // Its rate (the rate unit decides; the amp converts): it runs at sr * up / down. Audio thread's copy, and the next one
        // prepared on the UI side (a new instance created at the new rate, and its converters), taken over between blocks.
        int up = 1, down = 1; ratec::RateConv* conv = nullptr; bool resend = false, ledLast = false;
        int needKind = 0; float needVal = 0.0f; int tUp = 1, tDown = 1;   // what it asked for; what was last arranged (UI side)
        std::atomic<LeppPedal*> nextInst{ nullptr }; std::atomic<ratec::RateConv*> nextConv{ nullptr }; std::atomic<int> nextUp{ 1 }, nextDown{ 1 };
        std::atomic<LeppPedal*> oldInst{ nullptr }; std::atomic<ratec::RateConv*> oldConv{ nullptr };   // handed back by the audio thread, freed on the UI side
        std::atomic<bool> killReq{ false }; double offSince = 0.0;
        int swapPos = 0;
        float runMix = 0.0f;   // leading a run at its own rate: how much of the output comes through its converters (0..1, ramped at the host rate)   // a playing pedal changing rate: samples the new instance has run beside the old one (warm-up, then a crossfade)   // a pedal off (or off the board) for 2 s is freed; made again when it is wanted
    };
    std::array<PedalSlot, kSlots> m_ped;
    void loadPedals();                       // once, in the constructor: the pedal DLLs next to this module
    void pushControls(PedalSlot& p);         // audio thread: changed knobs to the pedal
    float pedalVal(int s, const char* key, float dflt) const;
    float* pedalPtr(int s, const char* key);
    static bool isCoreSlot(int s);           // the eight that lived inside the amp: a missing key resets them, as before
    void resolveRate(int s, int& up, int& down) const;   // the player's choice, else the pedal's need -> a whole ratio of the host rate
    void retune(int s, bool now);            // UI side (or init with now = true): a pedal whose rate should change gets a new instance at it
    void retuneAll(bool now);
    void collectRetired();                   // UI side: free what the audio thread handed back
    bool wanted(int s) const;                // on the pedalboard and switched on: it should exist
    void maintain();                         // UI side: make the pedals that are wanted, free the ones off for a while, follow the rates
    std::atomic<int> m_quality{ 0 };         // 0 HQ: every pedal at the rate it needs; 1 ECO: half of it (and the amp at half its oversampling)
    int m_osHQDefault = 8; void ampOsFromUser();   // (rate unit) the amp row: the player's rate -> the amp core's oversampling
    int m_osHQ = 8; bool m_osMin = true; float m_dipG = 1.0f; int m_dipDir = 0;   // the amp's dip while its oversampling changes     // the amp core's oversampling in HQ; minimum phase
    std::vector<float> m_work, m_low, m_work2, m_low2, m_swapBuf, m_runDry;
    std::vector<float> m_keyHost, m_keyHi; const float* m_keyBase = nullptr; size_t m_keyOff = 0;   // the side-chain: the clean guitar (the amp's input) for the pedals after it   // the second set: a pedal's new instance warming up beside the old one        // the high- (or low-) rate buffer a run of pedals works in
    std::atomic<double> m_convBusy{ 0.0 }; double m_convBusy0 = 0.0; float m_convCpu = 0.0f; std::atomic<int> m_convNow{ 0 };
    bool m_live = false;                     // the audio thread has started: rate changes go through the handover
    // Footswitches never click: a pedal switched on or off crossfades over 12 ms.
    std::array<float, kSlots> m_fade{};      // 0 off .. 1 on, per slot
    float ampOn = 1.0f;        // AMP ON: 0 = the whole effect passes the input through
    float ampStageOn = 1.0f;   // AMP STAGE: 0 = preamp, tone stack and power skipped; pedals and cabinet still run
    float m_ampFade = 1.0f;
    std::vector<float> m_dryAll;
    void processOn(float* buffer, size_t frameCount);
    std::vector<float> m_dry;                // the dry copy during a crossfade
    bool slotOn(int s) const;
    void setForce(int s, bool on);
    void resetSlot(int s);
    void runSlotSmooth(int s, float* buf, size_t n, double rate);
    std::atomic<bool> m_chainDirty{false};
    // CPU of this module: the audio thread adds up the time spent and the audio time made; the UI tick turns the difference into a load. One writer each, no locks.
    std::array<std::atomic<double>, kSlots> m_slotBusy{}; std::atomic<double> m_cabBusy{0.0};   // seconds spent in each part (audio thread writes, UI reads)
    std::array<double, kSlots> m_slotBusy0{}; double m_cabBusy0 = 0.0; std::array<float, kSlots> m_slotCpu{}; float m_cabCpu = 0.0f;
    std::atomic<double> m_cpuBusy{0.0}, m_cpuWall{0.0}; std::atomic<float> m_cpuPeak{0.0f}; double m_cpuBusy0 = 0.0, m_cpuWall0 = 0.0; int m_cpuTick = 0;

    // ── Screen (separate raylib process, see FxUiShared.h) ──────────────────────
    long long m_silentFrames = 0;
    FxUiHost m_ui;
    std::vector<UIParam> m_uiTable;   // uiParams() snapshot, same order as the screen's table
    const TriodeCurve* m_tc = nullptr; float triBp = 250.0f, triRp = 100.0f, triRk = 1.5f; float preTube = 0.0f;   // (PRE TUBE, 2026-12-15)   // the preamp triode's operating point (preset keys tri_bplus V, tri_rp k, tri_rk k)
};
