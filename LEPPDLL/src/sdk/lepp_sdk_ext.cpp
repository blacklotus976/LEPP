// lepp_sdk_ext.cpp -- the C ABI beyond slot selection: plugin probing, notes
// by name, component screens, engine channels/resources, the runtime-owned
// effect chain, VST3 discovery, GraphicsInfo reads, recording location.
// Everything LEPP Control needs goes through here: the app is built on this
// C API only (lepp.dll exports nothing else).
#include "lepp_sdk.h"
#include "lepp_sdk_internal.h"
#include "PluginLoader.h"
#include "GraphicsInformations.h"
#include "IResourceReporter.h"
#include "ConfigLoader.h"
#include "VST3Loader.h"
#include <mutex>
#include <string>
#include <vector>

namespace {
int fail(LeppRuntime* rt, std::string err) { if (rt) rt->lastError = std::move(err); return 0; }
int ok(LeppRuntime* rt)                     { if (rt) rt->lastError.clear(); return 1; }

// Results handed back as const char* stay valid until the next call of the
// same family (documented in lepp_sdk.h); guarded for multi-threaded callers.
std::mutex g_resultsMutex;
lepp::plugins::Probe g_probe;
std::string g_loadError;
std::vector<std::string> g_vst3Classes;
std::string g_vst3Error;
std::string g_recordingFolder;

IVisualizable* slotViz(LeppRuntime* rt, int slot) {
    switch (slot) {
        case LEPP_SLOT_INPUT:     return dynamic_cast<IVisualizable*>(rt->rt.input());
        case LEPP_SLOT_LAYER:     return dynamic_cast<IVisualizable*>(rt->rt.layer());
        case LEPP_SLOT_AUDIO_API: return dynamic_cast<IVisualizable*>(rt->rt.api());
        case LEPP_SLOT_ENGINE:    return dynamic_cast<IVisualizable*>(rt->rt.engine());
        case LEPP_SLOT_GAME:      return dynamic_cast<IVisualizable*>(rt->rt.game());
    }
    return nullptr;
}

int applyUi(IVisualizable* v, int action) {
    if (!v) return -1;
    switch (action) {
        case LEPP_UI_HIDE:   v->hideUI(); break;
        case LEPP_UI_SHOW:   v->showUI(); break;
        case LEPP_UI_TOGGLE: v->toggleUI(); break;
        default: break;                                   // LEPP_UI_QUERY
    }
    return v->isUIVisible() ? 1 : 0;
}
} // namespace

// ── Component DLL probing ────────────────────────────────────────────────
int lepp_plugin_probe(const char* dllPath) {
    std::lock_guard<std::mutex> lock(g_resultsMutex);
    g_probe = dllPath ? lepp::plugins::probe(dllPath) : lepp::plugins::Probe{false, "No path given.", {}};
    return g_probe.ok ? (int)g_probe.components.size() : -1;
}
int lepp_plugin_probe_kind(int index) {
    std::lock_guard<std::mutex> lock(g_resultsMutex);
    return (index >= 0 && index < (int)g_probe.components.size()) ? (int)g_probe.components[(size_t)index].kind : 0;
}
const char* lepp_plugin_probe_name(int index) {
    std::lock_guard<std::mutex> lock(g_resultsMutex);
    return (index >= 0 && index < (int)g_probe.components.size()) ? g_probe.components[(size_t)index].name.c_str() : "";
}
const char* lepp_plugin_probe_error(void) {
    std::lock_guard<std::mutex> lock(g_resultsMutex);
    return g_probe.error.c_str();
}
const char* lepp_plugin_take_load_error(int kind, const char* displayName) {
    std::lock_guard<std::mutex> lock(g_resultsMutex);
    g_loadError = (displayName && kind >= 1 && kind <= lepp::plugins::kLeppKindCount)
        ? lepp::plugins::takeLoadError((lepp::plugins::Kind)kind, displayName) : std::string();
    return g_loadError.c_str();
}

// ── Notes by name ────────────────────────────────────────────────────────
void lepp_note_named(LeppRuntime* rt, const char* name, int isOn, int velocity127, int channel) {
    if (rt && name) rt->rt.noteNamed(name, isOn != 0, velocity127, channel);
}

// ── Component screens ────────────────────────────────────────────────────
int lepp_component_ui(LeppRuntime* rt, int slot, int action) {
    return rt ? applyUi(slotViz(rt, slot), action) : -1;
}
int lepp_component_has_ui(LeppRuntime* rt, int slot) {
    return (rt && slotViz(rt, slot)) ? 1 : 0;
}

// ── Engine channels / resources ──────────────────────────────────────────
int lepp_engine_channel_count(LeppRuntime* rt) {
    IMusicEngine* e = rt ? rt->rt.engine() : nullptr;
    return e ? e->getChannelCount() : 0;
}
void lepp_engine_set_channel_muted(LeppRuntime* rt, int channel, int muted) {
    IMusicEngine* e = rt ? rt->rt.engine() : nullptr;
    if (e && channel >= 0 && channel < e->getChannelCount()) e->setChannelMute(channel, muted != 0);
}
long long lepp_engine_memory_bytes(LeppRuntime* rt) {
    IMusicEngine* e = rt ? gi::unwrap(rt->rt.engine()) : nullptr;
    auto* rep = dynamic_cast<IResourceReporter*>(e);
    return rep ? (long long)rep->bytesUsed() : -1;
}
int lepp_set_music_engine_vst3(LeppRuntime* rt, const char* vst3Path, const char* className) {
    if (!rt) return 0;
    if (!vst3Path || !className) return fail(rt, "lepp_set_music_engine_vst3: path and class name are required.");
    std::string err = rt->rt.setMusicEngineVst3ByName(vst3Path, className);
    return err.empty() ? ok(rt) : fail(rt, err);
}
int lepp_reapply_graphics(LeppRuntime* rt) {
    if (!rt) return 0;
    std::string err = rt->rt.reapplyGraphics();
    return err.empty() ? ok(rt) : fail(rt, err);
}

// ── Effect chain ─────────────────────────────────────────────────────────
int lepp_effect_add(LeppRuntime* rt, const char* effectName) {
    if (!rt) return 0;
    if (!effectName) return fail(rt, "lepp_effect_add: no effect name.");
    std::string err;
    size_t id = rt->rt.addEffect(effectName, err);
    if (!id) return fail(rt, err);
    ok(rt);
    return (int)id;
}
int lepp_effect_add_vst3(LeppRuntime* rt, const char* vst3Path, const char* className) {
    if (!rt) return 0;
    if (!vst3Path || !className) return fail(rt, "lepp_effect_add_vst3: path and class name are required.");
    std::string err;
    size_t id = rt->rt.addEffectVst3(vst3Path, className, err);
    if (!id) return fail(rt, err);
    ok(rt);
    return (int)id;
}
int lepp_effect_remove(LeppRuntime* rt, int effectId) {
    if (!rt) return 0;
    return rt->rt.removeEffect((size_t)effectId) ? ok(rt) : fail(rt, "Unknown effect id.");
}
int lepp_effect_ui(LeppRuntime* rt, int effectId, int action) {
    return rt ? applyUi(rt->rt.effect((size_t)effectId), action) : -1;
}

// ── VST3 discovery ───────────────────────────────────────────────────────
int lepp_vst3_scan(const char* vst3Path, int kind) {
    std::lock_guard<std::mutex> lock(g_resultsMutex);
    g_vst3Classes.clear();
    g_vst3Error.clear();
    if (!vst3Path || !*vst3Path) { g_vst3Error = "No VST3 path given."; return -1; }
    auto scan = LEPP_VST3::scanAndClassify(vst3Path);
    if (!scan.loaded) { g_vst3Error = scan.errorMessage.empty() ? "Could not load the VST3." : scan.errorMessage; return -1; }
    const auto want = kind == 1 ? LEPP_VST3::PluginKind::Instrument : LEPP_VST3::PluginKind::Effect;
    for (const auto& c : scan.classes) if (c.kind == want) g_vst3Classes.push_back(c.name);
    if (g_vst3Classes.empty())
        g_vst3Error = std::string("This VST3 has no ") + (kind == 1 ? "instrument" : "effect") + " classes.";
    return (int)g_vst3Classes.size();
}
const char* lepp_vst3_class_name(int index) {
    std::lock_guard<std::mutex> lock(g_resultsMutex);
    return (index >= 0 && index < (int)g_vst3Classes.size()) ? g_vst3Classes[(size_t)index].c_str() : "";
}
const char* lepp_vst3_scan_error(void) {
    std::lock_guard<std::mutex> lock(g_resultsMutex);
    return g_vst3Error.c_str();
}

// ── GraphicsInfo reads ───────────────────────────────────────────────────
int lepp_graphics_read(LeppRuntime* rt, uint64_t sinceSeq, LeppGraphicsBlob* out) {
    if (!rt || !out) return 0;
    IGraphicsInfo* g = rt->rt.graphicsImpl();
    if (!g) { *out = LeppGraphicsBlob{}; return 0; }
    const GraphicsCache::Blob* b = g->readSince(sinceSeq);
    if (!b) { *out = LeppGraphicsBlob{}; return 0; }
    rt->graphicsBlob = *b;   // readSince() hands back thread-local storage: keep a per-runtime copy
    out->data = rt->graphicsBlob.data;
    out->totalBytes = rt->graphicsBlob.totalBytes;
    out->entryCount = rt->graphicsBlob.entryCount;
    out->oldestAvailableSeq = rt->graphicsBlob.oldestAvailableSeq;
    out->newestSeq = rt->graphicsBlob.newestSeq;
    out->requestedSinceSeq = rt->graphicsBlob.requestedSinceSeq;
    return 1;
}
uint64_t lepp_graphics_last_seq(LeppRuntime* rt) {
    IGraphicsInfo* g = rt ? rt->rt.graphicsImpl() : nullptr;
    return g ? g->lastSeq() : 0;
}

// ── Recording location ───────────────────────────────────────────────────
const char* lepp_recording_folder(void) {
    std::lock_guard<std::mutex> lock(g_resultsMutex);
    g_recordingFolder = LeppRecordingFolder();
    return g_recordingFolder.c_str();
}
