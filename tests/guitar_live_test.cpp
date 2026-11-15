// guitar_live_test.cpp -- the fretboard input's live keyboard driving GuitarStringEngine.
// Keys go in through handleKeyEvent (what the keyboard hook calls): no real keyboard,
// mouse or screen is touched. Each check reads the engine's state after it rendered.
//
//   guitar_live_test.exe [shot-dir]     shot-dir: also open the input's screen on its Live tab and save it
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "GuitarStringEngine.h"
#include "GuitarFretboardInputHandler.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

static int gFail = 0, gPass = 0;
#define CHECK(c, ...) do { if (c) { ++gPass; std::printf("  ok   "); } else { ++gFail; std::printf("  FAIL "); } std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

static GuitarStringEngine* E;
static void run(double sec) { std::vector<float> b(512 * 2); for (int k = 0; k < (int)(sec * 48000 / 512); ++k) E->renderBuffer(b.data(), 512, 0); }
static double cents(double f, double ref) { return f > 0 ? 1200 * std::log2(f / ref) : -9999; }
static double hz(int s) { return E->view().s[s].hz; }

int main(int argc, char** argv) {
    GuitarStringEngine eng; E = &eng;
    eng.init({ { "sample_rate", "48000" } });
    GuitarFretboardInputHandler in;
    in.init({});
    in.setEventCallback([&](const std::string& n, bool down, std::optional<double> t, const std::any& x) {
        if (down) eng.noteOn(n, 0.8f, 0, t, x); else eng.noteOff(n, 0, x);
    });
    auto key = [&](int vk, bool down) { in.handleKeyEvent(vk, down); run(0.06); };
    auto tap = [&](int vk) { key(vk, true); key(vk, false); };
    const double C4 = 261.63, D4 = 293.66, E4 = 329.63;

    std::printf("[fret keys + pick keys]\n");
    key('5', true); key('L', true);
    CHECK(std::fabs(cents(hz(3), C4)) < 6 && eng.view().s[3].active, "hold 5, pick L: the G sounds C4 (%+.1f cents)", cents(hz(3), C4));
    key('7', true);
    CHECK(std::fabs(cents(hz(3), D4)) < 6, "7 while it rings: hammer-on to D4 (%+.1f cents)", cents(hz(3), D4));
    key('7', false);
    CHECK(std::fabs(cents(hz(3), C4)) < 6 && eng.view().s[3].active, "let 7 go: pull-off back to C4, still ringing (%+.1f cents)", cents(hz(3), C4));
    key(VK_TAB, true); key('9', true); run(0.2);
    CHECK(std::fabs(cents(hz(3), E4)) < 6, "Tab + 9: slides up to E4 (%+.1f cents)", cents(hz(3), E4));
    key('9', false); key(VK_TAB, false);
    key('I', true); run(0.25);
    const double bent = cents(hz(3), C4);
    CHECK(bent > 180 && bent < 220, "I: bends the G a whole step (%+.0f cents)", bent);
    key('I', false); run(0.25);
    CHECK(std::fabs(cents(hz(3), C4)) < 8, "let I go: back down (%+.1f cents)", cents(hz(3), C4));
    key('L', false); key('5', false); run(0.6);
    CHECK(eng.view().s[3].level < 0.05f, "let L go: the note stops (level %.3f)", eng.view().s[3].level);

    std::printf("[bar and triggers]\n");
    key('J', true);
    key(0xBC, true); run(0.8);   // , = bar pull
    const double up = cents(hz(1), 110.0);
    CHECK(up > 100, "hold , : the bar pulls the open A up %.0f cents", up);
    key('W', true); key(VK_LSHIFT, true); key('W', false); key('W', true); run(0.4);   // shift + W: push the A trigger
    const double held = cents(hz(1), 110.0);
    CHECK(held < up - 100, "left Shift + W: the A trigger pushes against the bar (now %+.0f cents)", held);
    key('W', false); key(VK_LSHIFT, false); key(0xBC, false); run(1.5);
    CHECK(std::fabs(cents(hz(1), 110.0)) < 3, "let go of both: back in tune (%+.2f cents)", cents(hz(1), 110.0));
    key('J', false);

    std::printf("[chords, strum, electrics, piano]\n");
    key(VK_RIGHT, true); key(VK_RIGHT, false); key(VK_RIGHT, true); key(VK_RIGHT, false); key(VK_RIGHT, true); key(VK_RIGHT, false);   // hand at fret 3
    key('X', true); key(VK_SPACE, true); run(0.2);
    int on = 0; for (int s = 0; s < 6; ++s) on += eng.view().s[s].active;
    CHECK(on == 6 && std::fabs(cents(hz(0), 98.0)) < 8, "hand at 3, X + Space: a G major barre, all six ring, low E on G2 (%+.1f cents)", cents(hz(0), 98.0));
    key(VK_SPACE, false); key('X', false);
    tap('D'); run(0.1);
    CHECK(eng.view().pickup == 2 && eng.view().sustainOn, "D: the Sus pickup (the sustainer comes on with it)");
    tap('A');
    key(0x70 + 9, true); run(0.2);
    CHECK(eng.view().pianoKeys & (1u << 9), "F10: piano key A held");
    key(0x70 + 9, false);
    const auto st = in.m_livePlay.state();
    CHECK(st.position == 3 && st.last.size() > 0, "the screen's state: hand at %d, last \"%s\"", st.position, st.last.c_str());

    if (argc > 1) {
        const std::string shot = std::string(argv[1]) + "/fret_live.png";
        std::filesystem::remove(shot);
        SetEnvironmentVariableA("LEPP_FXUI_SHOT", shot.c_str());
        key('5', true); key('L', true); key(0xBC, true); key('X', true);   // something lit on the keys
        in.showUI();
        bool ok = false;
        for (int t = 0; t < 150 && !ok; ++t) { run(0.1); std::this_thread::sleep_for(std::chrono::milliseconds(100)); ok = std::filesystem::exists(shot); }
        CHECK(ok, "the input's screen opened on the Live tab and saved %s", shot.c_str());
        in.hideUI();
    }
    std::printf("\n%d passed, %d failed\n", gPass, gFail);
    return gFail ? 1 : 0;
}
