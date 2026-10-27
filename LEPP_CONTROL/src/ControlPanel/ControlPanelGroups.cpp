// ControlPanelGroups.cpp -- ENGINE GROUPS: several engines playing at once.
//
// Group 1 is the main engine + input picked in the rows above (e.g. the
// guitar through the sound card). "+ Add engine group" puts another engine
// next to it (e.g. a piano on the MIDI keyboard) with:
//   * its own input -- an input can feed only one group, so inputs already in
//     use are greyed out in the list;
//   * its own effect chain ("FX" edits it in the SOUND EFFECT CHAIN box);
//   * a mixer strip: level, pan, mute, solo, meter;
//   * its engine's own channels listed (and mutable) under it.
// Everything is a lepp_group_* call (lepp_sdk.h).
#define NOMINMAX
#include "ControlPanel.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace {
std::vector<std::string> names(size_t (*count)(void), const char* (*name)(size_t)) {
    std::vector<std::string> out;
    for (size_t i = 0, n = count(); i < n; ++i) out.emplace_back(name(i));
    return out;
}

// Horizontal peak meter, dB-scaled (-60..0 dBFS), green/yellow/red.
void meter(float peak, float width, float height) {
    const float db = peak > 1e-6f ? 20.0f * std::log10(peak) : -120.0f;
    const float t = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    dl->AddRectFilled(p0, ImVec2(p0.x + width, p0.y + height), IM_COL32(25, 25, 30, 255), 2.0f);
    const ImU32 col = db > -1.0f ? IM_COL32(230, 60, 50, 255) : db > -12.0f ? IM_COL32(230, 200, 60, 255) : IM_COL32(70, 200, 90, 255);
    if (t > 0.0f) dl->AddRectFilled(p0, ImVec2(p0.x + width * t, p0.y + height), col, 2.0f);
    ImGui::Dummy(ImVec2(width, height));
}
} // namespace

std::string ControlPanel::groupLabel(int id) {
    if (id == 0) return "Group 1 (main): " + m_musicEngineName;
    for (int i = 0, n = lepp_group_count(m_rt); i < n; ++i)
        if (lepp_group_id(m_rt, i) == id)
            return "Group " + std::to_string(i + 2) + ": " + std::string(lepp_group_engine(m_rt, id));
    return "Group ?";
}

void ControlPanel::drawMixerStrip(int id, bool compact) {
    ImGui::PushID(id + 1000);
    float gain = lepp_group_gain(m_rt, id);
    float db = gain > 1e-4f ? 20.0f * std::log10(gain) : -60.0f;
    ImGui::SetNextItemWidth(compact ? 120.0f : 160.0f);
    if (ImGui::SliderFloat("##level", &db, -60.0f, 6.0f, db <= -59.9f ? "-inf dB" : "%.1f dB"))
        lepp_group_set_gain(m_rt, id, db <= -59.9f ? 0.0f : std::pow(10.0f, db / 20.0f));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Level (double-click a slider to type)");
    ImGui::SameLine();
    float pan = lepp_group_pan(m_rt, id);
    ImGui::SetNextItemWidth(compact ? 70.0f : 90.0f);
    if (ImGui::SliderFloat("##pan", &pan, -1.0f, 1.0f, std::fabs(pan) < 0.01f ? "C" : pan < 0 ? "L %.2f" : "R %.2f"))
        lepp_group_set_pan(m_rt, id, std::fabs(pan) < 0.02f ? 0.0f : pan);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) lepp_group_set_pan(m_rt, id, 0.0f);
    ImGui::SameLine();
    const bool muted = lepp_group_mute(m_rt, id) != 0;
    ImGui::PushStyleColor(ImGuiCol_Button, muted ? ImVec4(0.75f, 0.35f, 0.1f, 1) : ImVec4(0.25f, 0.25f, 0.3f, 1));
    if (ImGui::Button("M", ImVec2(24, 0))) lepp_group_set_mute(m_rt, id, muted ? 0 : 1);
    ImGui::PopStyleColor();
    ImGui::SameLine();
    const bool solo = lepp_group_solo(m_rt, id) != 0;
    ImGui::PushStyleColor(ImGuiCol_Button, solo ? ImVec4(0.85f, 0.75f, 0.1f, 1) : ImVec4(0.25f, 0.25f, 0.3f, 1));
    if (ImGui::Button("S", ImVec2(24, 0))) lepp_group_set_solo(m_rt, id, solo ? 0 : 1);
    ImGui::PopStyleColor();
    ImGui::SameLine();
    const float pl = lepp_group_peak(m_rt, id, 0), pr = lepp_group_peak(m_rt, id, 1);
    ImGui::BeginGroup();
    meter(pl, compact ? 110.0f : 160.0f, 7.0f);
    meter(pr, compact ? 110.0f : 160.0f, 7.0f);
    ImGui::EndGroup();
    ImGui::PopID();
}

void ControlPanel::drawEngineGroups() {
    ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "ENGINE GROUPS");
    ImGui::SameLine();
    ImGui::TextDisabled("(engines playing together -- each with its own input, effects and level)");
    ImGui::Separator();

    std::vector<std::string> engines = names(lepp_music_engine_count, lepp_music_engine_name);
    std::vector<std::string> inputs  = names(lepp_input_mode_count, lepp_input_mode_name);
    if (std::find(inputs.begin(), inputs.end(), "None") == inputs.end()) inputs.insert(inputs.begin(), "None");

    // Input dropdown that greys out inputs another group already uses.
    auto inputCombo = [&](const char* id, int groupId, const std::string& current, std::string& picked) {
        bool changed = false;
        ImGui::SetNextItemWidth(200);
        if (ImGui::BeginCombo(id, current.c_str())) {
            for (const auto& in : inputs) {
                const int owner = lepp_group_input_owner(m_rt, in.c_str());
                const bool usedElsewhere = in != "None" && owner >= 0 && owner != groupId;
                std::string label = in;
                if (usedElsewhere) label += "  (used by " + groupLabel(owner) + ")";
                if (usedElsewhere) ImGui::BeginDisabled();
                if (ImGui::Selectable(label.c_str(), current == in)) { picked = in; changed = true; }
                if (usedElsewhere) ImGui::EndDisabled();
            }
            ImGui::EndCombo();
        }
        return changed;
    };

    auto subChannels = [&](int id) {
        const int channels = lepp_group_channel_count(m_rt, id);
        if (channels <= 1) return;
        bool& open = m_showSubChannels[id];
        ImGui::SameLine();
        if (ImGui::SmallButton(open ? "channels ^" : "channels v")) open = !open;
        if (!open) return;
        auto& mutedState = m_channelMuted[id];
        mutedState.resize((size_t)channels, false);
        ImGui::Indent(28.0f);
        for (int c = 0; c < channels; ++c) {
            ImGui::PushID(c);
            bool on = !mutedState[(size_t)c];
            if (ImGui::Checkbox(("ch " + std::to_string(c + 1)).c_str(), &on)) {
                mutedState[(size_t)c] = !on;
                lepp_group_set_channel_muted(m_rt, id, c, on ? 0 : 1);
            }
            ImGui::PopID();
            if ((c + 1) % 8 != 0 && c + 1 < channels) ImGui::SameLine();
        }
        ImGui::Unindent(28.0f);
    };

    // ── Group 1: the main engine (its engine/input are the rows above) ───
    ImGui::PushID("group0");
    ImGui::TextColored(m_chainGroup == 0 ? ImVec4(1, 0.85f, 0.4f, 1) : ImVec4(0.85f, 0.85f, 0.9f, 1), "1");
    ImGui::SameLine(30);
    ImGui::Text("%-22s  in: %s", m_musicEngineName.c_str(), m_inputModeName.c_str());
    ImGui::SameLine(390);
    if (ImGui::SmallButton(m_chainGroup == 0 ? "FX *" : "FX")) m_chainGroup = 0;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Edit this group's effect chain below");
    ImGui::SameLine(440);
    drawMixerStrip(0, true);
    subChannels(0);
    ImGui::PopID();

    // ── Extra groups ─────────────────────────────────────────────────────
    int removeId = 0;
    for (int i = 0, n = lepp_group_count(m_rt); i < n; ++i) {
        const int id = lepp_group_id(m_rt, i);
        ImGui::PushID(id);
        ImGui::TextColored(m_chainGroup == id ? ImVec4(1, 0.85f, 0.4f, 1) : ImVec4(0.85f, 0.85f, 0.9f, 1), "%d", i + 2);
        ImGui::SameLine(30);
        const std::string engine = lepp_group_engine(m_rt, id);
        ImGui::SetNextItemWidth(150);
        if (ImGui::BeginCombo("##engine", engine.c_str())) {
            for (const auto& e : engines)
                if (ImGui::Selectable(e.c_str(), e == engine) && e != engine)
                    if (!lepp_group_set_engine(m_rt, id, e.c_str())) notifyMismatch(lastError());
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        const bool engShown = lepp_group_engine_ui(m_rt, id, LEPP_UI_QUERY) == 1;
        if (ImGui::SmallButton(engShown ? "hide##e" : "show##e")) lepp_group_engine_ui(m_rt, id, LEPP_UI_TOGGLE);
        ImGui::SameLine(250);
        std::string picked;
        const std::string input = lepp_group_input(m_rt, id);
        if (inputCombo("##input", id, input.empty() ? "None" : input, picked))
            if (!lepp_group_set_input(m_rt, id, picked.c_str())) notifyMismatch(lastError());
        ImGui::SameLine(390);
        if (ImGui::SmallButton(m_chainGroup == id ? "FX *" : "FX")) m_chainGroup = id;
        ImGui::SameLine(440);
        drawMixerStrip(id, true);
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) removeId = id;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove this group (its engine, input and effects)");
        subChannels(id);
        ImGui::PopID();
    }
    if (removeId) {
        lepp_group_remove(m_rt, removeId);
        m_chains.erase(removeId);           // its effects died with the group
        m_channelMuted.erase(removeId);
        if (m_chainGroup == removeId) m_chainGroup = 0;
    }

    // ── + Add ────────────────────────────────────────────────────────────
    ImGui::Spacing();
    ImGui::SetNextItemWidth(170);
    if (ImGui::BeginCombo("##newEngine", m_newGroupEngine.c_str())) {
        for (const auto& e : engines) if (ImGui::Selectable(e.c_str(), e == m_newGroupEngine)) m_newGroupEngine = e;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    std::string picked;
    if (inputCombo("##newInput", -2, m_newGroupInput, picked)) m_newGroupInput = picked;
    ImGui::SameLine();
    if (ImGui::Button("+ Add engine group")) {
        const int id = lepp_group_add(m_rt, m_newGroupEngine.c_str(), m_newGroupInput.c_str());
        if (!id) notifyMismatch(lastError());
        else { showNotification("Added " + groupLabel(id)); m_newGroupInput = "None"; }
    }
    ImGui::Spacing();
    ImGui::Spacing();
}
