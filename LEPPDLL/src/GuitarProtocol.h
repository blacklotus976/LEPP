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
};

} // namespace guitar
