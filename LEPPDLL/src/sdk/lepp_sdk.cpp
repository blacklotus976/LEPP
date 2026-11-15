// lepp_sdk.cpp
#include "lepp_sdk.h"
#include "lepp_sdk_internal.h"
#include "ComponentRegistry.h"
#include "LiveAudioBus.h"
#include "ConfigLoader.h"
#include "PluginLoader.h"
#include "lepp_plugin.h"
#include "GraphicsInformations.h"
#include <atomic>
#include <vector>
#include <mutex>
#include <string>
std::vector<std::string> wasapiOutputDevices();   // WasapiAPI.cpp
#include <string>
#include <utility>

// (LeppRuntime itself is defined in lepp_sdk_internal.h.)

namespace {
// The runtime that most recently started a game (lepp_set_game), or null.
// A game DLL reaches the pipeline it is hosted by through lepp_game_host().
std::atomic<LeppRuntime*> g_gameHost{nullptr};

// Every setter below follows this exact shape: call the Runtime method,
// stash whatever it returns as the error (empty = success), return whether
// it succeeded. One helper instead of repeating the pattern ~5 times.
int applyResult(LeppRuntime* rt, std::string err) {
    rt->lastError = std::move(err);
    return rt->lastError.empty() ? 1 : 0;
}
} // namespace

// ── Lifecycle ────────────────────────────────────────────────────────────
LeppRuntime* lepp_runtime_create(void) {
    return new LeppRuntime();
}

void lepp_runtime_destroy(LeppRuntime* rt) {
    LeppRuntime* expected = rt;
    g_gameHost.compare_exchange_strong(expected, nullptr);
    delete rt;
}

void lepp_runtime_flush_pending_destroy(LeppRuntime* rt) {
    if (!rt) return;
    rt->rt.flushPendingDestroy();
}

const char* lepp_last_error(LeppRuntime* rt) {
    static const char* empty = "";
    if (!rt) return empty;
    return rt->lastError.c_str();
}

// ── Discovery ────────────────────────────────────────────────────────────
size_t lepp_music_engine_count(void) { return ComponentRegistry::musicEngineNames().size(); }
const char* lepp_music_engine_name(size_t index) {
    auto& names = ComponentRegistry::musicEngineNames();
    return index < names.size() ? names[index].c_str() : nullptr;
}
size_t lepp_audio_api_count(void) { return ComponentRegistry::audioApiNames().size(); }
const char* lepp_audio_api_name(size_t index) {
    auto& names = ComponentRegistry::audioApiNames();
    return index < names.size() ? names[index].c_str() : nullptr;
}
size_t lepp_input_mode_count(void) { return ComponentRegistry::inputModeNames().size(); }
const char* lepp_input_mode_name(size_t index) {
    auto& names = ComponentRegistry::inputModeNames();
    return index < names.size() ? names[index].c_str() : nullptr;
}
size_t lepp_sound_effect_count(void) { return ComponentRegistry::soundEffectNames().size(); }
const char* lepp_sound_effect_name(size_t index) {
    auto& names = ComponentRegistry::soundEffectNames();
    return index < names.size() ? names[index].c_str() : nullptr;
}
size_t lepp_translation_layer_count(void) { return ComponentRegistry::translationLayerNames().size(); }
const char* lepp_translation_layer_name(size_t index) {
    auto& names = ComponentRegistry::translationLayerNames();
    return index < names.size() ? names[index].c_str() : nullptr;
}

// ── Slot setters ─────────────────────────────────────────────────────────
int lepp_set_audio_api(LeppRuntime* rt, const char* name) {
    if (!rt || !name) return 0;
    return applyResult(rt, rt->rt.setAudioAPI(name));
}
int lepp_set_audio_api_sample_rate(LeppRuntime* rt, int sampleRate) {
    if (!rt) return 0;
    return applyResult(rt, rt->rt.setAudioAPISampleRate(sampleRate));
}
namespace { std::mutex g_outMx; std::vector<std::string> g_outs; thread_local std::string g_outCur; }
int lepp_output_device_count(void) {
    std::lock_guard<std::mutex> lk(g_outMx); g_outs = wasapiOutputDevices(); return (int)g_outs.size();
}
const char* lepp_output_device_name(int index) {
    std::lock_guard<std::mutex> lk(g_outMx);
    return (index >= 0 && index < (int)g_outs.size()) ? g_outs[(size_t)index].c_str() : "";
}
int lepp_set_output_device(LeppRuntime* rt, const char* name) {
    if (!rt) return 0;
    return applyResult(rt, rt->rt.setOutputDevice(name ? name : "default"));
}
const char* lepp_output_device(LeppRuntime* rt) {
    g_outCur = rt ? rt->rt.outputDevice() : "default"; return g_outCur.c_str();
}
int lepp_set_music_engine(LeppRuntime* rt, const char* name) {
    if (!rt || !name) return 0;
    return applyResult(rt, rt->rt.setMusicEngine(name));
}
int lepp_set_input(LeppRuntime* rt, const char* name) {
    if (!rt || !name) return 0;
    return applyResult(rt, rt->rt.setInput(name));
}
int lepp_set_translation_layer(LeppRuntime* rt, const char* name) {
    if (!rt || !name) return 0;
    return applyResult(rt, rt->rt.setLayer(name));
}

// ── Slot queries ─────────────────────────────────────────────────────────
const char* lepp_current_audio_api(LeppRuntime* rt) {
    return rt ? rt->rt.soundApiName().c_str() : "";
}
const char* lepp_current_music_engine(LeppRuntime* rt) {
    return rt ? rt->rt.musicEngineName().c_str() : "";
}
int lepp_current_music_engine_is_vst3(LeppRuntime* rt) {
    return (rt && rt->rt.musicEngineIsVst3()) ? 1 : 0;
}
int lepp_get_sample_rate(LeppRuntime* rt) {
    return (rt && rt->rt.api()) ? rt->rt.api()->getSampleRate() : 0;
}
void lepp_audio_stats(LeppRuntime* rt, float* loadAvg, float* loadPeak, unsigned long long* overruns,
                      unsigned long long* lockMisses, float* limiterDb) {
    float la = 0.0f, lp = 0.0f, db = 0.0f; unsigned long long o = 0, m = 0;
    if (rt && rt->rt.api()) {
        auto& b = rt->rt.api()->bridge();
        la = b.loadAverage(); lp = b.takeLoadPeak(); o = b.overruns(); m = b.lockMisses();
        db = 20.0f * std::log10(std::max(1e-4f, b.takeLimiterGain()));
    }
    if (loadAvg) *loadAvg = la;
    if (loadPeak) *loadPeak = lp;
    if (overruns) *overruns = o;
    if (lockMisses) *lockMisses = m;
    if (limiterDb) *limiterDb = db;
}
int lepp_engine_is_raw_aware(LeppRuntime* rt) {
    if (!rt) return 0;
    IMusicEngine* eng = rt->rt.engine();
    return (eng && eng->isRawAware()) ? 1 : 0;
}

// ── Mute / recording ─────────────────────────────────────────────────────
void lepp_set_muted(LeppRuntime* rt, int muted) {
    if (rt) rt->rt.setMuted(muted != 0);
}
int lepp_is_muted(LeppRuntime* rt) {
    return (rt && rt->rt.muted()) ? 1 : 0;
}
int lepp_start_recording(LeppRuntime* rt) {
    return (rt && rt->rt.startRecording()) ? 1 : 0;
}
int lepp_start_recording_format(LeppRuntime* rt, int format) {
    if (!rt || format < 0 || format > 4) return 0;
    return rt->rt.startRecording((lepp_rec::SampleFormat)format) ? 1 : 0;
}
void lepp_stop_recording(LeppRuntime* rt) {
    if (rt) rt->rt.stopRecording();
}
int lepp_is_recording(LeppRuntime* rt) {
    return (rt && rt->rt.isRecording()) ? 1 : 0;
}

// ── GraphicsInfo ─────────────────────────────────────────────────────────
void lepp_set_graphics_info_enabled(LeppRuntime* rt, int enabled) {
    if (rt) rt->rt.graphicsInfoEnabledRef() = (enabled != 0);
}
int lepp_graphics_info_enabled(LeppRuntime* rt) {
    return (rt && rt->rt.graphicsInfoEnabledRef()) ? 1 : 0;
}
void lepp_set_graphics_info_impl(LeppRuntime* rt, const char* name) {
    if (rt && name) rt->rt.graphicsInfoImplNameRef() = name;
}
const char* lepp_graphics_info_impl(LeppRuntime* rt) {
    return rt ? rt->rt.graphicsInfoImplNameRef().c_str() : "";
}
void lepp_set_graphics_max_kb(LeppRuntime* rt, int kb) {
    if (rt) rt->rt.graphicsMaxKbRef() = kb;
}
int lepp_graphics_max_kb(LeppRuntime* rt) {
    return rt ? rt->rt.graphicsMaxKbRef() : 0;
}
void lepp_set_graphics_max_seconds(LeppRuntime* rt, float seconds) {
    if (rt) rt->rt.graphicsMaxSecondsRef() = seconds;
}
float lepp_graphics_max_seconds(LeppRuntime* rt) {
    return rt ? rt->rt.graphicsMaxSecondsRef() : 0.0f;
}
void lepp_apply_graphics_budgets(LeppRuntime* rt) {
    if (rt) rt->rt.applyGraphicsBudgets();
}

// ── Games ────────────────────────────────────────────────────────────────
size_t lepp_game_count(void) { return ComponentRegistry::gameNames().size(); }
const char* lepp_game_name(size_t index) {
    auto& names = ComponentRegistry::gameNames();
    return index < names.size() ? names[index].c_str() : nullptr;
}
int lepp_set_game(LeppRuntime* rt, const char* name) {
    if (!rt) return 0;
    const bool starting = name && *name && std::string(name) != "None";
    if (starting) g_gameHost.store(rt);        // set BEFORE init(): a game may want the host right away
    const int ok = applyResult(rt, rt->rt.setGame(name ? name : ""));
    if (!starting || (!ok && rt->rt.gameName() == "None")) {
        LeppRuntime* expected = rt;
        g_gameHost.compare_exchange_strong(expected, nullptr);
    }
    return ok;
}
LeppRuntime* lepp_game_host(void) { return g_gameHost.load(); }
const char* lepp_current_input(LeppRuntime* rt) { return rt ? rt->rt.inputName().c_str() : ""; }
const char* lepp_current_game(LeppRuntime* rt) { return rt ? rt->rt.gameName().c_str() : ""; }
void lepp_game_tick(LeppRuntime* rt) { if (rt) rt->rt.tickGame(); }

size_t lepp_graphics_info_impl_count(void) { return gi::implementationNames().size(); }
const char* lepp_graphics_info_impl_name(size_t index) {
    auto& names = gi::implementationNames();
    return index < names.size() ? names[index].c_str() : nullptr;
}

// ── Event plane ──────────────────────────────────────────────────────────
void lepp_note_on(LeppRuntime* rt, const void* anything) {
    if (rt) rt->rt.noteOnRaw(anything);
}
void lepp_note_off(LeppRuntime* rt, const void* anything) {
    if (rt) rt->rt.noteOffRaw(anything);
}
int lepp_note_on_copy(LeppRuntime* rt, const void* data, size_t size) {
    return (rt && rt->rt.noteRawCopy(true, data, size)) ? 1 : 0;
}
int lepp_note_off_copy(LeppRuntime* rt, const void* data, size_t size) {
    return (rt && rt->rt.noteRawCopy(false, data, size)) ? 1 : 0;
}

// ── Audio plane ──────────────────────────────────────────────────────────
void lepp_bus_push(LeppRuntime* /*rt*/, const float* data, size_t n) {
    if (!data || n == 0) return;          // C callers can pass NULL: never dereference it
    LiveAudioBus::instance().push(data, n);
}
size_t lepp_bus_pull(LeppRuntime* /*rt*/, float* out, size_t n) {
    if (!out || n == 0) return 0;
    return LiveAudioBus::instance().pull(out, n);
}
size_t lepp_bus_peek(LeppRuntime* /*rt*/, float* out, size_t n) {
    if (!out || n == 0) return 0;
    return LiveAudioBus::instance().peekLatest(out, n);     // non-consuming: never steals from the audio path
}

// ── Configuration ────────────────────────────────────────────────────────
int lepp_load_configuration(const char* configJsonPath) {
    return (configJsonPath && LoadConfiguration(configJsonPath)) ? 1 : 0;
}

// ── Component DLLs (lepp_plugin.h) ───────────────────────────────────────
int lepp_register_plugin(LeppRuntime* rt, int kind, const char* displayName,
                         const char* dllPath, const char* componentName) {
    if (!displayName || !dllPath || !componentName || kind < 1 || kind > lepp::plugins::kLeppKindCount) {
        if (rt) rt->lastError = "lepp_register_plugin: invalid arguments.";
        return 0;
    }
    std::string err = lepp::plugins::registerComponent((lepp::plugins::Kind)kind, displayName, dllPath, componentName);
    if (rt) rt->lastError = err;
    return err.empty() ? 1 : 0;
}
void lepp_unregister_plugin(int kind, const char* displayName) {
    if (displayName && kind >= 1 && kind <= lepp::plugins::kLeppKindCount)
        lepp::plugins::unregisterComponent((lepp::plugins::Kind)kind, displayName);
}

// ── lepp.dll is itself a component DLL ───────────────────────────────
// Exports lepp_plugin.h's ABI for every BUILT-IN component, so the main DLL
// loads through exactly the same C path as any third-party one. The list is
// snapshotted on first use (built-ins register at static-init time, before
// any caller can reach this); DLL-provided entries are never re-exported.
namespace {
struct BuiltinEntry { int kind; std::string name; };
const std::vector<BuiltinEntry>& builtinEntries() {
    static const std::vector<BuiltinEntry> entries = [] {
        using lepp::plugins::Kind;
        std::vector<BuiltinEntry> v;
        auto add = [&](Kind k, const std::vector<std::string>& names) {
            for (const auto& n : names) if (!lepp::plugins::isPlugin(k, n)) v.push_back({(int)k, n});
        };
        add(Kind::MusicEngine,      ComponentRegistry::musicEngineNames());
        add(Kind::AudioAPI,         ComponentRegistry::audioApiNames());
        add(Kind::InputHandler,     ComponentRegistry::inputModeNames());
        add(Kind::SoundEffect,      ComponentRegistry::soundEffectNames());
        add(Kind::TranslationLayer, ComponentRegistry::translationLayerNames());
        add(Kind::Game,             ComponentRegistry::gameNames());
        for (const auto& n : gi::implementationNames())
            if (n != "None" && !lepp::plugins::isPlugin(Kind::GraphicsInfo, n)) v.push_back({(int)Kind::GraphicsInfo, n});
        return v;
    }();
    return entries;
}
} // namespace

extern "C" LEPP_PLUGIN_EXPORT int lepp_plugin_abi_version(void) { return LEPP_PLUGIN_ABI_VERSION; }
extern "C" LEPP_PLUGIN_EXPORT size_t lepp_plugin_component_count(void) { return builtinEntries().size(); }
extern "C" LEPP_PLUGIN_EXPORT int lepp_plugin_component_kind(size_t i) {
    return i < builtinEntries().size() ? builtinEntries()[i].kind : 0;
}
extern "C" LEPP_PLUGIN_EXPORT const char* lepp_plugin_component_name(size_t i) {
    return i < builtinEntries().size() ? builtinEntries()[i].name.c_str() : "";
}
extern "C" LEPP_PLUGIN_EXPORT void* lepp_plugin_create(size_t i) {
    if (i >= builtinEntries().size()) return nullptr;
    const auto& e = builtinEntries()[i];
    switch ((lepp::plugins::Kind)e.kind) {
        case lepp::plugins::Kind::MusicEngine:      return static_cast<IMusicEngine*>(ComponentRegistry::createMusicEngine(e.name).release());
        case lepp::plugins::Kind::AudioAPI:         return static_cast<IAudioAPI*>(ComponentRegistry::createAudioAPI(e.name).release());
        case lepp::plugins::Kind::InputHandler:     return static_cast<IInputHandler*>(ComponentRegistry::createInputHandler(e.name).release());
        case lepp::plugins::Kind::SoundEffect:      return static_cast<ISoundEffect*>(ComponentRegistry::createSoundEffect(e.name).release());
        case lepp::plugins::Kind::TranslationLayer: return static_cast<ITranslationLayer*>(ComponentRegistry::createTranslationLayer(e.name).release());
        case lepp::plugins::Kind::Game:             return static_cast<IGame*>(ComponentRegistry::createGame(e.name).release());
        case lepp::plugins::Kind::GraphicsInfo:     return static_cast<IGraphicsInfo*>(gi::createImplementation(e.name).release());
    }
    return nullptr;
}
