// Shared.h -- the contract between the game's two threads.
//
//   host thread  (IGame::tick, called once per LEPP Control frame): reads the
//                GraphicsInfo cache, talks to the LEPP runtime
//   UI thread    (raylib window): rules, drawing, own audio
//
// Plain data + one mutex. No LEPP and no raylib types, so each side can be
// compiled without the other's headers.
#pragma once
#include "GameLogic.h"
#include "Theory.h"
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace wr {

struct HostStatus {
    std::string inputName;                       // the INPUT MODE currently selected ("" / "None" = none)
    std::string engineName;                      // the IMUSICENGINE currently selected in LEPP Control
    std::string graphicsImpl;                    // the GraphicsInfo implementation currently active
    bool   graphicsOn = false;
    bool   attached = false;                     // a GraphicsInfo cache is currently attached to the game
    bool   engineCanPlay = true;                 // false for IdentityForwardEngine (no notes, only audio)
    std::vector<std::string> graphicsChoices;    // everything lepp_graphics_info_impl_name() lists
    float  scope[96] = {};                       // decimated live waveform (guitar)
    float  inputRms = 0;                         // guitar signal level, from the detector
    double lastLevelT = -100;                    // steady time of the last level report
    uint64_t noteEvents = 0;                     // note events received so far
    std::string hint;                            // "No guitar signal - set INPUT MODE to ..." etc.
    bool   hostAlive = false;                    // lepp_game_host() reachable
};

struct UiRequest {
    enum Type { SetInstrument, PlayNotes, StopNotes, SetGraphicsOverride, SetSensitivity, SetEngine } type = PlayNotes;
    Instrument instrument = Instrument::Piano;
    std::vector<int> midi;
    double dur = 0.4;
    std::string text;                            // SetGraphicsOverride: "" = automatic
    float  value = 0;                            // SetSensitivity
};

struct Shared {
    std::mutex m;
    std::vector<HeardNote> inbox;                // host -> UI (cache events, steady-clock seconds)
    HostStatus status;                           // host -> UI
    std::vector<UiRequest> outbox;               // UI -> host
    std::atomic<bool> uiAlive{false};            // window visible
    std::atomic<bool> wantOpen{false};           // host asks the window to be shown
    std::atomic<bool> parked{true};              // window hidden, thread idle
    std::atomic<bool> quit{false};
    std::string dataDir;                         // folder of the DLL: where settings / high scores are saved
    std::string screenshotPath;                  // when set (dev/test), the UI saves one screenshot and clears it
    std::atomic<bool> hasScreenshotRequest{false};
    std::atomic<int>  autoStartMode{-1};         // dev/test: skip the menu and start this Mode
    std::atomic<int>  autoStartInstrument{-1};   // dev/test: ... on this instrument (-1 = keep saved)
    // dev/test read-outs, refreshed by the UI every frame
    std::atomic<float> dbgFrameMs{0};          // dev/test: smoothed wall time per frame
    std::atomic<int>  dbgPhase{0}, dbgSuccess{0}, dbgFail{0}, dbgBpm{0}, dbgStep{0};
};

// Runs the game window; returns when it is closed or sh.quit is set. UI thread.
void runUi(Shared& sh);

// Process-wide knobs the GraphicsInfo worker reads (set by the UI via the host thread).
} // namespace wr
