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


// ── Studio: transport, arrangement, takes in RAM, store dialog ───────────
//
// How it fits the engine (everything below runs on the audio thread, inside
// the block the sound card asks for -- nothing waits on disk or on the UI):
//
//   input -> engine -> effect chain -> group fader ──┐   (every engine group)
//                                                    ├─> sum -> looper -> [base: "record WITH"] -> TAKE (RAM)
//                                                    │                                          -> [base: "record alone"] -> click -> speakers
//   each group's own track is captured right before its fader, after its effects.
//
// A take is copied out of the audio thread through lock-free rings into RAM
// by a background thread. The arrangement's clips are only READ by the
// audio thread; moving one changes an atomic number -- no lock, no copy.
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
std::string openWavDialog() {
    char file[MAX_PATH] = {};
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = "WAV audio (*.wav)\0*.wav\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = "Load a WAV as a clip";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameA(&ofn) ? std::string(file) : std::string();
}
std::string prettyStamp(const std::string& s) {   // 20261027_153012 -> 2026-10-27 15:30:12
    if (s.size() < 15 || s[8] != '_') return s;
    return s.substr(0, 4) + "-" + s.substr(4, 2) + "-" + s.substr(6, 2) + " " + s.substr(9, 2) + ":" + s.substr(11, 2) + ":" + s.substr(13, 2);
}
std::string fileSafe(std::string s) {
    for (char& c : s) if (!isalnum((unsigned char)c) && c != '-' && c != '_') c = '_';
    while (s.find("__") != std::string::npos) s.replace(s.find("__"), 2, "_");
    while (!s.empty() && s.back() == '_') s.pop_back();
    return s.empty() ? "track" : s;
}
std::string clock(double seconds) {
    char b[32];
    snprintf(b, sizeof(b), "%d:%05.2f", (int)(seconds / 60), std::fmod(std::max(0.0, seconds), 60.0));
    return b;
}
// "name" -> "name_2", "name_3"... until no <folder>\<name>.wav exists.
std::string uniqueName(const std::string& folder, const std::string& name) {
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::path(folder) / (name + ".wav"), ec)) return name;
    for (int i = 2; i < 10000; ++i) {
        const std::string n = name + "_" + std::to_string(i);
        if (!std::filesystem::exists(std::filesystem::path(folder) / (n + ".wav"), ec)) return n;
    }
    return name + "_new";
}
const ImU32 kClipColors[] = { IM_COL32(90, 170, 240, 255), IM_COL32(240, 160, 70, 255), IM_COL32(120, 210, 120, 255),
                              IM_COL32(220, 110, 200, 255), IM_COL32(230, 220, 90, 255), IM_COL32(130, 130, 250, 255) };
} // namespace

void ControlPanel::drawStudioTransport() {
    const int sr = std::max(1, lepp_get_sample_rate(m_rt));
    const bool recording = lepp_is_recording(m_rt) != 0;
    const long long countIn = lepp_take_frames_until_start(m_rt);
    const bool playing = lepp_take_playing(m_rt) != 0;

    // ── RECORD / STOP ────────────────────────────────────────────────────
    if (!recording) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.12f, 0.12f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.20f, 0.20f, 1));
        if (ImGui::Button("RECORD", ImVec2(130, 52))) {
            lepp_take_play_stop(m_rt);
            if (!lepp_take_start_overdub(m_rt, m_countInBars, m_recordStems ? 1 : 0, m_overdubMode)) notifyMismatch(lastError());
        }
        ImGui::PopStyleColor(2);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.30f, 0.30f, 0.34f, 1));
        if (ImGui::Button("STOP REC", ImVec2(130, 52))) lepp_take_stop(m_rt);
        ImGui::PopStyleColor();
    }
    ImGui::SameLine();
    // ── PLAY the arrangement ─────────────────────────────────────────────
    if (recording) ImGui::BeginDisabled();
    if (ImGui::Button(playing ? "STOP" : "PLAY", ImVec2(90, 52))) {
        if (playing) lepp_take_play_stop(m_rt);
        else if (lepp_arr_count(m_rt) > 0) lepp_arr_play(m_rt);
        else notifyMismatch("The arrangement is empty: add a track from TAKES or load a WAV.");
    }
    if (recording) ImGui::EndDisabled();
    ImGui::SameLine();

    ImGui::BeginGroup();
    if (recording && countIn > 0) {
        const double fpb = sr * 60.0 / std::max(20.0f, lepp_metronome_bpm(m_rt));
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1), "COUNT-IN   %d beat(s) to go", std::max(1, (int)std::ceil(countIn / fpb)));
    } else if (recording) {
        const int id = lepp_take_id(m_rt, 0);
        ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1), "REC   %s   (%d streams)",
                           clock((double)lepp_take_track_frames(m_rt, id, 0) / sr).c_str(), lepp_take_track_count(m_rt, id));
    } else if (playing) {
        ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1), "PLAYING   %s", clock((double)lepp_take_play_position(m_rt) / sr).c_str());
    } else {
        ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.65f, 1), "READY");
    }
    if (recording) ImGui::BeginDisabled();
    ImGui::SetNextItemWidth(250);
    const char* modes[] = { "record alone (nothing plays)", "record over the loops (they are NOT recorded)", "record WITH the loops (in the new Mix)" };
    ImGui::Combo("##overdub", &m_overdubMode, modes, 3);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The loops = the unmuted clips of the ARRANGEMENT below, played from its start\n"
                          "exactly on the take's downbeat. A new take lines up at 0 -- add it as a clip and it fits.\n"
                          "Group tracks never contain the loops; only the Mix can (third option).");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    const char* countNames[] = { "no count-in", "1 bar count-in", "2 bars count-in", "4 bars count-in" };
    int ci = m_countInBars == 0 ? 0 : m_countInBars == 1 ? 1 : m_countInBars == 2 ? 2 : 3;
    if (ImGui::Combo("##countin", &ci, countNames, 4)) m_countInBars = ci == 3 ? 4 : ci;
    ImGui::SameLine();
    ImGui::Checkbox("every group", &m_recordStems);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Capture every engine group as its own track besides the Mix.\nOff: the Mix and group 1 only.");
    if (recording) ImGui::EndDisabled();
    ImGui::EndGroup();

    // ── click ────────────────────────────────────────────────────────────
    ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 20.0f, ImGui::GetContentRegionMax().x - 330.0f));
    ImGui::BeginGroup();
    bool click = lepp_metronome_enabled(m_rt) != 0;
    if (ImGui::Checkbox("Click", &click)) lepp_metronome_set_enabled(m_rt, click ? 1 : 0);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Metronome: you hear it, a take never contains it.");
    ImGui::SameLine();
    float bpm = lepp_metronome_bpm(m_rt);
    ImGui::SetNextItemWidth(90);
    if (ImGui::DragFloat("BPM", &bpm, 0.25f, 20.0f, 400.0f, "%.1f")) lepp_metronome_set_bpm(m_rt, bpm);
    ImGui::SameLine();
    int bpb = lepp_metronome_beats_per_bar(m_rt);
    ImGui::SetNextItemWidth(70);
    if (ImGui::InputInt("/bar", &bpb, 1)) lepp_metronome_set_beats_per_bar(m_rt, std::clamp(bpb, 1, 16));
    float clickGain = lepp_metronome_gain(m_rt);
    ImGui::SetNextItemWidth(120);
    if (ImGui::SliderFloat("level", &clickGain, 0.0f, 1.0f, "%.2f")) lepp_metronome_set_gain(m_rt, clickGain);
    ImGui::SameLine();
    const int beat = lepp_metronome_beat(m_rt);
    const int beats = std::max(1, lepp_metronome_beats_per_bar(m_rt));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    for (int b = 0; b < beats; ++b) {
        const ImU32 col = beat == b ? (b == 0 ? IM_COL32(255, 90, 60, 255) : IM_COL32(120, 220, 120, 255)) : IM_COL32(60, 60, 68, 255);
        dl->AddCircleFilled(ImVec2(p.x + 7 + b * 16.0f, p.y + 9), 6.0f, col);
    }
    ImGui::Dummy(ImVec2(16.0f * beats, 18));
    ImGui::EndGroup();
}

// Waveform of a track inside [p0, p0+size), `frames` of it from `startFrame`.
void ControlPanel::drawTrackWave(int takeId, int track, long long startFrame, long long frames, ImVec2 p0, ImVec2 size, ImU32 col) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int buckets = std::max(1, (int)size.x);
    if (frames <= 0 || buckets <= 0) return;
    m_peakMin.resize((size_t)buckets);
    m_peakMax.resize((size_t)buckets);
    const int n = lepp_take_track_peaks(m_rt, takeId, track, startFrame, startFrame + frames, buckets, m_peakMin.data(), m_peakMax.data());
    const float mid = p0.y + size.y * 0.5f;
    for (int x = 0; x < n; ++x) {
        const float lo = std::clamp(m_peakMin[(size_t)x], -1.0f, 1.0f), hi = std::clamp(m_peakMax[(size_t)x], -1.0f, 1.0f);
        if (hi - lo < 1e-4f) continue;
        const bool clip = hi >= 0.999f || lo <= -0.999f;
        dl->AddLine(ImVec2(p0.x + x + 0.5f, mid - hi * size.y * 0.46f), ImVec2(p0.x + x + 0.5f, mid - lo * size.y * 0.46f),
                    clip ? IM_COL32(255, 70, 60, 255) : col);
    }
}

void ControlPanel::drawArrangement() {
    const int sr = std::max(1, lepp_get_sample_rate(m_rt));
    const int clips = lepp_arr_count(m_rt);

    // ── toolbar ──────────────────────────────────────────────────────────
    if (ImGui::Button("+ Load WAV...")) {
        const std::string path = openWavDialog();
        if (!path.empty() && !lepp_arr_import_wav(m_rt, path.c_str())) notifyMismatch(lastError());
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Loads a WAV into RAM as a clip (it also appears in TAKES, as 'loaded').");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("zoom", &m_pxPerSec, 10.0f, 400.0f, "%.0f px/s", ImGuiSliderFlags_Logarithmic);
    ImGui::SameLine();
    ImGui::Checkbox("snap to beat", &m_snapToBeat);
    ImGui::SameLine();
    if (clips == 0) ImGui::BeginDisabled();
    if (ImGui::Button("Clear arrangement")) {
        for (int i = clips - 1; i >= 0; --i) lepp_arr_remove(m_rt, lepp_arr_clip_id(m_rt, i));
    }
    if (clips == 0) ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("drag a clip to move it  |  double-click = back to 0  |  L loop  M mute");

    const float headerW = 250.0f, laneH = 46.0f;
    const float laneW = std::max(200.0f, ImGui::GetContentRegionAvail().x - headerW - 8.0f);
    const double fpb = (double)sr * 60.0 / std::max(20.0f, lepp_metronome_bpm(m_rt));
    const int bpb = std::max(1, lepp_metronome_beats_per_bar(m_rt));
    // Visible span: at least everything placed, at least what fits the lane.
    long long end = 0;
    for (int i = 0; i < clips; ++i) { const int id = lepp_arr_clip_id(m_rt, i); end = std::max(end, lepp_arr_offset(m_rt, id) + lepp_arr_clip_frames(m_rt, id)); }
    const double secs = std::max((double)laneW / m_pxPerSec, (double)end / sr + 2.0);
    const float contentW = (float)(secs * m_pxPerSec);
    const float listH = std::min(6.0f, (float)std::max(1, clips)) * (laneH + 4.0f) + 26.0f;

    ImGui::BeginChild("arrangement", ImVec2(0, listH + 18.0f), true, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float scrollX = ImGui::GetScrollX();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float laneX = origin.x + headerW + scrollX;            // the lanes scroll; the headers stay put
    auto xOf = [&](double frame) { return laneX - scrollX + (float)(frame / sr * m_pxPerSec); };

    // ruler: bars when the click is on, else seconds
    const float rulerY = origin.y;
    dl->AddRectFilled(ImVec2(laneX, rulerY), ImVec2(laneX + laneW + 4000.0f, rulerY + 18.0f), IM_COL32(30, 30, 36, 255));
    const bool bars = lepp_metronome_enabled(m_rt) != 0;
    const double step = bars ? fpb * bpb : (double)sr;
    for (int k = 0; k * step / sr <= secs; ++k) {
        const float x = xOf(k * step);
        if (x < laneX - 1.0f) continue;
        dl->AddLine(ImVec2(x, rulerY + 10.0f), ImVec2(x, rulerY + 18.0f + listH), IM_COL32(60, 60, 70, 120));
        char lab[16];
        snprintf(lab, sizeof(lab), bars ? "%d" : "%ds", bars ? k + 1 : k);
        dl->AddText(ImVec2(x + 3, rulerY + 1), IM_COL32(150, 150, 160, 255), lab);
    }
    ImGui::Dummy(ImVec2(headerW + contentW, 20.0f));

    if (clips == 0)
        dl->AddText(ImVec2(laneX + 10, rulerY + 30), IM_COL32(130, 130, 140, 255),
                    "Empty. Use '-> loops' on a take's track, or + Load WAV. Clips here play under your next take.");

    int removeId = 0;
    for (int i = 0; i < clips; ++i) {
        const int id = lepp_arr_clip_id(m_rt, i);
        const long long frames = lepp_arr_clip_frames(m_rt, id);
        long long off = lepp_arr_offset(m_rt, id);
        const bool loop = lepp_arr_loop(m_rt, id) != 0, muted = lepp_arr_muted(m_rt, id) != 0;
        const ImU32 col = kClipColors[(size_t)i % 6];
        ImGui::PushID(id);
        const ImVec2 rowPos = ImGui::GetCursorScreenPos();

        // header (fixed at the left even when the lanes scroll)
        ImGui::SetCursorScreenPos(ImVec2(origin.x + scrollX, rowPos.y));
        ImGui::BeginGroup();
        ImGui::PushStyleColor(ImGuiCol_Text, muted ? ImVec4(0.5f, 0.5f, 0.5f, 1) : ImGui::ColorConvertU32ToFloat4(col));
        ImGui::TextUnformatted(lepp_arr_clip_name(m_rt, id));
        ImGui::PopStyleColor();
        ImGui::PushStyleColor(ImGuiCol_Button, loop ? ImVec4(0.2f, 0.55f, 0.3f, 1) : ImVec4(0.25f, 0.25f, 0.3f, 1));
        if (ImGui::SmallButton("L")) lepp_arr_set_loop(m_rt, id, loop ? 0 : 1);
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Loop: repeats for ever from where it starts");
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, muted ? ImVec4(0.75f, 0.35f, 0.1f, 1) : ImVec4(0.25f, 0.25f, 0.3f, 1));
        if (ImGui::SmallButton("M")) lepp_arr_set_muted(m_rt, id, muted ? 0 : 1);
        ImGui::PopStyleColor();
        ImGui::SameLine();
        float g = lepp_arr_gain(m_rt, id);
        float db = g > 1e-4f ? 20.0f * std::log10(g) : -60.0f;
        ImGui::SetNextItemWidth(90);
        if (ImGui::SliderFloat("##g", &db, -60.0f, 6.0f, db <= -59.9f ? "-inf" : "%.1f dB"))
            lepp_arr_set_gain(m_rt, id, db <= -59.9f ? 0.0f : std::pow(10.0f, db / 20.0f));
        ImGui::SameLine();
        ImGui::TextDisabled("%s", clock((double)off / sr).c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) removeId = id;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove from the arrangement (the take stays in RAM)");
        ImGui::EndGroup();

        // lane + clip
        const float y0 = rowPos.y, y1 = rowPos.y + laneH;
        dl->AddRectFilled(ImVec2(laneX, y0), ImVec2(laneX + contentW, y1), IM_COL32(20, 20, 25, 255));
        const float cx0 = xOf((double)off), cw = std::max(4.0f, (float)((double)frames / sr * m_pxPerSec));
        auto drawBox = [&](float x, bool ghost) {
            const ImU32 fill = ghost ? IM_COL32(50, 50, 60, 120) : (muted ? IM_COL32(45, 45, 50, 255) : IM_COL32(35, 45, 60, 255));
            dl->AddRectFilled(ImVec2(x, y0 + 2), ImVec2(x + cw, y1 - 2), fill, 4.0f);
            ImGui::PushClipRect(ImVec2(std::max(x, laneX), y0), ImVec2(x + cw, y1), true);
            drawTrackWave(lepp_arr_clip_take(m_rt, id), lepp_arr_clip_track(m_rt, id), 0, frames, ImVec2(x, y0 + 2), ImVec2(cw, laneH - 4),
                          ghost || muted ? IM_COL32(110, 110, 120, 140) : col);
            ImGui::PopClipRect();
            dl->AddRect(ImVec2(x, y0 + 2), ImVec2(x + cw, y1 - 2), ghost ? IM_COL32(90, 90, 100, 150) : col, 4.0f);
        };
        ImGui::PushClipRect(ImVec2(laneX, y0), ImVec2(laneX + 100000.0f, y1), true);
        drawBox(cx0, false);
        if (loop) for (float x = cx0 + cw; x < laneX + contentW; x += cw) drawBox(x, true);   // where it repeats
        ImGui::PopClipRect();

        // dragging: an invisible button over the clip box
        ImGui::SetCursorScreenPos(ImVec2(std::max(cx0, laneX), y0 + 2));
        ImGui::InvisibleButton("clip", ImVec2(std::max(4.0f, cx0 + cw - std::max(cx0, laneX)), laneH - 4));
        if (ImGui::IsItemActivated()) { m_dragClip = id; m_dragStartOffset = off; m_dragAccum = 0.0f; }
        if (ImGui::IsItemActive() && m_dragClip == id) {
            m_dragAccum += ImGui::GetIO().MouseDelta.x;
            long long target = m_dragStartOffset + (long long)((double)m_dragAccum / m_pxPerSec * sr);
            if (m_snapToBeat) target = (long long)(std::llround(target / fpb) * fpb);
            lepp_arr_set_offset(m_rt, id, target);
            ImGui::SetTooltip("%s", clock((double)target / sr).c_str());
        }
        if (ImGui::IsItemDeactivated()) m_dragClip = 0;
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) lepp_arr_set_offset(m_rt, id, 0);
        if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

        ImGui::SetCursorScreenPos(ImVec2(rowPos.x, y1 + 4));
        ImGui::Dummy(ImVec2(headerW + contentW, 0));
        ImGui::PopID();
    }
    // playhead
    if (lepp_take_playing(m_rt)) {
        const float x = xOf((double)lepp_take_play_position(m_rt));
        dl->AddLine(ImVec2(x, rulerY), ImVec2(x, rulerY + listH + 18.0f), IM_COL32(255, 255, 255, 220), 2.0f);
    }
    ImGui::EndChild();
    if (removeId) lepp_arr_remove(m_rt, removeId);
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

    ImGui::Text("%zu ticked", m_selected.size());
    ImGui::SameLine();
    if (m_selected.empty()) ImGui::BeginDisabled();
    if (ImGui::Button("STORE ticked...")) openStoreDialog();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Write the ticked tracks to WAV files: name them, save over or save as new.");
    ImGui::SameLine();
    if (ImGui::Button("-> loops")) {
        for (const auto& [id, t] : m_selected) if (!lepp_arr_add_track(m_rt, id, t)) notifyMismatch(lastError());
        m_selected.clear();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Put the ticked tracks into the arrangement (they play under the next take).");
    ImGui::SameLine();
    if (ImGui::Button("Untick")) m_selected.clear();
    if (m_selected.empty()) ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("   RAM in use: %.1f MB", lepp_take_memory_bytes(m_rt) / (1024.0 * 1024.0));

    const int count = lepp_take_count(m_rt);
    if (count == 0) ImGui::TextDisabled("No takes yet. RECORD captures every active stream (the Mix and each engine group) into RAM.");
    int deleteId = 0;
    for (int i = 0; i < count; ++i) {
        const int id = lepp_take_id(m_rt, i);
        const bool live = recording && i == 0;
        const int tracks = lepp_take_track_count(m_rt, id);
        long long span = 0;
        for (int t = 0; t < tracks; ++t) span = std::max(span, lepp_take_track_frames(m_rt, id, t));
        ImGui::PushID(id);
        const std::string stamp = lepp_take_stamp(m_rt, id);
        const bool open = ImGui::TreeNodeEx("take", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth, "%s %s   %s",
                                            live ? "REC" : (stamp == "loaded" ? "WAV" : "TAKE"), prettyStamp(stamp).c_str(),
                                            clock((double)span / sr).c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%s", lepp_take_info(m_rt, id));
        if (!live) {
            ImGui::SameLine();
            if (ImGui::SmallButton("tick all")) for (int t = 0; t < tracks; ++t) m_selected.insert({id, t});
            ImGui::SameLine();
            if (ImGui::SmallButton("delete")) deleteId = id;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Free this take from RAM (and remove its clips from the arrangement)");
        }
        if (open) {
            const float waveW = std::max(150.0f, ImGui::GetContentRegionAvail().x - 600.0f);
            for (int t = 0; t < tracks; ++t) {
                ImGui::PushID(t);
                bool ticked = m_selected.count({id, t}) != 0;
                if (live) ImGui::BeginDisabled();
                if (ImGui::Checkbox("##tick", &ticked)) { if (ticked) m_selected.insert({id, t}); else m_selected.erase({id, t}); }
                if (live) ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::TextUnformatted(lepp_take_track_name(m_rt, id, t));
                ImGui::SameLine(390);
                const ImVec2 p0 = ImGui::GetCursorScreenPos();
                ImGui::GetWindowDrawList()->AddRectFilled(p0, ImVec2(p0.x + waveW, p0.y + 26), IM_COL32(18, 18, 22, 255), 3.0f);
                drawTrackWave(id, t, 0, std::max<long long>(span, 1), p0, ImVec2(waveW, 26), t == 0 ? IM_COL32(240, 200, 110, 210) : IM_COL32(90, 200, 255, 200));
                ImGui::Dummy(ImVec2(waveW, 26));
                ImGui::SameLine();
                const int notes = lepp_take_track_notes(m_rt, id, t);
                ImGui::TextDisabled("%s%s", clock((double)lepp_take_track_frames(m_rt, id, t) / sr).c_str(),
                                    notes ? ("  " + std::to_string(notes) + " notes").c_str() : "");
                if (!live) {
                    ImGui::SameLine();
                    const bool me = lepp_take_playing(m_rt) && m_listening == std::make_pair(id, t);
                    if (ImGui::SmallButton(me ? "stop" : "listen")) {
                        if (me) lepp_take_play_stop(m_rt);
                        else {
                            const int one[1] = {id}, tk[1] = {t};
                            if (lepp_take_select_playback(m_rt, one, tk, 1)) { lepp_take_play_selected(m_rt); m_listening = {id, t}; }
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("-> loops") && !lepp_arr_add_track(m_rt, id, t)) notifyMismatch(lastError());
                    ImGui::SameLine();
                    if (ImGui::SmallButton("store...")) { m_selected = {{id, t}}; openStoreDialog(); }
                }
                ImGui::PopID();
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    if (deleteId && !lepp_take_delete(m_rt, deleteId)) notifyMismatch(lastError());
}

// ── STORE dialog: ticked tracks -> WAV files ─────────────────────────────
void ControlPanel::openStoreDialog() {
    m_storeRows.clear();
    for (const auto& [id, t] : m_selected) {
        StoreRow r;
        r.take = id; r.track = t;
        const std::string source = lepp_take_track_source(m_rt, id, t);
        std::string name;
        if (!source.empty()) {           // a loaded WAV: suggest its own file (Save = overwrite it)
            const std::filesystem::path sp(source);
            name = sp.stem().string();
            r.folder = sp.parent_path().string();
        } else {
            name = std::string(lepp_take_stamp(m_rt, id)) + "_" + fileSafe(lepp_take_track_name(m_rt, id, t));
        }
        strncpy_s(r.name, name.c_str(), _TRUNCATE);
        // Where it sits in the arrangement (used when saving as one mix).
        for (int i = 0, n = lepp_arr_count(m_rt); i < n; ++i) {
            const int c = lepp_arr_clip_id(m_rt, i);
            if (lepp_arr_clip_take(m_rt, c) == id && lepp_arr_clip_track(m_rt, c) == t) { r.offset = lepp_arr_offset(m_rt, c); break; }
        }
        m_storeRows.push_back(r);
    }
    if (m_storeFolder.empty()) m_storeFolder = lepp_recording_folder();
    strncpy_s(m_storeMixName, (std::string(timestamp()) + "_mix").c_str(), _TRUNCATE);
    m_storeOpen = true;
}

void ControlPanel::drawStoreDialog() {
    if (m_storeOpen) { ImGui::OpenPopup("Store tracks"); m_storeOpen = false; }
    ImGui::SetNextWindowSize(ImVec2(760, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Store tracks", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    ImGui::Text("Folder: %s", m_storeFolder.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("change...")) { const std::string f = pickFolder("Store the tracks in this folder"); if (!f.empty()) m_storeFolder = f; }
    ImGui::SetNextItemWidth(130);
    ImGui::Combo("format", &m_recFormat, kFormatNames, IM_ARRAYSIZE(kFormatNames));
    ImGui::SameLine();
    ImGui::Checkbox("as ONE mixed file", &m_storeTogether);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Sum the tracks into one WAV, each at its place in the arrangement (or at 0).");
    ImGui::Separator();

    auto folderOf = [&](const StoreRow& r) { return r.folder.empty() ? m_storeFolder : r.folder; };
    std::error_code ec;
    bool anyExists = false;
    if (m_storeTogether) {
        ImGui::SetNextItemWidth(420);
        ImGui::InputText("file name##mix", m_storeMixName, sizeof(m_storeMixName));
        const bool exists = std::filesystem::exists(std::filesystem::path(m_storeFolder) / (std::string(m_storeMixName) + ".wav"), ec);
        anyExists = exists;
        if (exists) { ImGui::SameLine(); ImGui::TextColored(ImVec4(1, 0.6f, 0.2f, 1), "exists"); }
        for (const auto& r : m_storeRows)
            ImGui::BulletText("%s  %s  (at %s)", prettyStamp(lepp_take_stamp(m_rt, r.take)).c_str(), lepp_take_track_name(m_rt, r.take, r.track),
                              clock((double)r.offset / std::max(1, lepp_get_sample_rate(m_rt))).c_str());
    } else {
        for (size_t i = 0; i < m_storeRows.size(); ++i) {
            StoreRow& r = m_storeRows[i];
            ImGui::PushID((int)i);
            ImGui::TextDisabled("%s", lepp_take_track_name(m_rt, r.take, r.track));
            ImGui::SameLine(260);
            ImGui::SetNextItemWidth(380);
            ImGui::InputText("##name", r.name, sizeof(r.name));
            const bool exists = std::filesystem::exists(std::filesystem::path(folderOf(r)) / (std::string(r.name) + ".wav"), ec);
            anyExists = anyExists || exists;
            if (exists) { ImGui::SameLine(); ImGui::TextColored(ImVec4(1, 0.6f, 0.2f, 1), r.folder.empty() ? "exists" : "loaded file"); }
            ImGui::PopID();
        }
    }
    ImGui::Separator();
    if (anyExists) ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "SAVE overwrites the files marked above; SAVE AS NEW adds _2, _3... and never overwrites.");

    auto doSave = [&](bool asNew) {
        int saved = 0;
        if (m_storeTogether) {
            std::vector<int> ids, trs; std::vector<long long> offs;
            for (const auto& r : m_storeRows) { ids.push_back(r.take); trs.push_back(r.track); offs.push_back(r.offset); }
            const std::string name = asNew ? uniqueName(m_storeFolder, m_storeMixName) : std::string(m_storeMixName);
            const std::string path = (std::filesystem::path(m_storeFolder) / (name + ".wav")).string();
            if (lepp_take_mixdown_at(m_rt, ids.data(), trs.data(), offs.data(), (int)ids.size(), path.c_str(), m_recFormat)) ++saved;
            else notifyMismatch(lastError());
        } else {
            for (const auto& r : m_storeRows) {
                const std::string name = asNew ? uniqueName(folderOf(r), r.name) : std::string(r.name);
                const std::string path = (std::filesystem::path(folderOf(r)) / (name + ".wav")).string();
                if (lepp_take_save_track(m_rt, r.take, r.track, path.c_str(), m_recFormat)) ++saved;
                else notifyMismatch(lastError());
            }
        }
        if (saved) showNotification(std::to_string(saved) + " file(s) stored (each with a .txt log) in\n" + m_storeFolder);
        m_selected.clear();
        ImGui::CloseCurrentPopup();
    };
    if (ImGui::Button("Cancel", ImVec2(120, 30))) ImGui::CloseCurrentPopup();
    ImGui::SameLine();
    if (ImGui::Button("Save", ImVec2(120, 30))) doSave(false);
    ImGui::SameLine();
    if (ImGui::Button("Save as new", ImVec2(140, 30))) doSave(true);
    ImGui::EndPopup();
}

// The recording studio: its own screen (it replaces the panel; "< Back"
// returns -- the audio and every selection keep running meanwhile).
void ControlPanel::drawRecorderWindow() {
    if (ImGui::Button("< Back to panel", ImVec2(150, 28))) m_showRecorder = false;
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.45f, 1), "RECORDING STUDIO");
    ImGui::SameLine();
    ImGui::TextDisabled("  %d Hz", lepp_get_sample_rate(m_rt));
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Where recording sits in the sound engine:\n\n"
                          "  input -> engine -> effects -> group fader  (each engine group)\n"
                          "        -> all groups summed -> looper -> TAKE (RAM) -> click -> speakers\n\n"
                          "* A group's own track is taken after its effects, before its fader.\n"
                          "* The Mix is taken after everything except the click.\n"
                          "* The audio thread only copies samples into lock-free buffers;\n"
                          "  a background thread moves them into RAM. No disk, no waiting.");
    ImGui::Separator();

    drawStudioTransport();
    ImGui::Separator();

    ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "LOOPS / ARRANGEMENT");
    ImGui::SameLine();
    ImGui::TextDisabled("(what plays under the next take -- PLAY to hear it alone)");
    drawArrangement();
    ImGui::Spacing();

    ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "TAKES IN RAM");
    ImGui::SameLine();
    ImGui::TextDisabled("(every stream of every take -- nothing is on disk until you STORE it)");
    ImGui::BeginChild("takesList", ImVec2(0, std::max(160.0f, ImGui::GetContentRegionAvail().y - 120.0f)), true);
    drawStudioTakes();
    ImGui::EndChild();

    if (ImGui::CollapsingHeader("MIXER")) {
        auto strip = [&](int id) {
            ImGui::PushID(id);
            ImGui::TextUnformatted(groupLabel(id).c_str());
            ImGui::SameLine(320);
            drawMixerStrip(id, false);
            ImGui::PopID();
        };
        strip(0);
        for (int i = 0, n = lepp_group_count(m_rt); i < n; ++i) strip(lepp_group_id(m_rt, i));
    }
    if (ImGui::CollapsingHeader("LIVE LOOPER (pedal-style)")) {
        const int sr = std::max(1, lepp_get_sample_rate(m_rt));
        const int state = lepp_looper_state(m_rt);
        const long long len = lepp_looper_length(m_rt);
        const long long pos = lepp_looper_position(m_rt);
        ImGui::TextColored(stateColor(state), "%s", stateName(state));
        ImGui::SameLine(160);
        if (len > 0) ImGui::Text("loop %.3f s   at %.2f s   layers %d   redo %d",
                                 (double)len / sr, (double)pos / sr, lepp_looper_layers(m_rt), lepp_looper_redo_count(m_rt));
        else         ImGui::Text("take %.2f s", state == LEPP_LOOPER_RECORDING ? (double)pos / sr : 0.0);
        drawRecorderWaveform(90.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, stateColor(state == LEPP_LOOPER_EMPTY ? LEPP_LOOPER_RECORDING
                                                         : state == LEPP_LOOPER_PLAYING ? LEPP_LOOPER_OVERDUBBING
                                                         : LEPP_LOOPER_PLAYING));
        if (ImGui::Button(pressLabel(state), ImVec2(220, 36))) lepp_looper_press(m_rt);
        ImGui::PopStyleColor();
        ImGui::SameLine();
        const bool hasLoop = len > 0;
        if (!hasLoop && state != LEPP_LOOPER_RECORDING) ImGui::BeginDisabled();
        if (ImGui::Button(state == LEPP_LOOPER_STOPPED ? "PLAY FROM TOP" : (state == LEPP_LOOPER_RECORDING ? "CANCEL TAKE" : "STOP"), ImVec2(130, 36)))
            lepp_looper_stop(m_rt);
        if (!hasLoop && state != LEPP_LOOPER_RECORDING) ImGui::EndDisabled();
        ImGui::SameLine();
        const bool dubbing = state == LEPP_LOOPER_OVERDUBBING;
        if (dubbing || lepp_looper_layers(m_rt) <= 1) ImGui::BeginDisabled();
        if (ImGui::Button("UNDO", ImVec2(80, 36))) lepp_looper_undo(m_rt);
        if (dubbing || lepp_looper_layers(m_rt) <= 1) ImGui::EndDisabled();
        ImGui::SameLine();
        if (dubbing || lepp_looper_redo_count(m_rt) <= 0) ImGui::BeginDisabled();
        if (ImGui::Button("REDO", ImVec2(80, 36))) lepp_looper_redo(m_rt);
        if (dubbing || lepp_looper_redo_count(m_rt) <= 0) ImGui::EndDisabled();
        ImGui::SameLine();
        if (state == LEPP_LOOPER_EMPTY) ImGui::BeginDisabled();
        if (ImGui::Button("CLEAR", ImVec2(80, 36))) lepp_looper_clear(m_rt);
        if (state == LEPP_LOOPER_EMPTY) ImGui::EndDisabled();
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
    drawStoreDialog();
}
