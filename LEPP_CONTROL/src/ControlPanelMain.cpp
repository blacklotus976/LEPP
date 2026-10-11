// ControlPanelMain.cpp
// Entry point for the new control-panel product surface (LEPP_ControlPanel).
// GLFW+ImGui bootstrap copied from VisualTest.cpp's proven init sequence —
// everything after that is owned by ControlPanel, not this file.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <iostream>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>

#include "lepp_sdk.h"
#include "ControlPanel.h"
#include "ControlConfig.h"
#include <mutex>
#include <thread>
#include <chrono>
#include <vector>
#include <cmath>
#include <algorithm>


#include <eh.h>
#include <stdexcept>

// Convert SEH (access violations, etc.) into C++ exceptions, so the
// try/catch wrappers in ControlPanel's callbacks actually catch them and
// route to notifyError() instead of silently killing the process.
static void sehTranslator(unsigned int code, EXCEPTION_POINTERS* info) {
    char buf[256];
    sprintf_s(buf, "SEH 0x%08X at %p",
              code, info->ExceptionRecord->ExceptionAddress);
    throw std::runtime_error(buf);
}


// ── Locate the engine DLL ──────────────────────────────────────────────────
// lepp.dll is DELAY-loaded (see LEPP_CONTROL's CMakeLists), so this exe
// starts even when it's not next to it. Before any engine code runs we load
// it explicitly from the folder saved in lepp_control.json (default: the
// exe's own folder). If it isn't there, the user points us at lepp.dll once
// and the folder is remembered.
static bool fileExists(const std::string& p) {
    DWORD a = GetFileAttributesA(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool ensureEngineDlls(const std::string& exeDir) {
    ControlConfig& cfg = ControlConfig::instance();
    cfg.load(exeDir + "\\lepp_control.json");
    if (cfg.engineDllDir.empty()) cfg.engineDllDir = exeDir;

    for (;;) {
        const std::string dir = cfg.engineDllDir;
        const std::string dll = dir + "\\lepp.dll";
        std::string problem;
        if (fileExists(dll)) {
            SetDllDirectoryA(dir.c_str());   // its own dependencies (portaudio, fftw...) live there too
            if (LoadLibraryExA(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)) {
                cfg.save();
                std::cout << "[LEPP Control] lepp.dll loaded from " << dir << std::endl;
                return true;
            }
            problem = "lepp.dll in\n" + dir + "\nexists but could not be loaded (error " +
                      std::to_string(GetLastError()) + "; a dependency such as portaudio.dll may be missing).";
        } else {
            problem = "The LEPP engine (lepp.dll) was not found in:\n" + dir;
        }
        std::string msg = problem + "\n\nClick OK to point to lepp.dll.";
        if (MessageBoxA(nullptr, msg.c_str(), "LEPP Control - engine DLL", MB_OKCANCEL | MB_ICONWARNING) != IDOK)
            return false;

        char file[MAX_PATH] = "lepp.dll";
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = "LEPP engine (lepp.dll)\0lepp.dll\0All DLLs (*.dll)\0*.dll\0";
        ofn.lpstrFile   = file;
        ofn.nMaxFile    = MAX_PATH;
        ofn.lpstrTitle  = "Point LEPP Control to lepp.dll";
        ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameA(&ofn)) return false;
        std::string picked = file;
        cfg.engineDllDir = picked.substr(0, picked.find_last_of("\\/"));
    }
}

static void glfw_error_callback(int error, const char* description) {
    std::cerr << "[GLFW Error] " << error << ": " << description << std::endl;
}

int main() {
    _set_se_translator(sehTranslator);
    std::cout << "--- LEPP Control Panel Start ---" << std::endl;

    char exePath[MAX_PATH];
    GetModuleFileNameA(NULL, exePath, MAX_PATH);
    {
        std::string ownDir = exePath;
        ownDir = ownDir.substr(0, ownDir.find_last_of("\\/"));
        if (!ensureEngineDlls(ownDir)) {
            std::cerr << "[LEPP Control] no engine DLL selected -- exiting." << std::endl;
            return 1;
        }
    }
    std::string exeDir = exePath;
    for (int i = 0; i < 3; ++i) {
        size_t pos = exeDir.find_last_of("\\/");
        if (pos != std::string::npos) exeDir = exeDir.substr(0, pos);
    }
    std::string masterConfigPath = exeDir + "\\config.json";
    if (!lepp_load_configuration(masterConfigPath.c_str())) {
        std::cout << "[!] config.json not found at " << masterConfigPath
                   << " — continuing with built-in defaults (INSTALLATION_ROOT etc. as compiled in)." << std::endl;
    }

    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit()) return 1;

    const char* glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);

    

    GLFWwindow* window = glfwCreateWindow(900, 700, "LEPP Control Panel", nullptr, nullptr);
    if (window == nullptr) return 1;
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGuiContext* mainCtx = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    {   // scope: the panel (runtime, game, every component) is destroyed BEFORE ImGui/GLFW go away
    ControlPanel panel;

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        // (A game's own event loop -- e.g. LEPPF's Qt -- is pumped through
        //  IGame::tick(), called from ControlPanel::draw() each frame.)

        {
            // Component screens (in lepp.dll) run on their own threads with
            // their OWN ImGui context and lock; this window's ImGui is this
            // exe's own copy, so the main loop needs no shared lock.
            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();

            panel.draw();

            ImGui::Render();
        }

        // Outside the frame: this is where anything a swap retired this
        // frame actually gets destroyed.
        panel.flushPendingDestroy();
        // A destroyed screen's own cleanup (ImGuiPanel::threadMain(), on
        // ITS thread) calls ImGui::SetCurrentContext(itsOwnContext) then
        // DestroyContext() on it, and never restores Dear ImGui's global
        // "current context" pointer back afterward — because flushing runs
        // synchronously (join()) relative to this thread, by the time
        // flushPendingDestroy() returns that leftover pointer is what every
        // ImGui:: call on THIS (main) thread would now silently operate on
        // too, unless restored. Cheap and always-correct to just reassert
        // ours every frame, whether or not a flush actually happened.
        ImGui::SetCurrentContext(mainCtx);

        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        // glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
        glClearColor(0.07f, 0.07f, 0.07f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }
    }   // ~ControlPanel: game closed first, then input/engine/API, then lepp.dll's runtime

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
