// lepp_sdk_studio.cpp -- the C ABI for engine groups, the metronome and takes
// (the Recording screen). Same conventions as lepp_sdk_ext.cpp: setters return
// 1/0 and leave the reason in lepp_last_error(); strings returned as const
// char* stay valid until the next call of the same function.
#include "../LiveAudioBus.h"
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

thread_local std::string t_layer, t_engine, t_input, t_stamp, t_takeStamp, t_info, t_trackName, t_clipName, t_source;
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
void  lepp_metronome_set_accents(LeppRuntime* rt, unsigned int m) { if (rt) rt->rt.metronome().accents.store(m & 0xFFFFu); }
unsigned int lepp_metronome_accents(LeppRuntime* rt) { return rt ? rt->rt.metronome().accents.load() : 1u; }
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
    return rt->rt.startTake(lepp_rec::SampleFormat::Float32, std::clamp(countInBars, 0, 8), stems != 0, std::clamp(overdub, 0, 3))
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
    std::vector<lepp::Runtime::MixSel> sel;
    for (const auto& [id, t] : selection(ids, tracks, n)) sel.push_back({id, t, 0});
    return rt->rt.mixdown(sel, path, (lepp_rec::SampleFormat)format, err) ? ok(rt) : fail(rt, err);
}
int lepp_take_select_playback(LeppRuntime* rt, const int* ids, const int* tracks, int n) {
    if (!rt) return 0;
    return rt->rt.playTracks(selection(ids, tracks, n)) ? ok(rt) : fail(rt, "No finished track selected.");
}
void lepp_take_play_selected(LeppRuntime* rt) { if (rt && !rt->rt.isRecording()) rt->rt.takePlayer().play(); }

int lepp_take_mixdown_at(LeppRuntime* rt, const int* ids, const int* tracks, const long long* offsets, int n, const char* path, int format) {
    if (!rt) return 0;
    if (!path || format < 0 || format > 4 || !ids || !tracks || !offsets) return fail(rt, "lepp_take_mixdown_at: bad arguments.");
    std::vector<lepp::Runtime::MixSel> sel;
    for (int i = 0; i < n; ++i) sel.push_back({ids[i], tracks[i], offsets[i]});
    std::string err;
    return rt->rt.mixdown(sel, path, (lepp_rec::SampleFormat)format, err) ? ok(rt) : fail(rt, err);
}
const char* lepp_take_track_source(LeppRuntime* rt, int id, int track) {
    auto tr = trackOf(rt, id, track);
    t_source = tr ? tr->sourcePath : "";
    return t_source.c_str();
}

// ── Arrangement ──────────────────────────────────────────────────────────
namespace { lepp_rec::Clip* clipOf(LeppRuntime* rt, int id) { return rt ? rt->rt.clip(id) : nullptr; } }
int lepp_arr_add_track(LeppRuntime* rt, int takeId, int track) {
    if (!rt) return 0;
    std::string err;
    const int id = rt->rt.arrAddTrack(takeId, track, err);
    if (!id) return fail(rt, err);
    ok(rt);
    return id;
}
int lepp_arr_import_wav(LeppRuntime* rt, const char* path) {
    if (!rt) return 0;
    if (!path || !*path) return fail(rt, "lepp_arr_import_wav: no path.");
    std::string err;
    const int id = rt->rt.arrImportWav(path, err);
    if (!id) return fail(rt, err);
    ok(rt);
    return id;
}
int lepp_arr_remove(LeppRuntime* rt, int clipId) { return (rt && rt->rt.arrRemove(clipId)) ? ok(rt) : fail(rt, "No such clip."); }
int lepp_arr_count(LeppRuntime* rt) { return rt ? (int)rt->rt.arrangement().size() : 0; }
int lepp_arr_clip_id(LeppRuntime* rt, int index) {
    if (!rt || index < 0 || index >= (int)rt->rt.arrangement().size()) return 0;
    return rt->rt.arrangement()[(size_t)index]->id;
}
int lepp_arr_clip_take(LeppRuntime* rt, int id)  { auto* c = clipOf(rt, id); return c ? c->takeId : 0; }
int lepp_arr_clip_track(LeppRuntime* rt, int id) { auto* c = clipOf(rt, id); return c ? c->trackIndex : -1; }
const char* lepp_arr_clip_name(LeppRuntime* rt, int id) { auto* c = clipOf(rt, id); t_clipName = c ? c->track->name : ""; return t_clipName.c_str(); }
long long lepp_arr_clip_frames(LeppRuntime* rt, int id) { auto* c = clipOf(rt, id); return c ? c->length() : 0; }
void      lepp_arr_set_offset(LeppRuntime* rt, int id, long long f) { if (auto* c = clipOf(rt, id)) c->offset.store(f); }
long long lepp_arr_offset(LeppRuntime* rt, int id)                  { auto* c = clipOf(rt, id); return c ? c->offset.load() : 0; }
void      lepp_arr_set_loop(LeppRuntime* rt, int id, int on)        { if (auto* c = clipOf(rt, id)) c->loop.store(on != 0); }
int       lepp_arr_loop(LeppRuntime* rt, int id)                    { auto* c = clipOf(rt, id); return (c && c->loop.load()) ? 1 : 0; }
void      lepp_arr_set_muted(LeppRuntime* rt, int id, int on)       { if (auto* c = clipOf(rt, id)) c->muted.store(on != 0); }
int       lepp_arr_muted(LeppRuntime* rt, int id)                   { auto* c = clipOf(rt, id); return (c && c->muted.load()) ? 1 : 0; }
void      lepp_arr_set_gain(LeppRuntime* rt, int id, float g)       { if (auto* c = clipOf(rt, id)) c->gain.store(std::clamp(g, 0.0f, 2.0f)); }
float     lepp_arr_gain(LeppRuntime* rt, int id)                    { auto* c = clipOf(rt, id); return c ? c->gain.load() : 0.0f; }
void      lepp_arr_play(LeppRuntime* rt)                            { if (rt) rt->rt.arrPlay(); }
void      lepp_arr_play_from(LeppRuntime* rt, long long f)          { if (rt) rt->rt.arrPlayFrom(f); }
void      lepp_arr_toggle_clip(LeppRuntime* rt, int id)             { if (rt) rt->rt.arrToggleClip(id); }
int       lepp_arr_solo_clip(LeppRuntime* rt)                       { return rt ? rt->rt.arrSoloClip() : 0; }

// ── Per-group layer, GraphicsInfo source, per-channel effects ────────────
int lepp_group_set_layer(LeppRuntime* rt, int id, const char* name) {
    if (!rt) return 0;
    return done(rt, rt->rt.setGroupLayer(id, name ? name : "None"));
}
const char* lepp_group_layer(LeppRuntime* rt, int id) { t_layer = rt ? rt->rt.groupLayerName(id) : ""; return t_layer.c_str(); }
int lepp_group_layer_ui(LeppRuntime* rt, int id, int action) {
    return rt ? applyUi(dynamic_cast<IVisualizable*>(rt->rt.groupLayer(id)), action) : -1;
}
int lepp_set_graphics_group(LeppRuntime* rt, int id) { return rt ? done(rt, rt->rt.setGraphicsGroup(id)) : 0; }
int lepp_graphics_group(LeppRuntime* rt) { return rt ? rt->rt.graphicsGroup() : 0; }
int lepp_group_can_split_channels(LeppRuntime* rt, int id) { return (rt && rt->rt.groupCanSplitChannels(id)) ? 1 : 0; }
int lepp_effect_add_to_channel(LeppRuntime* rt, int id, int channel, const char* name) {
    if (!rt) return 0;
    if (!name || channel < 0) return fail(rt, "lepp_effect_add_to_channel: bad effect name or channel.");
    std::string err;
    const size_t fx = rt->rt.addEffect(name, err, id, channel);
    if (!fx) return fail(rt, err);
    ok(rt);
    return (int)fx;
}
int lepp_effect_add_vst3_to_channel(LeppRuntime* rt, int id, int channel, const char* path, const char* cls) {
    if (!rt) return 0;
    if (!path || !cls || channel < 0) return fail(rt, "lepp_effect_add_vst3_to_channel: bad arguments.");
    std::string err;
    const size_t fx = rt->rt.addEffectVst3(path, cls, err, id, channel);
    if (!fx) return fail(rt, err);
    ok(rt);
    return (int)fx;
}

// ── Sound card, extra effect places, clip editing, export, MIDI deck ─────
#include "MidiDeck.h"
namespace { thread_local std::string t_cardName, t_cardCur, t_fxName, t_exportMsg; }
int lepp_card_device_count(LeppRuntime* rt) { return rt ? (int)rt->rt.cardDevices().size() : 0; }
const char* lepp_card_device_name(LeppRuntime* rt, int index) {
    t_cardName.clear();
    if (rt) { const auto& d = rt->rt.cardDevices(); if (index >= 0 && index < (int)d.size()) t_cardName = d[(size_t)index].name; }
    return t_cardName.c_str();
}
int lepp_card_open(LeppRuntime* rt, int index) {
    if (!rt) return 0;
    if (index < 0) { rt->rt.cardClose(); return ok(rt); }
    const auto& d = rt->rt.cardDevices();
    if (index >= (int)d.size()) return fail(rt, "No such input.");
    std::string err;
    return rt->rt.cardOpen(d[(size_t)index], err) ? ok(rt) : fail(rt, err);
}
const char* lepp_card_current(LeppRuntime* rt) { t_cardCur = (rt && rt->rt.card().isOpen()) ? rt->rt.card().deviceName() : ""; return t_cardCur.c_str(); }
void  lepp_card_set_gain(LeppRuntime* rt, float g) { if (rt) rt->rt.card().gain.store(std::clamp(g, 0.0f, 4.0f)); }
float lepp_card_gain(LeppRuntime* rt) { return rt ? rt->rt.card().gain.load() : 0.0f; }
void  lepp_card_set_monitor(LeppRuntime* rt, int on) { if (rt) rt->rt.card().monitor.store(on != 0); }
int   lepp_card_monitor(LeppRuntime* rt) { return (rt && rt->rt.card().monitor.load()) ? 1 : 0; }
float lepp_card_peak(LeppRuntime* rt, int ch) {
    if (!rt) return 0.0f;
    auto& a = ch ? rt->rt.card().peakR : rt->rt.card().peakL;
    const float v = a.load();
    a.store(v * 0.85f);
    return v;
}
void lepp_metronome_set_in_take(LeppRuntime* rt, int on) { if (rt) rt->rt.metronome().intoTake.store(on != 0); }
int  lepp_metronome_in_take(LeppRuntime* rt) { return (rt && rt->rt.metronome().intoTake.load()) ? 1 : 0; }
int lepp_fx_slot_add(LeppRuntime* rt, int clip, const char* name) {
    if (!rt || !name) return 0;
    std::string err;
    const size_t id = rt->rt.slotAddEffect(clip, name, "", err);
    if (!id) return fail(rt, err);
    ok(rt);
    return (int)id;
}
int lepp_fx_slot_add_vst3(LeppRuntime* rt, int clip, const char* path, const char* cls) {
    if (!rt || !path || !cls) return 0;
    std::string err;
    const size_t id = rt->rt.slotAddEffect(clip, cls, path, err);
    if (!id) return fail(rt, err);
    ok(rt);
    return (int)id;
}
int lepp_fx_slot_count(LeppRuntime* rt, int clip) { return rt ? (int)rt->rt.slotEffects(clip).size() : 0; }
int lepp_fx_slot_id(LeppRuntime* rt, int clip, int index) {
    if (!rt) return 0;
    const auto v = rt->rt.slotEffects(clip);
    return index >= 0 && index < (int)v.size() ? (int)v[(size_t)index] : 0;
}
const char* lepp_fx_slot_name(LeppRuntime* rt, int id) { t_fxName = rt ? rt->rt.effectName((size_t)id) : ""; return t_fxName.c_str(); }
void lepp_arr_set_into_take(LeppRuntime* rt, int id, int on) { if (auto* c = clipOf(rt, id)) c->intoTake.store(on != 0); }
int  lepp_arr_into_take(LeppRuntime* rt, int id) { auto* c = clipOf(rt, id); return (c && c->intoTake.load()) ? 1 : 0; }
long long lepp_arr_trim_in(LeppRuntime* rt, int id) { auto* c = clipOf(rt, id); return c ? c->trimIn.load() : 0; }
int lepp_arr_split(LeppRuntime* rt, int id, long long f) {
    if (!rt) return 0;
    std::string err;
    const int n = rt->rt.arrSplit(id, f, err);
    if (!n) return fail(rt, err);
    ok(rt);
    return n;
}
int lepp_arr_crop(LeppRuntime* rt, int id, long long a, long long b) { if (!rt) return 0; std::string err; return rt->rt.arrCrop(id, a, b, err) ? ok(rt) : fail(rt, err); }
int lepp_arr_cut(LeppRuntime* rt, int id, long long a, long long b) { if (!rt) return 0; std::string err; return rt->rt.arrCut(id, a, b, err) ? ok(rt) : fail(rt, err); }
int lepp_arr_merge(LeppRuntime* rt, const int* clips, int n) {
    if (!rt || !clips) return 0;
    std::string err;
    const int id = rt->rt.arrMerge(std::vector<int>(clips, clips + n), err);
    if (!id) return fail(rt, err);
    ok(rt);
    return id;
}
int lepp_arr_export(LeppRuntime* rt, const int* clips, int n, const char* path, int rate, int format) {
    if (!rt || !path) return 0;
    std::vector<int> list;
    if (clips && n > 0) list.assign(clips, clips + n);
    std::string err;
    return rt->rt.arrExport(list, path, rate, format, err) ? ok(rt) : fail(rt, err);
}
int lepp_arr_export_state(LeppRuntime* rt) { return rt ? rt->rt.exportState() : 0; }
const char* lepp_arr_export_message(LeppRuntime* rt) { t_exportMsg = rt ? rt->rt.exportMessage() : ""; return t_exportMsg.c_str(); }
namespace { std::shared_ptr<MidiDeck> deckOf(LeppRuntime* rt, int group) { IMusicEngine* e = rt ? rt->rt.groupEngine(group) : nullptr; return e ? e->midiDeck : nullptr; } }
int lepp_deck_load(LeppRuntime* rt, int group, const char* path) {
    auto d = deckOf(rt, group);
    if (!d || !path) return fail(rt, "This engine has no MIDI deck.");
    std::string err;
    return d->load(path, err) ? ok(rt) : fail(rt, err);
}
void lepp_deck_play(LeppRuntime* rt, int group) { if (auto d = deckOf(rt, group)) d->play(); }
void lepp_deck_stop(LeppRuntime* rt, int group) { if (auto d = deckOf(rt, group)) d->stop(); }
int  lepp_deck_playing(LeppRuntime* rt, int group) { auto d = deckOf(rt, group); return d && d->playing() ? 1 : 0; }
void  lepp_card_set_latency_ms(LeppRuntime* rt, float ms) { if (rt) rt->rt.card().latencyMs.store(std::clamp(ms, 0.0f, 1000.0f)); }
float lepp_card_latency_ms(LeppRuntime* rt) { return rt ? rt->rt.card().latencyMs.load() : 0.0f; }
int   lepp_card_raw(LeppRuntime* rt) { return (rt && rt->rt.card().rawMode.load()) ? 1 : 0; }
long long lepp_card_lost(LeppRuntime* rt) { return rt ? (long long)rt->rt.card().lostFrames() : 0; }
int lepp_card_set_rate(LeppRuntime* rt, int hz) {
    if (!rt) return 0;
    auto& c = rt->rt.card();
    c.setCardRate(std::clamp(hz, 0, 384000));
    if (!c.isOpen()) return ok(rt);
    const auto dev = c.device();
    std::string err;
    return rt->rt.cardOpen(dev, err) ? ok(rt) : fail(rt, err);
}
int lepp_card_set_format(LeppRuntime* rt, int f) {
    if (!rt) return 0;
    auto& c = rt->rt.card();
    c.setFormat(std::clamp(f, 0, 5));
    if (!c.isOpen()) return ok(rt);
    const auto dev = c.device();
    std::string err;
    return rt->rt.cardOpen(dev, err) ? ok(rt) : fail(rt, err);
}
int lepp_card_format(LeppRuntime* rt) { return rt ? rt->rt.card().format() : 0; }
int lepp_card_opened_bits(LeppRuntime* rt) { return (rt && rt->rt.card().isOpen()) ? rt->rt.card().openedBits.load() : 0; }
int lepp_card_opened_float(LeppRuntime* rt) { return (rt && rt->rt.card().isOpen() && rt->rt.card().openedFloat.load()) ? 1 : 0; }
int lepp_card_rate(LeppRuntime* rt) { return rt ? rt->rt.card().cardRate() : 0; }
int lepp_card_capture_rate(LeppRuntime* rt) { return (rt && rt->rt.card().isOpen()) ? rt->rt.card().captureRate.load() : 0; }
int lepp_card_exclusive(LeppRuntime* rt) { return (rt && rt->rt.card().isOpen() && rt->rt.card().exclusiveMode.load()) ? 1 : 0; }
long long lepp_card_underruns(LeppRuntime* rt) { return rt ? (long long)rt->rt.card().underruns() : 0; }
float lepp_card_drift_ppm(LeppRuntime* rt) { return rt ? (float)rt->rt.card().driftPpm() : 0.0f; }
float lepp_card_buffer_ms(LeppRuntime* rt) { return rt ? (float)rt->rt.card().bufferMs() : 0.0f; }
void lepp_card_refresh(LeppRuntime* rt) { if (rt) rt->rt.cardRefreshDevices(); }

// ── The take editor ──────────────────────────────────────────────────────
long long lepp_take_track_read(LeppRuntime* rt, int id, int track, long long start, long long frames, float* out) {
    return rt ? rt->rt.takeRead(id, track, start, frames, out) : 0;
}
int lepp_take_track_rate(LeppRuntime* rt, int id, int track) { return rt ? rt->rt.takeRate(id, track) : 0; }
int lepp_take_add_audio(LeppRuntime* rt, const char* name, int rate, const float* st, long long frames) {
    if (!rt) return 0;
    const int id = rt->rt.takeAddAudio(name ? name : "Edited", rate, st, frames, "edited in the take editor");
    return id ? (ok(rt), id) : fail(rt, "Nothing to add.");
}
int lepp_take_replace_track(LeppRuntime* rt, int id, int track, const float* st, long long frames) {
    if (!rt) return 0;
    std::string err;
    return rt->rt.takeReplaceTrack(id, track, st, frames, err) ? ok(rt) : fail(rt, err);
}

int lepp_arr_merge_keep(LeppRuntime* rt, const int* clips, int count) {
    if (!rt || !clips) return 0;
    std::string err;
    const int id = rt->rt.arrMerge(std::vector<int>(clips, clips + std::max(0, count)), err, true);
    return id ? (ok(rt), id) : fail(rt, err);
}
void lepp_store_set_rate(LeppRuntime* rt, int hz) { if (rt) rt->rt.setStoreRate(std::clamp(hz, 0, 384000)); }
int lepp_live_input_rate(LeppRuntime* rt) { auto& b = LiveAudioBus::instance(); return (rt && b.isActive() && !b.hasDirectProducer()) ? (int)b.inputRate() : 0; }
