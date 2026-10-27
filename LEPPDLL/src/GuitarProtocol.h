// GuitarProtocol.h
// The typed payload the guitar input handler puts inside the std::any `extra`
// of noteOn/noteOff, and the guitar engine casts back out. This is the shared
// vocabulary between GuitarFretboardInputHandler (producer) and
// GuitarStringEngine (consumer). Any other engine simply never casts to it.
#pragma once

namespace guitar {

struct PlayEvent {
    enum class Kind {
        Pluck,    // string struck (isDown=true) / released (isDown=false). value = target Hz on pluck.
        Retune,   // live pitch change of a ringing string (fret moved). value = new target Hz.
        Bend,     // future: continuous pitch offset. value = semitone offset.
        Mute,     // future: palm-mute / hard damp.
        SetCumulative  // global control: value!=0 → repeated plucks accumulate energy
                       // (clamped); value==0 → each pluck normalised (no build-up).
    };

    Kind  kind   = Kind::Pluck;
    int   string = 0;       // which string index (0-based)
    float value  = 0.0f;    // frequency (Hz) for Pluck/Retune; semitones for Bend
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
};

} // namespace guitar
