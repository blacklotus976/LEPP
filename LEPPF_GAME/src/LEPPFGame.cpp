// LEPPFGame.cpp
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// SoundFontEngine.h/VoiceManager.h pull in <commdlg.h>, which needs
// <windows.h> (for the CALLBACK macro etc.) already included first -- must
// come after the windows.h include above, not before.
#include "LEPPFGame.h"
#include "LEPPFQmlLog.h"
#include "IMusicEngine.h"
#include "IGraphicsInfo.h"
#include "GraphicsPayloads.h"
#include <QFileDialog>
#include <vector>
#include <iostream>
#include <cstring>
#include <algorithm>

namespace {
// The qml/ folder is deployed next to leppf_game.dll by this game's own
// CMakeLists (POST_BUILD) -- resolved relative to the DLL, never the host
// exe, so the game works from wherever it is loaded.
std::string moduleRelativeQmlDir() {
    return LEPPFPanel::moduleDir() + "\\qml";
}
}

LEPPFGame::LEPPFGame()
    : m_backend(std::make_unique<LEPPFBackend>()),
      m_panel(std::make_unique<LEPPFPanel>()),
      m_midiLoader(std::make_unique<LEPPFMidiLoader>()) {

    // MIDI transport: QML's Play/Stop buttons call backend.loadMidi()/
    // togglePlayback()/stopPlayback() -- wire them to LEPPFMidiLoader, the
    // real C++-side player, per the user's explicit ask (playback logic
    // lives here, not in QML/Python timers).
    m_backend->setLoadMidiCallback([this]() { openMidiFileDialog(); });
    m_backend->setTogglePlaybackCallback([this]() {
        if (m_midiLoader->isPlaying()) m_midiLoader->pause();
        else m_midiLoader->play();
    });
    m_backend->setStopPlaybackCallback([this]() { m_midiLoader->stop(); });

    // See onLocalNote()'s comment -- records every note a QML mouse click
    // triggers directly, so pollGraphicsEvents() can recognize the same
    // note arriving via the GraphicsInfo cache a moment later and skip
    // re-announcing it (one animation per click, not two).
    m_backend->setLocalNoteObserver([this](const std::string& name, bool isOn) {
        onLocalNote(name, isOn);
    });
}

LEPPFGame::~LEPPFGame() { shutdown(); }

bool LEPPFGame::init(const std::map<std::string, std::string>& params) {
    auto it = params.find("qml_dir");
    m_qmlDir = (it != params.end()) ? it->second : moduleRelativeQmlDir();
    return true;
}

void LEPPFGame::shutdown() {
    destroyScreen();
}

void LEPPFGame::setNoteSink(NoteSink sink) {
    // Both the mouse-driven bridge AND MIDI file playback route through the
    // exact same sink -- from the engine's point of view a played-back
    // note is indistinguishable from a real key press or a mouse click.
    m_backend->setNoteSink(sink);
    m_midiLoader->setNoteSink(sink);
}

void LEPPFGame::setActiveEngine(IMusicEngine* engine) {
    m_engine = engine;
}

void LEPPFGame::setGraphicsInfo(IGraphicsInfo* gi) {
    m_graphicsInfo = gi;
    // Start from the CURRENT tip, not 0 -- otherwise the first poll would
    // replay this cache's entire pre-existing history as if it just
    // happened (same "don't replay history on (re)connect" rule
    // createScreen() already applied to the old timestamp-based version).
    m_lastGraphicsSeq = gi ? gi->lastSeq() : 0;
}

void LEPPFGame::openMidiFileDialog() {
    QString path = QFileDialog::getOpenFileName(nullptr, "Load MIDI",
        QString(), "MIDI files (*.mid *.midi)");
    if (path.isEmpty()) return;

    if (m_midiLoader->loadFile(path.toStdString())) {
        m_backend->setMidiLoadedState(true);
        m_midiLoader->play();
        m_backend->setPlayingState(true);
    } else {
        LEPPF_WARN() << "Failed to load MIDI file:" << path;
    }
}

void LEPPFGame::onLocalNote(const std::string& noteName, bool isOn) {
    auto now = std::chrono::steady_clock::now();
    // 300ms is generous slack over "one poll cycle" (pollGraphicsEvents()
    // runs every frame, so normally <16ms until this same note shows up in
    // the cache) -- wide enough to absorb any graphics-thread scheduling
    // jitter, tight enough that a genuinely separate external replay of the
    // same note moments later is never mistaken for this click's echo.
    m_recentLocalNotes.push_back({noteName, isOn, now + std::chrono::milliseconds(300)});
}

void LEPPFGame::pollGraphicsEvents() {
    auto now = std::chrono::steady_clock::now();
    double dt = std::chrono::duration<double>(now - m_lastTickTime).count();
    m_lastTickTime = now;
    m_midiLoader->tick(dt);
    m_backend->setPlayingState(m_midiLoader->isPlaying());

    // Prune expired local-click records every frame regardless of whether
    // GraphicsInfo is even on -- keeps this list from ever growing past a
    // handful of entries.
    m_recentLocalNotes.erase(
        std::remove_if(m_recentLocalNotes.begin(), m_recentLocalNotes.end(),
                        [&](const RecentLocalNote& n) { return n.expiresAt < now; }),
        m_recentLocalNotes.end());

    // m_graphicsInfo comes from IGame::setGraphicsInfo(), which the host's
    // lepp::Runtime keeps current (nullptr while GRAPHICSINFO is off, and
    // cleared BEFORE an old cache is retired) -- the authoritative source,
    // whichever app hosts this game.
    if (!m_graphicsInfo) return;

    const auto* blob = m_graphicsInfo->readSince(m_lastGraphicsSeq);
    if (!blob || !blob->data || blob->totalBytes == 0) return;

    const uint8_t* p = static_cast<const uint8_t*>(blob->data);
    const uint8_t* end = p + blob->totalBytes;
    while (p + 8 + 8 + 4 <= end) {
        uint64_t seq; uint64_t tsUs; uint32_t bytes;
        std::memcpy(&seq, p, 8);      p += 8;
        std::memcpy(&tsUs, p, 8);     p += 8;
        std::memcpy(&bytes, p, 4);    p += 4;
        if (p + bytes > end) break; // malformed tail -- stop rather than read out of bounds
        // Only decode entries shaped like a note event -- both
        // NoteEventsTap and GuitarStringsTap publish this exact layout, so
        // this "just works" for either without knowing which is active.
        // A WaveformTap-bound cache (IdentityForwardEngine) publishes a
        // different-sized payload, which this naturally skips -- there's
        // no discrete note for this visualizer to show for that engine.
        if (bytes == sizeof(NoteEventPayload)) {
            NoteEventPayload note{};
            std::memcpy(&note, p, sizeof(note));
            char name[sizeof(note.name) + 1] = {};
            std::memcpy(name, note.name, sizeof(note.name));
            std::string nameStr(name);
            bool isOn = note.isOn != 0;

            // Was this note+edge just announced directly by a QML mouse
            // click (onLocalNote())? If so, QML already animated it --
            // consume the record and skip re-announcing, instead of
            // firing broadcastNote() a second time for the same click.
            auto it = std::find_if(m_recentLocalNotes.begin(), m_recentLocalNotes.end(),
                [&](const RecentLocalNote& n) { return n.name == nameStr && n.isOn == isOn; });
            if (it != m_recentLocalNotes.end()) {
                m_recentLocalNotes.erase(it);
            } else {
                m_backend->pushExternalNoteEvent(QString::fromLatin1(name), isOn);
            }
        }
        p += bytes;
        (void)tsUs;
    }
    m_lastGraphicsSeq = blob->newestSeq;
}

bool LEPPFGame::createScreen() {
    m_lastTickTime = std::chrono::steady_clock::now();

    bool ok = m_panel->show(QString::fromStdString(m_qmlDir), m_backend.get(),
        [this]() { onScreenClosed(); });
    if (ok) LEPPFPanel::setActiveTickCallback([this]() { pollGraphicsEvents(); });
    return ok;
}

void LEPPFGame::destroyScreen() {
    LEPPFPanel::setActiveTickCallback(nullptr);
    m_midiLoader->stop();
    m_panel->hide();
}
