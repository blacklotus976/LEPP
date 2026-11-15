// ComponentRegistry.cpp
// The registration mechanism (Step 6 of the DAW/SDK reorg) plus
// defaultParamsFor()'s apiconfig.json reading. Registering the actual
// built-in components lives in RegisterComponents.cpp (Step 8) -- this file
// no longer needs to #include a single concrete engine/API/input/effect/
// layer header, which is the whole point of the split: this is the part
// that stays fixed forever, RegisterComponents.cpp is the part a future
// plugin loader's registration calls would sit alongside.
#include "ComponentRegistry.h"
#include "PluginLoader.h"

#include "ENGINES_PARAMS.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <algorithm>
#include "AudioApiSettingsStore.h"

namespace ComponentRegistry {

std::map<std::string, std::string> defaultParamsForKey(const std::string& category, const std::string& name);

// ── The registries themselves ───────────────────────────────────────────
// A plain struct (map + insertion-order name list) reused for all five
// categories via a small template -- avoids five near-identical copies of
// "map lookup + names() + register()".
namespace {

template <typename Factory>
struct Registry {
    std::map<std::string, Factory> factories;
    std::vector<std::string> order;

    void reg(const std::string& name, Factory factory) {
        if (factories.find(name) == factories.end()) order.push_back(name);
        factories[name] = std::move(factory);
    }
    void unreg(const std::string& name) {
        if (factories.erase(name)) order.erase(std::remove(order.begin(), order.end(), name), order.end());
    }
    Factory* find(const std::string& name) {
        auto it = factories.find(name);
        return it == factories.end() ? nullptr : &it->second;
    }
};

Registry<MusicEngineFactory>&      musicEngineRegistry()      { static Registry<MusicEngineFactory> r; return r; }
Registry<AudioAPIFactory>&         audioApiRegistry()         { static Registry<AudioAPIFactory> r; return r; }
Registry<InputHandlerFactory>&     inputHandlerRegistry()     { static Registry<InputHandlerFactory> r; return r; }
Registry<SoundEffectFactory>&      soundEffectRegistry()      { static Registry<SoundEffectFactory> r; return r; }
Registry<TranslationLayerFactory>& translationLayerRegistry() { static Registry<TranslationLayerFactory> r; return r; }
Registry<GameFactory>&             gameRegistry()             { static Registry<GameFactory> r; return r; }

} // namespace

void registerMusicEngine(const std::string& name, MusicEngineFactory factory)           { musicEngineRegistry().reg(name, std::move(factory)); }
void registerAudioAPI(const std::string& name, AudioAPIFactory factory)                 { audioApiRegistry().reg(name, std::move(factory)); }
void registerInputHandler(const std::string& name, InputHandlerFactory factory)         { inputHandlerRegistry().reg(name, std::move(factory)); }
void registerSoundEffect(const std::string& name, SoundEffectFactory factory)           { soundEffectRegistry().reg(name, std::move(factory)); }
void registerTranslationLayer(const std::string& name, TranslationLayerFactory factory) { translationLayerRegistry().reg(name, std::move(factory)); }

void unregisterMusicEngine(const std::string& name)      { musicEngineRegistry().unreg(name); }
void unregisterAudioAPI(const std::string& name)         { audioApiRegistry().unreg(name); }
void unregisterInputHandler(const std::string& name)     { inputHandlerRegistry().unreg(name); }
void unregisterSoundEffect(const std::string& name)      { soundEffectRegistry().unreg(name); }
void unregisterTranslationLayer(const std::string& name) { translationLayerRegistry().unreg(name); }

void registerGame(const std::string& name, GameFactory factory) { gameRegistry().reg(name, std::move(factory)); }
void unregisterGame(const std::string& name)                    { gameRegistry().unreg(name); }
const std::vector<std::string>& gameNames()                      { return gameRegistry().order; }
std::unique_ptr<IGame> createGame(const std::string& name) {
    auto* f = gameRegistry().find(name);
    return f ? (*f)() : nullptr;
}

const std::vector<std::string>& translationLayerNames() { return translationLayerRegistry().order; }
std::unique_ptr<ITranslationLayer> createTranslationLayer(const std::string& name) {
    auto* f = translationLayerRegistry().find(name);
    return f ? (*f)() : nullptr;
}

const std::vector<std::string>& musicEngineNames() { return musicEngineRegistry().order; }
const std::vector<std::string>& audioApiNames()    { return audioApiRegistry().order; }
const std::vector<std::string>& inputModeNames()   { return inputHandlerRegistry().order; }
const std::vector<std::string>& soundEffectNames() { return soundEffectRegistry().order; }

std::unique_ptr<IMusicEngine> createMusicEngine(const std::string& name) {
    auto* f = musicEngineRegistry().find(name);
    return f ? (*f)() : nullptr;
}

std::unique_ptr<IAudioAPI> createAudioAPI(const std::string& name) {
    auto* f = audioApiRegistry().find(name);
    return f ? (*f)() : nullptr;
}

std::unique_ptr<IInputHandler> createInputHandler(const std::string& name) {
    auto* f = inputHandlerRegistry().find(name);
    return f ? (*f)() : nullptr;
}

// The amp and EQ were listed as "amp"/"eq" before: saved sessions and scripts
// using the old names still get them.
std::string effectDisplayName(const std::string& name) {
    if (name == "amp") return "Lepp-Amp";
    if (name == "eq")  return "Lepp-Eq";
    return name;
}
std::string effectSettingsKey(const std::string& name) {   // the "<key>_lepp_config.json" / presets name
    if (name == "Lepp-Amp") return "amp";
    if (name == "Lepp-Eq")  return "eq";
    return name;
}

std::unique_ptr<ISoundEffect> createSoundEffect(const std::string& name) {
    auto* f = soundEffectRegistry().find(effectDisplayName(name));
    return f ? (*f)() : nullptr;
}

std::map<std::string, std::string> defaultParamsFor(const std::string& category, const std::string& name) {
    // A DLL-provided entry (display name chosen by the user) with no params
    // of its own falls back to its component's params -- "My Piano" loaded
    // from lepp.dll's SoundFontEngine gets SoundFontEngine's sf2 etc.
    std::map<std::string, std::string> own = defaultParamsForKey(category, name);
    AudioApiSettings::applyTo(category, name, own);
    if (!own.empty()) return own;
    using lepp::plugins::Kind;
    Kind k = category == "MUSIC_ENGINES" ? Kind::MusicEngine
           : category == "AUDIO_DRIVERS" ? Kind::AudioAPI
           : category == "INPUT_MODES"   ? Kind::InputHandler : Kind::SoundEffect;
    std::string component = lepp::plugins::componentNameOf(k, name);
    return component.empty() ? own : defaultParamsForKey(category, component);
}

std::map<std::string, std::string> defaultParamsForKey(const std::string& category, const std::string& name) {
    std::map<std::string, std::string> out;
    std::ifstream f(API_CONFIG_PATH);
    if (!f.is_open()) return out;

    try {
        nlohmann::json cfg;
        f >> cfg;
        if (!cfg.contains(category) || !cfg[category].contains(name)) return out;
        if (!cfg[category][name].contains("params")) return out;
        for (auto& el : cfg[category][name]["params"].items()) {
            out[el.key()] = el.value().is_string() ? el.value().get<std::string>() : el.value().dump();
        }
    } catch (const std::exception& e) {
        std::cerr << "[ComponentRegistry] failed to read apiconfig.json params for "
                   << category << "/" << name << ": " << e.what() << std::endl;
    }
    return out;
}

} // namespace ComponentRegistry
