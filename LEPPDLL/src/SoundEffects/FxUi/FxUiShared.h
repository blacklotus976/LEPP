// FxUiShared.h
// The wire format between a sound effect inside lepp.dll and its screen, which
// runs as a SEPARATE process (lepp_fxui.exe, raylib). Why a process and not a
// window inside the DLL: raylib owns exactly one window and one global GL
// context per process, and LEPP Control already runs GLFW on its main thread.
// One process per screen means any number of amps/EQs can be open at once, and
// a crashing screen can never take the audio stream with it.
//
// Transport: one named, page-file-backed shared-memory block per open screen.
// No locks. Every field is a naturally aligned 32-bit value (atomic on x86-64):
//   host -> UI : the parameter table (written once before the UI starts), the
//                live values, meters and the EQ response curve (every tick);
//   UI -> host : uiValue[i] then ++uiSeq[i]   (the host applies new seqs),
//                ++tapCount, ++uiAlive (heartbeat).
// The host sets closeRequest when the effect closes the screen; the UI sets
// uiClosed when the user closes the window.
#pragma once
#include <cmath>
#include <cstdint>

namespace fxui {

constexpr uint32_t kMagic   = 0x5546584Cu;   // "LXFU"
constexpr int kPage = 64;   // (22) preset names sent at a time (the UI asks for the window it shows)
constexpr uint32_t kVersion = 23;   // 23: the LOOPER's state and the RPM pedal's foot switch (loopState, loopLen, loopPos, rpmFoot); 22: the DELETED tab (in the SUPER slots), PAGED preset lists (a window of kPage names, any number of presets); 21: the RPM pedal's revs (rpmNow, rpmShow); 20: 20: SUPER locked ranges, cabinet SUPER presets, the cabinet's own rate, .ini presets; 19: SUPER presets (an amp becomes one real amp); 18: the DRUMS pedal's playhead and hits; 17: TONE PRESETS (presets by part); 16: the cabinet's IR slots; 15: ECO / HQ, pedals made on demand
constexpr int kMaxParams  = 640;   // the amp (~110 with its advanced pages) and every pedal's controls
constexpr int kMaxChain   = 64;     // pedal slots + the amp
constexpr int kMaxOptions = 12;
constexpr int kCurvePoints = 256;            // EQ response, log-spaced 20 Hz .. 20 kHz

constexpr int kMaxStrings = 16;
constexpr int kMaxFrets = 26;
constexpr int kMaxPads = 16;
constexpr int kCmdSlots = 128;
constexpr int kScopePoints = 512;
constexpr int kCpuPoints = 120;             // the amp's own CPU history: one point every ~130 ms, 16 s in all

enum class Kind : uint8_t { Knob = 0, Toggle = 1, Selector = 2, Button = 3 };

// UI -> host: something other than a knob (a key clicked, a string plucked...).
// What a, b and f mean belongs to the screen; see the *Cmd enums.
struct Cmd { int32_t kind, a, b; float f; };
enum GuitarCmd { GtrPluck = 1, GtrRelease, GtrRetune };
// The 3D headless Floyd screen. a = string unless said otherwise; mm = from the nut.
enum GuitarPlayCmd { GtrPluckAt = 100,  // b = velocity x1000, f = pick spot, mm from the bridge
                     GtrPinchAt,        // same, with a pinch harmonic
                     GtrPress,          // b = finger, f = mm (again = slide)
                     GtrLift,           // b = finger, f = pull-off snap 0..1
                     GtrLiftAll,
                     GtrTap,            // b = finger, f = mm
                     GtrBend,           // f = mm sideways
                     GtrMute,           // f = 0..1; a = -1 all strings
                     GtrBar,            // b = held, f = -1 pull .. +1 push
                     GtrTrigger,        // f = -1 push .. +1 pull
                     GtrPianoKey };     // a = key, b = down, f = velocity
enum FretCmd { FretPress = 10, FretAddString, FretRemoveString, FretAddFret, FretRemoveFret, FretBindString, FretBindFret,
               FretSetPhysical, FretCumulative, FretPinch, FretAssignKey, FretResetLayout, FretCancelBind, FretTune, FretTuningPreset, FretFill,
               FretLiveMode };   // live mode: a = 1 on, 0 off (the layout you build yourself)
enum KeyCmd { KeyNote = 30, KeyBind, MidiPort, MidiRefresh, MidiNote };
enum SoundCardCmd { ScDevice = 60, ScRefresh, ScResetStats, ScPause, ScA4 };
enum SfCmd { SfPreset = 50, SfVolume, SfMute, SfPan, SfDrums, SfPlayChannel, SfPick };   // SfPick: a channel, b = bank * 128 + program
enum AmpCmd { AmpMove = 80, AmpPresetStore, AmpPresetLoad, AmpPresetDelete, AmpPresetImport, AmpPresetExport, AmpFreeze, AmpSrSet, AmpSrReset, AmpSrTest, AmpBoard, AmpColor, AmpQuality, AmpIrPick, AmpIrClear, AmpPartStore, AmpPartLoad, AmpPartDelete, AmpSuperLoad, AmpSuperKnob, AmpSrCab, AmpListPage };   // (22) ListPage: a = part (4 = whole rigs), b = the first name of the window the UI wants   // (20) SuperLoad: b = 0 amp, 1 cabinet; a = -1 unlocks that part. PartStore for pedals (a = 2): b = chain position + 1 of the ONE pedal to store (0: every pedal on). SrCab: b = Hz (0 = the host's)   // SuperLoad: a = index (-1 = CUSTOM: unlocked); SuperKnob: a = knob, f = 0..10   // Part*: a = part (0 amp, 1 cabinet, 2 pedals, 3 rates, 4 all), b = index; store: the name in ampPresetName   // AmpIrPick / AmpIrClear: a = 0 slot A, 1 slot B   // AmpQuality: b = 0 HQ, 1 ECO   // SrSet: a = chain position, b = Hz (0 = the pedal's default)   // import/export: a file dialog; freeze: b = 1 on, 0 off   // move: a from, b to. store: the name in presetName. load/delete: a = index
enum DeckCmd { DeckLoad = 70, DeckPlay, DeckStop, DeckLoop, DeckSeek, DeckLoopA, DeckLoopB };   // Seek/LoopA/LoopB: f = seconds
enum DrumCmd { DrumHit = 40, DrumBind, DrumAdd, DrumRemove, DrumGeometry };

struct LiveFret { float pos, semitone; int32_t held, vk; char key[10]; char note[6]; };
struct LiveString {
    float hz, openHz, level;
    int32_t engaged, active, fretCount, keyVk;
    float length, diameter, density, tension;
    char openNote[8], key[10];
    LiveFret frets[kMaxFrets];
};
// The headless Floyd, host -> UI every tick.
struct GtrString {
    float hz, openHz, tension, breakPct, level, stopMm, buzz, bendMm, trigger, saddleMm, mute, range, strength;
    int32_t contact, fret, fretted, active, fingerCount;
    float fingers[4];
};
struct GtrLive {
    float barDeg, barInput, springMm, springN, pullN;
    int32_t pickup, sustainOn, pianoKeys, pianoOct, count;
    GtrString s[12];
};
// The fretboard input's live keyboard (GuitarLiveKeys.h), host -> UI.
struct FretLive {
    int32_t live, position, focus, chord, chordRoot, pickup, pianoOct, bar;
    int32_t letRing, slide, push, accent, pinch, sustain, palm, wobble, vib;
    float   pickMm, bend;
    int32_t stringFret[6], stringOn[6], trig[6];
    char    last[80];
};
struct LivePad { char name[12], key[10], material[12]; float radius, height, materialF, shape, decay, hit, fund; };

struct Param {
    char    name[24];                 // stable key (the init() param name)
    char    label[20];                // what the faceplate prints
    char    group[20];                // faceplate section
    float   lo, hi;
    float   value;                    // host-owned live value
    float   def;                      // the value a fresh amp starts at (the guide shows it)
    uint8_t kind;                     // Kind
    uint8_t optionCount;
    uint8_t taper;                    // 0 linear, 1 logarithmic (a frequency, a time, a distance, watts: equal ratios per turn)
    uint8_t pad[1];
    char    options[kMaxOptions][12]; // selector labels
};

struct Shared {
    uint32_t magic;
    uint32_t version;
    char     screen[16];              // "amp" | "eq" -- which faceplate to draw
    char     title[64];
    int32_t  paramCount;
    Param    params[kMaxParams];

    volatile int32_t uiSeq[kMaxParams];
    float            uiValue[kMaxParams];

    float    meterIn, meterOut;       // linear peak, 0..~1
    float    sampleRate;
    float    curveDb[kCurvePoints];   // EQ magnitude response (dB), host-computed
    volatile int32_t curveSeq;

    volatile int32_t tapCount;        // UI -> host: tap-tempo presses
    volatile int32_t uiAlive;         // UI heartbeat
    volatile int32_t closeRequest;    // host -> UI: please exit
    volatile int32_t uiClosed;        // UI -> host: the user closed the window
    volatile int32_t switchRequest;   // UI -> host: ++ = go to the classic screen

    Cmd cmds[kCmdSlots];              // UI -> host ring
    volatile int32_t cmdWrite;

    // Live state, host -> UI, every tick. Each screen uses what it needs.
    int32_t keyLevel[128];            // piano keys held: velocity 0..127
    int32_t capDown[256];             // computer keys held, by VK
    int32_t capNote[256];             // what each key plays (-1 sustain, -2 sostenuto, -3 soft, -999 none)
    int32_t pedals[3];
    int32_t stringCount;
    LiveString strings[kMaxStrings];
    int32_t bindString, bindFretString, bindFret, cumulative, pinch;
    int32_t padCount, bindPad;
    LivePad pads[kMaxPads];
    float   scope[kScopePoints];
    int32_t textCount, textSelected;  // MIDI ports
    char    text[12][64];
    int32_t chPreset[16], chMute[16], chDrums[16], playChannel, presetExists[128], kitExists[128];
    float   chVol[16], chPan[16];
    char    presetName[128][26], kitName[128][26];
    int32_t deviceIndex[12];          // sound card: the device each text[] line stands for
    char    status[4][200];           // sound card: status lines
    int32_t statusBad[4];
    float   tuneHz, tuneCents;
    int32_t tuneHave, tunePaused, tuneA4;
    char    tuneNote[8];
    int32_t logCount;
    char    log[10][48];
    // The MIDI deck strip along the bottom of an engine's screen.
    int32_t deckPresent, deckPlaying, deckLoop, deckNotes;
    float   deckPos, deckLen;
    char    deckFile[96];
    float   deckLoopA, deckLoopB;       // the looper's section (seconds)
    char    deckDrop[260];
    // SoundFont: every preset the loaded .sf2 really has (sorted by bank, then program)
    int32_t sfCount, chBank[16];        // chBank: -1 = the default bank (0, or 128 for drums)
    int16_t sfBank[512], sfProg[512];
    char    sfName[512][24];
    char    tapePath[260];
    int32_t frozen;
    int32_t tuneHeld;                   // the tuner shows its last good reading while the note dies                     // amp / EQ: the knobs are locked (FREEZE), and stay locked after a restart              // the cassette's label: the folder / file in the deck (full path)              // UI -> host: a .mid dropped on the window (picked up by the host's tick)
    // The amp's signal chain, in order: one key per slot ("comp", "amp", "delay"...).
    int32_t chainCount;
    char    chainKey[kMaxChain][8];
    // Presets: UI -> host the name to store; host -> UI what is stored, and what happened.
    char    ampPresetName[48];
    int32_t ampPresetCount;
    char    presetList[64][64];   // (22) a WINDOW of kPage names from presetOffset; ampPresetCount = ALL of them
    char    presetStatus[96];
    char    presetDir[160];
    GtrLive gtr;                      // the headless Floyd screen
    FretLive fretLive;                // the fretboard input in live mode
    // The CPU this one module takes (the amp and all its pedals: nothing else), as a share of one core's time for the audio it made.
    float cpuAvg[kCpuPoints], cpuPeak[kCpuPoints];   // per point: the average load and the worst block; the newest point is last
    float cpuNow;
    // The rate unit (top right of the amp screen): the module's rate and last block, and per CHAIN POSITION the pedal's
    // switch, the rate it runs at inside by its own oversampling, and the player's choice (0 = its default).
    int32_t srHost, srBlock;
    int32_t srOn[kMaxChain], srOwn[kMaxChain], srUser[kMaxChain];
    int32_t srTestState, srTestLag, srTestRuns; float srTestMs;   // the latency TEST: state (0 idle, 2 measuring), the delay found (-1: no signal)
    int32_t boardOn[kMaxChain]; uint32_t pedalColor[kMaxChain];   // per chain position: on the pedalboard; the player's colour (0 = default)
    float cpuSlot[kMaxChain];          // per chain position: its share of one core (the same window as cpuAvg)
    float cpuCab, cpuOther;            // the cabinet; everything else (the output stage, the timing itself)
    float cpuConv;                     // the rate converters
    int32_t srNeedKind[kMaxChain]; float srNeedHz[kMaxChain];   // per chain position: what the pedal says it needs (LeppRateNeed, Hz or N)
    int32_t srConvNow;                 // converters running in the last block (two per run of pedals at a rate other than the host's)
    int32_t quality, pedalsMade, pedalsTotal;   // 0 HQ / 1 ECO; how many pedals exist right now (made when on the board and switched on)
    char irName[2][64];                // the cabinet's IR slots A and B: the file names ("" = empty)
    // TONE PRESETS: the presets of each part (0 amp, 1 cabinet, 2 pedals, 3 rates; the whole rig is presetList), host -> UI
    int32_t partCount[6];              // [4] unused (the whole rig is presetList); [5] the DRUMS pedal's kits
    char    partList[6][64][64];   // (22) each a WINDOW of kPage names from partOffset[part]; partCount = ALL of them
    int32_t partOffset[6], presetOffset;
    int32_t presetSeq;                 // ++ each time the host answers a preset command
    // DRUMS: the step playing (-1 = stopped), each drum slot's hit (1 at the hit, falling away) and the metronome's
    int32_t drumStep;
    float   drumHit[8], drumClickHit;
    // SUPER presets (TONE PRESETS' SUPER tab): the list, which is on (-1 = none: the amp is CUSTOM), and the real amp's own knobs
    int32_t superCount, superActive, superKnobCount;
    char    superList[16][64];
    int32_t superFitted[16];
    char    superKnobName[8][12];
    float   superKnobVal[8];
    // (20) a SUPER's locks, per param: 0 free, 1 held inside [lockLo, lockHi], 2 locked (a real amp knob drives it)
    uint8_t lockKind[kMaxParams];
    float   lockLo[kMaxParams], lockHi[kMaxParams];
    // (20) cabinet SUPER presets (amp_presets/super/cab): the list and which is on (-1 none)
    int32_t cabSuperCount, cabSuperActive;
    char    cabSuperList[16][40];
    // (20) the cabinet in the rate unit: its own rate (0 = the host's) and the rate it runs at now
    int32_t srCabUser, srCabNow;
    // (21) the RPM pedal: the multiplier it sends now, the revs shown on its tachometer (800 idle .. 7000)
    float rpmNow, rpmShow;
    // (23) the LOOPER: what it does (0 stop, 1 rec, 2 play, 3 dub), its loop's length and where it is (s); RPM: a foot switch was found (1/0)
    float loopState, loopLen, loopPos, rpmFoot;
};

inline float curveHz(int i) {         // the frequency of curveDb[i]
    // 20 Hz * 1000^(i/(N-1))  ->  20 Hz .. 20 kHz
    const double t = (double)i / (double)(kCurvePoints - 1);
    return (float)(20.0 * std::pow(1000.0, t));
}

} // namespace fxui
