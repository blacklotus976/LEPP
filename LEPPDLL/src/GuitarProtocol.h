// GuitarProtocol.h
// The typed payload the guitar input handler puts inside the std::any `extra`
// of noteOn/noteOff, and the guitar engine casts back out. This is the shared
// vocabulary between GuitarFretboardInputHandler (producer) and
// GuitarStringEngine (consumer). Any other engine simply never casts to it.
//
// String numbers count from the lowest string (0 = low E). Positions on the
// neck are mm from the nut (the scale is 648 mm); fret numbers may be
// fractional. New kinds go at the END so older senders keep their meaning.
#pragma once
#include <string>

namespace guitar {

struct PlayEvent {
    enum class Kind {
        Pluck,    // string struck (isDown=true) / released (isDown=false). value = target Hz on pluck.
        Retune,   // live pitch change of a ringing string (fret moved). value = new target Hz.
        Bend,     // push the stopped string sideways until it sounds `value` semitones higher (0 = let it back)
        Mute,     // palm on the string: value 0..1 (0 lifts the palm). string -1 = all strings
        SetCumulative,  // global control: value!=0 → repeated plucks accumulate energy
                        // (clamped); value==0 → each pluck normalised (no build-up).
        // ── Headless Floyd guitar (GuitarStringEngine) ─────────────────────
        Press,    // a finger down: at `pos` mm from the nut, or (pos < 0) at fret `value`. Same finger again = slide.
        Lift,     // that finger comes up; value > 0 plucks with it (pull-off, 0..1)
        Tap,      // a finger lands hard enough to sound: at `pos` mm (or fret `value`), velocity
        BendMm,   // push the stopped string sideways by `value` mm
        Bar,      // tremolo bar: value -1 full pull .. +1 full push (dive); isDown=false lets it go
        Trigger,  // the string's trigger lever: value -1 push (sink) .. +1 pull (tight)
        PianoKey, // mini piano: string = key 0..11, isDown, velocity
        Pickup,   // pickup lever: value 0 bridge H, 1 single, 2 Sus, 3 neck H
        Vibrato,  // finger vibrato on the string: value = depth in semitones (0 stops), rate = Hz
        BarWobble,// shake the bar: value = 0..1 of its travel (0 stops), rate = Hz
        Sustain,  // the sustain rocker: value != 0 on
        PianoOctave // the mini piano's octave: value -2 .. +2
    };

    Kind  kind   = Kind::Pluck;
    int   string = 0;       // which string index (0-based)
    float value  = 0.0f;    // frequency (Hz) for Pluck/Retune; see each kind above
    bool  isDown = true;    // press vs release (also selects noteOn vs noteOff in the wiring)
    // ── Pluck extras (defaults = a plain full-strength pluck) ──────────────
    float velocity = 1.0f;  // 0..1 pick strength (louder AND brighter, like a real pick)
    // Pinch harmonic ("squealie"): the thumb grazes the string right after the
    // pick, at a node, killing every partial that does not have a node there.
    //   pinch    = false -> normal pluck
    //   harmonic = 0     -> the engine works it out from pickSpot (below) and
    //                       the fretted length, exactly like a real player's
    //                       hand position; >= 2 forces that harmonic.
    bool  pinch    = false;
    int   harmonic = 0;
    float openHz   = 0.0f;  // the open string's pitch (fretted length = openHz / value of scale)
    float pickSpot = 0.0f;  // pick distance from the bridge, fraction of the FULL scale (0 = engine default)
    // ── Left hand (Press / Lift / Tap) ─────────────────────────────────────
    int   finger = 0;       // 0..3: several fingers may hold one string; the one nearest the bridge sounds
    float pos    = -1.0f;   // mm from the nut; < 0 = use the fret number in `value`
    // ── Time a move takes (Bend in semitones, Press as a slide, Bar, Trigger) ──
    float ramp   = 0.0f;    // seconds; 0 = at once. On a Pluck: wait this long first (a strum spreads its strings)
    float rate   = 5.5f;    // Hz for Vibrato / BarWobble
};

// ── A whole note with the way it is played ──────────────────────────────────
// For anything that thinks in notes (a MIDI editor, a score, a script): one
// noteOn says the pitch AND how the guitar plays it; noteOff says how it ends.
// Pass it as the `extra` of noteOn/noteOff, or write it as text after the note
// name, so it can live in a file:
//
//   "E4 s=5 f=12 tech=pick vel=0.9 bend=2 bt=0.15 vib=0.3 vr=5.5 rel=ring"
//
//   s / string      0 low E .. 5 high e        (default: the engine picks one)
//   f / fret        fret number, fractional ok (default: from the pitch)
//   mm              exact finger place, mm from the nut (instead of f)
//   tech            pick | pinch | tap | hammer | slide | none
//                   (hammer: the finger lands, no pick; none: just put the finger down)
//   vel             0..1          pick / tap strength
//   pick            mm from the bridge where the pick hits
//   harm            pinch: force this harmonic (>= 2)
//   pre             pre-bend in semitones, already bent when it is picked
//   bend, bt        bend to this many semitones, taking bt seconds
//   vib, vr         finger vibrato depth (semitones) and rate (Hz)
//   from, st        slide in from this fret, taking st seconds
//   rel             relax (default: stops ringing) | ring | mute | lift (pull-off) | release (bend back down, then relax)
//   upd             this noteOn only changes a sounding note: bend, vib (and their times)
struct NoteSpec {
    enum class Tech { Pick, Pinch, Tap, Hammer, Slide, None };
    enum class Release { Relax, Ring, Mute, Lift, BendBack };
    int   string = -1;
    float fret = -1.0f, mm = -1.0f;
    Tech  tech = Tech::Pick;
    float velocity = 0.8f, pickMm = 0.0f;
    int   harmonic = 0;
    float preBend = 0.0f, bend = 0.0f, bendTime = 0.15f;
    float vibrato = 0.0f, vibRate = 5.5f;
    float slideFrom = -1.0f, slideTime = 0.12f;
    Release release = Release::Relax;
    bool  update = false;
};

// Splits "E4 s=5 f=12 ..." into the note name and its spec. Unknown words are skipped.
inline std::string parseNoteSpec(const std::string& text, NoteSpec& n) {
    size_t i = text.find(' ');
    const std::string name = text.substr(0, i);
    while (i != std::string::npos && i < text.size()) {
        const size_t j = text.find(' ', i + 1);
        const std::string tok = text.substr(i + 1, j == std::string::npos ? std::string::npos : j - i - 1);
        i = j;
        if (tok.empty()) continue;
        const size_t eq = tok.find('=');
        const std::string k = tok.substr(0, eq), v = eq == std::string::npos ? "" : tok.substr(eq + 1);
        float f = 0.0f;
        try { if (!v.empty()) f = std::stof(v); } catch (...) {}
        if (k == "s" || k == "string") n.string = (int)f;
        else if (k == "f" || k == "fret") n.fret = f;
        else if (k == "mm") n.mm = f;
        else if (k == "vel") n.velocity = f;
        else if (k == "pick") n.pickMm = f;
        else if (k == "harm") n.harmonic = (int)f;
        else if (k == "pre") n.preBend = f;
        else if (k == "bend") n.bend = f;
        else if (k == "bt") n.bendTime = f;
        else if (k == "vib") n.vibrato = f;
        else if (k == "vr") n.vibRate = f;
        else if (k == "from") n.slideFrom = f;
        else if (k == "st") n.slideTime = f;
        else if (k == "upd") n.update = true;
        else if (k == "tech") {
            n.tech = v == "pinch" ? NoteSpec::Tech::Pinch : v == "tap" ? NoteSpec::Tech::Tap : v == "hammer" ? NoteSpec::Tech::Hammer
                   : v == "slide" ? NoteSpec::Tech::Slide : v == "none" ? NoteSpec::Tech::None : NoteSpec::Tech::Pick;
        } else if (k == "rel") {
            n.release = v == "ring" ? NoteSpec::Release::Ring : v == "mute" ? NoteSpec::Release::Mute : v == "lift" ? NoteSpec::Release::Lift
                      : v == "release" ? NoteSpec::Release::BendBack : NoteSpec::Release::Relax;
        }
    }
    return name;
}

} // namespace guitar
