// RaylibCompat.h
// raylib 6 changed DrawCircleGradient from (int x, int y, ...) to (Vector2, ...).
// vcpkg installs differ between machines, so both call forms work on either.
#pragma once
#include "raylib.h"

#if defined(RAYLIB_VERSION_MAJOR) && RAYLIB_VERSION_MAJOR >= 6
static inline void DrawCircleGradient(int x, int y, float r, Color inner, Color outer) {
    DrawCircleGradient(Vector2{ (float)x, (float)y }, r, inner, outer);
}
#else
static inline void DrawCircleGradient(Vector2 c, float r, Color inner, Color outer) {
    DrawCircleGradient((int)c.x, (int)c.y, r, inner, outer);
}
#endif
