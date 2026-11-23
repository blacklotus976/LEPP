// MidiInputHandler.h
#pragma once
#include "IInputHandler.h"
#include "FxPanel.h"
#include <array>
#include <mutex>
#include <deque>
#include "RtMidi.h"
#include <atomic>
#include <string>



class MidiInputPanel;   // forward


class MidiInputHandler : public IInputHandler {
public:
    // Constructor and destructor both declared here (not defaulted) so the
    // compiler doesn't try to instantiate unique_ptr<MidiInputPanel>'s deleter
    // in a TU where MidiInputPanel is still incomplete — the constructor needs
    // it too, for the member-unwind path if a later member throws. Both are
    // defined in the .cpp, after MidiInputPanel's full definition.
    MidiInputHandler();
    ~MidiInputHandler() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void start() override;
    void stop() override;
    void setNoteOnCallback(
        std::function<void(int midiNote, bool isDown, int velocity)> cb) override;
    void setBlocked(bool blocked) override;
    void shutdown() override;

    // Custom info: for UI we can return the current port name (or a dict)
    std::any passInfo() const override;

    // ─── IVisualizable ──────────────────────────────────────────────────────
    bool createScreen() override;
    void destroyScreen() override;
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;
    std::array<std::atomic<int>, 128> m_keyLevel{};   // velocity of each key held, for the screen
    std::array<std::atomic<int>, 3>   m_pedals{};
    std::deque<std::string> m_log;                     // last MIDI messages, under m_uiMutex
    bool m_started = false;

    // ─── UI access (thread‑safe) ────────────────────────────────────────────
    int getPortIndex() const;
    void setPortIndex(int port);
    bool getRawMode() const;
    void setRawMode(bool raw);
    static std::vector<std::string> getAvailablePorts();

private:
    static void midiCallback(double deltatime, std::vector<unsigned char>* msg,
                             void* userData);
    RtMidiIn* m_midiIn = nullptr;
    int m_portIndex = -1;
    std::atomic<bool> m_blocked{false};

    std::atomic<bool> m_rawMode{false};   

    std::function<void(int, bool, int)> m_noteCallback;

    // ─── UI members (mutex‑protected) ──────────────────────────────────────
    mutable std::mutex m_uiMutex;
    int m_uiPortIndex = -1;                  // cached for UI

    std::unique_ptr<MidiInputPanel> m_panel;

};