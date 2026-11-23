#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shobjidl.h>

#include "MidiEditorGame.h"
#include "GMInstrumentNames.h"
#include "MidiEdShared.h"
#include <atomic>
#include <filesystem>
#include <mutex>
#include <set>
#include <tuple>
#include <thread>
#include <vector>
#include "IChannel.h"
#include "imgui.h"
#include "MidiFile.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>

using namespace smf;

// ───────────────────────── small helpers ───────────────────────────────────

// THE actual root cause of "MidiEditorGame makes no sound": every engine
// (SoundFontEngine's validNotes check in particular — see its noteOn, which
// silently `return false`s for any name not in the set it scanned from WAV
// filenames) and every other input path in this codebase (ControlPanel::
// wireInputToApi, GameEngine, DJMode, DrumEngine, GuitarStringEngine, ...)
// uses "note_C4"-style names, matching the vendored sample files
// (real_samples_wav/note_C4.wav etc). This helper was producing bare "C4"
// with no prefix — every single noteOn/noteOff from the MIDI editor was
// therefore silently rejected by SoundFontEngine's non-empty validNotes
// filter. Not a crash, not a hang — total silence, by design of that check,
// because the name never matched anything.
static const char* pitchName(int pitch) {
    static const char* n[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    static char buf[16];
    std::snprintf(buf, sizeof(buf), "note_%s%d", n[((pitch % 12) + 12) % 12], pitch / 12 - 1);
    return buf;
}
static bool isBlackKey(int pitch) {
    static const bool black[] = {false,true,false,true,false,false,true,false,true,false,true,false};
    return black[((pitch % 12) + 12) % 12];
}

// Distinct, stable color per MIDI channel (0-15) — every falling note, the
// channel-picker swatches, and the piano keys' "last played on channel X"
// highlight all read off this one table so a channel means the same color
// everywhere in the editor.
static ImU32 channelColor(int channel, float alpha = 1.0f) {
    float hue = (channel % 16) / 16.0f;
    float r, g, b;
    ImGui::ColorConvertHSVtoRGB(hue, 0.65f, 0.85f, r, g, b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, alpha));
}

// Named chord shapes as semitone offsets from the root — "To Chord" replaces
// the clicked note with the root plus these offsets, same channel, same
// start/length, per the spec ("list all and have them added").
struct ChordShape { const char* label; std::vector<int> offsets; };
static const std::vector<ChordShape>& chordShapes() {
    static const std::vector<ChordShape> shapes = {
        {"Fifth (power chord)",   {0, 7}},
        {"Major triad",           {0, 4, 7}},
        {"Minor triad",           {0, 3, 7}},
        {"Augmented",             {0, 4, 8}},
        {"Diminished",            {0, 3, 6}},
        {"Major 7th",             {0, 4, 7, 11}},
        {"Minor 7th",             {0, 3, 7, 10}},
        {"Dominant 7th",          {0, 4, 7, 10}},
        {"Dominant 9th",          {0, 4, 7, 10, 14}},
        {"Dominant 11th",         {0, 4, 7, 10, 14, 17}},
        {"Dominant 13th",         {0, 4, 7, 10, 14, 17, 21}},
    };
    return shapes;
}

// A plain native file dialog helper — same IFileDialog pattern as
// VST3Browse.cpp, but for a single file (not a folder) and kept as its own
// self-contained function here rather than shared, since this file has no
// reason to depend on VST3Host.
static std::string nativeFileDialog(bool forSave, const wchar_t* filterName, const wchar_t* filterSpec) {
    std::string result;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool needUninit = SUCCEEDED(hr);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return result;

    IFileDialog* dialog = nullptr;
    HRESULT create = forSave
        ? CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))
        : CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (SUCCEEDED(create)) {
        COMDLG_FILTERSPEC filter{ filterName, filterSpec };
        dialog->SetFileTypes(1, &filter);
        dialog->SetDefaultExtension(forSave && std::wstring(filterSpec).find(L"json") != std::wstring::npos ? L"lmproj" : L"mid");
        if (SUCCEEDED(dialog->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR pathW = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &pathW))) {
                    int len = WideCharToMultiByte(CP_UTF8, 0, pathW, -1, nullptr, 0, nullptr, nullptr);
                    if (len > 0) {
                        std::string buf(len, '\0');
                        WideCharToMultiByte(CP_UTF8, 0, pathW, -1, buf.data(), len, nullptr, nullptr);
                        buf.resize(strlen(buf.c_str()));
                        result = buf;
                    }
                    CoTaskMemFree(pathW);
                }
                item->Release();
            }
        }
        dialog->Release();
    }
    if (needUninit) CoUninitialize();
    return result;
}

// ───────────────────────── the editor panel ─────────────────────────────────

class MidiEditorGame::Panel : public ImGuiPanel {
public:
    explicit Panel(MidiEditorGame* owner) : m_owner(owner) {}

protected:
    void onFrame(ImGuiIO& io, int, int) override {
        refreshEngineChannelCache();
        drawToolbar();
        ImGui::Separator();

        float statusBarHeight = 22.0f;
        float keysHeight = 40.0f;
        float channelsPanelWidth = m_showChannelsPanel ? 250.0f : 0.0f;
        ImVec2 avail = ImGui::GetContentRegionAvail();
        ImVec2 gridSize(avail.x - channelsPanelWidth - (m_showChannelsPanel ? 8.0f : 0.0f),
                         avail.y - keysHeight - statusBarHeight - 16.0f);

        ImGui::BeginChild("##gridArea", ImVec2(gridSize.x, gridSize.y + keysHeight + 8.0f), false);
        drawGrid(gridSize);
        ImGui::Spacing();
        drawKeys(ImVec2(gridSize.x, keysHeight));
        ImGui::EndChild();

        if (m_showChannelsPanel) {
            ImGui::SameLine();
            ImGui::BeginChild("##channelsArea", ImVec2(channelsPanelWidth, gridSize.y + keysHeight + 8.0f), true);
            drawChannelsPanel();
            ImGui::EndChild();
        }

        drawStatusBar();

        if (m_owner->m_playing) {
            m_owner->tickPlayback(io.DeltaTime * m_owner->m_playbackSpeed);
        }
    }

    // Fires on THIS panel's own background thread right as its window goes
    // away (X button or stop()) — see ImGuiPanel::onClose(). Closing the
    // WINDOW never loses your notes by itself (the data lives in
    // MidiEditorGame, not this Panel; SHOW rebuilds a fresh Panel against
    // the same unchanged m_notes/m_branches) — this is purely an extra
    // safety net for the case that actually does lose data (the whole app
    // being closed without going through the GAME dropdown first).
    void onClose() override {
        m_owner->autosaveIfDirty();
    }

private:
    MidiEditorGame* m_owner;

    // view
    double m_scrollBeat = 0.0;
    float m_beatHeight = 28.0f;
    // Narrower than before (was 20px) because the pitch range widened to
    // the full 88-key piano (was a 48-note window) — this keeps all 88 keys
    // fitting within the default window width without needing horizontal
    // scroll, which doesn't exist for this axis.
    float m_pitchWidth = 12.0f;
    // Full 88-key piano range (A0-C8) instead of the previous 4-octave
    // (C2-C6) window that silently clipped anything outside it — "all
    // notes" per the user's ask. m_pitchWidth is small enough by default
    // that the full range fits without needing horizontal scroll on a
    // normal window width; Zoom -/+ (which scales m_beatHeight, the time
    // axis) is unaffected, this is purely the pitch axis.
    int m_pitchLow = 21;   // A0
    int m_pitchHigh = 108; // C8
    bool m_showChannelsPanel = true;

    // Per-channel visibility toggle — purely a VIEW filter (still plays,
    // still exports, still selectable via "Change Channel"; just doesn't
    // draw/hit-test while hidden) for temporarily decluttering overlapping
    // notes on other channels while you work on one. 128 slots so it's
    // never a bottleneck regardless of engineChannelCount().
    std::array<bool, 128> m_channelHidden{};
    bool isChannelHidden(int c) const { return c >= 0 && c < 128 && m_channelHidden[c]; }

    // Pending "which version of each branch to export" resolution — filled
    // in when Save MIDI is clicked and there's at least one parallelism
    // branch, consumed by drawExportResolutionModal()'s Export button.
    std::string m_pendingExportPath;
    std::vector<int> m_pendingExportChoices; // one per m_owner->m_branches[i], parallel index

    void drawExportResolutionModal() {
        if (!ImGui::BeginPopupModal("ResolveExportVersions", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
        auto& o = *m_owner;
        ImGui::TextWrapped("This piece has %d parallelism branch%s. A .mid file can only hold ONE version of "
                            "each — pick which one to export:", (int)o.m_branches.size(), o.m_branches.size() == 1 ? "" : "es");
        ImGui::Separator();
        for (size_t i = 0; i < o.m_branches.size() && i < m_pendingExportChoices.size(); ++i) {
            auto& b = o.m_branches[i];
            ImGui::PushID((int)i);
            ImGui::Text("Branch %d  (beat %.1f - %.1f)", b.id, b.startBeat, b.endBeat);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(160);
            std::string preview = "V" + std::to_string(m_pendingExportChoices[i]);
            if (ImGui::BeginCombo("##choice", preview.c_str())) {
                for (int v = 0; v < (int)b.versions.size(); ++v) {
                    std::string label = "V" + std::to_string(v) + " (" + std::to_string(b.versions[v].size()) + " notes)";
                    if (ImGui::Selectable(label.c_str(), v == m_pendingExportChoices[i])) m_pendingExportChoices[i] = v;
                }
                ImGui::EndCombo();
            }
            ImGui::PopID();
        }
        ImGui::Separator();
        if (ImGui::Button("Export", ImVec2(100, 0))) {
            for (size_t i = 0; i < o.m_branches.size() && i < m_pendingExportChoices.size(); ++i)
                o.m_branches[i].keepVersionForExport = m_pendingExportChoices[i];
            if (o.saveToMidiFile(m_pendingExportPath))
                std::cout << "[MidiEditor] exported MIDI (resolved " << o.m_branches.size() << " branch(es)) -> " << m_pendingExportPath << std::endl;
            else
                std::cerr << "[MidiEditor] MIDI export FAILED -> " << m_pendingExportPath << std::endl;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // Grid snap for newly-added notes, in beats (1.0 = quarter note, 0.25 =
    // sixteenth, etc.) — a professional-editor staple that was previously
    // hardcoded to a quarter-beat grid.
    float m_snapBeats = 0.25f;
    double snapped(double beat) const { return m_snapBeats > 0.0f ? std::floor(beat / m_snapBeats) * m_snapBeats : beat; }

    // Where an interaction (click/drag/hit-test) resolves to: either the
    // main timeline (m_notes) or one lane of a ParallelBranch. Every
    // coordinate helper below takes one of these explicitly instead of
    // assuming m_notes/m_pitchWidth, so the exact same click/drag/box-select/
    // context-menu code works identically inside a branch's compressed lane.
    struct EditTarget {
        std::vector<MidiEditorNote>* list = nullptr;
        float pitchWidth = 20.0f;
        float laneX0 = 0.0f;      // screen-space-local X where this lane starts
        int branchId = -1;         // -1 == the main timeline
        int versionIndex = -1;
    };

    // drag state
    enum class DragMode { None, Move, ResizeTop, ResizeBottom, BoxSelect };
    DragMode m_dragMode = DragMode::None;
    EditTarget m_dragTarget;
    ImVec2 m_dragMouseStartScreen{};
    // group-drag: every selected note's id + original (pitch, startBeat),
    // snapshotted at drag-start, so ALL selected notes move together by the
    // same delta — dragging one note that's part of a multi-selection moves
    // the whole group, not just the one under the cursor.
    struct GroupOrigin { int id; int pitch; double startBeat; };
    std::vector<GroupOrigin> m_groupOrigin;
    double m_dragOrigLength = 0.0; // only used for single-note resize
    int m_dragResizeNoteId = -1;
    ImVec2 m_boxStartScreen{}, m_boxEndScreen{};

    // clipboard
    std::vector<MidiEditorNote> m_clipboard;

    // context menu target
    int m_contextNoteId = -1;
    EditTarget m_contextTarget;

    // How close to a note's top/bottom edge (in screen pixels) counts as a
    // resize grab rather than a move. A flat 6px was too thin to reliably
    // hit with a mouse — widened, but capped relative to the note's own
    // on-screen height so a short (e.g. 16th-note) note doesn't become
    // 100% edge-zone with no "move" area left in its middle.
    static float resizeEdgeZone(float noteY0, float noteY1) {
        float h = noteY1 - noteY0;
        return std::clamp(h * 0.3f, 3.0f, 9.0f);
    }

    // How many channels the CURRENTLY LOADED ENGINE actually supports —
    // queried live via IChannel, never hardcoded. This is a property of
    // whichever engine is running (SoundFontEngine reports 16; a future
    // engine could report fewer or more), not something the editor should
    // assume. Falls back to 16 only when no channel-capable engine is
    // attached at all, so the UI still has something reasonable to show.
    // `dynamic_cast` + a virtual call is not free, and this used to run
    // fresh on every widget that needed it — several dozen times per frame
    // (every channel swatch, every note drawn, every channels-panel row).
    // Resolved ONCE per frame instead, in onFrame(), via
    // refreshEngineChannelCache() below; everything else just reads the
    // cached pointer/count. This was a real, measurable chunk of "the MIDI
    // editor lags" — not the dominant cost, but a cheap, safe win.
    IChannel* m_cachedChannelIface = nullptr;
    int m_cachedChannelCount = 16;
    void refreshEngineChannelCache() {
        m_cachedChannelIface = m_owner->m_engine ? dynamic_cast<IChannel*>(m_owner->m_engine) : nullptr;
        m_cachedChannelCount = m_cachedChannelIface ? m_cachedChannelIface->getChannelCount() : 16;
    }
    int engineChannelCount() const { return m_cachedChannelCount; }
    // Human-readable channel identity, straight from the engine (e.g.
    // SoundFontEngine reports "MIDI Ch 1".."MIDI Ch 16") rather than a
    // number the editor made up itself.
    std::string engineChannelName(int c) const {
        return m_cachedChannelIface ? m_cachedChannelIface->getChannelName(c) : ("Channel " + std::to_string(c));
    }

    float beatToY(double beat) const { return (float)((beat - m_scrollBeat) * m_beatHeight); }
    double yToBeat(float y) const { return m_scrollBeat + y / m_beatHeight; }
    float pitchToX(const EditTarget& t, int pitch) const { return t.laneX0 + (float)((pitch - m_pitchLow) * t.pitchWidth); }
    int xToPitch(const EditTarget& t, float x) const { return m_pitchLow + (int)std::floor((x - t.laneX0) / t.pitchWidth); }

    // Resolves which timeline (main, or a specific branch lane) a point in
    // grid-local pixel space belongs to.
    EditTarget resolveTarget(ImVec2 local, float fullWidth) {
        double beat = yToBeat(local.y);
        ParallelBranch* branch = m_owner->branchAtBeat(beat);
        if (!branch) return EditTarget{ &m_owner->m_notes, m_pitchWidth, 0.0f, -1, -1 };

        int n = (int)branch->versions.size();
        float laneWidth = fullWidth / (float)n;
        int lane = std::clamp((int)(local.x / laneWidth), 0, n - 1);
        float lanePitchWidth = laneWidth / (float)(m_pitchHigh - m_pitchLow + 1);
        EditTarget t;
        t.list = &branch->versions[lane];
        t.pitchWidth = lanePitchWidth;
        t.laneX0 = lane * laneWidth;
        t.branchId = branch->id;
        t.versionIndex = lane;
        return t;
    }

    MidiEditorNote* findIn(std::vector<MidiEditorNote>* list, int id) {
        if (!list) return nullptr;
        for (auto& n : *list) if (n.id == id) return &n;
        return nullptr;
    }

    void drawToolbar() {
        auto& o = *m_owner;
        if (ImGui::Button(o.m_playing ? "Pause" : "Play")) {
            o.m_playing = !o.m_playing;
            if (!o.m_playing) o.stopAllSounding();
            // The single most common reason playback is silent is that no
            // note sink ever got attached (defaultMusicEngine() auto-boot
            // failed and reverted, or the game was shown a way that skipped
            // setNoteSink()) — tickPlayback() then no-ops every noteOn with
            // no visible symptom at all. Make that diagnosable instead of a
            // silent "makes no noise" mystery.
            std::cout << "[MidiEditor] Play pressed. playing=" << o.m_playing
                       << " noteSink=" << (o.m_noteSink ? "attached" : "NULL")
                       << " notes=" << o.m_notes.size() << " playheadBeat=" << o.m_playheadBeat << std::endl;
            if (o.m_playing && !o.m_noteSink) {
                std::cerr << "[MidiEditor] Play pressed but no note sink is attached (m_noteSink is empty) "
                             "-- nothing will sound. This means the auto-boot to '"
                          << o.defaultMusicEngine() << "' either hasn't run yet or was rejected; "
                             "check the console above for a '[SoundFontEngine]' or engine-boot error, "
                             "or the orange notification banner in the main Control Panel window."
                          << std::endl;
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Play/pause from the playhead");
        ImGui::SameLine();
        if (ImGui::Button("Stop")) { o.m_playing = false; o.m_playheadBeat = 0.0; o.stopAllSounding(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Stop and return the playhead to the start");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90);
        ImGui::SliderFloat("Speed", &o.m_playbackSpeed, 0.25f, 3.0f, "%.2fx");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70);
        int chanCount = engineChannelCount();
        ImGui::DragScalar("Chan.", ImGuiDataType_S32, &o.m_currentChannel, 0.1f, nullptr, nullptr);
        o.m_currentChannel = std::clamp(o.m_currentChannel, 0, chanCount - 1);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Channel newly-added notes are placed on");
        ImGui::SameLine();
        ImGui::ColorButton("##chanColor", ImGui::ColorConvertU32ToFloat4(channelColor(o.m_currentChannel)), 0, ImVec2(20, 20));
        ImGui::SameLine();

        // Quick channel swatches: click a color to switch the active channel
        // without dragging the numeric field. Count comes from the engine
        // (engineChannelCount()), not a hardcoded 16 — a different engine
        // with fewer/more channels changes this automatically.
        for (int c = 0; c < chanCount; ++c) {
            ImGui::PushID(c);
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::ColorConvertU32ToFloat4(channelColor(c, c == o.m_currentChannel ? 1.0f : 0.5f)));
            if (ImGui::Button("##swatch", ImVec2(14, 20))) o.m_currentChannel = c;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", engineChannelName(c).c_str());
            ImGui::PopStyleColor();
            ImGui::PopID();
            if (c < chanCount - 1) ImGui::SameLine(0.0f, 2.0f);
        }
        ImGui::SameLine(0.0f, 12.0f);

        ImGui::SetNextItemWidth(90);
        static const char* snapLabels[] = { "1/1", "1/2", "1/4", "1/8", "1/16" };
        static const float snapValues[] = { 1.0f, 0.5f, 0.25f, 0.125f, 0.0625f };
        int snapIdx = 2;
        for (int i = 0; i < 5; ++i) if (std::abs(m_snapBeats - snapValues[i]) < 0.001f) snapIdx = i;
        if (ImGui::BeginCombo("Snap", snapLabels[snapIdx])) {
            for (int i = 0; i < 5; ++i) {
                bool sel = (i == snapIdx);
                if (ImGui::Selectable(snapLabels[i], sel)) m_snapBeats = snapValues[i];
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("Zoom -")) m_beatHeight = std::max(8.0f, m_beatHeight - 6.0f);
        ImGui::SameLine();
        if (ImGui::Button("Zoom +")) m_beatHeight = std::min(80.0f, m_beatHeight + 6.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Vertical (time) zoom");
        ImGui::SameLine();
        ImGui::Checkbox("Channels panel", &m_showChannelsPanel);
        ImGui::SameLine();
        int hiddenCount = 0;
        for (int c = 0; c < chanCount; ++c) if (isChannelHidden(c)) ++hiddenCount;
        std::string hideLabel = hiddenCount ? ("Fade channels (" + std::to_string(hiddenCount) + ")") : "Fade channels";
        if (ImGui::Button(hideLabel.c_str())) ImGui::OpenPopup("HideChannelsPopup");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Fade a channel's notes toward invisible to focus on the others -- "
                                                       "still visible at a glance, just heavily dimmed and not selectable. "
                                                       "Purely visual -- faded channels still play and export.");
        if (ImGui::BeginPopup("HideChannelsPopup")) {
            ImGui::TextUnformatted("Show / fade channels");
            ImGui::Separator();
            for (int c = 0; c < chanCount; ++c) {
                ImGui::PushID(c);
                ImGui::ColorButton("##hc", ImGui::ColorConvertU32ToFloat4(channelColor(c)), 0, ImVec2(12, 12));
                ImGui::SameLine();
                bool visible = !m_channelHidden[c];
                if (ImGui::Checkbox(engineChannelName(c).c_str(), &visible)) m_channelHidden[c] = !visible;
                ImGui::PopID();
            }
            ImGui::Separator();
            if (ImGui::Button("Show all")) for (int c = 0; c < chanCount; ++c) m_channelHidden[c] = false;
            ImGui::SameLine();
            if (ImGui::Button("Hide all")) for (int c = 0; c < chanCount; ++c) m_channelHidden[c] = true;
            ImGui::EndPopup();
        }

        if (ImGui::Button("Save MIDI...")) {
            std::string path = nativeFileDialog(true, L"MIDI file", L"*.mid");
            if (!path.empty()) {
                if (o.m_branches.empty()) {
                    // Nothing to resolve — export straight away, same as before.
                    if (o.saveToMidiFile(path)) std::cout << "[MidiEditor] exported MIDI -> " << path << std::endl;
                    else std::cerr << "[MidiEditor] MIDI export FAILED -> " << path << std::endl;
                } else {
                    // A linear .mid can only hold ONE version per parallelism
                    // branch. Rather than silently exporting whatever
                    // keepVersionForExport happened to be set to, ask —
                    // this is the "when exporting we must resolve them" ask:
                    // one confirmation screen listing every branch, not N
                    // separate right-click menu visits beforehand.
                    m_pendingExportPath = path;
                    m_pendingExportChoices.assign(o.m_branches.size(), 0);
                    for (size_t i = 0; i < o.m_branches.size(); ++i) m_pendingExportChoices[i] = o.m_branches[i].keepVersionForExport;
                    ImGui::OpenPopup("ResolveExportVersions");
                }
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Export a linear .mid. If there are parallelism branches, asks which version of each to use first.");
        drawExportResolutionModal();
        ImGui::SameLine();
        if (ImGui::Button("Load MIDI...")) {
            std::string path = nativeFileDialog(false, L"MIDI file", L"*.mid");
            if (!path.empty() && !o.loadFromMidiFile(path)) std::cerr << "[MidiEditor] load FAILED -> " << path << std::endl;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("REPLACES everything currently in the editor. The source .mid itself is never modified either way.");
        ImGui::SameLine();
        if (ImGui::Button("Import MIDI (merge)...")) {
            std::string path = nativeFileDialog(false, L"MIDI file", L"*.mid");
            if (!path.empty()) {
                // Use the filename (no extension) as the source label so
                // notes from this import are identifiable later (tooltip,
                // parallelism lane labels) without asking for manual input.
                std::string label = path;
                size_t slash = label.find_last_of("/\\");
                if (slash != std::string::npos) label = label.substr(slash + 1);
                size_t dot = label.find_last_of('.');
                if (dot != std::string::npos) label = label.substr(0, dot);
                if (!o.importMidiFile(path, label))
                    std::cerr << "[MidiEditor] import FAILED -> " << path << std::endl;
                else
                    std::cout << "[MidiEditor] imported '" << label << "' -> " << path
                               << " (colliding notes became parallelism branches; the file itself was not modified)" << std::endl;
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("ADDS this MIDI's notes alongside what's already here. Notes that overlap in time with "
                                                       "existing notes become a Parallelism branch (existing = one version, imported = another) "
                                                       "so you can compare and pick. Non-overlapping notes are just added. Source file untouched.");
        ImGui::SameLine();
        if (ImGui::Button("Save Project...")) {
            std::string path = nativeFileDialog(true, L"LEPP MIDI Editor project", L"*.lmproj;*.json");
            if (!path.empty()) {
                if (o.saveProject(path)) { o.m_dirty = false; std::cout << "[MidiEditor] project saved -> " << path << std::endl; }
                else std::cerr << "[MidiEditor] project save FAILED -> " << path << std::endl;
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Save the full project including every parallelism version (.lmproj JSON)");
        ImGui::SameLine();
        if (ImGui::Button("Load Project...")) {
            std::string path = nativeFileDialog(false, L"LEPP MIDI Editor project", L"*.lmproj;*.json");
            if (!path.empty() && !o.loadProject(path)) std::cerr << "[MidiEditor] project load FAILED -> " << path << std::endl;
        }
        ImGui::TextDisabled("Left-click empty grid: add note. Drag note: move (pitch + time). Drag edge: resize. "
                             "Drag empty space: box-select (drag any selected note to move the whole group). "
                             "Right-click a selection in dead space: Parallelism.");
    }

    void drawChannelsPanel() {
        ImGui::TextUnformatted("Channels");
        ImGui::Separator();
        IChannel* channel = m_cachedChannelIface;
        if (!channel) {
            ImGui::TextDisabled("(no channel-capable engine attached — "
                                 "select a game to auto-boot SoundFontEngine)");
            return;
        }
        int chanCount = engineChannelCount();
        for (int c = 0; c < chanCount; ++c) {
            ImGui::PushID(c);
            bool isCurrent = (c == m_owner->m_currentChannel);
            ImGui::ColorButton("##col", ImGui::ColorConvertU32ToFloat4(channelColor(c)), 0, ImVec2(16, 16));
            ImGui::SameLine();
            if (ImGui::Selectable(isCurrent ? "*" : " ", false, 0, ImVec2(10, 0))) m_owner->m_currentChannel = c;
            ImGui::SameLine();
            // The channel's own identity, straight from the engine (e.g.
            // "MIDI Ch 1") -- not a number the editor invented.
            ImGui::TextUnformatted(engineChannelName(c).c_str());

            int preset = channel->getChannelPreset(c);
            const char* presetName = (preset >= 0 && preset < 128) ? kGMInstrumentNames[preset] : "Unknown";
            ImGui::SetNextItemWidth(-1.0f);
            char comboId[16];
            std::snprintf(comboId, sizeof(comboId), "##p%d", c);
            if (ImGui::BeginCombo(comboId, presetName)) {
                for (int p = 0; p < 128; ++p) {
                    bool sel = (p == preset);
                    if (ImGui::Selectable(kGMInstrumentNames[p], sel)) channel->setChannelPreset(c, p);
                    if (sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }

            bool muted = channel->getChannelMute(c);
            char muteId[16];
            std::snprintf(muteId, sizeof(muteId), "Mute##%d", c);
            if (ImGui::Checkbox(muteId, &muted)) channel->setChannelMute(c, muted);

            ImGui::Separator();
            ImGui::PopID();
        }
    }

    void drawStatusBar() {
        auto& o = *m_owner;
        int selectedCount = (int)std::count_if(o.m_notes.begin(), o.m_notes.end(), [](auto& n) { return n.selected; });
        for (auto& branch : o.m_branches)
            for (auto& v : branch.versions)
                selectedCount += (int)std::count_if(v.begin(), v.end(), [](auto& n) { return n.selected; });

        double seconds = o.m_playheadBeat / o.m_beatsPerSecond;
        int bar = (int)(o.m_playheadBeat / 4.0) + 1;
        double beatInBar = std::fmod(o.m_playheadBeat, 4.0) + 1.0;

        ImGui::Separator();
        ImGui::Text("Bar %d, beat %.2f  (%.1fs)   |   Notes: %d   |   Branches: %d   |   Selected: %d   |   Snap: 1/%d",
                    bar, beatInBar, seconds, (int)o.m_notes.size(), (int)o.m_branches.size(), selectedCount,
                    m_snapBeats > 0.0f ? (int)std::round(1.0f / m_snapBeats) : 0);
        ImGui::SameLine();
        ImGui::TextDisabled("   |   ");
        ImGui::SameLine();
        if (o.m_noteSink) {
            ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "Note sink: attached");
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Note sink: NOT ATTACHED (playback will be silent)");
        }
        ImGui::SameLine();
        ImGui::TextDisabled("   |   ");
        ImGui::SameLine();
        if (o.m_dirty) {
            ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "Unsaved changes");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Closing the window is safe (your notes stay in memory, "
                                                           "SHOW brings them right back) -- but switching GAME away "
                                                           "or quitting the app autosaves to midieditor_autosave.lmproj as a safety net.");
        } else {
            ImGui::TextDisabled("Saved");
        }
    }

    void drawKeys(ImVec2 size) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##keys", size);

        for (int p = m_pitchLow; p < m_pitchHigh; ++p) {
            float x0 = origin.x + (p - m_pitchLow) * m_pitchWidth, x1 = x0 + m_pitchWidth;
            ImU32 col = isBlackKey(p) ? IM_COL32(30, 30, 34, 255) : IM_COL32(235, 235, 238, 255);
            dl->AddRectFilled(ImVec2(x0, origin.y), ImVec2(x1 - 1, origin.y + size.y), col);
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            ImVec2 mp = ImGui::GetIO().MousePos;
            int pitch = m_pitchLow + (int)std::floor((mp.x - origin.x) / m_pitchWidth);
            if (m_owner->m_noteSink) {
                m_owner->m_noteSink(pitchName(pitch), true, 0.9f, m_owner->m_currentChannel);
                m_owner->m_noteSink(pitchName(pitch), false, 0.0f, m_owner->m_currentChannel);
            }
        }
    }

    void drawGrid(ImVec2 size) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##grid", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        bool hovered = ImGui::IsItemHovered();
        ImVec2 mouse = ImGui::GetIO().MousePos;
        ImVec2 local(mouse.x - origin.x, mouse.y - origin.y);

        dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
        dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(18, 18, 22, 255));

        // beat gridlines
        double firstBeat = std::floor(m_scrollBeat);
        for (double b = firstBeat; beatToY(b) < size.y; b += 1.0) {
            float y = origin.y + beatToY(b);
            bool bar = (std::fmod(b, 4.0) < 0.001);
            dl->AddLine(ImVec2(origin.x, y), ImVec2(origin.x + size.x, y),
                        bar ? IM_COL32(90, 90, 100, 255) : IM_COL32(45, 45, 52, 255), bar ? 1.5f : 1.0f);
        }
        // pitch columns, white/black shading, C markers (main timeline only —
        // branch lanes draw their own compressed columns below)
        for (int p = m_pitchLow; p <= m_pitchHigh; ++p) {
            float x = origin.x + (p - m_pitchLow) * m_pitchWidth;
            if (isBlackKey(p)) dl->AddRectFilled(ImVec2(x, origin.y), ImVec2(x + m_pitchWidth, origin.y + size.y), IM_COL32(22, 22, 26, 255));
            if ((p % 12) == 0) dl->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + size.y), IM_COL32(70, 70, 80, 255), 1.5f);
        }

        // Chord/scale recognition backgrounds — drawn UNDER the notes (this
        // is right after the gridlines, before anything else) so notes
        // still read clearly on top of the tint.
        drawChordBackgrounds(dl, origin, size, local, hovered);

        // timeline end handle — drag down to extend the piece
        float endY = origin.y + beatToY(m_owner->m_timelineLengthBeats);
        dl->AddLine(ImVec2(origin.x, endY), ImVec2(origin.x + size.x, endY), IM_COL32(255, 180, 60, 255), 2.0f);
        dl->AddText(ImVec2(origin.x + 4, endY + 2), IM_COL32(255, 180, 60, 255), "end (drag to extend)");

        // playhead
        if (m_owner->m_playing || m_owner->m_playheadBeat > 0.0) {
            float py = origin.y + beatToY(m_owner->m_playheadBeat);
            dl->AddLine(ImVec2(origin.x, py), ImVec2(origin.x + size.x, py), IM_COL32(255, 60, 60, 255), 2.0f);
        }

        // notes on the main timeline
        EditTarget mainTarget{ &m_owner->m_notes, m_pitchWidth, 0.0f, -1, -1 };
        // drawNote() itself fades hidden-channel notes now (not skipped
        // here) -- see its comment for why "hidden" means faded, not gone.
        for (auto& note : m_owner->m_notes) drawNote(dl, origin, mainTarget, note);

        // parallelism branches — side-by-side lanes over their time span
        for (auto& branch : m_owner->m_branches) {
            float bandY0 = origin.y + beatToY(branch.startBeat);
            float bandY1 = origin.y + beatToY(branch.endBeat);
            if (bandY1 < origin.y || bandY0 > origin.y + size.y) continue;
            int n = (int)branch.versions.size();
            float laneWidth = size.x / (float)n;
            dl->AddRectFilled(ImVec2(origin.x, std::max(bandY0, origin.y)), ImVec2(origin.x + size.x, std::min(bandY1, origin.y + size.y)),
                               IM_COL32(255, 255, 255, 12));
            for (int v = 0; v < n; ++v) {
                float laneX0 = origin.x + v * laneWidth;
                if (v > 0) dl->AddLine(ImVec2(laneX0, std::max(bandY0, origin.y)), ImVec2(laneX0, std::min(bandY1, origin.y + size.y)), IM_COL32(255, 180, 60, 180), 2.0f);
                bool isKept = (v == branch.keepVersionForExport);
                bool isAuditioning = (branch.auditionVersion == v) || (branch.auditionVersion < 0 && isKept);
                // Label with whichever imported MIDI this lane's notes came
                // from (if any share one), so two colliding imports read as
                // "V0 - verseA" / "V1 - verseB" rather than bare indices.
                std::string sourceTag;
                if (!branch.versions[v].empty() && !branch.versions[v].front().sourceLabel.empty()) {
                    bool allSame = std::all_of(branch.versions[v].begin(), branch.versions[v].end(),
                        [&](const MidiEditorNote& n) { return n.sourceLabel == branch.versions[v].front().sourceLabel; });
                    if (allSame) sourceTag = " - " + branch.versions[v].front().sourceLabel;
                }
                char label[96];
                std::snprintf(label, sizeof(label), "V%d%s%s%s", v, sourceTag.c_str(),
                               isKept ? " (export)" : "", isAuditioning ? " [listening]" : "");
                dl->AddText(ImVec2(laneX0 + 4, std::max(bandY0, origin.y) + 2), isKept ? IM_COL32(120, 255, 140, 255) : IM_COL32(200, 200, 210, 255), label);

                EditTarget t;
                t.list = &branch.versions[v];
                t.pitchWidth = laneWidth / (float)(m_pitchHigh - m_pitchLow + 1);
                t.laneX0 = v * laneWidth;
                t.branchId = branch.id;
                t.versionIndex = v;
                for (auto& note : branch.versions[v]) drawNote(dl, origin, t, note);
            }
        }

        handleInteraction(hovered, local, origin, size);
        dl->PopClipRect();

        if (hovered) {
            float wheel = ImGui::GetIO().MouseWheel;
            if (wheel != 0.0f) m_scrollBeat = std::max(0.0, m_scrollBeat - wheel * 2.0);
        }
    }

    // Recognizes chords formed by whichever notes are simultaneously
    // sounding at `beat`, on the MAIN timeline only (parallelism-branch
    // lanes are compressed/exploratory by nature — chord recognition there
    // would be more confusing than useful). Reuses the same interval table
    // "To Chord" already builds chords FROM (chordShapes()), so a chord
    // recognized here and one you can build via the right-click menu are
    // always the same vocabulary. Root-agnostic: tries every present pitch
    // class as a candidate root and checks whether the OTHER pitch classes'
    // intervals from it exactly match a known shape.
    struct ChordMatch { std::string label; std::vector<int> pitchClasses; };
    std::optional<ChordMatch> detectChordAt(double beat) const {
        static const char* pcNames[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
        std::vector<int> pcs; // distinct pitch classes sounding at this beat
        for (auto& n : m_owner->m_notes) {
            if (isChannelHidden(n.channel)) continue;
            if (beat < n.startBeat || beat >= n.startBeat + n.lengthBeats) continue;
            int pc = ((n.pitch % 12) + 12) % 12;
            if (std::find(pcs.begin(), pcs.end(), pc) == pcs.end()) pcs.push_back(pc);
        }
        if (pcs.size() < 2) return std::nullopt;
        for (int root : pcs) {
            std::vector<int> rel;
            for (int pc : pcs) rel.push_back(((pc - root) + 12) % 12);
            std::sort(rel.begin(), rel.end());
            for (auto& shape : chordShapes()) {
                std::vector<int> shapeSorted = shape.offsets;
                std::sort(shapeSorted.begin(), shapeSorted.end());
                if (rel == shapeSorted) {
                    return ChordMatch{ std::string(pcNames[root]) + " " + shape.label, pcs };
                }
            }
        }
        return std::nullopt;
    }

    // Scans the currently-visible beat range at snap-grid resolution
    // looking for chords, tints each matching span's background (color
    // derived from the chord's root so the same chord always looks the
    // same), and shows a short educational tooltip on hover — "make it
    // useful so I can learn as well." Bounded to what's on screen, sampled
    // at the snap step (not every pixel), so this is cheap regardless of
    // how long the piece is.
    void drawChordBackgrounds(ImDrawList* dl, ImVec2 origin, ImVec2 size, ImVec2 localMouse, bool hovered) {
        double step = m_snapBeats > 0.0 ? m_snapBeats : 0.25;
        double firstBeat = std::max(0.0, yToBeat(0));
        double lastBeat = yToBeat(size.y);
        double b = std::floor(firstBeat / step) * step;
        std::optional<ChordMatch> hoveredMatch;
        for (; b < lastBeat; b += step) {
            auto match = detectChordAt(b + step * 0.5); // sample mid-step so short notes aren't missed at their exact boundary
            if (!match) continue;
            float y0 = origin.y + beatToY(b), y1 = origin.y + beatToY(b + step);
            // Color keyed off the chord's root pitch class so "C major"
            // always tints the same hue everywhere it appears.
            int rootPc = match->pitchClasses.empty() ? 0 : match->pitchClasses[0];
            float hue = (rootPc % 12) / 12.0f;
            float r, g, bl; ImGui::ColorConvertHSVtoRGB(hue, 0.5f, 0.35f, r, g, bl);
            dl->AddRectFilled(ImVec2(origin.x, y0), ImVec2(origin.x + size.x, y1), ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, bl, 0.35f)));
            if (hovered && localMouse.y >= (y0 - origin.y) && localMouse.y < (y1 - origin.y)) hoveredMatch = match;
        }
        if (hoveredMatch) {
            ImGui::BeginTooltip();
            ImGui::Text("%s", hoveredMatch->label.c_str());
            ImGui::TextDisabled("(recognized automatically from the notes sounding here)");
            ImGui::EndTooltip();
        }
    }

    void drawNote(ImDrawList* dl, ImVec2 origin, const EditTarget& t, const MidiEditorNote& note) {
        float x0 = origin.x + pitchToX(t, note.pitch), x1 = origin.x + pitchToX(t, note.pitch + 1) - 2.0f;
        float y0 = origin.y + beatToY(note.startBeat), y1 = origin.y + beatToY(note.startBeat + note.lengthBeats) - 1.0f;
        // A note on a channel the CURRENT engine doesn't actually have
        // (e.g. imported from a MIDI with more channels than this engine
        // supports) will never be played — see MidiEditorGame::tickPlayback,
        // which skips it. Faded here so that's visible at a glance instead
        // of a note that looks normal but silently never sounds.
        bool playable = note.channel < engineChannelCount();
        float alpha = note.selected ? 1.0f : (playable ? 0.85f : 0.3f);
        // "Hide channel" now fades toward disappeared instead of not
        // drawing at all -- still visible at a glance (so you don't lose
        // track of what's there), just heavily dimmed so the un-hidden
        // channels you're actually focusing on read clearly. Still
        // excluded from hit-test/box-select (see isChannelHidden() call
        // sites below) -- faded notes are look-only, not interactive.
        if (isChannelHidden(note.channel)) alpha *= 0.12f;
        ImU32 fill = channelColor(note.channel, alpha);
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fill, 3.0f);
        if (note.selected) dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(255, 255, 255, 255), 3.0f, 0, 2.0f);
    }

    // Finds the note under a local (grid-space, pixels) point, within the
    // target its position resolves to.
    MidiEditorNote* hitTest(const EditTarget& t, ImVec2 local) {
        if (!t.list) return nullptr;
        double beat = yToBeat(local.y);
        int pitch = xToPitch(t, local.x);
        for (auto& n : *t.list) {
            if (isChannelHidden(n.channel)) continue; // hidden = not drawn, so shouldn't be clickable either
            if (n.pitch == pitch && beat >= n.startBeat && beat < n.startBeat + n.lengthBeats) return &n;
        }
        return nullptr;
    }

    void handleInteraction(bool hovered, ImVec2 local, ImVec2 origin, ImVec2 size) {
        ImGuiIO& io = ImGui::GetIO();

        // ── hover tooltip + resize-cursor hint: which note/channel/source is
        // under the cursor, and whether hovering its edge would resize it.
        // The cursor hint matters more than it looks: without any visual
        // affordance, a 6-8px edge zone is nearly invisible/undiscoverable —
        // this is very likely why "I can't expand notes" was reported even
        // though the resize code itself already existed.
        if (hovered && m_dragMode == DragMode::None) {
            EditTarget hoverTarget = resolveTarget(local, size.x);
            if (MidiEditorNote* n = hitTest(hoverTarget, local)) {
                float noteY0 = beatToY(n->startBeat), noteY1 = beatToY(n->startBeat + n->lengthBeats);
                float edgeZone = resizeEdgeZone(noteY0, noteY1);
                if (local.y - noteY0 < edgeZone || noteY1 - local.y < edgeZone) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
                }
                ImGui::BeginTooltip();
                ImGui::Text("%s  (%s)", pitchName(n->pitch), engineChannelName(n->channel).c_str());
                ImGui::Text("beat %.2f, length %.2f", n->startBeat, n->lengthBeats);
                if (!n->sourceLabel.empty()) ImGui::Text("from: %s", n->sourceLabel.c_str());
                else ImGui::TextDisabled("from: (typed in editor)");
                if (n->channel >= engineChannelCount()) {
                    ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.3f, 1.0f), "won't play: current engine only has %d channels", engineChannelCount());
                }
                if (hoverTarget.branchId != -1) ImGui::Text("parallelism V%d", hoverTarget.versionIndex);
                ImGui::TextDisabled("drag middle: move | drag top/bottom edge: resize");
                ImGui::EndTooltip();
            }
        }

        // ── start a drag/click ──
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            EditTarget target = resolveTarget(local, size.x);
            MidiEditorNote* n = hitTest(target, local);
            if (n) {
                float noteY0 = beatToY(n->startBeat), noteY1 = beatToY(n->startBeat + n->lengthBeats);
                float edgeZone = resizeEdgeZone(noteY0, noteY1);
                bool wasAlreadySelected = n->selected;
                // Clicking a note that's already part of a multi-selection
                // keeps the whole selection (so it can be group-dragged);
                // clicking anything else resets to just that one note.
                if (!io.KeyCtrl && !wasAlreadySelected) {
                    for (auto& other : *target.list) other.selected = false;
                }
                n->selected = true;
                m_dragTarget = target;
                m_dragMouseStartScreen = io.MousePos;
                m_dragResizeNoteId = n->id;
                m_dragOrigLength = n->lengthBeats;

                if (local.y - noteY0 < edgeZone) m_dragMode = DragMode::ResizeTop;
                else if (noteY1 - local.y < edgeZone) m_dragMode = DragMode::ResizeBottom;
                else {
                    m_dragMode = DragMode::Move;
                    m_groupOrigin.clear();
                    for (auto& note : *target.list) if (note.selected) m_groupOrigin.push_back({note.id, note.pitch, note.startBeat});
                }
            } else {
                m_dragMode = DragMode::BoxSelect;
                m_dragTarget = target;
                m_boxStartScreen = io.MousePos;
                m_boxEndScreen = io.MousePos;
            }
        }

        // ── continue a drag ──
        if (m_dragMode != DragMode::None && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            ImVec2 mp = io.MousePos;
            if (m_dragMode != DragMode::BoxSelect) m_owner->markDirty();
            if (m_dragMode == DragMode::Move) {
                double dBeat = yToBeat(mp.y - origin.y) - yToBeat(m_dragMouseStartScreen.y - origin.y);
                int dPitch = xToPitch(m_dragTarget, mp.x - origin.x) - xToPitch(m_dragTarget, m_dragMouseStartScreen.x - origin.x);
                // Every selected note moves by the SAME delta — this is the
                // group-drag: dragging one note that's part of a
                // multi-selection (box-selected, or ctrl-clicked) moves all
                // of them together, preserving their relative layout.
                for (auto& g : m_groupOrigin) {
                    if (auto* n = findIn(m_dragTarget.list, g.id)) {
                        n->startBeat = std::max(0.0, g.startBeat + dBeat);
                        n->pitch = std::clamp(g.pitch + dPitch, 0, 127);
                    }
                }
            } else if (m_dragMode == DragMode::ResizeBottom) {
                if (auto* n = findIn(m_dragTarget.list, m_dragResizeNoteId)) {
                    double newLen = yToBeat(mp.y - origin.y) - n->startBeat;
                    n->lengthBeats = std::max(0.125, newLen);
                }
            } else if (m_dragMode == DragMode::ResizeTop) {
                if (auto* n = findIn(m_dragTarget.list, m_dragResizeNoteId)) {
                    // end = startBeat + lengthBeats is invariant across
                    // frames here (each frame only ever moves startBeat and
                    // recomputes lengthBeats to keep the same end), so
                    // reading it fresh each frame is correct and self-stable.
                    double end = n->startBeat + n->lengthBeats;
                    double newStart = std::min(yToBeat(mp.y - origin.y), end - 0.125);
                    n->startBeat = std::max(0.0, newStart);
                    n->lengthBeats = end - n->startBeat;
                }
            } else if (m_dragMode == DragMode::BoxSelect) {
                m_boxEndScreen = mp;
            }
        }

        // ── release ──
        if (m_dragMode != DragMode::None && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            if (m_dragMode == DragMode::BoxSelect) {
                float dx = std::abs(m_boxEndScreen.x - m_boxStartScreen.x);
                float dy = std::abs(m_boxEndScreen.y - m_boxStartScreen.y);
                if (dx < 4.0f && dy < 4.0f) {
                    // a click, not a drag: add a note on the current channel
                    double beat = yToBeat(local.y);
                    int pitch = xToPitch(m_dragTarget, local.x);
                    m_owner->addNote(*m_dragTarget.list, pitch, m_owner->m_currentChannel, snapped(beat), 1.0);
                } else {
                    ImVec2 lo(std::min(m_boxStartScreen.x, m_boxEndScreen.x), std::min(m_boxStartScreen.y, m_boxEndScreen.y));
                    ImVec2 hi(std::max(m_boxStartScreen.x, m_boxEndScreen.x), std::max(m_boxStartScreen.y, m_boxEndScreen.y));
                    if (!io.KeyCtrl && m_dragTarget.list) for (auto& n : *m_dragTarget.list) n.selected = false;
                    if (m_dragTarget.list) for (auto& n : *m_dragTarget.list) {
                        if (isChannelHidden(n.channel)) continue; // can't box-select what isn't shown
                        float x0 = origin.x + pitchToX(m_dragTarget, n.pitch), x1 = origin.x + pitchToX(m_dragTarget, n.pitch + 1);
                        float y0 = origin.y + beatToY(n.startBeat), y1 = origin.y + beatToY(n.startBeat + n.lengthBeats);
                        if (x1 >= lo.x && x0 <= hi.x && y1 >= lo.y && y0 <= hi.y) n.selected = true;
                    }
                }
            }
            m_dragMode = DragMode::None;
            m_groupOrigin.clear();
        }

        // ── box-select rectangle preview ──
        if (m_dragMode == DragMode::BoxSelect) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRect(m_boxStartScreen, m_boxEndScreen, IM_COL32(120, 170, 255, 255));
            dl->AddRectFilled(m_boxStartScreen, m_boxEndScreen, IM_COL32(120, 170, 255, 40));
        }

        // ── right-click: context menu ──
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            EditTarget target = resolveTarget(local, size.x);
            MidiEditorNote* n = hitTest(target, local);
            m_contextTarget = target;
            if (n) {
                if (!n->selected) { for (auto& other : *target.list) other.selected = false; n->selected = true; }
                m_contextNoteId = n->id;
                ImGui::OpenPopup("NoteContext");
            } else if (target.list) {
                bool anySelected = std::any_of(target.list->begin(), target.list->end(), [](auto& n2) { return n2.selected; });
                if (anySelected) ImGui::OpenPopup("GroupContext");
            }
        }

        drawContextMenus();
    }

    void drawContextMenus() {
        if (ImGui::BeginPopup("NoteContext")) {
            drawSelectionMenuItems(/*singleNoteId=*/m_contextNoteId);
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopup("GroupContext")) {
            drawSelectionMenuItems(/*singleNoteId=*/-1);
            ImGui::EndPopup();
        }
    }

    // singleNoteId >= 0: menu acts on that one note (and marks it selected).
    // singleNoteId == -1: menu acts on every currently-selected note in
    // m_contextTarget.list (the box-select group case).
    void drawSelectionMenuItems(int singleNoteId) {
        auto& o = *m_owner;
        std::vector<MidiEditorNote>* list = m_contextTarget.list;
        if (!list) return;

        if (ImGui::MenuItem("Select")) {
            if (singleNoteId >= 0) { if (auto* n = findIn(list, singleNoteId)) n->selected = true; }
        }
        if (ImGui::MenuItem("Copy")) {
            m_clipboard.clear();
            for (auto& n : *list) if (singleNoteId >= 0 ? n.id == singleNoteId : n.selected) m_clipboard.push_back(n);
        }
        if (ImGui::MenuItem("Delete")) {
            if (singleNoteId >= 0) o.deleteNote(*list, singleNoteId);
            else o.deleteSelected(*list);
        }
        if (ImGui::BeginMenu("Change Channel")) {
            int chanCount = engineChannelCount();
            for (int c = 0; c < chanCount; ++c) {
                ImGui::PushID(c);
                ImGui::ColorButton("##sw", ImGui::ColorConvertU32ToFloat4(channelColor(c)), 0, ImVec2(12, 12));
                ImGui::SameLine();
                if (ImGui::MenuItem(engineChannelName(c).c_str())) {
                    if (singleNoteId >= 0) { if (auto* n = findIn(list, singleNoteId)) n->channel = c; }
                    else o.changeSelectedChannel(*list, c);
                }
                ImGui::PopID();
            }
            ImGui::EndMenu();
        }
        if (singleNoteId >= 0 && ImGui::BeginMenu("To Chord")) {
            for (auto& shape : chordShapes()) {
                if (ImGui::MenuItem(shape.label)) o.expandToChord(*list, singleNoteId, shape.offsets);
            }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (m_contextTarget.branchId == -1) {
            // Only the main timeline can start a NEW parallel branch — a
            // branch inside a branch (nested parallelism) is out of scope
            // for this first pass.
            if (ImGui::MenuItem("Parallelism (make alternate version)")) {
                o.createParallelBranch(*list);
            }
        } else {
            if (ImGui::MenuItem("Add another version to this branch")) {
                o.addVersionToBranch(m_contextTarget.branchId);
            }
            if (auto* branch = o.findBranch(m_contextTarget.branchId)) {
                if (ImGui::MenuItem(("Keep V" + std::to_string(m_contextTarget.versionIndex) + " for MIDI export").c_str())) {
                    branch->keepVersionForExport = m_contextTarget.versionIndex;
                }
                // Audition lets you A/B versions by ear without committing
                // to one as the export choice — play, listen, switch, repeat.
                if (ImGui::MenuItem(("Audition V" + std::to_string(m_contextTarget.versionIndex) + " (listen only, doesn't change export)").c_str())) {
                    branch->auditionVersion = m_contextTarget.versionIndex;
                }
                if (branch->auditionVersion != -1 && ImGui::MenuItem("Stop auditioning (follow export choice)")) {
                    branch->auditionVersion = -1;
                }
            }
        }
    }
};

// ───────────────────────── MidiEditorGame ───────────────────────────────────

MidiEditorGame::MidiEditorGame() { m_soundingChannel.fill(-1); }

// ── TEMPORARILY DISABLED (not ready to show yet) ────────────────────────────
// Both screens refuse to open and say so. Nothing else is removed: set this to
// false to bring the editor back exactly as it was.
static constexpr bool kMidiEditorUnderConstruction = true;
static void showUnderConstruction() {
    static std::atomic<bool> showing{ false };
    if (showing.exchange(true)) return;   // one message at a time
    std::thread([] {
        MessageBoxW(nullptr, L"Unable to load the MIDI Editor.\n\nIt is under construction by Claude.\nIt will be back soon.",
                    L"MIDI Editor - under construction", MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
        showing.store(false);
    }).detach();   // never blocks the host's UI or audio
}
MidiEditorGame::~MidiEditorGame() { shutdown(); }

// ───────────────────────── the raylib editor window ─────────────────────────
// lepp_midieditor.exe owns the song and plays it on its own timing thread; here we
// only pass its notes to the engines and run what must happen on the main thread.

// Older screen <-> new screen hand over the song through this file.
static const char* kBridgeProject = "midieditor_bridge.lmproj";

struct MidiEditorGame::EditorLink {
    HANDLE mapping = nullptr, process = nullptr, event = nullptr;
    medlink::Shared* shm = nullptr;
    std::thread thread;
    std::atomic<bool> stop{false}, running{false};
    int32_t seenSwitch = 0;
    std::mutex cmdMutex;
    std::vector<medlink::Cmd> cmds;
    int lastRouteHash = 0;
};

static std::string dllDir() {
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(&dllDir), &self);
    char path[MAX_PATH] = {};
    GetModuleFileNameA(self, path, MAX_PATH);
    std::string s(path);
    const size_t slash = s.find_last_of("\\/");
    return slash == std::string::npos ? std::string(".") : s.substr(0, slash);
}

bool MidiEditorGame::createRaylibScreen() {
    if (kMidiEditorUnderConstruction) { showUnderConstruction(); return false; }
    if (m_link && m_link->running.load()) return true;
    destroyRaylibScreen();
    static std::atomic<int> counter{0};
    const int n = counter.fetch_add(1);
    char mapName[96], eventName[64];
    sprintf_s(mapName, "Local\\LEPP_MED_%lu_%d", GetCurrentProcessId(), n);
    sprintf_s(eventName, "Local\\LEPP_MED_EV_%lu_%d", GetCurrentProcessId(), n);
    auto link = std::make_unique<EditorLink>();
    link->mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, (DWORD)sizeof(medlink::Shared), mapName);
    if (!link->mapping) return false;
    link->shm = static_cast<medlink::Shared*>(MapViewOfFile(link->mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(medlink::Shared)));
    if (!link->shm) { CloseHandle(link->mapping); return false; }
    std::memset(link->shm, 0, sizeof(medlink::Shared));
    link->shm->magic = medlink::kMagic;
    link->shm->version = medlink::kVersion;
    strncpy_s(link->shm->eventName, eventName, _TRUNCATE);
    link->event = CreateEventA(nullptr, FALSE, FALSE, eventName);

    // Whatever the classic screen holds moves over. Otherwise the window reopens its autosave.
    if (!m_notes.empty() || !m_branches.empty()) {
        if (saveProject(kBridgeProject)) {
            strncpy_s(link->shm->startProject, kBridgeProject, _TRUNCATE);
            m_notes.clear(); m_branches.clear(); m_dirty = false;
        }
    }
    m_link = std::move(link);
    publishRoutes();

    const std::string exe = dllDir() + "\\lepp_midieditor.exe";
    std::string cmd = "\"" + exe + "\" " + mapName;
    STARTUPINFOA si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        std::cerr << "[MidiEditor] could not start " << exe << " (error " << GetLastError() << ")\n";
        UnmapViewOfFile(m_link->shm); CloseHandle(m_link->mapping); if (m_link->event) CloseHandle(m_link->event);
        m_link.reset();
        return false;
    }
    CloseHandle(pi.hThread);
    m_link->process = pi.hProcess;
    m_link->running.store(true);
    m_link->thread = std::thread(&MidiEditorGame::linkLoop, this);
    return true;
}

void MidiEditorGame::destroyRaylibScreen() {
    if (!m_link) return;
    if (m_link->shm) m_link->shm->closeRequest = m_finalClose ? 2 : 1;
    // Unsaved changes: the window asks first, so wait for the answer. A window that stops
    // answering without asking is ended after 4 s; one that is asking gets 5 minutes.
    if (m_link->process) {
        const ULONGLONG t0 = GetTickCount64();
        while (WaitForSingleObject(m_link->process, 30) != WAIT_OBJECT_0) {
            if (m_link->shm && m_link->shm->declined) {   // "keep working": the window stays
                m_link->shm->declined = 0;
                m_link->shm->closeRequest = 0;
                m_refusedClose = true;
                return;
            }
            const ULONGLONG waited = GetTickCount64() - t0;
            if (waited > ((m_link->shm && m_link->shm->asking) ? 300000ull : 4000ull)) { TerminateProcess(m_link->process, 0); break; }
        }
    }
    m_link->stop.store(true);
    if (m_link->event) SetEvent(m_link->event);
    if (m_link->thread.joinable()) {
        if (m_link->thread.get_id() == std::this_thread::get_id()) m_link->thread.detach();
        else m_link->thread.join();
    }
    if (m_link->process) CloseHandle(m_link->process);
    if (m_link->shm) UnmapViewOfFile(m_link->shm);
    if (m_link->mapping) CloseHandle(m_link->mapping);
    if (m_link->event) CloseHandle(m_link->event);
    m_link.reset();
}

// Notes go straight through: this thread wakes as soon as the window has any.
void MidiEditorGame::linkLoop() {
    EditorLink& l = *m_link;
    medlink::Shared& s = *l.shm;
    bool closedByUser = false;
    // Everything still held, so nothing can ring on: a stop, a crash or a closed window lets go of it all.
    std::set<std::tuple<int, int, int>> held;
    const auto letGo = [&] {
        for (const auto& h : held) {
            const std::string name = pitchName(std::get<2>(h));
            if (m_host) m_host->noteToGroup(std::get<0>(h), name, false, 0.0f, std::get<1>(h));
            else if (m_noteSink) m_noteSink(name, false, 0.0f, std::get<1>(h));
        }
        held.clear();
    };
    while (!l.stop.load()) {
        WaitForSingleObject(l.event, 8);
        int32_t r = s.noteRead;
        const int32_t w = s.noteWrite;
        while (r != w) {
            const medlink::NoteMsg& m = s.notes[(uint32_t)r & (medlink::kNoteSlots - 1)];
            if (m.pitch < 0) { letGo(); ++r; continue; }   // panic
            if (m.vel > 0.0f) held.insert({ m.group, m.channel, m.pitch }); else held.erase({ m.group, m.channel, m.pitch });
            const std::string name = pitchName(m.pitch);
            const bool on = m.vel > 0.0f;
            if (m_host) m_host->noteToGroup(m.group, name, on, m.vel, m.channel);
            else if (m_noteSink) m_noteSink(name, on, m.vel, m.channel);
            ++r;
        }
        s.noteRead = r;

        int32_t cr = s.cmdRead;
        const int32_t cw = s.cmdWrite;
        if (cr != cw) {
            std::lock_guard<std::mutex> lk(l.cmdMutex);
            while (cr != cw) { l.cmds.push_back(s.cmds[(uint32_t)cr & (medlink::kCmdSlots - 1)]); ++cr; }
            s.cmdRead = cr;
        }
        if (s.switchRequest != l.seenSwitch) { l.seenSwitch = s.switchRequest; requestGraphicsSwitch(); }
        if (s.uiClosed || WaitForSingleObject(l.process, 0) == WAIT_OBJECT_0) { closedByUser = true; break; }
    }
    letGo();
    l.running.store(false);
    if (closedByUser) onScreenClosed();
}

void MidiEditorGame::publishRoutes() {
    if (!m_link || !m_link->shm) return;
    medlink::Shared& s = *m_link->shm;
    std::vector<GameRoute> routes;
    if (m_host) routes = m_host->routes();
    else { GameRoute r; r.engine = "Main"; IChannel* ch = m_engine ? dynamic_cast<IChannel*>(m_engine) : nullptr; r.channels = ch ? ch->getChannelCount() : 16; routes.push_back(r); }
    int hash = (int)routes.size();
    for (const GameRoute& r : routes) {
        hash = hash * 31 + r.group + r.channels * 7 + (int)r.status.size();
        for (char c : r.engine) hash = hash * 33 + c;
    }
    if (hash == m_link->lastRouteHash && s.routeSeq != 0) return;
    m_link->lastRouteHash = hash;
    s.routeCount = std::min<int>((int)routes.size(), medlink::kMaxRoutes);
    for (int i = 0; i < s.routeCount; ++i) {
        s.routes[i].group = routes[(size_t)i].group;
        s.routes[i].channels = routes[(size_t)i].channels;
        s.routes[i].maxRate = routes[(size_t)i].maxRate;
        s.routes[i].fixedRate = routes[(size_t)i].fixedRate;
        strncpy_s(s.routes[i].engine, routes[(size_t)i].engine.c_str(), _TRUNCATE);
        strncpy_s(s.routes[i].status, routes[(size_t)i].status.c_str(), _TRUNCATE);
    }
    if (m_host) {
        const auto names = m_host->engineNames();
        s.engineCount = std::min<int>((int)names.size(), medlink::kMaxEngines);
        for (int i = 0; i < s.engineCount; ++i) strncpy_s(s.engines[i], names[(size_t)i].c_str(), _TRUNCATE);
    }
    s.routeSeq = s.routeSeq + 1;
}

void MidiEditorGame::runLinkCommands() {
    std::vector<medlink::Cmd> todo;
    { std::lock_guard<std::mutex> lk(m_link->cmdMutex); todo.swap(m_link->cmds); }
    if (!m_host) return;
    for (const medlink::Cmd& c : todo) {
        switch (c.kind) {
            case medlink::SetPreset: m_host->setChannelPreset(c.a, c.b, c.c); break;
            case medlink::SetVolume: m_host->setChannelVolume(c.a, c.b, c.f); break;
            case medlink::AddGroup: {
                std::string err;
                const int id = m_host->addEngineGroup(c.text, err);
                if (id == 0) std::cerr << "[MidiEditor] " << err << std::endl;
                m_link->shm->lastAddedGroup = id;
                m_link->shm->lastAddedToken = c.c;
                break;
            }
            case medlink::SetGroupEngine: {
                const std::string err = m_host->setGroupEngine(c.a, c.text);
                if (!err.empty()) std::cerr << "[MidiEditor] " << err << std::endl;
                break;
            }
            case medlink::ShowEngineScreen: m_host->showEngineScreen(c.a); break;
            case medlink::RenderJob:
                m_link->shm->renderCancel = 0;
                m_link->shm->renderProgress = 0.f;
                if (!m_host->startOfflineRender(m_link->shm->jobPath)) { strncpy_s(m_link->shm->renderError, "A render is already running.", _TRUNCATE); m_link->shm->renderState = 3; }
                else m_link->shm->renderState = 1;
                break;
            default: break;
        }
    }
}

// Host main thread, once per frame.
void MidiEditorGame::tick() {
    if (m_link && m_link->shm) {
        publishRoutes();
        runLinkCommands();
        medlink::Shared& sh = *m_link->shm;
        if (m_host && sh.renderState == 1) {
            if (sh.renderCancel) m_host->cancelOfflineRender();
            float p = 0.f; std::string e;
            const int st = m_host->offlineState(p, e);
            sh.renderProgress = p;
            if (st >= 2) { strncpy_s(sh.renderError, e.c_str(), _TRUNCATE); sh.renderState = st; }
        }
    }
    // Back from the new screen: it left the song here for the classic one.
    if (!m_link || !m_link->running.load()) {
        std::error_code ec;
        if (std::filesystem::exists(kBridgeProject, ec) && isUIVisible() && usesClassicGraphics()) {
            if (loadProject(kBridgeProject)) std::filesystem::remove(kBridgeProject, ec);
        }
    }
}

bool MidiEditorGame::init(const std::map<std::string, std::string>&) { return true; }

void MidiEditorGame::shutdown() {
    autosaveIfDirty();
    stopAllSounding();
    m_finalClose = true;   // everything is closing: the window may not refuse
    destroyRaylibScreen();
    destroyScreen();
}

bool MidiEditorGame::createScreen() {
    if (kMidiEditorUnderConstruction) { showUnderConstruction(); return false; }
    if (!m_panel) m_panel = std::make_unique<Panel>(this);
    m_panel->start("MIDI Editor", 1500, 750); // wider default -- the pitch axis now covers all 88 keys
    return true;
}

void MidiEditorGame::destroyScreen() {
    if (m_panel) m_panel->stop();
}

void MidiEditorGame::addNote(std::vector<MidiEditorNote>& list, int pitch, int channel, double startBeat, double lengthBeats) {
    MidiEditorNote n;
    n.id = m_nextNoteId++;
    n.pitch = std::clamp(pitch, 0, 127);
    n.channel = std::clamp(channel, 0, 15);
    n.startBeat = std::max(0.0, startBeat);
    n.lengthBeats = std::max(0.125, lengthBeats);
    list.push_back(n);
    if (&list == &m_notes) m_timelineLengthBeats = std::max(m_timelineLengthBeats, n.startBeat + n.lengthBeats + 4.0);
    markDirty();
}

void MidiEditorGame::deleteNote(std::vector<MidiEditorNote>& list, int id) {
    list.erase(std::remove_if(list.begin(), list.end(), [&](auto& n) { return n.id == id; }), list.end());
    markDirty();
}

void MidiEditorGame::deleteSelected(std::vector<MidiEditorNote>& list) {
    list.erase(std::remove_if(list.begin(), list.end(), [](auto& n) { return n.selected; }), list.end());
    markDirty();
}

void MidiEditorGame::changeSelectedChannel(std::vector<MidiEditorNote>& list, int newChannel) {
    for (auto& n : list) if (n.selected) n.channel = std::clamp(newChannel, 0, 15);
    markDirty();
}

void MidiEditorGame::expandToChord(std::vector<MidiEditorNote>& list, int noteId, const std::vector<int>& intervalSemitones) {
    MidiEditorNote* root = nullptr;
    for (auto& n : list) if (n.id == noteId) { root = &n; break; }
    if (!root) return;
    MidiEditorNote rootCopy = *root;
    deleteNote(list, noteId);
    for (int semis : intervalSemitones) {
        addNote(list, rootCopy.pitch + semis, rootCopy.channel, rootCopy.startBeat, rootCopy.lengthBeats);
    }
}

int MidiEditorGame::createParallelBranch(std::vector<MidiEditorNote>& list) {
    std::vector<MidiEditorNote> selected;
    for (auto& n : list) if (n.selected) selected.push_back(n);
    if (selected.empty()) return -1;

    double minStart = selected.front().startBeat, maxEnd = selected.front().startBeat + selected.front().lengthBeats;
    for (auto& n : selected) {
        minStart = std::min(minStart, n.startBeat);
        maxEnd = std::max(maxEnd, n.startBeat + n.lengthBeats);
    }

    // Remove the selected notes from the source list — they become version 0.
    list.erase(std::remove_if(list.begin(), list.end(), [](auto& n) { return n.selected; }), list.end());
    for (auto& n : selected) n.selected = false;

    ParallelBranch branch;
    branch.id = m_nextBranchId++;
    branch.startBeat = minStart;
    branch.endBeat = maxEnd;
    branch.versions.push_back(std::move(selected)); // version 0: what was there
    branch.versions.push_back({});                   // version 1: blank, for the alternative
    m_branches.push_back(std::move(branch));
    markDirty();
    return m_branches.back().id;
}

void MidiEditorGame::addVersionToBranch(int branchId) {
    if (auto* b = findBranch(branchId)) { b->versions.push_back({}); markDirty(); }
}

ParallelBranch* MidiEditorGame::findBranch(int branchId) {
    for (auto& b : m_branches) if (b.id == branchId) return &b;
    return nullptr;
}

ParallelBranch* MidiEditorGame::branchAtBeat(double beat) {
    for (auto& b : m_branches) if (beat >= b.startBeat && beat < b.endBeat) return &b;
    return nullptr;
}

void MidiEditorGame::stopAllSounding() {
    if (m_noteSink) {
        for (int p = 0; p < 128; ++p) {
            if (m_soundingChannel[p] >= 0) m_noteSink(pitchName(p), false, 0.0f, m_soundingChannel[p]);
        }
    }
    m_soundingChannel.fill(-1);
}

void MidiEditorGame::tickPlayback(double dtSeconds) {
    double prevBeat = m_playheadBeat;
    m_playheadBeat += dtSeconds * m_beatsPerSecond;

    // Playback follows the main timeline plus, for each branch spanning the
    // playhead, whichever lane it's set to audition: auditionVersion if one
    // was explicitly picked (right-click a lane -> "Audition this version"),
    // else the same keepVersionForExport lane a MIDI export would use. This
    // is how you A/B two colliding imports by ear before deciding which to
    // keep — set audition on one, listen, switch it to the other, compare.
    // A note whose channel the CURRENTLY LOADED ENGINE doesn't actually
    // have (e.g. imported from a MIDI with more channels than this engine
    // supports) is silently skipped here rather than sent anywhere — it's
    // not an error, just not playable right now (shown faded in the UI too,
    // see Panel::drawNote()). This is a property of whichever engine is
    // loaded, queried live via IChannel, never a hardcoded assumption.
    IChannel* chIface = m_engine ? dynamic_cast<IChannel*>(m_engine) : nullptr;
    int chanCount = chIface ? chIface->getChannelCount() : 16;

    auto playFrom = [&](std::vector<MidiEditorNote>& list) {
        for (auto& n : list) {
            if (n.channel >= chanCount) continue;
            bool startCrossed = n.startBeat >= prevBeat && n.startBeat < m_playheadBeat;
            bool endCrossed = (n.startBeat + n.lengthBeats) >= prevBeat && (n.startBeat + n.lengthBeats) < m_playheadBeat;
            if (startCrossed) {
                // No per-note logging here on purpose — this fires once per
                // note during playback, and std::cout/std::endl forces a
                // synchronous flush every time; at real playback densities
                // that IS the stutter (confirmed: the reported "lags crazy"
                // was this, not the engine). The one-time diagnostics below
                // (Play pressed / no note sink attached) are enough to debug
                // "no sound" without spamming every single note forever.
                if (m_noteSink) {
                    m_noteSink(pitchName(n.pitch), true, 0.85f, n.channel);
                    if (n.pitch >= 0 && n.pitch < 128) m_soundingChannel[n.pitch] = n.channel;
                }
            }
            if (endCrossed) {
                if (m_noteSink) {
                    m_noteSink(pitchName(n.pitch), false, 0.0f, n.channel);
                    if (n.pitch >= 0 && n.pitch < 128) m_soundingChannel[n.pitch] = -1;
                }
            }
        }
    };
    playFrom(m_notes);
    for (auto& b : m_branches) {
        int v = (b.auditionVersion >= 0 && b.auditionVersion < (int)b.versions.size()) ? b.auditionVersion : b.keepVersionForExport;
        if (v >= 0 && v < (int)b.versions.size()) playFrom(b.versions[v]);
    }

    if (m_playheadBeat >= m_timelineLengthBeats) { m_playing = false; stopAllSounding(); }
}

bool MidiEditorGame::saveToMidiFile(const std::string& path) const {
    MidiFile midi;
    midi.setTicksPerQuarterNote(480);
    midi.addTrack();

    auto writeNotes = [&](const std::vector<MidiEditorNote>& list) {
        for (auto& n : list) {
            int startTick = (int)std::lround(n.startBeat * 480.0);
            int endTick = (int)std::lround((n.startBeat + n.lengthBeats) * 480.0);
            midi.addNoteOn(0, startTick, n.channel, n.pitch, 100);
            midi.addNoteOff(0, endTick, n.channel, n.pitch);
        }
    };
    writeNotes(m_notes);
    for (auto& b : m_branches) {
        if (b.keepVersionForExport >= 0 && b.keepVersionForExport < (int)b.versions.size())
            writeNotes(b.versions[b.keepVersionForExport]);
    }
    midi.sortTracks();
    return midi.write(path);
}

bool MidiEditorGame::loadFromMidiFile(const std::string& path) {
    MidiFile midi;
    if (!midi.read(path)) return false;
    midi.doTimeAnalysis();
    midi.linkNotePairs();

    m_notes.clear();
    m_branches.clear(); // a plain .mid has no parallelism info to restore
    m_nextNoteId = 1;
    double maxEndBeat = 0.0;
    int ticksPerQuarter = midi.getTicksPerQuarterNote();
    if (ticksPerQuarter <= 0) ticksPerQuarter = 480;

    for (int track = 0; track < midi.getTrackCount(); ++track) {
        for (int i = 0; i < midi[track].size(); ++i) {
            MidiEvent& ev = midi[track][i];
            if (!ev.isNoteOn()) continue;
            double startBeat = ev.tick / (double)ticksPerQuarter;
            double lengthBeats = 1.0;
            if (ev.getLinkedEvent() != nullptr) {
                double endBeat = ev.getLinkedEvent()->tick / (double)ticksPerQuarter;
                lengthBeats = std::max(0.125, endBeat - startBeat);
            }
            addNote(m_notes, ev.getKeyNumber(), ev.getChannel(), startBeat, lengthBeats);
            maxEndBeat = std::max(maxEndBeat, startBeat + lengthBeats);
        }
    }
    m_timelineLengthBeats = std::max(m_timelineLengthBeats, maxEndBeat + 4.0);
    return true;
}

bool MidiEditorGame::importMidiFile(const std::string& path, const std::string& sourceLabel) {
    MidiFile midi;
    if (!midi.read(path)) return false; // read-only parse — never touches the source file
    midi.doTimeAnalysis();
    midi.linkNotePairs();
    int ticksPerQuarter = midi.getTicksPerQuarterNote();
    if (ticksPerQuarter <= 0) ticksPerQuarter = 480;

    std::vector<MidiEditorNote> incoming;
    for (int track = 0; track < midi.getTrackCount(); ++track) {
        for (int i = 0; i < midi[track].size(); ++i) {
            MidiEvent& ev = midi[track][i];
            if (!ev.isNoteOn()) continue;
            double startBeat = ev.tick / (double)ticksPerQuarter;
            double lengthBeats = 1.0;
            if (ev.getLinkedEvent() != nullptr) {
                double endBeat = ev.getLinkedEvent()->tick / (double)ticksPerQuarter;
                lengthBeats = std::max(0.125, endBeat - startBeat);
            }
            MidiEditorNote n;
            n.id = m_nextNoteId++;
            n.pitch = std::clamp(ev.getKeyNumber(), 0, 127);
            n.channel = std::clamp(ev.getChannel(), 0, 15);
            n.startBeat = startBeat;
            n.lengthBeats = lengthBeats;
            n.sourceLabel = sourceLabel;
            incoming.push_back(n);
        }
    }
    if (incoming.empty()) return true;

    auto overlaps = [](double aStart, double aEnd, double bStart, double bEnd) {
        return aStart < bEnd && bStart < aEnd;
    };

    // Split incoming notes into "clean" (no time overlap with anything
    // already on the main timeline) and "conflicting".
    std::vector<bool> conflicts(incoming.size(), false);
    for (size_t i = 0; i < incoming.size(); ++i) {
        double iEnd = incoming[i].startBeat + incoming[i].lengthBeats;
        for (auto& ex : m_notes) {
            if (overlaps(incoming[i].startBeat, iEnd, ex.startBeat, ex.startBeat + ex.lengthBeats)) {
                conflicts[i] = true;
                break;
            }
        }
    }

    for (size_t i = 0; i < incoming.size(); ++i) {
        if (!conflicts[i]) {
            m_notes.push_back(incoming[i]);
            m_timelineLengthBeats = std::max(m_timelineLengthBeats, incoming[i].startBeat + incoming[i].lengthBeats + 4.0);
        }
    }

    std::vector<MidiEditorNote> conflictIncoming;
    for (size_t i = 0; i < incoming.size(); ++i) if (conflicts[i]) conflictIncoming.push_back(incoming[i]);

    if (!conflictIncoming.empty()) {
        double minStart = conflictIncoming.front().startBeat;
        double maxEnd = conflictIncoming.front().startBeat + conflictIncoming.front().lengthBeats;
        for (auto& n : conflictIncoming) {
            minStart = std::min(minStart, n.startBeat);
            maxEnd = std::max(maxEnd, n.startBeat + n.lengthBeats);
        }

        // Pull every existing main-timeline note overlapping that span out
        // into version 0 (widening the span to cover them too, in case one
        // extends past the imported notes' own range).
        std::vector<MidiEditorNote> existingVersion;
        m_notes.erase(std::remove_if(m_notes.begin(), m_notes.end(), [&](auto& n) {
            bool inSpan = overlaps(n.startBeat, n.startBeat + n.lengthBeats, minStart, maxEnd);
            if (inSpan) existingVersion.push_back(n);
            return inSpan;
        }), m_notes.end());
        for (auto& n : existingVersion) {
            minStart = std::min(minStart, n.startBeat);
            maxEnd = std::max(maxEnd, n.startBeat + n.lengthBeats);
        }

        ParallelBranch branch;
        branch.id = m_nextBranchId++;
        branch.startBeat = minStart;
        branch.endBeat = maxEnd;
        branch.versions.push_back(std::move(existingVersion));  // version 0: what was already there
        branch.versions.push_back(std::move(conflictIncoming)); // version 1: the imported alternative
        branch.keepVersionForExport = 0; // conservative default: don't silently swap what was already there
        m_branches.push_back(std::move(branch));
        m_timelineLengthBeats = std::max(m_timelineLengthBeats, maxEnd + 4.0);
    }
    return true;
}

// ───────────────────────── native project (JSON) I/O ────────────────────────
// Preserves everything a linear .mid can't: every version of every
// parallelism branch, not just the one currently marked "keep for export".

static nlohmann::json noteToJson(const MidiEditorNote& n) {
    return { {"pitch", n.pitch}, {"channel", n.channel}, {"start", n.startBeat}, {"length", n.lengthBeats}, {"source", n.sourceLabel} };
}
static MidiEditorNote noteFromJson(const nlohmann::json& j, int& nextId) {
    MidiEditorNote n;
    n.id = nextId++;
    n.pitch = j.value("pitch", 60);
    n.channel = j.value("channel", 0);
    n.startBeat = j.value("start", 0.0);
    n.lengthBeats = j.value("length", 1.0);
    n.sourceLabel = j.value("source", std::string());
    return n;
}

bool MidiEditorGame::saveProject(const std::string& path) const {
    nlohmann::json root;
    root["timelineLengthBeats"] = m_timelineLengthBeats;
    nlohmann::json notesJson = nlohmann::json::array();
    for (auto& n : m_notes) notesJson.push_back(noteToJson(n));
    root["notes"] = notesJson;

    nlohmann::json branchesJson = nlohmann::json::array();
    for (auto& b : m_branches) {
        nlohmann::json bj;
        bj["startBeat"] = b.startBeat;
        bj["endBeat"] = b.endBeat;
        bj["keepVersionForExport"] = b.keepVersionForExport;
        bj["auditionVersion"] = b.auditionVersion;
        nlohmann::json versionsJson = nlohmann::json::array();
        for (auto& v : b.versions) {
            nlohmann::json vj = nlohmann::json::array();
            for (auto& n : v) vj.push_back(noteToJson(n));
            versionsJson.push_back(vj);
        }
        bj["versions"] = versionsJson;
        branchesJson.push_back(bj);
    }
    root["branches"] = branchesJson;

    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << root.dump(2);
    return true;
}

void MidiEditorGame::autosaveIfDirty() {
    if (!m_dirty) return;
    // Fixed, predictable path (next to wherever the process's current
    // working directory is) rather than asking the user — this fires from
    // destructive paths the user didn't explicitly initiate (switching the
    // GAME dropdown away, or the object being torn down at shutdown), so
    // there's no dialog to show and no time to show one safely.
    const std::string path = "midieditor_autosave.lmproj";
    if (saveProject(path)) {
        m_dirty = false;
        std::cout << "[MidiEditor] autosaved " << m_notes.size() << " notes / " << m_branches.size()
                  << " parallelism branches -> " << path
                  << " (you had unsaved changes when this closed or switched away)" << std::endl;
    } else {
        std::cerr << "[MidiEditor] autosave FAILED -> " << path << " -- your in-memory edits are still there "
                     "as long as the app itself stays open, but could not be written to disk." << std::endl;
    }
}

bool MidiEditorGame::loadProject(const std::string& path) {
    std::ifstream in(path);
    if (!in.is_open()) return false;
    nlohmann::json root;
    try { in >> root; } catch (const std::exception&) { return false; }

    m_notes.clear();
    m_branches.clear();
    m_nextNoteId = 1;
    m_nextBranchId = 1;

    m_timelineLengthBeats = root.value("timelineLengthBeats", 64.0);
    for (auto& nj : root.value("notes", nlohmann::json::array())) {
        m_notes.push_back(noteFromJson(nj, m_nextNoteId));
    }
    for (auto& bj : root.value("branches", nlohmann::json::array())) {
        ParallelBranch b;
        b.id = m_nextBranchId++;
        b.startBeat = bj.value("startBeat", 0.0);
        b.endBeat = bj.value("endBeat", 0.0);
        b.keepVersionForExport = bj.value("keepVersionForExport", 0);
        b.auditionVersion = bj.value("auditionVersion", -1);
        for (auto& vj : bj.value("versions", nlohmann::json::array())) {
            std::vector<MidiEditorNote> version;
            for (auto& nj : vj) version.push_back(noteFromJson(nj, m_nextNoteId));
            b.versions.push_back(std::move(version));
        }
        if (b.versions.size() < 2) b.versions.resize(2); // keep the invariant even if the file was hand-edited
        m_branches.push_back(std::move(b));
    }
    return true;
}
