// VST3EditorWindow.h
// A bare native Win32 window that a VST3 plugin's own IPlugView attaches to
// and draws into -- the plugin is the renderer.
//
// THREAD: the window lives on the thread that opens it -- the host's UI thread
// (the one that created the plugin and pumps messages; in LEPP Control that is
// the main thread, whose glfwPollEvents() dispatches every window of the
// thread). VST3 requires editors on the UI thread: a separate editor thread
// made plugins hang ("Not Responding") when they talk to their own
// main-thread objects, and closing such a window froze the host.
#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "VST3Common.h"
#include <string>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace LEPP_VST3 {

class EditorWindow {
public:
    EditorWindow() = default;
    ~EditorWindow() { close(); }
    EditorWindow(const EditorWindow&) = delete;
    EditorWindow& operator=(const EditorWindow&) = delete;

    // Creates the window on the calling thread and attaches `view` (kept alive
    // by the caller until close()/the user closes the window). false = the
    // plugin can't attach to a HWND -- the caller falls back to a default screen.
    bool open(const std::string& title, Steinberg::IPlugView* view) {
        if (m_hwnd || !view) return m_hwnd != nullptr;
        bool hwndOk = false;
        guarded([&] { hwndOk = view->isPlatformTypeSupported(Steinberg::kPlatformTypeHWND) == Steinberg::kResultTrue; });
        if (!hwndOk) return false;

        const HINSTANCE inst = reinterpret_cast<HINSTANCE>(&__ImageBase);
        static bool registered = false;
        if (!registered) {
            WNDCLASSEXA wc{}; wc.cbSize = sizeof(wc);
            wc.hInstance = inst;
            wc.lpszClassName = "LEPP_VST3EditorWindow";
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
            wc.lpfnWndProc = &EditorWindow::staticProc;
            registered = RegisterClassExA(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        }

        Steinberg::ViewRect r{0, 0, 640, 400};
        bool resizable = false;
        guarded([&] { view->getSize(&r); resizable = view->canResize() == Steinberg::kResultTrue; });
        DWORD style = WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX;
        if (!resizable) style &= ~WS_THICKFRAME;
        RECT rc{0, 0, std::max<LONG>(r.getWidth(), 100), std::max<LONG>(r.getHeight(), 60)};
        AdjustWindowRectEx(&rc, style, FALSE, 0);   // the plugin's size is the CLIENT area

        m_resizable = resizable;
        m_view = view;
        m_hwnd = CreateWindowExA(0, "LEPP_VST3EditorWindow", title.c_str(), style,
            CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
            nullptr, nullptr, inst, this);
        if (!m_hwnd) { m_view = nullptr; return false; }
        m_threadId = GetCurrentThreadId();

        m_frame = new PlugFrame(m_hwnd);   // refcount 1, released in detach()
        bool attached = false;
        guarded([&] {
            m_view->setFrame(m_frame);
            attached = m_view->attached((void*)m_hwnd, Steinberg::kPlatformTypeHWND) == Steinberg::kResultOk;
        });
        if (!attached) {
            guarded([&] { m_view->setFrame(nullptr); });
            m_frame->release(); m_frame = nullptr;
            m_view = nullptr;
            HWND h = m_hwnd; m_hwnd = nullptr;
            DestroyWindow(h);
            return false;
        }
        m_attached = true;
        ShowWindow(m_hwnd, SW_SHOW);
        return true;
    }

    // Detaches the plugin view and destroys the window. Safe to call twice.
    void close() {
        if (!m_hwnd) return;
        if (GetCurrentThreadId() == m_threadId) {
            detachAndDestroy();
        } else {
            // Another thread: ask the owner thread to do it (it pumps messages);
            // never block forever on a hung owner.
            SendMessageTimeoutA(m_hwnd, WM_CLOSE, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, nullptr);
        }
    }

    bool isOpen() const { return m_hwnd != nullptr; }

private:
    static LRESULT CALLBACK staticProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* self = reinterpret_cast<EditorWindow*>(reinterpret_cast<CREATESTRUCTA*>(lp)->lpCreateParams);
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto* self = reinterpret_cast<EditorWindow*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
        return self ? self->proc(hwnd, msg, wp, lp) : DefWindowProcA(hwnd, msg, wp, lp);
    }

    LRESULT proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_CLOSE:   detachAndDestroy(); return 0;   // the window's own X
            case WM_SIZE:
                if (m_attached && m_resizable && m_view) {
                    Steinberg::ViewRect r{0, 0, (Steinberg::int32)LOWORD(lp), (Steinberg::int32)HIWORD(lp)};
                    guarded([&] { m_view->onSize(&r); });
                }
                return 0;
            case WM_DESTROY:
                SetWindowLongPtrA(hwnd, GWLP_USERDATA, 0);
                m_hwnd = nullptr;
                return 0;
            default: return DefWindowProcA(hwnd, msg, wp, lp);
        }
    }

    void detachAndDestroy() {
        if (m_attached && m_view) guarded([&] { m_view->removed(); m_view->setFrame(nullptr); });
        m_attached = false;
        if (m_frame) { m_frame->release(); m_frame = nullptr; }
        m_view = nullptr;
        if (m_hwnd) { HWND h = m_hwnd; m_hwnd = nullptr; DestroyWindow(h); }
    }

    HWND m_hwnd = nullptr;
    DWORD m_threadId = 0;
    Steinberg::IPlugView* m_view = nullptr;   // not owned
    PlugFrame* m_frame = nullptr;             // owned through its refcount
    bool m_attached = false;
    bool m_resizable = false;
};

} // namespace LEPP_VST3
