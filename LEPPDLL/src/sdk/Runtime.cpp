// Runtime.cpp
#include "Runtime.h"
#include "ComponentLifetime.h"
#include "ComponentRegistry.h"
#include "VST3Browse.h" // ComponentRegistry::createVst3MusicEngine -- declared here, not ComponentRegistry.h
#include "GraphicsInformations.h"
#include "ENGINES_PARAMS.h"
#include "ISoundEffect.h"
#include "LiveAudioBus.h"
#include "AudioApiSettingsStore.h"
#include <iostream>
#include <shlobj.h>
#include <windows.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <ctime>

namespace lepp {

// A component's screen (IVisualizable SHOW window) runs on its own thread and
// calls back into the component every frame. It MUST be closed while the
// component is still fully alive -- retiring/destroying an object with its
// window open is a use-after-free. Every retire path goes through this.
template <typename T>
static void closeScreens(T* component) {
    if (auto* v = dynamic_cast<IVisualizable*>(component)) {
        v->hideUI();
        v->hideChannelUI();
    }
}

Runtime::~Runtime() {
    LeppScreensPaused paused;   // no component screen runs a frame while we swap/destroy (ComponentLifetime.h)
    retireGame();
    if (m_input) { m_input->stop(); closeScreens(m_input.get()); }
    for (auto& g : m_groups) if (g->input) { g->input->stop(); closeScreens(g->input.get()); }
    if (m_layer) closeScreens(m_layer.get());
    // Explicit teardown order (member order would free the graphics queues
    // before the stream that still renders into them stops).
    saveEffectSettings();
    if (m_api) { detachStudio(m_api.get()); closeScreens(m_api.get()); }
    m_api.reset();
    // No stream renders the groups any more: their engines can go.
    for (auto& g : m_groups) for (auto& e : m_effects) if (e.group == g->id) e.raw = nullptr;
    m_groups.clear();
    m_retiredGroups.clear();
    // The effect instances died with the API; flushPendingDestroy() below
    // would otherwise save settings through those pointers (fuzz seeds 8/9/14).
    for (auto& e : m_effects) e.raw = nullptr;
    teardownGraphics();
    flushPendingDestroy();
}

// After a failed engine swap the slot is empty: build the previous engine
// again (same name, or the same VST3 plugin). If that fails too, the slot
// stays empty (silence) and m_musicEngineName says so.
void Runtime::restorePreviousEngine() {
    static thread_local int depth = 0;
    if (depth > 0) return;                     // never recurse into another restore
    ++depth;
    std::string err;
    if (m_musicEngineIsVst3 && !m_vst3EnginePath.empty()) err = setMusicEngineVst3(m_vst3EnginePath, m_vst3EngineClass);
    else if (!m_musicEngineName.empty() && m_musicEngineName != "None") err = setMusicEngine(m_musicEngineName);
    if (!err.empty()) { std::cerr << "[Runtime] could not restore '" << m_musicEngineName << "': " << err << std::endl; m_musicEngineName = "None"; }
    repointGame();
    --depth;
}

Runtime::StashedGraphics Runtime::stashGraphics() {
    if (m_game) m_game->setGraphicsInfo(nullptr);
    StashedGraphics g;
    g.queue = std::move(m_graphicsQueue); g.impl = std::move(m_graphicsImpl);
    g.enabled = m_graphicsInfoEnabled; g.implName = m_graphicsInfoImplName;
    return g;
}

void Runtime::retireStashedGraphics(StashedGraphics& g) {
    // Same safe order as teardownGraphics(): freed later by flushPendingDestroy().
    if (g.impl)  m_retiredGraphicsImpls.push_back(std::move(g.impl));
    if (g.queue) m_retiredGraphicsQueues.push_back(std::move(g.queue));
}

void Runtime::restoreStashedGraphics(StashedGraphics& g) {
    // The new engine (and the tap shim around it) is already gone; its worker
    // and queue are retired the usual way, then the old ones come back.
    teardownGraphics();
    m_graphicsQueue = std::move(g.queue); m_graphicsImpl = std::move(g.impl);
    m_graphicsInfoEnabled = g.enabled; m_graphicsInfoImplName = g.implName;
}

std::unique_ptr<IMusicEngine> Runtime::maybeWrapGraphics(std::unique_ptr<IMusicEngine> engine,
                                                          const std::string& engineName,
                                                          std::string& outMismatchMsg, int forGroup) {
    if (forGroup != m_graphicsGroup) return engine;   // GraphicsInfo taps another group
    bool graphicsOn = m_graphicsInfoEnabled
                   && !m_graphicsInfoImplName.empty()
                   && m_graphicsInfoImplName != "None"
                   && m_graphicsMaxKb > 0
                   && m_graphicsMaxSeconds > 0.0f;
    if (!graphicsOn) return engine;

    if (!gi::implMatchesEngine(m_graphicsInfoImplName, engineName)) {
        outMismatchMsg = "GRAPHICSINFO '" + m_graphicsInfoImplName +
                          "' cannot tap '" + engineName + "'. Turning GRAPHICSINFO off.";
        m_graphicsInfoEnabled = false;
        m_graphicsInfoImplName = "None";
        return engine;
    }

    auto bundle = gi::makeTap(m_graphicsInfoImplName, engineName, std::move(engine));
    if (bundle.rejected) {
        outMismatchMsg = "GRAPHICSINFO '" + m_graphicsInfoImplName +
                         "' could not be created. Turning GRAPHICSINFO off.";
        m_graphicsInfoEnabled = false;
        m_graphicsInfoImplName = "None";
        return std::move(bundle.rejected);   // engine keeps playing, just untapped
    }
    if (!bundle.tap || !bundle.impl || !bundle.queue) {
        // engine was moved into makeTap() above and is gone even on failure
        // (makeTap never partially constructs, but also never hands the
        // inner engine back) -- this is a real "lost the engine" failure.
        outMismatchMsg = "GRAPHICSINFO build failed for '" + engineName + "' -- engine lost.";
        m_graphicsInfoEnabled = false;
        m_graphicsInfoImplName = "None";
        return nullptr;
    }
    bundle.impl->setMaxKB((uint32_t)m_graphicsMaxKb);
    bundle.impl->setMaxSeconds(m_graphicsMaxSeconds);
    // m_graphicsQueue MUST be stored here, not left as `bundle`'s local --
    // both m_graphicsImpl's worker thread and the shim now going into the
    // engine slot hold a raw SpscQueue<TapRecord,512>* into it; letting
    // `bundle` (and its queue member) go out of scope at the end of this
    // function would leave both dangling.
    m_graphicsQueue = std::move(bundle.queue);
    m_graphicsImpl  = std::move(bundle.impl);
    return std::move(bundle.tap); // the shim goes into the slot
}

// Builds audio API `name` with a fresh engine at `rate` (0 = the API's own
// choice) and installs it. A device opened in EXCLUSIVE mode can't be opened a
// second time, so when the new stream is refused while an older API still
// holds the device, the old one (and any retired ones not yet flushed) is
// released and the open retried once; if that fails too, the previous
// API/rate is reopened so the runtime is never left silent by a rate change.
std::string Runtime::installAudioAPI(const std::string& name, int rate) {
    saveEffectSettings();   // the current effect instances are about to be retired
    if (graphicsOnMain()) teardownGraphics();   // a group's tap lives on (groups outlive the API)
    auto attempt = [&](const std::string& apiName, int r, std::unique_ptr<IAudioAPI>& out) -> std::string {
        auto api = ComponentRegistry::createAudioAPI(apiName);
        if (!api) return "Unknown audio API '" + apiName + "'.";
        std::unique_ptr<IMusicEngine> engine = m_musicEngineIsVst3
            ? ComponentRegistry::createVst3MusicEngine(m_vst3EnginePath, m_vst3EngineClass)
            : ComponentRegistry::createMusicEngine(m_musicEngineName);
        if (!engine) return "Failed to create engine for the audio API.";
        std::string mismatchMsg;
        engine = maybeWrapGraphics(std::move(engine), m_musicEngineName, mismatchMsg);
        if (!mismatchMsg.empty()) std::cerr << "[Runtime] " << mismatchMsg << std::endl;
        if (!engine) return "Failed to create engine for the audio API.";

        auto apiParams   = ComponentRegistry::defaultParamsFor("AUDIO_DRIVERS", apiName);
        auto musicParams = m_musicEngineIsVst3
            ? std::map<std::string,std::string>{}
            : ComponentRegistry::defaultParamsFor("MUSIC_ENGINES", m_musicEngineName);
        musicParams["samples_folder"] = SAMPLES_PATH;
        musicParams["sample_rate"]    = std::to_string(r > 0 ? r : SAMPLE_RATE);
        if (r > 0) musicParams["sample_rate_explicit"] = "1";   // beats an API's "follow the device rate"
        if (apiParams.count("buffer_size")) musicParams["buffer_size"] = apiParams.at("buffer_size");
        if (!api->initialize(std::move(engine), apiParams, musicParams))
            return "Audio API '" + apiName + "' failed to initialize" +
                   (r > 0 ? " at " + std::to_string(r) + " Hz" : std::string()) + " — selection rejected.";
        out = std::move(api);
        return "";
    };

    std::unique_ptr<IAudioAPI> api;
    std::string err = attempt(name, rate, api);
    if (!err.empty() && (m_api || !m_retiredApis.empty())) {
        // most likely the old stream still owns the device: let it go, retry
        const std::string prevName = m_soundApiName;
        const int prevRate = m_universalRate;
        const bool hadApi = (m_api != nullptr);
        if (m_api) { detachStudio(m_api.get()); closeScreens(m_api.get()); m_api.reset(); }
        m_retiredApis.clear();
        // Everything borrowed from the old API is gone now: its effect
        // instances and its engine (the game would otherwise keep reading it).
        for (auto& e : m_effects) if (e.group == 0) e.raw = nullptr;
        repointGame();
        err = attempt(name, rate, api);
        if (!err.empty()) {
            std::unique_ptr<IAudioAPI> back;
            if (hadApi && attempt(prevName, prevRate, back).empty()) {
                m_api = std::move(back);
                attachStudio(m_api.get());
                rebuildEffects(); rebuildGroupsForRate(); repointGame(); refreshInputRate();
                return err + " (previous output restored)";
            }
            return err;
        }
    }
    if (!err.empty()) return err;

    // Hand the looper over: detach from the old stream first (it may still
    // be rendering while retired), then attach to the new one.
    if (m_api) { detachStudio(m_api.get()); closeScreens(m_api.get()); m_retiredApis.push_back(std::move(m_api)); }
    m_api = std::move(api);
    rebuildGroupsForRate();   // groups re-built at the new rate BEFORE the new stream mixes them
    attachStudio(m_api.get());
    rebuildEffects();     // the effect chain lives in the Runtime: re-create it in the new API
    repointGame();        // the active game follows the new engine / GraphicsInfo
    refreshInputRate();   // the live-input bus converts to the new output rate
    return "";
}

std::string Runtime::setAudioAPI(const std::string& name) {
    LeppScreensPaused paused;   // no component screen runs a frame while we swap/destroy (ComponentLifetime.h)
    // A chosen universal rate survives API swaps.
    std::string err = installAudioAPI(name, m_universalRate);
    if (err.empty()) m_soundApiName = name;
    return err;
}

std::string Runtime::setAudioAPISampleRate(int sampleRate) {
    LeppScreensPaused paused;   // no component screen runs a frame while we swap/destroy (ComponentLifetime.h)
    // Real audio rates only: engines and effects size buffers from the rate,
    // and some drivers (ASIO) accept any value they are given.
    if (sampleRate < 8000 || sampleRate > 384000)
        return "Invalid sample rate " + std::to_string(sampleRate) + " (supported: 8000..384000 Hz).";
    std::string err = installAudioAPI(m_soundApiName, sampleRate);
    if (err.empty()) m_universalRate = sampleRate;
    return err;
}

std::string Runtime::setMusicEngine(const std::string& name) {
    LeppScreensPaused paused;   // no component screen runs a frame while we swap/destroy (ComponentLifetime.h)
    if (!m_api) {
        std::string err = setAudioAPI("PortAudio"); // matches original "no api yet -> swapAudioAPI(m_soundApiName)" fallback shape
        if (!err.empty()) return err;
    }

    std::unique_ptr<IMusicEngine> engine = ComponentRegistry::createMusicEngine(name);
    if (!engine) return "Unknown engine '" + name + "'.";

    StashedGraphics old = graphicsOnMain() ? stashGraphics() : StashedGraphics{};
    std::string mismatchMsg;
    engine = maybeWrapGraphics(std::move(engine), name, mismatchMsg);
    if (!engine) { if (graphicsOnMain()) restoreStashedGraphics(old); repointGame(); return mismatchMsg.empty() ? ("Engine '" + name + "' failed.") : mismatchMsg; }
    if (!mismatchMsg.empty()) std::cerr << "[Runtime] " << mismatchMsg << std::endl;

    auto musicParams = ComponentRegistry::defaultParamsFor("MUSIC_ENGINES", name);
    musicParams["samples_folder"] = SAMPLES_PATH;
    // the rate the stream ACTUALLY runs at (a device-rate API may not be at SAMPLE_RATE)
    musicParams["sample_rate"]    = std::to_string(m_api->getSampleRate() > 0 ? m_api->getSampleRate() : SAMPLE_RATE);

    if (!m_api->swapEngine(std::move(engine), musicParams)) {
        // The new engine failed and was discarded (the old one had to stop
        // first: two engines never run at once). Rebuild the previous engine.
        retireStashedGraphics(old);
        if (graphicsOnMain()) teardownGraphics();
        const std::string err = "Engine '" + name + "' failed to init — keeping previous.";
        restorePreviousEngine();
        return err;
    }
    retireStashedGraphics(old);
    m_musicEngineIsVst3 = false;
    m_musicEngineName = name;
    repointGame();   // the active game follows the new engine / GraphicsInfo
    return "";
}

std::string Runtime::setMusicEngineVst3(const std::string& path, const LEPP_VST3::PluginClassInfo& classInfo) {
    LeppScreensPaused paused;   // no component screen runs a frame while we swap/destroy (ComponentLifetime.h)
    if (!m_api) {
        std::string err = setAudioAPI("PortAudio");
        if (!err.empty()) return err;
    }

    std::string name = "VST3: " + classInfo.name;

    std::unique_ptr<IMusicEngine> engine = ComponentRegistry::createVst3MusicEngine(path, classInfo);
    if (!engine) return "Failed to load VST3 instrument '" + classInfo.name + "'.";

    StashedGraphics old = graphicsOnMain() ? stashGraphics() : StashedGraphics{};
    std::string mismatchMsg;
    engine = maybeWrapGraphics(std::move(engine), name, mismatchMsg);
    if (!engine) { if (graphicsOnMain()) restoreStashedGraphics(old); repointGame(); return mismatchMsg.empty() ? ("VST3 engine '" + name + "' failed.") : mismatchMsg; }
    if (!mismatchMsg.empty()) std::cerr << "[Runtime] " << mismatchMsg << std::endl;

    if (!m_api->swapEngine(std::move(engine), {})) {
        retireStashedGraphics(old);    // rebuild the previous engine (see setMusicEngine)
        if (graphicsOnMain()) teardownGraphics();
        const std::string err = "VST3 engine '" + name + "' failed to init — keeping previous.";
        restorePreviousEngine();
        return err;
    }
    retireStashedGraphics(old);
    // Only now is this the current engine (an audio-device rebuild recreates it).
    m_musicEngineIsVst3 = true;
    m_vst3EnginePath = path;
    m_vst3EngineClass = classInfo;
    m_musicEngineName = name;
    repointGame();   // the active game follows the new engine / GraphicsInfo
    return "";
}

std::string Runtime::setLayer(const std::string& name) {
    LeppScreensPaused paused;   // no component screen runs a frame while we swap/destroy (ComponentLifetime.h)
    auto newLayer = ComponentRegistry::createTranslationLayer(name);
    if (!newLayer) return "Unknown translation layer '" + name + "'.";
    if (m_layer) { closeScreens(m_layer.get()); m_retiredLayers.push_back(std::move(m_layer)); }
    m_layer = std::move(newLayer);
    m_layerName = name;
    return "";
}

std::string Runtime::setInput(const std::string& name) {
    LeppScreensPaused paused;   // no component screen runs a frame while we swap/destroy (ComponentLifetime.h)
    if (const int g = groupUsingInput(name); g > 0)
        return "Input '" + name + "' already plays engine group " + std::to_string(g + 1) +
               " -- an input can only feed one group.";
    auto newInput = ComponentRegistry::createInputHandler(name);
    if (!newInput) return "Unknown input mode '" + name + "'.";
    auto params = ComponentRegistry::defaultParamsFor("INPUT_MODES", name);
    // Audio-capture inputs resample to the rate the output ACTUALLY runs at
    // (e.g. 48000 when an ASIO / WASAPI device refuses 44100).
    if (m_api) params["engine_sample_rate"] = std::to_string(m_api->getSampleRate());
    if (!newInput->init(params)) {
        return "Input '" + name + "' failed to init — keeping previous.";
    }
    newInput->setNoteOnCallback([this](int midiNote, bool isDown, int vel) {
        InputEvent ev; ev.kind = InputEvent::Kind::MidiNote;
        ev.midiNote = midiNote; ev.isDown = isDown; ev.velocity127 = vel;
        dispatchToEngine(ev);
    });
    newInput->setEventCallback([this](const std::string& n, bool isDown,
                                      std::optional<double> t, const std::any& x) {
        InputEvent ev; ev.kind = InputEvent::Kind::NamedNote;
        ev.name = n; ev.isDown = isDown; ev.timeToNextNote = t; ev.extra = x;
        dispatchToEngine(ev);
    });
    if (m_input) { m_input->stop(); closeScreens(m_input.get()); m_retiredInputs.push_back(std::move(m_input)); }
    m_input = std::move(newInput);
    m_input->start();
    m_inputName = name;
    refreshInputRate();   // the bus converts the input to the output rate
    return "";
}

void Runtime::refreshInputRate() {
    // Live input (any rate) -> LiveAudioBus -> engine at the OUTPUT rate: the bus
    // converts, so a new output rate is one setter, never an input restart.
    if (!m_api) return;
    m_inputEngineRate = m_api->getSampleRate();
    if (m_inputEngineRate > 0) LiveAudioBus::instance().setOutputRate((double)m_inputEngineRate);
}

// ── The hot path ────────────────────────────────────────────────────────
// One virtual call into the layer (a pure function, one array index at
// most), one virtual call into the API. No lock. No atomic. No allocation
// beyond the InputEvent the caller already constructed.
//
// NOTE: the original ControlPanel::dispatchToEngine() reported a
// translation-layer exception via notifyMismatch() (an on-screen popup).
// This runs on whatever thread the input handler's own callback fires on
// (a background OS thread for MIDI/keyboard hooks), and Runtime has no UI
// to reach into from here -- so this now logs to stderr only. ControlPanel
// still gets the equivalent on-screen surface for every OTHER rejection
// path (setAudioAPI/setMusicEngine/etc.'s returned error strings); this is
// the one path that lost its popup in the move.
void Runtime::dispatchToEngine(const InputEvent& ev_in) {
    if (m_muted) return;
    if (!m_api)  return;

    InputEvent ev = ev_in;
    if (m_layer) {
        try { m_layer->transform(ev); }
        catch (const std::exception& e) {
            std::cerr << "[Runtime] Translation layer: " << e.what() << std::endl;
            return;
        }
        catch (...) {
            std::cerr << "[Runtime] Translation layer refused event." << std::endl;
            return;
        }
    }

    const float vel = ev.velocity127 * (1.0f / 127.0f);
    if (ev.isDown) m_api->noteOn (ev.name, vel, ev.channel, ev.timeToNextNote, ev.extra);
    else           m_api->noteOff(ev.name, ev.channel, ev.extra);
}

// ── The raw path ────────────────────────────────────────────────────────
// Straight to whichever engine is active (via api()->getEngine(), same
// accessor engine() uses) -- no IAudioAPI hop, since a raw external call
// has no InputEvent to route through it. transformRaw() runs for its side
// effect only; the same `anything` pointer always reaches the engine.
// Raw path: goes through the bridge (IAudioAPI) like typed events, so it is
// serialized with the audio thread and ordered after any queued typed notes.
// Synchronous: `anything` only has to live for the duration of the call.
void Runtime::noteOnRaw(const void* anything) {
    if (m_muted || !m_api) return;
    if (m_layer) m_layer->transformRaw(anything);
    if (!m_api->noteOnRaw(anything))
        std::cerr << "[Runtime] active engine does not accept raw calls" << std::endl;
}

void Runtime::noteOffRaw(const void* anything) {
    if (m_muted || !m_api) return;
    if (m_layer) m_layer->transformRaw(anything);
    m_api->noteOffRaw(anything);
}

// Copying variant: the bytes are copied into the note-command ring and the
// engine receives a pointer to that copy at the top of the next audio block.
// Never blocks the caller or the audio thread -- but only valid for
// self-contained payloads (no pointers into the caller's memory).
bool Runtime::noteRawCopy(bool isOn, const void* data, size_t size) {
    if (m_muted || !m_api || !data || size == 0) return false;
    IMusicEngine* eng = engine();
    if (!eng || !eng->isRawAware()) return false;
    if (m_layer) m_layer->transformRaw(data);
    m_api->noteRawCopy(isOn, data, size);
    return true;
}

// ── Game slot ────────────────────────────────────────────────────────────
std::string Runtime::setGame(const std::string& name) {
    LeppScreensPaused paused;   // no component screen runs a frame while we swap/destroy (ComponentLifetime.h)
    if (name.empty() || name == "None") {
        retireGame();
        return "";
    }
    auto game = ComponentRegistry::createGame(name);
    if (!game) return "Unknown game '" + name + "'.";
    if (!game->init({})) return "Game '" + name + "' failed to init.";

    retireGame();
    const std::string wanted = game->defaultMusicEngine();
    if (!wanted.empty() && wanted != m_musicEngineName) {
        std::string err = setMusicEngine(wanted);
        if (!err.empty()) std::cerr << "[Runtime] game '" << name << "' wanted engine '" << wanted << "': " << err << std::endl;
    }
    game->setNoteSink([this](const std::string& n, bool on, float vel, int ch) {
        InputEvent ev;
        ev.kind = InputEvent::Kind::NamedNote;
        ev.name = n; ev.isDown = on; ev.channel = ch;
        ev.velocity127 = vel <= 0.0f ? 0 : vel >= 1.0f ? 127 : (int)(vel * 127.0f);
        dispatchToEngine(ev);
    });
    m_game = std::move(game);
    m_gameName = name;
    repointGame();
    m_game->showUI();
    return "";
}

void Runtime::tickGame() {
    if (m_game) m_game->tick();
}

void Runtime::repointGame() {
    if (!m_game) return;
    m_game->setActiveEngine(engine());
    m_game->setGraphicsInfo(m_graphicsImpl.get());
}

void Runtime::retireGame() {
    if (!m_game) return;
    m_game->hideUI();
    m_game->shutdown();
    m_retiredGames.push_back(std::move(m_game));
    m_gameName = "None";
}

void Runtime::teardownGraphics() {
    LeppScreensPaused paused;   // no component screen runs a frame while we swap/destroy (ComponentLifetime.h)
    // Retire, don't destroy: the currently-installed (tapped) engine keeps
    // pushing into m_graphicsQueue from the audio thread until the caller's
    // engine swap / API retirement completes. flushPendingDestroy() frees
    // them later in the safe order: old streams, then the worker (its
    // destructor joins the thread doing the last pop()), then the queue.
    if (m_game) m_game->setGraphicsInfo(nullptr);
    if (m_graphicsImpl)  m_retiredGraphicsImpls.push_back(std::move(m_graphicsImpl));
    if (m_graphicsQueue) m_retiredGraphicsQueues.push_back(std::move(m_graphicsQueue));
}

void Runtime::applyGraphicsBudgets() {
    if (!m_graphicsImpl) return;
    m_graphicsImpl->setMaxKB((uint32_t)m_graphicsMaxKb);
    m_graphicsImpl->setMaxSeconds(m_graphicsMaxSeconds);
}

void Runtime::flushPendingDestroy() {
    {
        const long long now = (long long)GetTickCount64();
        if (now - m_lastEffectSaveMs > 3000) { m_lastEffectSaveMs = now; saveEffectSettings(); }
    }
    // An audio-API settings screen pressed APPLY: rebuild the current API with
    // its new params HERE (the host's thread, between frames), never from the
    // screen's own thread -- that screen belongs to the API being replaced.
    if (AudioApiSettings::takeReapply() && m_api) {
        const bool wasShown = m_api->isUIVisible();
        const std::string err = setAudioAPI(m_soundApiName);
        AudioApiSettings::setStatus(err.empty() ? "Applied." : err);
        if (m_api && wasShown) m_api->showUI();   // reopen the settings on the new instance
    }
    LeppScreensPaused paused;   // no component screen runs a frame while we swap/destroy (ComponentLifetime.h)
    m_retiredGames.clear();
    m_retiredInputs.clear();
    m_retiredApis.clear();              // stops old streams first...
    m_retiredGroups.clear();
    m_retiredLayers.clear();
    m_retiredGraphicsImpls.clear();     // ...then the workers that drain the old taps...
    m_retiredGraphicsQueues.clear();    // ...then the queues themselves
}

// ── Named notes / VST3 by name / graphics re-apply ───────────────────────
void Runtime::noteNamed(const std::string& name, bool isOn, int velocity127, int channel) {
    InputEvent ev;
    ev.kind = InputEvent::Kind::NamedNote;
    ev.name = name;
    ev.isDown = isOn;
    ev.velocity127 = velocity127 < 0 ? 0 : velocity127 > 127 ? 127 : velocity127;
    ev.channel = channel;
    dispatchToEngine(ev);
}

std::string Runtime::setMusicEngineVst3ByName(const std::string& vst3Path, const std::string& className) {
    auto scan = LEPP_VST3::scanAndClassify(vst3Path);
    if (!scan.loaded) return scan.errorMessage.empty() ? ("Could not load " + vst3Path) : scan.errorMessage;
    for (const auto& c : scan.classes)
        if (c.name == className && c.kind == LEPP_VST3::PluginKind::Instrument)
            return setMusicEngineVst3(vst3Path, c);
    return "'" + className + "' is not an instrument in " + vst3Path + ".";
}

std::string Runtime::reapplyGraphics() {
    if (!graphicsOnMain()) {
        EngineGroup* g = findGroup(m_graphicsGroup);
        if (!g) { m_graphicsGroup = 0; return reapplyGraphics(); }
        closeScreens(g->bridge ? g->bridge->getActiveEngine() : nullptr);
        const std::string err = buildGroupEngine(*g, g->engineName);   // re-wrapped (or unwrapped) here
        repointGame();
        return err;
    }
    if (m_musicEngineIsVst3) return setMusicEngineVst3(m_vst3EnginePath, m_vst3EngineClass);
    return setMusicEngine(m_musicEngineName);
}

std::string Runtime::setGraphicsGroup(int id) {
    if (id != 0 && !findGroup(id)) return "No engine group " + std::to_string(id) + ".";
    if (id == m_graphicsGroup) return reapplyGraphics();
    const int prev = m_graphicsGroup;
    // 1. the old source gives the tap back (rebuilt untapped)
    m_graphicsGroup = -1;                       // nobody is tapped while switching
    teardownGraphics();
    if (prev == 0) { if (m_musicEngineIsVst3) setMusicEngineVst3(m_vst3EnginePath, m_vst3EngineClass); else setMusicEngine(m_musicEngineName); }
    else if (EngineGroup* g = findGroup(prev)) { closeScreens(g->bridge ? g->bridge->getActiveEngine() : nullptr); buildGroupEngine(*g, g->engineName); }
    // 2. the new one is rebuilt tapped
    m_graphicsGroup = id;
    return reapplyGraphics();
}

// ── Effect chain ─────────────────────────────────────────────────────────
std::unique_ptr<ISoundEffect> Runtime::createEffect(const EffectEntry& e, std::string& err) const {
    std::unique_ptr<ISoundEffect> fx;
    if (e.vst3Path.empty()) {
        fx = ComponentRegistry::createSoundEffect(e.name);
        if (!fx) { err = "Unknown effect '" + e.name + "'."; return nullptr; }
        // apiconfig.json "SOUND_EFFECTS"/<name>/params (empty when absent, as before)
        auto params = ComponentRegistry::defaultParamsFor("SOUND_EFFECTS", e.name);
        {   // last-used settings win over apiconfig.json
            std::ifstream f(effectConfigPath(e, false));
            if (f.is_open()) {
                try {
                    nlohmann::json j; f >> j;
                    for (auto& el : j.items()) if (el.value().is_string()) params[el.key()] = el.value().get<std::string>();
                } catch (...) {}
            }
        }
        if (!fx->init(params, m_api ? m_api->getSampleRate() : SAMPLE_RATE)) {
            err = "Effect '" + e.name + "' failed to init.";
            return nullptr;
        }
        return fx;
    }
    auto scan = LEPP_VST3::scanAndClassify(e.vst3Path);
    if (!scan.loaded) { err = scan.errorMessage.empty() ? ("Could not load " + e.vst3Path) : scan.errorMessage; return nullptr; }
    for (const auto& c : scan.classes)
        if (c.name == e.name && c.kind == LEPP_VST3::PluginKind::Effect) {
            fx = ComponentRegistry::createVst3SoundEffect(e.vst3Path, c, m_api ? m_api->getSampleRate() : SAMPLE_RATE);
            if (!fx) { err = "VST3 effect '" + e.name + "' failed to load."; return fx; }
            {   // the plugin's last state (its own knobs, presets...)
                std::ifstream f(effectConfigPath(e, false), std::ios::binary);
                if (f.is_open()) {
                    std::string blob((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
                    if (!blob.empty() && fx->loadState(blob))
                        std::cout << "[Runtime] '" << e.name << "': restored last settings" << std::endl;
                }
            }
            return fx;
        }
    err = "'" + e.name + "' is not an effect in " + e.vst3Path + ".";
    return nullptr;
}

size_t Runtime::addEffect(const std::string& name, std::string& err, int group, int channel) {
    LeppScreensPaused paused;
    if (!m_api) { err = "No audio API running."; return 0; }
    EngineGroup* g = group ? findGroup(group) : nullptr;
    if (group && !g) { err = "No engine group " + std::to_string(group) + "."; return 0; }
    EffectEntry e; e.name = name; e.group = group; e.channel = channel;
    auto fx = createEffect(e, err);
    if (!fx) return 0;
    e.id = m_nextEffectId++;
    e.raw = fx.get();
    const std::optional<int> ch = channel >= 0 ? std::optional<int>(channel) : std::nullopt;
    e.stage = g ? g->bridge->addEffectStage(std::move(fx), ch).id : m_api->addEffectStage(std::move(fx), ch);
    m_effects.push_back(e);
    return e.id;
}

size_t Runtime::addEffectVst3(const std::string& vst3Path, const std::string& className, std::string& err, int group, int channel) {
    LeppScreensPaused paused;
    if (!m_api) { err = "No audio API running."; return 0; }
    EngineGroup* g = group ? findGroup(group) : nullptr;
    if (group && !g) { err = "No engine group " + std::to_string(group) + "."; return 0; }
    EffectEntry e; e.name = className; e.vst3Path = vst3Path; e.group = group; e.channel = channel;
    auto fx = createEffect(e, err);
    if (!fx) return 0;
    e.id = m_nextEffectId++;
    e.raw = fx.get();
    const std::optional<int> ch = channel >= 0 ? std::optional<int>(channel) : std::nullopt;
    e.stage = g ? g->bridge->addEffectStage(std::move(fx), ch).id : m_api->addEffectStage(std::move(fx), ch);
    m_effects.push_back(e);
    return e.id;
}

bool Runtime::removeEffect(size_t id) {
    LeppScreensPaused paused;
    for (auto it = m_effects.begin(); it != m_effects.end(); ++it) {
        if (it->id != id) continue;
        saveEffectSettings();
        if (it->stage) {   // closes its screens, then destroys
            if (it->group == 0) { if (m_api) m_api->removeEffectStage(it->stage); }
            else if (EngineGroup* g = findGroup(it->group)) g->bridge->removeEffectStage({it->stage});
        }
        m_effects.erase(it);
        return true;
    }
    return false;
}

ISoundEffect* Runtime::effect(size_t id) const {
    for (const auto& e : m_effects) if (e.id == id) return e.raw;
    return nullptr;
}

std::string Runtime::effectConfigPath(const EffectEntry& e, bool forWrite) const {
    namespace fs = std::filesystem;
    std::string stem, dir;
    const bool vst3 = !e.vst3Path.empty();
    if (vst3) {
        fs::path p(e.vst3Path);
        stem = p.stem().string();                 // "GK Amplification 3 LE"
        dir  = p.parent_path().string();
    } else {
        stem = e.name;                            // "amp", "water", "cabinet"
        static const int anchor = 0;              // any address inside this module
        HMODULE self = nullptr;                   // built-ins live in lepp.dll
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&anchor), &self);
        char buf[MAX_PATH] = {};
        GetModuleFileNameA(self, buf, MAX_PATH);
        dir = fs::path(buf).parent_path().string();
    }
    for (char& c : stem) if (c == ':' || c == '/' || c == '\\' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '_';
    const std::string file = stem + "_lepp_config" + (vst3 ? ".bin" : ".json");
    char appdata[MAX_PATH] = {};
    SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, appdata);
    const fs::path fallback = fs::path(appdata) / "LEPP" / "effects" / file;
    const fs::path primary = fs::path(dir) / file;
    std::error_code ec;
    if (!forWrite) return fs::exists(primary, ec) ? primary.string() : fallback.string();
    {   // writable next to the loadable?  (Program Files usually isn't)
        std::ofstream probe(primary, std::ios::app);
        if (probe.is_open()) return primary.string();
    }
    fs::create_directories(fallback.parent_path(), ec);
    return fallback.string();
}

void Runtime::saveEffectSettings() {
    for (auto& e : m_effects) {
        if (!e.raw) continue;
        std::string blob;
        if (e.vst3Path.empty()) {
            const auto m = e.raw->currentSettings();
            if (m.empty()) continue;
            nlohmann::json j = nlohmann::json::object();
            for (const auto& kv : m) j[kv.first] = kv.second;
            blob = j.dump(2);
        } else if (!e.raw->saveState(blob) || blob.empty()) {
            continue;
        }
        if (blob == e.lastSaved) continue;        // unchanged: no disk write
        const std::string path = effectConfigPath(e, true);
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) continue;
        f.write(blob.data(), (std::streamsize)blob.size());
        if (e.lastSaved.empty()) std::cout << "[Runtime] '" << e.name << "' settings -> " << path << std::endl;
        e.lastSaved = std::move(blob);
    }
}

void Runtime::rebuildEffects() {
    // The previous API (and every effect instance in it) is retired; fill the
    // new one with fresh instances, same order, same ids.
    for (auto& e : m_effects) {
        if (e.group != 0) continue;       // group chains live in the group's own bridge
        std::string err;
        auto fx = m_api ? createEffect(e, err) : nullptr;
        e.raw = fx.get();
        e.stage = fx ? m_api->addEffectStage(std::move(fx), e.channel >= 0 ? std::optional<int>(e.channel) : std::nullopt) : 0;
        if (!e.stage) std::cerr << "[Runtime] effect '" << e.name << "' could not be re-created: " << err << std::endl;
    }
}

// ── Studio pieces (owned here, borrowed by the running API) ──────────────
void Runtime::attachStudio(IAudioAPI* api) {
    if (!api) return;
    api->setLooper(m_looper.get());
    api->setMetronome(m_metronome.get());
    api->setTakePlayer(m_takePlayer.get());
    api->setTakeRecorder(m_takeRec.get());
    pushGroups();
}

void Runtime::detachStudio(IAudioAPI* api) {
    if (!api) return;
    api->setLooper(nullptr);
    api->setMetronome(nullptr);
    api->setTakePlayer(nullptr);
    api->setTakeRecorder(nullptr);
    api->setGroups(nullptr, {});
}

void Runtime::pushGroups() {
    if (!m_api) return;
    m_mainMix->name = m_musicEngineName;
    std::vector<CoreSynthesisBridge::Group> list;
    for (auto& g : m_groups) {
        g->mix->name = g->engineName;
        if (g->bridge) list.push_back({g->bridge.get(), g->mix.get()});
    }
    m_api->setGroups(m_mainMix.get(), list);
}

// ── Takes ────────────────────────────────────────────────────────────────
bool Runtime::startTake(lepp_rec::SampleFormat fmt, int countInBars, bool stems, int overdub) {
    (void)fmt;   // takes are float in RAM; the format is chosen when a track is saved
    if (!m_api || isRecording()) return false;
    pushGroups();
    const int sr = std::max(1, m_api->getSampleRate());
    long long arm = -1;
    if (countInBars > 0) {
        const double bar = m_metronome->framesPerBeat(sr) * std::max(1, m_metronome->beatsPerBar.load());
        // Small lead so the first click is never already behind the stream.
        const long long anchor = m_api->currentFrame() + sr / 20;
        m_metronome->anchorFrame.store(anchor);
        m_metronome->enabled.store(true);
        arm = anchor + (long long)std::llround(bar * countInBars);
    } else {
        arm = m_api->currentFrame() + sr / 50;   // a fixed frame, so playback and capture start together
    }

    auto t = std::make_shared<Take>();
    t->id = m_nextTakeId++;
    {
        std::time_t now = std::time(nullptr);
        std::tm tm{};
        localtime_s(&tm, &now);
        char b[32];
        std::strftime(b, sizeof(b), "%Y%m%d_%H%M%S", &tm);
        t->stamp = b;
    }
    // Every active stream: the mix, then every engine group.
    m_takeRec->mix.start("Mix", sr);
    t->tracks.push_back(m_takeRec->mix.track());
    m_mainMix->ram.start(groupDescription(0), sr);
    t->tracks.push_back(m_mainMix->ram.track());
    if (stems)
        for (auto& g : m_groups) {
            g->mix->ram.start(groupDescription(g->id), sr);
            t->tracks.push_back(g->mix->ram.track());
        }
    // How it was made: written into the log next to every saved track.
    std::string info = std::to_string(sr) + " Hz";
    if (m_metronome->enabled.load())
        info += ", click " + std::to_string((int)std::lround(m_metronome->bpm.load())) + " BPM " +
                std::to_string(m_metronome->beatsPerBar.load()) + "/bar";
    if (countInBars > 0) info += ", count-in " + std::to_string(countInBars) + " bar(s)";
    if (m_looper->state() != lepp_rec::Looper::State::Empty) info += ", looper running (in the mix)";
    if (overdub > 0) arrChanged();   // the arrangement is the base
    const bool base = overdub > 0 && m_takePlayer->hasTracks();
    if (base) info += overdub == 2 ? ", overdub WITH the base in the mix" : ", overdub (base heard, not recorded)";
    t->info = info;

    m_takeRec->armFrame.store(arm);
    if (base) {
        m_takePlayer->intoRecording.store(overdub == 2);
        m_takePlayer->startAt(arm);
    } else {
        m_takePlayer->stop();
        m_takePlayer->intoRecording.store(false);
    }
    m_takeRec->active.store(true, std::memory_order_release);
    m_takes.insert(m_takes.begin(), t);
    m_takeRecording = true;
    return true;
}

void Runtime::stopTake() {
    if (!m_takeRecording) return;
    // Notes are applied at the top of the next audio block: let one more block
    // run so a note released just before STOP still reaches the take's log.
    if (m_api) {
        const long long f0 = m_api->currentFrame();
        for (int i = 0; i < 200 && m_api->currentFrame() == f0; ++i) Sleep(1);
    }
    m_takeRec->active.store(false, std::memory_order_release);
    if (m_api) m_api->syncWithAudio();   // no block is inside a capture after this
    for (auto& g : m_groups) if (g->bridge) g->bridge->syncWithAudio();
    m_takeRec->mix.stop();
    m_mainMix->ram.stop();
    for (auto& g : m_groups) g->mix->ram.stop();
    m_takePlayer->stop();
    m_takePlayer->intoRecording.store(false);
    m_takeRecording = false;
}

long long Runtime::framesUntilTakeStarts() const {
    if (!m_api) return 0;
    if (m_takeRecording) {
        const long long a = m_takeRec->armFrame.load(), now = m_api->currentFrame();
        return a > now ? a - now : 0;
    }
    return m_api->framesUntilTakeStarts();
}

std::string Runtime::groupDescription(int id) const {
    int pos = 1;   // display number: the main engine is group 1, extra groups follow in order
    for (size_t i = 0; i < m_groups.size(); ++i) if (m_groups[i]->id == id) pos = (int)i + 2;
    const std::string in = groupInputName(id);
    return "Group " + std::to_string(pos) + ": " + groupEngineName(id) +
           (in.empty() || in == "None" ? std::string() : " <- " + in);
}

std::shared_ptr<Runtime::Take> Runtime::take(int id) const {
    for (auto& t : m_takes) if (t->id == id) return t;
    return nullptr;
}

bool Runtime::deleteTake(int id) {
    for (auto it = m_takes.begin(); it != m_takes.end(); ++it) {
        if ((*it)->id != id) continue;
        if (m_takeRecording && it == m_takes.begin()) return false;   // the take being recorded
        m_takePlayer->stop();
        m_arr.erase(std::remove_if(m_arr.begin(), m_arr.end(),
                    [&](const std::shared_ptr<lepp_rec::Clip>& c) { return c->takeId == id; }), m_arr.end());
        arrChanged();                  // the player drops its references here (freed on this thread)
        m_takes.erase(it);
        return true;
    }
    return false;
}

namespace {
bool writeWav(const std::string& path, const std::vector<float>& interleaved, int sr, lepp_rec::SampleFormat fmt, std::string& err) {
    drwav w{};
    drwav_data_format f = lepp_rec::makeDrwavFormat(fmt, 2, sr);
    if (!drwav_init_file_write(&w, path.c_str(), &f, nullptr)) { err = "Cannot write " + path; return false; }
    lepp_rec::WavConverter conv(fmt);
    const size_t frames = interleaved.size() / 2;
    const uint64_t done = frames ? conv.write(&w, interleaved.data(), frames, 2) : 0;
    drwav_uninit(&w);
    if (done != frames) { err = "Short write to " + path; return false; }
    return true;
}
std::string withoutWav(std::string p) {
    if (p.size() > 4 && _stricmp(p.c_str() + p.size() - 4, ".wav") == 0) p.resize(p.size() - 4);
    return p;
}
} // namespace

bool Runtime::saveTrack(int takeId, int track, const std::string& path, lepp_rec::SampleFormat fmt, std::string& err) const {
    auto t = take(takeId);
    if (!t || track < 0 || track >= (int)t->tracks.size() || !t->tracks[(size_t)track]) { err = "No such take/track."; return false; }
    const auto& tr = *t->tracks[(size_t)track];
    std::vector<float> data;
    std::vector<lepp_rec::NoteEvent> notes;
    {
        std::lock_guard<std::mutex> lk(tr.m);
        data.resize(tr.frames * 2);
        for (size_t i = 0; i < tr.frames; ++i) { data[2 * i] = tr.sample(i, 0); data[2 * i + 1] = tr.sample(i, 1); }
        notes = tr.notes;
    }
    if (!writeWav(path, data, tr.sampleRate, fmt, err)) return false;
    // The log: what this is, how it was made, and its notes (seconds from the start).
    std::ofstream log(withoutWav(path) + ".txt");
    if (log.is_open()) {
        log << "track:  " << tr.name << "\ntake:   " << t->stamp << " (" << t->info << ")\n"
            << "length: " << (double)tr.frames / tr.sampleRate << " s, " << lepp_rec::formatName(fmt) << "\n";
        if (!notes.empty()) log << "\nnotes (ON/OFF, name, seconds):\n";
        for (const auto& n : notes) log << (n.down ? "ON  " : "OFF ") << n.name << " " << (double)n.frame / tr.sampleRate << "\n";
    }
    return true;
}

bool Runtime::mixdown(const std::vector<MixSel>& sel, const std::string& path, lepp_rec::SampleFormat fmt, std::string& err) const {
    std::vector<float> sum;
    int sr = 0;
    std::string names;
    for (const auto& m : sel) {
        auto t = take(m.take);
        if (!t || m.track < 0 || m.track >= (int)t->tracks.size() || !t->tracks[(size_t)m.track]) continue;
        const auto& tr = *t->tracks[(size_t)m.track];
        std::lock_guard<std::mutex> lk(tr.m);
        if (sr == 0) sr = tr.sampleRate;
        const long long skip = m.offset < 0 ? -m.offset : 0;        // head cut off by a negative offset
        const long long at = std::max<long long>(0, m.offset);
        if ((long long)tr.frames <= skip) continue;
        const size_t need = (size_t)(at + (long long)tr.frames - skip) * 2;
        if (sum.size() < need) sum.resize(need, 0.0f);
        for (long long i = skip; i < (long long)tr.frames; ++i) {
            const size_t o = (size_t)(at + i - skip) * 2;
            sum[o] += tr.sample((size_t)i, 0); sum[o + 1] += tr.sample((size_t)i, 1);
        }
        names += "  " + t->stamp + "  " + tr.name + "  at " + std::to_string((double)m.offset / tr.sampleRate) + " s\n";
    }
    if (sr == 0) { err = "Nothing selected."; return false; }
    float peak = 0.0f;
    for (float v : sum) peak = std::max(peak, std::fabs(v));
    if (!writeWav(path, sum, sr, fmt, err)) return false;
    std::ofstream f(withoutWav(path) + ".txt");
    if (f.is_open()) {
        f << "mixdown of:\n" << names << "peak " << (peak > 0 ? 20.0 * std::log10(peak) : -999.0) << " dBFS";
        if (peak > 1.0f) f << "  (ABOVE full scale: integer formats clip -- lower the levels or save as float)";
        f << "\n";
    }
    return true;
}

bool Runtime::playTracks(const std::vector<std::pair<int, int>>& sel) {
    lepp_rec::TakePlayer::Tracks list;
    for (const auto& [id, idx] : sel) {
        auto t = take(id);
        if (t && idx >= 0 && idx < (int)t->tracks.size() && t->tracks[(size_t)idx] && t->tracks[(size_t)idx]->finished.load())
            list.push_back(t->tracks[(size_t)idx]);
    }
    const bool any = !list.empty();
    m_takePlayer->setTracks(std::move(list));
    return any;
}

// ── Arrangement ──────────────────────────────────────────────────────────
lepp_rec::Clip* Runtime::clip(int id) const {
    for (auto& c : m_arr) if (c->id == id) return c.get();
    return nullptr;
}

int Runtime::arrAddTrack(int takeId, int track, std::string& err) {
    auto t = take(takeId);
    if (!t || track < 0 || track >= (int)t->tracks.size() || !t->tracks[(size_t)track]) { err = "No such take/track."; return 0; }
    if (!t->tracks[(size_t)track]->finished.load()) { err = "That take is still recording."; return 0; }
    auto c = std::make_shared<lepp_rec::Clip>();
    c->id = m_nextClipId++;
    c->takeId = takeId;
    c->trackIndex = track;
    c->track = t->tracks[(size_t)track];
    m_arr.push_back(c);
    arrChanged();
    return c->id;
}

int Runtime::arrImportWav(const std::string& path, std::string& err) {
    const int sr = m_api ? m_api->getSampleRate() : SAMPLE_RATE;
    auto tr = lepp_rec::loadWavTrack(path, sr, err);
    if (!tr) return 0;
    tr->sourcePath = path;
    tr->name = std::filesystem::path(path).stem().string();
    auto t = std::make_shared<Take>();
    t->id = m_nextTakeId++;
    t->stamp = "loaded";
    t->info = "loaded from " + path;
    t->tracks.push_back(tr);
    m_takes.insert(m_takes.begin(), t);
    return arrAddTrack(t->id, 0, err);
}

bool Runtime::arrRemove(int clipId) {
    const size_t before = m_arr.size();
    m_arr.erase(std::remove_if(m_arr.begin(), m_arr.end(),
                [&](const std::shared_ptr<lepp_rec::Clip>& c) { return c->id == clipId; }), m_arr.end());
    if (m_arr.size() == before) return false;
    arrChanged();
    return true;
}

void Runtime::arrPlay() {
    if (isRecording()) return;
    arrChanged();
    m_takePlayer->intoRecording.store(false);
    m_takePlayer->play();
}

size_t Runtime::takesMemoryBytes() const {
    size_t b = 0;
    for (auto& t : m_takes)
        for (auto& tr : t->tracks)
            if (tr) { std::lock_guard<std::mutex> lk(tr->m); b += tr->bytes(); }
    return b;
}

// ── Engine groups ────────────────────────────────────────────────────────
Runtime::EngineGroup* Runtime::findGroup(int id) const {
    for (auto& g : m_groups) if (g->id == id) return g.get();
    return nullptr;
}

std::map<std::string, std::string> Runtime::engineParams(const std::string& engineName, int rate) const {
    auto params = ComponentRegistry::defaultParamsFor("MUSIC_ENGINES", engineName);
    params["samples_folder"] = SAMPLES_PATH;
    params["sample_rate"]    = std::to_string(rate > 0 ? rate : SAMPLE_RATE);
    params["sample_rate_explicit"] = "1";
    return params;
}

std::string Runtime::buildGroupEngine(EngineGroup& g, const std::string& engineName) {
    auto engine = ComponentRegistry::createMusicEngine(engineName);
    if (!engine) return "Unknown engine '" + engineName + "'.";
    if (g.id == m_graphicsGroup && m_graphicsInfoEnabled) {
        // This group feeds GraphicsInfo: a fresh tap (the old one is retired,
        // still alive until the old engine is gone -- flushPendingDestroy()).
        teardownGraphics();
        std::string msg;
        engine = maybeWrapGraphics(std::move(engine), engineName, msg, g.id);
        if (!msg.empty()) std::cerr << "[Runtime] " << msg << std::endl;
        if (!engine) return "Engine '" + engineName + "' failed (GraphicsInfo).";
    }
    const int rate = m_api ? m_api->getSampleRate() : SAMPLE_RATE;
    if (!g.bridge) {
        auto bridge = std::make_unique<CoreSynthesisBridge>();
        if (!bridge->init(std::move(engine), engineParams(engineName, rate)))
            return "Engine '" + engineName + "' failed to init.";
        bridge->setOwnMix(g.mix.get());   // its notes go into its own take track
        g.bridge = std::move(bridge);
    } else if (!g.bridge->swapEngine(std::move(engine), engineParams(engineName, rate))) {
        // Put the previous one back, like the main slot does.
        if (auto back = ComponentRegistry::createMusicEngine(g.engineName))
            g.bridge->swapEngine(std::move(back), engineParams(g.engineName, rate));
        return "Engine '" + engineName + "' failed to init — keeping previous.";
    }
    g.engineName = engineName;
    g.rate = rate;
    return "";
}

void Runtime::dispatchToGroup(EngineGroup& g, const InputEvent& ev_in) {
    if (!g.bridge) return;
    InputEvent ev = ev_in;
    if (g.layer) {   // this group's own translation layer
        try { g.layer->transform(ev); }
        catch (...) { return; }
    }
    const float vel = ev.velocity127 * (1.0f / 127.0f);
    if (ev.isDown) g.bridge->noteOn (ev.name, vel, ev.channel, ev.timeToNextNote, ev.extra);
    else           g.bridge->noteOff(ev.name, ev.channel, ev.extra);
}

std::string Runtime::buildGroupInput(EngineGroup& g, const std::string& inputName) {
    if (inputName.empty() || inputName == "None") {
        if (g.input) { g.input->stop(); closeScreens(g.input.get()); m_retiredInputs.push_back(std::move(g.input)); }
        g.inputName = "None";
        return "";
    }
    const int owner = groupUsingInput(inputName);
    if (owner >= 0 && owner != g.id)
        return "Input '" + inputName + "' already plays " + (owner == 0 ? std::string("the main engine") : "engine group " + std::to_string(owner + 1)) +
               " -- an input can only feed one group.";
    auto in = ComponentRegistry::createInputHandler(inputName);
    if (!in) return "Unknown input mode '" + inputName + "'.";
    auto params = ComponentRegistry::defaultParamsFor("INPUT_MODES", inputName);
    if (m_api) params["engine_sample_rate"] = std::to_string(m_api->getSampleRate());
    if (!in->init(params)) return "Input '" + inputName + "' failed to init.";
    EngineGroup* gp = &g;   // stable: groups are heap objects, retired (not freed) with their input stopped first
    in->setNoteOnCallback([this, gp](int midiNote, bool isDown, int vel) {
        InputEvent ev; ev.kind = InputEvent::Kind::MidiNote;
        ev.midiNote = midiNote; ev.isDown = isDown; ev.velocity127 = vel;
        dispatchToGroup(*gp, ev);
    });
    in->setEventCallback([this, gp](const std::string& n, bool isDown, std::optional<double> t, const std::any& x) {
        InputEvent ev; ev.kind = InputEvent::Kind::NamedNote;
        ev.name = n; ev.isDown = isDown; ev.timeToNextNote = t; ev.extra = x;
        dispatchToGroup(*gp, ev);
    });
    if (g.input) { g.input->stop(); closeScreens(g.input.get()); m_retiredInputs.push_back(std::move(g.input)); }
    g.input = std::move(in);
    g.input->start();
    g.inputName = inputName;
    return "";
}

int Runtime::addGroup(const std::string& engineName, const std::string& inputName, std::string& err) {
    LeppScreensPaused paused;
    if (!m_api) { err = "No audio API running."; return 0; }
    if (!inputName.empty() && inputName != "None") {
        const int owner = groupUsingInput(inputName);
        if (owner >= 0) {
            err = "Input '" + inputName + "' already plays " + (owner == 0 ? std::string("the main engine") : "engine group " + std::to_string(owner + 1)) +
                  " -- pick another input for the new group.";
            return 0;
        }
    }
    auto g = std::make_unique<EngineGroup>();
    g->id = m_nextGroupId++;
    err = buildGroupEngine(*g, engineName);
    if (!err.empty()) return 0;
    err = buildGroupInput(*g, inputName);
    if (!err.empty()) { closeScreens(g->bridge->getActiveEngine()); return 0; }
    const int id = g->id;
    m_groups.push_back(std::move(g));
    pushGroups();
    return id;
}

bool Runtime::removeGroup(int id) {
    LeppScreensPaused paused;
    for (auto it = m_groups.begin(); it != m_groups.end(); ++it) {
        if ((*it)->id != id) continue;
        EngineGroup& g = **it;
        if (g.input) { g.input->stop(); closeScreens(g.input.get()); }
        if (g.layer) closeScreens(g.layer.get());
        if (m_graphicsGroup == id) {   // it fed GraphicsInfo: switch it off (the retired tap outlives its engine)
            if (m_game) m_game->setGraphicsInfo(nullptr);
            m_graphicsInfoEnabled = false;
            m_graphicsGroup = 0;
            teardownGraphics();
        }
        // Its effects: settings saved, then forgotten (they die with the bridge).
        saveEffectSettings();
        m_effects.erase(std::remove_if(m_effects.begin(), m_effects.end(),
                        [&](const EffectEntry& e) { return e.group == id; }), m_effects.end());
        auto keep = std::move(*it);
        m_groups.erase(it);
        pushGroups();   // the stream stops rendering it before it is retired
        if (keep->bridge) closeScreens(keep->bridge->getActiveEngine());
        m_retiredGroups.push_back(std::move(keep));
        return true;
    }
    return false;
}

std::string Runtime::setGroupEngine(int id, const std::string& engineName) {
    LeppScreensPaused paused;
    EngineGroup* g = findGroup(id);
    if (!g) return "No engine group " + std::to_string(id) + ".";
    closeScreens(g->bridge ? g->bridge->getActiveEngine() : nullptr);
    std::string err = buildGroupEngine(*g, engineName);
    pushGroups();   // stem name follows the engine
    return err;
}

std::string Runtime::setGroupInput(int id, const std::string& inputName) {
    LeppScreensPaused paused;
    EngineGroup* g = findGroup(id);
    if (!g) return "No engine group " + std::to_string(id) + ".";
    return buildGroupInput(*g, inputName);
}

std::string Runtime::setGroupLayer(int id, const std::string& name) {
    if (id == 0) { std::string err = setLayer(name); return err; }
    LeppScreensPaused paused;
    EngineGroup* g = findGroup(id);
    if (!g) return "No engine group " + std::to_string(id) + ".";
    std::unique_ptr<ITranslationLayer> l;
    if (!name.empty() && name != "None") {
        l = ComponentRegistry::createTranslationLayer(name);
        if (!l) return "Unknown translation layer '" + name + "'.";
    }
    // The input thread may be inside transform() on the old one: retire it, freed later.
    if (g->layer) { closeScreens(g->layer.get()); m_retiredLayers.push_back(std::move(g->layer)); }
    g->layer = std::move(l);
    g->layerName = g->layer ? name : "None";
    return "";
}
std::string Runtime::groupLayerName(int id) const {
    if (id == 0) return m_layerName.empty() ? std::string("None") : m_layerName;
    EngineGroup* g = findGroup(id); return g ? g->layerName : std::string();
}
ITranslationLayer* Runtime::groupLayer(int id) const {
    if (id == 0) return m_layer.get();
    EngineGroup* g = findGroup(id); return g ? g->layer.get() : nullptr;
}
bool Runtime::groupCanSplitChannels(int id) const {
    IMusicEngine* e = groupEngine(id);
    return e && e->canRenderChannels();
}

std::vector<int> Runtime::groupIds() const {
    std::vector<int> ids;
    for (auto& g : m_groups) ids.push_back(g->id);
    return ids;
}
std::string Runtime::groupEngineName(int id) const {
    if (id == 0) return m_musicEngineName;
    EngineGroup* g = findGroup(id); return g ? g->engineName : std::string();
}
std::string Runtime::groupInputName(int id) const {
    if (id == 0) return m_inputName;
    EngineGroup* g = findGroup(id); return g ? g->inputName : std::string();
}
IMusicEngine* Runtime::groupEngine(int id) const {
    if (id == 0) return engine();
    EngineGroup* g = findGroup(id); return (g && g->bridge) ? g->bridge->getActiveEngine() : nullptr;
}
IInputHandler* Runtime::groupInput(int id) const {
    if (id == 0) return m_input.get();
    EngineGroup* g = findGroup(id); return g ? g->input.get() : nullptr;
}
lepp_rec::GroupMix* Runtime::groupMix(int id) const {
    if (id == 0) return m_mainMix.get();
    EngineGroup* g = findGroup(id); return g ? g->mix.get() : nullptr;
}
int Runtime::groupUsingInput(const std::string& inputName) const {
    if (inputName.empty() || inputName == "None") return -1;
    if (m_input && m_inputName == inputName) return 0;
    for (auto& g : m_groups) if (g->input && g->inputName == inputName) return g->id;
    return -1;
}

void Runtime::rebuildGroupsForRate() {
    if (!m_api) return;
    const int rate = m_api->getSampleRate();
    for (auto& g : m_groups) {
        if (g->rate == rate) continue;
        // Engines and effects size their state from the rate: rebuild both.
        saveEffectSettings();
        for (auto& e : m_effects) if (e.group == g->id && e.stage) { g->bridge->removeEffectStage({e.stage}); e.raw = nullptr; e.stage = 0; }
        const std::string err = buildGroupEngine(*g, g->engineName);
        if (!err.empty()) std::cerr << "[Runtime] group " << g->id << ": " << err << std::endl;
        g->rate = rate;
        for (auto& e : m_effects) {
            if (e.group != g->id) continue;
            std::string ferr;
            auto fx = createEffect(e, ferr);
            e.raw = fx.get();
            e.stage = fx ? g->bridge->addEffectStage(std::move(fx), e.channel >= 0 ? std::optional<int>(e.channel) : std::nullopt).id : 0;
        }
    }
}

} // namespace lepp
