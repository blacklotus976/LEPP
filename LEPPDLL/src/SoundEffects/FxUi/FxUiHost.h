// FxUiHost.h
// DLL side of an effect screen (see FxUiShared.h for why it is a separate
// process). An effect owns one FxUiHost; open() creates the shared block,
// fills the parameter table, starts lepp_fxui.exe next to lepp.dll and runs a
// ~60 Hz service thread that
//   - applies knob moves from the UI (onChange, on the service thread -- the
//     effect takes its own UI mutex and sets its dirty flag, exactly what the
//     old in-process panel did, so process() never blocks),
//   - publishes live values + meters back (tick),
//   - notices the user closing the window (onClosed).
// The audio thread never touches any of this.
#pragma once
#include "FxUiShared.h"
#include <atomic>
#include <functional>
#include <string>
#include <thread>

class FxUiHost {
public:
    struct Callbacks {
        std::function<void(fxui::Shared&)> describe;     // once: fill params[] / paramCount / title
        std::function<void(fxui::Shared&)> tick;         // every tick: live values, meters, curve
        std::function<void(int index, float value)> onChange;
        std::function<void()> onTap;
        std::function<void()> onClosed;                  // the user closed the window
        std::function<void()> onSwitch;                  // the user asked for the classic screen
        std::function<void(const fxui::Cmd&)> onCommand; // a click that is not a knob
    };

    FxUiHost() = default;
    ~FxUiHost() { close(); }
    FxUiHost(const FxUiHost&) = delete;
    FxUiHost& operator=(const FxUiHost&) = delete;

    // screen: "amp" | "eq". False if the exe or the shared block can't be made.
    bool open(const char* screen, Callbacks cb);
    void close();
    bool isOpen() const { return m_running.load(); }

    // Fill one table row (helper for describe()).
    static void setParam(fxui::Param& p, const char* name, const char* label, const char* group,
                         float lo, float hi, float value, fxui::Kind kind = fxui::Kind::Knob,
                         std::initializer_list<const char*> options = {});

private:
    void serviceLoop();

    Callbacks m_cb;
    void* m_mapping = nullptr;         // HANDLE
    void* m_process = nullptr;         // HANDLE
    fxui::Shared* m_shm = nullptr;
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_stop{false};
};
