// LEPPFPanel.h
// The Qt/QML analogue of ImGuiPanel.h's "self-spawned window" contract --
// adjusted for a hard Qt platform constraint discovered while building this
// (confirmed by a real crash, not just docs): QGuiApplication MUST be
// constructed on the process's actual OS main thread. An earlier version of
// this class tried the "own dedicated background thread" design the rest of
// this project's panels use (ImGuiPanel's own-thread-per-window pattern) --
// Qt aborted the process immediately with "QApplication was not created in
// the main() thread." So unlike ImGuiPanel, LEPPFPanel does NOT get its own
// thread: QGuiApplication is constructed lazily, once, on whichever thread
// first calls show() -- which MUST be the same main thread ControlPanel's
// existing ImGui loop already runs on (ControlPanel::draw() is only ever
// called from there) -- and its event loop is pumped cooperatively by that
// same main loop calling LEPPFPanel::pumpEvents() once per frame (a cheap
// QCoreApplication::processEvents() call, a no-op if no LEPPFPanel has been
// shown yet). This still keeps QML fully OFF the audio thread (the actual
// requirement) -- it just shares the UI thread with ImGui instead of getting
// a second one, which is what Qt's own constraint actually allows.
//
// SHOW/HIDE CONTRACT (the user's explicit "must not keep running in the
// background" requirement) is unchanged: show() creates a fresh
// QQmlApplicationEngine and loads Main.qml (root object: ApplicationWindow);
// hide() fully destroys it -- every loaded QML/JS object, every running
// NumberAnimation, the whole scene graph and its GPU resources. What
// survives a hide() is only the idle QGuiApplication/event loop itself
// (zero CPU while idle, nothing QML-related running) -- the same "shared
// infra stays initialized, per-instance state is fully torn down" shape
// ImGuiPanel already uses for GLFW (see ImGuiPanel.h's "GLFW LIFETIME"
// comment -- this is the same precedent, just for Qt instead of GLFW).
//
// WORKING DIRECTORY: Main.qml (copied byte-for-byte from new_attempt) uses
// relative FolderListModel folders like "file:./plugins" -- a "file:" URL
// with a relative path resolves against the PROCESS's current working
// directory, not against Main.qml's own document location. show() sets the
// process CWD to qmlDir before loading, reproducing exactly the launch
// environment the original Python launcher had (its CWD was new_attempt/
// itself). Without this, every FolderListModel silently finds nothing.
//
// THREADING RULE: every method on this class must be called from the same
// thread that will call pumpEvents() -- i.e. the host's main UI thread.
// Nothing here is safe to call from the audio thread, same as every other
// IVisualizable's createScreen()/destroyScreen().
#pragma once
#include <QString>
#include <functional>
#include <memory>
#include <string>

class LEPPFBackend;

class LEPPFPanel {
public:
    LEPPFPanel();
    ~LEPPFPanel();

    // Must be called from the main UI thread. See class comment.
    bool show(const QString& qmlDir, LEPPFBackend* backend, std::function<void()> onClose);
    void hide();
    bool isVisible() const;

    // Call once per frame from the host's main loop (ControlPanelMain.cpp),
    // unconditionally -- cheap no-op if no QGuiApplication exists yet (i.e.
    // no LEPPFPanel has ever been shown). Pumps Qt's event loop (timers,
    // animations, QML property bindings, window repaint) the same way
    // glfwPollEvents()/ImGui's own loop already pumps GLFW's.
    static void pumpEvents();

    // Folder of the module this code lives in (leppf_game.dll): qml/, the Qt
    // runtime and Qt plugins are deployed there, not next to the host exe.
    static std::string moduleDir();

    // The currently-open QML game (only one IGame is ever active at a time
    // -- ControlPanel::setActiveGame() tears down whatever was running
    // before starting a new one) can register a callback here to be polled
    // once per pumpEvents() tick, on the same main thread -- this is how
    // LEPPFGame polls IGraphicsInfo caches for external note events and
    // ticks LEPPFMidiLoader's playback, without needing its own timer/thread.
    // Pass nullptr to clear.
    static void setActiveTickCallback(std::function<void()> cb);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
