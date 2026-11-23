// StudioMain.cpp -- LEPP Studio (LEPP_Studio.exe): the raylib edition of
// LEPP Control. Same lepp.dll, same C API; LEPP_ControlPanel.exe (ImGui)
// stays as it is.
#include "raylib.h"
#include "Ui.h"
#include "StudioApp.h"
#include "WinOs.h"
#include "lepp_sdk.h"
#include <iostream>
#include <string>
#include <cstdlib>

int main() {
    if (!os::cpuSupported()) {   // before anything built for AVX2 runs
        os::fatalBox("LEPP needs a processor with AVX2 (Intel 2013 or newer, AMD Ryzen).\nThis computer's processor is older, so LEPP cannot run here.");
        return 1;
    }
    std::cout << "--- LEPP Studio ---" << std::endl;
    const std::string dir = os::exeDir();
    if (!os::ensureEngineDll(dir)) {
        std::cerr << "[LEPP Studio] no engine DLL selected -- exiting." << std::endl;
        return 1;
    }
    // config.json sits three folders up from build\Release (the repo root),
    // or next to the exe in a deployed copy.
    std::string root = dir;
    for (int i = 0; i < 2; ++i) root = root.substr(0, root.find_last_of("\\/"));
    if (!lepp_load_configuration((root + "\\config.json").c_str()) && !lepp_load_configuration((dir + "\\config.json").c_str()))
        std::cout << "[!] config.json not found -- built-in defaults." << std::endl;

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT | FLAG_WINDOW_HIGHDPI);
    InitWindow(1560, 940, "LEPP Studio");
    SetWindowMinSize(1180, 720);
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);
    ui::init();
    {
        StudioApp app;   // destroyed (engine, streams, screens) before the window goes
        const char* shots = std::getenv("LEPP_STUDIO_SHOTS");   // self-test: a picture of every page, then exit
        int frameNo = 0;
        const char* shotDir = std::getenv("LEPP_STUDIO_SHOTDIR");   // tests: F12 saves what is on the screen
        int shotNo = 0;
        if (std::getenv("LEPP_STUDIO_PAGE")) app.showPage(std::atoi(std::getenv("LEPP_STUDIO_PAGE")));
        while (!WindowShouldClose()) {
            if (shots) {
                if (frameNo == 30) app.demoSetup();
                const int page = (frameNo - 60) / 60;
                if (frameNo >= 60 && (frameNo - 60) % 60 == 0 && page <= 2) app.showPage(page);
                if (frameNo >= 60 && (frameNo - 60) % 60 == 59 && page <= 2)
                    { Image im = LoadImageFromScreen(); ExportImage(im, (std::string(shots) + "/studio_page" + std::to_string(page) + ".png").c_str()); UnloadImage(im); }
                if (frameNo > 60 + 3 * 60) break;
                ++frameNo;
            }
            if (shotDir && IsKeyPressed(KEY_F12)) { Image im = LoadImageFromScreen(); ExportImage(im, (std::string(shotDir) + "/shot_" + std::to_string(shotNo++) + ".png").c_str()); UnloadImage(im); }
            BeginDrawing();
            ui::beginFrame();
            app.frame();
            ui::endFrame();
            EndDrawing();
            app.afterFrame();
        }
    }
    ui::shutdown();
    CloseWindow();
    return 0;
}
