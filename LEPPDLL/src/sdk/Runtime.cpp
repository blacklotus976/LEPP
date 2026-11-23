// Runtime.cpp
#include "AudioFile.h"
#include "MidiDeck.h"
#include <climits>
#include "RtLog.h"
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
#include <array>
#include <atomic>
#include <optional>
#include <set>
#include <thread>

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

// What a game can reach through IGameHost.
class Runtime::GameHostImpl : public IGameHost {
public:
    explicit GameHostImpl(Runtime& r) : rt(r) {}
    void noteToGroup(int group, const std::string& name, bool on, float vel, int ch) override {
        InputEvent ev;
        ev.kind = InputEvent::Kind::NamedNote;
        ev.name = name; ev.isDown = on; ev.channel = ch;
        ev.velocity127 = vel <= 0.0f ? 0 : vel >= 1.0f ? 127 : (int)(vel * 127.0f);
        if (group == 0) { rt.dispatchToEngine(ev); return; }
        std::lock_guard<std::mutex> lk(rt.m_groupListMutex);
        if (EngineGroup* g = rt.findGroup(group)) rt.dispatchToGroup(*g, ev);
    }
    std::vector<GameRoute> routes() override {
        std::vector<GameRoute> out;
        const auto one = [&](int id, const std::string& name, IMusicEngine* e) {
            GameRoute r; r.group = id; r.engine = name;
            auto* ch = dynamic_cast<IChannel*>(e);
            r.channels = ch ? std::max(1, ch->getChannelCount()) : 1;
            if (e) { r.status = e->statusNote(); r.maxRate = e->maxSampleRate(); r.fixedRate = e->fixedSampleRate(); }
            out.push_back(std::move(r));
        };
        one(0, rt.m_musicEngineName, rt.engine());
        for (const auto& g : rt.m_groups) one(g->id, g->engineName, g->bridge ? g->bridge->getActiveEngine() : nullptr);
        return out;
    }
    std::vector<std::string> engineNames() override { return ComponentRegistry::musicEngineNames(); }
    int addEngineGroup(const std::string& engine, std::string& err) override { return rt.addGroup(engine, "None", err); }
    std::string setGroupEngine(int group, const std::string& engine) override {
        return group == 0 ? rt.setMusicEngine(engine) : rt.setGroupEngine(group, engine);
    }
    IChannel* channelsOf(int group) {
        if (group == 0) return dynamic_cast<IChannel*>(rt.engine());
        EngineGroup* g = rt.findGroup(group);
        return g && g->bridge ? dynamic_cast<IChannel*>(g->bridge->getActiveEngine()) : nullptr;
    }
    void setChannelPreset(int group, int channel, int preset) override { if (auto* c = channelsOf(group)) c->setChannelPreset(channel, preset); }
    void setChannelVolume(int group, int channel, float v) override { if (auto* c = channelsOf(group)) c->setChannelVolume(channel, v); }
    void showEngineScreen(int group) override {
        IMusicEngine* e = rt.engine();
        if (group != 0) { EngineGroup* g = rt.findGroup(group); e = g && g->bridge ? g->bridge->getActiveEngine() : nullptr; }
        if (auto* v = dynamic_cast<IVisualizable*>(e)) v->showUI();
    }
    // ── Offline render ──────────────────────────────────────────────────────
    // Private copies of the engines in use, each with its own copy of its effect chain and
    // fader, mixed by the same code as live. Notes are applied at exact sample positions and
    // the output goes to a file, so it runs as fast as the machine can and makes no sound.
    ~GameHostImpl() override { off.cancel = true; if (off.worker.joinable()) off.worker.join(); }
    bool startOfflineRender(const std::string& jobPath) override {
        if (off.state == 1) return false;
        if (off.worker.joinable()) off.worker.join();
        // Read on this (the host's) thread: the worker never touches anything live.
        rt.saveEffectSettings();
        Snapshot snap;
        const auto copyStrip = [&](int id, const std::string& name, IMusicEngine* live, lepp_rec::GroupMix* mix) {
            Strip st; st.id = id; st.engine = name; st.vst3 = id == 0 && rt.m_musicEngineIsVst3;
            st.gain = mix->gain.load(); st.pan = mix->pan.load(); st.mute = mix->mute.load(); st.solo = mix->solo.load();
            if (auto* ch = dynamic_cast<IChannel*>(live))
                for (int k = 0; k < ch->getChannelCount(); ++k) st.chans.push_back({ ch->getChannelPreset(k), ch->getChannelVolume(k), ch->getChannelPan(k), ch->getChannelMute(k) });
            snap.strips.push_back(std::move(st));
        };
        copyStrip(0, rt.m_musicEngineName, rt.engine(), rt.m_mainMix.get());
        for (const auto& grp : rt.m_groups) copyStrip(grp->id, grp->engineName, grp->bridge ? grp->bridge->getActiveEngine() : nullptr, grp->mix.get());
        snap.effects = rt.m_effects;
        off.cancel = false; off.progress = 0.f; off.error.clear(); off.state = 1;
        off.worker = std::thread([this, jobPath, snap = std::move(snap)] { renderWorker(jobPath, snap); });
        return true;
    }
    int offlineState(float& progress, std::string& error) override {
        progress = off.progress.load();
        const int st = off.state.load();
        if (st == 3) error = off.error;
        return st;
    }
    void cancelOfflineRender() override { off.cancel = true; }
private:
    struct ChanState { int preset; float volume, pan; bool mute; };
    struct Strip { int id = 0; std::string engine; bool vst3 = false; float gain = 1, pan = 0; bool mute = false, solo = false; std::vector<ChanState> chans; };
    struct Snapshot { std::vector<Strip> strips; std::vector<Runtime::EffectEntry> effects; };
    struct Off { std::thread worker; std::atomic<int> state{0}; std::atomic<float> progress{0.f}; std::atomic<bool> cancel{false}; std::string error; } off;
    void renderWorker(const std::string& jobPath, const Snapshot& snap) {
        const auto fail = [&](const std::string& e) { off.error = e; off.state = 3; };
        std::ifstream job(std::filesystem::u8path(jobPath));
        if (!job) return fail("Could not read the render job.");
        struct Ev { double sec; int group, channel, pitch; float vel; };
        std::vector<Ev> evs; std::vector<std::array<int, 3>> presets; std::vector<std::pair<std::array<int, 2>, float>> volumes;
        int rate = 48000; double endSec = 0.0; std::string word;
        while (job >> word) {
            if (word == "rate") job >> rate;
            else if (word == "end") job >> endSec;
            else if (word == "preset") { int a, b, c; job >> a >> b >> c; presets.push_back({ a, b, c }); }
            else if (word == "note") { Ev e; job >> e.sec >> e.group >> e.channel >> e.pitch >> e.vel; evs.push_back(e); }
        }
        job.close();
        std::set<int> used = { 0 };
        for (const Ev& e : evs) used.insert(e.group);
        struct Built { int id; std::unique_ptr<CoreSynthesisBridge> bridge; std::unique_ptr<lepp_rec::GroupMix> mix; };
        std::vector<Built> built;
        for (const Strip& st : snap.strips) {
            if (!used.count(st.id)) continue;
            auto engine = st.vst3 ? ComponentRegistry::createVst3MusicEngine(rt.m_vst3EnginePath, rt.m_vst3EngineClass) : ComponentRegistry::createMusicEngine(st.engine);
            if (!engine) return fail("Could not create the engine " + st.engine + ".");
            IMusicEngine* raw = engine.get();
            Built b; b.id = st.id; b.bridge = std::make_unique<CoreSynthesisBridge>(); b.mix = std::make_unique<lepp_rec::GroupMix>();
            if (!b.bridge->init(std::move(engine), rt.engineParams(st.engine, rate))) return fail("The engine " + st.engine + " would not start at " + std::to_string(rate) + " Hz.");
            b.mix->gain = st.gain; b.mix->pan = st.pan; b.mix->mute = st.mute; b.mix->solo = st.solo;
            // Its channels as they are live, then the sounds the song asks for.
            if (auto* ch = dynamic_cast<IChannel*>(raw)) {
                for (int k = 0; k < (int)st.chans.size() && k < ch->getChannelCount(); ++k) {
                    const ChanState& c = st.chans[(size_t)k];
                    ch->setChannelPreset(k, c.preset); ch->setChannelVolume(k, c.volume); ch->setChannelPan(k, c.pan); ch->setChannelMute(k, c.mute);
                }
                for (const auto& p : presets) if (p[0] == st.id && p[1] < ch->getChannelCount()) ch->setChannelPreset(p[1], p[2]);
            }
            // The same effects, in the same order, with the settings they have right now.
            for (const Runtime::EffectEntry& e : snap.effects) {
                if (e.group != st.id) continue;
                std::string ferr;
                auto fx = rt.createEffect(e, ferr, rate);
                if (!fx) return fail(ferr);
                b.bridge->addEffectStage(std::move(fx), e.channel >= 0 ? std::optional<int>(e.channel) : std::nullopt);
            }
            built.push_back(std::move(b));
        }
        if (built.empty()) return fail("No engine is loaded.");
        std::vector<CoreSynthesisBridge::Group> groups;
        for (size_t i = 1; i < built.size(); ++i) groups.push_back({ built[i].bridge.get(), built[i].mix.get() });
        built[0].bridge->setGroups(built[0].mix.get(), groups);
        const auto bridgeOf = [&](int id) { for (Built& b : built) if (b.id == id) return b.bridge.get(); return built[0].bridge.get(); };
        std::ofstream out(std::filesystem::u8path(jobPath + ".raw"), std::ios::binary);
        if (!out) return fail("Could not write the render.");
        static const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const long long total = (long long)((endSec + 3.0) * rate);
        std::vector<float> buf(1024 * 2);
        long long done = 0; size_t ei = 0;
        while (done < total && !off.cancel) {
            while (ei < evs.size() && (long long)(evs[ei].sec * rate) <= done) {
                const Ev& e = evs[ei++];
                const std::string name = std::string("note_") + names[e.pitch % 12] + std::to_string(e.pitch / 12 - 1);
                CoreSynthesisBridge* br = bridgeOf(e.group);
                if (e.vel > 0.f) br->noteOn(name, e.vel, e.channel, std::nullopt, {}); else br->noteOff(name, e.channel, {});
            }
            long long n = std::min<long long>(1024, total - done);
            if (ei < evs.size()) n = std::min<long long>(n, std::max<long long>(1, (long long)(evs[ei].sec * rate) - done));   // the next note lands exactly on its sample
            built[0].bridge->render(buf.data(), (unsigned long)n);
            out.write((const char*)buf.data(), n * 2 * (std::streamsize)sizeof(float));
            done += n;
            off.progress = (float)done / (float)total;
        }
        out.close();
        built[0].bridge->setGroups(built[0].mix.get(), {});
        if (off.cancel) { std::error_code ec; std::filesystem::remove(std::filesystem::u8path(jobPath + ".raw"), ec); return fail("Cancelled."); }
        if (!out) return fail("Could not write the whole render. Is the disk full?");
        off.state = 2;
    }
    Runtime& rt;
};

Runtime::~Runtime() {
    if (m_exportThread.joinable()) m_exportThread.join();
    cardClose();
    LeppScreensPaused paused;   // no component screen runs a frame while we swap/destroy (ComponentLifetime.h)
    retireGame();
    m_gameHost.reset();         // a render in progress stops here, while everything it reads still exists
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
        // The Runtime's effect list (what the Rack shows) is the ONLY source of
        // effects; rebuildEffects() puts it back below. An engine's config may
        // carry a "sound_effects" chain (IdentityForwardEngine: a lead amp) that
        // the mixer would build on its own -- an invisible second amp after every
        // device change or rate change. Never.
        musicParams.erase("sound_effects");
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

std::string Runtime::setOutputDevice(const std::string& selector) {
    AudioApiSettings::set("AUDIO_DRIVERS", m_soundApiName, "device", selector.empty() ? "default" : selector);
    return setAudioAPI(m_soundApiName);
}

std::string Runtime::outputDevice() const {
    auto p = ComponentRegistry::defaultParamsFor("AUDIO_DRIVERS", m_soundApiName);
    auto it = p.find("device");
    return it != p.end() ? it->second : "default";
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
    if (!m_gameHost) m_gameHost = std::make_shared<GameHostImpl>(*this);
    game->setGameHost(m_gameHost.get());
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
    rtlog::drain();
    IVisualizable::serviceGraphicsSwitches();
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
    // Headphones unplugged / Windows switched its output / the chosen device came
    // back: start fresh on the current output. If nothing can open yet, retry each second.
    if ((m_api && m_api->needsReopen()) || m_outputLost) {
        const long long now = (long long)GetTickCount64();
        if (now - m_lastReopenMs >= (m_outputLost ? 1000 : 150)) {   // a short settle: Windows sends events in bursts
            m_lastReopenMs = now;
            const bool wasShown = m_api && m_api->isUIVisible();
            const std::string err = setAudioAPI(m_soundApiName);
            m_outputLost = !err.empty() && err.find("previous output restored") == std::string::npos;
            if (!err.empty()) std::cerr << "[Runtime] output reopen: " << err << std::endl;
            else std::cerr << "[Runtime] output reopened on the current device" << std::endl;
            if (m_api && wasShown) m_api->showUI();
        }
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
std::unique_ptr<ISoundEffect> Runtime::createEffect(const EffectEntry& e, std::string& err, int rateIn) const {
    const int rate = rateIn > 0 ? rateIn : (m_api ? m_api->getSampleRate() : SAMPLE_RATE);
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
        if (!fx->init(params, rate)) {
            err = "Effect '" + e.name + "' failed to init.";
            return nullptr;
        }
        return fx;
    }
    auto scan = LEPP_VST3::scanAndClassify(e.vst3Path);
    if (!scan.loaded) { err = scan.errorMessage.empty() ? ("Could not load " + e.vst3Path) : scan.errorMessage; return nullptr; }
    for (const auto& c : scan.classes)
        if (c.name == e.name && c.kind == LEPP_VST3::PluginKind::Effect) {
            fx = ComponentRegistry::createVst3SoundEffect(e.vst3Path, c, rate);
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
    EffectEntry e; e.name = ComponentRegistry::effectDisplayName(name); e.group = group; e.channel = channel;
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
        if (it->group == kSlotGroup) {
            if (it->raw) { it->raw->hideUI(); it->raw->hideChannelUI(); }
            int clip = -1;
            for (auto s = m_slotFx.begin(); s != m_slotFx.end(); ++s)
                if (s->id == id) { clip = s->clip; m_slotFx.erase(s); break; }
            m_effects.erase(it);
            if (clip >= 0) slotRebuild(clip);
            return true;
        }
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
        stem = ComponentRegistry::effectSettingsKey(e.name);   // "amp", "water", "cabinet" (Lepp-Amp keeps amp_lepp_config)
        static const int anchor = 0;              // any address inside this module
        HMODULE self = nullptr;                   // built-ins live in lepp.dll
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&anchor), &self);
        char buf[MAX_PATH] = {};
        GetModuleFileNameA(self, buf, MAX_PATH);
        dir = fs::path(buf).parent_path().string();
    }
    // Tests (and anything else that must not touch the real settings) point this at a scratch folder: the amp's last-used settings
    // are kept next to lepp.dll, which is the same folder the tests run from -- a test run once left every pedal switched on there.
    char scratch[MAX_PATH] = {};
    const bool redirected = GetEnvironmentVariableA("LEPP_SETTINGS_DIR", scratch, MAX_PATH) > 0;
    if (redirected) { dir = scratch; std::error_code mk; fs::create_directories(fs::path(scratch), mk); }
    for (char& c : stem) if (c == ':' || c == '/' || c == '\\' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '_';
    const std::string file = stem + "_lepp_config" + (vst3 ? ".bin" : ".json");
    char appdata[MAX_PATH] = {};
    SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, appdata);
    const fs::path fallback = fs::path(appdata) / "LEPP" / "effects" / file;
    const fs::path primary = fs::path(dir) / file;
    std::error_code ec;
    if (redirected) return primary.string();   // never the real folders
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
    // A new output rate: the card follows, or a take would hold two speeds.
    if (m_card->isOpen() && api->getSampleRate() > 0 && m_card->rate() != api->getSampleRate()) {
        std::string err;
        const auto device = m_card->device();
        m_card->open(device, api->getSampleRate(), err);
    }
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
    if (m_card->isOpen()) {
        m_card->flush();
        m_cardLostAtStart = m_card->lostFrames();
        m_takeRec->cardTrack.start("Sound card: " + m_card->deviceName(), sr);
        t->tracks.push_back(m_takeRec->cardTrack.track());
    }
    // Alone, group 1 is the Mix: storing it twice would only double the RAM.
    if (m_card->isOpen() || (stems && !m_groups.empty())) {
        m_mainMix->ram.start(groupDescription(0), sr);
        t->tracks.push_back(m_mainMix->ram.track());
    }
    if (stems)
        for (auto& g : m_groups) {
            g->mix->ram.start(groupDescription(g->id), sr);
            t->tracks.push_back(g->mix->ram.track());
        }
    // How it was made: written into the log next to every saved track.
    std::string info = std::to_string(sr) + " Hz";
    if (m_card->isOpen()) info += ", sound card: " + m_card->deviceName();
    if (m_metronome->enabled.load() && m_metronome->intoTake.load()) info += ", click IN the take";
    if (m_metronome->enabled.load())
        info += ", click " + std::to_string((int)std::lround(m_metronome->bpm.load())) + " BPM " +
                std::to_string(m_metronome->beatsPerBar.load()) + "/bar";
    if (countInBars > 0) info += ", count-in " + std::to_string(countInBars) + " bar(s)";
    if (m_looper->state() != lepp_rec::Looper::State::Empty) info += ", looper running (in the mix)";
    m_takePlayer->soloClip.store(0);
    if (overdub > 0) arrChanged();   // the arrangement is the base
    const bool base = overdub > 0 && m_takePlayer->hasTracks();
    if (base) info += overdub == 3 ? ", overdub (ticked clips in the mix)" : overdub == 2 ? ", overdub WITH the base in the mix" : ", overdub (base heard, not recorded)";
    t->info = info;

    m_takeRec->armFrame.store(arm);
    if (base) {
        m_takePlayer->intoMode.store(overdub == 3 ? 2 : overdub == 2 ? 1 : 0);
        m_takePlayer->startAt(arm);
    } else {
        m_takePlayer->stop();
        m_takePlayer->intoMode.store(0);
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
    auto mixTrack = m_takeRec->mix.stop();
    auto cardTrack = m_takeRec->cardTrack.stop();
    if (mixTrack && cardTrack) {
        // Input arrives later than what was playing: put it back in time, then into the Mix.
        const int sr = std::max(1, cardTrack->sampleRate);
        cardTrack->moveEarlier((size_t)((std::max(0.0f, m_card->latencyMs.load()) + m_card->bufferMs()) * sr / 1000.0));   // the ring's margin too
        mixTrack->addFrom(*cardTrack);
        const uint64_t lost = m_card->lostFrames() - m_cardLostAtStart;
        if (lost && !m_takes.empty()) m_takes.front()->info += ", WARNING: sound card lost " + std::to_string(lost) + " frames";
        const size_t flat = cardTrack->flatTops();
        if (flat && !m_takes.empty()) m_takes.front()->info += ", CLIPPED at the input " + std::to_string(flat) + " times (turn the guitar down)";
    }
    m_mainMix->ram.stop();
    for (auto& g : m_groups) g->mix->ram.stop();
    if (!m_takes.empty())
        for (const auto& tr : m_takes.front()->tracks)
            if (tr && tr->outOfMemory.load()) { m_takes.front()->info += ", WARNING: RAM ran out, the take ends early"; break; }
    m_takePlayer->stop();
    m_takePlayer->intoMode.store(0);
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
        for (const auto& c : m_arr) if (c->takeId == id) dropClipFx(c->id);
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
    // Another rate asked for at STORE: converted here (the take in RAM stays as recorded).
    int rate = tr.sampleRate;
    if (m_storeRate > 0 && m_storeRate != rate) { data = lepp_rec::resampleStereo(data, rate, m_storeRate); rate = m_storeRate; }
    // A float file holds the real levels (over full scale too): only integer files are limited.
    const float lowest = lepp_rec::isFloat(fmt) ? 1.0f : lepp_rec::limitLikeSpeakers(data, rate);
    if (!writeWav(path, data, rate, fmt, err)) return false;
    // The log: what this is, how it was made, and its notes (seconds from the start).
    std::ofstream log(withoutWav(path) + ".txt");
    if (log.is_open()) {
        if (lowest < 1.0f) log << "levels: over full scale, limited as on the speakers, at most " << 20.0 * std::log10(lowest) << " dB\n";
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
    if (m_storeRate > 0 && m_storeRate != sr) { sum = lepp_rec::resampleStereo(sum, sr, m_storeRate); sr = m_storeRate; }   // STORE at another rate
    const float lowest = lepp_rec::isFloat(fmt) ? 1.0f : lepp_rec::limitLikeSpeakers(sum, sr);   // float keeps the real levels
    float peak = 0.0f;
    for (float v : sum) peak = std::max(peak, std::fabs(v));
    if (!writeWav(path, sum, sr, fmt, err)) return false;
    std::ofstream f(withoutWav(path) + ".txt");
    if (f.is_open()) {
        f << "mixdown of:\n" << names << "peak " << (peak > 0 ? 20.0 * std::log10(peak) : -999.0) << " dBFS";
        if (lowest < 1.0f) f << "  (over full scale: limited as on the speakers, at most " << 20.0 * std::log10(lowest) << " dB)";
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
    m_takePlayer->soloClip.store(0);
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
    dropClipFx(clipId);
    const size_t before = m_arr.size();
    m_arr.erase(std::remove_if(m_arr.begin(), m_arr.end(),
                [&](const std::shared_ptr<lepp_rec::Clip>& c) { return c->id == clipId; }), m_arr.end());
    if (m_arr.size() == before) return false;
    arrChanged();
    return true;
}

void Runtime::arrToggleClip(int id) {
    if (isRecording()) return;
    auto* c = clip(id);
    if (!c) return;
    auto& p = *m_takePlayer;
    if (p.soloClip.load() == id && p.playing()) { p.stop(); return; }
    const long long start = c->offset.load(), pos = p.position();
    if (p.soloClip.load() == id && pos > start && (c->loop.load() || pos < start + c->length())) { p.resume(); return; }
    arrChanged();
    p.intoMode.store(0);
    p.soloClip.store(id);
    p.playFrom(start);
}
int Runtime::arrSoloClip() const { return m_takePlayer->soloClip.load(); }
void Runtime::arrPlayFrom(long long frame) {
    if (isRecording()) return;
    arrChanged();
    m_takePlayer->soloClip.store(0);
    m_takePlayer->intoMode.store(0);
    m_takePlayer->playFrom(frame);
}
void Runtime::arrPlay() {
    if (isRecording()) return;
    arrChanged();
    m_takePlayer->soloClip.store(0);
    m_takePlayer->intoMode.store(0);
    m_takePlayer->play();
}

// ── The sound card ───────────────────────────────────────────────────────
bool Runtime::cardOpen(const lepp_rec::CardInput::Device& device, std::string& err) {
    if (isRecording()) { err = "Stop recording first."; return false; }
    cardClose();
    const int sr = m_api ? m_api->getSampleRate() : 0;
    if (sr <= 0) { err = "No audio output is running."; return false; }
    if (!m_card->open(device, sr, err)) return false;
    m_takeRec->card.store(m_card.get(), std::memory_order_release);
    return true;
}
void Runtime::cardClose() {
    m_takeRec->card.store(nullptr, std::memory_order_release);
    if (m_api) m_api->syncWithAudio();
    m_card->close();
}

// ── Extra effect places ──────────────────────────────────────────────────
void Runtime::slotRebuild(int clip) {
    lepp_rec::FxChain::List list;
    for (const auto& s : m_slotFx) if (s.clip == clip) list.push_back(s.fx);
    if (clip == 0) m_card->fx.set(std::move(list));
    else if (auto* c = this->clip(clip)) c->fx.set(std::move(list));
}
size_t Runtime::slotAddEffect(int clip, const std::string& name, const std::string& vst3Path, std::string& err) {
    LeppScreensPaused paused;
    if (clip != 0 && !this->clip(clip)) { err = "No such clip."; return 0; }
    EffectEntry e; e.name = vst3Path.empty() ? ComponentRegistry::effectDisplayName(name) : name; e.vst3Path = vst3Path; e.group = kSlotGroup;
    auto fx = createEffect(e, err);
    if (!fx) return 0;
    e.id = m_nextEffectId++;
    e.raw = fx.get();
    m_effects.push_back(e);
    m_slotFx.push_back({ e.id, clip, std::shared_ptr<ISoundEffect>(std::move(fx)) });
    slotRebuild(clip);
    return e.id;
}
std::vector<size_t> Runtime::slotEffects(int clip) const {
    std::vector<size_t> v;
    for (const auto& s : m_slotFx) if (s.clip == clip) v.push_back(s.id);
    return v;
}
std::string Runtime::effectName(size_t id) const {
    for (const auto& e : m_effects) if (e.id == id) return e.name;
    return "";
}
void Runtime::dropClipFx(int clip) {
    for (const size_t id : slotEffects(clip)) removeEffect(id);
}

// A private copy of an effect, with the knobs its original has right now.
std::unique_ptr<ISoundEffect> Runtime::copySlotEffect(const EffectEntry& e, int rate, std::string& err) const {
    auto fx = createEffect(e, err, rate);
    if (!fx || !e.raw) return fx;
    if (e.vst3Path.empty()) {
        const auto now = e.raw->currentSettings();
        if (!now.empty()) fx->init(now, rate);
    } else {
        std::string blob;
        if (e.raw->saveState(blob) && !blob.empty()) fx->loadState(blob);
    }
    return fx;
}

// ── Editing clips ────────────────────────────────────────────────────────
int Runtime::arrSplit(int clipId, long long at, std::string& err) {
    lepp_rec::Clip* c = clip(clipId);
    if (!c) { err = "No such clip."; return 0; }
    const long long len = c->length();
    if (at <= 0 || at >= len) { err = "That is outside the clip."; return 0; }
    auto n = std::make_shared<lepp_rec::Clip>();
    n->id = m_nextClipId++;
    n->takeId = c->takeId; n->trackIndex = c->trackIndex; n->track = c->track;
    n->offset.store(c->offset.load() + at);
    n->muted.store(c->muted.load()); n->gain.store(c->gain.load()); n->intoTake.store(c->intoTake.load());
    n->trimIn.store(c->trimIn.load() + at);
    n->trimLen.store(len - at);
    c->trimLen.store(at);
    c->loop.store(false);
    m_arr.push_back(n);
    // The right side keeps sounding the same: its own copies of the same effects.
    for (const size_t id : slotEffects(clipId))
        for (const auto& e : m_effects) if (e.id == id) {
            std::string ferr;
            const int rate = m_api ? m_api->getSampleRate() : c->track->sampleRate;
            auto fx = copySlotEffect(e, rate, ferr);
            if (!fx) break;
            EffectEntry copy = e;
            copy.id = m_nextEffectId++; copy.raw = fx.get(); copy.lastSaved.clear();
            m_slotFx.push_back({ copy.id, n->id, std::shared_ptr<ISoundEffect>(std::move(fx)) });
            m_effects.push_back(copy);
            break;
        }
    slotRebuild(n->id);
    arrChanged();
    return n->id;
}
bool Runtime::arrCrop(int clipId, long long from, long long to, std::string& err) {
    lepp_rec::Clip* c = clip(clipId);
    if (!c) { err = "No such clip."; return false; }
    from = std::max<long long>(0, from); to = std::min(to, c->length());
    if (to - from < 1) { err = "Nothing selected."; return false; }
    c->trimIn.store(c->trimIn.load() + from);
    c->trimLen.store(to - from);
    c->offset.store(c->offset.load() + from);
    return true;
}
bool Runtime::arrCut(int clipId, long long from, long long to, std::string& err) {
    lepp_rec::Clip* c = clip(clipId);
    if (!c) { err = "No such clip."; return false; }
    const long long len = c->length();
    from = std::max<long long>(0, from); to = std::min(to, len);
    if (to - from < 1) { err = "Nothing selected."; return false; }
    if (from == 0 && to == len) return arrRemove(clipId);
    if (from == 0) return arrCrop(clipId, to, len, err);
    if (to == len) return arrCrop(clipId, 0, from, err);
    const int right = arrSplit(clipId, to, err);    // the far cut first: `from` stays valid
    if (!right) return false;
    return arrCrop(clipId, 0, from, err);
}

// ── Printing clips: merge and export ─────────────────────────────────────
struct Runtime::RenderJob {
    std::shared_ptr<lepp_rec::Track> track;
    long long in = 0, len = 0, offset = 0, tail = 0;
    float gain = 1.0f;
    bool edges = false;
    std::vector<std::unique_ptr<ISoundEffect>> fx;
};
bool Runtime::buildRenderJob(const lepp_rec::Clip& c, int rate, RenderJob& job, std::string& err) const {
    job.track = c.track;
    job.in = c.trimIn.load(); job.len = c.length(); job.offset = c.offset.load();
    job.gain = c.gain.load(); job.edges = c.trimmed(); job.tail = c.tailFrames();
    for (const size_t id : slotEffects(c.id))
        for (const auto& e : m_effects) if (e.id == id) {
            auto fx = copySlotEffect(e, rate, err);
            if (!fx) return false;
            job.fx.push_back(std::move(fx));
            break;
        }
    return true;
}
namespace {
template <class Job>
void printJob(Job& job, std::vector<float>& sum) {
    constexpr size_t kChunk = 1024;
    float buf[kChunk * 2];
    const auto& t = *job.track;
    long long pos = 0;
    const long long total = job.len + job.tail;
    while (pos < total) {
        const size_t k = (size_t)std::min<long long>(kChunk, total - pos);
        for (size_t j = 0; j < k; ++j) {
            const long long f = pos + (long long)j;
            float l = 0.0f, r = 0.0f;
            if (f < job.len) {
                const float e = job.edges ? lepp_rec::TakePlayer::edgeGain(f, job.len) : 1.0f;
                l = t.sample((size_t)(job.in + f), 0) * e; r = t.sample((size_t)(job.in + f), 1) * e;
            }
            buf[2 * j] = l; buf[2 * j + 1] = r;
        }
        for (auto& fx : job.fx) fx->process(buf, k);
        for (size_t j = 0; j < k; ++j) {
            const long long at = job.offset + pos + (long long)j;
            if (at < 0) continue;
            const size_t o = (size_t)at * 2;
            if (o + 2 > sum.size()) {
                if (pos + (long long)j >= job.len && std::fabs(buf[2 * j]) + std::fabs(buf[2 * j + 1]) < 1e-4f) continue;   // a tail's silence adds no length
                sum.resize(o + 2, 0.0f);
            }
            sum[o] += buf[2 * j] * job.gain; sum[o + 1] += buf[2 * j + 1] * job.gain;
        }
        pos += (long long)k;
    }
}
} // namespace

int Runtime::arrMerge(const std::vector<int>& clips, std::string& err, bool keepOriginals) {
    if (clips.size() < 2) { err = "Tick at least two clips to merge."; return 0; }
    long long start = LLONG_MAX;
    std::vector<RenderJob> jobs;
    int rate = 0;
    for (const int id : clips) {
        lepp_rec::Clip* c = clip(id);
        if (!c) continue;
        if (rate == 0) rate = c->track->sampleRate;
        jobs.emplace_back();
        if (!buildRenderJob(*c, c->track->sampleRate, jobs.back(), err)) return 0;
        start = std::min(start, c->offset.load());
    }
    if (jobs.size() < 2) { err = "Tick at least two clips to merge."; return 0; }
    std::vector<float> sum;
    std::string names;
    for (auto& j : jobs) { j.offset -= start; printJob(j, sum); names += (names.empty() ? "" : " + ") + j.track->name; }
    auto tr = std::make_shared<lepp_rec::Track>();
    tr->name = "Merged";
    tr->sampleRate = rate;
    tr->append(sum.data(), sum.size() / 2);
    tr->finished.store(true);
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
    t->info = "merged from " + names;
    t->tracks.push_back(tr);
    m_takes.insert(m_takes.begin(), t);
    if (!keepOriginals) for (const int id : clips) arrRemove(id);
    const int nid = arrAddTrack(t->id, 0, err);
    if (auto* c = clip(nid)) c->offset.store(start);
    return nid;
}

bool Runtime::arrExport(const std::vector<int>& clips, const std::string& path, int rate, int format, std::string& err) {
    if (m_exportState.load() == 1) { err = "An export is already running."; return false; }
    if (m_exportThread.joinable()) m_exportThread.join();
    if (format < 0 || format > 5) { err = "Unknown format."; return false; }
    auto jobs = std::make_shared<std::vector<RenderJob>>();
    int from = 0;
    for (const auto& c : m_arr) {
        const bool wanted = clips.empty() ? !c->muted.load() : std::find(clips.begin(), clips.end(), c->id) != clips.end();
        if (!wanted) continue;
        if (from == 0) from = c->track->sampleRate;
        jobs->emplace_back();
        if (!buildRenderJob(*c, c->track->sampleRate, jobs->back(), err)) return false;
    }
    if (jobs->empty()) { err = "No clips to export."; return false; }
    long long start = LLONG_MAX;
    for (auto& j : *jobs) start = std::min(start, j.offset);
    for (auto& j : *jobs) j.offset -= start;   // the file starts where the music does
    m_exportState.store(1);
    m_exportThread = std::thread([this, jobs, path, rate, format, from] {
        std::vector<float> sum;
        for (auto& j : *jobs) printJob(j, sum);
        int out = rate > 0 ? rate : from;
        if (format == 5 && out != 44100 && out != 48000) out = out % 11025 == 0 ? 44100 : 48000;   // what MP3 allows
        if (out != from) sum = lepp_rec::resampleStereo(sum, from, out);
        const float lowest = (format == 3 || format == 4) ? 1.0f : lepp_rec::limitLikeSpeakers(sum, out);   // float keeps the real levels
        float peak = 0.0f;
        for (const float v : sum) peak = std::max(peak, std::fabs(v));
        std::string e;
        const bool ok = format == 5 ? lepp_rec::writeMp3File(path, sum, out, e) : writeWav(path, sum, out, (lepp_rec::SampleFormat)format, e);
        char msg[160];
        sprintf_s(msg, "%d Hz, %.1f s, peak %.1f dB%s", out, sum.size() / 2.0 / out, peak > 0 ? 20.0 * std::log10(peak) : -99.0,
                  lowest < 0.5f ? ": very hot, limited hard. Lower the clips for more punch" : "");
        { std::lock_guard<std::mutex> lk(m_exportMutex); m_exportMessage = ok ? std::string(msg) : e; }
        m_exportState.store(ok ? 2 : -1);
    });
    return true;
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
    params.erase("sound_effects");   // a group's effects are the Runtime's list only (see installAudioAPI)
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
    {
        std::lock_guard<std::mutex> lk(m_groupListMutex);
        m_groups.push_back(std::move(g));
    }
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
        {
            std::lock_guard<std::mutex> lk(m_groupListMutex);
            m_groups.erase(it);
        }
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

namespace lepp {
// ── The take editor ──────────────────────────────────────────────────────
long long Runtime::takeRead(int id, int track, long long start, long long frames, float* out) const {
    auto t = take(id);
    if (!t || track < 0 || track >= (int)t->tracks.size() || !t->tracks[(size_t)track] || !out) return 0;
    const auto& tr = *t->tracks[(size_t)track];
    std::lock_guard<std::mutex> lk(tr.m);
    start = std::max<long long>(0, start);
    const long long n = std::max<long long>(0, std::min<long long>(frames, (long long)tr.frames - start));
    for (long long i = 0; i < n; ++i) { out[2 * i] = tr.sample((size_t)(start + i), 0); out[2 * i + 1] = tr.sample((size_t)(start + i), 1); }
    return n;
}
int Runtime::takeRate(int id, int track) const {
    auto t = take(id);
    return (t && track >= 0 && track < (int)t->tracks.size() && t->tracks[(size_t)track]) ? t->tracks[(size_t)track]->sampleRate : 0;
}
int Runtime::takeAddAudio(const std::string& name, int rate, const float* st, long long frames, const std::string& info) {
    if (!st || frames <= 0 || rate <= 0) return 0;
    auto tr = std::make_shared<lepp_rec::Track>();
    tr->name = name; tr->sampleRate = rate;
    tr->append(st, (size_t)frames);
    tr->finished.store(true);
    auto t = std::make_shared<Take>();
    t->id = m_nextTakeId++;
    { std::time_t now = std::time(nullptr); std::tm tm{}; localtime_s(&tm, &now); char b[32]; std::strftime(b, sizeof(b), "%Y%m%d_%H%M%S", &tm); t->stamp = b; }
    t->info = info;
    t->tracks.push_back(tr);
    m_takes.insert(m_takes.begin(), t);
    return t->id;
}
bool Runtime::takeReplaceTrack(int id, int track, const float* st, long long frames, std::string& err) {
    auto t = take(id);
    if (!t || track < 0 || track >= (int)t->tracks.size() || !t->tracks[(size_t)track]) { err = "No such track."; return false; }
    if (!st || frames <= 0) { err = "Nothing left to keep."; return false; }
    const auto& old = t->tracks[(size_t)track];
    auto tr = std::make_shared<lepp_rec::Track>();
    tr->name = old->name; tr->sampleRate = old->sampleRate; tr->sourcePath = old->sourcePath;
    tr->append(st, (size_t)frames);
    tr->finished.store(true);
    // the clips made from it: remember them, remove them, rebuild them on the new audio
    struct Was { long long offset; float gain; bool muted, loop, into; };
    std::vector<int> ids; std::vector<Was> was;
    for (const auto& c : m_arr)
        if (c && c->takeId == id && c->trackIndex == track) {
            ids.push_back(c->id);
            was.push_back({ c->offset.load(), c->gain.load(), c->muted.load(), c->loop.load(), c->intoTake.load() });
        }
    for (const int c : ids) arrRemove(c);
    t->tracks[(size_t)track] = tr;   // old clips held their own reference; they are gone now
    for (const auto& w : was) {
        const int nid = arrAddTrack(id, track, err);
        if (auto* c = clip(nid)) { c->offset.store(w.offset); c->gain.store(w.gain); c->muted.store(w.muted); c->loop.store(w.loop); c->intoTake.store(w.into); }
    }
    arrChanged();
    return true;
}
} // namespace lepp
