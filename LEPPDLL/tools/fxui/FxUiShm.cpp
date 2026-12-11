// FxUiShm.cpp -- the only file of lepp_fxui.exe that sees <windows.h>
// (raylib's Rectangle/CloseWindow/DrawText collide with it).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "FxUiShared.h"

fxui::Shared* fxuiOpenShared(const char* name) {
    HANDLE map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, name);
    if (!map) return nullptr;
    void* view = MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(fxui::Shared));
    // The handle can close now: the view keeps the section alive.
    CloseHandle(map);
    auto* s = static_cast<fxui::Shared*>(view);
    if (s && (s->magic != fxui::kMagic || s->version != fxui::kVersion)) { UnmapViewOfFile(view); return nullptr; }
    return s;
}

// The host process died (crash) -> exit instead of floating orphaned.
bool fxuiParentAlive(unsigned long pid) {
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return false;
    const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
}

// The GUIDE / HELP button: opens the manual (one self-contained HTML page) in its own window, the system's browser.
// Looked for next to the exe (installed: {app}\docs\LEPP_Manual.html), then up the folders (a dev build: <repo>\docs\manual\LEPP_Manual.html).
// Returns false if there is no manual (the caller then shows the built-in guide). LEPP_FXUI_MANUAL_DRY=1: find it, print the path, open nothing (tests).
#include <shellapi.h>
#include <cstdio>
#include <cstdlib>
#include <string>
bool fxuiOpenManual() {
    wchar_t exe[MAX_PATH]; const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    std::wstring dir(exe); dir = dir.substr(0, dir.find_last_of(L"\\/"));
    std::wstring found;
    const std::wstring here = dir + L"\\docs\\LEPP_Manual.html";
    if (GetFileAttributesW(here.c_str()) != INVALID_FILE_ATTRIBUTES) found = here;
    for (std::wstring d = dir; found.empty() && d.size() > 3; ) {
        const std::wstring c = d + L"\\docs\\manual\\LEPP_Manual.html";
        if (GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES) { found = c; break; }
        const size_t k = d.find_last_of(L"\\/"); if (k == std::wstring::npos) break; d = d.substr(0, k);
    }
    if (found.empty()) return false;
    if (const char* dry = std::getenv("LEPP_FXUI_MANUAL_DRY"); dry && *dry == '1') {
        std::fwprintf(stderr, L"manual: %ls\n", found.c_str());
        if (const char* o = std::getenv("LEPP_FXUI_MANUAL_OUT")) if (FILE* f = std::fopen(o, "w")) { std::fwprintf(f, L"%ls\n", found.c_str()); std::fclose(f); }
        return true;
    }
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", found.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

// The cursor in the window's client area, in the window's own logical size (sw x sh). raylib 5.5 with HIGHDPI on a scaled
// Windows display reports the mouse in the wrong unit (clicks land below the pointer); Windows itself is never wrong.
bool fxuiCursor(void* hwnd, float sw, float sh, float* x, float* y) {
    POINT p; RECT rc; HWND h = (HWND)hwnd;
    if (!h || !GetCursorPos(&p) || !ScreenToClient(h, &p) || !GetClientRect(h, &rc)) return false;
    const int cw = rc.right - rc.left, ch = rc.bottom - rc.top; if (cw <= 0 || ch <= 0) return false;
    *x = p.x * sw / (float)cw; *y = p.y * sh / (float)ch; return true;
}
