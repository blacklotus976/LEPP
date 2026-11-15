// lepp_midieditor.exe -- the MIDI editor window. One process per open editor (raylib
// owns one window and one GL context per process). It owns the song and plays it on its
// own thread; notes reach the engines over shared memory.
//
//   lepp_midieditor.exe <shared-memory-name>      started by MidiEditorGame in lepp.dll
//   lepp_midieditor.exe [--load x.mid] [...]      alone: edits, no sound (see the test flags below)
#include "App.h"
#include "Os.h"
#include "rlgl.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <tuple>
#include <thread>

using namespace ui;
using namespace med;

App G;
extern bool paperFocus;
void timelineFit();

static const char* kAutosave = "midieditor_autosave.lmid";
static const char* kBridge = "midieditor_bridge.lmproj";

// ── Song changes ─────────────────────────────────────────────────────────────
void snapshot() {
    G.undo.push_back(G.doc);
    G.redo.clear();
    // Keep memory small on a small machine: about 64 MB of history, at least 3 steps.
    size_t bytes = 0;
    for (const Doc& d : G.undo) bytes += d.noteCount() * sizeof(Note) + 4096;
    while (G.undo.size() > 3 && (bytes > 64u * 1024u * 1024u || G.undo.size() > 200)) {
        bytes -= G.undo.front().noteCount() * sizeof(Note) + 4096;
        G.undo.erase(G.undo.begin());
    }
}
void changed() {
    ++G.version;
    G.dirty = true;
    G.lastEditTime = GetTime();
    timelineInvalidate();
}
static void restore(Doc&& d) {
    const std::string path = G.doc.path;
    G.doc = std::move(d);
    G.doc.path = path;
    G.doc.rebuildTime();
    changed();
    syncRoutes();
}
void doUndo() {
    if (G.undo.empty()) { say("Nothing to undo"); return; }
    G.redo.push_back(G.doc);
    Doc d = std::move(G.undo.back()); G.undo.pop_back();
    restore(std::move(d));
}
void doRedo() {
    if (G.redo.empty()) { say("Nothing to redo"); return; }
    G.undo.push_back(G.doc);
    Doc d = std::move(G.redo.back()); G.redo.pop_back();
    restore(std::move(d));
}
void say(const std::string& s, double seconds) { G.status = s; G.statusUntil = GetTime() + seconds; }
int ensureActiveLayer() {
    Doc& d = G.doc;
    if (d.layers.empty()) { G.activeLayer = d.addLayer("Channel 1", 0, false); d.routeLayer(G.activeLayer, G.routes.empty() ? 16 : G.routes.front().channels); syncRoutes(); }
    G.activeLayer = std::clamp(G.activeLayer, 0, (int)d.layers.size() - 1);
    // Writing goes where you said, even to a channel out of sight: that brings it into view.
    Layer& active = d.layers[(size_t)G.activeLayer];
    if (active.hidden || !active.editing) { active.hidden = false; active.editing = true; ++G.version; }
    return G.activeLayer;
}
Lane& targetLaneRef() {
    Lane* l = G.doc.findLane(G.targetLane);
    return l ? *l : G.doc.root;
}
tonal::Scale currentScaleAt(double beat) {
    const auto s = G.doc.scalesOfBar(G.doc.barAt(beat));
    return s.empty() ? tonal::Scale{ 0, tonal::Maj } : s[0];
}

// ── The link to the engines ──────────────────────────────────────────────────
void sendNote(int group, int channel, int pitch, float vel) {
    if (!G.link) return;
    std::lock_guard<std::mutex> lk(G.linkMutex);
    medlink::Shared& s = *G.link;
    const int32_t w = s.noteWrite;
    // Host not draining: a new note may be dropped, a release may not, or it would ring for ever.
    for (int tries = 0; w - s.noteRead >= medlink::kNoteSlots; ++tries) {
        if (vel > 0.0f || tries > 20) return;
        os::sleepMs(1);
    }
    s.notes[(uint32_t)w & (medlink::kNoteSlots - 1)] = medlink::NoteMsg{ group, (int16_t)channel, (int16_t)pitch, vel };
    std::atomic_thread_fence(std::memory_order_release);
    s.noteWrite = w + 1;
    os::notifyLink(G.link);
}
void sendCmd(int kind, int a, int b, int c, float f, const char* text) {
    if (!G.link) return;
    medlink::Shared& s = *G.link;
    const int32_t w = s.cmdWrite;
    if (w - s.cmdRead >= medlink::kCmdSlots) return;
    medlink::Cmd& m = s.cmds[(uint32_t)w & (medlink::kCmdSlots - 1)];
    m = medlink::Cmd{ kind, a, b, c, f, {} };
    if (text) strncpy_s(m.text, text, _TRUNCATE);
    std::atomic_thread_fence(std::memory_order_release);
    s.cmdWrite = w + 1;
    os::notifyLink(G.link);
}
void previewNote(int layer, int pitch, bool on) {
    if (layer < 0 || layer >= (int)G.doc.layers.size() || G.player.playing()) return;
    const Layer& l = G.doc.layers[(size_t)layer];
    sendNote(l.group, l.channel, pitch, on ? 0.8f : 0.0f);
}
static std::map<std::pair<int, int>, int> sentPreset;
void syncRoutes() {
    for (const Layer& l : G.doc.layers) {
        if (l.drum) continue;
        const auto key = std::make_pair(l.group, l.channel);
        auto it = sentPreset.find(key);
        if (it == sentPreset.end() || it->second != l.program) {
            sendCmd(medlink::SetPreset, l.group, l.channel, l.program, 0, nullptr);
            sentPreset[key] = l.program;
        }
    }
    G.compiledVersion = 0;
}
void setChannelVolumeFor(int layer) {
    const Layer& l = G.doc.layers[(size_t)layer];
    int sharing = 0;
    for (const Layer& o : G.doc.layers) if (o.group == l.group && o.channel == l.channel) ++sharing;
    // A channel of its own moves at once, held notes too. A shared one scales new notes.
    if (sharing == 1) sendCmd(medlink::SetVolume, l.group, l.channel, 0, std::min(1.0f, l.gain), nullptr);
}
void applyLayerLive() {
    const Doc& d = G.doc;
    for (int i = 0; i < (int)d.layers.size() && i < Player::kMaxLayers; ++i) G.player.setLayerLive(i, d.layerAudible(i), d.layers[(size_t)i].gain);
}
static void readRoutes() {
    if (!G.link) { if (G.routes.empty()) G.routes.push_back({ 0, 16 }); return; }
    if (G.routeSeen == G.link->routeSeq) return;
    G.routeSeen = G.link->routeSeq;
    G.routes.clear();
    for (int i = 0; i < G.link->routeCount; ++i) G.routes.push_back({ G.link->routes[i].group, G.link->routes[i].channels });
    sentPreset.clear();
    syncRoutes();
}

// ── Files ────────────────────────────────────────────────────────────────────
// The blocks still ahead of a position, nested ones under the variant that plays.
static void blocksAhead(Lane& l, int depth, double from, std::vector<std::pair<Branch*, int>>& out) {
    for (Branch& b : l.branches) {
        if (b.lanes.empty()) continue;
        if (b.end > from + 1e-6) out.push_back({ &b, depth });
        blocksAhead(b.lanes[(size_t)std::clamp(b.playedLane(), 0, (int)b.lanes.size() - 1)], depth + 1, from, out);
    }
}
static double editStep() { return G.gridBeats > 0 ? G.gridBeats : 0.25; }
void selectionAction(const std::string& w) {
    Doc& d = G.doc;
    if (d.selectedCount() == 0) return;
    snapshot();
    if (w == "pitch-12") d.transposeSelected(-12); else if (w == "pitch-1") d.transposeSelected(-1);
    else if (w == "pitch+1") d.transposeSelected(1); else if (w == "pitch+12") d.transposeSelected(12);
    else if (w == "time-") d.shiftSelected(-editStep()); else if (w == "time+") d.shiftSelected(editStep());
    else if (w == "shorter") d.lengthenSelected(-editStep()); else if (w == "longer") d.lengthenSelected(editStep());
    else if (w == "half") d.scaleLengthSelected(0.5); else if (w == "double") d.scaleLengthSelected(2.0);
    else if (w == "quantize") d.quantizeSelected(G.gridBeats > 0 ? G.gridBeats : 0.25);
    else if (w == "vel-") d.velocitySelected(-10); else if (w == "vel+") d.velocitySelected(10);
    else if (w == "delete") d.deleteSelected();
    else if (w == "duplicate") {
        double a = 1e18, z = 0;
        d.forEachLane([&](const Lane& l) { for (const Note& n : l.notes) if (n.sel) { a = std::min(a, n.start); z = std::max(z, n.end()); } });
        const std::vector<Note> clip = d.copySelected();
        d.clearSelection();
        d.pasteAt(targetLaneRef(), clip, z);
    }
    changed();
}
std::vector<Item> selectionMenu() {
    std::vector<Item> m;
    const auto add = [&](const char* label, const char* w, const char* keys = "") { const std::string what = w; m.push_back(Item(label, [what] { selectionAction(what); }, keys)); };
    m.push_back(Item("Amp override...", [] { snapshot(); G.modal = App::Modal::AmpEdit; }));
    add("Octave up", "pitch+12"); add("Octave down", "pitch-12"); add("Twice as long", "double"); add("Half as long", "half");
    add("Quantize to grid", "quantize"); add("Duplicate after", "duplicate");
    if (G.doc.selectedCount() > 0) m.push_back(Item("Filter time to selection", [] {
        double a = 1e18, z = 0;
        G.doc.forEachLane([&](const Lane& l) { for (const Note& n : l.notes) if (n.sel) { a = std::min(a, n.start); z = std::max(z, n.end()); } });
        G.filterOn = true; G.filterA = a; G.filterB = z;
    }));
    return m;
}
void requestPlay() {
    std::vector<std::pair<Branch*, int>> ahead;
    blocksAhead(G.doc.root, 0, G.doc.secToBeat(G.player.positionSec()), ahead);
    if (G.askBeforePlay && !ahead.empty()) G.modal = App::Modal::PlayChoice;
    else G.player.play();
}
void newDoc() {
    snapshot();
    G.player.pause(); G.player.seek(0);
    G.doc = Doc();
    G.activeLayer = 0; G.targetLane = 1;
    changed();
    resetViewForSong();
}
// Classic's file has only pitch, time and channel. What it can't hold comes back from the
// autosave taken when the song left for Classic; notes changed there keep their new shape.
static void restoreAfterClassic() {
    Doc keep; std::string err;
    if (!keep.loadProject(kAutosave, err)) return;
    Doc& d = G.doc;
    d.homes = keep.homes; d.params = keep.params; d.barProps = keep.barProps;
    d.tempo = keep.tempo; d.meters = keep.meters; d.title = keep.title;
    for (Layer& l : d.layers)
        for (const Layer& k : keep.layers)
            if (k.midiChannel == l.midiChannel && k.source == l.source) {
                l.name = k.name; l.program = k.program; l.drum = k.drum; l.group = k.group; l.channel = k.channel;
                l.color = k.color; l.gain = k.gain; l.mute = k.mute; l.solo = k.solo; l.hidden = k.hidden; l.editing = k.editing; l.baseOctave = k.baseOctave;
                break;
            }
    std::map<std::pair<int, long long>, int> vel;
    keep.forEachLane([&](const Lane& x) { for (const Note& n : x.notes) vel[{ (int)n.pitch, std::llround(n.start * 1000.0) }] = n.vel; });
    d.forEachLane([&](Lane& x) { for (Note& n : x.notes) { auto it = vel.find({ (int)n.pitch, std::llround(n.start * 1000.0) }); if (it != vel.end()) n.vel = (uint8_t)it->second; } });
    d.rebuildTime();
    changed();
    syncRoutes();
}
static void askBeforeClosing() {
    if (!G.dirty) { G.quit = true; return; }
    G.closePending = true;
    G.modal = App::Modal::ConfirmClose;
    if (IsWindowMinimized()) RestoreWindow();
    SetWindowFocused();
}
static void viewToDoc() {
    ViewState& v = G.doc.view;
    v.folded.assign(G.foldedBranches.begin(), G.foldedBranches.end());
    v.grid = G.gridBeats; v.snapScale = G.snapScale; v.askBeforePlay = G.askBeforePlay; v.linkScroll = G.linkScroll;
    v.active = G.activeLayer; v.position = G.player.positionSec();
    v.filterOn = G.filterOn; v.filterA = G.filterA; v.filterB = G.filterB;
}
static void viewFromDoc() {
    const ViewState& v = G.doc.view;
    G.foldedBranches = std::set<int>(v.folded.begin(), v.folded.end());
    G.gridBeats = v.grid; G.snapScale = v.snapScale; G.askBeforePlay = v.askBeforePlay; G.linkScroll = v.linkScroll;
    G.activeLayer = std::clamp(v.active, 0, std::max(0, (int)G.doc.layers.size() - 1));
    G.player.seek(v.position);
    G.filterOn = v.filterOn; G.filterA = v.filterA; G.filterB = v.filterB;
}
// A project opens exactly as it was stored: its routes, octaves and choices are not worked out again.
static void afterOpenProject() {
    G.player.pause(); G.targetLane = 1;
    changed();
    syncRoutes();
    resetViewForSong();
    viewFromDoc();
    G.dirty = false;
}
static void afterLoad() {
    G.player.pause(); G.player.seek(0);
    Doc& d = G.doc;
    G.activeLayer = 0; G.targetLane = 1;
    // Every instrument is written around the octave it mostly plays in.
    std::vector<double> sum(d.layers.size(), 0.0), cnt(d.layers.size(), 0.0);
    d.forEachLane([&](const Lane& l) { for (const Note& n : l.notes) if (n.layer < sum.size()) { sum[n.layer] += n.pitch; cnt[n.layer] += 1; } });
    for (size_t i = 0; i < d.layers.size(); ++i) if (cnt[i] > 0) d.layers[i].baseOctave = std::clamp((int)(sum[i] / cnt[i]) / 12 - 1, 0, 8);
    d.autoRoute(G.routes.empty() ? 16 : G.routes.front().channels);
    changed();
    syncRoutes();
    resetViewForSong();
    G.dirty = false;   // what was just opened is not a change
}
void loadMidi(const std::string& path) {
    snapshot();
    std::string err;
    const double t0 = GetTime();
    if (!G.doc.importMidi(path, ImportMode::Replace, err)) { G.undo.pop_back(); say(err); return; }
    afterLoad();
    char b[160]; std::snprintf(b, sizeof(b), "Loaded %zu notes on %zu channels in %.0f ms", G.doc.noteCount(), G.doc.layers.size(), (GetTime() - t0) * 1000.0);
    say(b);
}
static std::vector<int> mergeOpen;   // blocks waiting to be settled
static int mergeIndex = 0, mergeChannel = -1;
static bool merge3D = false;
static void addMidi(const std::string& path, ImportMode mode, const std::vector<ImportPick>* picks = nullptr) {
    snapshot();
    std::string err;
    const size_t firstNew = G.doc.layers.size();
    if (!G.doc.importMidi(path, mode, err, picks)) { G.undo.pop_back(); say(err); return; }
    Doc& d = G.doc;
    // Only the new channels look for a place; what you already routed stays.
    for (size_t i = firstNew; i < d.layers.size(); ++i) {
        if (d.layers[i].channel < 0) { d.layers[i].channel = 0; d.routeLayer((int)i, G.routes.empty() ? 16 : G.routes.front().channels); }
        // Their octave for the paper, from their own notes.
        double sum = 0, cnt = 0;
        d.forEachLane([&](const Lane& l) { for (const Note& n : l.notes) if (n.layer == i) { sum += n.pitch; cnt += 1; } });
        if (cnt > 0) d.layers[i].baseOctave = std::clamp((int)(sum / cnt) / 12 - 1, 0, 8);
    }
    changed();
    syncRoutes();
    if (!d.lastConflicts.empty()) {
        mergeOpen = d.lastConflicts;
        mergeIndex = 0;
        G.modal = App::Modal::MergeEditor;
    } else say("Added. " + std::to_string(d.layers.size()) + " channels now.");
}
static void saveProjectTo(const std::string& path) {
    viewToDoc();
    std::string err;
    if (G.doc.saveProject(path, err)) { G.doc.path = path; G.dirty = false; say("Project saved, with every variant"); }
    else say(err);
}
static void chooseSaveProject() {
    const std::string p = os::saveFile(G.doc.path.empty() ? (G.doc.title.empty() ? "song.lmid" : G.doc.title + ".lmid") : G.doc.path, "LEPP MIDI project (*.lmid)\0*.lmid\0", "lmid", "Save project");
    if (!p.empty()) saveProjectTo(p);
}
static void openProject() {
    const std::string p = os::openFile("LEPP MIDI project (*.lmid;*.lmproj)\0*.lmid;*.lmproj\0All files\0*.*\0", "Open project");
    if (p.empty()) return;
    snapshot();
    std::string err;
    if (!G.doc.loadProject(p, err)) { G.undo.pop_back(); say(err); return; }
    afterOpenProject();
    say("Opened " + p);
}
// ── Export: MIDI, WAV, MP3 ───────────────────────────────────────────────────
static int exportFormat = 0;          // 0 midi, 1 wav, 2 mp3, 3 paper pdf
static int exportRate = 48000;
static bool exportFiltered = false;
static std::thread g_render;
static std::atomic<int> exportState{0};   // 0 choosing, 1 rendering, 2 finished
static std::atomic<float> exportProgress{0.f};
static std::atomic<bool> exportCancel{false};
static std::string exportResult, exportPath, soundfontPath;
static void startExport() {
    exportState = 0;
    exportFiltered = G.filterOn;
    G.modal = App::Modal::Export;
}
static std::string findSoundfont() {
    if (!soundfontPath.empty() && os::fileExists(soundfontPath)) return soundfontPath;
    for (const std::string& where : { std::string(GetApplicationDirectory()) + "lepp_soundfont.txt", std::string("lepp_soundfont.txt") }) {
        std::ifstream f(std::filesystem::u8path(where));
        std::string line;
        if (f && std::getline(f, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (os::fileExists(line)) return soundfontPath = line;
        }
    }
    return std::string();
}
// The lowest limit among the engines in use: above it they would be asked for what they can't do.
static int engineRateFor(const Doc& doc, int finalRate) {
    int rate = finalRate, fixed = 0;
    if (G.link) for (int i = 0; i < G.link->routeCount; ++i) {
        bool used = G.link->routes[i].group == 0;
        for (const Layer& l : doc.layers) if (l.group == G.link->routes[i].group) used = true;
        if (used && G.link->routes[i].maxRate > 0) rate = std::min(rate, (int)G.link->routes[i].maxRate);
        if (used && G.link->routes[i].fixedRate > 0) fixed = G.link->routes[i].fixedRate;
    }
    return fixed > 0 ? fixed : rate;   // an engine with one true rate decides for the whole mix
}
// The song for the real engines: the same routes and the same retriggering as live playback.
static bool writeRenderJob(const Doc& doc, const std::string& path, int rate, double a, double z, std::string& err) {
    const std::vector<RouteInfo> routes = G.routes;
    const bool ranged = a >= 0.0 && z > a;
    const double offset = ranged ? doc.beatToSec(a) : 0.0;
    std::vector<const Note*> notes; doc.collectPlayed(notes, true);
    struct Ev { double sec; int g, c, p; float v; };
    std::vector<Ev> evs;
    const auto routeOf = [&](const Layer& l, int& g, int& c) {
        g = l.group; int chans = 16; bool found = routes.empty();
        for (const RouteInfo& r : routes) if (r.group == g) { chans = std::max(1, r.channels); found = true; }
        if (!found) { g = 0; for (const RouteInfo& r : routes) if (r.group == 0) chans = std::max(1, r.channels); }
        c = std::clamp(l.channel, 0, chans - 1);
    };
    double end = 0.0;
    struct Raw { double sec; int layer, pitch; float v; bool on; };
    std::vector<Raw> raw;
    for (const Note* n : notes) {
        if (n->layer >= doc.layers.size() || !doc.layerAudible(n->layer)) continue;
        if (ranged && (n->start < a - 1e-6 || n->start >= z)) continue;
        const double s0 = doc.beatToSec(n->start) - offset, s1 = std::max(s0 + 0.001, doc.beatToSec(ranged ? std::min(n->end(), z) : n->end()) - offset);
        raw.push_back({ s0, n->layer, n->pitch, std::min(1.f, (float)n->playVel() / 127.f * doc.layers[n->layer].gain), true });
        raw.push_back({ s1, n->layer, n->pitch, 0.f, false });
        end = std::max(end, s1);
    }
    if (raw.empty()) { err = "There is nothing to render here."; return false; }
    std::stable_sort(raw.begin(), raw.end(), [](const Raw& x, const Raw& y) { return x.sec != y.sec ? x.sec < y.sec : (x.on != y.on ? !x.on : false); });
    std::map<std::tuple<int, int, int>, int> held;
    for (const Raw& r : raw) {
        int g, c; routeOf(doc.layers[(size_t)r.layer], g, c);
        int& count = held[{ g, c, r.pitch }];
        if (r.on) { if (count++ > 0) evs.push_back({ r.sec, g, c, r.pitch, 0.f }); evs.push_back({ r.sec, g, c, r.pitch, r.v }); }
        else if (count > 0 && --count == 0) evs.push_back({ r.sec, g, c, r.pitch, 0.f });
    }
    std::ofstream f(std::filesystem::u8path(path));
    if (!f) { err = "Could not write the render job."; return false; }
    f.precision(12);
    f << "rate " << rate << "\nend " << end << "\n";
    for (const Layer& l : doc.layers) { int g, c; routeOf(l, g, c); if (!l.drum) f << "preset " << g << " " << c << " " << l.program << "\n"; }
    for (const Ev& e : evs) f << "note " << e.sec << " " << e.g << " " << e.c << " " << e.p << " " << e.v << "\n";
    return f.good();
}
// The work itself; on a thread from the dialog, directly from the test flag.
static void exportTo(const Doc& doc, const std::string& path, int format, double a, double z, const std::string& sf, int finalRateIn) {
    std::string err;
    bool ok = false;
    const int finalRate = format == 2 ? std::min(finalRateIn, 48000) : finalRateIn;   // MP3 stops at 48 kHz
    if (format == 0) ok = doc.exportMidi(path, err, a, z);
    else if (format == 3) ok = false;
    else if (G.link) {
        // Through the loaded engines and their effects, silently, in a private copy.
        const int engineRate = engineRateFor(doc, finalRate);
        std::error_code ec;
        const std::u8string jobU = (std::filesystem::temp_directory_path(ec) / ("lepp_render_" + std::to_string((long long)(GetTime() * 1000)) + ".txt")).u8string();
        const std::string jobPath(reinterpret_cast<const char*>(jobU.data()), jobU.size());
        if (writeRenderJob(doc, jobPath, engineRate, a, z, err)) {
            medlink::Shared& s = *G.link;
            strncpy_s(s.jobPath, jobPath.c_str(), _TRUNCATE);
            s.renderCancel = 0; s.renderState = 0;
            sendCmd(medlink::RenderJob, 0, 0, 0, 0.f, nullptr);
            for (int waited = 0; s.renderState == 0 && waited < 5000; ++waited) os::sleepMs(2);
            while (s.renderState == 1) {
                if (exportCancel.load()) s.renderCancel = 1;
                exportProgress = s.renderProgress * 0.9f;
                os::sleepMs(20);
            }
            if (s.renderState == 2) {
                std::ifstream in(std::filesystem::u8path(jobPath + ".raw"), std::ios::binary | std::ios::ate);
                const size_t bytes = in ? (size_t)in.tellg() : 0;
                std::vector<float> audio(bytes / sizeof(float));
                in.seekg(0); in.read((char*)audio.data(), (std::streamsize)(audio.size() * sizeof(float)));
                in.close();
                size_t last = audio.size();
                while (last > 2 && std::fabs(audio[last - 1]) < 1.f / 32768.f) --last;
                audio.resize(last & ~(size_t)1);
                exportProgress = 0.92f;
                audio = resampleStereo(audio, engineRate, finalRate);
                exportProgress = 0.97f;
                if (format == 1) ok = writeWav24(path, audio, finalRate, err);
                else {
                    std::vector<short> pcm(audio.size());
                    for (size_t i = 0; i < audio.size(); ++i) pcm[i] = (short)std::lround(std::clamp(audio[i], -1.f, 1.f) * 32767.f);
                    ok = os::writeMp3(path, pcm, finalRate, err);
                }
            } else if (s.renderState == 3) err = s.renderError; else err = "The engines did not answer.";
            std::filesystem::remove(std::filesystem::u8path(jobPath), ec);
            std::filesystem::remove(std::filesystem::u8path(jobPath + ".raw"), ec);
        }
    } else {
        RenderOptions o; o.soundfont = sf; o.fromBeat = a; o.toBeat = z; o.rate = finalRate; o.progress = &exportProgress; o.cancel = &exportCancel;
        std::vector<int16_t> pcm;
        ok = renderAudio(doc, o, pcm, err);
        if (ok) ok = format == 1 ? writeWav(path, pcm, o.rate, err) : os::writeMp3(path, std::vector<short>(pcm.begin(), pcm.end()), o.rate, err);
    }
    exportResult = ok ? "" : (err.empty() ? std::string("The export failed.") : err);
}
static std::thread g_saver;
static std::atomic<bool> g_saving{false};
static void autosaveIfNeeded(bool force) {
    if (!G.dirty) return;
    const double now = GetTime();
    if (!force && (now - G.lastAutosave < 20.0 || now - G.lastEditTime < 1.0)) return;
    if (g_saving.load()) return;
    G.lastAutosave = now;
    if (g_saver.joinable()) g_saver.join();
    viewToDoc();
    auto copy = std::make_shared<Doc>(G.doc);
    if (force) { std::string err; copy->saveProject(kAutosave, err); return; }
    g_saving.store(true);
    g_saver = std::thread([copy] { std::string err; copy->saveProject(kAutosave, err); g_saving.store(false); });
}

// ── Menus built on demand ────────────────────────────────────────────────────
std::vector<Item> chordMenu(Lane* lane, int noteId) {
    std::vector<Item> items;
    const int laneId = lane->id;
    const auto write = [laneId, noteId](std::vector<int> offsets) {
        snapshot();
        if (Lane* l = G.doc.findLane(laneId)) { G.doc.toChord(*l, noteId, offsets); changed(); }
    };
    if (!G.doc.homes.empty()) {
        // Built on this note, from the notes of the scale.
        Note* n = nullptr;
        for (Note& x : lane->notes) if (x.id == noteId) n = &x;
        if (n) {
            const tonal::Scale sc = currentScaleAt(n->start);
            int deg = -1;
            for (int i = 0; i < 7; ++i) if (sc.degree(i) == n->pitch % 12) deg = i;
            if (deg >= 0) {
                const auto stack = [sc, deg](std::vector<int> degs) {
                    std::vector<int> out;
                    const int rootPc = sc.degree(deg);
                    for (int k : degs) { int pc = sc.degree(deg + k); int off = ((pc - rootPc) % 12 + 12) % 12; if (k >= 7) off += 12; out.push_back(off); }
                    return out;
                };
                items.push_back(Item("Triad of the scale", [write, stack] { write(stack({ 0, 2, 4 })); }));
                items.push_back(Item("Seventh of the scale", [write, stack] { write(stack({ 0, 2, 4, 6 })); }));
                items.push_back(Item::sep());
            }
        }
    }
    for (const ChordShape& s : chordShapes()) {
        const std::vector<int> offs = s.offsets;
        items.push_back(Item(s.label, [write, offs] { write(offs); }));
    }
    return items;
}
static void setGrid(double beats) { G.gridBeats = beats; }
static void togglePane(bool& flag);

// ── Add MIDI: what is in the file, and where each part goes ──────────────────
static std::vector<MidiPart> addParts;
static std::vector<ImportPick> addPicks;
static ImportMode addMode = ImportMode::Layered;
static double addBpm = 120.0;
static float addScroll = 0;
static void openAddMidi(const std::string& path) {
    std::string err;
    if (!Doc::scanMidi(path, addParts, addBpm, err)) { say(err); return; }
    addPicks.assign(addParts.size(), ImportPick{});
    G.modalPath = path;
    addScroll = 0;
    G.modal = App::Modal::AddMidi;
}
static std::vector<Item> fileMenu() {
    std::vector<Item> m;
    m.push_back(Item("New", [] { newDoc(); }));
    m.push_back(Item("Load MIDI...", [] { const std::string p = os::openFile("MIDI files (*.mid;*.midi)\0*.mid;*.midi\0All files\0*.*\0", "Load MIDI (replaces the song)"); if (!p.empty()) loadMidi(p); }, "Ctrl+O"));
    m.push_back(Item("Add MIDI...", [] { const std::string p = os::openFile("MIDI files (*.mid;*.midi)\0*.mid;*.midi\0All files\0*.*\0", "Add MIDI to the song"); if (!p.empty()) openAddMidi(p); }));
    m.push_back(Item("Export (MIDI, WAV, MP3)...", [] { startExport(); }, "Ctrl+E"));
    m.push_back(Item::sep());
    m.push_back(Item("Export paper as PDF...", [] { exportPaperPdf(); }));
    m.push_back(Item("Open project...", [] { openProject(); }));
    m.push_back(Item("Save project", [] { if (G.doc.path.empty()) chooseSaveProject(); else saveProjectTo(G.doc.path); }, "Ctrl+S"));
    m.push_back(Item("Save project as...", [] { chooseSaveProject(); }));
    m.push_back(Item::sep());
    m.push_back(Item("Classic look (the older editor)", [] {
        G.doc.saveLegacyProject(kBridge);
        std::string err; G.doc.saveProject(kAutosave, err); G.dirty = false;
        if (G.link) G.link->switchRequest = G.link->switchRequest + 1;
    }, "", G.link != nullptr));
    m.push_back(Item("Close", [] { askBeforeClosing(); }));
    return m;
}
static void selectAllWorking() {
    G.doc.forEachLane([](Lane& l) { for (Note& n : l.notes) if (n.layer < G.doc.layers.size() && G.doc.layers[n.layer].editing && !G.doc.layers[n.layer].hidden && (!G.filterOn || (n.start < G.filterB && n.end() > G.filterA))) n.sel = true; });
}
static std::vector<Item> editMenu() {
    std::vector<Item> m;
    const bool sel = G.doc.selectedCount() > 0;
    m.push_back(Item("Undo", [] { doUndo(); }, "Ctrl+Z", !G.undo.empty()));
    m.push_back(Item("Redo", [] { doRedo(); }, "Ctrl+Y", !G.redo.empty()));
    m.push_back(Item::sep());
    m.push_back(Item("Copy", [] { G.clipboard = G.doc.copySelected(); }, "Ctrl+C", sel));
    m.push_back(Item("Cut", [] { G.clipboard = G.doc.copySelected(); snapshot(); G.doc.deleteSelected(); changed(); }, "Ctrl+X", sel));
    m.push_back(Item("Paste at the cursor", [] { snapshot(); G.doc.pasteAt(targetLaneRef(), G.clipboard, timelineCursorBeat()); changed(); }, "Ctrl+V", !G.clipboard.empty()));
    m.push_back(Item("Delete", [] { snapshot(); G.doc.deleteSelected(); changed(); }, "Del", sel));
    m.push_back(Item("Select all I work on", [] { selectAllWorking(); }, "Ctrl+A"));
    m.push_back(Item::sep());
    for (const Item& it : selectionMenu()) { Item c = it; c.enabled = sel; m.push_back(c); }
    m.push_back(Item::sep());
    m.push_back(Item("Make selected notes parallel", [] {
        snapshot();
        Lane* with = nullptr;
        G.doc.forEachLane([&](Lane& l) { if (!with) for (const Note& n : l.notes) if (n.sel) { with = &l; break; } });
        if (with && G.doc.makeParallel(*with) >= 0) { changed(); say("The selected notes are variant A. Write another version in B."); }
    }, "P", sel));
    return m;
}
static std::vector<Item> viewMenu() {
    std::vector<Item> m;
    m.push_back(Item("Timeline", [] { G.mainView = App::Main::Timeline; }, "", true, G.mainView == App::Main::Timeline));
    m.push_back(Item("3D cube of channels", [] { G.mainView = App::Main::Cube; }, "C", true, G.mainView == App::Main::Cube));
    m.push_back(Item::sep());
    m.push_back(Item("Paper (degrees)", [] { togglePane(G.showPaper); }, "", true, G.showPaper));
    m.push_back(Item("P T U E", [] { togglePane(G.showAnalysis); }, "", true, G.showAnalysis));
    m.push_back(Item("Channel bar", [] { G.showChannels = !G.showChannels; }, "", true, G.showChannels));
    m.push_back(Item::sep());
    m.push_back(Item("Show others faintly", [] { G.ghostOthers = !G.ghostOthers; }, "", true, G.ghostOthers));
    m.push_back(Item("Chords found", [] { G.showChords = !G.showChords; }, "", true, G.showChords));
    m.push_back(Item("Follow the playhead", [] { G.follow = !G.follow; }, "", true, G.follow));
    m.push_back(Item("Scroll paper and timeline together", [] { G.linkScroll = !G.linkScroll; }, "", true, G.linkScroll));
    m.push_back(Item("Fit the song to the view", [] { timelineFit(); }));
    m.push_back(Item("Clear time filter", [] { G.filterOn = false; }, "", G.filterOn));
    m.push_back(Item::sep());
    m.push_back(Item("Scales...", [] { G.modal = App::Modal::Scales; }));
    return m;
}
static std::vector<Item> gridMenu() {
    std::vector<Item> m;
    const struct { const char* n; double b; } opts[] = { { "None: free time", 0.0 }, { "Whole", 4.0 }, { "1/2", 2.0 }, { "1/4", 1.0 }, { "1/8", 0.5 }, { "1/16", 0.25 }, { "1/32", 0.125 },
                                                         { "1/4 triplet", 2.0 / 3 }, { "1/8 triplet", 1.0 / 3 }, { "1/16 triplet", 1.0 / 6 } };
    for (const auto& o : opts) { const double b = o.b; m.push_back(Item(o.n, [b] { setGrid(b); }, "", true, std::fabs(G.gridBeats - b) < 1e-6)); }
    m.push_back(Item::sep());
    m.push_back(Item("Keep notes in the scale", [] { G.snapScale = !G.snapScale; }, "", !G.doc.homes.empty(), G.snapScale));
    return m;
}
static std::vector<Item> enginesMenu() {
    std::vector<Item> m;
    if (G.link) for (int i = 0; i < G.link->routeCount; ++i) {
        const int group = G.link->routes[i].group;
        std::string label = std::string(group == 0 ? "Main: " : "Group: ") + G.link->routes[i].engine;
        if (G.link->routes[i].status[0]) label += "  (" + std::string(G.link->routes[i].status) + ")";
        m.push_back(Item(label, [group] { sendCmd(medlink::ShowEngineScreen, group, 0, 0, 0, nullptr); }));
    }
    if (!m.empty()) m.push_back(Item::sep());
    m.push_back(Item("Send a channel to an engine: right-click the channel", []() {}, "", false));
    return m;
}

// ── Panes that grow the window ───────────────────────────────────────────────
static float paperW = 0, analysisW = 0;
static const float kPaperWidth = 760, kAnalysisWidth = 640;
static int paperGrew = 0, analysisGrew = 0;
static void togglePane(bool& flag) {
    flag = !flag;
    if (flag && &flag == &G.showPaper) { G.linkBeat = timelineTopBeat(); G.linkFrom = 1; }
    const float dw = &flag == &G.showPaper ? kPaperWidth : kAnalysisWidth;
    int& grew = &flag == &G.showPaper ? paperGrew : analysisGrew;
    if (IsWindowMaximized() || IsWindowFullscreen()) { grew = 0; return; }
    const int want = flag ? GetScreenWidth() + (int)dw : GetScreenWidth() - grew;
    const int w = std::clamp(want, 900, os::monitorWorkWidth() - 8);
    grew = flag ? w - GetScreenWidth() : 0;
    if (w != GetScreenWidth()) {
        SetWindowSize(w, GetScreenHeight());
        const Vector2 p = GetWindowPosition();
        if (p.x + w > os::monitorWorkWidth()) SetWindowPosition(std::max(0, os::monitorWorkWidth() - w - 4), (int)p.y);
    }
}

// ── Modal screens ────────────────────────────────────────────────────────────
void openRoutePicker(int layer) { G.modal = App::Modal::Route; G.modalLayer = layer; }
void openProgramPicker(int layer) { G.modal = App::Modal::Program; G.modalLayer = layer; }

static std::map<int, int> pendingNewGroup;   // token -> layer
static int nextToken = 1;

static bool modalFrame(float w, float h, const std::string& title, Rectangle& inner) {
    block(Rectangle{ 0, 0, (float)GetScreenWidth(), (float)GetScreenHeight() });
    setOverlay(true);
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), rgb(0, 0, 0, 150));
    const Rectangle box{ (GetScreenWidth() - w) * 0.5f, (GetScreenHeight() - h) * 0.5f, w, h };
    DrawRectangleRounded(box, 0.02f, 6, T.panel);
    DrawRectangleRoundedLinesEx(box, 0.02f, 6, 1.f, T.line);
    text(title, box.x + 18, box.y + 12, 19, T.text, -1, true);
    inner = Rectangle{ box.x + 18, box.y + 44, w - 36, h - 62 };
    if (IsKeyPressed(KEY_ESCAPE)) { G.modal = App::Modal::None; setOverlay(false); return false; }
    return true;
}
void drawModals() {
    Doc& d = G.doc;
    if (G.modal == App::Modal::None) return;
    Rectangle in;
    if (G.modal == App::Modal::Program) {
        if (G.modalLayer < 0 || G.modalLayer >= (int)d.layers.size()) { G.modal = App::Modal::None; return; }
        Layer& l = d.layers[(size_t)G.modalLayer];
        if (!modalFrame(980, 700, "Sound of " + l.name, in)) return;
        if (button(Rectangle{ in.x, in.y, 120, 26 }, "Drums", l.drum)) { snapshot(); l.drum = !l.drum; if (l.drum) l.channel = 9; d.routeLayer(G.modalLayer, G.routes.empty() ? 16 : G.routes.front().channels); syncRoutes(); changed(); }
        const float cw = in.width / 4, ch = (in.height - 70) / 32;
        for (int p = 0; p < 128; ++p) {
            const Rectangle r{ in.x + (p / 32) * cw, in.y + 34 + (p % 32) * ch, cw - 4, ch - 1 };
            const bool cur = l.program == p, hot = over(r);
            if (cur || hot) DrawRectangleRec(r, cur ? T.accent : rgb(70, 66, 60));
            char b[64]; std::snprintf(b, sizeof(b), "%3d  %s", p, gmName(p));
            textFit(b, r, 12, cur ? rgb(24, 18, 10) : T.text);
            if (pressed(r)) { snapshot(); l.program = p; l.drum = false; d.routeLayer(G.modalLayer, G.routes.empty() ? 16 : G.routes.front().channels); syncRoutes(); changed(); consumeClick(); }
        }
        if (button(Rectangle{ in.x + in.width - 110, in.y + in.height - 30, 110, 30 }, "Done")) G.modal = App::Modal::None;
    } else if (G.modal == App::Modal::Route) {
        if (G.modalLayer < 0 || G.modalLayer >= (int)d.layers.size()) { G.modal = App::Modal::None; return; }
        Layer& l = d.layers[(size_t)G.modalLayer];
        if (!modalFrame(720, 560, "Send " + l.name + " to", in)) return;
        float y = in.y;
        if (!G.link) text("No engines: this window was started on its own.", in.x, y, 15, T.dim);
        for (int i = 0; G.link && i < G.link->routeCount; ++i) {
            const medlink::Route& r = G.link->routes[i];
            const bool cur = l.group == r.group;
            std::string name = std::string(r.group == 0 ? "Main engine: " : "Group: ") + r.engine;
            text(name, in.x, y + 2, 15, cur ? T.accent : T.text, -1, true);
            if (r.status[0]) text(r.status, in.x + 340, y + 4, 13, T.bad);
            y += 24;
            const int chans = std::clamp((int)r.channels, 1, 32);
            for (int c = 0; c < chans; ++c) {
                const Rectangle b{ in.x + (c % 16) * 42.f, y + (c / 16) * 30.f, 38, 26 };
                if (button(b, std::to_string(c + 1), cur && l.channel == c, T.accent, 13)) {
                    snapshot(); l.group = r.group; l.channel = c; syncRoutes(); changed();
                    say(l.name + " now plays on " + r.engine + " channel " + std::to_string(c + 1));
                }
            }
            y += 30.f * ((chans + 15) / 16) + 10;
        }
        if (G.link && G.link->engineCount > 0) {
            text("Or a new engine group for it:", in.x, y + 2, 14, T.dim);
            y += 24;
            float x = in.x;
            for (int e = 0; e < G.link->engineCount; ++e) {
                const float bw = std::max(90.f, textWidth(G.link->engines[e], 13) + 22);
                if (x + bw > in.x + in.width) { x = in.x; y += 32; }
                if (button(Rectangle{ x, y, bw, 28 }, G.link->engines[e], false, T.accent, 13)) {
                    const int token = nextToken++;
                    pendingNewGroup[token] = G.modalLayer;
                    sendCmd(medlink::AddGroup, 0, 0, token, 0, G.link->engines[e]);
                    say("Starting " + std::string(G.link->engines[e]) + "...");
                }
                x += bw + 6;
            }
        }
        if (button(Rectangle{ in.x + in.width - 110, in.y + in.height - 30, 110, 30 }, "Done")) G.modal = App::Modal::None;
    } else if (G.modal == App::Modal::AddMidi) {
        if (!modalFrame(900, 680, "Add MIDI", in)) return;
        textFit(G.modalPath, Rectangle{ in.x, in.y - 2, in.width, 18 }, 12.5f, T.dim);
        // How it joins the song.
        const struct { const char* n; const char* tip; ImportMode m; } modes[2] = {
            { "Together", "It plays along with what is here. Overlaps on a channel you merge into open in the merge editor.", ImportMode::Layered },
            { "After the end", "It follows the song, with its own tempo", ImportMode::Append } };
        for (int i = 0; i < 2; ++i) {
            const Rectangle r{ in.x + i * 124.f, in.y + 22, 120, 26 };
            if (button(r, modes[i].n, addMode == modes[i].m, T.accent, 13)) addMode = modes[i].m;
            hoverTip(r, modes[i].tip);
        }
        const Rectangle allNew{ in.x + in.width - 248, in.y + 22, 120, 26 }, match{ in.x + in.width - 124, in.y + 22, 124, 26 };
        if (button(allNew, "All as new", false, T.accent, 12)) for (ImportPick& p : addPicks) p = ImportPick{};
        if (button(match, "Match by name", false, T.accent, 12)) {
            for (size_t i = 0; i < addParts.size(); ++i) {
                addPicks[i].target = -1;
                for (int k = 0; k < (int)d.layers.size(); ++k) if (d.layers[(size_t)k].name == addParts[i].name) addPicks[i].target = k;
                if (addPicks[i].target < 0) for (int k = 0; k < (int)d.layers.size(); ++k) if (d.layers[(size_t)k].drum == addParts[i].drum && d.layers[(size_t)k].program == addParts[i].program) addPicks[i].target = k;
            }
        }
        hoverTip(match, "Parts with the same name, else the same sound, join an existing channel");
        // Column heads
        const float ly = in.y + 58;
        text("In the file", in.x + 6, ly, 12, T.dim); text("Sound", in.x + 214, ly, 12, T.dim); text("Notes", in.x + 420, ly, 12, T.dim, 1);
        text("Goes to", in.x + 436, ly, 12, T.dim); text("Sounds on", in.x + 656, ly, 12, T.dim);
        const Rectangle area{ in.x, ly + 18, in.width, in.height - 58 - 18 - 44 };
        scrollArea(area, addScroll, addParts.size() * 34.f);
        BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);
        for (int i = 0; i < (int)addParts.size(); ++i) {
            const MidiPart& p = addParts[(size_t)i];
            ImportPick& pk = addPicks[(size_t)i];
            const float y = area.y + i * 34.f - addScroll;
            if (i % 2 == 0) DrawRectangleRec(Rectangle{ area.x, y, area.width - 8, 34 }, rgb(30, 31, 36));
            const Color nameC = pk.target == -2 ? T.faint : T.text;
            textFit(p.name, Rectangle{ area.x + 6, y, 204, 34 }, 13.5f, nameC, -1, true);
            textFit(p.drum ? std::string("Drums") : std::string(gmName(p.program)), Rectangle{ area.x + 214, y, 170, 34 }, 12.5f, T.dim);
            text(std::to_string(p.notes), area.x + 420, y + 10, 12.5f, T.dim, 1);
            const std::string goes = pk.target == -2 ? "Leave out" : pk.target >= 0 && pk.target < (int)d.layers.size() ? "Merge into " + d.layers[(size_t)pk.target].name : "New channel";
            const Rectangle gr{ area.x + 436, y + 4, 212, 26 };
            if (button(gr, goes, pk.target >= 0, T.accent, 12.5f)) {
                std::vector<Item> items;
                items.push_back(Item("New channel", [i] { addPicks[(size_t)i].target = -1; }));
                items.push_back(Item("Leave out", [i] { addPicks[(size_t)i].target = -2; }));
                if (!d.layers.empty()) items.push_back(Item::sep());
                for (int k = 0; k < (int)d.layers.size(); ++k) items.push_back(Item("Merge into " + d.layers[(size_t)k].name, [i, k] { addPicks[(size_t)i].target = k; }));
                openMenu(std::move(items), gr.x, gr.y + 26);
            }
            std::string routeName = "Automatic";
            if (pk.target >= 0) routeName = "as that channel";
            else if (pk.target == -2) routeName = "-";
            else if (pk.group >= 0) {
                std::string engine = pk.group == 0 ? "Main" : "Group " + std::to_string(pk.group);
                if (G.link) for (int r = 0; r < G.link->routeCount; ++r) if (G.link->routes[r].group == pk.group) engine = G.link->routes[r].engine;
                routeName = engine + " ch " + std::to_string(pk.channel + 1);
            }
            const Rectangle rr{ area.x + 656, y + 4, 190, 26 };
            if (pk.target == -1) {
                if (button(rr, routeName, pk.group >= 0, T.accent, 12)) {
                    std::vector<Item> items;
                    items.push_back(Item("Automatic", [i] { addPicks[(size_t)i].group = addPicks[(size_t)i].channel = -1; }));
                    for (const RouteInfo& ri : G.routes) {
                        std::string engine = ri.group == 0 ? "Main" : "Group " + std::to_string(ri.group);
                        if (G.link) for (int r = 0; r < G.link->routeCount; ++r) if (G.link->routes[r].group == ri.group) engine = G.link->routes[r].engine;
                        std::vector<Item> chans;
                        const int group = ri.group;
                        for (int c = 0; c < ri.channels; ++c) chans.push_back(Item("Channel " + std::to_string(c + 1), [i, group, c] { addPicks[(size_t)i].group = group; addPicks[(size_t)i].channel = c; }));
                        items.push_back(Item(engine, std::move(chans)));
                    }
                    openMenu(std::move(items), rr.x, rr.y + 26);
                }
            } else textFit(routeName, Rectangle{ rr.x + 4, rr.y, rr.width, rr.height }, 12, T.faint);
        }
        EndScissorMode();
        const float by = in.y + in.height - 34;
        int total = 0; for (size_t i = 0; i < addParts.size(); ++i) if (addPicks[i].target != -2) total += addParts[i].notes;
        char sum[120]; std::snprintf(sum, sizeof(sum), "%d of %zu parts, %d notes.  The file is only read; the song's tempo stays (the file starts at %.0f BPM).", (int)std::count_if(addPicks.begin(), addPicks.end(), [](const ImportPick& p) { return p.target != -2; }), addParts.size(), total, addBpm);
        textFit(sum, Rectangle{ in.x, by, in.width - 240, 32 }, 12.5f, T.dim);
        if (button(Rectangle{ in.x + in.width - 220, by, 106, 32 }, "Cancel")) G.modal = App::Modal::None;
        if (button(Rectangle{ in.x + in.width - 106, by, 106, 32 }, "Add", true)) {
            const std::string p = G.modalPath; G.modal = App::Modal::None;
            addMidi(p, addMode, &addPicks);
        }
    } else if (G.modal == App::Modal::Export) {
        if (exportState == 1) {
            if (!modalFrame(520, 170, "Rendering", in)) { exportCancel = true; G.modal = App::Modal::Export; return; }
            textFit(exportPath, Rectangle{ in.x, in.y, in.width, 18 }, 12.5f, T.dim);
            const Rectangle bar{ in.x, in.y + 30, in.width, 10 };
            DrawRectangleRec(bar, rgb(14, 15, 18));
            DrawRectangleRec(Rectangle{ bar.x, bar.y, bar.width * exportProgress.load(), bar.height }, T.accent);
            if (button(Rectangle{ in.x + in.width - 100, in.y + in.height - 32, 100, 30 }, "Cancel")) exportCancel = true;
            setOverlay(false);
            return;
        }
        if (exportState == 2) {
            if (g_render.joinable()) g_render.join();
            exportState = exportResult.empty() ? 3 : 4;
        }
        if (exportState >= 3) {
            if (!modalFrame(600, 180, exportState == 3 ? "Exported" : "Export failed", in)) { exportState = 0; return; }
            textFit(exportState == 3 ? exportPath : exportResult, Rectangle{ in.x, in.y, in.width, 20 }, 13, exportState == 3 ? T.text : T.bad);
            const float by = in.y + in.height - 34;
            if (exportState == 3) {
                if (button(Rectangle{ in.x, by, 120, 32 }, "Show in folder")) os::revealFile(exportPath);
                if (button(Rectangle{ in.x + 126, by, 80, 32 }, "Open")) os::openDocument(exportPath);
            }
            if (button(Rectangle{ in.x + in.width - 100, by, 100, 32 }, "Done", true)) { exportState = 0; G.modal = App::Modal::None; }
            setOverlay(false);
            return;
        }
        if (!modalFrame(760, 620, "Export", in)) return;
        // What file
        const char* names[4] = { "MIDI", "WAV", "MP3", "Paper PDF" };
        for (int i = 0; i < 4; ++i) if (button(Rectangle{ in.x + i * 94.f, in.y, 90, 28 }, names[i], exportFormat == i, T.accent, 13)) exportFormat = i;
        // What time
        if (button(Rectangle{ in.x + 400, in.y, 110, 28 }, "Whole song", !exportFiltered, T.accent, 12.5f)) exportFiltered = false;
        char fb[64];
        if (G.filterOn) std::snprintf(fb, sizeof(fb), "Bars %d to %d", d.barAt(G.filterA) + 1, d.barAt(std::max(G.filterA, G.filterB - 1e-6)) + 1);
        else std::snprintf(fb, sizeof(fb), "No time filter");
        if (button(Rectangle{ in.x + 514, in.y, in.width - 514, 28 }, fb, exportFiltered && G.filterOn, T.accent, 12.5f) && G.filterOn) exportFiltered = true;
        if (!G.filterOn) exportFiltered = false;
        // Sound
        float y = in.y + 40;
        if (exportFormat == 0) text("Notes, channels, instruments, tempo and time. A .mid holds one version of each block:", in.x, y, 13, T.dim);
        else if (exportFormat == 3) text("The paper as A4 pages, in black and white, with the versions you are listening to.", in.x, y, 13, T.dim);
        else {
            // The final rate, and what the engines actually run at to reach it.
            text("Final rate", in.x, y + 4, 13, T.dim);
            float rx = in.x + 76;
            for (int r : { 44100, 48000, 88200, 96000, 192000 }) {
                const bool allowed = exportFormat != 2 || r <= 48000;
                char lb[16]; std::snprintf(lb, sizeof(lb), "%.1f kHz", r / 1000.0);
                if (button(Rectangle{ rx, y, 78, 24 }, lb, exportRate == r, T.accent, 12) && allowed) exportRate = r;
                rx += 82;
            }
            if (exportFormat == 2 && exportRate > 48000) exportRate = 48000;
            y += 30;
            const int er = engineRateFor(d, exportRate);
            char info[200];
            if (G.link) {
                if (er != exportRate) std::snprintf(info, sizeof(info), "An engine in use runs at %.1f kHz: everything renders there, then converts to %.1f kHz%s.", er / 1000.0, exportRate / 1000.0, er < exportRate ? " (no new highs)" : "");
                else std::snprintf(info, sizeof(info), "Loaded engines and their effects render at %.1f kHz, silently, in a private copy. 24-bit WAV.", er / 1000.0);
                textFit(info, Rectangle{ in.x, y, in.width, 18 }, 12.5f, er != exportRate ? rgb(226, 170, 80) : T.dim);
            } else {
                const std::string sf = findSoundfont();
                textFit("Not connected to engines: built-in synth, " + (sf.empty() ? std::string("no SoundFont chosen") : sf), Rectangle{ in.x, y, in.width - 110, 18 }, 12.5f, sf.empty() ? T.bad : T.dim);
                if (button(Rectangle{ in.x + in.width - 100, y - 2, 100, 22 }, "Choose...", false, T.accent, 12)) { const std::string p = os::openFile("SoundFont (*.sf2)\0*.sf2\0", "SoundFont for rendering"); if (!p.empty()) soundfontPath = p; }
            }
            text("Mute, solo, faders and each effect's current settings count. Change them and export again.", in.x, y + 18, 12, T.faint);
            y += 16;
        }
        y += 26;
        static float scroll = 0;
        std::vector<Branch*> list; std::vector<int> depth;
        std::function<void(Lane&, int)> walk = [&](Lane& l, int dep) {
            for (Branch& b : l.branches) {
                list.push_back(&b); depth.push_back(dep);
                if (!b.lanes.empty()) walk(b.lanes[(size_t)std::clamp(b.exportLane, 0, (int)b.lanes.size() - 1)], dep + 1);
            }
        };
        walk(d.root, 0);
        const Rectangle area{ in.x, y, in.width, in.y + in.height - 44 - y };
        if (list.empty()) text("This song has no parallel versions.", in.x, y + 4, 13, T.faint);
        scrollArea(area, scroll, list.size() * 66.f);
        BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);
        for (size_t i = 0; i < list.size(); ++i) {
            Branch& b = *list[i];
            const float ry = area.y + i * 66.f - scroll;
            const float x = area.x + depth[i] * 22.f;
            char t2[120]; std::snprintf(t2, sizeof(t2), "Bars %d to %d", d.barAt(b.start) + 1, d.barAt(std::max(b.start, b.end - 1e-6)) + 1);
            text(t2, x, ry + 2, 14, T.dim);
            float bx = x;
            for (int v = 0; v < (int)b.lanes.size(); ++v) {
                const std::string label = b.lanes[(size_t)v].name + "  (" + std::to_string(b.lanes[(size_t)v].notes.size()) + ")";
                const float bw = std::max(90.f, textWidth(label, 13) + 22);
                if (button(Rectangle{ bx, ry + 22, bw, 30 }, label, b.exportLane == v, T.accent, 13)) { b.exportLane = v; G.dirty = true; }
                bx += bw + 6;
            }
        }
        EndScissorMode();
        if (button(Rectangle{ in.x + in.width - 220, in.y + in.height - 34, 106, 32 }, "Cancel")) G.modal = App::Modal::None;
        if (button(Rectangle{ in.x + in.width - 106, in.y + in.height - 34, 106, 32 }, "Export...", true)) {
            static const char* filters[4] = { "MIDI file (*.mid)\0*.mid\0", "WAV audio (*.wav)\0*.wav\0", "MP3 audio (*.mp3)\0*.mp3\0", "PDF document (*.pdf)\0*.pdf\0" };
            static const char* exts[4] = { "mid", "wav", "mp3", "pdf" };
            const std::string sf = findSoundfont();
            if ((exportFormat == 1 || exportFormat == 2) && !G.link && sf.empty()) say("Choose a SoundFont first.");
            else if (exportFormat == 3) {
                const std::string p = os::saveFile((d.title.empty() ? std::string("paper") : d.title) + ".pdf", filters[3], "pdf", "Export paper");
                if (!p.empty()) { std::string er2; exportPath = p; exportResult = writePaperPdf(p, er2) ? "" : er2; exportState = 2; if (exportResult.empty()) G.lastPdf = p; }
            }
            else {
                const std::string p = os::saveFile((d.title.empty() ? std::string("song") : d.title) + "." + exts[exportFormat], filters[exportFormat], exts[exportFormat], "Export");
                if (!p.empty()) {
                    exportPath = p; exportProgress = 0.f; exportCancel = false; exportResult.clear(); exportState = 1;
                    auto copy = std::make_shared<Doc>(d);
                    const double a = exportFiltered ? G.filterA : -1.0, z = exportFiltered ? G.filterB : -1.0;
                    const int fmt = exportFormat; const int finalRate = exportRate;
                    if (g_render.joinable()) g_render.join();
                    g_render = std::thread([copy, p, fmt, a, z, sf, finalRate] { exportTo(*copy, p, fmt, a, z, sf, finalRate); exportState = 2; });
                }
            }
        }
    } else if (G.modal == App::Modal::Scales) {
        if (!modalFrame(640, 420, "Scales the song lives around", in)) return;
        text("Paper and analysis assume these. Each bar can override it (click a bar's heading on the paper).", in.x, in.y, 13, T.dim);
        float y = in.y + 28;
        for (int k = 0; k < (int)d.homes.size(); ++k) {
            tonal::Home& h = d.homes[(size_t)k];
            if (button(Rectangle{ in.x, y, 50, 28 }, tonal::pcName(h.scale.root))) {
                std::vector<Item> items;
                for (int r = 0; r < 12; ++r) items.push_back(Item(tonal::pcName(r), [k, r] { G.doc.homes[(size_t)k].scale.root = r; G.dirty = true; ++G.version; }));
                openMenu(std::move(items), in.x, y + 28);
            }
            if (button(Rectangle{ in.x + 56, y, 170, 28 }, tonal::scaleTypeLong(h.scale.type))) {
                std::vector<Item> items;
                for (int t = 0; t < tonal::kScaleTypes; ++t) items.push_back(Item(tonal::scaleTypeLong(t), [k, t] { G.doc.homes[(size_t)k].scale.type = t; G.dirty = true; ++G.version; }));
                openMenu(std::move(items), in.x + 56, y + 28);
            }
            if (button(Rectangle{ in.x + 232, y, 28, 28 }, "x")) { d.homes.erase(d.homes.begin() + k); ++G.version; break; }
            y += 34;
        }
        if (button(Rectangle{ in.x, y, 110, 28 }, "+ add a scale")) { d.homes.push_back({ tonal::Scale{ 0, tonal::Maj }, d.homes.empty() ? -1.0 : 1.0 }); ++G.version; }
        if (button(Rectangle{ in.x + in.width - 110, in.y + in.height - 30, 110, 30 }, "Done")) G.modal = App::Modal::None;
    } else if (G.modal == App::Modal::BarSettings) {
        const int bar = std::clamp(G.modalBar, 0, (int)d.bars().size() - 1);
        if (!modalFrame(600, 400, "Bar " + std::to_string(bar + 1), in)) return;
        const Bar b = d.bars()[(size_t)bar];
        text("From this bar on, until another bar changes it.", in.x, in.y, 13, T.dim);
        float y = in.y + 30;
        // BPM
        text("BPM", in.x, y + 5, 15, T.text);
        const double bpm = d.bpmAt(b.start);
        const auto setBpm = [&](double v) { snapshot(); d.setBarBpm(bar, std::clamp(v, 10.0, 400.0)); changed(); };
        if (button(Rectangle{ in.x + 110, y, 40, 28 }, "-10")) setBpm(bpm - 10);
        if (button(Rectangle{ in.x + 154, y, 30, 28 }, "-1")) setBpm(bpm - 1);
        char vb[32]; std::snprintf(vb, sizeof(vb), "%.0f", bpm);
        text(vb, in.x + 218, y + 4, 17, T.accent, 0, true);
        if (button(Rectangle{ in.x + 252, y, 30, 28 }, "+1")) setBpm(bpm + 1);
        if (button(Rectangle{ in.x + 286, y, 40, 28 }, "+10")) setBpm(bpm + 10);
        y += 40;
        // Time
        text("Time", in.x, y + 5, 15, T.text);
        const auto setMeter = [&](int n, int de) { snapshot(); d.setBarMeter(bar, n, de); changed(); };
        if (button(Rectangle{ in.x + 110, y, 30, 28 }, "-")) setMeter(std::max(1, b.num - 1), b.den);
        std::snprintf(vb, sizeof(vb), "%d / %d", b.num, b.den);
        text(vb, in.x + 180, y + 4, 17, T.accent, 0, true);
        if (button(Rectangle{ in.x + 220, y, 30, 28 }, "+")) setMeter(std::min(32, b.num + 1), b.den);
        if (button(Rectangle{ in.x + 262, y, 64, 28 }, b.den == 4 ? "of 8ths" : "of 4ths", false, T.accent, 12)) setMeter(b.num, b.den == 4 ? 8 : 4);
        y += 40;
        // Grid
        text("Grid", in.x, y + 5, 15, T.text);
        float gx = in.x + 110;
        const int cur = d.gridOfBar(bar);
        for (int g : { 3, 4, 6, 7, 8, 9, 12, 16, 24, 32 }) {
            if (button(Rectangle{ gx, y, 38, 28 }, std::to_string(g), cur == g, T.accent, 13)) { snapshot(); d.barProps[bar].grid = g; changed(); }
            gx += 42;
        }
        y += 40;
        // Scale
        text("Scale", in.x, y + 5, 15, T.text);
        auto scales = d.scalesOfBar(bar);
        if (scales.empty()) scales.push_back(tonal::Scale{ 0, tonal::Maj });
        // The marks on the paper stay; the MIDI moves to the same degrees of the new scale,
        // from this bar until the next bar that sets its own scale.
        static bool moveNotes = true;
        const auto setScales = [bar](std::vector<tonal::Scale> s) {
            snapshot();
            const auto before = G.doc.scalesOfBar(bar);
            if (moveNotes && !before.empty() && !s.empty() && before[0] != s[0]) {
                int last = (int)G.doc.bars().size() - 1;
                for (auto it = G.doc.barProps.upper_bound(bar); it != G.doc.barProps.end(); ++it) if (!it->second.scales.empty()) { last = it->first - 1; break; }
                G.doc.rescaleBars(bar, last, before[0], s[0]);
            }
            G.doc.barProps[bar].scales = std::move(s);
            changed();
        };
        for (int k = 0; k < (int)scales.size() && k < 2; ++k) {
            const float sy = y + k * 34.f;
            if (button(Rectangle{ in.x + 110, sy, 50, 28 }, tonal::pcName(scales[(size_t)k].root))) {
                std::vector<Item> items;
                for (int r = 0; r < 12; ++r) { auto s2 = scales; s2[(size_t)k].root = r; items.push_back(Item(tonal::pcName(r), [setScales, s2] { setScales(s2); })); }
                openMenu(std::move(items), in.x + 110, sy + 28);
            }
            if (button(Rectangle{ in.x + 166, sy, 170, 28 }, tonal::scaleTypeLong(scales[(size_t)k].type))) {
                std::vector<Item> items;
                for (int t = 0; t < tonal::kScaleTypes; ++t) { auto s2 = scales; s2[(size_t)k].type = t; items.push_back(Item(tonal::scaleTypeLong(t), [setScales, s2] { setScales(s2); })); }
                openMenu(std::move(items), in.x + 166, sy + 28);
            }
            if (k == 1 && button(Rectangle{ in.x + 342, sy, 28, 28 }, "x")) { auto s2 = scales; s2.resize(1); setScales(s2); }
        }
        if (button(Rectangle{ in.x + 110, y + 72, 226, 26 }, moveNotes ? "Notes move with the scale" : "Notes stay, only the marks change", moveNotes, T.accent, 12)) moveNotes = !moveNotes;
        if (scales.size() < 2 && button(Rectangle{ in.x + 342, y, 190, 28 }, "+ second scale (x | y)", false, T.accent, 12)) { auto s2 = scales; s2.push_back(tonal::Scale{ (scales[0].root + 3) % 12, tonal::Maj }); setScales(s2); }
        // Paper only: its own grid and tempo for spacing that does not fit. The MIDI keeps its time.
        {
            const float fy = y + 106;
            if (button(Rectangle{ in.x + 110, fy, 150, 26 }, "Fit grid to the notes", false, T.accent, 12)) {
                const int fit = d.fitGrid(bar);
                if (fit > 0) { snapshot(); d.barProps[bar].grid = fit; changed(); say("Bar " + std::to_string(bar + 1) + " now has a grid of " + std::to_string(fit)); }
                else say("No grid holds these notes: they stay at their real time, with the distance written beside them.", 7.0);
            }
            const double pb = d.paperBpmAt(bar);
            if (button(Rectangle{ in.x + 266, fy, 140, 26 }, pb > 0.0 ? "Paper's own BPM: on" : "Paper's own BPM: off", pb > 0.0, T.accent, 12)) {
                snapshot();
                d.barProps[bar].paperBpm = pb > 0.0 ? 0.0 : d.bpmAt(b.start);
                changed();
            }
            if (pb > 0.0) {
                if (button(Rectangle{ in.x + 412, fy, 26, 26 }, "-")) { d.barProps[bar].paperBpm = std::max(10.0, pb - 1.0); ++G.version; G.dirty = true; }
                char pv[16]; std::snprintf(pv, sizeof(pv), "%.0f", pb);
                text(pv, in.x + 458, fy + 4, 14, T.accent, 0, true);
                if (button(Rectangle{ in.x + 478, fy, 26, 26 }, "+")) { d.barProps[bar].paperBpm = std::min(400.0, pb + 1.0); ++G.version; G.dirty = true; }
            }
        }
        if (button(Rectangle{ in.x + in.width - 110, in.y + in.height - 30, 110, 30 }, "Done")) G.modal = App::Modal::None;
    } else if (G.modal == App::Modal::AmpEdit) {
        const int count = d.selectedCount();
        if (count == 0) { G.modal = App::Modal::None; setOverlay(false); return; }
        if (!modalFrame(520, 230, "Amp of " + std::to_string(count) + (count == 1 ? " note" : " notes"), in)) return;
        float amp = 1.f; int velLo = 127, velHi = 0, topped = 0;
        d.forEachLane([&](const Lane& l) { for (const Note& n : l.notes) if (n.sel) { amp = n.amp; velLo = std::min(velLo, n.playVel()); velHi = std::max(velHi, n.playVel()); if (n.vel * n.amp > 127.f) ++topped; } });
        char b[64]; std::snprintf(b, sizeof(b), "%.0f%%", amp * 100.f);
        text(b, in.x, in.y + 2, 22, T.text, -1, true);
        float nv = amp;
        if (slider(4000, Rectangle{ in.x + 80, in.y + 6, in.width - 80, 18 }, nv, 0.f, 2.f)) { d.ampSelected(nv); changed(); }
        float bx = in.x;
        for (int pct : { 0, 25, 50, 75, 100, 125, 150, 200 }) {
            if (button(Rectangle{ bx, in.y + 42, 56, 26 }, std::to_string(pct) + "%", std::lround(amp * 100.f) == pct, T.accent, 12)) { d.ampSelected(pct / 100.f); changed(); }
            bx += 60;
        }
        std::snprintf(b, sizeof(b), "Plays at velocity %d%s", velLo, velLo == velHi ? "" : (" to " + std::to_string(velHi)).c_str());
        text(b, in.x, in.y + 80, 13, T.dim);
        if (topped > 0) text(std::to_string(topped) + " already at full velocity: for more, raise the channel's fader.", in.x, in.y + 98, 12, rgb(226, 170, 80));
        if (button(Rectangle{ in.x + in.width - 100, in.y + in.height - 32, 100, 30 }, "Done", true) || IsKeyPressed(KEY_ENTER)) G.modal = App::Modal::None;
    } else if (G.modal == App::Modal::MergeEditor) {
        // Drop what is already settled.
        mergeOpen.erase(std::remove_if(mergeOpen.begin(), mergeOpen.end(), [&](int id) { Branch* b = d.findBranch(id); return !b || b->lanes.size() < 2; }), mergeOpen.end());
        if (mergeOpen.empty()) { G.modal = App::Modal::None; G.player.pause(); G.mergeLayers.clear(); mergeChannel = -1; merge3D = false; say("Merge finished."); setOverlay(false); return; }
        // Which channels still have overlaps, and in how many notes.
        static uint64_t countedAt = 0; static size_t countedOpen = 0;
        static std::map<int, std::pair<int, int>> perChannel;   // channel -> current, incoming
        if (countedAt != G.version || countedOpen != mergeOpen.size()) {
            countedAt = G.version; countedOpen = mergeOpen.size();
            perChannel.clear(); G.mergeLayers.clear();
            for (int id : mergeOpen) if (Branch* b = d.findBranch(id)) for (int side = 0; side < 2; ++side) for (const Note& n : b->lanes[(size_t)side].notes) {
                auto& c = perChannel[n.layer]; (side == 0 ? c.first : c.second)++; G.mergeLayers.insert(n.layer);
            }
        }
        if (mergeChannel >= 0 && !perChannel.count(mergeChannel)) mergeChannel = -1;
        const auto blockHas = [&](int id, int ch) { Branch* b = d.findBranch(id); if (!b) return false; for (const Lane& l : b->lanes) for (const Note& n : l.notes) if ((int)n.layer == ch) return true; return false; };
        // With a channel chosen, only its overlaps come up.
        if (mergeChannel >= 0 && !blockHas(mergeOpen[(size_t)std::clamp(mergeIndex, 0, (int)mergeOpen.size() - 1)], mergeChannel))
            for (int i = 0; i < (int)mergeOpen.size(); ++i) if (blockHas(mergeOpen[(size_t)i], mergeChannel)) { mergeIndex = i; break; }
        mergeIndex = std::clamp(mergeIndex, 0, (int)mergeOpen.size() - 1);
        const float W2 = std::min(1320.f, (float)GetScreenWidth() - 30), H2 = std::min(820.f, (float)GetScreenHeight() - 30);
        if (!modalFrame(W2, H2, "Merge editor", in)) { G.player.pause(); return; }
        Branch* b = d.findBranch(mergeOpen[(size_t)mergeIndex]);
        const int bid = b->id;
        // Left: the channels with overlaps.
        const float listW = 210;
        const Rectangle listR{ in.x, in.y - 6, listW, in.height + 6 - 50 };
        DrawRectangleRec(listR, T.bg);
        const auto rowOf = [&](float y, const std::string& name, const std::string& right, bool on, Color c) {
            const Rectangle r{ listR.x, y, listR.width, 28 };
            if (on) DrawRectangleRec(r, rgb(38, 52, 76)); else if (over(r) && over(listR)) DrawRectangleRec(r, T.panel2);
            DrawRectangleRec(Rectangle{ r.x, r.y + 5, 3, 18 }, c);
            textFit(name, Rectangle{ r.x + 10, r.y, r.width - 74, r.height }, 13, on ? T.text : T.dim);
            text(right, r.x + r.width - 8, r.y + 7, 11.5f, T.faint, 1);
            return pressed(r);
        };
        static float mlScroll = 0;
        scrollArea(listR, mlScroll, 28.f * (perChannel.size() + 1));
        BeginScissorMode((int)listR.x, (int)listR.y, (int)listR.width, (int)listR.height);
        float ly = listR.y - mlScroll;
        if (rowOf(ly, "All channels", std::to_string(perChannel.size()), mergeChannel < 0, T.line)) { mergeChannel = -1; consumeClick(); }
        ly += 28;
        for (const auto& kv : perChannel) {
            if (kv.first >= (int)d.layers.size()) continue;
            if (rowOf(ly, d.layers[(size_t)kv.first].name, std::to_string(kv.second.first) + " | " + std::to_string(kv.second.second), mergeChannel == kv.first, fromU32(d.layers[(size_t)kv.first].color))) { mergeChannel = kv.first; G.activeLayer = kv.first; consumeClick(); }
            ly += 28;
        }
        EndScissorMode();
        const float rx = in.x + listW + 12, rw = in.width - listW - 12;
        char head[160];
        const int b0 = d.barAt(b->start) + 1, b1 = d.barAt(std::max(b->start, b->end - 1e-6)) + 1;
        std::snprintf(head, sizeof(head), "Overlap %d of %zu:  %s %d%s%s", mergeIndex + 1, mergeOpen.size(), b0 == b1 ? "bar" : "bars", b0, b0 == b1 ? "" : " to ", b0 == b1 ? "" : std::to_string(b1).c_str());
        text(head + (mergeChannel >= 0 ? "   \xC2\xB7   " + d.layers[(size_t)mergeChannel].name : std::string()), rx, in.y - 2, 14, T.text, -1, true);
        const auto step = [&](int dir) {
            for (int i = mergeIndex + dir; i >= 0 && i < (int)mergeOpen.size(); i += dir)
                if (mergeChannel < 0 || blockHas(mergeOpen[(size_t)i], mergeChannel)) { mergeIndex = i; return; }
        };
        if (button(Rectangle{ rx + rw - 224, in.y - 6, 54, 24 }, "Prev", false, T.accent, 12)) step(-1);
        if (button(Rectangle{ rx + rw - 166, in.y - 6, 54, 24 }, "Next", false, T.accent, 12)) step(1);
        if (button(Rectangle{ rx + rw - 106, in.y - 6, 50, 24 }, "Sides", !merge3D, T.accent, 12)) merge3D = false;
        if (button(Rectangle{ rx + rw - 54, in.y - 6, 54, 24 }, "3D", merge3D, T.accent, 12)) merge3D = true;
        const float paneY = in.y + 24, paneH = in.height - 24 - 96;
        if (merge3D) {
            G.cubePickOnly = true;
            const int before = G.activeLayer;
            drawCube(Rectangle{ rx, paneY, rw, paneH });
            G.cubePickOnly = false;
            if (G.activeLayer != before) {
                if (perChannel.count(G.activeLayer)) { mergeChannel = G.activeLayer; merge3D = false; }
                else say(d.layers[(size_t)G.activeLayer].name + " has no overlaps.");
            }
        } else {
            // Both sides on the same keys. The keys show the range in view and the notes in use.
            bool used[128] = {};
            int lo = 127, hi = 0;
            for (const Lane& l : b->lanes) for (const Note& n : l.notes) if (mergeChannel < 0 || (int)n.layer == mergeChannel) { used[n.pitch] = true; lo = std::min<int>(lo, n.pitch); hi = std::max<int>(hi, n.pitch); }
            if (lo > hi) { lo = 60; hi = 72; }
            lo = std::max(0, lo - 2); hi = std::min(127, hi + 2);
            while (hi - lo < 24) { if (lo > 0) --lo; if (hi - lo < 24 && hi < 127) ++hi; }
            const float paneW = (rw - 12) * 0.5f;
            const double span = std::max(0.25, b->end - b->start);
            for (int side = 0; side < 2 && side < (int)b->lanes.size(); ++side) {
                const Lane& l = b->lanes[(size_t)side];
                const Rectangle pane{ rx + side * (paneW + 12), paneY, paneW, paneH };
                DrawRectangleRec(pane, T.bg);
                DrawRectangleRec(Rectangle{ pane.x, pane.y, pane.width, 26 }, T.panel2);
                int shown = 0; for (const Note& n : l.notes) if (mergeChannel < 0 || (int)n.layer == mergeChannel) ++shown;
                std::string title2 = (side == 0 ? "Current" : "Incoming: " + l.name) + "   (" + std::to_string(shown) + (shown == 1 ? " note)" : " notes)");
                textFit(title2, Rectangle{ pane.x + 8, pane.y, pane.width - 80, 26 }, 13, T.text, -1, true);
                const bool hearing = G.player.playing() && b->playedLane() == side;
                if (button(Rectangle{ pane.x + pane.width - 62, pane.y + 3, 56, 20 }, hearing ? "Stop" : "Hear", hearing, T.accent, 12)) {
                    if (hearing) G.player.pause();
                    else { b->listenLane = side; ++G.version; G.player.seek(d.beatToSec(b->start)); G.player.play(); }
                }
                pianoStrip(pane.x, pane.y + 26, pane.width, 30, lo, hi, used);
                const Rectangle roll{ pane.x, pane.y + 57, pane.width, pane.height - 57 };
                const float pw = roll.width / (float)(hi - lo + 1), bh = roll.height / (float)span;
                for (int p = lo; p <= hi; ++p) if (p % 12 == 0) {
                    const float x = roll.x + (p - lo) * pw;
                    DrawLineEx(Vector2{ x, roll.y }, Vector2{ x, roll.y + roll.height }, 1.f, rgb(255, 255, 255, 26));
                }
                float lastBarY = -1e9f;
                for (int bi = d.barAt(b->start); bi < (int)d.bars().size() && d.bars()[(size_t)bi].start < b->end; ++bi) {
                    const float y = roll.y + (float)(d.bars()[(size_t)bi].start - b->start) * bh;
                    if (y - lastBarY < 6.f) continue;   // long overlaps: only the lines that can be told apart
                    lastBarY = y;
                    if (y >= roll.y) DrawLineEx(Vector2{ roll.x, y }, Vector2{ roll.x + roll.width, y }, 1.f, rgb(255, 255, 255, 40));
                }
                for (const Note& n : l.notes) {
                    if (n.layer >= d.layers.size() || (mergeChannel >= 0 && (int)n.layer != mergeChannel)) continue;
                    const Rectangle nr{ roll.x + (n.pitch - lo) * pw + 1, roll.y + (float)(n.start - b->start) * bh, std::max(1.f, pw - 2), std::max(2.f, (float)n.len * bh - 1) };
                    DrawRectangleRec(nr, fromU32(d.layers[n.layer].color));
                }
                if (G.player.playing() && b->playedLane() == side) {
                    const float y = roll.y + (float)(d.secToBeat(G.player.positionSec()) - b->start) * bh;
                    if (y >= roll.y && y <= roll.y + roll.height) DrawLineEx(Vector2{ roll.x, y }, Vector2{ roll.x + roll.width, y }, 1.f, T.bad);
                }
            }
        }
        // The decision: this overlap, for the chosen channel or all of them.
        const float by = paneY + paneH + 12;
        const auto choice = [&](float x, float w, const char* label, const char* tip, bool primary) {
            const Rectangle r{ x, by, w, 34 };
            const bool c = button(r, label, primary, T.accent, 13);
            hoverTip(r, tip);
            return c;
        };
        const auto settleOne = [&](int id, int how) {
            if (mergeChannel >= 0) { d.settleChannel(id, mergeChannel, how); return; }
            if (how == 2) d.mergeVariant(id, 1, 0); else d.collapseBranch(id, how);
        };
        const float cw = (rw - 18) / 4;
        bool settle = false;
        if (choice(rx, cw, "Keep current", "The incoming notes here are dropped", false)) { snapshot(); settleOne(bid, 0); settle = true; }
        if (choice(rx + cw + 6, cw, "Take incoming", "Replaces what was here", false)) { snapshot(); settleOne(bid, 1); settle = true; }
        if (choice(rx + 2 * (cw + 6), cw, "Keep both together", "Both sound at once on the channel", false)) { snapshot(); settleOne(bid, 2); settle = true; }
        if (choice(rx + 3 * (cw + 6), cw, "Keep as versions", "Stays parallel; decide later in Versions", true)) { mergeOpen.erase(mergeOpen.begin() + mergeIndex); countedOpen = 0; settle = true; }
        if (settle) { G.player.pause(); changed(); }
        if (button(Rectangle{ in.x, by + 40, 150, 26 }, "Edit in timeline", false, T.accent, 12)) {
            // Everything stays parallel; the block is there to change by hand.
            G.modal = App::Modal::None; G.player.pause(); G.mergeLayers.clear(); G.mainView = App::Main::Timeline;
            G.targetLane = b->lanes[0].id; timelineFocusBeat(b->start); setOverlay(false); return;
        }
        text(mergeChannel >= 0 ? "Decisions apply to this channel only." : "Decisions apply to every channel in this overlap. Esc leaves the rest parallel.", rx, by + 46, 12, T.dim);
        if (!settle && mergeOpen.size() > 1) {
            const auto allOf = [&](float x, const char* label, int how) {
                if (button(Rectangle{ x, by + 40, 150, 26 }, label, false, T.accent, 12)) {
                    snapshot();
                    const std::vector<int> ids = mergeOpen;
                    for (int id : ids) if (mergeChannel < 0 || blockHas(id, mergeChannel)) settleOne(id, how);
                    G.player.pause();
                    changed();
                }
            };
            allOf(rx + rw - 310, "All left: current", 0);
            allOf(rx + rw - 154, "All left: incoming", 1);
        }
    } else if (G.modal == App::Modal::Palette) {
        if (!modalFrame(640, 460, "Commands", in)) return;
        static std::vector<std::pair<std::string, Item>> all;
        if (G.modalLane != -7) {   // just opened: read every menu once
            G.modalLane = -7; G.modalText.clear(); all.clear();
            const std::function<void(const std::string&, const std::vector<Item>&)> add = [&](const std::string& head, const std::vector<Item>& items) {
                for (const Item& it : items) {
                    if (it.separator || !it.enabled) continue;
                    if (it.children.empty()) { if (it.action) all.push_back({ head + ": " + it.label, it }); }
                    else add(head + ": " + it.label, it.children);
                }
            };
            add("File", fileMenu()); add("Edit", editMenu()); add("View", viewMenu()); add("Grid", gridMenu());
        }
        for (int c = GetCharPressed(); c > 0; c = GetCharPressed()) if (c >= 32 && c < 127 && G.modalText.size() < 60) G.modalText.push_back((char)c);
        if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !G.modalText.empty()) G.modalText.pop_back();
        const Rectangle box{ in.x, in.y, in.width, 30 };
        DrawRectangleRec(box, rgb(14, 15, 18));
        text(G.modalText + ((int)(GetTime() * 2) % 2 ? "|" : ""), box.x + 8, box.y + 6, 15, T.text);
        const auto lower = [](std::string s) { for (char& ch : s) ch = (char)std::tolower((unsigned char)ch); return s; };
        const std::string q = lower(G.modalText);
        float y = in.y + 36; int shown = 0; std::function<void()> run;
        for (const auto& kv : all) {
            if (!q.empty() && lower(kv.first).find(q) == std::string::npos) continue;
            if (++shown > 13) break;
            const Rectangle r{ in.x, y, in.width, 25 };
            const bool first = shown == 1;
            if (over(r) || first) DrawRectangleRec(r, first ? rgb(38, 52, 76) : T.panel2);
            textFit(kv.first, Rectangle{ r.x + 8, r.y, r.width - 90, r.height }, 13, T.text);
            if (!kv.second.keys.empty()) text(kv.second.keys, r.x + r.width - 8, r.y + 5, 12, T.dim, 1);
            if (pressed(r)) { run = kv.second.action; consumeClick(); }
            if (first && IsKeyPressed(KEY_ENTER)) run = kv.second.action;
            y += 25;
        }
        if (run) { G.modal = App::Modal::None; G.modalLane = -1; setOverlay(false); run(); return; }
    } else if (G.modal == App::Modal::PlayChoice) {
        if (!modalFrame(760, 620, "Which versions do you want to hear?", in)) return;
        static float pscroll = 0;
        std::vector<std::pair<Branch*, int>> ahead;
        blocksAhead(d.root, 0, d.secToBeat(G.player.positionSec()), ahead);
        const Rectangle area{ in.x, in.y, in.width, in.height - 44 };
        scrollArea(area, pscroll, ahead.size() * 66.f);
        BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);
        for (size_t i = 0; i < ahead.size(); ++i) {
            Branch& b = *ahead[i].first;
            const float py = area.y + i * 66.f - pscroll, px = area.x + ahead[i].second * 22.f;
            char t[80]; std::snprintf(t, sizeof(t), "Bars %d to %d", d.barAt(b.start) + 1, d.barAt(std::max(b.start, b.end - 1e-6)) + 1);
            text(t, px, py + 2, 14, T.dim);
            float bx = px;
            for (int v = 0; v < (int)b.lanes.size(); ++v) {
                const std::string label = b.lanes[(size_t)v].name + "  (" + std::to_string(b.lanes[(size_t)v].notes.size()) + ")";
                const float bw = std::max(90.f, textWidth(label, 13) + 22);
                if (button(Rectangle{ bx, py + 22, bw, 30 }, label, b.playedLane() == v, T.accent, 13)) { b.listenLane = v; ++G.version; G.dirty = true; }
                bx += bw + 6;
            }
        }
        EndScissorMode();
        const float by = in.y + in.height - 34;
        if (button(Rectangle{ in.x, by, 170, 32 }, G.askBeforePlay ? "Ask every time" : "Don't ask again", G.askBeforePlay, T.accent, 13)) G.askBeforePlay = !G.askBeforePlay;
        if (button(Rectangle{ in.x + in.width - 220, by, 106, 32 }, "Cancel")) G.modal = App::Modal::None;
        if (button(Rectangle{ in.x + in.width - 106, by, 106, 32 }, "Play", true) || IsKeyPressed(KEY_ENTER)) { G.modal = App::Modal::None; G.player.play(); }
    } else if (G.modal == App::Modal::ConfirmClose) {
        if (!modalFrame(520, 180, "Save your changes?", in)) return;
        text("\"" + (d.title.empty() ? std::string("untitled") : d.title) + "\" has changes that are not saved.", in.x, in.y, 14, T.text);
        const float by = in.y + in.height - 34;
        if (button(Rectangle{ in.x + in.width - 100, by, 100, 32 }, "Save", true)) {
            if (d.path.empty()) chooseSaveProject(); else saveProjectTo(d.path);
            if (!G.dirty) G.quit = true;
        }
        if (button(Rectangle{ in.x + in.width - 216, by, 108, 32 }, "Don't save")) { G.discard = true; G.quit = true; }
        if (!G.closeFinal && button(Rectangle{ in.x, by, 100, 32 }, "Cancel")) G.modal = App::Modal::None;
    } else if (G.modal == App::Modal::Rename) {
        if (!modalFrame(460, 170, "Rename", in)) return;
        for (int c = GetCharPressed(); c > 0; c = GetCharPressed()) {
            if (c >= 32 && G.modalText.size() < 60) { int n = 0; const char* u = CodepointToUTF8(c, &n); G.modalText.append(u, (size_t)n); }
        }
        if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !G.modalText.empty()) {
            size_t n = G.modalText.size() - 1;
            while (n > 0 && (G.modalText[n] & 0xC0) == 0x80) --n;
            G.modalText.resize(n);
        }
        const Rectangle box{ in.x, in.y, in.width, 34 };
        DrawRectangleRounded(box, 0.15f, 4, rgb(16, 17, 22));
        text(G.modalText + ((int)(GetTime() * 2) % 2 ? "|" : ""), box.x + 8, box.y + 6, 17, T.text);
        const bool done = button(Rectangle{ in.x + in.width - 110, in.y + in.height - 30, 110, 30 }, "OK", true) || IsKeyPressed(KEY_ENTER);
        if (done) {
            snapshot();
            if (G.modalLane >= 0) { if (Lane* l = d.findLane(G.modalLane)) l->name = G.modalText; }
            else if (G.modalLayer >= 0 && G.modalLayer < (int)d.layers.size()) d.layers[(size_t)G.modalLayer].name = G.modalText;
            changed();
            G.modal = App::Modal::None;
        }
    }
    setOverlay(false);
}

// ── Bars at the top and bottom ───────────────────────────────────────────────
static void drawMenuBar(float w) {
    DrawRectangle(0, 0, (int)w, 26, T.panel);
    float x = 8;
    const auto entry = [&](const char* label, std::vector<Item> (*build)()) {
        const float bw = textWidth(label, 14) + 18;
        const Rectangle r{ x, 2, bw, 22 };
        if (over(r)) DrawRectangleRounded(r, 0.2f, 4, T.panel2);
        text(label, x + 9, 4, 14, T.text);
        if (pressed(r)) { openMenu(build(), x, 25); consumeClick(); }
        x += bw;
    };
    entry("File", fileMenu);
    entry("Edit", editMenu);
    entry("View", viewMenu);
    entry("Grid", gridMenu);
    entry("Engines", enginesMenu);
    std::string title = G.doc.title.empty() ? "untitled" : G.doc.title;
    if (G.dirty) title += " *";
    text(title + "  \xE2\x80\x94  LEPP MIDI", w * 0.5f, 5, 13, T.dim, 0);
}
static void drawTransport(float w) {
    const float y = 26, h = 42;
    DrawRectangle(0, (int)y, (int)w, (int)h, T.panel);
    DrawLineEx(Vector2{ 0, y + h }, Vector2{ w, y + h }, 1.f, T.line);
    float x = 10;
    const auto btn = [&](float bw, const std::string& label, bool on, const char* tip, Color c = T.accent) {
        const Rectangle r{ x, y + 7, bw, 28 };
        const bool clicked = button(r, label, on, c, 14);
        if (tip) hoverTip(r, tip);
        x += bw + 5;
        return clicked;
    };
    const auto divider = [&] { DrawLineEx(Vector2{ x + 3, y + 9 }, Vector2{ x + 3, y + 33 }, 1.f, T.line); x += 11; };
    const bool playing = G.player.playing();
    // Transport as a musician expects to see it.
    const Color ink = T.text;
    {
        const float ix = x;
        if (btn(34, "", false, "Back to the start (Home)")) { G.player.seek(0); timelineFocusBeat(0); }
        DrawRectangleRec(Rectangle{ ix + 11, y + 15, 2, 12 }, ink);
        DrawTriangle(Vector2{ ix + 23, y + 15 }, Vector2{ ix + 14, y + 21 }, Vector2{ ix + 23, y + 27 }, ink);
        const float px = x;
        if (btn(34, "", playing, "Play or pause (Space)")) { if (playing) G.player.pause(); else requestPlay(); }
        if (playing) { DrawRectangleRec(Rectangle{ px + 11, y + 15, 4, 12 }, WHITE); DrawRectangleRec(Rectangle{ px + 19, y + 15, 4, 12 }, WHITE); }
        else DrawTriangle(Vector2{ px + 12, y + 14 }, Vector2{ px + 12, y + 28 }, Vector2{ px + 24, y + 21 }, rgb(120, 220, 160));
        const float sx = x;
        if (btn(34, "", false, "Stop and back to the start")) { G.player.pause(); G.player.seek(0); timelineFocusBeat(0); }
        DrawRectangleRec(Rectangle{ sx + 11, y + 15, 12, 12 }, ink);
    }
    // Where we are
    const Doc& d = G.doc;
    const double sec = G.player.positionSec(), beat = d.secToBeat(sec);
    const int bar = d.barAt(beat);
    char b[96];
    std::snprintf(b, sizeof(b), "%d:%04.1f", (int)sec / 60, std::fmod(sec, 60.0));
    const Rectangle lcd{ x, y + 6, 188, 30 };
    DrawRectangleRec(lcd, rgb(14, 15, 18));
    text(b, lcd.x + 10, lcd.y + 5, 18, T.text, -1, true);
    std::snprintf(b, sizeof(b), "bar %d   %.0f BPM", bar + 1, d.bpmAt(beat));
    text(b, lcd.x + lcd.width - 8, lcd.y + 8, 13, T.dim, 1);
    x += lcd.width + 8;
    // Speed
    float sp = (float)G.player.speed();
    std::snprintf(b, sizeof(b), "speed %.2fx", sp);
    text(b, x, y + 3, 12, T.dim);
    if (slider(3000, Rectangle{ x, y + 19, 90, 16 }, sp, 0.25f, 2.0f)) G.player.setSpeed(sp);
    x += 96;
    divider();
    if (btn(66, "Select", !G.pencil, "Select and drag notes. Double-click writes a note. (V)")) G.pencil = false;
    if (btn(66, "Pencil", G.pencil, "Click writes a note, drag sets its length. (B)")) G.pencil = true;
    std::string gridLabel = "Grid: off";
    if (G.gridBeats > 0) { char gb[32]; const double t = 4.0 / G.gridBeats; std::snprintf(gb, sizeof(gb), std::fabs(t - std::round(t)) < 1e-3 ? "Grid: 1/%.0f" : "Grid: 1/%.1f", t); gridLabel = gb; }
    const float gridX = x;
    if (btn(92, gridLabel, G.gridBeats > 0, "The timeline is free by default. Pick a grid only if it helps.")) openMenu(gridMenu(), gridX, y + 36);
    divider();
    if (btn(66, "Paper", G.showPaper, "Your notation, in degrees of the scale")) togglePane(G.showPaper);
    if (btn(72, "P T U E", G.showAnalysis, "Pull, tension, unrest, emotion: the graphs")) togglePane(G.showAnalysis);
    x = w - 92;
    if (btn(82, "Export", false, "MIDI, WAV or MP3 (Ctrl+E)", T.accent)) startExport();
}
// Views as tabs along the top of the working area, the way an editor shows open files.
static void drawTabs(Rectangle r) {
    DrawRectangleRec(r, rgb(21, 22, 26));
    DrawLineEx(Vector2{ r.x, r.y + r.height }, Vector2{ r.x + r.width, r.y + r.height }, 1.f, T.line);
    float x = r.x;
    const auto tab = [&](const char* name, bool on, const std::function<void()>& act) {
        const float w = textWidth(name, 13) + 28;
        const Rectangle t2{ x, r.y, w, r.height };
        if (on) { DrawRectangleRec(t2, T.bg); DrawRectangleRec(Rectangle{ x, r.y, w, 2 }, T.blue); }
        else if (over(t2)) DrawRectangleRec(t2, T.panel2);
        text(name, x + 14, r.y + 6, 13, on ? T.text : T.dim);
        DrawLineEx(Vector2{ x + w, r.y }, Vector2{ x + w, r.y + r.height }, 1.f, T.line);
        if (pressed(t2)) { act(); consumeClick(); }
        x += w;
    };
    tab("Timeline", G.mainView == App::Main::Timeline, [] { G.mainView = App::Main::Timeline; });
    tab("3D", G.mainView == App::Main::Cube, [] { G.mainView = App::Main::Cube; });
    if (G.filterOn) {
        char b[80]; std::snprintf(b, sizeof(b), "Time filter: bars %d to %d", G.doc.barAt(G.filterA) + 1, G.doc.barAt(std::max(G.filterA, G.filterB - 1e-6)) + 1);
        const float w = textWidth(b, 12.5f);
        text(b, r.x + r.width - w - 42, r.y + 6, 12.5f, T.blue);
        if (button(Rectangle{ r.x + r.width - 34, r.y + 3, 28, 20 }, "\xC3\x97", false, T.accent, 13)) G.filterOn = false;
    }
}
static void drawStatus(float w, float h) {
    const float y = h - 24;
    DrawRectangle(0, (int)y, (int)w, 24, rgb(30, 56, 100));
    const Color fg = rgb(232, 238, 248);
    float x = 10;
    // Where we are among the versions, like a branch name.
    int blocks = 0; std::string path = "main";
    {
        const double at = G.doc.secToBeat(G.player.positionSec());
        const Lane* l = &G.doc.root;
        for (bool again = true; again;) {
            again = false;
            for (const Branch& b : l->branches) if (at >= b.start && at < b.end && !b.lanes.empty()) { l = &b.lanes[(size_t)std::clamp(b.playedLane(), 0, (int)b.lanes.size() - 1)]; path += " / " + l->name; again = true; break; }
        }
        G.doc.forEachLane([&](const Lane& q) { blocks += (int)q.branches.size(); });
    }
    const std::string where = path + (blocks ? "   (" + std::to_string(blocks) + (blocks == 1 ? " block)" : " blocks)") : "");
    const Rectangle wr{ x - 6, y, textWidth(where, 13) + 12, 24 };
    if (over(wr)) DrawRectangleRec(wr, rgb(255, 255, 255, 30));
    text(where, x, y + 4, 13, fg);
    if (pressed(wr)) { G.sideTab = 1; G.showChannels = true; consumeClick(); }
    x += wr.width + 8;
    std::string warn;
    for (int i = 0; G.link && i < G.link->routeCount; ++i) if (G.link->routes[i].status[0]) {
        warn = G.link->routes[i].status;
        const Rectangle fr{ x, y + 2, 70, 20 };
        if (button(fr, "Fix engine", false, T.accent, 11.5f)) sendCmd(medlink::ShowEngineScreen, G.link->routes[i].group, 0, 0, 0, nullptr);
        x += 76;
        text(warn, x, y + 4, 13, rgb(255, 200, 180));
        x += textWidth(warn, 13) + 14;
        break;
    }
    if (!G.link) { text("Not connected to an engine", x, y + 4, 13, rgb(190, 202, 222)); x += 180; }
    if (GetTime() < G.statusUntil) textFit(G.status, Rectangle{ x, y, std::max(10.f, w - x - 400), 24 }, 13, fg);
    const Doc& d = G.doc;
    const double beat = d.secToBeat(G.player.positionSec());
    const int bar = d.barAt(beat);
    const auto scales = d.scalesOfBar(bar);
    char b[160];
    std::snprintf(b, sizeof(b), "Bar %d    %.0f BPM    %d/%d    %s    %zu notes    %d selected", bar + 1, d.bpmAt(beat), d.bars()[(size_t)bar].num, d.bars()[(size_t)bar].den, scales.empty() ? "no scale" : scales[0].name().c_str(), d.noteCount(), d.selectedCount());
    text(b, w - 10, y + 4, 13, fg, 1);
}
// The strip at the far left: what the side panel shows.
static void drawRail(float top, float bottom) {
    const float w = 44;
    DrawRectangle(0, (int)top, (int)w, (int)(bottom - top), rgb(19, 20, 24));
    const auto tab = [&](int index, float y, const char* tip, const std::function<void(float, float, Color)>& icon) {
        const Rectangle r{ 0, y, w, 44 };
        const bool on = G.sideTab == index && G.showChannels;
        if (on) DrawRectangle(0, (int)y, 2, 44, T.blue);
        icon(22, y + 22, on || over(r) ? T.text : T.faint);
        hoverTip(r, tip);
        if (pressed(r)) {
            if (on) G.showChannels = false; else { G.sideTab = index; G.showChannels = true; }
            consumeClick();
        }
    };
    tab(0, top + 4, "Channels", [](float cx, float cy, Color c) {
        for (int i = -1; i <= 1; ++i) { DrawRectangleRec(Rectangle{ cx - 10, cy + i * 7 - 1.5f, 20, 3 }, c); DrawCircleV(Vector2{ cx + (i == 0 ? 5.f : -4.f), cy + i * 7.f }, 3.f, c); }
    });
    tab(1, top + 48, "Versions (parallel blocks)", [](float cx, float cy, Color c) {
        DrawLineEx(Vector2{ cx - 5, cy - 9 }, Vector2{ cx - 5, cy + 9 }, 2.f, c);
        DrawLineBezier(Vector2{ cx + 6, cy - 5 }, Vector2{ cx - 5, cy + 5 }, 2.f, c);
        DrawCircleV(Vector2{ cx - 5, cy - 9 }, 3.f, c); DrawCircleV(Vector2{ cx - 5, cy + 9 }, 3.f, c); DrawCircleV(Vector2{ cx + 6, cy - 7 }, 3.f, c);
    });
}
static void keys() {
    if (G.modal != App::Modal::None) return;
    const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    Doc& d = G.doc;
    if (IsKeyPressed(KEY_F1) || (ctrl && (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) && IsKeyPressed(KEY_P))) { G.modalLane = -1; G.modal = App::Modal::Palette; return; }
    if (ctrl) {
        if (IsKeyPressed(KEY_Z)) doUndo();
        if (IsKeyPressed(KEY_Y)) doRedo();
        if (IsKeyPressed(KEY_S)) { if (d.path.empty()) chooseSaveProject(); else saveProjectTo(d.path); }
        if (IsKeyPressed(KEY_E)) startExport();
        if (IsKeyPressed(KEY_O)) { const std::string p = os::openFile("MIDI files (*.mid;*.midi)\0*.mid;*.midi\0All files\0*.*\0", "Load MIDI"); if (!p.empty()) loadMidi(p); }
    }
    if (paperFocus) return;
    if (ctrl) {
        if (IsKeyPressed(KEY_C)) { G.clipboard = d.copySelected(); if (!G.clipboard.empty()) say("Copied " + std::to_string(G.clipboard.size()) + " notes"); }
        if (IsKeyPressed(KEY_X)) { G.clipboard = d.copySelected(); snapshot(); d.deleteSelected(); changed(); }
        if (IsKeyPressed(KEY_V) && !G.clipboard.empty()) { snapshot(); d.pasteAt(targetLaneRef(), G.clipboard, timelineCursorBeat()); changed(); }
        if (IsKeyPressed(KEY_A)) selectAllWorking();
        const auto pressedRep = [](int k) { return IsKeyPressed(k) || IsKeyPressedRepeat(k); };
        if (pressedRep(KEY_UP)) selectionAction("shorter");
        if (pressedRep(KEY_DOWN)) selectionAction("longer");
    } else {
        if (IsKeyPressed(KEY_SPACE)) { if (G.player.playing()) G.player.pause(); else requestPlay(); }
        if (IsKeyPressed(KEY_HOME)) { G.player.seek(0); timelineFocusBeat(0); }
        if (IsKeyPressed(KEY_DELETE) && d.selectedCount() > 0) { snapshot(); d.deleteSelected(); changed(); }
        if (IsKeyPressed(KEY_V)) G.pencil = false;
        if (IsKeyPressed(KEY_B)) G.pencil = true;
        if (IsKeyPressed(KEY_C)) G.mainView = G.mainView == App::Main::Cube ? App::Main::Timeline : App::Main::Cube;
        if (IsKeyPressed(KEY_P) && d.selectedCount() > 0) {
            snapshot();
            Lane* with = nullptr;
            d.forEachLane([&](Lane& l) { if (!with) for (const Note& n : l.notes) if (n.sel) { with = &l; break; } });
            if (with && d.makeParallel(*with) >= 0) { changed(); say("The selected notes are variant A. Write another version in B."); }
        }
        if (IsKeyPressed(KEY_ESCAPE)) { d.clearSelection(); }
        const auto pressedRep = [](int k) { return IsKeyPressed(k) || IsKeyPressedRepeat(k); };
        const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        if (pressedRep(KEY_RIGHT)) selectionAction(shift ? "pitch+12" : "pitch+1");
        if (pressedRep(KEY_LEFT)) selectionAction(shift ? "pitch-12" : "pitch-1");
        if (pressedRep(KEY_UP)) selectionAction("time-");
        if (pressedRep(KEY_DOWN)) selectionAction("time+");
    }
    while (GetCharPressed() > 0) {}
}

// ── A worked example for the tests: nesting and overlap ──────────────────────
static void demoLens() {
    Doc& d = G.doc;
    if (d.layers.empty()) d.addLayer("Piano", 0, false);
    double a = 8.0, b = 16.0;
    d.clearSelection();
    if (d.root.notes.empty()) for (int i = 0; i < 64; ++i) d.addNote(d.root, 48 + (i * 5) % 24, 0, i * 0.5, 0.5);
    for (Note& n : d.root.notes) if (n.start >= a && n.start < b) n.sel = true;
    int id = d.makeParallel(d.root);
    if (id < 0) return;
    Branch* br = d.findBranch(id);
    for (const Note& n : br->lanes[0].notes) { Note c = n; c.id = d.nextNote++; c.pitch = (uint8_t)(n.pitch + 4); c.sel = false; br->lanes[1].notes.push_back(c); }
    br->lanes[1].sortNotes();
    d.addVariant(*br, "C");
    for (Note& n : br->lanes[0].notes) if (n.start >= 10.0 && n.start < 13.0) n.sel = true; else n.sel = false;
    br = d.findBranch(id);
    Lane& inner = br->lanes[0];
    const int nested = d.makeParallel(inner);
    if (nested >= 0) {
        Branch* nb = d.findBranch(nested);
        for (const Note& n : nb->lanes[0].notes) { Note c = n; c.id = d.nextNote++; c.pitch = (uint8_t)(n.pitch - 5); c.sel = false; nb->lanes[1].notes.push_back(c); }
        nb->lanes[1].sortNotes();
    }
    d.clearSelection();
    changed();
}

int main(int argcIn, char** argvIn) {
    // Tests of the hosted window can't pass flags through the DLL: LEPP_MED_ARGS="--load|x.mid|--play"
    std::vector<std::string> argList(argvIn, argvIn + argcIn);
    wchar_t* envArgs = nullptr; size_t envLen = 0;
    if (_wdupenv_s(&envArgs, &envLen, L"LEPP_MED_ARGS") == 0 && envArgs) {
        const std::u8string u8 = std::filesystem::path(envArgs).u8string(); free(envArgs);
        const std::string s(reinterpret_cast<const char*>(u8.data()), u8.size());
        for (size_t p = 0; p <= s.size();) { const size_t e = s.find('|', p); argList.push_back(s.substr(p, e == std::string::npos ? std::string::npos : e - p)); if (e == std::string::npos) break; p = e + 1; }
    }
    std::vector<char*> argvVec;
    for (std::string& s : argList) argvVec.push_back(s.data());
    const int argc = (int)argvVec.size();
    char** argv = argvVec.data();
    std::vector<std::string> scaleArgs, paperFromArgs;
    std::string paperOpts, titleArg, paperDump;
    std::vector<std::string> renameArgs;
    int paperFrom = 0, paperTo = 0; bool fitOctaves = false;
    std::string linkName, loadPath, addPath, shotPath, shotDir, statsPath, projectPath, pdfPath, addDialog, mergeTest, exportArg, lateExport, saveGraph;
    int rateArg = 48000;
    std::pair<int, int> barsArg{ -1, -1 };
    double workSum = 0, workMax = 0; int workN = 0, workLate = 0;
    int shotFrame = 90; bool startPlay = false, demo = false, wantCube = false, wantPaper = false, wantAnalysis = false, selectSome = false, muteTest = false;
    double seekBeat = -1; std::string homes, gridArg; int width = 1500, height = 900;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--load") loadPath = next();
        else if (a == "--add") addPath = next();
        else if (a == "--project") projectPath = next();
        else if (a == "--shot") shotPath = next();
        else if (a == "--shot-dir") shotDir = next();
        else if (a == "--stats") statsPath = next();
        else if (a == "--add-dialog") addDialog = next();
        else if (a == "--merge-test") mergeTest = next();
        else if (a == "--export") exportArg = next();
        else if (a == "--rate") rateArg = std::stoi(next());
        else if (a == "--save-graph") { saveGraph = next(); }
        else if (a == "--bars") { const int b0 = std::stoi(next()), b1 = std::stoi(next()); barsArg = { b0, b1 }; }
        else if (a == "--pdf") pdfPath = next();
        else if (a == "--scale") scaleArgs.push_back(next());        // BAR:ROOT:TYPE, e.g. 78:8:1
        else if (a == "--paper-from") paperFromArgs.push_back(next());   // CHANNEL:BAR
        else if (a == "--paper-opts") paperOpts = next();            // bpm,break,accents
        else if (a == "--title") titleArg = next();
        else if (a == "--rename") renameArgs.push_back(next());        // OLD:NEW
        else if (a == "--paper-dump") paperDump = next();
        else if (a == "--paper-bars") { paperFrom = std::stoi(next()); paperTo = std::stoi(next()); }
        else if (a == "--fit-octaves") fitOctaves = true;
        else if (a == "--frames") shotFrame = std::stoi(next());
        else if (a == "--play") startPlay = true;
        else if (a == "--demo-lens") demo = true;
        else if (a == "--cube") wantCube = true;
        else if (a == "--paper") wantPaper = true;
        else if (a == "--analysis") wantAnalysis = true;
        else if (a == "--select") selectSome = true;
        else if (a == "--mute-test") muteTest = true;
        else if (a == "--seek") seekBeat = std::stod(next());
        else if (a == "--homes") homes = next();
        else if (a == "--grid") gridArg = next();
        else if (a == "--size") { width = std::stoi(next()); height = std::stoi(next()); }
        else if (a[0] != '-') linkName = a;
    }
    unsigned long parentPid = 0;
    if (!linkName.empty()) {
        G.link = os::openLink(linkName.c_str());
        if (!G.link) return 2;
        const size_t u = linkName.find("MED_");
        if (u != std::string::npos) parentPid = std::strtoul(linkName.c_str() + u + 4, nullptr, 10);
    }

    SetConfigFlags(FLAG_WINDOW_RESIZABLE);   // no multisampling: small machines feel it on every frame
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(std::min(width, os::monitorWorkWidth() - 40), height, "LEPP MIDI Editor");
    SetWindowMinSize(900, 560);
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);
    ui::init();

    G.player.start([](int group, int channel, int pitch, float vel) { sendNote(group, channel, pitch, vel); });
    readRoutes();

    // What to open: an older project handed over, else the autosave, else nothing.
    {
        std::string err;
        const std::string handed = G.link ? std::string(G.link->startProject) : std::string();
        if (!projectPath.empty()) { if (G.doc.loadProject(projectPath, err)) afterOpenProject(); }
        else if (!handed.empty() && os::fileExists(handed)) {
            if (G.doc.loadProject(handed, err)) { afterLoad(); restoreAfterClassic(); }
            os::removeFile(handed);
            G.dirty = true;
        } else if (G.link && os::fileExists(kAutosave)) {
            if (G.doc.loadProject(kAutosave, err)) { G.doc.path.clear(); afterOpenProject(); }
        }
    }
    if (!loadPath.empty()) loadMidi(loadPath);
    if (!addPath.empty()) addMidi(addPath, ImportMode::Parallel);
    if (!homes.empty()) {
        // "G#hm:-1,Bmaj:1"
        size_t p = 0;
        while (p < homes.size()) {
            const size_t c = homes.find(',', p);
            const std::string item = homes.substr(p, c == std::string::npos ? std::string::npos : c - p);
            const size_t col = item.find(':');
            const std::string nm = item.substr(0, col);
            int root = 0, k = 1;
            for (int r = 0; r < 12; ++r) { const std::string n = tonal::pcName(r); if (nm.rfind(n, 0) == 0 && n.size() >= (size_t)k) { root = r; k = (int)n.size(); } }
            tonal::Scale s{ root, tonal::Maj };
            for (int t = 0; t < tonal::kScaleTypes; ++t) if (nm.substr((size_t)k) == tonal::scaleTypeName(t)) s.type = t;
            G.doc.homes.push_back({ s, col == std::string::npos ? 0.0 : std::stod(item.substr(col + 1)) });
            if (c == std::string::npos) break;
            p = c + 1;
        }
        ++G.version;
    }
    if (demo) demoLens();
    if (wantCube) G.mainView = App::Main::Cube;
    if (wantPaper) G.showPaper = true;
    if (wantAnalysis) G.showAnalysis = true;
    if (!gridArg.empty()) G.gridBeats = std::stod(gridArg);
    if (selectSome) { int k = 0; G.doc.root.sortNotes(); for (Note& n : G.doc.root.notes) if (k++ % 7 == 0 && n.start < 8) n.sel = true; }
    if (muteTest && G.doc.layers.size() > 2) { G.doc.layers[1].mute = true; G.doc.layers[2].hidden = true; G.doc.layers[0].editing = false; ++G.version; }
    if (seekBeat >= 0) { G.player.seek(G.doc.beatToSec(seekBeat)); }
    if (startPlay) G.player.play();
    paperW = G.showPaper ? kPaperWidth : 0; analysisW = G.showAnalysis ? kAnalysisWidth : 0;
    if ((G.showPaper || G.showAnalysis) && !IsWindowMaximized()) SetWindowSize(std::min(os::monitorWorkWidth() - 8, GetScreenWidth() + (int)paperW + (int)analysisW), GetScreenHeight());

    if (barsArg.first >= 0) { G.filterOn = true; G.filterA = G.doc.bars()[(size_t)barsArg.first].start; G.filterB = G.doc.bars()[(size_t)barsArg.second].start; }
    if (!exportArg.empty()) {
        const std::string ext = exportArg.substr(exportArg.size() - 3);
        lateExport = exportArg;
        if (!G.link) exportTo(G.doc, exportArg, ext == "mid" ? 0 : ext == "wav" ? 1 : 2, G.filterOn ? G.filterA : -1.0, G.filterOn ? G.filterB : -1.0, findSoundfont(), rateArg);
        say(exportResult.empty() ? "exported" : exportResult, 60);
    }
    if (!addDialog.empty()) openAddMidi(addDialog);
    if (!mergeTest.empty()) { std::vector<MidiPart> parts; double bp; std::string er; if (Doc::scanMidi(mergeTest, parts, bp, er)) { std::vector<ImportPick> all(parts.size()); for (size_t k = 0; k < all.size(); ++k) all[k].target = (int)std::min(k, G.doc.layers.size() - 1); addMidi(mergeTest, ImportMode::Layered, &all); } }
    for (const std::string& s : scaleArgs) {
        int b = 0, root = 0, type = 0;
        if (std::sscanf(s.c_str(), "%d:%d:%d", &b, &root, &type) == 3) G.doc.barProps[std::max(0, b - 1)].scales = { tonal::Scale{ root, type } };
    }
    for (const std::string& s : paperFromArgs) {
        const size_t k = s.rfind(':');
        if (k == std::string::npos) continue;
        for (Layer& l : G.doc.layers) if (l.name == s.substr(0, k)) l.paperFrom = std::atoi(s.c_str() + k + 1);
    }
    if (!paperOpts.empty()) {
        G.doc.paper.bpmEveryBar = paperOpts.find("bpm") != std::string::npos;
        G.doc.paper.breakAtChange = paperOpts.find("break") != std::string::npos;
        G.doc.paper.accents = paperOpts.find("accent") != std::string::npos; G.doc.paper.noLegend = paperOpts.find("clean") != std::string::npos; G.doc.paper.graphs = paperOpts.find("graph") != std::string::npos; G.doc.paper.scaleList = paperOpts.find("scalelist") != std::string::npos;
    }
    if (!titleArg.empty()) G.doc.title = titleArg;
    for (const std::string& s : renameArgs) {
        const size_t k = s.find(':');
        if (k != std::string::npos) for (Layer& l : G.doc.layers) if (l.name == s.substr(0, k)) l.name = s.substr(k + 1);
    }
    G.doc.paper.fromBar = paperFrom; G.doc.paper.toBar = paperTo;
    if (fitOctaves) {   // each channel's octave: the one that needs the fewest arrows in the bars written
        Doc& d = G.doc;
        std::vector<const Note*> notes; d.collectPlayed(notes);
        for (size_t li = 0; li < d.layers.size(); ++li) {
            if (d.layers[li].drum) continue;
            long best = -1; int bestOct = d.layers[li].baseOctave;
            for (int o = 0; o <= 8; ++o) {
                long cost = 0;
                for (const Note* n : notes) {
                    if (n->layer != li) continue;
                    const int b = d.barAt(n->start) + 1;
                    if ((paperFrom && b < paperFrom) || (paperTo && b > paperTo)) continue;
                    const auto sc = d.scalesOfBar(b - 1);
                    const int root = sc.empty() ? 0 : sc[0].root;
                    const int rel = n->pitch - ((o + 1) * 12 + root);
                    cost += std::abs(rel >= 0 ? rel / 12 : -((-rel + 11) / 12));
                }
                if (best < 0 || cost < best) { best = cost; bestOct = o; }
            }
            d.layers[li].baseOctave = bestOct;
        }
    }
    std::string dumpText;
    if (!paperDump.empty()) setPaperDump(&dumpText);
    if (!pdfPath.empty()) { std::string err; if (!writePaperPdf(pdfPath, err)) say(err); else G.lastPdf = pdfPath; }
    if (!paperDump.empty()) { setPaperDump(nullptr); std::ofstream(paperDump, std::ios::binary) << dumpText; }
    int frame = 0, idle = 0;
    Vector2 lastMouse = GetMousePosition();
    static bool hostAsked = false;
    while (!G.quit) {
        if (WindowShouldClose() && !G.closePending) askBeforeClosing();
        if (G.closePending && G.modal != App::Modal::ConfirmClose) {    // Cancel or Esc
            if (G.closeFinal) G.modal = App::Modal::ConfirmClose;
            else {
                G.closePending = false;
                if (G.link && G.closeFromHost) { G.link->asking = 0; G.link->declined = 1; }
                G.closeFromHost = false;
            }
        }
        if (G.link) {
            const int closing = G.link->closeRequest;
            if (closing && !hostAsked) {
                hostAsked = true;
                G.closeFinal = closing == 2;
                if (G.dirty) { G.closeFromHost = true; G.link->asking = 1; }
                askBeforeClosing();
                if (G.quit) break;
            }
            if (!closing) hostAsked = false;
            G.link->uiAlive = G.link->uiAlive + 1;
            if ((frame % 60) == 0 && parentPid && !os::parentAlive(parentPid)) break;
            readRoutes();
            // A new engine group for a channel has come up.
            static int seenToken = 0;
            if (G.link->lastAddedToken != seenToken) {
                seenToken = G.link->lastAddedToken;
                auto it = pendingNewGroup.find(seenToken);
                if (it != pendingNewGroup.end() && G.link->lastAddedGroup > 0 && it->second < (int)G.doc.layers.size()) {
                    snapshot();
                    G.doc.layers[(size_t)it->second].group = G.link->lastAddedGroup;
                    G.doc.layers[(size_t)it->second].channel = 0;
                    changed();
                    syncRoutes();
                    say(G.doc.layers[(size_t)it->second].name + " has its own engine now");
                }
                if (it != pendingNewGroup.end()) pendingNewGroup.erase(it);
            }
        }
        if (!lateExport.empty() && G.link && frame == 20) {
            const std::string ext = lateExport.substr(lateExport.size() - 3);
            auto copy = std::make_shared<Doc>(G.doc);
            const std::string p = lateExport; const int rt = rateArg;
            exportCancel = false; exportState = 1;
            g_render = std::thread([copy, p, ext, rt] { exportTo(*copy, p, ext == "wav" ? 1 : 2, -1.0, -1.0, "", rt); exportState = 0; std::ofstream(std::filesystem::u8path(p + ".result")) << (exportResult.empty() ? "ok" : exportResult); });
            lateExport.clear();
        }
        if (!saveGraph.empty() && frame == 45) { G.graphImagePath = saveGraph; saveGraph.clear(); }
        applyLayerLive();
        // Recompile for playback only when nothing is in the middle of a drag.
        if (G.compiledVersion != G.version && !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            G.player.setSong(compileSong(G.doc, G.routes));
            G.compiledVersion = G.version;
        }
        autosaveIfNeeded(false);

        // Drawing less when nothing moves keeps a small machine cool.
        const Vector2 mp = GetMousePosition();
        const bool busy = mp.x != lastMouse.x || mp.y != lastMouse.y || IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || GetMouseWheelMove() != 0.f || G.player.playing() || GetKeyPressed() != 0 || frame < 10 || paperW != (G.showPaper ? kPaperWidth : 0.f) || analysisW != (G.showAnalysis ? kAnalysisWidth : 0.f);
        lastMouse = mp;
        idle = busy ? 0 : idle + 1;
        SetTargetFPS(idle > 90 ? 30 : 60);

        const float W = (float)GetScreenWidth(), H = (float)GetScreenHeight();
        // Panes slide open.
        const auto slide = [](float& v, float target) { v += (target - v) * 0.3f; if (std::fabs(v - target) < 1.f) v = target; };
        slide(paperW, G.showPaper ? kPaperWidth : 0.f);
        slide(analysisW, G.showAnalysis ? kAnalysisWidth : 0.f);
        const float top = 68, bottom = H - 24;
        float left = 44;   // the rail
        const float channelsW = G.showChannels ? 300.f : 0.f;
        // The main view keeps at least 420 wide: side panes give way first.
        float pw = paperW, aw = analysisW;
        const float room = W - left - channelsW - 420.f;
        if (pw + aw > room && pw + aw > 0) { const float k = std::max(0.f, room) / (pw + aw); pw *= k; aw *= k; }

        const double workStart = GetTime();
        ui::beginFrame();
        BeginDrawing();
        ClearBackground(T.bg);
        if (G.modal != App::Modal::None) keys();

        const Rectangle tabsR{ left + channelsW, top, W - left - channelsW - pw - aw, 26 };
        const Rectangle mainR{ tabsR.x, top + 26, tabsR.width, bottom - top - 26 };
        if (G.mainView == App::Main::Cube) drawCube(mainR); else drawTimeline(mainR);
        drawRail(top, bottom);
        if (G.showChannels) { if (G.sideTab == 1) drawVersions(Rectangle{ left, top, channelsW, bottom - top }); else drawChannels(Rectangle{ left, top, channelsW, bottom - top }); }
        if (pw > 1) drawPaper(Rectangle{ mainR.x + mainR.width, top, pw, bottom - top });
        if (aw > 1) drawAnalysis(Rectangle{ mainR.x + mainR.width + pw, top, aw, bottom - top });
        drawTabs(tabsR);
        drawTransport(W);
        drawMenuBar(W);
        drawStatus(W, H);
        drawModals();
        if (G.modal == App::Modal::None) keys();
        ui::endFrame();
        rlDrawRenderBatchActive();
        { const double w = (GetTime() - workStart) * 1000.0; workSum += w; workMax = std::max(workMax, w); ++workN; if (w > 16.0) ++workLate; }
        if (!G.graphImagePath.empty() && G.graphRect.width > 1) {
            // Written beside the target first: the image library can't open every name Windows can.
            rlDrawRenderBatchActive();
            Image img = LoadImageFromScreen();
            ImageCrop(&img, G.graphRect);
            const std::string tmp = std::string(GetApplicationDirectory()) + "lepp_graph_tmp.png";
            const bool wrote = ExportImage(img, tmp.c_str());
            UnloadImage(img);
            std::error_code ec;
            if (wrote) { std::filesystem::copy_file(std::filesystem::u8path(tmp), std::filesystem::u8path(G.graphImagePath), std::filesystem::copy_options::overwrite_existing, ec); std::filesystem::remove(std::filesystem::u8path(tmp), ec); }
            say(wrote && !ec ? "Image stored at " + G.graphImagePath : std::string("Could not store the image."), 8.0);
            G.graphImagePath.clear();
        }
        const bool shootNow = !shotPath.empty() && frame + 1 == shotFrame;
        if (!shotDir.empty() && IsKeyPressed(KEY_F12)) {
            rlDrawRenderBatchActive();
            Image img = LoadImageFromScreen();
            static int shotCounter = 0;
            ExportImage(img, (shotDir + "/shot_" + std::to_string(shotCounter++) + ".png").c_str());
            UnloadImage(img);
        }
        if (shootNow) {
            rlDrawRenderBatchActive();
            Image img = LoadImageFromScreen();
            ExportImage(img, shotPath.c_str());
            UnloadImage(img);
        }
        EndDrawing();

        ++frame;
        if (shootNow) break;
    }

    if (!statsPath.empty()) if (FILE* f = fopen(statsPath.c_str(), "w")) { fprintf(f, "frames %d avg %.2f ms max %.1f ms over16ms %d notes %zu layers %zu\n", workN, workSum / std::max(1, workN), workMax, workLate, G.doc.noteCount(), G.doc.layers.size()); fclose(f); }
    G.player.pause();
    os::sleepMs(5);
    G.player.stop();
    if (g_saver.joinable()) g_saver.join();
    exportCancel = true;
    if (g_render.joinable()) g_render.join();
    if (G.link && G.discard) {
        // "Don't save": nothing of this session comes back on the next opening.
        os::removeFile(kAutosave); os::removeFile(kBridge);
        if (!G.link->closeRequest) G.link->uiClosed = 1;
    } else if (G.link) {
        viewToDoc();
        { std::string err; G.doc.saveProject(kAutosave, err); }
        // Either way the classic screen can pick the song up later.
        G.doc.saveLegacyProject(kBridge);
        if (!G.link->closeRequest) G.link->uiClosed = 1;
    }
    ui::shutdown();
    CloseWindow();
    return 0;
}
