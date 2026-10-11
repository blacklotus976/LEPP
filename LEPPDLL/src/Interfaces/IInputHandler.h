// IInputHandler.h
#pragma once
#include <string>
#include <functional>
#include <map>
#include <any>
#include <optional>
#include "IVisualizable.h"



class IInputHandler : public IVisualizable{
public:
    virtual ~IInputHandler() = default;

    // Initialise with any custom parameters (e.g. from JSON)
    virtual bool init(const std::map<std::string, std::string>& params) = 0;
    virtual std::any passInfo() const { return {}; } 
    // Start / stop listening for input events
    virtual void start() = 0;
    virtual void stop()  = 0;

    // The engine sets this callback.
    // Arguments:
    //   midiNote   – MIDI note number (21‑108)
    //   isDown     – true = press, false = release
    //   velocity   – 0‑127 (keyboard always sends 127/0, MIDI sends real velocity)
    virtual void setNoteOnCallback(
        std::function<void(int midiNote, bool isDown, int velocity)> cb) = 0;

    // Generic, payload-carrying event channel. Default no-op so existing
    // handlers (keyboard/MIDI) needn't implement it. Rich input modes (e.g. the
    // guitar fretboard) override this and emit a typed struct inside `extra`;
    // the wiring forwards (name, isDown, time, extra) to the engine's std::any
    // noteOn/noteOff overloads. `isDown` selects noteOn vs noteOff.
    virtual void setEventCallback(
        std::function<void(const std::string& name, bool isDown,
                           std::optional<double> timeToNextNote,
                           const std::any& extra)> /*cb*/) {}

    // Block input (used in PC‑Only mode to ignore all user input)
    virtual void setBlocked(bool blocked) = 0;

    // Provide a mapping from physical key strings → MIDI note numbers.
    // Only the keys present in this map will be monitored.
    virtual void setKeyToNoteMap(const std::map<std::string, int>& keyMap) {}

    // ── Raw event path (external/SDK callers) ───────────────────────────────
    // Mirrors setEventCallback() above but for a handler that wants to hand
    // an external/SDK caller its own opaque `const void*` payload instead of
    // the typed (name, isDown, time, extra) shape -- e.g. a future input mode
    // that's itself just forwarding calls made through the SDK's raw event
    // functions. Default no-op: no existing handler needs to implement this.
    virtual void setRawEventCallback(
        std::function<void(const void* /*anything*/)> /*cb*/) {}

    // Cleanup
    virtual void shutdown() = 0;
};