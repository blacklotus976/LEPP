// GuitarFretboardInputHandler.h
// Low-level keyboard hook that turns a QWERTY layout into a fretboard.
//
// LAYOUT: a few "string" keys at the edge of their rows; the rest of each row,
// to the right, are that string's frets in ascending order. Holding a string
// key = the pluck/engage gesture; holding fret keys sets the stopped length.
//
// DISPATCH: this handler does NOT use the legacy int-midi callback. It owns the
// guitar music theory (tuning + fret offsets + "highest fret wins") and emits
// typed `guitar::PlayEvent`s through the generic event channel
// (setEventCallback). The wiring forwards them to the engine's std::any
// noteOn/noteOff overloads — no GameEngine special-casing anywhere.
//
//   string key down → PlayEvent{Pluck,  string, value=Hz, isDown=true}
//   string key up   → PlayEvent{Pluck,  string,           isDown=false}
//   fret change while string engaged → PlayEvent{Retune, string, value=Hz, isDown=true}
//
// PINCH HARMONICS: hold the pinch key (param "pinch_key", default Space) while
// striking a string key -> the pluck carries pinch=true. Which harmonic
// squeals follows the real physics (pick spot vs. fretted length, see
// GuitarStringEngine::pluck); "pinch_harmonic" >= 2 forces one, "pick_spot"
// (fraction of the scale from the bridge) moves the picking hand.
#pragma once
#include "IInputHandler.h"
#include "GuitarProtocol.h"
#include "FxPanel.h"
#include "GuitarLivePlay.h"
#include <Windows.h>
#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <string>
#include <set>
#include <memory>
#include <mutex>
#include <tuple>

class GuitarFretPanel;   // DJMode-style fretboard window (defined in the .cpp)

class GuitarFretboardInputHandler : public IInputHandler {
public:
    GuitarFretboardInputHandler();
    ~GuitarFretboardInputHandler() override;
    bool init(const std::map<std::string, std::string>& params) override;
    void start() override;
    void stop() override;
    void setNoteOnCallback(std::function<void(int, bool, int)> cb) override;   // stored, unused (see header)
    void setEventCallback(std::function<void(const std::string&, bool,
                          std::optional<double>, const std::any&)> cb) override;
    void setBlocked(bool blocked) override;
    void shutdown() override;
    std::any passInfo() const override;

    void handleKeyEvent(int vk, bool isDown);   // called by the hook proc
    std::atomic<bool> blocked{false};

    // ── Thread-safe display snapshot for the fretboard panel ──────────────────
    struct PanelFret { std::string key; double semitone; bool held; double pos; std::string note; int vk = -1; };
    struct PanelString {
        int idx = 0;
        std::string openNote, engageKey;
        int engageVk = -1;
        bool engaged;
        double activeFreq;
        double activeSemitone; // added: semitone offset of current pitch from open
        // physical model + derived open pitch (see StringDef)
        double L = 0, diamMM = 0, density = 0, tension = 0, openFreq = 0;
        std::string noteFull;  // open-string note incl. cents, e.g. "E2 +3 c"
        std::vector<PanelFret> frets;
    };
    std::vector<PanelString> snapshot() const;   // guarded by m_stateMutex

    // ── Live physical-model editing (called from the panel; all thread-safe) ──
    void addString();                                     // append a default string
    void removeString(int idx);
    void setStringPhysical(int idx, double L_m, double diam_mm,
                           double density, double tension_N);   // retunes openFreq
    void addFret(int idx, double posFraction);            // fret at pos∈(0,1) from nut
    void removeFret(int idx, int fretIdx);

    // ── "Cumulative hit" toggle (strings only): forwards a control event to the
    //    engine so repeated plucks either accumulate (clamped) or stay level. ──
    void setCumulative(bool on);
    bool cumulative() const { return m_cumulative.load(); }

    // ── Live key rebinding (right-click in the panel) ─────────────────────────
    // Arm a capture: the NEXT key pressed is bound to this string's engage key,
    // or to a specific fret's key, instead of playing. The panel shows which one
    // is listening via the getters below.
    void beginBindString(int idx);
    void beginBindFret(int strIdx, int fretIdx);
    int  bindStr() const     { return m_bindStr.load(); }      // string idx listening, or -1
    int  bindFretStr() const { return m_bindFretStr.load(); }  // string idx of listening fret, or -1
    int  bindFretIdx() const { return m_bindFretIdx.load(); }  // fret idx listening, or -1

    // ── String physics (public so the panel can preview without mutating) ─────
    //   f0 = (1/2L)·sqrt(T/μ),  μ = ρ·π·(d/2)²  — ideal flexible string.
    static double stringFreq(double L_m, double diam_mm,
                             double density, double tension_N);   // f0 (Hz)
    static std::string freqToNoteName(double hz);                 // "E2 +3 c"
    static std::string nearestNoteName(double hz);                // "E2" (nearest, no cents)

    // ─── Utility: convert open note + semitone offset to a note name ──────────
    static std::string noteNameFromSemitone(const std::string& openNote, double semitone);

    // ─── IVisualizable ──────────────────────────────────────────────────────
    bool createScreen() override;
    void destroyScreen() override;
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;
    // Mouse on the raylib fretboard: fret (-1 = open) held and the string picked.
    void panelPress(int str, int fret, bool down);
    // Give a string (fret = -1) or one of its frets a key, directly. vk = -1 clears it.
    void assignKey(int str, int fret, int vk);
    // The layout (keys, strings, frets, tuning) survives restarts in this file.
    void saveLayout();
    bool loadLayout();
    void resetLayout();
    void tuneString(int str, double hz);          // any pitch: tension follows, like turning the peg
    void applyTuningPreset(int preset);           // whole guitar: strings, frets and keys
    void fillFrets(int str, int frets);           // real semitone frets, the keys already set stay
    std::map<std::string, std::string> m_initParams;
    std::atomic<bool> m_layoutDirty{false};
    // Live mode (default): the keyboard is the headless Floyd guitar, laid out in
    // GuitarLiveKeys.h. Off: the strings, frets and keys you build yourself.
    std::atomic<bool> m_live{true};
    GuitarLivePlay m_livePlay;


private:
    // A fret = a stop point at fractional position `pos` (0 = nut … 1 = bridge)
    // along the string. Pressing it shortens the vibrating length to L·(1−pos), so
    // the pitch rises by the ratio 1/(1−pos); in semitones that is
    //   Δ = 12·log2( 1/(1−pos) ).  The offset is length-only, so it is independent
    // of how the open string is tuned (T, μ, L all cancel in the ratio).
    struct FretDef {
        int         vk = -1;        // bound fret key (VK), -1 = unplayable/display-only
        std::string keyName;        // display label of the key
        double      semitone = 0.0; // Δ semitones above the open string (from pos)
        double      pos = 0.0;      // position from the nut, fraction of length
    };

    struct StringDef {
        double openFreq = 110.0;          // open-string pitch (Hz) — DERIVED from physics
        int    engageVk = -1;             // the string's "pluck" key
        bool   engaged  = false;          // string key currently held
        std::string openNote, engageKey;  // display labels
        // ─── Physical model of the vibrating string (sets openFreq) ───────────
        //   f0 = (1/2L)·sqrt(T/μ),   μ = ρ·π·(d/2)²   (ideal flexible string)
        double L       = 0.648;           // vibrating (scale) length, metres
        double diamMM  = 0.90;            // string diameter, millimetres
        double density = 7850.0;          // material density ρ (kg/m³), steel≈7850
        double tension = 70.0;            // tension T, newtons
        std::unordered_map<int, double> fretVkToSemitone;  // fret key VK -> semitone offset
        std::vector<FretDef> fretList;    // ordered frets (position-defined) for display + play
        std::set<int> heldFretVks;        // currently-held fret keys on this string
        // ─── NEW: For pull-off support ────────────────────────────────────
        int highestFretVk = -1;            // Cache for quick access
        int mouseFret = -1;                // fret held with the mouse on the raylib screen
    };

    void   buildLayout(const std::map<std::string, std::string>& params);
    double currentFreq(const StringDef& s) const;   // open or highest-held fret
    void   emitPluck(int idx, bool down, float freq, float openHz);   // precomputed under lock
    void   emitRetune(int idx, float freq);
    int    engineString(int idx) const;
    void   updateHighestFret(StringDef& s); // Helper to maintain highestFretVk
    void   rebuildKeyMaps();                            // rebuild vk→string maps after edits
    void   anchorTension(StringDef& s, double targetHz);// back-solve T so f0 = targetHz
    std::pair<std::string,int> nextFreeEngage() const;  // an unused pool key for a string
    std::pair<std::string,int> nextFreeFret() const;    // an unused pool key for a fret

    static int    vkFromKeyName(const std::string& name);
    static double noteNameToFreq(const std::string& name);

    std::atomic<bool> running{false};
    std::atomic<bool> m_cumulative{false};   // "cumulative hit" state (mirrors engine)
    int   m_pinchVk = VK_SPACE;              // hold while picking = pinch harmonic
    std::atomic<bool> m_pinchHeld{false};
    int   m_pinchHarmonic = 0;               // 0 = from the physics, >= 2 forced
    float m_pickSpot = 0.0f;                 // 0 = the engine's own pick spot
    std::atomic<int>  m_bindStr{-1};         // string idx awaiting an engage-key rebind
    std::atomic<int>  m_bindFretStr{-1};     // string idx of the fret awaiting a rebind
    std::atomic<int>  m_bindFretIdx{-1};     // fret idx awaiting a rebind
    HHOOK m_hook = nullptr;

    std::function<void(int, bool, int)> noteCallback;   // legacy, unused
    std::function<void(const std::string&, bool, std::optional<double>, const std::any&)> eventCallback;

    std::vector<StringDef> strings;
    std::unordered_map<int, int> engageVkToString;      // string key VK -> string index
    std::unordered_map<int, int> fretVkToString;        // fret key VK  -> string index
    std::unordered_set<DWORD> m_pressedKeys;            // ignore OS auto-repeat

    mutable std::mutex m_stateMutex;                    // guards engaged/heldFretVks vs. the panel
    bool openUi = false;
    std::unique_ptr<GuitarFretPanel> m_panel;


    friend LRESULT CALLBACK GuitarKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);
};