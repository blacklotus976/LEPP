// GuitarLiveKeys.h
// The computer keyboard as the headless Floyd guitar, for live play. One table,
// read by GuitarFretboardInputHandler (what a key does) and by its raylib screen
// (where the key is drawn and what it says). Plain data: no windows.h.
//
// The idea: the LEFT hand frets and shapes, the RIGHT hand picks and moves the
// bar, like on the guitar itself.
//   ` 1 2 .. 0 - =   frets: open, then the 12 frets above the hand position (<- ->)
//   H J K L ; '      pick E A D G B e at the frets held.  Space strums down, Enter up
//   a new fret while the string rings = hammer-on; letting the top fret go = pull-off;
//   hold Tab and it slides instead
//   Q W E R T Y      pull that string's trigger (with left Shift: push it)
//   U I O / P        bend the string just picked a half, whole, 1.5 steps / finger vibrato
//   , . /            bar: pull up / shake / dive (hold; let go and it springs back)
//   Z X C V B        chord shapes at the hand position or the top fret held
//   A S D F / G      pickup bridge H, single, Sus, neck H / sustain on-off
//   N palm mute    Backspace choke all    up/down nudge the finger (fretless glide)
//   right Shift: pick hard    right Ctrl: pinch harmonic    [ ] pick nearer the bridge / neck
//   \ let notes ring after the key comes up    F1..F12 mini piano    PgUp/PgDn its octave
#pragma once
#include <cstdint>

namespace guitarlive {

enum Fn : int32_t {
    None = 0, Fret, Pick, StrumDown, StrumUp, Trigger, Bend, Vibrato, Pickup, SustainToggle,
    Chord, PalmMute, BarPull, BarWobble, BarDive, Slide, Choke, PosDown, PosUp, NudgeUp, NudgeDown,
    Piano, PianoOctUp, PianoOctDown, Accent, Pinch, PushMod, LetRing, PickNearer, PickFarther
};
enum Group : int32_t { GFret = 0, GPick, GTrig, GExpr, GBar, GChord, GElec, GPiano, GMod };

struct Key {
    int32_t vk;        // Windows virtual-key code
    Fn fn;
    int32_t arg;       // fret offset, string, semitones x2, chord shape, pickup, piano key
    const char* cap;   // what is printed on the key
    const char* what;  // what it does, short
    Group group;
    float row, col, width;   // where it sits on a drawn keyboard, in key units
};

enum Shape : int32_t { Power = 0, Major, Minor, Dom7, Sus4 };
// Fret offsets from the root for strings low E .. high e (-1 = not played): E-form shapes.
inline const int8_t* shapeFrets(int shape) {
    static const int8_t s[5][6] = {
        { 0, 2, 2, -1, -1, -1 },   // power: root, fifth, octave
        { 0, 2, 2, 1, 0, 0 },      // major
        { 0, 2, 2, 0, 0, 0 },      // minor
        { 0, 2, 0, 1, 0, 0 },      // dominant 7
        { 0, 2, 2, 2, 0, 0 } };    // sus4
    return s[shape < 0 || shape > 4 ? 0 : shape];
}

inline const Key* keys(int& count) {
    static const Key k[] = {
        // F row: the mini piano
        { 0x70, Piano, 0, "F1", "C", GPiano, 0, 1.0f, 1 }, { 0x71, Piano, 1, "F2", "C#", GPiano, 0, 2.0f, 1 },
        { 0x72, Piano, 2, "F3", "D", GPiano, 0, 3.0f, 1 }, { 0x73, Piano, 3, "F4", "D#", GPiano, 0, 4.0f, 1 },
        { 0x74, Piano, 4, "F5", "E", GPiano, 0, 5.5f, 1 }, { 0x75, Piano, 5, "F6", "F", GPiano, 0, 6.5f, 1 },
        { 0x76, Piano, 6, "F7", "F#", GPiano, 0, 7.5f, 1 }, { 0x77, Piano, 7, "F8", "G", GPiano, 0, 8.5f, 1 },
        { 0x78, Piano, 8, "F9", "G#", GPiano, 0, 10.0f, 1 }, { 0x79, Piano, 9, "F10", "A", GPiano, 0, 11.0f, 1 },
        { 0x7A, Piano, 10, "F11", "A#", GPiano, 0, 12.0f, 1 }, { 0x7B, Piano, 11, "F12", "B", GPiano, 0, 13.0f, 1 },
        // number row: frets
        { 0xC0, Fret, 0, "`", "open", GFret, 1, 0, 1 },
        { '1', Fret, 1, "1", "+1", GFret, 1, 1, 1 }, { '2', Fret, 2, "2", "+2", GFret, 1, 2, 1 }, { '3', Fret, 3, "3", "+3", GFret, 1, 3, 1 },
        { '4', Fret, 4, "4", "+4", GFret, 1, 4, 1 }, { '5', Fret, 5, "5", "+5", GFret, 1, 5, 1 }, { '6', Fret, 6, "6", "+6", GFret, 1, 6, 1 },
        { '7', Fret, 7, "7", "+7", GFret, 1, 7, 1 }, { '8', Fret, 8, "8", "+8", GFret, 1, 8, 1 }, { '9', Fret, 9, "9", "+9", GFret, 1, 9, 1 },
        { '0', Fret, 10, "0", "+10", GFret, 1, 10, 1 }, { 0xBD, Fret, 11, "-", "+11", GFret, 1, 11, 1 }, { 0xBB, Fret, 12, "=", "+12", GFret, 1, 12, 1 },
        { 0x08, Choke, 0, "Bksp", "choke", GExpr, 1, 13, 2 },
        // Q row: triggers, bends
        { 0x09, Slide, 0, "Tab", "slide", GMod, 2, 0, 1.5f },
        { 'Q', Trigger, 0, "Q", "trig E", GTrig, 2, 1.5f, 1 }, { 'W', Trigger, 1, "W", "trig A", GTrig, 2, 2.5f, 1 },
        { 'E', Trigger, 2, "E", "trig D", GTrig, 2, 3.5f, 1 }, { 'R', Trigger, 3, "R", "trig G", GTrig, 2, 4.5f, 1 },
        { 'T', Trigger, 4, "T", "trig B", GTrig, 2, 5.5f, 1 }, { 'Y', Trigger, 5, "Y", "trig e", GTrig, 2, 6.5f, 1 },
        { 'U', Bend, 1, "U", "bend 1/2", GExpr, 2, 7.5f, 1 }, { 'I', Bend, 2, "I", "bend 1", GExpr, 2, 8.5f, 1 },
        { 'O', Bend, 3, "O", "bend 1.5", GExpr, 2, 9.5f, 1 }, { 'P', Vibrato, 0, "P", "vibrato", GExpr, 2, 10.5f, 1 },
        { 0xDB, PickNearer, 0, "[", "pick <", GMod, 2, 11.5f, 1 }, { 0xDD, PickFarther, 0, "]", "pick >", GMod, 2, 12.5f, 1 },
        { 0xDC, LetRing, 0, "\\", "let ring", GMod, 2, 13.5f, 1.5f },
        // A row: electrics, picking
        { 'A', Pickup, 0, "A", "bridge H", GElec, 3, 1.75f, 1 }, { 'S', Pickup, 1, "S", "single", GElec, 3, 2.75f, 1 },
        { 'D', Pickup, 2, "D", "Sus", GElec, 3, 3.75f, 1 }, { 'F', Pickup, 3, "F", "neck H", GElec, 3, 4.75f, 1 },
        { 'G', SustainToggle, 0, "G", "sustain", GElec, 3, 5.75f, 1 },
        { 'H', Pick, 0, "H", "E", GPick, 3, 6.75f, 1 }, { 'J', Pick, 1, "J", "A", GPick, 3, 7.75f, 1 },
        { 'K', Pick, 2, "K", "D", GPick, 3, 8.75f, 1 }, { 'L', Pick, 3, "L", "G", GPick, 3, 9.75f, 1 },
        { 0xBA, Pick, 4, ";", "B", GPick, 3, 10.75f, 1 }, { 0xDE, Pick, 5, "'", "e", GPick, 3, 11.75f, 1 },
        { 0x0D, StrumUp, 0, "Enter", "strum up", GPick, 3, 12.75f, 2.25f },
        // Z row: shift, chords, mute, bar
        { 0xA0, PushMod, 0, "Shift", "trig push", GMod, 4, 0, 2.25f },
        { 'Z', Chord, Power, "Z", "power", GChord, 4, 2.25f, 1 }, { 'X', Chord, Major, "X", "major", GChord, 4, 3.25f, 1 },
        { 'C', Chord, Minor, "C", "minor", GChord, 4, 4.25f, 1 }, { 'V', Chord, Dom7, "V", "7th", GChord, 4, 5.25f, 1 },
        { 'B', Chord, Sus4, "B", "sus4", GChord, 4, 6.25f, 1 },
        { 'N', PalmMute, 0, "N", "palm", GExpr, 4, 7.25f, 1 },
        { 0xBC, BarPull, 0, ",", "bar up", GBar, 4, 9.25f, 1 }, { 0xBE, BarWobble, 0, ".", "bar shake", GBar, 4, 10.25f, 1 },
        { 0xBF, BarDive, 0, "/", "bar dive", GBar, 4, 11.25f, 1 },
        { 0xA1, Accent, 0, "Shift", "hard pick", GMod, 4, 12.25f, 2.75f },
        // bottom row
        { 0x20, StrumDown, 0, "Space", "strum down", GPick, 5, 3.75f, 6.25f },
        { 0xA3, Pinch, 0, "Ctrl", "pinch", GMod, 5, 13.75f, 1.25f },
        // arrows, page keys
        { 0x25, PosDown, 0, "<", "hand -1", GFret, 5, 15.5f, 1 }, { 0x27, PosUp, 0, ">", "hand +1", GFret, 5, 17.5f, 1 },
        { 0x26, NudgeUp, 0, "^", "nudge +", GFret, 4, 16.5f, 1 }, { 0x28, NudgeDown, 0, "v", "nudge -", GFret, 5, 16.5f, 1 },
        { 0x21, PianoOctUp, 0, "PgUp", "oct +", GPiano, 1, 16.5f, 1 }, { 0x22, PianoOctDown, 0, "PgDn", "oct -", GPiano, 2, 16.5f, 1 },
    };
    count = (int)(sizeof(k) / sizeof(k[0]));
    return k;
}

inline const Key* find(int vk) {
    int n = 0; const Key* k = keys(n);
    for (int i = 0; i < n; ++i) if (k[i].vk == vk) return &k[i];
    return nullptr;
}

} // namespace guitarlive
