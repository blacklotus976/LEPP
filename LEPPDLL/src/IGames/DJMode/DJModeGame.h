// DJModeGame.h
// The DJ Mode IGame — a standalone live-audio visualizer/analyzer that
// captures whatever the PC is playing (Spotify, YouTube, anything) via
// WASAPI loopback, runs YIN pitch detection + FFT chromagram chord matching
// in real time, and shows the result on screen. Optionally routes each
// detected note to the current engine — but that's OFF by default so it
// doesn't spam the engine with junk while you're just watching.
#pragma once
#include "IGame.h"
#include "IMusicEngine.h"
#include "IChannel.h"
#include "ImGuiPanel.h"
#include <functional>
#include <memory>
#include <string>

class SystemAudioCapture;

class DJModeGame : public IGame {
public:
    DJModeGame();
    ~DJModeGame() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void shutdown() override;
    const char* name() const override { return "DJ Mode"; }
    // Leave the current engine alone — a visualizer doesn't need to force one.
    std::string defaultMusicEngine() const override { return ""; }
    bool hidesOtherScreens() const override { return true; }

    void setActiveEngine(IMusicEngine* engine) { m_engine = engine; }

    // Same NoteSink shape as MidiEditorGame — the host builds this and it
    // already goes through the configured translation layer, mute flag,
    // and m_apiMutex lock exactly like live input does.
    using NoteSink = std::function<void(const std::string&, bool, float, int)>;
    void setNoteSink(NoteSink sink) { m_noteSink = std::move(sink); }

protected:
    bool createScreen() override;
    void destroyScreen() override;

private:
    class Panel;
    std::unique_ptr<Panel>              m_panel;
    std::unique_ptr<SystemAudioCapture> m_capture;
    IMusicEngine*                       m_engine = nullptr;
    NoteSink                            m_noteSink;
    bool                                m_routeToEngine = false;
};