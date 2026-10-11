// LEPPFMidiLoader.h
// C++-side MIDI/score playback for LEPPF (per the user's explicit ask: "for
// loading midis and music files to be played, use the logic in the cpp side
// of igame implementation" -- NOT QML/Python timers like python_backend.py's
// _schedule_from()/startPlayback() used).
//
// Deliberately plays through the SAME NoteSink every other input source in
// this app uses (mouse clicks via LEPPFBackend, keyboard, MIDI-in) -- a
// played-back note is indistinguishable, from the engine's point of view,
// from a real key press. This is also why it does NOT need to talk to QML
// directly at all: once a note reaches the real engine via NoteSink, that
// engine's own IGraphicsInfo cache (if the user has the GraphicsInfo Layer
// toggle on for it) is what LEPPFGame's poll loop already reads to inform
// QML -- MIDI playback is just another real input source from that loop's
// point of view, no special-casing needed.
#pragma once
#include <string>
#include <vector>
#include <functional>

class LEPPFMidiLoader {
public:
    using NoteSink = std::function<void(const std::string& noteName, bool isOn, float velocity, int channel)>;
    void setNoteSink(NoteSink sink) { m_noteSink = std::move(sink); }

    // Parses the file (via the vendored midifile library, same as
    // MidiEditorGame::loadFromMidiFile) and builds a flat, time-sorted
    // schedule. Returns false (does not clear any existing schedule) if the
    // file can't be read.
    bool loadFile(const std::string& path);

    void play();   // starts from the beginning, or resumes if paused
    void pause();  // stops advancing, silences currently-sounding notes, keeps position
    void stop();   // like pause(), but resets position to the start

    // Called once per frame (from LEPPFGame's existing per-frame poll --
    // see QmlPanel::setActiveTickCallback) with the real elapsed time since
    // the last call. No-op while not playing.
    void tick(double dtSeconds);

    bool isLoaded() const { return !m_events.empty(); }
    bool isPlaying() const { return m_playing; }

private:
    struct ScheduledEvent {
        double timeSec = 0.0;
        std::string noteName;
        bool isOn = false;
        float velocity = 0.0f;
        int channel = 0;
    };

    void silenceSoundingNotes();

    NoteSink m_noteSink;
    std::vector<ScheduledEvent> m_events; // sorted by timeSec
    size_t m_nextEventIdx = 0;
    double m_playheadSec = 0.0;
    bool m_playing = false;

    // Notes currently sounding (fired an ON, no matching OFF yet) -- so
    // pause()/stop() can silence them cleanly instead of leaving a note
    // stuck ringing forever.
    std::vector<std::pair<std::string, int>> m_soundingNotes; // (noteName, channel)
};
