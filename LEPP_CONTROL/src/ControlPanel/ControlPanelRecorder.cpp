// ControlPanelRecorder.cpp -- the Recording screen.
//
// One window, opened by START RECORDING at the end of the panel:
//   * the looper: one big button cycling record -> play -> overdub -> play,
//     plus stop / undo / redo / clear and the loop level;
//   * the loop's waveform, drawn from the DLL's peak pyramid (never from the
//     audio itself), one colour per layer, with the playhead;
//   * the session WAV: everything you hear, loop included, in the chosen
//     format, written by the engine's writer thread;
//   * the footswitch pedal, which presses the looper button directly from its
//     capture thread (the UI frame rate never enters the timing).
// Everything here is a lepp_* call: this file is also the example of how an
// app drives the looper through the C ABI.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include "ControlPanel.h"
#include "imgui.h"
#include <algorithm>
#include <cstdio>
#include <ctime>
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

void ControlPanel::drawRecorderWindow() {
    if (!m_showRecorder) return;
    ImGui::SetNextWindowSize(ImVec2(920, 600), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Recording", &m_showRecorder, ImGuiWindowFlags_NoCollapse)) { ImGui::End(); return; }

    const int sr = std::max(1, lepp_get_sample_rate(m_rt));
    const int state = lepp_looper_state(m_rt);
    const long long len = lepp_looper_length(m_rt);
    const long long pos = lepp_looper_position(m_rt);

    // ── status ───────────────────────────────────────────────────────────
    ImGui::TextColored(stateColor(state), "%s", stateName(state));
    ImGui::SameLine(160);
    if (len > 0) ImGui::Text("loop %.3f s   at %.2f s   layers %d   redo %d   %d Hz",
                             (double)len / sr, (double)pos / sr, lepp_looper_layers(m_rt), lepp_looper_redo_count(m_rt), sr);
    else         ImGui::Text("take %.2f s   %d Hz", state == LEPP_LOOPER_RECORDING ? (double)pos / sr : 0.0, sr);

    // ── waveform ─────────────────────────────────────────────────────────
    drawRecorderWaveform(170.0f);
    ImGui::Spacing();

    // ── transport ────────────────────────────────────────────────────────
    ImGui::PushStyleColor(ImGuiCol_Button, stateColor(state == LEPP_LOOPER_EMPTY ? LEPP_LOOPER_RECORDING
                                                     : state == LEPP_LOOPER_PLAYING ? LEPP_LOOPER_OVERDUBBING
                                                     : LEPP_LOOPER_PLAYING));
    if (ImGui::Button(pressLabel(state), ImVec2(260, 56))) lepp_looper_press(m_rt);
    ImGui::PopStyleColor();
    ImGui::SameLine();
    const bool hasLoop = len > 0;
    if (!hasLoop && state != LEPP_LOOPER_RECORDING) ImGui::BeginDisabled();
    if (ImGui::Button(state == LEPP_LOOPER_STOPPED ? "PLAY FROM TOP" : (state == LEPP_LOOPER_RECORDING ? "CANCEL TAKE" : "STOP"), ImVec2(130, 56)))
        lepp_looper_stop(m_rt);
    if (!hasLoop && state != LEPP_LOOPER_RECORDING) ImGui::EndDisabled();
    ImGui::SameLine();
    const bool dubbing = state == LEPP_LOOPER_OVERDUBBING;
    if (dubbing || lepp_looper_layers(m_rt) <= 1) ImGui::BeginDisabled();
    if (ImGui::Button("UNDO", ImVec2(90, 56))) lepp_looper_undo(m_rt);
    if (dubbing || lepp_looper_layers(m_rt) <= 1) ImGui::EndDisabled();
    ImGui::SameLine();
    if (dubbing || lepp_looper_redo_count(m_rt) <= 0) ImGui::BeginDisabled();
    if (ImGui::Button("REDO", ImVec2(90, 56))) lepp_looper_redo(m_rt);
    if (dubbing || lepp_looper_redo_count(m_rt) <= 0) ImGui::EndDisabled();
    ImGui::SameLine();
    if (state == LEPP_LOOPER_EMPTY) ImGui::BeginDisabled();
    if (ImGui::Button("CLEAR", ImVec2(90, 56))) lepp_looper_clear(m_rt);
    if (state == LEPP_LOOPER_EMPTY) ImGui::EndDisabled();

    float gain = lepp_looper_gain(m_rt);
    ImGui::SetNextItemWidth(260);
    if (ImGui::SliderFloat("loop level", &gain, 0.0f, 2.0f, "%.2f")) lepp_looper_set_gain(m_rt, gain);
    ImGui::SameLine(420);
    ImGui::SetNextItemWidth(120);
    if (ImGui::InputInt("press latency (frames, -1 = auto)", &m_recLatency)) {
        m_recLatency = std::max(-1, m_recLatency);
        lepp_looper_set_latency(m_rt, m_recLatency);
    }
    ImGui::Spacing();
    ImGui::Separator();

    // ── session WAV + export ─────────────────────────────────────────────
    ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "SESSION WAV");
    ImGui::TextDisabled("Everything you hear, loop included, plus a sample-accurate note log. Written off the audio thread.");
    const bool recording = lepp_is_recording(m_rt) != 0;
    ImGui::SetNextItemWidth(150);
    if (recording) ImGui::BeginDisabled();
    ImGui::Combo("format", &m_recFormat, kFormatNames, IM_ARRAYSIZE(kFormatNames));
    if (recording) ImGui::EndDisabled();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("64-bit float is the largest sample format a WAV can hold.\nThe engine runs in 32-bit float, so 32-bit float is already bit-exact;\n64-bit just widens it for tools that ask for it.");
    ImGui::SameLine();
    const std::string folder = lepp_recording_folder();
    if (recording) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.15f, 0.15f, 1.0f));
        if (ImGui::Button("STOP + SAVE WAV", ImVec2(170, 0))) {
            lepp_stop_recording(m_rt);
            showNotification("Session saved to:\n" + folder);
        }
        ImGui::PopStyleColor();
    } else if (ImGui::Button("RECORD SESSION WAV", ImVec2(170, 0))) {
        if (!lepp_start_recording_format(m_rt, m_recFormat)) notifyMismatch("Could not start the session WAV.");
    }
    ImGui::SameLine();
    if (!hasLoop) ImGui::BeginDisabled();
    if (ImGui::Button("EXPORT LOOP WAV", ImVec2(160, 0))) {
        const std::string path = folder + timestamp() + "_loop.wav";
        if (lepp_looper_export(m_rt, path.c_str(), m_recFormat)) showNotification("Loop exported:\n" + path);
        else notifyMismatch(lastError());
    }
    if (!hasLoop) ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("OPEN FOLDER") && !folder.empty())
        ShellExecuteA(nullptr, "open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);

    ImGui::Spacing();
    ImGui::Separator();
    drawRecorderPedal();
    ImGui::End();
}
