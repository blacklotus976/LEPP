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


// ── Takes on disk ────────────────────────────────────────────────────────
// A take is everything in the recording folder that starts with its stamp:
//   <stamp>_recording_<N>s.wav        the mix (what you heard, no click)
//   <stamp>_stem<k>_<engine>.wav      one per engine group (if stems were on)
void ControlPanel::refreshTakes() {
    namespace fs = std::filesystem;
    std::map<std::string, bool> kept;
    for (const auto& t : m_takes) kept[t.stamp] = t.keep;
    m_takes.clear();
    const std::string folder = lepp_recording_folder();
    std::error_code ec;
    if (folder.empty() || !fs::exists(folder, ec)) return;
    std::map<std::string, Take> byStamp;
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".wav") continue;
        const std::string name = entry.path().filename().string();
        if (name.size() < 16 || name[8] != '_' || name.find("_TEMP") != std::string::npos) continue;
        const std::string stamp = name.substr(0, 15);
        const std::string rest = name.substr(15);
        if (rest.rfind("_recording", 0) == 0) {
            if (rest.find("_part") != std::string::npos) continue;   // >4 GB continuation parts stay on disk
            Take& t = byStamp[stamp];
            t.stamp = stamp;
            t.mixPath = entry.path().string();
            // ..._recording_<N>s.wav
            const size_t us = rest.rfind('_'), sp = rest.rfind("s.wav");
            if (us != std::string::npos && sp != std::string::npos && sp > us)
                t.seconds = std::atof(rest.substr(us + 1, sp - us - 1).c_str());
        } else if (rest.rfind("_stem", 0) == 0) {
            Take& t = byStamp[stamp];
            t.stamp = stamp;
            t.stems.push_back({entry.path().string(), rest.substr(1, rest.size() - 5)});
        }
    }
    for (auto& [stamp, t] : byStamp) {
        std::sort(t.stems.begin(), t.stems.end(), [](const TakeFile& a, const TakeFile& b) { return a.label < b.label; });
        t.keep = kept.count(stamp) ? kept[stamp] : false;
        m_takes.push_back(std::move(t));
    }
    std::sort(m_takes.begin(), m_takes.end(), [](const Take& a, const Take& b) { return a.stamp > b.stamp; });   // newest first
}

namespace {
// Moves files to the Recycle Bin (recoverable), never a hard delete.
bool recycle(const std::vector<std::string>& paths) {
    if (paths.empty()) return true;
    std::string list;
    for (const auto& p : paths) { list += p; list.push_back('\0'); }
    list.push_back('\0');
    SHFILEOPSTRUCTA op{};
    op.wFunc = FO_DELETE;
    op.pFrom = list.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT;
    return SHFileOperationA(&op) == 0 && !op.fAnyOperationsAborted;
}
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
std::string prettyStamp(const std::string& s) {   // 20261027_153012 -> 2026-10-27 15:30:12
    if (s.size() < 15) return s;
    return s.substr(0, 4) + "-" + s.substr(4, 2) + "-" + s.substr(6, 2) + " " + s.substr(9, 2) + ":" + s.substr(11, 2) + ":" + s.substr(13, 2);
}
} // namespace

void ControlPanel::drawStudioTransport() {
    const int sr = std::max(1, lepp_get_sample_rate(m_rt));
    const bool recording = lepp_is_recording(m_rt) != 0;
    const long long countIn = lepp_take_frames_until_start(m_rt);
    static double s_takeStartTime = 0.0;

    // ── big record button ────────────────────────────────────────────────
    if (!recording) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.12f, 0.12f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.20f, 0.20f, 1));
        if (ImGui::Button("RECORD", ImVec2(170, 56))) {
            lepp_take_play_stop(m_rt);   // never record over an audition
            m_playingTake.clear();
            if (!lepp_take_start(m_rt, m_recFormat, m_countInBars, m_recordStems ? 1 : 0))
                notifyMismatch(lastError());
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
        const int bpb = std::max(1, lepp_metronome_beats_per_bar(m_rt));
        const double fpb = sr * 60.0 / std::max(20.0f, lepp_metronome_bpm(m_rt));
        const int beatsLeft = std::max(1, (int)std::ceil(countIn / fpb));
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1), "COUNT-IN   %d beat(s) to go", beatsLeft);
        (void)bpb;
        s_takeStartTime = ImGui::GetTime() + countIn / (double)sr;
    } else if (recording) {
        const double t = std::max(0.0, ImGui::GetTime() - s_takeStartTime);
        ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1), "REC   %02d:%05.2f", (int)(t / 60), std::fmod(t, 60.0));
    } else {
        ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.65f, 1), "READY");
        s_takeStartTime = ImGui::GetTime();
    }
    if (recording) ImGui::BeginDisabled();
    ImGui::SetNextItemWidth(120);
    ImGui::Combo("format", &m_recFormat, kFormatNames, IM_ARRAYSIZE(kFormatNames));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    const char* countNames[] = { "no count-in", "1 bar count-in", "2 bars count-in", "4 bars count-in" };
    int ci = m_countInBars == 0 ? 0 : m_countInBars == 1 ? 1 : m_countInBars == 2 ? 2 : 3;
    if (ImGui::Combo("##countin", &ci, countNames, 4)) m_countInBars = ci == 3 ? 4 : ci;
    ImGui::SameLine();
    ImGui::Checkbox("stem per group", &m_recordStems);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Besides the mix, write every engine group to its own WAV\n(after its effects, before its fader) -- e.g. a guitar track and a piano track.");
    if (recording) ImGui::EndDisabled();
    ImGui::EndGroup();

    // ── metronome ────────────────────────────────────────────────────────
    ImGui::SameLine(600);
    ImGui::BeginGroup();
    bool click = lepp_metronome_enabled(m_rt) != 0;
    if (ImGui::Checkbox("Click", &click)) lepp_metronome_set_enabled(m_rt, click ? 1 : 0);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Metronome: you hear it, the recording never contains it.");
    ImGui::SameLine();
    float bpm = lepp_metronome_bpm(m_rt);
    ImGui::SetNextItemWidth(110);
    if (ImGui::DragFloat("BPM", &bpm, 0.25f, 20.0f, 400.0f, "%.1f")) lepp_metronome_set_bpm(m_rt, bpm);
    ImGui::SameLine();
    int bpb = lepp_metronome_beats_per_bar(m_rt);
    ImGui::SetNextItemWidth(80);
    if (ImGui::InputInt("/bar", &bpb, 1)) lepp_metronome_set_beats_per_bar(m_rt, std::clamp(bpb, 1, 16));
    float clickGain = lepp_metronome_gain(m_rt);
    ImGui::SetNextItemWidth(150);
    if (ImGui::SliderFloat("click level", &clickGain, 0.0f, 1.0f, "%.2f")) lepp_metronome_set_gain(m_rt, clickGain);
    ImGui::SameLine();
    const int beat = lepp_metronome_beat(m_rt);
    const int beats = std::max(1, lepp_metronome_beats_per_bar(m_rt));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    for (int b = 0; b < beats; ++b) {
        const bool lit = beat == b;
        const ImU32 col = lit ? (b == 0 ? IM_COL32(255, 90, 60, 255) : IM_COL32(120, 220, 120, 255)) : IM_COL32(60, 60, 68, 255);
        dl->AddCircleFilled(ImVec2(p.x + 8 + b * 20.0f, p.y + 9), 7.0f, col);
    }
    ImGui::Dummy(ImVec2(20.0f * beats, 18));
    ImGui::EndGroup();

    // A take just ended: list it.
    if (m_wasRecording && !recording) refreshTakes();
    m_wasRecording = recording;
}

void ControlPanel::drawStudioTakes() {
    m_takesRefreshTimer -= ImGui::GetIO().DeltaTime;
    if (m_takesRefreshTimer <= 0.0f) { refreshTakes(); m_takesRefreshTimer = 3.0f; }
    const std::string folder = lepp_recording_folder();
    const int sr = std::max(1, lepp_get_sample_rate(m_rt));

    if (ImGui::Button("Keep all")) for (auto& t : m_takes) t.keep = true;
    ImGui::SameLine();
    if (ImGui::Button("Save kept takes to...")) {
        const std::string dest = pickFolder("Copy the kept takes (mix + stems) into this folder");
        if (!dest.empty()) {
            namespace fs = std::filesystem;
            int copied = 0;
            std::error_code ec;
            for (const auto& t : m_takes) {
                if (!t.keep) continue;
                const fs::path dir = fs::path(dest) / ("take_" + t.stamp);
                fs::create_directories(dir, ec);
                if (!t.mixPath.empty() && fs::copy_file(t.mixPath, dir / "mix.wav", fs::copy_options::overwrite_existing, ec)) ++copied;
                for (const auto& s : t.stems)
                    if (fs::copy_file(s.path, dir / (s.label + ".wav"), fs::copy_options::overwrite_existing, ec)) ++copied;
            }
            showNotification(std::to_string(copied) + " file(s) copied to\n" + dest);
        }
    }
    ImGui::SameLine();
    const bool anyUnkept = std::any_of(m_takes.begin(), m_takes.end(), [](const Take& t) { return !t.keep; });
    if (!anyUnkept) ImGui::BeginDisabled();
    if (ImGui::Button("Discard unticked...")) ImGui::OpenPopup("Discard takes?");
    if (!anyUnkept) ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Open folder") && !folder.empty())
        ShellExecuteA(nullptr, "open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) refreshTakes();

    if (ImGui::BeginPopupModal("Discard takes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        int n = 0;
        for (const auto& t : m_takes) n += t.keep ? 0 : 1;
        ImGui::Text("Move %d unticked take(s) (mix and stems) to the Recycle Bin?", n);
        ImGui::TextDisabled("You can restore them from the Recycle Bin.");
        if (ImGui::Button("Discard", ImVec2(120, 0))) {
            std::vector<std::string> files;
            for (const auto& t : m_takes) {
                if (t.keep) continue;
                if (!t.mixPath.empty()) files.push_back(t.mixPath);
                for (const auto& s : t.stems) files.push_back(s.path);
            }
            lepp_take_play_stop(m_rt);
            m_playingTake.clear();
            if (!recycle(files)) notifyMismatch("Some files could not be moved to the Recycle Bin.");
            refreshTakes();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    const bool playing = lepp_take_playing(m_rt) != 0;
    if (!playing) m_playingTake.clear();

    // One listen button per file; the one playing shows stop + a seek bar.
    auto playButton = [&](const std::string& path, const std::string& label) {
        const bool me = playing && m_playingTake == path;
        ImGui::PushID(path.c_str());
        if (ImGui::SmallButton(me ? "stop" : label.c_str())) {
            if (me) { lepp_take_play_stop(m_rt); m_playingTake.clear(); }
            else if (lepp_take_play(m_rt, path.c_str())) m_playingTake = path;
            else notifyMismatch(lastError());
        }
        if (me) {
            ImGui::SameLine();
            const long long len = std::max<long long>(1, lepp_take_play_length(m_rt));
            float frac = (float)lepp_take_play_position(m_rt) / (float)len;
            ImGui::SetNextItemWidth(160);
            if (ImGui::SliderFloat("##seek", &frac, 0.0f, 1.0f, "")) lepp_take_play_seek(m_rt, (long long)(frac * len));
            ImGui::SameLine();
            ImGui::Text("%.1f / %.1f s", lepp_take_play_position(m_rt) / (double)sr, len / (double)sr);
        }
        ImGui::PopID();
    };

    if (ImGui::BeginTable("takes", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY,
                          ImVec2(0, std::max(160.0f, ImGui::GetContentRegionAvail().y - 8)))) {
        ImGui::TableSetupColumn("keep", ImGuiTableColumnFlags_WidthFixed, 44);
        ImGui::TableSetupColumn("take", ImGuiTableColumnFlags_WidthFixed, 170);
        ImGui::TableSetupColumn("length", ImGuiTableColumnFlags_WidthFixed, 60);
        ImGui::TableSetupColumn("listen");
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();
        if (m_takes.empty()) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(1);
            ImGui::TextDisabled("No takes yet.");
        }
        int removeIdx = -1;
        for (int i = 0; i < (int)m_takes.size(); ++i) {
            Take& t = m_takes[(size_t)i];
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Checkbox("##keep", &t.keep);
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(prettyStamp(t.stamp).c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::Text("%d:%02d", (int)t.seconds / 60, (int)t.seconds % 60);
            ImGui::TableSetColumnIndex(3);
            if (!t.mixPath.empty()) { playButton(t.mixPath, "mix"); ImGui::SameLine(); }
            for (const auto& s : t.stems) { playButton(s.path, s.label); ImGui::SameLine(); }
            if (ImGui::SmallButton("delete")) removeIdx = i;
            ImGui::PopID();
        }
        ImGui::EndTable();
        if (removeIdx >= 0) {
            const Take& t = m_takes[(size_t)removeIdx];
            std::vector<std::string> files;
            if (!t.mixPath.empty()) files.push_back(t.mixPath);
            for (const auto& s : t.stems) files.push_back(s.path);
            lepp_take_play_stop(m_rt);
            m_playingTake.clear();
            if (!recycle(files)) notifyMismatch("Could not move the take to the Recycle Bin.");
            refreshTakes();
        }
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
    ImGui::TextDisabled("(tick the keepers, listen to the mix or any stem, save the keepers to a folder)");
    drawStudioTakes();
}
