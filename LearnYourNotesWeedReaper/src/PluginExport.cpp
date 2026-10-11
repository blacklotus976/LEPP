// PluginExport.cpp -- announces this DLL as a LEPP component DLL (lepp_plugin.h).
//
// Three components:
//   GAME           "Learn Your Notes WeedReaper"
//   GRAPHICS_INFO  "Polyphonic notes (soundcard guitar)"
//   GRAPHICS_INFO  "Notes (any engine)"
// The game registers the two GraphicsInfo components with the host itself
// the first time it ticks, so picking the DLL on the GAME row is all a user does.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "IGame.h"
#include "IGraphicsInfo.h"
#include "lepp_plugin.h"
#include "WeedReaperGame.h"
#include "PolyNotesTap.h"

LEPP_PLUGIN_EXPORTS(
    LEPP_GAME("Learn Your Notes WeedReaper", WeedReaperGame),
    LEPP_GRAPHICS_INFO("Polyphonic notes (soundcard guitar)", wr::PolyNotesTap),
    LEPP_GRAPHICS_INFO("Notes (any engine)", wr::AnyNotesTap))

// ── dev / test hooks (C linkage, used by the test harness; harmless otherwise) ──
// They act on the game instance that currently exists in this process.
extern "C" __declspec(dllexport) void weedreaper_debug_screenshot(const char* path) {
    WeedReaperGame* g = WeedReaperGame::current();
    if (!g || !path) return;
    { std::lock_guard<std::mutex> lk(g->shared().m); g->shared().screenshotPath = path; }
    g->shared().hasScreenshotRequest = true;
}
extern "C" __declspec(dllexport) void weedreaper_debug_autostart(int mode, int instrument) {
    if (WeedReaperGame* g = WeedReaperGame::current()) { g->shared().autoStartInstrument = instrument; g->shared().autoStartMode = mode; }
}
extern "C" __declspec(dllexport) void weedreaper_debug_state(int* phase, int* successes, int* fails, int* bpm, int* step) {
    WeedReaperGame* g = WeedReaperGame::current();
    if (!g) return;
    if (phase) *phase = g->shared().dbgPhase.load();
    if (successes) *successes = g->shared().dbgSuccess.load();
    if (fails) *fails = g->shared().dbgFail.load();
    if (bpm) *bpm = g->shared().dbgBpm.load();
    if (step) *step = g->shared().dbgStep.load();
}
extern "C" __declspec(dllexport) int weedreaper_debug_window_open(void) {
    WeedReaperGame* g = WeedReaperGame::current();
    return g && g->shared().uiAlive.load() ? 1 : 0;
}

extern "C" __declspec(dllexport) float weedreaper_debug_frame_ms(void) {
    WeedReaperGame* g = WeedReaperGame::current();
    return g ? g->shared().dbgFrameMs.load() : -1.f;
}
