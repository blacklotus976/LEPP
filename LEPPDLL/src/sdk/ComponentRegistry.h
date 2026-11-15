// ComponentRegistry.h
// Name -> instance factories for the control panel's SELECT dropdowns. Kept
// deliberately independent of GameEngine (which owns its own, much larger,
// sequencer-coupled factory in GameEngine.cpp::init()) so the control panel
// never drags in gameplay/sequencer state it doesn't need. Mirrors the exact
// same built-in name strings GameEngine.cpp's factory recognizes, since both
// read the same src/apiconfig.json.
#pragma once
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <functional>
#include "IMusicEngine.h"
#include "IAudioAPI.h"
#include "IInputHandler.h"
#include "ISoundEffect.h"


#include "ITranslationLayer.h"
#include "IGame.h"



namespace ComponentRegistry {

// ── Registration mechanism (Step 6 of the DAW/SDK reorg) ───────────────────
// Each category (music engine, audio API, input handler, sound effect,
// translation layer) has its own name -> factory map instead of the
// createXxx() functions being a hardcoded if/else chain. The built-in
// components register themselves via static RegisterXxx objects at static-
// init time (see RegisterComponents.cpp, added in Step 8) -- registerXxx()
// below is the one function that mechanism (and, later, a plugin loader)
// actually calls. createXxx()/xxxNames() are now thin lookups over these
// maps; every existing call site is unaffected.
//
// Registration order across translation units is unspecified (static-init
// order isn't guaranteed across files), which is fine: every entry is
// independent, nothing here depends on registering in a particular order,
// and xxxNames() sorts nothing -- it returns insertion order for a single
// TU's own static block, which is the only ordering anything (dropdown
// display order) currently relies on. Re-registering an existing name
// overwrites it, last write wins -- lets a plugin intentionally shadow a
// built-in later, if that's ever wanted.
using MusicEngineFactory      = std::function<std::unique_ptr<IMusicEngine>()>;
using AudioAPIFactory         = std::function<std::unique_ptr<IAudioAPI>()>;
using InputHandlerFactory     = std::function<std::unique_ptr<IInputHandler>()>;
using SoundEffectFactory      = std::function<std::unique_ptr<ISoundEffect>()>;
using TranslationLayerFactory = std::function<std::unique_ptr<ITranslationLayer>()>;
using GameFactory             = std::function<std::unique_ptr<IGame>()>;

void registerMusicEngine(const std::string& name, MusicEngineFactory factory);
void registerAudioAPI(const std::string& name, AudioAPIFactory factory);
void registerInputHandler(const std::string& name, InputHandlerFactory factory);
void registerSoundEffect(const std::string& name, SoundEffectFactory factory);
void registerTranslationLayer(const std::string& name, TranslationLayerFactory factory);

// Removes a name (used by lepp::plugins for DLL-provided entries). No-op if
// absent. Never call while iterating the matching xxxNames() vector.
void unregisterMusicEngine(const std::string& name);
void unregisterAudioAPI(const std::string& name);
void unregisterInputHandler(const std::string& name);
void unregisterSoundEffect(const std::string& name);
void unregisterTranslationLayer(const std::string& name);

// ── Games (IGame) -- built-in games + DLL-provided ones (plugin kind 6) ────
void registerGame(const std::string& name, GameFactory factory);
void unregisterGame(const std::string& name);
const std::vector<std::string>& gameNames();
std::unique_ptr<IGame> createGame(const std::string& name);

const std::vector<std::string>& translationLayerNames();
std::unique_ptr<ITranslationLayer> createTranslationLayer(const std::string& name);


const std::vector<std::string>& musicEngineNames();
const std::vector<std::string>& audioApiNames();
const std::vector<std::string>& inputModeNames();
const std::vector<std::string>& soundEffectNames();

// Returns nullptr if `name` isn't a recognized built-in (e.g. a future
// "Browse DLL..." entry, or a typo). Never throws.
std::unique_ptr<IMusicEngine>  createMusicEngine(const std::string& name);
std::unique_ptr<IAudioAPI>     createAudioAPI(const std::string& name);
std::unique_ptr<IInputHandler> createInputHandler(const std::string& name);
std::unique_ptr<ISoundEffect>  createSoundEffect(const std::string& name);
std::string effectDisplayName(const std::string& name);   // "amp" -> "Lepp-Amp", "eq" -> "Lepp-Eq"
std::string effectSettingsKey(const std::string& name);   // the reverse: settings files keep the old names

// Reads src/apiconfig.json's "params" block for a given category+name
// ("MUSIC_ENGINES"/"AUDIO_DRIVERS"/"INPUT_MODES") and flattens it into the
// string-map convention every init() takes. Empty map (not an error) if the
// config file or the entry isn't found — callers already treat missing keys
// as "use the engine's own default".
// Settings chosen on a component's settings screen (AudioApiSettingsStore.h) win over apiconfig.json.
std::map<std::string, std::string> defaultParamsFor(const std::string& category, const std::string& name);

} // namespace ComponentRegistry
