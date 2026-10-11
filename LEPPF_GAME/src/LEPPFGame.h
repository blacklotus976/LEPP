// LEPPFGame.h
// LEPPF ("LEPP Falling notes" / the QML piano+MIDI visualizer) is the C++
// IGame that takes over the role new_attempt's Python launcher used to
// play: it owns the QML screen (LEPPFPanel), the QML-facing bridge object
// (LEPPFBackend), and MIDI file playback (LEPPFMidiLoader) -- Main.qml
// itself is copied byte-for-byte from new_attempt and is NOT redesigned;
// the only things that change are external: sound comes from this app's
// real C++ DAW instead of Python's sounddevice, and note events come from
// C++ (mouse clicks via LEPPFBackend, or real engine activity via the
// IGraphicsInfo poll below) instead of Python's own audio callback.
//
// THE ARCHITECTURE, exactly as specified:
//   - QML mouse clicks -> LEPPFBackend::note_on/off -> this game's NoteSink
//     -> the real engine. Always works, regardless of the GraphicsInfo
//     row's on/off -- QML can always draw and always trigger sound via
//     mouse, that part never depends on IGraphicsInfo.
//   - Any OTHER note source (MIDI-in, keyboard, LEPPFMidiLoader's own file
//     playback, anything routed into the currently-selected engine) is
//     picked up by polling the GraphicsInfo cache ControlPanel hands this
//     game a raw pointer to (setGraphicsInfo()) -- but ONLY while
//     GRAPHICSINFO is on and its implementation matches the active engine
//     (ControlPanel's swapEngine()/swapAudioAPI() enforce that match; a
//     mismatched selection is rejected there before this game ever sees a
//     pointer). If GraphicsInfo is off, m_graphicsInfo is null and this
//     game simply doesn't inform QML about anything else -- no crash, no
//     special handling, it just doesn't happen (see pollGraphicsEvents()).
//   - The cache is a generic byte blob (see GraphicsCache.h); this game
//     only ever decodes entries whose size matches NoteEventPayload (see
//     GraphicsPayloads.h) -- both NoteEventsTap and GuitarStringsTap
//     publish that exact shape, so both "just work" here with no per-
//     implementation branching. A WaveformTap-bound cache (IdentityForwardEngine)
//     publishes a different-sized payload, which is simply skipped -- there's
//     no discrete-note concept for this visualizer to show for that engine.
#pragma once
#include "IGame.h"
#include "LEPPFPanel.h"
#include "LEPPFBackend.h"
#include "LEPPFMidiLoader.h"
#include <memory>
#include <string>
#include <chrono>
#include <cstdint>
#include <vector>

class IMusicEngine;
class IGraphicsInfo;

class LEPPFGame : public IGame {
public:
    LEPPFGame();
    ~LEPPFGame() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void shutdown() override;
    const char* name() const override { return "QML Piano Visualizer (LEPPF)"; }
    std::string defaultMusicEngine() const override { return "SoundFontEngine"; }
    bool hidesOtherScreens() const override { return true; }

    // Same NoteSink shape MidiEditorGame::NoteSink already established --
    // QML's mouse clicks (and LEPPFMidiLoader's file playback) route
    // through whatever translation layer/mute/lock the host wires up here,
    // indistinguishable from a real key press.
    using NoteSink = LEPPFBackend::NoteSink;
    void setNoteSink(NoteSink sink);

    // The engine QML visuals should react to -- same "hold a direct pointer
    // for engine-specific, non-audio state" shape MidiEditorGame::
    // setActiveEngine() already uses. This is what makes external note
    // events (played via keyboard/MIDI/anything else, NOT through this
    // game's own mouse clicks) still show up in the QML visuals: see
    // pollGraphicsEvents().
    void setActiveEngine(IMusicEngine* engine);

    // Raw, non-owning -- ControlPanel calls this whenever m_graphicsImpl
    // changes (built in swapEngine()/swapAudioAPI(), or torn down to
    // nullptr in teardownGraphics()). Never null-checked by the caller;
    // pollGraphicsEvents() handles a null m_graphicsInfo itself.
    void setGraphicsInfo(IGraphicsInfo* gi);

    // IGame::tick(): the host calls this once per UI frame -- drives Qt's
    // event loop and this game's per-frame work (MIDI playback, visuals).
    void tick() override { LEPPFPanel::pumpEvents(); }

protected:
    bool createScreen() override;
    void destroyScreen() override;

private:
    // Polled once per frame (via LEPPFPanel::setActiveTickCallback) while
    // this game's screen is open. Reads m_graphicsInfo->readSince(seq) (a
    // generic byte blob -- see GraphicsCache.h) and decodes any entry whose
    // size matches NoteEventPayload, re-emitting LEPPFBackend::
    // pushExternalNoteEvent() for each, so QML's visuals react to real
    // engine activity from ANY note source, not just this game's own
    // mouse-driven backend.note_on()/note_off(). If m_graphicsInfo is null
    // (GraphicsInfo off, or the active engine's implementation doesn't
    // match), this is a no-op -- never throws/crashes.
    void pollGraphicsEvents();

    // Registered on m_backend as its LocalNoteObserver -- fires for every
    // note QML's mouse click triggers directly (see LEPPFBackend::
    // setLocalNoteObserver()'s comment). Records it in m_recentLocalNotes
    // so pollGraphicsEvents() can recognize the SAME note reappearing in
    // the GraphicsInfo cache a moment later (it will -- the click's noteOn
    // reaches the same wrapped engine) and skip re-announcing it, instead
    // of animating it twice.
    void onLocalNote(const std::string& noteName, bool isOn);

    void openMidiFileDialog(); // wired as LEPPFBackend's loadMidi callback

    std::unique_ptr<LEPPFBackend> m_backend;
    std::unique_ptr<LEPPFPanel> m_panel;
    std::unique_ptr<LEPPFMidiLoader> m_midiLoader;
    std::string m_qmlDir; // folder containing the copied Main.qml (set in init())
    IMusicEngine* m_engine = nullptr; // not owned
    IGraphicsInfo* m_graphicsInfo = nullptr; // not owned -- see setGraphicsInfo()
    uint64_t m_lastGraphicsSeq = 0;
    std::chrono::steady_clock::time_point m_lastTickTime;

    // Short-lived record of notes QML's own mouse clicks JUST triggered
    // directly (via note_on()/note_off(), see onLocalNote()) -- consumed
    // (erased) the moment a matching cache entry is seen and skipped, or
    // dropped once its window expires (an external/DAW note with the same
    // name+edge arriving later is a genuinely separate event, not a dupe).
    // Stays tiny -- click rate is human-scale, entries live milliseconds.
    struct RecentLocalNote {
        std::string name;
        bool isOn;
        std::chrono::steady_clock::time_point expiresAt;
    };
    std::vector<RecentLocalNote> m_recentLocalNotes;
};
