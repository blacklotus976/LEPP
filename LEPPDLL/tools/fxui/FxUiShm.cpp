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
