// IGame.h
#pragma once
#include <string>
#include <map>
#include <functional>
#include "IVisualizable.h"

class IMusicEngine;
class IGraphicsInfo;

// A loadable "game mode" — the successor to VisualTest's game-mode screens,
// minus their settings. VisualTest/GameEngine are kept as a standalone demo
// build (LEPP_Demos); IGame is the new control-panel-native equivalent: one
// screen (via IVisualizable — showUI()/hideUI()/toggleUI() all inherited,
// implementors only provide createScreen()/drawCustomUI()), and loading a
// game may hide every other component's screen while it's active.
class IGame : public IVisualizable {
public:
    virtual ~IGame() = default;

    // The "real init" IVisualizable requires (its init(params,bool) wrapper
    // calls this) — no separate declaration needed here, it's already pure
    // virtual on the base: bool init(const std::map<std::string,std::string>&).

    // True if this game wants every other component's screen hidden while
    // it's active. Most games want this; a game with no UI of its own (rare)
    // could return false.
    virtual bool hidesOtherScreens() const { return true; }

    // A game may want specific default components (music engine, input mode,
    // sound API) instead of whatever the base panel currently has selected —
    // return a built-in name to request one, or "" to leave the current
    // selection alone. Design-only for now: no DLL-carried components yet,
    // this is just the shape the control panel's loader will call into.
    virtual std::string defaultMusicEngine() const { return ""; }
    virtual std::string defaultInputMode() const { return ""; }
    virtual std::string defaultSoundAPI() const { return ""; }

    virtual void shutdown() = 0;

    virtual const char* name() const = 0;

    // ── Host wiring (all optional; the defaults ignore them) ────────────────
    // A host (lepp::Runtime::setGame, LEPP Control) calls these right after
    // init() and again whenever the thing they point at changes, so a game
    // written as a DLL gets exactly what the built-in games get:
    //
    // Play through the full pipeline: a note sent here goes through the
    // active translation layer to the engine, indistinguishable from a key
    // press (velocity 0..1).
    using NoteSink = std::function<void(const std::string& noteName, bool isOn, float velocity, int channel)>;
    virtual void setNoteSink(NoteSink) {}
    // The engine currently playing (may be a GraphicsInfo wire-tap around
    // it, or nullptr). Not owned; replaced on every engine swap.
    virtual void setActiveEngine(IMusicEngine*) {}
    // The active GraphicsInfo cache (readSince()/lastSeq()) or nullptr when
    // GRAPHICSINFO is off. Not owned; replaced whenever it's rebuilt.
    virtual void setGraphicsInfo(IGraphicsInfo*) {}
    // Called once per host UI frame on the host's main thread.
    virtual void tick() {}
};
