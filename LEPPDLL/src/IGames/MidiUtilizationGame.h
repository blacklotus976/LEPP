// MidiUtilizationGame.h
// Foundation for the "MidiUtilization" IGame: a MIDI player/editor with
// manual key input, a graphical note-editing screen, auto-selected
// SoundFontEngine (General MIDI), and all 16 GM channels/presets exposed as
// distinct virtual instruments — SoundFontEngine already has real per-channel
// preset switching (see Engines/SoundFont/SoundFontEngine.h's
// setChannelPreset/getChannelPreset), this game is the UI built on top of it.
//
// SCOPE OF THIS PASS (foundation, not the finished editor): a real screen
// with a clickable on-screen keyboard (manual input, wired to a live engine)
// and a channel/preset selector for all 16 GM channels. The graphical
// piano-roll note grid (add/select/edit notes, playback) is NOT built yet —
// that's the larger remaining piece flagged in [[lepp_daw_control_panel_plan]].
//
// This game never constructs its own engine/API — same rule as every other
// component in this codebase: the host (control panel) is responsible for
// booting whatever defaultMusicEngine() asks for and handing this game a
// live IMusicEngine* via setActiveEngine().
#pragma once
#include "IGame.h"
#include "IMusicEngine.h"
#include "ImGuiPanel.h"
#include <memory>
#include <string>
#include <array>

class MidiUtilizationGame : public IGame {
public:
    MidiUtilizationGame();
    ~MidiUtilizationGame() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void shutdown() override;
    const char* name() const override { return "MIDI Utilization"; }
    std::string defaultMusicEngine() const override { return "SoundFontEngine"; }

    // The host wires this once it's booted the engine this game asked for.
    // Not owned — lifetime is the host's responsibility, same as everywhere
    // else a raw IMusicEngine* is handed around in this codebase.
    void setActiveEngine(IMusicEngine* engine) { m_engine = engine; }

protected:
    bool createScreen() override;
    void destroyScreen() override;

private:
    class Panel; // ImGuiPanel-derived; defined in the .cpp
    std::unique_ptr<Panel> m_panel;

    IMusicEngine* m_engine = nullptr;
    int m_selectedChannel = 0;
    std::array<bool, 128> m_keyDown{};

    void manualNoteOn(int midiPitch);
    void manualNoteOff(int midiPitch);
};
