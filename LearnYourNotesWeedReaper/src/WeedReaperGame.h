// WeedReaperGame.h -- Learn Your Notes WeedReaper, as a LEPP game component.
//
// The game has NO input of its own. Everything it knows about what the player
// plays comes from the GraphicsInfo cache:
//   Piano  -> "Note events (SoundFont / LEPPEW)" (or "Notes (any engine)")
//   Guitar -> "Polyphonic notes (soundcard guitar)", which this DLL also
//             provides: it analyses the live guitar signal on the GraphicsInfo
//             worker thread and publishes note events like any other tap.
// Picking an instrument in the game switches that GraphicsInfo selection in
// the host, behind the scenes. Any engine works.
//
// Two threads: the host thread (tick()) talks to LEPP; the window thread
// (WeedReaperUi.cpp / raylib) runs the rules and the graphics. wr::Shared is
// the only thing they share.
#pragma once
#include "IGame.h"
#include "IMusicEngine.h"
#include "Shared.h"
#include <chrono>
#include <thread>
#include <atomic>
#include <mutex>

class IGraphicsInfo;
struct LeppRuntime;

class WeedReaperGame : public IGame {
public:
    WeedReaperGame();
    ~WeedReaperGame() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void shutdown() override;
    const char* name() const override { return "Learn Your Notes WeedReaper"; }
    bool hidesOtherScreens() const override { return true; }

    void setNoteSink(NoteSink sink) override { m_sink = std::move(sink); }
    void setActiveEngine(IMusicEngine*) override {}
    void setGraphicsInfo(IGraphicsInfo* gi) override;
    void tick() override;
    bool isUIVisible() const override { return m_shared.uiAlive.load(); }

    // dev/test hooks (exported as C functions by PluginExport.cpp)
    wr::Shared& shared() { return m_shared; }
    static WeedReaperGame* current();

protected:
    bool createScreen() override;
    void destroyScreen() override;

private:
    void registerComponents();
    void processOutbox();
    void autoSetup();
    std::string desiredGraphicsFor(const std::string& engine) const;
    void prepareGraphicsFor(LeppRuntime* host, const std::string& engine);
    void applyGraphics();
    bool m_setupWanted = true; int m_setupTries = 0; std::chrono::steady_clock::time_point m_lastSetup{};
    void updateStatus();
    void readCache();
    void releaseDueNotes(bool all);

    wr::Shared& m_shared;                        // process-lifetime: the window thread outlives the game object
    NoteSink m_sink;
    IGraphicsInfo* m_gi = nullptr;
    uint64_t m_seq = 0;
    bool m_registered = false;
    std::string m_dllPath, m_dataDir;

    wr::Instrument m_instrument = wr::Instrument::Piano;
    std::string m_override;                      // "" = automatic
    bool m_applyWanted = true;
    std::string m_lastEngine, m_lastDesired;
    std::chrono::steady_clock::time_point m_lastApply{};
    bool m_havePrev = false, m_prevEnabled = false;
    std::string m_prevImpl;

    struct PendingOff { double at; std::string name; };
    std::vector<PendingOff> m_pendingOff;

    // cache decoding -> status
    float  m_scope[96] = {};
    float  m_lastRms = 0; double m_lastLevelT = -100; uint64_t m_noteEvents = 0;
    bool   m_polyActive = false;
    // The GraphicsInfo cache is read on this thread every 2 ms, not once per LEPP Control frame:
    // a note then reaches the game rules ~1 ms after the analyser published it instead of up to 16-33 ms later.
    std::thread m_reader; std::atomic<bool> m_readerRun{false}; std::mutex m_readMx;
    void startReader(); void stopReader();
    double m_quietSince = 0;
};
