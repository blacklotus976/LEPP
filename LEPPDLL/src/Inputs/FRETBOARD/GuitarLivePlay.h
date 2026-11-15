// GuitarLivePlay.h
// The keyboard as the headless Floyd guitar, live (the layout is in
// GuitarLiveKeys.h). Turns key downs / ups into guitar::PlayEvents: fingers,
// picks, strums, hammer-ons and pull-offs, slides, bends, vibrato, the bar, the
// triggers, chords, the pickup lever, the sustainer and the mini piano.
//
// The left hand's fret keys say which frets are held (relative to a hand
// position moved with the arrows). Picking a string puts those fingers on it
// and plucks; the highest one sounds, as on a real neck. Changing frets while
// the picked string still sounds plays legato on it: a new higher fret is a
// hammer-on, letting the top one go is a pull-off to the next one down (or the
// open string), and with Tab held the finger slides instead.
#pragma once
#include "GuitarProtocol.h"
#include "GuitarLiveKeys.h"
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

class GuitarLivePlay {
public:
    // down: noteOn (true) or noteOff (false) side of the event.
    using Emit = std::function<void(const guitar::PlayEvent&, bool down)>;
    void setEmit(Emit e) { m_emit = std::move(e); }
    // True if the key belongs to the layout (it was used).
    bool key(int vk, bool down);

    struct State {
        int position = 0, focus = -1, chord = -1, chordRoot = 0, pickup = 0, pianoOct = 0, bar = 0;
        bool letRing = false, slide = false, push = false, accent = false, pinch = false, sustain = false, palm = false, wobble = false, vib = false;
        float pickMm = 85.f, bend = 0.f;
        int stringFret[6] = { -1, -1, -1, -1, -1, -1 };   // the fret each string sounds (-1 quiet)
        bool stringOn[6] = {};
        int trig[6] = {};                                  // -1 push, 0, +1 pull
        std::set<int> keysDown;
        std::string last;                                  // what the last key did, for the screen
    };
    State state() const { std::lock_guard<std::mutex> lk(m_mutex); return m_s; }

private:
    void emit(guitar::PlayEvent ev, bool down = true) { if (m_emit) m_emit(ev, down); }
    int  topFret() const;                    // absolute fret of the highest held fret key (0 = open)
    int  absFret(int offset) const { return offset == 0 ? 0 : m_s.position + offset; }
    void fingersOn(int s, int onlyFret = -999);   // put the held frets on string s as fingers
    void liftAll(int s);
    void pluck(int s, float delay = 0.f);
    void releaseString(int s);
    float velocity() const { return m_s.accent ? 1.0f : 0.72f; }
    bool ringing(int s) const { return s >= 0 && (m_s.stringOn[s] || m_s.letRing); }

    Emit m_emit;
    mutable std::mutex m_mutex;
    State m_s;
    std::vector<int> m_held;                 // fret offsets held, in press order
    std::map<int, int> m_slotOf;             // fret offset -> finger slot on the focus string
    float m_nudge = 0.f;                     // semitones the focus finger is nudged
};
