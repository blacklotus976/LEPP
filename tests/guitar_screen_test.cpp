// guitar_screen_test.cpp -- opens GuitarStringEngine's 3D screen (lepp_fxui.exe
// "guitar") with the engine really rendering, lets the screen press things
// through its own command path (LEPP_FXUI_DEMO) and save its own screenshot
// (LEPP_FXUI_SHOT). Never touches the real mouse, keyboard or screen.
//
//   guitar_screen_test.exe <out-dir> [view ...]      views: 0 whole .. 6 neck end
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "GuitarStringEngine.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: guitar_screen_test <out-dir> [view ...]\n"); return 2; }
    const std::string out = argv[1];
    std::vector<int> views;
    for (int i = 2; i < argc; ++i) views.push_back(std::atoi(argv[i]));
    if (views.empty()) views = { 0, 1, 3 };
    int fails = 0;
    for (int v : views) {
        GuitarStringEngine eng;
        eng.init({ { "sample_rate", "48000" } });
        std::atomic<bool> run{ true };
        std::thread audio([&] {   // a sound card's worth of blocks
            std::vector<float> buf(512 * 2);
            while (run) { eng.renderBuffer(buf.data(), 512, 0); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        });
        const std::string shot = out + "/guitar_view" + std::to_string(v) + ".png";
        std::filesystem::remove(shot);
        SetEnvironmentVariableA("LEPP_FXUI_SHOT", shot.c_str());
        SetEnvironmentVariableA("LEPP_FXUI_DEMO", "1");
        SetEnvironmentVariableA("LEPP_FXUI_VIEW", std::to_string(v).c_str());
        eng.showUI();
        bool ok = false;
        for (int t = 0; t < 150 && !ok; ++t) { std::this_thread::sleep_for(std::chrono::milliseconds(100)); ok = std::filesystem::exists(shot); }
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const hfloyd::View s = eng.view();
        auto fingers = eng.closedFrets();
        std::printf("view %d: screenshot %s | bridge %+.2f deg, G %.1f Hz (bend %.1f mm), e trigger %+.2f, %zu fingers down, piano keys 0x%x\n",
                    v, ok ? "saved" : "MISSING", s.barDeg, s.s[3].hz, s.s[3].bendMm, s.s[5].trigger, fingers.size(), s.pianoKeys);
        for (const auto& f : fingers)
            std::printf("    string %d finger %d at %.1f mm (fret %.2f)%s\n", f.string, f.finger, f.mm, f.fret, f.sounding ? ", sounding" : "");
        if (!ok || s.barDeg < 1.f || s.s[3].bendMm < 5.f || fingers.size() != 4 || !(s.pianoKeys & 0x10)) ++fails;
        eng.hideUI();
        run = false; audio.join();
        eng.shutdown();
    }
    std::printf(fails ? "%d view(s) FAILED\n" : "all views ok\n", fails);
    return fails ? 1 : 0;
}
