// ControlPanelRecorder.cpp -- the Recording studio screen.
//
// Its own screen, opened by START RECORDING at the end of the panel (it
// replaces the panel until "< Back"; the audio keeps running):
//   * transport: RECORD / STOP, count-in, format, a stem per engine group;
//   * the metronome: BPM, beats per bar, level, beat lights -- heard, never
//     recorded;
//   * the mixer: level / pan / mute / solo / meters for every engine group;
//   * the takes: every take on disk with its mix and stems, listen to any of
//     them, tick the keepers, save them to a folder, discard the rest to the
//     Recycle Bin;
//   * the looper (record -> play -> overdub, undo/redo) and its waveform, and
//     the footswitch pedal that drives it from its capture thread.
// Everything here is a lepp_* call: this file is also the example of how an
// app drives recording through the C ABI.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include "ControlPanel.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <map>
#include <string>

namespace {
const char* kFormatNames[] = { "16-bit PCM", "24-bit PCM", "32-bit PCM", "32-bit float", "64-bit float" };

const char* stateName(int s) {
    switch (s) {
        case LEPP_LOOPER_RECORDING:   return "RECORDING";
        case LEPP_LOOPER_PLAYING:     return "PLAYING";
        case LEPP_LOOPER_OVERDUBBING: return "OVERDUBBING";
        case LEPP_LOOPER_STOPPED:     return "STOPPED";
        default:                      return "EMPTY";
    }
}
ImVec4 stateColor(int s) {
    switch (s) {
        case LEPP_LOOPER_RECORDING:   return ImVec4(0.90f, 0.20f, 0.20f, 1.0f);
        case LEPP_LOOPER_PLAYING:     return ImVec4(0.25f, 0.80f, 0.35f, 1.0f);
        case LEPP_LOOPER_OVERDUBBING: return ImVec4(0.95f, 0.60f, 0.10f, 1.0f);
        case LEPP_LOOPER_STOPPED:     return ImVec4(0.55f, 0.55f, 0.60f, 1.0f);
        default:                      return ImVec4(0.45f, 0.45f, 0.50f, 1.0f);
    }
}
// What the one big button does next, named after the result.
const char* pressLabel(int s) {
    switch (s) {
        case LEPP_LOOPER_RECORDING:   return "CLOSE LOOP + PLAY";
        case LEPP_LOOPER_PLAYING:     return "OVERDUB";
        case LEPP_LOOPER_OVERDUBBING: return "STOP OVERDUB";
        case LEPP_LOOPER_STOPPED:     return "PLAY";
        default:                      return "RECORD";
    }
}
std::string timestamp() {
    std::time_t t = std::time(nullptr);
    std::tm tm{}; localtime_s(&tm, &t);
    char b[32]; std::strftime(b, sizeof(b), "%Y%m%d_%H%M%S", &tm);
    return b;
}
} // namespace

void ControlPanel::drawRecordButton() {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    const bool live = lepp_looper_state(m_rt) != LEPP_LOOPER_EMPTY || lepp_is_recording(m_rt);
    ImGui::PushStyleColor(ImGuiCol_Button, live ? ImVec4(0.75f, 0.15f, 0.15f, 1.0f) : ImVec4(0.35f, 0.12f, 0.12f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.22f, 0.22f, 1.0f));
    if (ImGui::Button(live ? "RECORDING SCREEN (active)" : "START RECORDING", ImVec2(-1, 40)))
        m_showRecorder = true;
    ImGui::PopStyleColor(2);
}

void ControlPanel::drawRecorderWaveform(float height) {
    const int sr = std::max(1, lepp_get_sample_rate(m_rt));
    const int state = lepp_looper_state(m_rt);
    const long long len = lepp_looper_length(m_rt);
    const long long pos = lepp_looper_position(m_rt);
    // While the first take is recording there is no loop yet: show the take
    // as it grows, with at least 4 s of room so it doesn't start squashed.
    const long long span = len > 0 ? len : std::max<long long>(pos, 4LL * sr);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float w = std::max(50.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 p1(p0.x + w, p0.y + height);
    dl->AddRectFilled(p0, p1, IM_COL32(18, 18, 22, 255), 4.0f);
    const float mid = p0.y + height * 0.5f;
    dl->AddLine(ImVec2(p0.x, mid), ImVec2(p1.x, mid), IM_COL32(60, 60, 70, 255));

    const int buckets = (int)w;
    m_peakMin.resize((size_t)buckets);
    m_peakMax.resize((size_t)buckets);
    static const ImU32 kLayerColors[] = {
        IM_COL32( 90, 200, 255, 200), IM_COL32(255, 170,  60, 170), IM_COL32(150, 230, 120, 170),
        IM_COL32(230, 110, 200, 170), IM_COL32(250, 230,  90, 170), IM_COL32(140, 140, 255, 170) };
    const int layers = std::max(1, lepp_looper_layers(m_rt));
    if (state != LEPP_LOOPER_EMPTY) {
        for (int l = 0; l < layers; ++l) {
            const int n = lepp_looper_peaks(m_rt, l, 0, span, buckets, m_peakMin.data(), m_peakMax.data());
            const ImU32 col = kLayerColors[l % 6];
            for (int x = 0; x < n; ++x) {
                const float lo = std::clamp(m_peakMin[(size_t)x], -1.0f, 1.0f);
                const float hi = std::clamp(m_peakMax[(size_t)x], -1.0f, 1.0f);
                if (hi - lo < 1e-4f) continue;
                dl->AddLine(ImVec2(p0.x + x + 0.5f, mid - hi * height * 0.48f),
                            ImVec2(p0.x + x + 0.5f, mid - lo * height * 0.48f), col);
            }
        }
        // Playhead (loop position, or the end of the growing take).
        const float px = p0.x + w * (float)std::clamp((double)pos / (double)std::max<long long>(span, 1), 0.0, 1.0);
        dl->AddLine(ImVec2(px, p0.y), ImVec2(px, p1.y), IM_COL32(255, 255, 255, 230), 2.0f);
    } else {
        dl->AddText(ImVec2(p0.x + 12, mid - 8), IM_COL32(130, 130, 140, 255),
                    "Press RECORD (or the pedal), play, press again to close the loop.");
    }
    ImGui::Dummy(ImVec2(w, height));
}

void ControlPanel::drawRecorderPedal() {
    ImGui::TextColored(ImVec4(0.9f, 0.6f, 1.0f, 1.0f), "FOOTSWITCH");
    ImGui::TextDisabled("Momentary switch on a 3.5 mm jack: pick its input, then Detect.");
    auto refreshPorts = [&]() {
        m_pedalDeviceList.clear();
        const int n = lepp_pedal_device_count();
        for (int i = 0; i < n; ++i) m_pedalDeviceList.emplace_back(lepp_pedal_device_name(i));
    };
    if (m_pedalDeviceList.empty()) refreshPorts();
    if (ImGui::Button("Refresh")) { refreshPorts(); m_pedalDeviceIndex = -1; }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(260);
    const std::string preview = (m_pedalDeviceIndex >= 0 && m_pedalDeviceIndex < (int)m_pedalDeviceList.size())
        ? m_pedalDeviceList[(size_t)m_pedalDeviceIndex] : "(choose input)";
    if (ImGui::BeginCombo("##pedalPort", preview.c_str())) {
        for (int i = 0; i < (int)m_pedalDeviceList.size(); ++i)
            if (ImGui::Selectable(m_pedalDeviceList[(size_t)i].c_str(), i == m_pedalDeviceIndex)) m_pedalDeviceIndex = i;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    const bool canDetect = m_pedalDeviceIndex >= 0 && m_pedalDeviceIndex < (int)m_pedalDeviceList.size();
    if (!canDetect) ImGui::BeginDisabled();
    if (ImGui::Button("Detect")) {
        if (lepp_pedal_open(m_rt, m_pedalDeviceIndex)) {
            lepp_pedal_begin_calibration(m_rt);
            if (m_pedalDrivesLooper) lepp_pedal_drive_looper(m_rt, 1);
        } else notifyMismatch(lastError());
    }
    if (!canDetect) ImGui::EndDisabled();

    const bool calibrated = lepp_pedal_is_calibrated(m_rt) != 0;
    if (lepp_pedal_is_open(m_rt)) {
        ImGui::TextUnformatted(lepp_pedal_instruction(m_rt));
        const float level = lepp_pedal_level(m_rt), thr = lepp_pedal_threshold(m_rt);
        ImGui::ProgressBar(std::min(1.0f, level / std::max(0.001f, thr * 2.0f)), ImVec2(220, 0),
                           calibrated ? "level (calibrated)" : "level");
        ImGui::SameLine();
    }
    if (!calibrated) ImGui::BeginDisabled();
    if (ImGui::Checkbox("Pedal drives the looper", &m_pedalDrivesLooper))
        lepp_pedal_drive_looper(m_rt, m_pedalDrivesLooper ? 1 : 0);
    if (!calibrated) ImGui::EndDisabled();
}


// ── Takes (in RAM) ───────────────────────────────────────────────────────
// Every take holds every stream that was active: the Mix, then one track per
// engine group (with its notes). They stay in memory until saved or deleted.
namespace {
std::string pickFolder(const char* title) {
    BROWSEINFOA bi{};
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderA(&bi);
    if (!pidl) return "";
    char path[MAX_PATH] = {};
    const bool ok = SHGetPathFromIDListA(pidl, path) != 0;
    CoTaskMemFree(pidl);
    return ok ? std::string(path) : std::string();
}
std::string saveDialog(const std::string& suggested, const char* title) {
    char file[MAX_PATH] = {};
    strncpy_s(file, suggested.c_str(), _TRUNCATE);
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = "WAV audio (*.wav)\0*.wav\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title;
    ofn.lpstrDefExt = "wav";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetSaveFileNameA(&ofn) ? std::string(file) : std::string();
}
std::string prettyStamp(const std::string& s) {   // 20261027_153012 -> 2026-10-27 15:30:12
    if (s.size() < 15) return s;
    return s.substr(0, 4) + "-" + s.substr(4, 2) + "-" + s.substr(6, 2) + " " + s.substr(9, 2) + ":" + s.substr(11, 2) + ":" + s.substr(13, 2);
}
std::string fileSafe(std::string s) {
    for (char& c : s) if (!isalnum((unsigned char)c) && c != '-' && c != '_') c = '_';
    while (s.find("__") != std::string::npos) s.replace(s.find("__"), 2, "_");
    return s;
}
std::string clock(double seconds) {
    char b[32];
    snprintf(b, sizeof(b), "%d:%05.2f", (int)(seconds / 60), std::fmod(seconds, 60.0));
    return b;
}
} // namespace

void ControlPanel::drawStudioTransport() {
    const int sr = std::max(1, lepp_get_sample_rate(m_rt));
    const bool recording = lepp_is_recording(m_rt) != 0;
    const long long countIn = lepp_take_frames_until_start(m_rt);

    // ── big record button ────────────────────────────────────────────────
    if (!recording) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.12f, 0.12f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.20f, 0.20f, 1));
        if (ImGui::Button("RECORD", ImVec2(170, 56))) {
            lepp_take_play_stop(m_rt);
            m_previewing = false;
            int mode = 0;
            if (m_overdubMode > 0 && !m_selected.empty()) {
                std::vector<int> ids, tr;
                for (const auto& [id, t] : m_selected) { ids.push_back(id); tr.push_back(t); }
                if (lepp_take_select_playback(m_rt, ids.data(), tr.data(), (int)ids.size())) mode = m_overdubMode;
            }
            if (!lepp_take_start_overdub(m_rt, m_countInBars, m_recordStems ? 1 : 0, mode)) notifyMismatch(lastError());
        }
        ImGui::PopStyleColor(2);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.30f, 0.30f, 0.34f, 1));
        if (ImGui::Button("STOP", ImVec2(170, 56))) lepp_take_stop(m_rt);
        ImGui::PopStyleColor();
    }
    ImGui::SameLine();
    ImGui::BeginGroup();
    if (recording && countIn > 0) {
        const double fpb = sr * 60.0 / std::max(20.0f, lepp_metronome_bpm(m_rt));
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1), "COUNT-IN   %d beat(s) to go", std::max(1, (int)std::ceil(countIn / fpb)));
    } else if (recording) {
        const int id = lepp_take_id(m_rt, 0);
        const double t = (double)lepp_take_track_frames(m_rt, id, 0) / sr;
        ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1), "REC   %s   (%d streams)", clock(t).c_str(), lepp_take_track_count(m_rt, id));
    } else {
        ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.65f, 1), "READY");
    }
    if (recording) ImGui::BeginDisabled();
    ImGui::SetNextItemWidth(120);
    const char* countNames[] = { "no count-in", "1 bar count-in", "2 bars count-in", "4 bars count-in" };
    int ci = m_countInBars == 0 ? 0 : m_countInBars == 1 ? 1 : m_countInBars == 2 ? 2 : 3;
    if (ImGui::Combo("##countin", &ci, countNames, 4)) m_countInBars = ci == 3 ? 4 : ci;
    ImGui::SameLine();
    ImGui::Checkbox("every group", &m_recordStems);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Capture every engine group as its own track (after its effects, before its fader),\nbesides the Mix. Off: only the Mix and group 1.");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(250);
    const char* modes[] = { "record alone", "record alone, hear ticked tracks", "record WITH ticked tracks" };
    ImGui::Combo("##overdub", &m_overdubMode, modes, 3);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Overdub: the ticked tracks play from the downbeat while you record.\n"
                          " - alone: you hear them, the new take does not contain them;\n"
                          " - WITH: the new take's Mix contains them (its group tracks never do).");
    if (recording) ImGui::EndDisabled();
    if (m_overdubMode > 0 && m_selected.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1), "tick tracks below to use as the base");
    }
    ImGui::EndGroup();

    // ── metronome ────────────────────────────────────────────────────────
    ImGui::SameLine(760);
    ImGui::BeginGroup();
    bool click = lepp_metronome_enabled(m_rt) != 0;
    if (ImGui::Checkbox("Click", &click)) lepp_metronome_set_enabled(m_rt, click ? 1 : 0);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Metronome: you hear it, a take never contains it.");
    ImGui::SameLine();
    float bpm = lepp_metronome_bpm(m_rt);
    ImGui::SetNextItemWidth(100);
    if (ImGui::DragFloat("BPM", &bpm, 0.25f, 20.0f, 400.0f, "%.1f")) lepp_metronome_set_bpm(m_rt, bpm);
    ImGui::SameLine();
    int bpb = lepp_metronome_beats_per_bar(m_rt);
    ImGui::SetNextItemWidth(80);
    if (ImGui::InputInt("/bar", &bpb, 1)) lepp_metronome_set_beats_per_bar(m_rt, std::clamp(bpb, 1, 16));
    float clickGain = lepp_metronome_gain(m_rt);
    ImGui::SetNextItemWidth(140);
    if (ImGui::SliderFloat("click level", &clickGain, 0.0f, 1.0f, "%.2f")) lepp_metronome_set_gain(m_rt, clickGain);
    ImGui::SameLine();
    const int beat = lepp_metronome_beat(m_rt);
    const int beats = std::max(1, lepp_metronome_beats_per_bar(m_rt));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    for (int b = 0; b < beats; ++b) {
        const ImU32 col = beat == b ? (b == 0 ? IM_COL32(255, 90, 60, 255) : IM_COL32(120, 220, 120, 255)) : IM_COL32(60, 60, 68, 255);
        dl->AddCircleFilled(ImVec2(p.x + 8 + b * 20.0f, p.y + 9), 7.0f, col);
    }
    ImGui::Dummy(ImVec2(20.0f * beats, 18));
    ImGui::EndGroup();
}

void ControlPanel::drawTrackWave(int takeId, int track, long long span, float width, float height) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + width, p0.y + height);
    dl->AddRectFilled(p0, p1, IM_COL32(18, 18, 22, 255), 3.0f);
    const float mid = p0.y + height * 0.5f;
    dl->AddLine(ImVec2(p0.x, mid), ImVec2(p1.x, mid), IM_COL32(55, 55, 64, 255));
    const int buckets = std::max(1, (int)width);
    m_peakMin.resize((size_t)buckets);
    m_peakMax.resize((size_t)buckets);
    const int n = lepp_take_track_peaks(m_rt, takeId, track, 0, std::max<long long>(span, 1), buckets, m_peakMin.data(), m_peakMax.data());
    const ImU32 col = track == 0 ? IM_COL32(240, 200, 110, 210) : IM_COL32(90, 200, 255, 200);
    for (int x = 0; x < n; ++x) {
        const float lo = std::clamp(m_peakMin[(size_t)x], -1.0f, 1.0f), hi = std::clamp(m_peakMax[(size_t)x], -1.0f, 1.0f);
        if (hi - lo < 1e-4f) continue;
        const bool clip = hi >= 0.999f || lo <= -0.999f;
        dl->AddLine(ImVec2(p0.x + x + 0.5f, mid - hi * height * 0.48f), ImVec2(p0.x + x + 0.5f, mid - lo * height * 0.48f),
                    clip ? IM_COL32(255, 70, 60, 255) : col);
    }
    ImGui::Dummy(ImVec2(width, height));
}

void ControlPanel::drawStudioTakes() {
    const int sr = std::max(1, lepp_get_sample_rate(m_rt));
    const bool recording = lepp_is_recording(m_rt) != 0;

    // Forget ticks on takes that no longer exist.
    for (auto it = m_selected.begin(); it != m_selected.end();) {
        bool exists = false;
        for (int i = 0, n = lepp_take_count(m_rt); i < n; ++i) exists = exists || lepp_take_id(m_rt, i) == it->first;
        it = exists ? std::next(it) : m_selected.erase(it);
    }

    // ── selection actions ────────────────────────────────────────────────
    const bool any = !m_selected.empty();
    std::vector<int> ids, trs;
    for (const auto& [id, t] : m_selected) { ids.push_back(id); trs.push_back(t); }
    ImGui::Text("%zu ticked", m_selected.size());
    ImGui::SameLine();
    if (!any || recording) ImGui::BeginDisabled();
    const bool playing = lepp_take_playing(m_rt) != 0;
    if (!playing) m_previewing = false;
    if (ImGui::Button(m_previewing ? "Stop" : "Play ticked")) {
        if (m_previewing) { lepp_take_play_stop(m_rt); m_previewing = false; }
        else if (lepp_take_select_playback(m_rt, ids.data(), trs.data(), (int)ids.size())) { lepp_take_play_selected(m_rt); m_previewing = true; }
        else notifyMismatch(lastError());
    }
    ImGui::SameLine();
    if (ImGui::Button("Save ticked together...")) {
        const std::string path = saveDialog("mixdown.wav", "Save the ticked tracks mixed into one WAV");
        if (!path.empty()) {
            if (lepp_take_mixdown(m_rt, ids.data(), trs.data(), (int)ids.size(), path.c_str(), m_recFormat)) showNotification("Saved:\n" + path);
            else notifyMismatch(lastError());
        }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("One WAV: the ticked tracks summed, all starting at 0.");
    ImGui::SameLine();
    if (ImGui::Button("Save ticked each...")) {
        const std::string dir = pickFolder("Save every ticked track as its own WAV into this folder");
        if (!dir.empty()) {
            int saved = 0;
            for (const auto& [id, t] : m_selected) {
                const std::string name = std::string(lepp_take_stamp(m_rt, id)) + "_" + fileSafe(lepp_take_track_name(m_rt, id, t)) + ".wav";
                if (lepp_take_save_track(m_rt, id, t, (dir + "\\" + name).c_str(), m_recFormat)) ++saved;
                else notifyMismatch(lastError());
            }
            showNotification(std::to_string(saved) + " track(s) saved to\n" + dir);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Untick all")) m_selected.clear();
    if (!any || recording) ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    ImGui::Combo("save format", &m_recFormat, kFormatNames, IM_ARRAYSIZE(kFormatNames));
    ImGui::SameLine();
    ImGui::TextDisabled("   RAM: %.1f MB", lepp_take_memory_bytes(m_rt) / (1024.0 * 1024.0));
    if (playing && m_previewing) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1), "  playing %s / %s", clock((double)lepp_take_play_position(m_rt) / sr).c_str(),
                           clock((double)lepp_take_play_length(m_rt) / sr).c_str());
    }

    // ── the takes ────────────────────────────────────────────────────────
    ImGui::BeginChild("takesList", ImVec2(0, std::max(160.0f, ImGui::GetContentRegionAvail().y - 4)), true);
    const int count = lepp_take_count(m_rt);
    if (count == 0) ImGui::TextDisabled("No takes yet. Press RECORD: every active stream (the mix and each engine group) is captured into memory.");
    int deleteId = 0;
    for (int i = 0; i < count; ++i) {
        const int id = lepp_take_id(m_rt, i);
        const bool live = recording && i == 0;
        const int tracks = lepp_take_track_count(m_rt, id);
        long long span = 0;
        for (int t = 0; t < tracks; ++t) span = std::max(span, lepp_take_track_frames(m_rt, id, t));
        ImGui::PushID(id);
        ImGui::TextColored(live ? ImVec4(1, 0.35f, 0.35f, 1) : ImVec4(0.95f, 0.8f, 0.5f, 1), "TAKE %d", count - i);
        ImGui::SameLine();
        ImGui::Text("%s   %s", prettyStamp(lepp_take_stamp(m_rt, id)).c_str(), clock((double)span / sr).c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%s", lepp_take_info(m_rt, id));
        if (!live) {
            ImGui::SameLine();
            if (ImGui::SmallButton("tick all")) for (int t = 0; t < tracks; ++t) m_selected.insert({id, t});
            ImGui::SameLine();
            if (ImGui::SmallButton("delete take")) deleteId = id;
        }
        const float waveW = std::max(200.0f, ImGui::GetContentRegionAvail().x - 520.0f);
        for (int t = 0; t < tracks; ++t) {
            ImGui::PushID(t);
            bool ticked = m_selected.count({id, t}) != 0;
            if (live) ImGui::BeginDisabled();
            if (ImGui::Checkbox("##tick", &ticked)) { if (ticked) m_selected.insert({id, t}); else m_selected.erase({id, t}); }
            if (live) ImGui::EndDisabled();
            ImGui::SameLine();
            const std::string name = lepp_take_track_name(m_rt, id, t);
            ImGui::TextUnformatted(name.c_str());
            ImGui::SameLine(330);
            drawTrackWave(id, t, span, waveW, 34.0f);
            ImGui::SameLine();
            ImGui::BeginGroup();
            const int notes = lepp_take_track_notes(m_rt, id, t);
            ImGui::TextDisabled("%s%s", clock((double)lepp_take_track_frames(m_rt, id, t) / sr).c_str(),
                                notes ? ("  " + std::to_string(notes) + " notes").c_str() : "");
            if (live) ImGui::BeginDisabled();
            if (ImGui::SmallButton("listen")) {
                const int one[1] = {id}, tk[1] = {t};
                if (lepp_take_select_playback(m_rt, one, tk, 1)) { lepp_take_play_selected(m_rt); m_previewing = true; }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("save alone...")) {
                const std::string path = saveDialog(std::string(lepp_take_stamp(m_rt, id)) + "_" + fileSafe(name) + ".wav", "Save this track");
                if (!path.empty()) {
                    if (lepp_take_save_track(m_rt, id, t, path.c_str(), m_recFormat)) showNotification("Saved (with its log .txt):\n" + path);
                    else notifyMismatch(lastError());
                }
            }
            if (live) ImGui::EndDisabled();
            ImGui::EndGroup();
            ImGui::PopID();
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (deleteId) {
        if (!lepp_take_delete(m_rt, deleteId)) notifyMismatch(lastError());
        m_previewing = false;
    }
}

// The recording studio: its own screen (it replaces the panel; "< Back"
// returns -- the audio and every selection keep running meanwhile).
void ControlPanel::drawRecorderWindow() {
    if (ImGui::Button("< Back to panel", ImVec2(150, 28))) m_showRecorder = false;
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.45f, 1), "RECORDING STUDIO");
    ImGui::SameLine();
    ImGui::TextDisabled("  %d Hz   ->  %s", lepp_get_sample_rate(m_rt), lepp_recording_folder());
    ImGui::Separator();
    ImGui::Spacing();

    drawStudioTransport();
    ImGui::Spacing();
    ImGui::Separator();

    // ── mixer: one strip per engine group ────────────────────────────────
    ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "MIXER");
    ImGui::SameLine();
    ImGui::TextDisabled("(add engines in ENGINE GROUPS on the panel -- e.g. a piano behind the guitar)");
    auto strip = [&](int id) {
        ImGui::PushID(id);
        ImGui::TextUnformatted(groupLabel(id).c_str());
        ImGui::SameLine(320);
        drawMixerStrip(id, false);
        ImGui::PopID();
    };
    strip(0);
    for (int i = 0, n = lepp_group_count(m_rt); i < n; ++i) strip(lepp_group_id(m_rt, i));
    ImGui::Spacing();
    ImGui::Separator();

    // ── looper ───────────────────────────────────────────────────────────
    if (ImGui::CollapsingHeader("LOOPER")) {
        const int sr = std::max(1, lepp_get_sample_rate(m_rt));
        const int state = lepp_looper_state(m_rt);
        const long long len = lepp_looper_length(m_rt);
        const long long pos = lepp_looper_position(m_rt);
        ImGui::TextColored(stateColor(state), "%s", stateName(state));
        ImGui::SameLine(160);
        if (len > 0) ImGui::Text("loop %.3f s   at %.2f s   layers %d   redo %d",
                                 (double)len / sr, (double)pos / sr, lepp_looper_layers(m_rt), lepp_looper_redo_count(m_rt));
        else         ImGui::Text("take %.2f s", state == LEPP_LOOPER_RECORDING ? (double)pos / sr : 0.0);
        drawRecorderWaveform(120.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, stateColor(state == LEPP_LOOPER_EMPTY ? LEPP_LOOPER_RECORDING
                                                         : state == LEPP_LOOPER_PLAYING ? LEPP_LOOPER_OVERDUBBING
                                                         : LEPP_LOOPER_PLAYING));
        if (ImGui::Button(pressLabel(state), ImVec2(220, 40))) lepp_looper_press(m_rt);
        ImGui::PopStyleColor();
        ImGui::SameLine();
        const bool hasLoop = len > 0;
        if (!hasLoop && state != LEPP_LOOPER_RECORDING) ImGui::BeginDisabled();
        if (ImGui::Button(state == LEPP_LOOPER_STOPPED ? "PLAY FROM TOP" : (state == LEPP_LOOPER_RECORDING ? "CANCEL TAKE" : "STOP"), ImVec2(130, 40)))
            lepp_looper_stop(m_rt);
        if (!hasLoop && state != LEPP_LOOPER_RECORDING) ImGui::EndDisabled();
        ImGui::SameLine();
        const bool dubbing = state == LEPP_LOOPER_OVERDUBBING;
        if (dubbing || lepp_looper_layers(m_rt) <= 1) ImGui::BeginDisabled();
        if (ImGui::Button("UNDO", ImVec2(80, 40))) lepp_looper_undo(m_rt);
        if (dubbing || lepp_looper_layers(m_rt) <= 1) ImGui::EndDisabled();
        ImGui::SameLine();
        if (dubbing || lepp_looper_redo_count(m_rt) <= 0) ImGui::BeginDisabled();
        if (ImGui::Button("REDO", ImVec2(80, 40))) lepp_looper_redo(m_rt);
        if (dubbing || lepp_looper_redo_count(m_rt) <= 0) ImGui::EndDisabled();
        ImGui::SameLine();
        if (state == LEPP_LOOPER_EMPTY) ImGui::BeginDisabled();
        if (ImGui::Button("CLEAR", ImVec2(80, 40))) lepp_looper_clear(m_rt);
        if (state == LEPP_LOOPER_EMPTY) ImGui::EndDisabled();
        ImGui::SameLine();
        if (!hasLoop) ImGui::BeginDisabled();
        if (ImGui::Button("EXPORT LOOP", ImVec2(120, 40))) {
            const std::string path = std::string(lepp_recording_folder()) + timestamp() + "_loop.wav";
            if (lepp_looper_export(m_rt, path.c_str(), m_recFormat)) showNotification("Loop exported:\n" + path);
            else notifyMismatch(lastError());
        }
        if (!hasLoop) ImGui::EndDisabled();
        float gain = lepp_looper_gain(m_rt);
        ImGui::SetNextItemWidth(220);
        if (ImGui::SliderFloat("loop level", &gain, 0.0f, 2.0f, "%.2f")) lepp_looper_set_gain(m_rt, gain);
        ImGui::SameLine(380);
        ImGui::SetNextItemWidth(120);
        if (ImGui::InputInt("press latency (frames, -1 = auto)", &m_recLatency)) {
            m_recLatency = std::max(-1, m_recLatency);
            lepp_looper_set_latency(m_rt, m_recLatency);
        }
    }
    if (ImGui::CollapsingHeader("FOOTSWITCH")) drawRecorderPedal();
    ImGui::Separator();

    // ── takes ────────────────────────────────────────────────────────────
    ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "TAKES");
    ImGui::SameLine();
    ImGui::TextDisabled("(in RAM: every stream of every take -- tick tracks to play them, overdub on them, or save them alone or together)");
    drawStudioTakes();
}
