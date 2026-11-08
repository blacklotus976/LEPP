// MidiEditorGame.h
// The professional MIDI editor IGame: a small piano-key strip (visible but
// short — this is an editor, not a falling-notes game), a vertical
// falling-notes grid (time flows downward toward the keys, pitch is the X
// axis, matching the keys below it), multi-channel notes colored by
// channel, drag to move/resize, box-select in dead space, a right-click
// menu (Select/Copy/Delete/To Chord/Change Channel/Parallelism), a
// draggable timeline end-marker to extend the piece, MIDI save/load using
// the midifile library already vendored in this project (RESEARCH PART/
// midifile), and a native project save (JSON) that preserves parallelism
// branches MIDI export can't represent.
//
// PARALLELISM (git-merge-for-falling-notes): select a group of notes
// spanning a time range, right-click -> Parallelism, and that time range
// becomes a ParallelBranch — a side-by-side set of independent "versions"
// of that same span (the selected notes become version 0; a blank version 1
// appears next to it to compose an alternative in). More versions can be
// added. The native project save keeps every version of every branch
// (nothing is lost); MIDI export is necessarily linear, so each branch has
// a "keep for export" version index, and export flattens to just that one
// per branch. THIS IS A BEST-EFFORT FIRST PASS, not the polished final
// version — see the .cpp for exactly what's simplified (in particular: a
// branch's side-by-side lanes render at a compressed pitch width rather
// than a full-resolution sub-canvas each).
#pragma once
#include "IGame.h"
#include "IMusicEngine.h"
#include "IAudioAPI.h"
#include "IChannel.h"
#include "ImGuiPanel.h"
#include <memory>
#include <vector>
#include <string>
#include <optional>
#include <array>
#include <functional>

struct MidiEditorNote {
    int id = 0;
    int pitch = 60;          // MIDI note number 0-127
    int channel = 0;         // 0-15
    double startBeat = 0.0;  // position on the timeline, in quarter-note beats
    double lengthBeats = 1.0;
    bool selected = false;
    // Which imported .mid this note came from ("" for a note typed directly
    // in the editor). Set by importMidiFile(); shown on hover so, once two
    // imports collide and land in a ParallelBranch, you can tell which
    // version is which without guessing.
    std::string sourceLabel;
};

// One "parallelism" region: a time span [startBeat, endBeat) that has been
// split into N independently-editable side-by-side versions instead of one
// flat timeline. `keepVersionForExport` is which one a linear MIDI export
// uses; the native project save keeps all of them.
struct ParallelBranch {
    int id = 0;
    double startBeat = 0.0;
    double endBeat = 0.0;
    std::vector<std::vector<MidiEditorNote>> versions; // always >= 2
    int keepVersionForExport = 0;
    // Which version PLAYBACK actually sounds while comparing, independent of
    // which one export uses. -1 == "follow keepVersionForExport" (the
    // original behavior); set to a specific index via the branch's
    // right-click menu to audition that version without committing to it as
    // the export choice — this is how you A/B two colliding imports before
    // deciding which is better.
    int auditionVersion = -1;
};

class MidiEditorGame : public IGame {
public:
    MidiEditorGame();
    ~MidiEditorGame() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void shutdown() override;
    const char* name() const override { return "MIDI Editor"; }
    // This IS a real multi-channel editor — 16 channels, each its own GM
    // instrument — so it needs an engine that actually implements per-
    // channel presets to mean anything. SoundFontEngine is the one built-in
    // that does (see Engines/SoundFont/SoundFontEngine.h's real
    // setChannelPreset/16-channel IChannel implementation); the host
    // (ControlPanel::setActiveGame) reads this and auto-boots it, the same
    // way any other IGame's requested default component works.
    std::string defaultMusicEngine() const override { return "SoundFontEngine"; }
    bool hidesOtherScreens() const override { return true; }

    // `engine` is still needed directly for engine-specific, non-audio
    // state (the channels panel's IChannel preset/mute — that's not
    // something IAudioAPI exposes, nor should it be, since it's per-engine
    // config, not a real-time audio call).
    void setActiveEngine(IMusicEngine* engine) override { m_engine = engine; }

    // What actually PLAYS notes. NOT a raw IAudioAPI* — that bypassed
    // whatever Translation Layer is configured (e.g. "VST3 Note Router"),
    // which is exactly the same real pipeline every other input source
    // (keyboard, MIDI-in) goes through via ControlPanel::wireInputToApi().
    // The host hands in a callback that already does that routing (plus
    // mute-checking and the m_apiMutex lock live input uses), so the MIDI
    // editor's playback is indistinguishable, from the engine's point of
    // view, from a real key being pressed — same lock, same translation
    // layer, same mute flag.
    void setNoteSink(NoteSink sink) override { m_noteSink = std::move(sink); }
    void setGameHost(IGameHost* host) override { m_host = host; }
    void tick() override;

    // ── MIDI I/O (linear — flattens parallelism to keepVersionForExport) ───
    bool saveToMidiFile(const std::string& path) const;
    bool loadFromMidiFile(const std::string& path); // replaces the current note set, clears branches

    // Additive import: reads `path` (never modified — this is a read-only
    // parse, like loadFromMidiFile) and merges its notes into the CURRENT
    // project instead of replacing it. Notes are tagged with `sourceLabel`.
    // Where an incoming note's time span overlaps something already on the
    // main timeline, both sides are pulled into a new ParallelBranch (the
    // existing content as version 0, the imported content as version 1) so
    // nothing is silently lost or overwritten; non-overlapping incoming
    // notes are appended straight to the main timeline. This is the
    // "load multiple MIDIs, they merge via parallelism when notes clash"
    // behavior.
    bool importMidiFile(const std::string& path, const std::string& sourceLabel);

    // ── Native project I/O (JSON) — preserves every parallelism version ────
    bool saveProject(const std::string& path) const;
    bool loadProject(const std::string& path);

    // Safety net for "I closed it by accident" / "I switched games without
    // saving": if there are unsaved edits (m_dirty), silently writes the
    // full project (every parallelism version, nothing flattened) to a
    // fixed autosave path and clears m_dirty. Called from the two places
    // that can actually lose data — ControlPanel::setActiveGame() switching
    // away (which destroys this object) and this class's own destructor —
    // NOT from the panel window's X-button close, because closing the
    // window does NOT destroy this object or its notes (see createScreen():
    // the panel is recreated on next SHOW, m_notes/m_branches never
    // touched), so "press reshow" already loses nothing by construction.
    void autosaveIfDirty();
    bool isDirty() const { return m_dirty; }

protected:
    // The classic ImGui screen.
    bool createScreen() override;
    void destroyScreen() override;
    // The default screen: lepp_midieditor.exe (raylib, its own process).
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override;

private:
    bool m_finalClose = false, m_refusedClose = false;
    bool screenRefusedClose() override { const bool r = m_refusedClose; m_refusedClose = false; return r; }
    struct EditorLink;
    std::unique_ptr<EditorLink> m_link;
    IGameHost* m_host = nullptr;
    void linkLoop();
    void publishRoutes();
    void runLinkCommands();

    class Panel;
    std::unique_ptr<Panel> m_panel;

    IMusicEngine* m_engine = nullptr;   // channels panel only (IChannel) — not used for playback anymore
    NoteSink m_noteSink;                 // playback goes through this — see setNoteSink()

    std::vector<MidiEditorNote> m_notes;
    int m_nextNoteId = 1;
    int m_nextBranchId = 1;
    int m_currentChannel = 0;
    double m_timelineLengthBeats = 64.0; // extendable via the drag handle

    std::vector<ParallelBranch> m_branches;

    // Set on every note-data mutation (add/delete/move/resize/channel-change/
    // parallelism edit/import), cleared on any successful save (manual or
    // autosave) — drives autosaveIfDirty() and the status bar's "unsaved
    // changes" indicator.
    bool m_dirty = false;
    void markDirty() { m_dirty = true; }

    // playback
    bool m_playing = false;
    double m_playheadBeat = 0.0;
    float m_playbackSpeed = 1.0f;
    double m_beatsPerSecond = 2.0; // 120 BPM default (120/60)

    void addNote(std::vector<MidiEditorNote>& list, int pitch, int channel, double startBeat, double lengthBeats);
    void deleteNote(std::vector<MidiEditorNote>& list, int id);
    void deleteSelected(std::vector<MidiEditorNote>& list);
    void changeSelectedChannel(std::vector<MidiEditorNote>& list, int newChannel);
    void expandToChord(std::vector<MidiEditorNote>& list, int noteId, const std::vector<int>& intervalSemitones);
    void tickPlayback(double dtSeconds);
    void stopAllSounding();

    // Turns the currently-selected notes in `list` into a new ParallelBranch
    // covering their combined time span: those notes become version 0,
    // removed from `list`; a blank version 1 is added alongside them.
    // Returns the new branch's id, or -1 if nothing was selected.
    int createParallelBranch(std::vector<MidiEditorNote>& list);
    void addVersionToBranch(int branchId);
    ParallelBranch* findBranch(int branchId);
    // The branch (if any) whose [startBeat,endBeat) covers this beat —
    // notes inside it live in one of its version lists, not m_notes.
    ParallelBranch* branchAtBeat(double beat);

    // Which pitches currently have a live noteOn from playback, and on
    // WHICH channel — -1 = not sounding. Tracking channel (not just a bool)
    // matters because noteOff must target the same channel noteOn used;
    // hardcoding channel 0 here would leave notes stuck on any other
    // channel if two channels happened to share a pitch.
    std::array<int, 128> m_soundingChannel{}; // default-initialized to 0, but see init() which fills -1
};
