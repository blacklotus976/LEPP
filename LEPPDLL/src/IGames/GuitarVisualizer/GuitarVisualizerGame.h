// GuitarVisualizerGame.h
// Phase 3 of [[breezy-pondering-eclipse]]: a dedicated IGame for the guitar
// string engine, visualizing live string state rather than porting any
// existing asset -- the QML survey (Phase 2) found zero guitar-related
// content anywhere in new_attempt, so unlike QmlVisualizerGame this is new
// work, not a port.
//
// Scope: this is a PURE, READ-ONLY VISUALIZER reading GuitarStringEngine's
// IGraphicsInfo cache (graphicsStringStates() -- see GuitarStringEngine.h).
// It never calls noteOn()/noteOff() and never triggers the engine in any
// way -- it only draws whatever graphicsStringStates() reports, from
// whatever real input source (GuitarFretboardInputHandler, an IInputHandler
// with its own selectable INPUT MODE, or anything else routed into
// GuitarStringEngine) actually produced that state. This class does not
// duplicate input handling and does not provide any.
//
// The graphics cache is inherently expensive to leave on for an engine
// nobody is looking at (Phase 1's whole point), so this class owns turning
// it on/off automatically: enabled in createScreen(), disabled in
// destroyScreen() -- never left on in the background, matching every other
// "closed screen runs zero code" IVisualizable in this project.
#pragma once
#include "IGame.h"
#include "ImGuiPanel.h"
#include <memory>
#include <string>
#include <functional>

class GuitarStringEngine;

class GuitarVisualizerGame : public IGame {
public:
    GuitarVisualizerGame();
    ~GuitarVisualizerGame() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void shutdown() override;
    const char* name() const override { return "Guitar Visualizer"; }
    std::string defaultMusicEngine() const override { return "GuitarStringEngine"; }
    bool hidesOtherScreens() const override { return true; }

    // Same shape as MidiEditorGame::setActiveEngine -- direct engine access,
    // but ONLY ever used to read graphicsStringStates(); never to call
    // noteOn()/noteOff() (see the class comment above).
    void setActiveEngine(GuitarStringEngine* engine) { m_engine = engine; }
    // Generic IGame wiring (lepp::Runtime::setGame / DLL hosts): accepts
    // whatever engine is active and only attaches if it's a GuitarStringEngine
    // (unwrapping a GraphicsInfo tap first); anything else detaches.
    void setActiveEngine(IMusicEngine* engine) override;

protected:
    bool createScreen() override;
    void destroyScreen() override;

private:
    class Panel;
    std::unique_ptr<Panel> m_panel;
    GuitarStringEngine* m_engine = nullptr; // not owned
};
