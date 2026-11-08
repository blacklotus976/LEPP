// Win32Panel.h
// A reusable, self-spawned native debug window — the SAME pattern DJMode uses
// (its own thread + Win32 window + 60fps SetTimer + double-buffered GDI paint,
// `this` routed via GWLP_USERDATA). Each plugin/interface that wants a screen
// derives from this, overrides onPaint() (and optionally reacts to the live
// mouse state via the immediate-mode slider helpers), and calls start()/stop().
//
// No ImGui / no GL context — pure GDI, so it works from inside the DLL with no
// dependency on the host EXE, exactly like DJMode's LEPP_DJ_MODE_EXTRA_UI window.
#pragma once
#include <Windows.h>
#include <thread>
#include <atomic>
#include <string>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "PanelSwitch.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

class Win32Panel {
public:
    virtual ~Win32Panel() { stop(); }

    void start(const std::string& title, int w, int h) {
        if (m_running.exchange(true)) return;
        m_title = title; m_w = w; m_h = h;
        m_switchFn = lepp_panel_switch_fn();
        m_thread = std::thread(&Win32Panel::threadMain, this);
    }

    void stop() {
        if (!m_running.exchange(false)) return;
        if (m_hwnd) PostMessageA(m_hwnd, WM_CLOSE, 0, 0);
        if (m_thread.joinable()) m_thread.join();
        m_hwnd = nullptr;
    }

protected:
    // Override: draw the panel contents into `dc` (already double-buffered).
    virtual void onPaint(HDC dc, int W, int H) = 0;

    // Live mouse state (updated by the window proc; read inside onPaint).
    std::atomic<int>  m_mx{-1}, m_my{-1};
    std::atomic<bool> m_lDown{false};
    std::atomic<bool> m_rDown{false};   // right button (used for context edits, e.g. rebinding keys)

    // ── GDI helpers (same toolkit as DJMode) ─────────────────────────────────
    static void fillRect(HDC dc, int x0, int y0, int x1, int y1, COLORREF c) {
        RECT r{ x0, y0, x1, y1 }; HBRUSH b = CreateSolidBrush(c);
        FillRect(dc, &r, b); DeleteObject(b);
    }
    static void frameRect(HDC dc, int x0, int y0, int x1, int y1, COLORREF c) {
        HPEN p = CreatePen(PS_SOLID, 1, c); HPEN op = (HPEN)SelectObject(dc, p);
        HBRUSH ob = (HBRUSH)SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, x0, y0, x1, y1);
        SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(p);
    }
    static void text(HDC dc, int x, int y, const std::string& s, COLORREF c,
                     int size = 13, int weight = FW_NORMAL, const char* face = "Consolas") {
        HFONT f = CreateFontA(size, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
        HFONT of = (HFONT)SelectObject(dc, f);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, c);
        TextOutA(dc, x, y, s.c_str(), (int)s.size());
        SelectObject(dc, of); DeleteObject(f);
    }

    // Immediate-mode horizontal slider. Draws at [x..x+w] on row y (h tall),
    // shows label + value, and — if the left button is held over it — writes the
    // mouse-derived value back into `value`. Returns true if it changed `value`.
    bool sliderH(HDC dc, int x, int y, int w, int h,
                 const std::string& label, float& value, float lo, float hi) {
        float t = (hi > lo) ? std::clamp((value - lo) / (hi - lo), 0.f, 1.f) : 0.f;
        fillRect(dc, x, y, x + w, y + h, RGB(14, 20, 40));
        frameRect(dc, x, y, x + w, y + h, RGB(0, 80, 160));
        int knobX = x + 2 + (int)(t * (w - 4));
        fillRect(dc, x + 2, y + 2, knobX, y + h - 2, RGB(0, 120, 200));   // fill
        fillRect(dc, knobX - 2, y + 2, knobX + 2, y + h - 2, RGB(0, 220, 255)); // handle
        char buf[96];
        sprintf_s(buf, "%-16s %.3f", label.c_str(), value);
        text(dc, x + 6, y + (h - 13) / 2, buf, RGB(180, 210, 240), 13);

        bool changed = false;
        if (m_lDown.load()) {
            int mx = m_mx.load(), my = m_my.load();
            if (mx >= x && mx <= x + w && my >= y - 2 && my <= y + h + 2) {
                float nt = std::clamp((float)(mx - (x + 2)) / (float)(w - 4), 0.f, 1.f);
                float nv = lo + nt * (hi - lo);
                if (nv != value) { value = nv; changed = true; }
            }
        }
        return changed;
    }

    // ── Circular knob (vertical-drag). A rotary dial centred at (cx,cy) with the
    //    given radius, a pointer at the current value over a 270° arc, and label +
    //    value text below. Drag up/down anywhere on the knob to change it. `id` must
    //    be unique per knob in a frame (drag state is keyed on it). `enabled=false`
    //    greys it out and ignores input (used when a technique is absent). Returns
    //    true when it changes `value`. ──────────────────────────────────────────
    bool knob(HDC dc, int cx, int cy, int r, const std::string& label,
              float& value, float lo, float hi, int id,
              bool enabled = true, COLORREF accent = RGB(0, 200, 255)) {
        const float t = (hi > lo) ? std::clamp((value - lo) / (hi - lo), 0.f, 1.f) : 0.f;
        const COLORREF body   = enabled ? RGB(22, 30, 52) : RGB(20, 22, 30);
        const COLORREF ring   = enabled ? RGB(60, 90, 150) : RGB(45, 50, 62);
        const COLORREF acc    = enabled ? accent : RGB(70, 78, 92);
        const COLORREF txtCol = enabled ? RGB(180, 210, 240) : RGB(90, 96, 110);

        // dial body + ring
        { HBRUSH b = CreateSolidBrush(body); HPEN p = CreatePen(PS_SOLID, 2, ring);
          HBRUSH ob = (HBRUSH)SelectObject(dc, b); HPEN op = (HPEN)SelectObject(dc, p);
          Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
          SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b); DeleteObject(p); }

        // ── Classical graduation ring: dim ticks for the WHOLE sweep, bright ticks
        //    up to the current value, then a pointer. ──────────────────────────────
        const double a0    = 225.0 * 3.14159265 / 180.0;   // t=0  (down-left)
        const double sweep = 270.0 * 3.14159265 / 180.0;
        const COLORREF dim = enabled ? RGB(48, 66, 104) : RGB(38, 42, 54);
        const int NT = 20;
        for (int i = 0; i <= NT; ++i) {
            const double frac = (double)i / NT;
            const double ang  = a0 - frac * sweep;
            const bool   on   = (frac <= t + 1e-4);
            const int    len  = (i % 5 == 0) ? 7 : 4;      // longer ticks every 25%
            int x0 = cx + (int)(std::cos(ang) * (r - 2));
            int y0 = cy - (int)(std::sin(ang) * (r - 2));
            int x1 = cx + (int)(std::cos(ang) * (r - 2 - len));
            int y1 = cy - (int)(std::sin(ang) * (r - 2 - len));
            HPEN p = CreatePen(PS_SOLID, on ? 2 : 1, on ? acc : dim);
            HPEN op = (HPEN)SelectObject(dc, p);
            MoveToEx(dc, x0, y0, nullptr); LineTo(dc, x1, y1);
            SelectObject(dc, op); DeleteObject(p);
        }
        // pointer + centre hub
        { double ang = a0 - t * sweep;
          int px = cx + (int)(std::cos(ang) * (r - 5));
          int py = cy - (int)(std::sin(ang) * (r - 5));
          HPEN p = CreatePen(PS_SOLID, 2, acc); HPEN op = (HPEN)SelectObject(dc, p);
          MoveToEx(dc, cx, cy, nullptr); LineTo(dc, px, py);
          SelectObject(dc, op); DeleteObject(p);
          HBRUSH b = CreateSolidBrush(acc); HBRUSH ob = (HBRUSH)SelectObject(dc, b);
          Ellipse(dc, cx - 2, cy - 2, cx + 2, cy + 2);
          SelectObject(dc, ob); DeleteObject(b); }

        // optional label (skipped when empty) + value, centred under the dial
        int belowY = cy + r + 2;
        if (!label.empty()) { text(dc, cx - r, belowY, label, txtCol, 11, FW_NORMAL); belowY += 13; }
        char vb[32]; sprintf_s(vb, "%.2f", value);
        text(dc, cx - 11, belowY, vb, enabled ? RGB(150,235,255) : RGB(78,84,98), 11, FW_BOLD);

        // ── ROTARY interaction: TURN the knob by moving the mouse around it.
        //    Incremental (delta-angle) so a full range = ~270° of rotation, it's
        //    continuous, and there's no jump across the bottom gap. Grab anywhere
        //    on the knob, then circle the mouse to turn it (clockwise = up). ──────
        bool changed = false;
        if (enabled) {
            const int mx = m_mx.load(), my = m_my.load();
            const int dx = mx - cx, dy = my - cy;
            const int d2 = dx*dx + dy*dy;
            const bool over = d2 <= (r + 4)*(r + 4);
            if (m_lDown.load()) {
                const float ang = std::atan2((float)(-dy), (float)dx);   // up +, CCW +
                if (m_activeKnob == -1 && over) { m_activeKnob = id; m_knobLastAngle = ang; }
                if (m_activeKnob == id && d2 > 16) {                     // ignore jitter at centre
                    float da = ang - m_knobLastAngle;
                    while (da >  3.14159265f) da -= 6.28318531f;
                    while (da < -3.14159265f) da += 6.28318531f;
                    // mouse clockwise = angle DECREASES = knob turns up
                    float nv = std::clamp(value - da * (hi - lo) / 4.712389f, lo, hi);  // /270°
                    if (nv != value) { value = nv; changed = true; }
                    m_knobLastAngle = ang;
                }
            } else if (m_activeKnob == id) {
                m_activeKnob = -1;
            }
        }
        return changed;
    }

protected:
    // rotary drag state (see knob())
    int   m_activeKnob    = -1;
    float m_knobLastAngle = 0.f;

private:
    void threadMain() {
        WNDCLASSEXA wc{}; wc.cbSize = sizeof(wc);
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "LEPP_Win32Panel";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
            Win32Panel* p = (msg == WM_NCCREATE)
                ? reinterpret_cast<Win32Panel*>(reinterpret_cast<CREATESTRUCT*>(lp)->lpCreateParams)
                : reinterpret_cast<Win32Panel*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
            if (msg == WM_NCCREATE)
                SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
            return p ? p->wndProc(hwnd, msg, wp, lp) : DefWindowProcA(hwnd, msg, wp, lp);
        };
        RegisterClassExA(&wc);   // harmless if already registered

        m_hwnd = CreateWindowExA(0, "LEPP_Win32Panel", m_title.c_str(),
            WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, m_w, m_h,
            nullptr, nullptr, wc.hInstance, this);
        if (!m_hwnd) { m_running = false; return; }

        SetTimer(m_hwnd, 1, 16, nullptr);          // ~60 fps
        ShowWindow(m_hwnd, SW_SHOW);
        MSG msg;
        while (m_running.load() && GetMessage(&msg, nullptr, 0, 0)) {
            TranslateMessage(&msg); DispatchMessage(&msg);
        }
    }

    LRESULT wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_TIMER:       InvalidateRect(hwnd, nullptr, FALSE); return 0;
            case WM_ERASEBKGND:  return 1;
            case WM_MOUSEMOVE:   m_mx = LOWORD(lp); m_my = HIWORD(lp); return 0;
            case WM_LBUTTONDOWN: m_lDown = true;  m_mx = LOWORD(lp); m_my = HIWORD(lp); SetCapture(hwnd); return 0;
            case WM_LBUTTONUP:   m_lDown = false; ReleaseCapture(); return 0;
            case WM_RBUTTONDOWN: m_rDown = true;  m_mx = LOWORD(lp); m_my = HIWORD(lp); return 0;
            case WM_RBUTTONUP:   m_rDown = false; return 0;
            case WM_PAINT:       doPaint(hwnd); return 0;
            case WM_DESTROY:     KillTimer(hwnd, 1); m_running = false; PostQuitMessage(0); return 0;
            default:             return DefWindowProcA(hwnd, msg, wp, lp);
        }
    }

    void doPaint(HWND hwnd) {
        PAINTSTRUCT ps; HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        int W = rc.right, H = rc.bottom;
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, W, H);
        HBITMAP old = (HBITMAP)SelectObject(mem, bmp);
        fillRect(mem, 0, 0, W, H, RGB(8, 10, 22));
        onPaint(mem, W, H);
        if (m_switchFn) {   // the way back to the raylib screen, on every classic window
            const int bx = W - 118, by = H - 30, mx = m_mx.load(), my = m_my.load();
            fillRect(mem, bx, by, bx + 110, by + 22, RGB(26, 60, 90));
            frameRect(mem, bx, by, bx + 110, by + 22, RGB(0, 170, 220));
            text(mem, bx + 12, by + 4, "New graphics", RGB(200, 240, 255), 13, FW_BOLD);
            const bool down = m_lDown.load();
            if (down && !m_switchPrev && mx >= bx && mx < bx + 110 && my >= by && my < by + 22) m_switchFn();
            m_switchPrev = down;
        }
        BitBlt(hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
        EndPaint(hwnd, &ps);
    }

    std::function<void()> m_switchFn;
    bool              m_switchPrev = false;
    std::thread       m_thread;
    std::atomic<bool> m_running{false};
    HWND              m_hwnd = nullptr;
    std::string       m_title;
    int               m_w = 800, m_h = 600;
};
