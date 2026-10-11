// LEPPFBackend.h
// C++ replacement for new_attempt/python_backend.py's PianoBackend(QObject).
// Exposed to QML as the context property "backend" — every `backend.xxx`
// call site already in Main.qml/SKINS/DefaultPianoSkin.qml (copied verbatim
// from new_attempt, keyboard input stripped) is answered here instead of by
// PySide6/Python.
//
// Three responsibilities kept deliberately separate:
//  1. Note I/O: note_on()/note_off() are QML's only path to real sound —
//     they call into whatever NoteSink the owning LEPPFGame wired up (the
//     same "route through the translation layer, not a raw engine pointer"
//     pattern MidiEditorGame::NoteSink already established), and immediately
//     re-emit noteEvent() so every visual listening to it (plugins, skins)
//     reacts to the same click that produced sound — mirrors
//     python_backend.py's _fire_note() exactly.
//  2. Shader codegen: getShaderCode()/writeTempShader()/deleteTempShader()
//     are a line-for-line C++ translation of python_backend.py's dynamic
//     ShaderEffect{} QML-source-string generator.
//  3. MIDI transport: loadMidi()/togglePlayback()/stopPlayback() are thin
//     QML-facing wrappers -- the actual file parsing/scheduling lives in
//     LEPPFMidiLoader (LEPPFGame owns one), reached here only via callbacks
//     LEPPFGame wires in. This class never touches a MIDI file itself.
#pragma once
#include <QObject>
#include <QVariantMap>
#include <QJSValue>
#include <QString>
#include <functional>

class LEPPFBackend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap backendConfig READ backendConfig NOTIFY configUpdatedSignal)
    Q_PROPERTY(bool midiLoaded READ midiLoaded NOTIFY midiLoadedChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(bool muted READ muted NOTIFY mutedChanged)

public:
    explicit LEPPFBackend(QObject* parent = nullptr);

    // Wired by LEPPFGame — routes through the same translation-layer-
    // aware sink every other input source in this app uses, so a QML mouse
    // click is indistinguishable, from the engine's point of view, from a
    // real key press. Signature matches MidiEditorGame::NoteSink.
    using NoteSink = std::function<void(const std::string& noteName, bool isOn, float velocity, int channel)>;
    void setNoteSink(NoteSink sink) { m_noteSink = std::move(sink); }

    // Fires at the TOP of note_on()/note_off() -- i.e. for every note QML's
    // own mouse click just triggered directly -- BEFORE the sink forwards it
    // to the engine. LEPPFGame registers this to remember "I already told
    // QML about this note myself" for a short window, so when that same
    // note reappears in the GraphicsInfo cache (it will: the click's noteOn
    // reaches the SAME wrapped engine GraphicsWireTap taps), pollGraphicsEvents()
    // can recognize it and skip re-announcing it -- one animation per click,
    // not two.
    using LocalNoteObserver = std::function<void(const std::string& noteName, bool isOn)>;
    void setLocalNoteObserver(LocalNoteObserver obs) { m_localNoteObserver = std::move(obs); }

    // MIDI transport callbacks -- see LEPPFMidiLoader. `filePathCallback`
    // shows a native file picker and, on success, loads + starts playback.
    void setLoadMidiCallback(std::function<void()> cb) { m_loadMidiCallback = std::move(cb); }
    void setTogglePlaybackCallback(std::function<void()> cb) { m_togglePlaybackCallback = std::move(cb); }
    void setStopPlaybackCallback(std::function<void()> cb) { m_stopPlaybackCallback = std::move(cb); }

    QVariantMap backendConfig() const;
    bool midiLoaded() const { return m_midiLoaded; }
    bool playing() const { return m_playing; }
    bool muted() const { return m_muted; }

    // Called from C++ only (LEPPFGame's per-frame poll of the active
    // engine's IGraphicsInfo cache -- see LEPPFGame::pollGraphicsEvents()),
    // NOT from QML: re-emits noteEvent() for a note that happened through
    // some OTHER path (keyboard, MIDI-in, MIDI FILE PLAYBACK via
    // LEPPFMidiLoader, the guitar input -- anything routed straight into
    // the active engine without going through this bridge's own
    // note_on()/note_off()). Deliberately does NOT call m_noteSink -- the
    // note already sounded via whatever produced it; this only makes the
    // QML visuals react to it, mirroring what a real mouse click's
    // note_on()/note_off() already does for the sound-and-visual-together
    // case.
    void pushExternalNoteEvent(const QString& noteName, bool isOn) { Q_EMIT noteEvent(noteName, isOn); }

    // Called from C++ (LEPPFGame, once per frame or on state change) to
    // keep the midiLoaded/playing QML properties in sync with
    // LEPPFMidiLoader's real state -- only emits the *Changed signal when
    // the value actually differs, so this is cheap to call every frame.
    void setMidiLoadedState(bool loaded);
    void setPlayingState(bool playing);

public Q_SLOTS:
    // ── Note I/O (the only input path QML has — mouse-triggered) ──────────
    void note_on(const QString& noteName);
    void note_off(const QString& noteName);

    // ── Dynamic shader codegen ──────────────────────────────────────────
    // `params` is taken as a raw QJSValue (the JS object QML passes), NOT
    // QVariantMap -- QVariantMap is backed by QMap, which silently
    // re-sorts keys alphabetically on the C++ side; Python dicts (and JS
    // objects) preserve insertion order. Using QJSValue + QJSValueIterator
    // in the .cpp keeps the generated property/NumberAnimation declaration
    // order byte-identical to what the original Python produced.
    QString getShaderCode(const QString& qsbFilename, QJSValue params);
    QString writeTempShader(const QString& qmlCode);
    void deleteTempShader(const QString& urlStr);

    // ── MIDI transport (see LEPPFMidiLoader for the real logic) ──────────
    void loadMidi() { if (m_loadMidiCallback) m_loadMidiCallback(); }
    void togglePlayback() { if (m_togglePlaybackCallback) m_togglePlaybackCallback(); }
    void stopPlayback() { if (m_stopPlaybackCallback) m_stopPlaybackCallback(); }

    // ── Misc UI hooks Main.qml calls — not part of this port's scope ─────
    void requestSystemStats() {}
    void setDefaultGpu(int) {}
    void showSettings() {}
    void toggleMute();

Q_SIGNALS:
    void noteEvent(const QString& noteName, bool isOn);
    void configUpdatedSignal();
    void midiLoadedChanged();
    void playingChanged();
    void mutedChanged();

private:
    NoteSink m_noteSink;
    LocalNoteObserver m_localNoteObserver;
    std::function<void()> m_loadMidiCallback;
    std::function<void()> m_togglePlaybackCallback;
    std::function<void()> m_stopPlaybackCallback;
    bool m_midiLoaded = false;
    bool m_playing = false;
    bool m_muted = false;

    // Directory the temp .qml shader files are written into/cleaned up from —
    // the LEPPFPanel's qml/ folder (same "next to the app" placement
    // python_backend.py used, so Qt.createComponent()'s relative imports
    // ("import QtQuick 6.5") resolve exactly the same way).
    QString m_qmlBaseDir;
    friend class LEPPFGame;
    friend class LEPPFPanel;
};
