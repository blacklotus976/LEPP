// LEPPFMidiLoader.cpp
#include "LEPPFMidiLoader.h"
#include "MidiFile.h"
#include <algorithm>

using namespace smf;

namespace {
std::string midiNoteToName(int midiNote) {
    static const char* names[] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
    int octave = midiNote / 12 - 1;
    return std::string(names[midiNote % 12]) + std::to_string(octave);
}
} // namespace

bool LEPPFMidiLoader::loadFile(const std::string& path) {
    MidiFile midi;
    if (!midi.read(path)) return false;
    midi.doTimeAnalysis(); // populates ev.seconds (absolute, tempo-aware)
    midi.linkNotePairs();

    std::vector<ScheduledEvent> events;
    for (int track = 0; track < midi.getTrackCount(); ++track) {
        for (int i = 0; i < midi[track].size(); ++i) {
            MidiEvent& ev = midi[track][i];
            if (!ev.isNoteOn()) continue;
            std::string name = midiNoteToName(ev.getKeyNumber());
            float vel = ev.getVelocity() / 127.0f;
            int ch = ev.getChannel();

            events.push_back({ ev.seconds, name, true, vel, ch });
            if (ev.getLinkedEvent() != nullptr) {
                events.push_back({ ev.getLinkedEvent()->seconds, name, false, 0.0f, ch });
            }
        }
    }
    std::sort(events.begin(), events.end(),
        [](const ScheduledEvent& a, const ScheduledEvent& b) { return a.timeSec < b.timeSec; });

    stop(); // reset any previous playback state before swapping the schedule
    m_events = std::move(events);
    return true;
}

void LEPPFMidiLoader::play() {
    if (m_events.empty()) return;
    m_playing = true;
}

void LEPPFMidiLoader::pause() {
    if (!m_playing) return;
    m_playing = false;
    silenceSoundingNotes();
}

void LEPPFMidiLoader::stop() {
    m_playing = false;
    silenceSoundingNotes();
    m_playheadSec = 0.0;
    m_nextEventIdx = 0;
}

void LEPPFMidiLoader::tick(double dtSeconds) {
    if (!m_playing) return;
    m_playheadSec += dtSeconds;

    while (m_nextEventIdx < m_events.size() && m_events[m_nextEventIdx].timeSec <= m_playheadSec) {
        const ScheduledEvent& ev = m_events[m_nextEventIdx];
        if (m_noteSink) m_noteSink(ev.noteName, ev.isOn, ev.velocity, ev.channel);

        auto key = std::make_pair(ev.noteName, ev.channel);
        if (ev.isOn) {
            m_soundingNotes.push_back(key);
        } else {
            m_soundingNotes.erase(std::remove(m_soundingNotes.begin(), m_soundingNotes.end(), key), m_soundingNotes.end());
        }
        ++m_nextEventIdx;
    }

    if (m_nextEventIdx >= m_events.size()) {
        m_playing = false; // reached the end -- stop, but leave playhead/position as-is (no auto-rewind)
    }
}

void LEPPFMidiLoader::silenceSoundingNotes() {
    if (m_noteSink) {
        for (const auto& [name, ch] : m_soundingNotes) m_noteSink(name, false, 0.0f, ch);
    }
    m_soundingNotes.clear();
}
