// MidiDeck.h
// A second, inside controller for an engine: load a MIDI file on the engine's
// screen, press play, and the notes go in through the bridge's normal note
// queue. The engine does not know it exists, and whatever input is plugged in
// keeps working beside it. Everything the engine plays lands in a take as usual.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class MidiDeck {
public:
    // on: note on or off. Called on the deck's own thread.
    using NoteSink = std::function<void(const std::string& name, float velocity, int channel, bool on)>;
    using ProgramSink = std::function<void(int channel, int program)>;

    MidiDeck() = default;
    ~MidiDeck() { stop(); }
    MidiDeck(const MidiDeck&) = delete;
    MidiDeck& operator=(const MidiDeck&) = delete;

    void setSinks(NoteSink notes, ProgramSink programs);   // empty = the engine is going away
    bool load(const std::string& path, std::string& err);
    bool loadWithDialog();                                  // the Windows file dialog; false = cancelled or failed
    void play();                                            // from where it stopped
    void pause();
    void stop();                                            // and back to the start
    void toggle() { if (playing()) pause(); else play(); }
    void seek(double sec);                                  // jump there (keeps playing if it was)
    // The looper: with loop on, play repeats [loopA, loopB). B <= A = the whole file.
    void setLoopRange(double a, double b) { m_loopA.store(std::max(0.0, a)); m_loopB.store(b); }
    double loopA() const { return m_loopA.load(); }
    double loopB() const { const double b = m_loopB.load(); return b > m_loopA.load() ? b : m_length.load(); }

    bool playing() const { return m_playing.load(); }
    bool loaded() const { return !fileName().empty(); }
    double position() const { return m_pos.load(); }
    double length() const { return m_length.load(); }
    int noteCount() const { return m_noteCount.load(); }
    std::atomic<bool> loop{false};
    std::string fileName() const;
    std::string error() const;

private:
    struct Ev { double sec; uint8_t kind, channel, a, b; };   // kind: 0 off, 1 on, 2 program
    void run();
    void releaseHeld();
    void applyProgramsUpTo(double sec);

    mutable std::mutex m_m;      // m_events, m_file, m_error, the sinks
    std::vector<Ev> m_events;
    std::string m_file, m_error;
    NoteSink m_notes;
    ProgramSink m_programs;
    std::vector<uint32_t> m_held;   // channel * 128 + key; the deck thread only
    std::thread m_thread;
    std::atomic<bool> m_run{false}, m_playing{false};
    std::atomic<double> m_pos{0.0}, m_length{0.0}, m_loopA{0.0}, m_loopB{0.0};
    std::atomic<int> m_noteCount{0};
};
