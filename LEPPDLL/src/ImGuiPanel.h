// ImGuiPanel.h
// A reusable, self-spawned Dear ImGui window — the GLFW+OpenGL3 analogue of
// Win32Panel.h's GDI pattern: its own thread, its own GLFW window + ImGui
// context, ~60fps loop. Each panel derives from this and overrides onFrame()
// to draw with full ImGui + ImDrawList (gradients, rounded shapes, native
// widgets, per-vertex color) instead of raw GDI primitives — this is what
// makes a professional/skeuomorphic look (photoreal knobs, cabinet textures,
// glowing indicators) practical, where plain GDI rectangles/ellipses cannot.
//
// BUILD NOTE: this pulls in Dear ImGui + the GLFW and OpenGL3 backends, which
// this repo already uses successfully in VisualTest.cpp (same vcpkg ports:
// imgui, glfw3). If the target that compiles this file is a *different*
// build target than VisualTest.exe (e.g. the core engine lib/DLL), that
// target's linker settings need glfw3, opengl32, and the imgui + imgui_impl_
// glfw + imgui_impl_opengl3 sources/lib added — same as VisualTest.exe's
// project already has, just mirrored onto this target.
//
// THREAD SAFETY: Dear ImGui's default global context pointer (GImGui) is not
// safe to touch from two threads at the exact same instant even when they use
// different ImGuiContext objects. Each ImGuiPanel gets its own GLFWwindow +
// ImGuiContext (so multiple panels/effects can each have their own window),
// but the actual ImGui:: call sequence for a frame is serialized process-wide
// via a shared mutex below — cheap (a frame's ImGui-side work is sub-millisecond)
// and it removes what would otherwise be a real, hard-to-reproduce race if two
// panels (e.g. two AmpEffect instances) are open at once.
//
// THIS MUTEX IS PUBLIC (globalImGuiCallMutex()) FOR EXACTLY ONE REASON: any
// host that runs its OWN top-level ImGui loop on its main thread (LEPP_Demos'
// VisualTest.cpp, LEPP_ControlPanel's ControlPanelMain.cpp) is, from ImGui's
// perspective, just another concurrent user of the same global GImGui
// pointer — no different from a second ImGuiPanel instance. That host's main
// loop MUST wrap its own NewFrame()/.../Render() block in this same lock, or
// the moment any component opens a default IVisualizable screen (any engine/
// input/effect that doesn't override createScreen() gets one automatically —
// see DefaultVisualPanel in IVisualizable.h) the two threads race on GImGui
// with no coordination at all. In Release (IM_ASSERT compiled out via
// NDEBUG) that shows up as exactly what it looks like from the outside: the
// whole process silently vanishing, no console output, no exception to
// catch — undefined behavior on a corrupted global, not a clean failure.
//
// GLFW LIFETIME: glfwInit()/glfwTerminate() are PROCESS-WIDE, not per-window —
// there is exactly one GLFW "instance" no matter how many ImGuiPanels exist.
// This class therefore NEVER calls glfwTerminate(): a host application (e.g.
// VisualTest.cpp) very likely already called glfwInit() itself and is running
// its own GLFW loop for its own lifetime. If this class terminated GLFW when
// its own last panel closed, it would rip out that host's still-live GLFW
// state from under it — every subsequent GLFW call anywhere in the process
// (including the host's own render loop) then fails with "GLFW library is
// not initialized", spamming the error callback forever. glfwInit() itself IS
// safe to call repeatedly/from a library (documented as a no-op once already
// initialized) — it's only the *matching* terminate that isn't ours to call.
// GLFW itself is cleaned up when the process exits, or by whichever code
// actually owns calling glfwTerminate() at true shutdown (the host's main()).
//
// A second, narrower caveat: strictly per GLFW's own threading contract,
// window/event-pump functions (glfwCreateWindow, glfwPollEvents,
// glfwDestroyWindow, glfwWindowHint) are documented as main-thread-only.
// Running them from this panel's background thread while a host is
// concurrently pumping its own GLFW events on ITS main thread is therefore
// technically outside GLFW's supported usage, even with the terminate fix
// above — in practice this is broadly tolerated on the Win32 backend, but if
// you ever see other GLFW-thread flakiness (not the "not initialized" spam,
// which this fixes), the fully-correct next step is switching this panel to
// a Win32 + DirectX11 ImGui backend (imgui_impl_win32 + imgui_impl_dx11)
// instead of GLFW+OpenGL3 — Win32 windows/message pumps, unlike GLFW, are
// natively safe to own one-per-thread (that's the same model Win32Panel.h
// already used for the GDI panels).
#pragma once
#include "ComponentLifetime.h"
#include "PanelSwitch.h"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>
#include <thread>
#include <atomic>
#include <mutex>
#include <string>
#include <iostream>
#include <chrono>

class ImGuiPanel {
public:
    // See THREAD SAFETY above — any top-level host ImGui loop running on its
    // own thread (outside of any ImGuiPanel instance) must lock this around
    // its own NewFrame()/.../Render() block.
    static std::mutex& globalImGuiCallMutex() { return imguiCallMutex(); }

    virtual ~ImGuiPanel() { stop(); }

    void start(const std::string& title, int w, int h) {
        if (m_running.exchange(true)) return;
        joinFinished();   // a window closed by its own X left a finished, unjoined thread
        m_title = title; m_w = w; m_h = h;
        m_switchFn = lepp_panel_switch_fn();
        m_thread = std::thread(&ImGuiPanel::threadMain, this);
    }
    // Always joins: when the user closed the window (its X), the thread already
    // set m_running=false itself -- it must still be joined, or destroying the
    // panel with a joinable std::thread calls std::terminate (crash).
    void stop() {
        m_running = false;
        joinFinished();
    }

    // True from start() until the panel's window actually goes away — either
    // because stop() was called, OR because the user closed the native
    // window directly (the OS X button). Check this, not "is my unique_ptr
    // to this panel non-null", to know whether a screen is really still up:
    // the object can outlive its window (see onClose() below).
    bool isAlive() const { return m_running.load(); }

protected:
    // Override: draw this frame's contents with normal ImGui:: calls. Called
    // once per frame, inside an already-open full-window ImGui::Begin/End.
    virtual void onFrame(ImGuiIO& io, int w, int h) = 0;

    // Called once, on THIS PANEL'S OWN background thread, right after its
    // render loop exits — for either reason: stop() called externally, or
    // the user closing the native window directly (X button). This is the
    // ONLY place a panel can tell its owner "I'm gone" for the X-button
    // case; nothing else observes that closure. Override to sync owner
    // state back to "not visible" (e.g. IVisualizable::onScreenClosed()).
    // Because this runs on the panel's own thread, it must NEVER try to
    // destroy `this` (no self-reset/self-join) — isAlive() is what callers
    // poll afterward to know the window is really gone; the owning
    // unique_ptr gets cleaned up later, from a different thread, once
    // isAlive() is seen to be false (see IVisualizable::createDefaultScreen).
    virtual void onClose() {}
    // 1 = wait for the monitor. A screen that wants its full frame rate returns 0.
    virtual int swapInterval() const { return 1; }

private:
    static std::mutex& glfwInitMutex() { static std::mutex m; return m; }
    static std::mutex& imguiCallMutex() { static std::mutex m; return m; }   // see THREAD SAFETY above

    void threadMain() {
        {
            // glfwInit() is safe/idempotent to call again if a host already did —
            // guarded only so two ImGuiPanel threads starting simultaneously don't
            // both race through GLFW's own one-time init path. We deliberately
            // never call the matching glfwTerminate() — see GLFW LIFETIME above.
            std::lock_guard<std::mutex> lk(glfwInitMutex());
            glfwInit();
        }

        // Window hints are GLFW-global state: creating two panels' windows at
        // once from two threads raced on them. Serialized with every other
        // panel's GLFW/ImGui work (see the frame loop below).
        GLFWwindow* window = nullptr;
        {
            std::lock_guard<std::mutex> lk(imguiCallMutex());
            glfwDefaultWindowHints();   // hints are process-global: another library (e.g. a game's raylib window) may have left a core profile set
            glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
            window = glfwCreateWindow(m_w, m_h, m_title.c_str(), nullptr, nullptr);
        }
        if (!window) {
            // Must still call onClose() here — skipping it left the owner's
            // "screen is visible" flag latched true forever (it was set
            // BEFORE start()'s thread even ran, optimistically, by
            // IVisualizable::showUI()/createDefaultScreen()), with nothing
            // to ever flip it back off since this is the only place that
            // callback fires from. The visible symptom: a SHOW button that
            // silently does nothing on retry, because isUIVisible() was
            // already permanently true — clicking it just toggles straight
            // into hideUI() and back, never actually opening a window.
            std::cerr << "[ImGuiPanel] glfwCreateWindow FAILED for \"" << m_title
                      << "\" (" << m_w << "x" << m_h << ") — screen will not open." << std::endl;
            m_running = false;
            onClose();
            return;
        }
        glfwMakeContextCurrent(window);
        glfwSwapInterval(swapInterval());

        IMGUI_CHECKVERSION();
        ImGuiContext* ctx;
        {
            std::lock_guard<std::mutex> lk(imguiCallMutex());
            ctx = ImGui::CreateContext();
            ImGui::SetCurrentContext(ctx);
            ImGui::StyleColorsDark();
            ImGui_ImplGlfw_InitForOpenGL(window, true);
            ImGui_ImplOpenGL3_Init("#version 130");
        }

        while (m_running.load()) {
            // try_to_lock, NOT a blocking acquire: a panel never blocks on
            // another one (or on a host that holds this lock for its frame);
            // it backs off 2ms instead of spinning -- several open screens
            // all spinning on this mutex is what once made "opening the MIDI
            // editor lags a lot".
            std::unique_lock<std::mutex> lk(imguiCallMutex(), std::try_to_lock);
            if (!lk.owns_lock()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            // EVERYTHING this window does with GLFW and ImGui happens under the
            // lock with THIS window's context current. Dear ImGui's "current
            // context" is ONE global per module (not per thread), and the
            // input callbacks GLFW fires inside glfwPollEvents() -- and the GL
            // renderer backend -- write into whatever context is current. When
            // polling/rendering ran outside the lock, window B's mouse/key
            // events and draw data could land in window A's context: memory
            // corruption and crashes whenever two screens were open at once
            // (two games, MIDI Editor + DJ Mode, ...).
            ImGui::SetCurrentContext(ctx);
            glfwPollEvents();
            if (glfwWindowShouldClose(window)) break;
            int fbw, fbh; glfwGetFramebufferSize(window, &fbw, &fbh);
            if (fbw <= 0 || fbh <= 0) {          // minimized: nothing to draw
                lk.unlock();
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }
            // A component swap is in progress (see ComponentLifetime.h): what
            // this screen may read could be mid-destruction -- skip this frame.
            if (!lepp_screen_frame_try_begin()) {
                lk.unlock();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }

            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();

            ImGuiIO& io = ImGui::GetIO();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2((float)fbw, (float)fbh));
            ImGui::Begin("##panel", nullptr,
                ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings);
            onFrame(io, fbw, fbh);
            ImGui::End();
            if (m_switchFn) {   // the way back to the raylib screen, on every classic window
                ImGui::SetNextWindowPos(ImVec2((float)fbw - 8.0f, (float)fbh - 8.0f), 0, ImVec2(1.0f, 1.0f));
                ImGui::Begin("##graphics", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
                static int switchTestFrames = 0;   // tests can't click here: this window reads the real cursor
                if (ImGui::Button("New graphics") || (std::getenv("LEPP_PANEL_SWITCH") && ++switchTestFrames == 90)) m_switchFn();
                ImGui::End();
            }
            ImGui::Render();

            glViewport(0, 0, fbw, fbh);
            glClearColor(0.02f, 0.02f, 0.03f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            lepp_screen_frame_end();
            lk.unlock();
            glfwSwapBuffers(window);             // vsync wait: outside every lock
        }

        // The loop above can exit two ways: stop() was called (m_running
        // already false), or the user clicked the native X button
        // (glfwWindowShouldClose() went true on its own, m_running is still
        // true). Normalize to false either way BEFORE onClose(), so
        // isAlive() is accurate the instant an owner's onClose() callback
        // runs and might immediately check it.
        m_running = false;
        onClose();

        {
            // Same deadlock hazard as the render loop above, but this block
            // runs exactly once, so it can't just "skip and retry next
            // frame" — it has to actually get the lock eventually. Retry
            // with try_lock for a bounded time; if it's still contended
            // after that, the ONLY thread that could be holding it this
            // long is whoever called stop() and is now blocked inside
            // m_thread.join() waiting for US — which means, by definition,
            // that thread cannot be concurrently making any other ImGui::
            // call right now (it's parked in a syscall wait, not racing
            // us). Proceeding without the lock in that specific, provably-
            // safe case beats hanging the whole app forever.
            std::unique_lock<std::mutex> lk(imguiCallMutex(), std::defer_lock);
            for (int tries = 0; tries < 100 && !lk.try_lock(); ++tries) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            ImGui::SetCurrentContext(ctx);
            ImGui_ImplOpenGL3_Shutdown();
            ImGui_ImplGlfw_Shutdown();
            ImGui::DestroyContext(ctx);
        }
        {
            std::unique_lock<std::mutex> lk(imguiCallMutex(), std::defer_lock);
            for (int tries = 0; tries < 100 && !lk.try_lock(); ++tries)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            glfwDestroyWindow(window);   // destroys only THIS panel's window; GLFW itself stays initialized
        }
    }

    void joinFinished() {
        if (m_thread.joinable() && m_thread.get_id() != std::this_thread::get_id()) m_thread.join();
    }

    std::function<void()> m_switchFn;
    std::thread       m_thread;
    std::atomic<bool> m_running{false};
    std::string       m_title;
    int               m_w = 900, m_h = 700;
};
