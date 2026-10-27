// lepp_sdk_studio.cpp -- the C ABI for engine groups, the metronome and takes
// (the Recording screen). Same conventions as lepp_sdk_ext.cpp: setters return
// 1/0 and leave the reason in lepp_last_error(); strings returned as const
// char* stay valid until the next call of the same function.
#include "lepp_sdk.h"
#include "lepp_sdk_internal.h"
#include <algorithm>
#include <string>

namespace {
int fail(LeppRuntime* rt, std::string err) { if (rt) rt->lastError = std::move(err); return 0; }
int ok(LeppRuntime* rt)                     { if (rt) rt->lastError.clear(); return 1; }
int done(LeppRuntime* rt, const std::string& err) { return err.empty() ? ok(rt) : fail(rt, err); }

lepp_rec::GroupMix* mix(LeppRuntime* rt, int id) { return rt ? rt->rt.groupMix(id) : nullptr; }

int applyUi(IVisualizable* v, int action) {
    if (!v) return -1;
    switch (action) {
        case LEPP_UI_HIDE:   v->hideUI(); break;
        case LEPP_UI_SHOW:   v->showUI(); break;
        case LEPP_UI_TOGGLE: v->toggleUI(); break;
        default: break;
    }
    return v->isUIVisible() ? 1 : 0;
}

thread_local std::string t_engine, t_input, t_stamp, t_takeStamp, t_info, t_trackName;
} // namespace

// ── Engine groups ────────────────────────────────────────────────────────
int lepp_group_add(LeppRuntime* rt, const char* engineName, const char* inputName) {
    if (!rt) return 0;
    if (!engineName || !*engineName) return fail(rt, "lepp_group_add: no engine name.");
    std::string err;
    const int id = rt->rt.addGroup(engineName, inputName ? inputName : "None", err);
    if (!id) return fail(rt, err);
    ok(rt);
    return id;
}
int lepp_group_remove(LeppRuntime* rt, int id) {
    if (!rt) return 0;
    return rt->rt.removeGroup(id) ? ok(rt) : fail(rt, "No engine group " + std::to_string(id) + ".");
}
int lepp_group_count(LeppRuntime* rt) { return rt ? (int)rt->rt.groupIds().size() : 0; }
int lepp_group_id(LeppRuntime* rt, int index) {
    if (!rt) return 0;
    const auto ids = rt->rt.groupIds();
    return (index >= 0 && index < (int)ids.size()) ? ids[(size_t)index] : 0;
}
int lepp_group_set_engine(LeppRuntime* rt, int id, const char* name) {
    if (!rt || !name) return 0;
    return done(rt, id == 0 ? rt->rt.setMusicEngine(name) : rt->rt.setGroupEngine(id, name));
}
int lepp_group_set_input(LeppRuntime* rt, int id, const char* name) {
    if (!rt) return 0;
    const std::string n = name ? name : "None";
    return done(rt, id == 0 ? rt->rt.setInput(n) : rt->rt.setGroupInput(id, n));
}
const char* lepp_group_engine(LeppRuntime* rt, int id) { t_engine = rt ? rt->rt.groupEngineName(id) : ""; return t_engine.c_str(); }
const char* lepp_group_input(LeppRuntime* rt, int id)  { t_input  = rt ? rt->rt.groupInputName(id)  : ""; return t_input.c_str(); }
int lepp_group_input_owner(LeppRuntime* rt, const char* inputName) {
    return (rt && inputName) ? rt->rt.groupUsingInput(inputName) : -1;
}

void  lepp_group_set_gain(LeppRuntime* rt, int id, float g) { if (auto* m = mix(rt, id)) m->gain.store(std::clamp(g, 0.0f, 2.0f)); }
float lepp_group_gain(LeppRuntime* rt, int id)              { auto* m = mix(rt, id); return m ? m->gain.load() : 0.0f; }
void  lepp_group_set_pan(LeppRuntime* rt, int id, float p)  { if (auto* m = mix(rt, id)) m->pan.store(std::clamp(p, -1.0f, 1.0f)); }
float lepp_group_pan(LeppRuntime* rt, int id)               { auto* m = mix(rt, id); return m ? m->pan.load() : 0.0f; }
void  lepp_group_set_mute(LeppRuntime* rt, int id, int on)  { if (auto* m = mix(rt, id)) m->mute.store(on != 0); }
int   lepp_group_mute(LeppRuntime* rt, int id)              { auto* m = mix(rt, id); return (m && m->mute.load()) ? 1 : 0; }
void  lepp_group_set_solo(LeppRuntime* rt, int id, int on)  { if (auto* m = mix(rt, id)) m->solo.store(on != 0); }
int   lepp_group_solo(LeppRuntime* rt, int id)              { auto* m = mix(rt, id); return (m && m->solo.load()) ? 1 : 0; }
float lepp_group_peak(LeppRuntime* rt, int id, int ch)      { auto* m = mix(rt, id); return m ? m->takePeak(ch ? 1 : 0) : 0.0f; }

int lepp_group_channel_count(LeppRuntime* rt, int id) {
    IMusicEngine* e = rt ? rt->rt.groupEngine(id) : nullptr;
    return e ? e->getChannelCount() : 0;
}
void lepp_group_set_channel_muted(LeppRuntime* rt, int id, int channel, int muted) {
    IMusicEngine* e = rt ? rt->rt.groupEngine(id) : nullptr;
    if (e && channel >= 0 && channel < e->getChannelCount()) e->setChannelMute(channel, muted != 0);
}
int lepp_group_engine_ui(LeppRuntime* rt, int id, int action) {
    return rt ? applyUi(dynamic_cast<IVisualizable*>(rt->rt.groupEngine(id)), action) : -1;
}
int lepp_group_input_ui(LeppRuntime* rt, int id, int action) {
    return rt ? applyUi(dynamic_cast<IVisualizable*>(rt->rt.groupInput(id)), action) : -1;
}

int lepp_effect_add_to_group(LeppRuntime* rt, int id, const char* name) {
    if (!rt) return 0;
    if (!name) return fail(rt, "lepp_effect_add_to_group: no effect name.");
    std::string err;
    const size_t fx = rt->rt.addEffect(name, err, id);
    if (!fx) return fail(rt, err);
    ok(rt);
    return (int)fx;
}
int lepp_effect_add_vst3_to_group(LeppRuntime* rt, int id, const char* path, const char* cls) {
    if (!rt) return 0;
    if (!path || !cls) return fail(rt, "lepp_effect_add_vst3_to_group: missing path or class.");
    std::string err;
    const size_t fx = rt->rt.addEffectVst3(path, cls, err, id);
    if (!fx) return fail(rt, err);
    ok(rt);
    return (int)fx;
}

// ── Metronome ────────────────────────────────────────────────────────────
void lepp_metronome_set_enabled(LeppRuntime* rt, int on) {
    if (!rt) return;
    auto& m = rt->rt.metronome();
    if (on && !m.enabled.load() && rt->rt.api())   // start on a downbeat, now
        m.anchorFrame.store(rt->rt.api()->currentFrame());
    m.enabled.store(on != 0);
}
int   lepp_metronome_enabled(LeppRuntime* rt)                 { return (rt && rt->rt.metronome().enabled.load()) ? 1 : 0; }
void  lepp_metronome_set_bpm(LeppRuntime* rt, float bpm) {
    if (!rt) return;
    auto& m = rt->rt.metronome();
    bpm = std::clamp(bpm, 20.0f, 400.0f);
    // Keep the beat grid continuous: re-anchor at the current beat position.
    if (m.enabled.load() && rt->rt.api()) {
        const int sr = std::max(1, rt->rt.api()->getSampleRate());
        const long long now = rt->rt.api()->currentFrame();
        const double oldFpb = m.framesPerBeat(sr);
        const double beats = (double)(now - m.anchorFrame.load()) / oldFpb;
        m.bpm.store(bpm);
        m.anchorFrame.store(now - (long long)(beats * m.framesPerBeat(sr)));
    } else {
        m.bpm.store(bpm);
    }
}
float lepp_metronome_bpm(LeppRuntime* rt)                      { return rt ? rt->rt.metronome().bpm.load() : 0.0f; }
void  lepp_metronome_set_beats_per_bar(LeppRuntime* rt, int b) { if (rt) rt->rt.metronome().beatsPerBar.store(std::clamp(b, 1, 16)); }
int   lepp_metronome_beats_per_bar(LeppRuntime* rt)            { return rt ? rt->rt.metronome().beatsPerBar.load() : 4; }
void  lepp_metronome_set_gain(LeppRuntime* rt, float g)        { if (rt) rt->rt.metronome().gain.store(std::clamp(g, 0.0f, 1.0f)); }
float lepp_metronome_gain(LeppRuntime* rt)                     { return rt ? rt->rt.metronome().gain.load() : 0.0f; }
int   lepp_metronome_beat(LeppRuntime* rt)                     { return rt ? rt->rt.metronome().lastBeat.load() : -1; }

// ── Takes ────────────────────────────────────────────────────────────────
int lepp_take_start(LeppRuntime* rt, int format, int countInBars, int stems) {
    if (!rt) return 0;
    if (format < 0 || format > 4) return fail(rt, "lepp_take_start: unknown format.");
    if (!rt->rt.api()) return fail(rt, "No audio API running.");
    if (rt->rt.isRecording()) return fail(rt, "A take is already recording.");
    return rt->rt.startTake((lepp_rec::SampleFormat)format, std::clamp(countInBars, 0, 8), stems != 0)
        ? ok(rt) : fail(rt, "Could not start the take (is the recording folder writable?).");
}
void        lepp_take_stop(LeppRuntime* rt)                  { if (rt) rt->rt.stopRecording(); }
long long   lepp_take_frames_until_start(LeppRuntime* rt)    { return rt ? rt->rt.framesUntilTakeStarts() : 0; }
const char* lepp_take_last_stamp(LeppRuntime* rt)            { t_stamp = rt ? rt->rt.lastTakeStamp() : ""; return t_stamp.c_str(); }

int lepp_take_play(LeppRuntime* rt, const char* path) {
    if (!rt) return 0;
    if (!path) return fail(rt, "lepp_take_play: no path.");
    std::string err;
    const int sr = rt->rt.api() ? rt->rt.api()->getSampleRate() : 0;
    if (!rt->rt.takePlayer().loadFile(path, sr, err)) return fail(rt, err);
    rt->rt.takePlayer().play();
    return ok(rt);
}
void      lepp_take_play_stop(LeppRuntime* rt)                 { if (rt) rt->rt.takePlayer().stop(); }
int       lepp_take_playing(LeppRuntime* rt)                   { return (rt && rt->rt.takePlayer().playing()) ? 1 : 0; }
long long lepp_take_play_position(LeppRuntime* rt)             { return rt ? rt->rt.takePlayer().position() : 0; }
long long lepp_take_play_length(LeppRuntime* rt)               { return rt ? rt->rt.takePlayer().length() : 0; }
void      lepp_take_play_seek(LeppRuntime* rt, long long f)    { if (rt) rt->rt.takePlayer().seek(f); }

// ── Takes in RAM ─────────────────────────────────────────────────────────
namespace {
std::shared_ptr<lepp::Runtime::Take> takeOf(LeppRuntime* rt, int id) { return rt ? rt->rt.take(id) : nullptr; }
std::shared_ptr<lepp_rec::Track> trackOf(LeppRuntime* rt, int id, int track) {
    auto t = takeOf(rt, id);
    return (t && track >= 0 && track < (int)t->tracks.size()) ? t->tracks[(size_t)track] : nullptr;
}
std::vector<std::pair<int, int>> selection(const int* ids, const int* tracks, int n) {
    std::vector<std::pair<int, int>> sel;
    for (int i = 0; ids && tracks && i < n; ++i) sel.emplace_back(ids[i], tracks[i]);
    return sel;
}
} // namespace

int lepp_take_start_overdub(LeppRuntime* rt, int countInBars, int stems, int overdub) {
    if (!rt) return 0;
    if (!rt->rt.api()) return fail(rt, "No audio API running.");
    if (rt->rt.isRecording()) return fail(rt, "A take is already recording.");
    return rt->rt.startTake(lepp_rec::SampleFormat::Float32, std::clamp(countInBars, 0, 8), stems != 0, std::clamp(overdub, 0, 2))
        ? ok(rt) : fail(rt, "Could not start the take.");
}
int lepp_take_count(LeppRuntime* rt) { return rt ? (int)rt->rt.takes().size() : 0; }
int lepp_take_id(LeppRuntime* rt, int index) {
    if (!rt || index < 0 || index >= (int)rt->rt.takes().size()) return 0;
    return rt->rt.takes()[(size_t)index]->id;
}
const char* lepp_take_stamp(LeppRuntime* rt, int id) { auto t = takeOf(rt, id); t_takeStamp = t ? t->stamp : ""; return t_takeStamp.c_str(); }
const char* lepp_take_info(LeppRuntime* rt, int id)  { auto t = takeOf(rt, id); t_info = t ? t->info : ""; return t_info.c_str(); }
int lepp_take_delete(LeppRuntime* rt, int id) {
    if (!rt) return 0;
    return rt->rt.deleteTake(id) ? ok(rt) : fail(rt, "No such take (or it is still recording).");
}
long long lepp_take_memory_bytes(LeppRuntime* rt) { return rt ? (long long)rt->rt.takesMemoryBytes() : 0; }
int lepp_take_track_count(LeppRuntime* rt, int id) { auto t = takeOf(rt, id); return t ? (int)t->tracks.size() : 0; }
const char* lepp_take_track_name(LeppRuntime* rt, int id, int track) {
    auto tr = trackOf(rt, id, track);
    t_trackName = tr ? tr->name : "";
    return t_trackName.c_str();
}
long long lepp_take_track_frames(LeppRuntime* rt, int id, int track) {
    auto tr = trackOf(rt, id, track);
    if (!tr) return 0;
    std::lock_guard<std::mutex> lk(tr->m);
    return (long long)tr->frames;
}
int lepp_take_track_notes(LeppRuntime* rt, int id, int track) {
    auto tr = trackOf(rt, id, track);
    if (!tr) return 0;
    std::lock_guard<std::mutex> lk(tr->m);
    return (int)tr->notes.size();
}
int lepp_take_track_peaks(LeppRuntime* rt, int id, int track, long long start, long long end, int buckets, float* mn, float* mx) {
    auto tr = trackOf(rt, id, track);
    return (tr && mn && mx) ? tr->peaks(start, end, buckets, mn, mx) : 0;
}
int lepp_take_save_track(LeppRuntime* rt, int id, int track, const char* path, int format) {
    if (!rt) return 0;
    if (!path || format < 0 || format > 4) return fail(rt, "lepp_take_save_track: bad path or format.");
    std::string err;
    return rt->rt.saveTrack(id, track, path, (lepp_rec::SampleFormat)format, err) ? ok(rt) : fail(rt, err);
}
int lepp_take_mixdown(LeppRuntime* rt, const int* ids, const int* tracks, int n, const char* path, int format) {
    if (!rt) return 0;
    if (!path || format < 0 || format > 4) return fail(rt, "lepp_take_mixdown: bad path or format.");
    std::string err;
    return rt->rt.mixdown(selection(ids, tracks, n), path, (lepp_rec::SampleFormat)format, err) ? ok(rt) : fail(rt, err);
}
int lepp_take_select_playback(LeppRuntime* rt, const int* ids, const int* tracks, int n) {
    if (!rt) return 0;
    return rt->rt.playTracks(selection(ids, tracks, n)) ? ok(rt) : fail(rt, "No finished track selected.");
}
void lepp_take_play_selected(LeppRuntime* rt) { if (rt && !rt->rt.isRecording()) rt->rt.takePlayer().play(); }
