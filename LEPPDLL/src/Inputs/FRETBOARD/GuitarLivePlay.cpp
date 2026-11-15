#include "GuitarLivePlay.h"
#include <algorithm>
#include <cstdio>

using guitar::PlayEvent;
using K = PlayEvent::Kind;
namespace gl = guitarlive;

namespace {
PlayEvent ev(K kind, int s, float value) { PlayEvent e; e.kind = kind; e.string = s; e.value = value; return e; }
const char* kStr[6] = { "E", "A", "D", "G", "B", "e" };
}

int GuitarLivePlay::topFret() const {
    int top = 0;
    for (int o : m_held) top = std::max(top, absFret(o));
    return top;
}

void GuitarLivePlay::liftAll(int s) {
    for (int f = 0; f < 4; ++f) { PlayEvent e = ev(K::Lift, s, 0.f); e.finger = f; emit(e); }
    if (m_s.focus == s) m_slotOf.clear();
}

// The held frets become fingers on string s, one finger per fret key (up to four).
void GuitarLivePlay::fingersOn(int s, int onlyFret) {
    liftAll(s);
    if (onlyFret != -999) {
        if (onlyFret > 0) { PlayEvent e = ev(K::Press, s, (float)onlyFret + m_nudge); emit(e); }
        m_s.stringFret[s] = std::max(0, onlyFret);
        return;
    }
    int slot = 0;
    std::vector<int> frets;
    for (int o : m_held) frets.push_back(o);
    std::sort(frets.begin(), frets.end());
    for (int o : frets) {
        const int f = absFret(o);
        if (f <= 0 || slot >= 4) continue;
        PlayEvent e = ev(K::Press, s, (float)f + (f == topFret() ? m_nudge : 0.f)); e.finger = slot;
        emit(e);
        m_slotOf[o] = slot++;
    }
    m_s.stringFret[s] = topFret();
}

void GuitarLivePlay::pluck(int s, float delay) {
    PlayEvent e = ev(K::Pluck, s, 0.f);   // value 0: the fingers already set the note
    e.velocity = velocity();
    e.pinch = m_s.pinch;
    e.pickSpot = m_s.pickMm / 648.f;
    e.ramp = delay;                        // a strum spreads the strings out in time
    emit(e);
}

void GuitarLivePlay::releaseString(int s) {
    PlayEvent e = ev(K::Pluck, s, 0.f);
    e.isDown = false;
    emit(e, false);
    m_s.stringOn[s] = false;
    m_s.stringFret[s] = -1;
}

bool GuitarLivePlay::key(int vk, bool down) {
    const gl::Key* k = gl::find(vk);
    if (!k) return false;
    std::lock_guard<std::mutex> lk(m_mutex);
    if (down) m_s.keysDown.insert(vk); else m_s.keysDown.erase(vk);
    char msg[80] = "";
    switch (k->fn) {
        case gl::Fret: {
            const int o = k->arg;
            const int before = topFret();
            if (down) { if (std::find(m_held.begin(), m_held.end(), o) == m_held.end()) m_held.push_back(o); }
            else m_held.erase(std::remove(m_held.begin(), m_held.end(), o), m_held.end());
            const int after = topFret();
            const int s = m_s.focus;
            if (s < 0 || m_s.chord >= 0 || !ringing(s)) { sprintf_s(msg, "fret %d held", after); break; }
            if (m_s.slide) {   // one finger glides to the new top
                if (after > 0) { PlayEvent e = ev(K::Press, s, (float)after); e.ramp = 0.09f; emit(e); }
                else { PlayEvent e = ev(K::Lift, s, 0.f); emit(e); }
                m_s.stringFret[s] = after;
                sprintf_s(msg, "slide %s to %d", kStr[s], after);
            } else if (down && after > before) {   // hammer-on
                int slot = 0;
                for (auto& kv : m_slotOf) slot = std::max(slot, kv.second + 1);
                slot = std::min(slot, 3);
                m_slotOf[o] = slot;
                PlayEvent e = ev(K::Tap, s, (float)after + m_nudge); e.finger = slot; e.velocity = 0.55f;
                emit(e);
                m_s.stringFret[s] = after;
                sprintf_s(msg, "hammer-on %s %d", kStr[s], after);
            } else if (!down && before > after) {  // pull-off to what is still held
                auto it = m_slotOf.find(o);
                PlayEvent e = ev(K::Lift, s, 0.45f); e.finger = it != m_slotOf.end() ? it->second : 0;
                emit(e);
                if (it != m_slotOf.end()) m_slotOf.erase(it);
                m_s.stringFret[s] = after;
                sprintf_s(msg, "pull-off %s to %d", kStr[s], after);
            } else if (!down) {
                auto it = m_slotOf.find(o);
                if (it != m_slotOf.end()) { PlayEvent e = ev(K::Lift, s, 0.f); e.finger = it->second; emit(e); m_slotOf.erase(it); }
            } else {   // a lower fret under the sounding one: the finger just goes down
                int slot = 0;
                for (auto& kv : m_slotOf) slot = std::max(slot, kv.second + 1);
                if (slot < 4 && absFret(o) > 0) { m_slotOf[o] = slot; PlayEvent e = ev(K::Press, s, (float)absFret(o)); e.finger = slot; emit(e); }
            }
            break;
        }
        case gl::Pick: {
            const int s = k->arg;
            if (down) {
                if (m_s.chord >= 0) {
                    const int8_t* sh = gl::shapeFrets(m_s.chord);
                    if (sh[s] < 0) { sprintf_s(msg, "%s is not in the chord", kStr[s]); break; }
                    fingersOn(s, m_s.chordRoot + sh[s]);
                } else {
                    m_s.focus = s; m_slotOf.clear(); m_nudge = 0;
                    fingersOn(s);
                }
                m_s.focus = s;
                m_s.stringOn[s] = true;
                pluck(s);
                sprintf_s(msg, "pick %s at fret %d%s", kStr[s], m_s.stringFret[s], m_s.pinch ? " (pinch)" : "");
            } else if (!m_s.letRing) {
                PlayEvent b = ev(K::Bend, s, 0.f); b.ramp = 0.06f; emit(b);
                releaseString(s);
            } else m_s.stringOn[s] = false;
            break;
        }
        case gl::StrumDown: case gl::StrumUp: {
            if (down) {
                const int8_t* sh = m_s.chord >= 0 ? gl::shapeFrets(m_s.chord) : nullptr;
                for (int k2 = 0; k2 < 6; ++k2) {
                    const int s = k->fn == gl::StrumDown ? k2 : 5 - k2;
                    if (sh && sh[s] < 0) continue;
                    fingersOn(s, sh ? m_s.chordRoot + sh[s] : topFret());   // no chord: a barre at the top fret
                    m_s.stringOn[s] = true;
                    pluck(s, 0.011f * k2);
                }
                sprintf_s(msg, "strum %s", k->fn == gl::StrumDown ? "down" : "up");
            } else if (!m_s.letRing) for (int s = 0; s < 6; ++s) releaseString(s);
            break;
        }
        case gl::Trigger: {
            const float v = down ? (m_s.push ? -1.f : 1.f) : 0.f;
            PlayEvent e = ev(K::Trigger, k->arg, v); e.ramp = down ? 0.2f : 0.12f;
            emit(e);
            m_s.trig[k->arg] = down ? (m_s.push ? -1 : 1) : 0;
            sprintf_s(msg, "%s trigger %s", kStr[k->arg], down ? (m_s.push ? "push" : "pull") : "back");
            break;
        }
        case gl::Bend: {
            if (m_s.focus < 0) break;
            PlayEvent e = ev(K::Bend, m_s.focus, down ? (float)k->arg : 0.f);   // U 1, I 2, O 3 semitones
            e.ramp = down ? 0.13f : 0.12f;
            emit(e);
            m_s.bend = e.value;
            sprintf_s(msg, "bend %s %+.0f", kStr[m_s.focus], e.value);
            break;
        }
        case gl::Vibrato: {
            if (m_s.focus < 0) break;
            PlayEvent e = ev(K::Vibrato, m_s.focus, down ? 0.35f : 0.f); e.rate = 5.5f;
            emit(e);
            m_s.vib = down;
            sprintf_s(msg, "vibrato %s", down ? "on" : "off");
            break;
        }
        case gl::Pickup:
            if (down) { emit(ev(K::Pickup, 0, (float)k->arg)); m_s.pickup = k->arg; sprintf_s(msg, "pickup %s", k->what); }
            break;
        case gl::SustainToggle:
            if (down) { m_s.sustain = !m_s.sustain; emit(ev(K::Sustain, 0, m_s.sustain ? 1.f : 0.f)); sprintf_s(msg, "sustain %s", m_s.sustain ? "on" : "off"); }
            break;
        case gl::Chord: {
            if (down) {
                m_s.chord = k->arg;
                m_s.chordRoot = m_held.empty() ? m_s.position : topFret();
                const int8_t* sh = gl::shapeFrets(m_s.chord);
                for (int s = 0; s < 6; ++s) if (sh[s] >= 0) fingersOn(s, m_s.chordRoot + sh[s]); else { liftAll(s); m_s.stringFret[s] = -1; }
                sprintf_s(msg, "%s chord at fret %d", k->what, m_s.chordRoot);
            } else if (m_s.chord == k->arg) {
                m_s.chord = -1;
                if (!m_s.letRing) for (int s = 0; s < 6; ++s) { releaseString(s); liftAll(s); }
            }
            break;
        }
        case gl::PalmMute: emit(ev(K::Mute, -1, down ? 0.65f : 0.f)); m_s.palm = down; sprintf_s(msg, "palm %s", down ? "down" : "up"); break;
        case gl::Choke:
            emit(ev(K::Mute, -1, down ? 1.f : 0.f));
            if (down) for (int s = 0; s < 6; ++s) { m_s.stringOn[s] = false; m_s.stringFret[s] = -1; }
            sprintf_s(msg, "choke");
            break;
        case gl::BarPull: case gl::BarDive: {
            const float v = k->fn == gl::BarPull ? -1.f : 1.f;
            PlayEvent e = ev(K::Bar, 0, down ? v : 0.f);
            e.isDown = down; e.ramp = m_s.accent ? 0.05f : 0.55f;
            emit(e, down);
            m_s.bar = down ? (int)v : 0;
            sprintf_s(msg, "bar %s", down ? (v < 0 ? "pull" : "dive") : "let go");
            break;
        }
        case gl::BarWobble: { PlayEvent e = ev(K::BarWobble, 0, down ? 0.22f : 0.f); e.rate = 7.f; emit(e); m_s.wobble = down; sprintf_s(msg, "bar shake"); break; }
        case gl::Slide:    m_s.slide = down; break;
        case gl::PushMod:  m_s.push = down; break;
        case gl::Accent:   m_s.accent = down; break;
        case gl::Pinch:    m_s.pinch = down; break;
        case gl::LetRing:  if (down) { m_s.letRing = !m_s.letRing; sprintf_s(msg, "let ring %s", m_s.letRing ? "on" : "off"); } break;
        case gl::PickNearer: if (down) { m_s.pickMm = std::max(20.f, m_s.pickMm - 15.f); sprintf_s(msg, "pick %.0f mm from the bridge", m_s.pickMm); } break;
        case gl::PickFarther: if (down) { m_s.pickMm = std::min(160.f, m_s.pickMm + 15.f); sprintf_s(msg, "pick %.0f mm from the bridge", m_s.pickMm); } break;
        case gl::PosDown: case gl::PosUp:
            if (down) { m_s.position = std::clamp(m_s.position + (k->fn == gl::PosUp ? 1 : -1), 0, 12); sprintf_s(msg, "hand at fret %d", m_s.position); }
            break;
        case gl::NudgeUp: case gl::NudgeDown: {
            if (!down || m_s.focus < 0 || topFret() <= 0) break;
            m_nudge = std::clamp(m_nudge + (k->fn == gl::NudgeUp ? 0.25f : -0.25f), -1.f, 1.f);
            PlayEvent e = ev(K::Press, m_s.focus, (float)topFret() + m_nudge); e.ramp = 0.07f;
            auto it = m_slotOf.empty() ? m_slotOf.end() : std::prev(m_slotOf.end());
            e.finger = it != m_slotOf.end() ? it->second : 0;
            emit(e);
            sprintf_s(msg, "finger %+.2f fret", m_nudge);
            break;
        }
        case gl::Piano: { PlayEvent e = ev(K::PianoKey, k->arg, 0.f); e.isDown = down; e.velocity = velocity(); emit(e, down); break; }
        case gl::PianoOctUp: case gl::PianoOctDown:
            if (down) { m_s.pianoOct = std::clamp(m_s.pianoOct + (k->fn == gl::PianoOctUp ? 1 : -1), -2, 2); emit(ev(K::PianoOctave, 0, (float)m_s.pianoOct)); sprintf_s(msg, "piano octave %+d", m_s.pianoOct); }
            break;
        default: break;
    }
    if (msg[0]) m_s.last = msg;
    return true;
}
