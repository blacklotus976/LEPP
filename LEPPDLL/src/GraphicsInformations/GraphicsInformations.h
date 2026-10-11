// GraphicsInformations.h
// The one call site ControlPanel needs: makeTap() builds a matched
// {GraphicsWireTap, IGraphicsInfo implementation, SpscQueue} bundle for a
// chosen implementation name + the engine it's about to wrap. ControlPanel
// owns the queue and the impl (so it can hand a raw IGraphicsInfo* to
// LEPPFGame and read budgets/cache from the UI); the wire tap goes into the
// engine slot IAudioAPI::initialize() gets.
#pragma once
#include "GraphicsWireTap.h"
#include "IGraphicsInfo.h"
#include "NoteEventsTap.h"
#include "WaveformTap.h"
#include "GuitarStringsTap.h"
#include "SpscQueue.h"
#include "TapRecord.h"
#include <memory>
#include <string>
#include <vector>
#include <functional>

namespace gi {

// Dropdown contents for the GRAPHICSINFO row. "None" means off/unselected --
// never matches any engine, so implMatchesEngine("None", anything) is false.
const std::vector<std::string>& implementationNames();

// ── Extensible implementations (DLL components, lepp_plugin.h kind 7) ──────
// A registered implementation receives every TapRecord (note events + an
// audio preview) from WHATEVER engine is active -- the wire-tap is generic --
// so it matches every engine, unlike the three built-ins which each expect
// one engine family. Registering an existing name replaces it (built-ins
// can't be replaced or removed).
using ImplFactory = std::function<std::unique_ptr<IGraphicsInfo>()>;
bool registerImplementation(const std::string& name, ImplFactory factory);
void unregisterImplementation(const std::string& name);
// Creates a registered implementation, or a built-in by name (nullptr if unknown).
std::unique_ptr<IGraphicsInfo> createImplementation(const std::string& name);

// The one implementation name that actually taps `engineName`, or nullptr
// if none does (e.g. VST3 instruments, engines with no GraphicsInfo support).
const char* defaultImplFor(const std::string& engineName);

// True only when `implChoice` is the implementation actually bound to
// `engineName` -- e.g. picking "Waveform (soundcard / Identity)" while
// SoundFontEngine is active is a mismatch (false), never a crash.
bool implMatchesEngine(const std::string& implChoice, const std::string& engineName);

struct TapBundle {
    std::unique_ptr<GraphicsWireTap>           tap;   // goes into the engine slot
    std::unique_ptr<IGraphicsInfo>             impl;  // owned by ControlPanel; raw-pointer-shared with LEPPFGame
    std::unique_ptr<SpscQueue<TapRecord, 512>> queue; // owned by ControlPanel; outlives tap+impl
    // Set (and tap/impl/queue empty) when the implementation couldn't be
    // created -- e.g. its DLL moved. The caller keeps using the engine bare.
    std::unique_ptr<IMusicEngine>              rejected;
};

// Builds a matched bundle for `implChoice` bound to `engineName`, wrapping
// `inner`. Returns an EMPTY TapBundle (all null) if implChoice doesn't
// match engineName, or inner is null -- callers must check bundle.tap
// before using it; this never partially constructs a mismatched bundle.
TapBundle makeTap(const std::string& implChoice,
                   const std::string& engineName,
                   std::unique_ptr<IMusicEngine> inner);

// Unwraps a GraphicsWireTap to get the real engine underneath, or returns
// `engine` unchanged if it isn't wrapped. Mirrors the old
// unwrapMusicEngine() helper ControlPanel.cpp already had.
IMusicEngine* unwrap(IMusicEngine* engine);

} // namespace gi
