#include "MidiUtilizationGame.h"
#include "IChannel.h"
#include "GMInstrumentNames.h"
#include "imgui.h"
#include <algorithm>
#include <cstdio>

// Same "note_" prefix convention as every other note name in this codebase
// (see MidiEditorGame.cpp's pitchName() for the full explanation) — without
// it, SoundFontEngine's validNotes filter silently rejects every note.
static const char* midiPitchName(int pitch) {
    static const char* n[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    static char buf[16];
    std::snprintf(buf, sizeof(buf), "note_%s%d", n[((pitch % 12) + 12) % 12], pitch / 12 - 1);
    return buf;
}

class MidiUtilizationGame::Panel : public ImGuiPanel {
public:
    explicit Panel(MidiUtilizationGame* owner) : m_owner(owner) {}

protected:
    void onFrame(ImGuiIO&, int, int) override {
        ImGui::Text("MIDI Utilization");
        ImGui::TextDisabled("Foundation pass: manual keyboard + channel/preset select. Note-grid editor is later work.");
        ImGui::Separator();

        drawChannelAndPreset();
        ImGui::Separator();
        drawKeyboard();
    }

private:
    void drawChannelAndPreset() {
        IMusicEngine* engine = m_owner->m_engine;
        auto* channel = engine ? dynamic_cast<IChannel*>(engine) : nullptr;

        ImGui::Text("Channel:");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        ImGui::InputInt("##channel", &m_owner->m_selectedChannel);
        m_owner->m_selectedChannel = std::clamp(m_owner->m_selectedChannel, 0, 15);

        if (!channel) {
            ImGui::TextDisabled("(no engine attached yet)");
            return;
        }

        int preset = channel->getChannelPreset(m_owner->m_selectedChannel);
        const char* presetName = (preset >= 0 && preset < 128) ? kGMInstrumentNames[preset] : "Unknown";

        ImGui::SameLine();
        ImGui::Text("Preset:");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(260);
        if (ImGui::BeginCombo("##preset", presetName)) {
            for (int p = 0; p < 128; ++p) {
                bool selected = (p == preset);
                if (ImGui::Selectable(kGMInstrumentNames[p], selected)) {
                    channel->setChannelPreset(m_owner->m_selectedChannel, p);
                }
            }
            ImGui::EndCombo();
        }

        bool muted = channel->getChannelMute(m_owner->m_selectedChannel);
        if (ImGui::Checkbox("Mute this channel", &muted)) {
            channel->setChannelMute(m_owner->m_selectedChannel, muted);
        }
    }

    void drawKeyboard() {
        // Two octaves, C3..B4 — enough for a manual-input foundation pass.
        // White keys as a row of buttons; black keys overlaid isn't built
        // yet (foundation pass — see the header comment on scope).
        static const int whitePitches[] = {48,50,52,53,55,57,59, 60,62,64,65,67,69,71};
        ImGui::Text("Manual input (click and hold):");
        for (int i = 0; i < (int)(sizeof(whitePitches) / sizeof(int)); ++i) {
            int pitch = whitePitches[i];
            if (i > 0) ImGui::SameLine();
            ImGui::PushID(pitch);
            ImGui::Button(midiPitchName(pitch), ImVec2(48, 100));
            if (ImGui::IsItemActivated()) m_owner->manualNoteOn(pitch);
            if (ImGui::IsItemDeactivated()) m_owner->manualNoteOff(pitch);
            ImGui::PopID();
        }
    }

    MidiUtilizationGame* m_owner;
};

MidiUtilizationGame::MidiUtilizationGame() {}
MidiUtilizationGame::~MidiUtilizationGame() { shutdown(); }

bool MidiUtilizationGame::init(const std::map<std::string, std::string>&) {
    return true;
}

void MidiUtilizationGame::shutdown() {
    destroyScreen();
}

bool MidiUtilizationGame::createScreen() {
    if (!m_panel) m_panel = std::make_unique<Panel>(this);
    m_panel->start("MIDI Utilization", 760, 320);
    return true;
}

void MidiUtilizationGame::destroyScreen() {
    if (m_panel) m_panel->stop();
}

void MidiUtilizationGame::manualNoteOn(int midiPitch) {
    if (!m_engine || midiPitch < 0 || midiPitch > 127 || m_keyDown[midiPitch]) return;
    m_keyDown[midiPitch] = true;
    m_engine->noteOn(midiPitchName(midiPitch), 0.85f, m_selectedChannel, std::nullopt, {});
}

void MidiUtilizationGame::manualNoteOff(int midiPitch) {
    if (!m_engine || midiPitch < 0 || midiPitch > 127 || !m_keyDown[midiPitch]) return;
    m_keyDown[midiPitch] = false;
    m_engine->noteOff(midiPitchName(midiPitch), m_selectedChannel, {});
}
