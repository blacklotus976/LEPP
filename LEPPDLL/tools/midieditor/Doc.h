// Doc.h -- the song, with no graphics and no audio.
//
// A song is a LANE of notes on one timeline. A lane may hold BRANCHES: time spans
// [start, end) with several variant lanes side by side, and each of those lanes
// may hold branches of its own, to any depth. Notes keep absolute beat positions,
// so branches may nest or overlap freely.
//
// Layers are the song's channels. A layer is what a note belongs to (a track and
// channel of a MIDI, or one you made). Its route says where it sounds: an engine
// group and a channel of that engine. So many layers can share an engine channel,
// and a song can have far more than 16 of them.
//
// Three things about a layer never affect each other:
//   editing : it appears and can be changed
//   mute/solo/gain : whether and how loud it plays
//   hidden : it is temporarily out of sight
#pragma once
#include "Tonal.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace med {

constexpr double kMinLen = 1.0 / 128.0;

struct Note {
    double start = 0.0, len = 1.0;   // quarter-note beats
    int id = 0;
    uint16_t layer = 0;
    uint8_t pitch = 60, vel = 100;
    bool sel = false;
    float amp = 1.0f;                // this note's own amp override, on top of its velocity
    double end() const { return start + len; }
    int playVel() const { const int v = (int)(vel * amp + 0.5f); return v < 1 ? (amp <= 0.0f ? 0 : 1) : v > 127 ? 127 : v; }
};

struct Branch;
struct Lane {
    int id = 0;
    std::string name;
    std::vector<Note> notes;         // sorted by start (see sortNotes)
    double maxLen = 0.0;             // longest note, bounds the search for what sounds at a beat
    std::vector<Branch> branches;
    void sortNotes();
};
struct Branch {
    int id = 0;
    double start = 0.0, end = 0.0;
    std::vector<Lane> lanes;
    int exportLane = 0;              // the one a .mid export keeps
    int listenLane = -1;             // -1 = follow exportLane
    int playedLane() const { return listenLane >= 0 && listenLane < (int)lanes.size() ? listenLane : exportLane; }
};

struct Layer {
    std::string name, source;        // source: the file it came from
    int program = 0;                 // General MIDI program
    bool drum = false;
    int midiChannel = 0;             // the channel it writes to in a .mid
    uint32_t color = 0xFFFFFFFF;     // RGBA
    int group = 0, channel = 0;      // route: engine group (0 = main) and its channel
    bool editing = true, hidden = false, mute = false, solo = false;
    float gain = 1.0f;
    int baseOctave = 4;              // for the paper
    int paperFrom = 0;               // the paper writes this channel from this bar on (0 = everywhere)
};
// How the paper is written out.
struct PaperOpts {
    bool bpmEveryBar = false;        // the tempo over every bar, not only where it changes
    bool breakAtChange = false;      // a new line where the scale or the tempo changes
    bool accents = false;            // mark the note a line leaps to
    bool scaleList = false;          // one key for the whole page: its notes listed under the title, no key over the bars
    bool noLegend = false;           // no explanation under the title
    bool graphs = false;             // a small pull-to-home graph under every voice, one point per chord or note
    int fromBar = 0, toBar = 0;      // only these bars (1-based, 0 = from the start / to the end), numbered from 1
};

struct TempoPt { double beat = 0.0, bpm = 120.0; };
struct MeterPt { double beat = 0.0; int num = 4, den = 4; };
struct BarProps { int grid = 0; std::vector<tonal::Scale> scales; int writeLayer = -1; double paperBpm = 0.0; };   // 0 / empty / -1 = as the bar before
struct Bar { double start = 0.0, beats = 4.0; int num = 4, den = 4; };

enum class ImportMode { Replace, Parallel, Layered, Append };
// One channel inside a MIDI file, before it is added.
struct MidiPart { std::string name; int program = 0, midiChannel = 0, notes = 0, low = 127, high = 0; bool drum = false; };
// What to do with it. target: -1 a new channel, -2 leave it out, otherwise an existing channel.
// group/channel: where a new channel sounds; -1 finds a free channel on the main engine.
struct ImportPick { int target = -1, group = -1, channel = -1; };
struct ViewState { std::vector<int> folded; double grid = 0.0, position = 0.0; bool snapScale = false, askBeforePlay = true, linkScroll = true, filterOn = false; int active = 0; double filterA = 0.0, filterB = 0.0; };

struct Doc {
    Lane root;
    std::vector<Layer> layers;
    std::vector<TempoPt> tempo{ {} };
    std::vector<MeterPt> meters{ {} };
    std::map<int, BarProps> barProps;
    PaperOpts paper;
    std::vector<int> lastConflicts;  // blocks the last add made from overlaps; not stored
    ViewState view;                  // choices that belong to the song, kept with it
    std::vector<tonal::Home> homes;
    tonal::Params params;
    double endBeat = 64.0;
    int nextNote = 1, nextLane = 2, nextBranch = 1;
    std::string title, path;

    Doc() { root.id = 1; root.name = "Main"; rebuildTime(); }

    // ── Time ─────────────────────────────────────────────────────────────────
    void rebuildTime();              // after tempo, meters or endBeat changed
    double beatToSec(double beat) const;
    double secToBeat(double sec) const;
    double bpmAt(double beat) const;
    const std::vector<Bar>& bars() const { return m_bars; }
    int barAt(double beat) const;
    int gridOfBar(int bar) const;    // cells per bar, inherited forward
    std::vector<tonal::Scale> scalesOfBar(int bar) const;
    void setBarBpm(int bar, double bpm);
    void setBarMeter(int bar, int num, int den);
    void noteContentEnd();           // grow endBeat to cover every note

    // ── Tree ─────────────────────────────────────────────────────────────────
    Lane* findLane(int id);
    Branch* findBranch(int id);
    Lane* parentOfBranch(int branchId);
    Branch* parentOfLane(int laneId);
    void forEachLane(const std::function<void(Lane&)>& fn);
    void forEachLane(const std::function<void(const Lane&)>& fn) const;
    size_t noteCount() const;
    // The lane that really sounds at a beat, following the chosen variants down.
    Lane* playedLaneAt(double beat);
    // Every note that plays. useExport: follow exportLane, ignoring what you listen to.
    void collectPlayed(std::vector<const Note*>& out, bool useExport = false) const;

    // ── Layers ───────────────────────────────────────────────────────────────
    int addLayer(const std::string& name, int program, bool drum, const std::string& source = "");
    void removeLayer(int index);     // its notes go with it
    bool anySolo() const;
    bool layerAudible(int i) const;
    void autoRoute(int channelsAvailable);       // for a freshly loaded MIDI only: it rewrites main-engine routes
    void routeLayer(int index, int channelsAvailable);   // this one only: a channel with its sound, else a free one
    static bool scanMidi(const std::string& path, std::vector<MidiPart>& parts, double& firstBpm, std::string& err);

    // ── Notes ────────────────────────────────────────────────────────────────
    Note& addNote(Lane& lane, int pitch, int layer, double start, double len, int vel = 100);
    // On every selected note.
    void transposeSelected(int semitones);
    void shiftSelected(double beats);
    void lengthenSelected(double beats);
    void scaleLengthSelected(double factor);
    void quantizeSelected(double gridBeats);
    void velocitySelected(int delta);
    void ampSelected(float amp);
    void deleteSelected();
    void clearSelection();
    int selectedCount() const;
    double paperBpmAt(int bar) const;      // the paper's own tempo, notation only; 0 = the MIDI's
    int fitGrid(int bar) const;            // smallest grid every onset of the bar lies on; 0 = none does
    int writeLayerAt(double beat) const;   // the channel the paper writes on in this bar; -1 if there is none
    void rescaleBars(int firstBar, int lastBar, const tonal::Scale& from, const tonal::Scale& to);   // notes keep their degrees
    void toChord(Lane& lane, int noteId, const std::vector<int>& offsets);   // the root stays, the chord is added
    void sortAll();
    std::vector<Note> copySelected() const;
    void pasteAt(Lane& lane, std::vector<Note> clip, double beat);
    void moveSelectedToLayer(int layer);

    // ── Parallelism ──────────────────────────────────────────────────────────
    // The selected notes of `lane` become variant 0 of a new branch, with an empty
    // variant 1 beside them. Returns the branch id, or -1 if nothing was selected.
    int makeParallel(Lane& lane);
    Lane* addVariant(Branch& b, const std::string& name = "");
    Lane* duplicateVariant(Branch& b, int laneIndex);
    void removeVariant(Branch& b, int laneIndex);
    bool mergeVariant(int branchId, int from, int into);   // notes and inner blocks join; one left closes the block
    int addEmptyBlock(Lane& lane, double start, double end);
    void settleChannel(int branchId, int layer, int choice);   // of a two-sided block, this channel only: 0 first side, 1 second, 2 both
    // Keep one variant: its notes go back into the parent and the branch ends.
    void collapseBranch(int branchId, int laneIndex);
    void insertTime(double beat, double amount);   // pushes everything later (ripple)

    // ── Files ────────────────────────────────────────────────────────────────
    bool importMidi(const std::string& path, ImportMode mode, std::string& err, const std::vector<ImportPick>* picks = nullptr);
    bool exportMidi(const std::string& path, std::string& err, double fromBeat = -1.0, double toBeat = -1.0) const;
    bool saveProject(const std::string& path, std::string& err) const;
    bool loadProject(const std::string& path, std::string& err);   // this format or the older one
    bool saveLegacyProject(const std::string& path) const;         // for the classic ImGui editor

private:
    struct TimeSeg { double beat, sec, bpm; };
    std::vector<TimeSeg> m_time;
    std::vector<Bar> m_bars;
};

// ── Chords formed by notes sounding together ─────────────────────────────────
struct ChordShape { const char* label; std::vector<int> offsets; };
const std::vector<ChordShape>& chordShapes();
struct ChordName { int root = -1, shape = -1; };
ChordName nameChord(tonal::Mask pcs, int bassPc = -1);
std::string chordText(tonal::Mask pcs, int bassPc = -1);
struct ChordRegion { double start, end; tonal::Mask pcs; int bass; };
// Regions of a lane where the sounding notes of the shown layers form a known chord.
void chordRegions(const Lane& lane, const std::vector<Layer>& layers, std::vector<ChordRegion>& out);

// ── Analysis (P, T, U, E) ────────────────────────────────────────────────────
struct Frame {
    double beat = 0, sec = 0, dt = 0;
    tonal::Mask pcs = 0;
    int bass = -1, attacks = 0;
    std::vector<double> T, P, b, b0; // per home; b0 the belief on arriving, b on leaving
    double H = 0, M = 0, U = 0, S = 0, Mf = 0, speed = 0;
};
// One frame per chord, as long as the chord really lasts: dt is its real duration in
// seconds. A new frame starts where the set of sounding notes changes. Onsets under 1/14
// beat apart count as one chord. Silence holds the belief. Felt values inside a frame
// follow b(t) = P + (b0 - P) e^(-t/tau); use feltAt().
// focus: -1 every channel, -2 the paper's channel bar by bar, otherwise that one channel.
std::vector<Frame> analyze(const Doc& doc, bool onlyEditing, int focus = -1);

// Audio export. Uses the versions chosen for export, and honours mute, solo and faders.
struct RenderOptions {
    std::string soundfont;
    double fromBeat = -1.0, toBeat = -1.0;   // -1 = the whole song
    int rate = 44100;
    std::atomic<float>* progress = nullptr;
    std::atomic<bool>* cancel = nullptr;
};
bool renderAudio(const Doc& doc, const RenderOptions& opt, std::vector<int16_t>& stereoPcm, std::string& err);
bool writeWav(const std::string& path, const std::vector<int16_t>& stereoPcm, int rate, std::string& err);
bool writeWav24(const std::string& path, const std::vector<float>& stereo, int rate, std::string& err);
std::vector<float> resampleStereo(const std::vector<float>& in, int fromRate, int toRate);   // windowed sinc

const char* gmName(int program);
std::string pitchText(int pitch);
uint32_t layerColor(int index);

} // namespace med
