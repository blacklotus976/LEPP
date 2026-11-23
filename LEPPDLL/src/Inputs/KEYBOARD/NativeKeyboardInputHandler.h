// NativeKeyboardInputHandler.h
#pragma once
#include "IInputHandler.h"
#include "FxPanel.h"
#include <array>
#include <atomic>
#include <functional>
#include <unordered_map>
#include <unordered_set>        // <-- ADD THIS
#include <Windows.h>


class NativeKeyboardPanel;   // forward


class NativeKeyboardInputHandler : public IInputHandler {
public:
    // Constructor and destructor both declared here (not defaulted) so the
    // compiler doesn't try to instantiate unique_ptr<NativeKeyboardPanel>'s
    // deleter in a TU where NativeKeyboardPanel is still incomplete — the
    // constructor needs it too, for the member-unwind path if a later member
    // throws. Both are defined in the .cpp, after the panel's full definition.
    NativeKeyboardInputHandler();
    ~NativeKeyboardInputHandler() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void start() override;
    void stop() override;
    void setNoteOnCallback(
        std::function<void(int midiNote, bool isDown, int velocity)> cb) override;
    void setBlocked(bool blocked) override;
    void shutdown() override;
    std::any passInfo() const override;

    // isUIVisible() is provided by IVisualizable – we don't need to override it.

    // ─── UI access (thread‑safe) ────────────────────────────────────────────
    const std::map<std::string, std::string>& getKeyMapping() const;
    void updateKeyMapping(const std::map<std::string, std::string>& newMap);



private:
    void buildVkMap(const std::map<std::string, std::string>& keyToNote);

    std::atomic<bool> running{false};
    std::atomic<bool> blocked{false};
    HHOOK m_hook = nullptr;
    std::function<void(int, bool, int)> noteCallback;
    std::unordered_map<int, int> vkToNote;   // VK -> note/pedal ID
    std::unordered_set<DWORD> m_pressedKeys; // <-- ADD THIS



    // ─── IVisualizable ──────────────────────────────────────────────────────────
    bool createScreen() override;
    void destroyScreen() override;
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;
    std::array<std::atomic<int>, 256> m_capDown{};   // keys held, for the screen
    std::array<std::atomic<int>, 256> m_capNote{};   // what each key plays (-999 = nothing)

    // ─── UI members (mutex‑protected) ──────────────────────────────────────
    mutable std::mutex m_mapMutex;
    std::map<std::string, std::string> m_keyMapping;   // key name -> note name

    std::unique_ptr<NativeKeyboardPanel> m_panel;

    friend LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam,
                                                  LPARAM lParam);


    
};