// Theory.h -- music-theory data + exercise generation for Learn Your Notes.
// Pure C++ (no raylib / LEPP headers), so the game logic and the self-test
// can use it directly.
//
// An Exercise is what the player has to reproduce: a list of Steps. A step is
// one note (scales) or a set of notes (chords / progressions). Judging is by
// PITCH CLASS (octave-agnostic): on a guitar the same note lives in several
// places, and nobody should be marked wrong for playing C on the 5th string.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace wr {

enum class Mode { Scales = 0, Chords = 1, Progressions = 2 };
enum class Instrument { Piano = 0, Guitar = 1 };
enum class Difficulty { Easy = 0, Hard = 1 };
enum class Direction { Up = 0, Down = 1, UpDown = 2 };

// ── Catalogues (what the dropdowns list) ─────────────────────────────────
struct ScaleDef {
    const char* category;           // first hover level
    const char* name;               // second hover level
    std::vector<int> up;            // semitones from the root, ascending, WITHOUT the octave
    std::vector<int> down;          // descending form if it differs (melodic minor); empty = mirror of `up`
};
struct ChordDef {
    const char* category;
    const char* name;               // "Major", "Minor 7", ...
    const char* symbol;             // "", "m", "m7", "maj7", ...
    std::vector<int> intervals;     // semitones from the root (may exceed 11 for 9ths)
};
struct ProgStep { int offset; int chord; const char* roman; };   // chord = index into chords()
struct ProgDef {
    const char* category;
    const char* name;
    bool minorKey;
    std::vector<ProgStep> steps;
};

const std::vector<ScaleDef>& scales();
const std::vector<ChordDef>& chords();
const std::vector<ProgDef>& progressions();

// Root names for the dropdown (C, C#, D, Eb, ...).
const char* rootName(int pc);
// Note name for a pitch class, flats or sharps.
std::string pcName(int pc, bool flats);
// "note_C#4"-style name the engines understand (C4 = MIDI 60).
std::string midiToNoteName(int midi);
// Parses "note_C#4", "C4", "Bb3", "note_Db2". Returns -1 on failure.
int noteNameToMidi(const std::string& name);

// ── Exercise ─────────────────────────────────────────────────────────────
struct Step {
    std::vector<int> midi;          // notes to show / demo, lowest first
    uint16_t pcMask = 0;            // pitch classes that MUST be played
    uint16_t optionalMask = 0;      // may be played, never counted as wrong (e.g. an omitted 5th)
    std::string label;              // "C", "Am7", "I"...
    std::string sublabel;           // roman numeral / degree
};

struct Exercise {
    Mode mode = Mode::Scales;
    std::string title;              // "C Major", "G7", "I - V - vi - IV in A"
    std::string subtitle;
    std::vector<Step> steps;
    int beatsPerStep = 1;           // 1 for scales, 2 for progressions
    bool usesBpm = true;            // chords on their own have no tempo
    int root = 0;
    std::vector<int> rootsUsed;
};

struct ExerciseRequest {
    Mode mode = Mode::Scales;
    Instrument instrument = Instrument::Piano;
    int root = 0;                   // pitch class 0..11
    int scaleIndex = 0;
    int chordIndex = 0;
    int progIndex = 0;
    Direction direction = Direction::Up;
};

Exercise makeExercise(const ExerciseRequest& req);

// ── Guitar fingerings ────────────────────────────────────────────────────
struct FretPos { int string = 0; int fret = 0; };         // string 0 = low E
constexpr int kStrings = 6;
constexpr int kGuitarFrets = 15;
extern const int kOpenString[kStrings];                   // 40, 45, 50, 55, 59, 64

// One position per note of a scale / melody (minimal hand movement).
std::vector<FretPos> fingerMelody(const std::vector<int>& midi);
// A playable voicing for a chord (positions on distinct strings).
std::vector<FretPos> fingerChord(int rootPc, const std::vector<int>& intervals);

inline int pcOf(int midi) { return ((midi % 12) + 12) % 12; }
inline int popcount16(uint16_t v) { int c = 0; while (v) { c += v & 1; v >>= 1; } return c; }

} // namespace wr
