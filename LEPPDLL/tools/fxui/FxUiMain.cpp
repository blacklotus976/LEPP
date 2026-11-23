// lepp_fxui.exe -- effect screens drawn with raylib, one process per open
// screen (see LEPPDLL/src/SoundEffects/FxUi/FxUiShared.h for the protocol).
//
//   lepp_fxui.exe <shared-memory-name>
//
// Screens:
//   "amp" -- a guitar head: black tolex, grille cloth, gold faceplate with
//            skirted knobs + toggle switches + jewel pilot light + VU needles;
//            under it a pedalboard (one stompbox per effect) and a cabinet panel.
//   "eq"  -- a 19" rack unit: brushed aluminium, a glowing response display,
//            ten fader channels, shape knobs.
//
// Controls: drag a knob/fader up-down (Shift = fine), mouse wheel nudges,
// right-click resets to the value it had when the screen opened, click a
// switch / footswitch / selector. The whole layout is drawn on a fixed design
// canvas and scaled to the window, so every size looks the same.
#include "RaylibCompat.h"
#include "FxUiShared.h"
#include "GuitarLiveKeys.h"
#include "rlgl.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

fxui::Shared* fxuiOpenShared(const char* name);
bool fxuiParentAlive(unsigned long pid);

namespace {

fxui::Shared* g = nullptr;
Font gFont;
Camera2D gCam{};
Vector2 gMouse{};
float gDefault[fxui::kMaxParams];        // values when the screen opened (right-click reset)
float gLocal[fxui::kMaxParams];          // value shown while the user drags
int   gActive = -1;                      // param being dragged
float gDragAccum = 0.f;
int   gHot = -1;                         // hovered param (tooltip)

// ── Colours ──────────────────────────────────────────────────────────────────
Color rgb(int r, int g_, int b, int a = 255) { return Color{ (unsigned char)r, (unsigned char)g_, (unsigned char)b, (unsigned char)a }; }
Color mix(Color a, Color b, float t) {
    t = std::clamp(t, 0.f, 1.f);
    return rgb((int)(a.r + (b.r - a.r) * t), (int)(a.g + (b.g - a.g) * t), (int)(a.b + (b.b - a.b) * t), (int)(a.a + (b.a - a.a) * t));
}

// ── Shared-memory access ─────────────────────────────────────────────────────
float valueOf(int i) { return gActive == i ? gLocal[i] : g->params[i].value; }
void  send(int i, float v) {
    const fxui::Param& p = g->params[i];
    v = std::clamp(v, p.lo, p.hi);
    gLocal[i] = v;
    g->uiValue[i] = v;
    std::atomic_thread_fence(std::memory_order_release);
    g->uiSeq[i] = g->uiSeq[i] + 1;
}
int findParam(const char* name) {
    for (int i = 0; i < g->paramCount; ++i) if (std::strcmp(g->params[i].name, name) == 0) return i;
    return -1;
}

// ── Text ─────────────────────────────────────────────────────────────────────
void text(const char* s, float x, float y, float size, Color c, int align = 0 /*-1 left 0 centre 1 right*/) {
    const Vector2 m = MeasureTextEx(gFont, s, size, size * 0.06f);
    float px = align < 0 ? x : align > 0 ? x - m.x : x - m.x * 0.5f;
    DrawTextEx(gFont, s, Vector2{ std::round(px), std::round(y) }, size, size * 0.06f, c);
}

std::string fmtValue(const fxui::Param& p, float v) {
    char b[48];
    const std::string n = p.name;
    if (p.kind == (uint8_t)fxui::Kind::Toggle) return v >= 0.5f ? "ON" : "OFF";
    if (p.kind == (uint8_t)fxui::Kind::Selector) {
        int k = std::clamp((int)std::lround(v), 0, std::max(0, p.optionCount - 1));
        return p.optionCount ? p.options[k] : std::to_string(k);
    }
    if (n.find("_hz") != std::string::npos || n == "low_cut" || n == "high_cut") {
        if (v <= 0.f) return "OFF";
        if (v >= 1000.f) sprintf_s(b, "%.1f kHz", v / 1000.f); else sprintf_s(b, "%.0f Hz", v);
    } else if (n.find("_db") != std::string::npos || n.rfind("band", 0) == 0) sprintf_s(b, "%+.1f dB", v);
    else if (n.find("time") != std::string::npos || n.find("release") != std::string::npos ||
             n.find("attack") != std::string::npos || n.find("predelay") != std::string::npos) sprintf_s(b, "%.0f ms", v);
    else sprintf_s(b, "%.2f", v);
    return b;
}

// ── Input helpers (design-canvas coordinates) ───────────────────────────────
bool gNoInput = false;                 // a pedal being dragged is drawn, never clicked
Rectangle gDeckShield{};  bool gDrawingDeck = false;   // the open MIDI drawer covers what is under it
bool hit(Rectangle r) { return !gNoInput && CheckCollisionPointRec(gMouse, r) && (gDrawingDeck || !CheckCollisionPointRec(gMouse, gDeckShield)); }
bool hitCircle(Vector2 c, float r) { return !gNoInput && CheckCollisionPointCircle(gMouse, c, r); }

// Vertical drag / wheel / right-click on a continuous control. Returns true if it moved.
void continuousInput(int i, bool hovered, float pixelsForFullRange) {
    const fxui::Param& p = g->params[i];
    if (hovered) gHot = i;
    if (hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { gActive = i; gLocal[i] = p.value; gDragAccum = 0.f; }
    if (hovered && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) send(i, gDefault[i]);
    const float wheel = hovered ? GetMouseWheelMove() : 0.f;
    if (wheel != 0.f) { gLocal[i] = p.value; send(i, p.value + wheel * (p.hi - p.lo) * (IsKeyDown(KEY_LEFT_SHIFT) ? 0.005f : 0.02f)); }
    if (gActive == i) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            const float dy = -GetMouseDelta().y / gCam.zoom;
            const float fine = IsKeyDown(KEY_LEFT_SHIFT) ? 0.15f : 1.f;
            if (dy != 0.f) send(i, gLocal[i] + dy * fine * (p.hi - p.lo) / pixelsForFullRange);
        } else gActive = -1;
    }
}

// ── Widgets ──────────────────────────────────────────────────────────────────
// Skirted amp knob ("chicken-head" pointer on a black skirt with 0-10 scale).
bool gCompactSel = false;   // selectors on a pedal: drawn small, no window or label below
void knob(int i, Vector2 c, float r, Color plate, bool numbers = true) {
    const fxui::Param& p = g->params[i];
    continuousInput(i, hitCircle(c, r + 4), 220.f);
    const float t = (valueOf(i) - p.lo) / std::max(1e-6f, p.hi - p.lo);
    const Color ink = mix(plate, BLACK, 0.78f);
    // scale ticks 0..10
    for (int k = 0; k <= 10; ++k) {
        const float a = (135.f + 27.f * k) * DEG2RAD;
        const Vector2 d{ std::cos(a), std::sin(a) };
        DrawLineEx(Vector2{ c.x + d.x * (r + 3), c.y + d.y * (r + 3) }, Vector2{ c.x + d.x * (r + (k % 5 ? 7 : 10)), c.y + d.y * (r + (k % 5 ? 7 : 10)) }, k % 5 ? 1.2f : 2.f, ink);
        if (numbers && (k % 2 == 0)) {
            char b[4]; sprintf_s(b, "%d", k);
            text(b, c.x + d.x * (r + 18), c.y + d.y * (r + 18) - 5, 10, ink);
        }
    }
    DrawCircleV(Vector2{ c.x + 2, c.y + 4 }, r + 1, rgb(0, 0, 0, 90));                  // shadow
    DrawCircleGradient(Vector2{ (float)(c.x), (float)(c.y) }, r, rgb(70, 70, 72), rgb(12, 12, 13));        // skirt
    DrawRing(c, r - 1.5f, r, 0, 360, 48, rgb(90, 90, 92));
    // knurled cap
    DrawCircleGradient(Vector2{ (float)(c.x - r * 0.12f), (float)(c.y - r * 0.15f) }, r * 0.62f, rgb(64, 64, 66), rgb(20, 20, 22));
    for (int k = 0; k < 24; ++k) {
        const float a = k * 15.f * DEG2RAD;
        DrawLineEx(Vector2{ c.x + std::cos(a) * r * 0.5f, c.y + std::sin(a) * r * 0.5f },
                   Vector2{ c.x + std::cos(a) * r * 0.62f, c.y + std::sin(a) * r * 0.62f }, 1.f, rgb(8, 8, 9, 200));
    }
    // pointer
    const float a = (135.f + 270.f * t) * DEG2RAD;
    const Vector2 tip{ c.x + std::cos(a) * (r - 3), c.y + std::sin(a) * (r - 3) };
    DrawLineEx(Vector2{ c.x + std::cos(a) * r * 0.25f, c.y + std::sin(a) * r * 0.25f }, tip, 3.f, rgb(240, 236, 220));
    DrawCircleV(Vector2{ c.x - r * 0.25f, c.y - r * 0.3f }, r * 0.18f, rgb(255, 255, 255, 40)); // specular
    text(p.label, c.x, c.y + r + 20, 12, ink);
}

// Chrome bat-handle toggle + red jewel lamp (faceplate).
void toggleSwitch(int i, Vector2 c, Color plate) {
    const bool on = valueOf(i) >= 0.5f;
    const Rectangle area{ c.x - 22, c.y - 22, 44, 50 };
    if (hit(area)) { gHot = i; if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) send(i, on ? 0.f : 1.f); }
    DrawCircleV(c, 10, rgb(30, 30, 30));
    DrawRing(c, 8, 11, 0, 360, 32, rgb(190, 190, 195));
    const Vector2 tip{ c.x, c.y + (on ? -20.f : 20.f) };
    DrawLineEx(c, tip, 6.f, rgb(150, 150, 155));
    DrawLineEx(c, tip, 3.f, rgb(235, 235, 240));
    DrawCircleV(tip, 4.5f, rgb(225, 225, 230));
    // jewel lamp
    const Vector2 lamp{ c.x + 22, c.y - 14 };
    DrawCircleV(lamp, 6, rgb(40, 0, 0));
    if (on) { DrawCircleGradient(Vector2{ (float)(lamp.x), (float)(lamp.y) }, 14, rgb(255, 40, 20, 110), rgb(255, 0, 0, 0)); DrawCircleV(lamp, 5, rgb(255, 60, 40)); }
    else DrawCircleV(lamp, 5, rgb(90, 10, 10));
    DrawCircleV(Vector2{ lamp.x - 1.5f, lamp.y - 1.5f }, 1.5f, rgb(255, 255, 255, 160));
    text(g->params[i].label, c.x, c.y + 30, 12, mix(plate, BLACK, 0.78f));
}

// Rotary selector with its positions printed around it.
void selector(int i, Vector2 c, float r, Color plate) {
    const fxui::Param& p = g->params[i];
    const int n = std::max(1, (int)p.optionCount);
    int cur = std::clamp((int)std::lround(valueOf(i)), 0, n - 1);
    if (hitCircle(c, r + 8)) {
        gHot = i;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) send(i, (float)((cur + 1) % n));
        if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) send(i, (float)((cur + n - 1) % n));
        const float w = GetMouseWheelMove();
        if (w > 0) send(i, (float)std::min(n - 1, cur + 1)); else if (w < 0) send(i, (float)std::max(0, cur - 1));
    }
    const Color ink = mix(plate, BLACK, 0.78f);
    const float span = n > 1 ? std::min(240.f, 60.f * (n - 1)) : 0.f;
    const float a0 = 270.f - span * 0.5f;
    for (int k = 0; k < n; ++k) {
        const float a = (a0 + (n > 1 ? span * k / (n - 1) : 0.f)) * DEG2RAD;
        const Vector2 d{ std::cos(a), std::sin(a) };
        DrawCircleV(Vector2{ c.x + d.x * (r + 5), c.y + d.y * (r + 5) }, k == cur ? 2.5f : 1.5f, k == cur ? rgb(200, 30, 20) : ink);
    }
    if (gCompactSel) {   // on a small pedal: the position's name sits where a knob's label does, nothing else below
        DrawCircleV(Vector2{ c.x + 2, c.y + 3 }, r, rgb(0, 0, 0, 90));
        DrawCircleGradient(Vector2{ c.x, c.y }, r, rgb(80, 80, 82), rgb(15, 15, 16));
        const float aa = (a0 + (n > 1 ? span * cur / (n - 1) : 0.f)) * DEG2RAD;
        DrawLineEx(c, Vector2{ c.x + std::cos(aa) * (r - 2), c.y + std::sin(aa) * (r - 2) }, 3.f, rgb(240, 236, 220));
        const Rectangle tag{ c.x - 22, c.y + r + 17, 44, 14 };
        DrawRectangleRounded(tag, 0.3f, 4, rgb(16, 12, 8));
        text(p.options[cur], c.x, tag.y + 2, 10, rgb(255, 190, 90));
        return;
    }
    // backlit window with the current position's name (labels around the
    // knob collided once there were more than ~3 positions)
    const Rectangle win{ c.x - 30, c.y + r + 6, 60, 15 };
    DrawRectangleRec(win, rgb(16, 12, 8));
    DrawRectangleLinesEx(win, 1, mix(plate, BLACK, 0.5f));
    text(p.options[cur], c.x, win.y + 3, 10, rgb(255, 190, 90));
    DrawCircleV(Vector2{ c.x + 2, c.y + 3 }, r, rgb(0, 0, 0, 90));
    DrawCircleGradient(Vector2{ (float)(c.x), (float)(c.y) }, r, rgb(80, 80, 82), rgb(15, 15, 16));
    const float a = (a0 + (n > 1 ? span * cur / (n - 1) : 0.f)) * DEG2RAD;
    DrawLineEx(c, Vector2{ c.x + std::cos(a) * (r - 2), c.y + std::sin(a) * (r - 2) }, 3.f, rgb(240, 236, 220));
    text(p.label, c.x, c.y + r + 26, 12, ink);
}

// A needle VU meter with a cream dial.
// The CPU this module takes (the amp and its pedals, nothing else): the average load as a filled curve, the worst block of each moment as a line on top.
void cpuGraph(Rectangle r, const fxui::Shared* g) {
    float top = 0.f; for (int i = 0; i < fxui::kCpuPoints; ++i) top = std::max(top, g->cpuPeak[i]);
    static float scale = 0.10f; const float want = std::max(0.10f, std::ceil(top * 1.25f * 20.f) / 20.f); scale += (want - scale) * 0.1f;   // 10 % at least; the scale follows the peaks
    DrawRectangleRec(Rectangle{ r.x - 2, r.y - 2, r.width + 4, r.height + 4 }, rgb(20, 20, 20));
    DrawRectangleRec(r, rgb(28, 40, 30));
    for (int k = 1; k < 4; ++k) DrawLineEx(Vector2{ r.x, r.y + r.height * k / 4.f }, Vector2{ r.x + r.width, r.y + r.height * k / 4.f }, 1.f, rgb(60, 85, 62));
    const float dx = r.width / (float)(fxui::kCpuPoints - 1);
    Vector2 prevA{}, prevP{};
    for (int i = 0; i < fxui::kCpuPoints; ++i) {
        const float x = r.x + dx * i, ya = r.y + r.height * (1.f - std::clamp(g->cpuAvg[i] / scale, 0.f, 1.f)), yp = r.y + r.height * (1.f - std::clamp(g->cpuPeak[i] / scale, 0.f, 1.f));
        DrawLineEx(Vector2{ x, r.y + r.height }, Vector2{ x, ya }, std::max(1.f, dx), rgb(70, 200, 90, 150));
        if (i) DrawLineEx(prevP, Vector2{ x, yp }, 1.f, rgb(255, 190, 70));
        prevA = Vector2{ x, ya }; prevP = Vector2{ x, yp };
    }
    (void)prevA;
    char b[40]; std::snprintf(b, sizeof b, "CPU %.1f%%", g->cpuNow * 100.f); text(b, r.x + 6, r.y + 5, 13, rgb(200, 235, 200), -1);
    std::snprintf(b, sizeof b, "%.0f%%", scale * 100.f); text(b, r.x + r.width - 4, r.y + 5, 10, rgb(150, 200, 150), 1);
}
void vuMeter(Rectangle r, const char* label, float lin) {
    static float needle[2] = { 0, 0 };
    const int slot = label[0] == 'I' ? 0 : 1;
    const float db = 20.f * std::log10(std::max(1e-5f, lin));
    const float target = std::clamp((db + 30.f) / 33.f, 0.f, 1.f);      // -30..+3 dB
    needle[slot] += (target - needle[slot]) * 0.25f;                     // needle ballistics
    DrawRectangleRec(Rectangle{ r.x - 3, r.y - 3, r.width + 6, r.height + 6 }, rgb(20, 20, 20));
    DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)r.height, rgb(250, 232, 180), rgb(220, 190, 120));
    const Vector2 pivot{ r.x + r.width * 0.5f, r.y + r.height * 1.05f };
    const float rad = r.height * 0.85f;
    for (int k = 0; k <= 10; ++k) {
        const float a = (-140.f + 100.f * k / 10.f) * DEG2RAD;
        const Vector2 d{ std::cos(a), std::sin(a) };
        DrawLineEx(Vector2{ pivot.x + d.x * rad * 0.82f, pivot.y + d.y * rad * 0.82f }, Vector2{ pivot.x + d.x * rad * 0.92f, pivot.y + d.y * rad * 0.92f },
                   1.5f, k >= 9 ? rgb(190, 20, 10) : rgb(40, 30, 20));
    }
    const float a = (-140.f + 100.f * needle[slot]) * DEG2RAD;
    DrawLineEx(pivot, Vector2{ pivot.x + std::cos(a) * rad * 0.95f, pivot.y + std::sin(a) * rad * 0.95f }, 1.6f, rgb(20, 10, 5));
    text(label, r.x + r.width * 0.5f, r.y + r.height - 16, 11, rgb(60, 40, 20));
    if (lin > 0.98f) DrawCircleV(Vector2{ r.x + r.width - 8, r.y + 8 }, 4, rgb(255, 30, 10));
}

// ── Textures (procedural, drawn once into render targets) ────────────────────
RenderTexture2D gTolex{}, gGrille{}, gBrushed{};
void makeTextures() {
    gTolex = LoadRenderTexture(256, 256);
    BeginTextureMode(gTolex);
    ClearBackground(rgb(18, 18, 19));
    for (int k = 0; k < 2600; ++k) {                   // pebble grain
        const int x = GetRandomValue(0, 255), y = GetRandomValue(0, 255), v = GetRandomValue(8, 40);
        DrawCircle(x, y, (float)GetRandomValue(1, 2), rgb(v, v, v + 2, 180));
    }
    EndTextureMode();
    gGrille = LoadRenderTexture(128, 128);
    BeginTextureMode(gGrille);
    ClearBackground(rgb(52, 40, 30));
    for (int k = -128; k < 256; k += 4) {               // basket weave
        DrawLineEx(Vector2{ (float)k, 0 }, Vector2{ (float)k + 128, 128 }, 1.6f, rgb(150, 125, 85, 150));
        DrawLineEx(Vector2{ (float)k + 128, 0 }, Vector2{ (float)k, 128 }, 1.2f, rgb(25, 18, 12, 160));
    }
    EndTextureMode();
    gBrushed = LoadRenderTexture(512, 64);
    BeginTextureMode(gBrushed);
    ClearBackground(rgb(196, 198, 202));
    for (int y = 0; y < 64; ++y) {
        const int v = GetRandomValue(170, 225);
        DrawLine(0, y, 512, y, rgb(v, v, v + 3, 120));
    }
    EndTextureMode();
}
void tile(RenderTexture2D& t, Rectangle dst, Color tint = WHITE) {
    for (float y = dst.y; y < dst.y + dst.height; y += t.texture.height)
        for (float x = dst.x; x < dst.x + dst.width; x += t.texture.width) {
            const float w = std::min((float)t.texture.width, dst.x + dst.width - x);
            const float h = std::min((float)t.texture.height, dst.y + dst.height - y);
            DrawTextureRec(t.texture, Rectangle{ 0, 0, w, -h }, Vector2{ x, y }, tint);
        }
}
void screw(Vector2 c) {
    DrawCircleGradient(Vector2{ (float)(c.x), (float)(c.y) }, 5, rgb(230, 230, 232), rgb(120, 120, 125));
    DrawLineEx(Vector2{ c.x - 3, c.y - 3 }, Vector2{ c.x + 3, c.y + 3 }, 1.2f, rgb(70, 70, 75));
}

// ── The amp ──────────────────────────────────────────────────────────────────
constexpr float AW = 1700, AH = 1560;   // 41 slots in four rows of 11

void pushCmd(int kind, int a = 0, int b = 0, float f = 0.f);
bool pillButton(Rectangle r, const char* label, bool lit = false, Color litColor = Color{ 245, 170, 60, 255 });
struct Unit { std::string group; std::vector<int> params; };
std::vector<Unit> unitsOf(const char* group, bool splitOnToggle) {
    std::vector<Unit> out;
    for (int i = 0; i < g->paramCount; ++i) {
        if (std::strcmp(g->params[i].group, group) != 0) continue;
        const bool startsUnit = splitOnToggle && (g->params[i].kind == (uint8_t)fxui::Kind::Toggle || std::strcmp(g->params[i].name, "boost_type") == 0);
        if (out.empty() || startsUnit) out.push_back(Unit{ group, {} });
        out.back().params.push_back(i);
    }
    return out;
}

void control(int i, Vector2 c, Color plate, float r = 22) {
    switch ((fxui::Kind)g->params[i].kind) {
        case fxui::Kind::Toggle:   toggleSwitch(i, c, plate); break;
        case fxui::Kind::Selector: selector(i, c, r * 0.75f, plate); break;
        default:                   knob(i, c, r, plate); break;
    }
}

void drawPedal(const Unit& u, Rectangle r, Color body, bool tuner = false) {
    // enclosure
    DrawRectangleRounded(Rectangle{ r.x + 3, r.y + 5, r.width, r.height }, 0.08f, 8, rgb(0, 0, 0, 120));
    DrawRectangleRounded(r, 0.08f, 8, body);
    DrawRectangleRounded(Rectangle{ r.x + 4, r.y + 4, r.width - 8, r.height * 0.45f }, 0.1f, 8, Fade(WHITE, 0.08f));
    int toggle = -1;                       // the pedal's on/off (footswitch)
    std::vector<int> rest;                 // its knobs / selectors
    for (int i : u.params) {
        if (toggle < 0 && g->params[i].kind == (uint8_t)fxui::Kind::Toggle) toggle = i;
        else rest.push_back(i);
    }
    // The OD pedal has no toggle: its type selector's "Off" is the bypass.
    const bool isOd = !u.params.empty() && std::strcmp(g->params[u.params[0]].name, "boost_type") == 0;
    bool on = toggle >= 0 ? valueOf(toggle) >= 0.5f : (isOd ? valueOf(u.params[0]) >= 0.5f : true);
    const char* title = toggle >= 0 ? g->params[toggle].label : (isOd ? "OVERDRIVE" : u.group.c_str());
    // the tuner's window: the note, and a needle for the cents
    float knobTop = r.y + 30;
    if (tuner) {
        const Rectangle win{ r.x + 10, r.y + 10, r.width - 20, 58 };
        DrawRectangleRounded(win, 0.15f, 6, rgb(10, 14, 12));
        // CAL moved: the window says where A4 is; two seconds after the last move it
        // blinks three times and goes back to the note
        int calIdx = -1;
        for (int i : u.params) if (std::strcmp(g->params[i].name, "tuner_cal") == 0) calIdx = i;
        static float calSeen = 1e9f; static double calMoved = -100.0;
        const float calNow = calIdx >= 0 ? valueOf(calIdx) : 0.f;
        if (calSeen > 1e8f) calSeen = calNow;                   // the first frame is not a move
        if (calNow != calSeen || (calIdx >= 0 && gActive == calIdx)) { calSeen = calNow; calMoved = GetTime(); }
        const double since = GetTime() - calMoved;
        if (since < 2.9) {
            const bool show = since < 2.0 || std::fmod(since - 2.0, 0.3) < 0.15;
            if (show) {
                char a4[32]; sprintf_s(a4, "A4 %.1f Hz", 440.0 * std::pow(2.0, calNow / 1200.0));
                char ct[24]; sprintf_s(ct, "%+.0f cents", calNow);
                text(a4, win.x + win.width * 0.5f, win.y + 8, 18, rgb(120, 200, 255));
                text(ct, win.x + win.width * 0.5f, win.y + 34, 13, rgb(120, 170, 210));
            }
        } else if (on && g->tuneHave) {
            // A needle that glides (no twitching), a scale that is wide near the centre where
            // tuning happens, the cents as a number, and a strobe band: it drifts the way the
            // string is off and stands still when it is in tune. Dimmed while the note dies.
            static float needle = 0.f, strobe = 0.f;
            const float c = std::clamp(g->tuneCents, -50.f, 50.f);
            needle += (c - needle) * std::min(1.f, GetFrameTime() * 14.f);
            strobe += needle * GetFrameTime() * 0.6f;
            const bool inTune = std::fabs(needle) < 2.f, held = g->tuneHeld != 0;
            const float dimA = held ? 0.45f : 1.f;
            const Color good = Fade(rgb(90, 255, 140), dimA), off = Fade(rgb(255, 170, 70), dimA);
            const float mx = win.x + win.width * 0.5f, half = win.width * 0.44f;
            auto xOf = [&](float cents) {   // square-root scale: 1 cent is easy to see near 0
                const float u = std::sqrt(std::fabs(cents) / 50.f); return mx + (cents < 0 ? -u : u) * half; };
            text(g->tuneNote, mx, win.y + 2, 22, inTune ? good : off);
            char cs[16]; sprintf_s(cs, "%+.1f", needle);
            text(cs, win.x + win.width - 6, win.y + 6, 12, Fade(rgb(226, 220, 205), dimA), 1);
            char hzs[16]; sprintf_s(hzs, "%.1f Hz", g->tuneHz);
            text(hzs, win.x + 6, win.y + 6, 11, Fade(rgb(140, 136, 126), dimA), -1);
            const float my = win.y + 36;
            for (const float t : { -50.f, -25.f, -10.f, -5.f, -2.f, 0.f, 2.f, 5.f, 10.f, 25.f, 50.f })   // the scale's ticks
                DrawLineEx(Vector2{ xOf(t), my - (t == 0 ? 7.f : 3.f) }, Vector2{ xOf(t), my + (t == 0 ? 7.f : 3.f) }, 1.f, rgb(110, 120, 115));
            DrawRectangleRec(Rectangle{ xOf(-2.f), my - 1, xOf(2.f) - xOf(-2.f), 2 }, Fade(rgb(90, 255, 140), 0.5f));   // the in-tune zone
            DrawLineEx(Vector2{ xOf(needle), my - 9 }, Vector2{ xOf(needle), my + 9 }, 3.f, inTune ? good : off);
            const Rectangle band{ win.x + 8, win.y + win.height - 11, win.width - 16, 6 };   // strobe
            BeginScissorMode((int)(band.x * gCam.zoom + gCam.offset.x), (int)(band.y * gCam.zoom + gCam.offset.y), (int)(band.width * gCam.zoom), (int)(band.height * gCam.zoom));
            const float period = 14.f, shift = std::fmod(strobe * period, period);
            for (float x = band.x - period + shift; x < band.x + band.width; x += period)
                DrawRectangleRec(Rectangle{ x, band.y, period * 0.5f, band.height }, inTune ? good : Fade(off, 0.8f));
            EndScissorMode();
        } else text(on ? "--" : "off", win.x + win.width * 0.5f, win.y + 18, 18, rgb(80, 100, 90));
        knobTop = win.y + win.height + 22;
    }
    // knobs: up to three a row, small
    const int perRow = std::max(1, std::min(3, (int)rest.size()));
    const float cell = (r.width - 12) / perRow;
    const int nRows = ((int)rest.size() + perRow - 1) / perRow;   // the rows share the room above the name plate: three rows (modulation's series knobs, SINH's series) are packed closer
    const float pitch = nRows > 2 ? std::clamp((r.y + r.height - 60.f - 48.f - (knobTop + 14.f)) / (float)(nRows - 1), 34.f, 62.f) : 62.f;
    for (size_t k = 0; k < rest.size(); ++k) {
        const int row = (int)k / perRow, col = (int)k % perRow;
        const int inRow = std::min(perRow, (int)rest.size() - row * perRow);
        const float rowW = cell * inRow;
        const Vector2 c{ r.x + (r.width - rowW) * 0.5f + cell * (col + 0.5f), knobTop + 14 + row * pitch };
        const fxui::Param& p = g->params[rest[k]];
        if (p.kind == (uint8_t)fxui::Kind::Selector) { gCompactSel = true; selector(rest[k], c, 10, body); gCompactSel = false; }
        else knob(rest[k], c, 11, body, false);
    }
    // name plate, LED, footswitch
    DrawRectangleRounded(Rectangle{ r.x + 8, r.y + r.height - 60, r.width - 16, 20 }, 0.3f, 6, rgb(240, 236, 225));
    text(title, r.x + r.width * 0.5f, r.y + r.height - 57, 13, rgb(25, 25, 25));
    const Vector2 led{ r.x + r.width * 0.5f - 26, r.y + r.height - 20 };
    if (on) DrawCircleGradient(Vector2{ led.x, led.y }, 11, rgb(255, 30, 20, 120), rgb(255, 0, 0, 0));
    DrawCircleV(led, 4.f, on ? rgb(255, 50, 30) : rgb(70, 10, 10));
    const Vector2 fs{ r.x + r.width * 0.5f + 6, r.y + r.height - 20 };
    DrawCircleGradient(Vector2{ fs.x, fs.y }, 11, rgb(235, 235, 240), rgb(110, 110, 118));
    DrawRing(fs, 7.5f, 11, 0, 360, 32, rgb(90, 90, 96));
    if (hitCircle(fs, 13) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (toggle >= 0) send(toggle, on ? 0.f : 1.f);
        else if (isOd) send(u.params[0], on ? 0.f : 1.f);
    }
    if (hitCircle(fs, 13)) gHot = toggle >= 0 ? toggle : (isOd ? u.params[0] : -1);
}

// ── Presets: the settings panel ─────────────────────────────────────────────
bool gPresetsOpen = std::getenv("LEPP_FXUI_PRESETS") != nullptr;   // tests can open it
char gPresetName[48] = "";
void drawPresets(float W, float Hh) {
    const Rectangle btn{ W - 330, 4, 160, 26 };
    if (pillButton(btn, gPresetsOpen ? "CLOSE SETTINGS" : "SETTINGS", gPresetsOpen, rgb(120, 200, 255))) gPresetsOpen = !gPresetsOpen;
    {   // FREEZE: lock everything as it is now; remembered after a restart
        const Rectangle fb{ btn.x - 128, btn.y, 120, btn.height };
        if (pillButton(fb, g->frozen ? "FROZEN" : "FREEZE", g->frozen != 0, rgb(130, 190, 255))) pushCmd(fxui::AmpFreeze, 0, g->frozen ? 0 : 1);
        if (g->frozen) {   // a padlock on the button
            DrawRectangleRounded(Rectangle{ fb.x + 10, fb.y + 11, 12, 9 }, 0.2f, 4, rgb(20, 30, 50));
            DrawRing(Vector2{ fb.x + 16, fb.y + 11 }, 3.0f, 4.6f, 180, 360, 12, rgb(20, 30, 50));
        }
    }
    if (!gPresetsOpen) return;
    const Rectangle p{ W - 560, 36, 540, std::min(520.f, Hh - 46.f) };
    DrawRectangleRounded(Rectangle{ p.x + 4, p.y + 6, p.width, p.height }, 0.04f, 8, rgb(0, 0, 0, 160));
    DrawRectangleRounded(p, 0.04f, 8, rgb(26, 27, 31));
    DrawRectangleRoundedLinesEx(p, 0.04f, 8, 2.f, rgb(90, 92, 100));
    text("PRESETS", p.x + 20, p.y + 16, 20, rgb(235, 235, 240), -1);
    text(g->chainCount > 0 ? "Every knob and the pedal order. Kept on this computer, for you." : "Every setting. Kept on this computer, for you.", p.x + 20, p.y + 44, 13, rgb(160, 162, 170), -1);
    // the name being typed
    const Rectangle field{ p.x + 20, p.y + 70, 330, 32 };
    DrawRectangleRounded(field, 0.2f, 6, rgb(10, 11, 13));
    DrawRectangleRoundedLinesEx(field, 0.2f, 6, 1.5f, rgb(120, 200, 255));
    for (int ch = GetCharPressed(); ch > 0; ch = GetCharPressed()) {
        const size_t len = std::strlen(gPresetName);
        if (ch >= 32 && ch < 127 && len + 1 < sizeof(gPresetName)) { gPresetName[len] = (char)ch; gPresetName[len + 1] = 0; }
    }
    if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && gPresetName[0]) gPresetName[std::strlen(gPresetName) - 1] = 0;
    const bool caret = std::fmod(GetTime(), 1.0) < 0.5;
    char shown[64]; sprintf_s(shown, "%s%s", gPresetName, caret ? "|" : "");
    text(gPresetName[0] || caret ? shown : "type a name", field.x + 10, field.y + 8, 15, gPresetName[0] ? rgb(235, 235, 240) : rgb(110, 112, 120), -1);
    const auto store = [&] { strncpy_s(g->ampPresetName, sizeof(g->ampPresetName), gPresetName, _TRUNCATE); pushCmd(fxui::AmpPresetStore); };
    if (pillButton(Rectangle{ p.x + 360, p.y + 70, 160, 32 }, "STORE CURRENT", false, rgb(90, 210, 120)) && gPresetName[0]) store();
    // to and from a file: take your sound to another computer
    if (pillButton(Rectangle{ p.x + p.width - 270, p.y + 12, 120, 28 }, "IMPORT...")) pushCmd(fxui::AmpPresetImport);
    if (pillButton(Rectangle{ p.x + p.width - 142, p.y + 12, 120, 28 }, "EXPORT...")) pushCmd(fxui::AmpPresetExport);
    if (IsKeyPressed(KEY_ENTER) && gPresetName[0]) store();
    // the list
    float y = p.y + 118;
    if (g->ampPresetCount == 0) text("No presets yet.", p.x + 20, y + 6, 14, rgb(130, 132, 140), -1);
    for (int k = 0; k < g->ampPresetCount && y < p.y + p.height - 70; ++k, y += 34) {
        const Rectangle row{ p.x + 14, y, p.width - 28, 30 };
        if (hit(row)) DrawRectangleRounded(row, 0.2f, 6, rgb(38, 40, 46));
        text(g->presetList[k], row.x + 8, row.y + 7, 15, rgb(225, 225, 230), -1);
        if (pillButton(Rectangle{ row.x + row.width - 190, row.y + 2, 90, 26 }, "LOAD", false, rgb(120, 200, 255))) pushCmd(fxui::AmpPresetLoad, k);
        if (pillButton(Rectangle{ row.x + row.width - 94, row.y + 2, 90, 26 }, "DELETE", false, rgb(230, 90, 80))) pushCmd(fxui::AmpPresetDelete, k);
    }
    text(g->presetStatus, p.x + 20, p.y + p.height - 54, 13, rgb(140, 220, 160), -1);
    text(g->presetDir, p.x + 20, p.y + p.height - 30, 11, rgb(110, 112, 120), -1);
}

#include "FxUiGuide.inl"

void drawAmp() {
    // the presets panel sits on top: what is under it must not take its clicks
    struct Guard { Guard() { gNoInput = gGuideOpen || (gPresetsOpen && CheckCollisionPointRec(gMouse, Rectangle{ AW - 560, 4, 540, 552 })); } ~Guard() { gNoInput = false; } } guard;
    ClearBackground(rgb(12, 12, 14));
    // ── Head cabinet (tolex) ──
    const Rectangle head{ 20, 16, AW - 40, 440 };
    DrawRectangleRounded(Rectangle{ head.x + 6, head.y + 10, head.width, head.height }, 0.04f, 8, rgb(0, 0, 0, 160));
    tile(gTolex, head);
    DrawRectangleLinesEx(head, 3, rgb(40, 40, 42));
    for (Vector2 c : { Vector2{ head.x + 14, head.y + 14 }, Vector2{ head.x + head.width - 14, head.y + 14 },
                       Vector2{ head.x + 14, head.y + head.height - 14 }, Vector2{ head.x + head.width - 14, head.y + head.height - 14 } }) {
        DrawCircleGradient(Vector2{ (float)(c.x), (float)(c.y) }, 11, rgb(210, 210, 215), rgb(90, 90, 95));     // chrome corners
    }
    // grille + piping + logo
    const Rectangle grille{ head.x + 34, head.y + 30, head.width - 68, 150 };
    tile(gGrille, grille);
    DrawRectangleLinesEx(Rectangle{ grille.x - 4, grille.y - 4, grille.width + 8, grille.height + 8 }, 3, rgb(225, 210, 170));
    const Rectangle logo{ head.x + head.width * 0.5f - 130, grille.y + 44, 260, 62 };
    DrawRectangleRounded(Rectangle{ logo.x + 3, logo.y + 4, logo.width, logo.height }, 0.3f, 8, rgb(0, 0, 0, 120));
    DrawRectangleRounded(logo, 0.3f, 8, rgb(30, 22, 14));
    DrawRectangleRoundedLinesEx(logo, 0.3f, 8, 2.f, rgb(230, 195, 110));
    text("LEPP", logo.x + logo.width * 0.5f, logo.y + 8, 40, rgb(240, 205, 120));
    text(g->title + 6 /* skip "LEPP  " */, logo.x + logo.width * 0.5f, logo.y + logo.height + 10, 13, rgb(225, 210, 170));

    // ── Gold faceplate ──
    const Rectangle face{ head.x + 34, grille.y + grille.height + 18, head.width - 68, 220 };
    const Color gold = rgb(214, 182, 112);
    DrawRectangleGradientV((int)face.x, (int)face.y, (int)face.width, (int)face.height, rgb(236, 210, 150), rgb(190, 156, 90));
    tile(gBrushed, face, rgb(255, 230, 170, 60));
    DrawRectangleLinesEx(face, 2, rgb(120, 90, 40));
    for (Vector2 c : { Vector2{ face.x + 10, face.y + 10 }, Vector2{ face.x + face.width - 10, face.y + 10 },
                       Vector2{ face.x + 10, face.y + face.height - 10 }, Vector2{ face.x + face.width - 10, face.y + face.height - 10 } }) screw(c);

    // pilot light + meters on the left
    const Vector2 pilot{ face.x + 44, face.y + 60 };
    DrawCircleGradient(Vector2{ (float)(pilot.x), (float)(pilot.y) }, 30, rgb(255, 60, 20, 120), rgb(255, 0, 0, 0));
    DrawCircleV(pilot, 13, rgb(60, 0, 0));
    DrawCircleGradient(Vector2{ (float)(pilot.x - 2), (float)(pilot.y - 2) }, 11, rgb(255, 120, 80), rgb(200, 20, 10));
    text("POWER", pilot.x, pilot.y + 24, 11, rgb(60, 40, 15));
    vuMeter(Rectangle{ face.x + 18, face.y + 110, 92, 46 }, "IN", g->meterIn);
    vuMeter(Rectangle{ face.x + 18, face.y + 164, 92, 46 }, "OUT", g->meterOut);

    // three head sections, two rows of controls each, divided by engraved lines
    const char* headGroups[] = { "PREAMP", "TONE STACK", "POWER AMP" };
    std::vector<int> row[3];
    int total = 0;
    for (int s = 0; s < 3; ++s) { for (const Unit& u : unitsOf(headGroups[s], false)) row[s] = u.params; total += ((int)row[s].size() + 1) / 2; }
    float x = face.x + 140;
    const float avail = face.width - 160;
    const float cell = avail / std::max(1, total);
    for (int s = 0; s < 3; ++s) {
        const float x0 = x;
        const int cols = ((int)row[s].size() + 1) / 2;
        for (size_t k = 0; k < row[s].size(); ++k)
            control(row[s][k], Vector2{ x + cell * ((int)k % std::max(1, cols) + 0.5f), face.y + ((int)k < cols ? 66.f : 164.f) }, gold, 20);
        x += cell * cols;
        text(headGroups[s], (x0 + x) * 0.5f, face.y + 14, 14, rgb(70, 45, 15));
        if (s < 2) DrawLineEx(Vector2{ x, face.y + 22 }, Vector2{ x, face.y + face.height - 22 }, 1.5f, rgb(120, 90, 40, 160));
    }

    // ── Pedalboard: the whole signal chain, in order, the amp a card in it ──
    const float cabW = 345;       // 18 controls, three a row
    const Rectangle board{ 20, head.y + head.height + 24, AW - 40 - cabW - 14, AH - head.height - 70 };
    DrawRectangleRounded(board, 0.02f, 8, rgb(36, 36, 40));
    for (float yy = board.y + 30; yy < board.y + board.height - 10; yy += 26)   // velcro rails
        DrawRectangle((int)board.x + 10, (int)yy, (int)board.width - 20, 14, rgb(28, 28, 31));
    std::vector<Unit> all = unitsOf("PEDALS", true);
    for (const Unit& u : unitsOf("EFFECTS", true)) all.push_back(u);
    // Which pedal a unit is: its first control's name up to the "_" ("boost_type" is the overdrive).
    const auto keyOf = [&](const Unit& u) -> std::string {
        const std::string n = g->params[u.params[0]].name;
        if (n.rfind("boost", 0) == 0) return "od";
        return n.substr(0, n.find('_'));
    };
    struct Slot { std::string key; int unit; };
    std::vector<Slot> chain;
    if (g->chainCount > 0) {
        for (int k = 0; k < g->chainCount && k < fxui::kMaxChain; ++k) {
            const std::string key = g->chainKey[k];
            int unit = -1;
            for (size_t u = 0; u < all.size(); ++u) if (keyOf(all[u]) == key) unit = (int)u;
            if (key == "amp" || unit >= 0) chain.push_back({ key, unit });
        }
    } else for (size_t u = 0; u < all.size(); ++u) chain.push_back({ keyOf(all[u]), (int)u });
    const auto colorOf = [&](const std::string& k) {
        static const std::pair<const char*, Color> c[] = {
            { "comp", rgb(40, 90, 170) }, { "wah", rgb(30, 30, 34) }, { "od", rgb(30, 140, 70) }, { "fuzz", rgb(170, 40, 40) },
            { "oct", rgb(200, 150, 30) }, { "mod", rgb(120, 60, 160) }, { "delay", rgb(30, 160, 170) }, { "reverb", rgb(90, 90, 100) },
            { "ngate", rgb(60, 60, 66) }, { "cboost", rgb(210, 200, 60) }, { "tuner", rgb(24, 24, 28) }, { "vol", rgb(70, 70, 76) },
            { "whammy", rgb(190, 30, 60) }, { "harm", rgb(60, 120, 200) }, { "envf", rgb(220, 110, 30) }, { "vibe", rgb(110, 40, 120) },
            { "rotary", rgb(140, 90, 50) }, { "ring", rgb(40, 140, 120) }, { "crush", rgb(120, 140, 40) }, { "tape", rgb(150, 120, 80) },
            { "shim", rgb(110, 150, 210) }, { "acou", rgb(176, 124, 72) }, { "talk", rgb(200, 60, 130) },
            { "sinh", rgb(24, 34, 78) }, { "dop", rgb(80, 196, 222) },
            { "fold", rgb(30, 80, 120) }, { "cheb", rgb(52, 64, 140) }, { "fnx", rgb(76, 52, 128) }, { "zpl", rgb(22, 100, 128) },   // the math pedals: blues and violets
            { "lor", rgb(150, 44, 96) }, { "gli", rgb(205, 84, 40) }, { "grn", rgb(64, 138, 84) }, { "spc", rgb(94, 156, 176) }, { "string", rgb(124, 94, 54) }, { "cor", rgb(166, 164, 62) },   // chaos and texture
            { "htr", rgb(122, 80, 52) }, { "swl", rgb(72, 112, 152) }, { "revdly", rgb(104, 82, 144) }, { "drop", rgb(62, 62, 114) }, { "dist", rgb(150, 24, 24) }, { "chorus", rgb(20, 120, 140) }, { "fshift", rgb(110, 60, 160) }, { "tzf", rgb(150, 90, 20) }, { "ladder", rgb(170, 60, 40) }, { "box", rgb(120, 128, 96) }, { "apan", rgb(40, 110, 150) }, { "loop", rgb(150, 40, 60) }, { "bbd", rgb(100, 70, 30) }, { "opto", rgb(190, 175, 140) }, { "ph90", rgb(220, 120, 20) } };   // sinh(z): midnight blue (the complex plane), doppler: sky
        for (const auto& e : c) if (k == e.first) return e.second;
        return rgb(80, 80, 86);
    };
    text("IN  >  the sound goes left to right, row by row  >  OUT.   Drag a pedal by its body to move it.", board.x + 16, board.y + 8, 12, rgb(170, 170, 178), -1);
    const int n = (int)chain.size();
    const int boardRows = n > 30 ? 4 : 3;   // 27 slots fit in three rows, 41 need four
    const int perRow = std::max(1, (n + boardRows - 1) / boardRows);
    const float pw = (board.width - 24) / perRow - 8, ph = (board.height - 40) / (float)boardRows - 8;
    const auto slotRect = [&](int k) { const int r = k / perRow, c = k % perRow; return Rectangle{ board.x + 14 + c * (pw + 8), board.y + 30 + r * (ph + 8), pw, ph }; };
    // Dragging: the pedal follows the mouse, faded; the others make room where it hovers.
    static int dragFrom = -1;
    static Vector2 grabOff{};
    static bool moved = false;
    int dropAt = -1;
    if (dragFrom >= n) dragFrom = -1;
    if (dragFrom >= 0) {
        float best = 1e9f;
        for (int k = 0; k < n; ++k) {
            const Rectangle r = slotRect(k);
            const float dx = gMouse.x - (r.x + r.width * 0.5f), dy = gMouse.y - (r.y + r.height * 0.5f), d = dx * dx + dy * dy;
            if (d < best) { best = d; dropAt = k; }
        }
        if (std::fabs(gMouse.x - grabOff.x) > 4 || std::fabs(gMouse.y - grabOff.y) > 4) moved = true;
    }
    std::vector<int> shown(n);   // which chain entry each place shows, with the drag applied
    for (int k = 0; k < n; ++k) shown[k] = k;
    if (dragFrom >= 0 && dropAt >= 0 && dropAt != dragFrom) {
        shown.erase(shown.begin() + dragFrom);
        shown.insert(shown.begin() + dropAt, dragFrom);
    }
    const auto drawSlot = [&](int idx, Rectangle r) {
        const Slot& s = chain[(size_t)idx];
        if (s.key == "amp") {   // what is before it feeds the amp's input; after it, its loop
            DrawRectangleRounded(r, 0.08f, 8, rgb(52, 40, 26));
            DrawRectangleRoundedLinesEx(r, 0.08f, 8, 2.f, rgb(214, 182, 112));
            text("AMP", r.x + r.width * 0.5f, r.y + r.height * 0.5f - 20, 26, rgb(240, 205, 120));
            text("the head above", r.x + r.width * 0.5f, r.y + r.height * 0.5f + 12, 11, rgb(214, 182, 112));
        } else drawPedal(all[(size_t)s.unit], r, colorOf(s.key), s.key == "tuner");
    };
    for (int k = 0; k < n; ++k) {
        const Rectangle r = slotRect(k);
        if (shown[k] == dragFrom) {   // the gap it would land in
            DrawRectangleRounded(r, 0.08f, 8, rgb(255, 200, 80, 30));
            DrawRectangleRoundedLinesEx(r, 0.08f, 8, 2.f, rgb(255, 200, 80));
            continue;
        }
        drawSlot(shown[k], r);
        // grab a pedal by its body: not on a knob, a selector or a footswitch
        if (dragFrom < 0 && gActive < 0 && gHot < 0 && hit(r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            dragFrom = shown[k]; grabOff = gMouse; moved = false;
        }
    }
    if (dragFrom >= 0) {
        const Rectangle home = slotRect(dragFrom);
        const Rectangle at{ gMouse.x - (grabOff.x - home.x), gMouse.y - (grabOff.y - home.y), pw, ph };
        gNoInput = true;
        drawSlot(dragFrom, at);
        DrawRectangleRounded(at, 0.08f, 8, rgb(36, 36, 40, 120));   // faded
        gNoInput = false;
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            if (moved && dropAt >= 0 && dropAt != dragFrom) pushCmd(fxui::AmpMove, dragFrom, dropAt);
            dragFrom = -1;
        }
    }

    // The CPU of this module (the amp and its pedals only), in the free tail of the last row of the pedalboard.
    { const int total = boardRows * perRow, row = n / perRow, last = std::min(total - 1, (row + 1) * perRow - 1);
      if (n < total && last - n + 1 >= 2) { const Rectangle a0 = slotRect(n), b0 = slotRect(last); cpuGraph(Rectangle{ a0.x + 8, a0.y + 8, b0.x + b0.width - a0.x - 16, a0.height - 16 }, g); } }

    // ── Cabinet panel: the speaker, its controls two a row ──
    const Rectangle cab{ board.x + board.width + 14, board.y, cabW, board.height };
    tile(gTolex, cab);
    DrawRectangleLinesEx(cab, 3, rgb(40, 40, 42));
    const Rectangle cloth{ cab.x + 12, cab.y + 12, cab.width - 24, 96 };
    tile(gGrille, cloth);
    const Vector2 cone{ cloth.x + cloth.width * 0.5f, cloth.y + cloth.height * 0.5f };
    const float cr = std::min(cloth.width, cloth.height) * 0.42f;
    const float pulse = std::clamp(g->meterOut, 0.f, 1.f) * 3.f;   // the speaker moves with the output
    DrawCircleGradient(Vector2{ cone.x, cone.y }, cr + pulse, rgb(30, 22, 16, 160), rgb(0, 0, 0, 0));
    DrawRing(cone, cr * 0.25f, cr * 0.32f + pulse * 0.3f, 0, 360, 48, rgb(20, 15, 10, 140));
    text("CABINET", cab.x + 70, cloth.y + cloth.height + 8, 15, rgb(225, 210, 170));
    std::vector<int> cabParams;
    for (const Unit& u : unitsOf("CABINET", false)) cabParams = u.params;
    const Color cabPlate = rgb(210, 200, 175);
    const Rectangle cp{ cab.x + 12, cloth.y + cloth.height + 34, cab.width - 24, cab.y + cab.height - (cloth.y + cloth.height + 34) - 12 };
    DrawRectangleRec(cp, cabPlate);
    const int per = cabParams.size() > 12 ? 3 : 2;
    const float cw = cp.width / per, rh = std::min(96.f, cp.height / std::max(1.f, std::ceil(cabParams.size() / (float)per)));
    for (size_t k = 0; k < cabParams.size(); ++k)
        control(cabParams[k], Vector2{ cp.x + cw * ((int)k % per + 0.5f), cp.y + rh * 0.5f + ((int)k / per) * rh }, cabPlate, 17);

    // ── Tap tempo footswitch (or Space) ──
    const Vector2 tap{ cab.x + cab.width - 34, cloth.y + cloth.height + 18 };
    static int flash = 0;
    DrawCircleGradient(tap, 14, rgb(235, 235, 240), rgb(100, 100, 108));
    DrawRing(tap, 10, 14, 0, 360, 32, rgb(80, 80, 86));
    if (flash > 0) { DrawCircleGradient(tap, 24, rgb(80, 200, 255, 120), rgb(0, 0, 0, 0)); --flash; }
    text("TAP", tap.x - 34, tap.y - 7, 12, rgb(225, 210, 170));
    if (hitCircle(tap, 16) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { g->tapCount = g->tapCount + 1; flash = 8; }
}

// ── The EQ rack ──────────────────────────────────────────────────────────────
constexpr float EW = 1180, EH = 560;

void fader(int i, Rectangle track) {
    const fxui::Param& p = g->params[i];
    continuousInput(i, hit(Rectangle{ track.x - 18, track.y - 10, track.width + 36, track.height + 20 }), track.height);
    const float t = (valueOf(i) - p.lo) / std::max(1e-6f, p.hi - p.lo);
    DrawRectangleRec(track, rgb(14, 14, 16));
    DrawRectangleLinesEx(track, 1, rgb(80, 80, 86));
    for (int k = 0; k <= 6; ++k) {                       // dB marks: +15 .. -15
        const float y = track.y + track.height * k / 6.f;
        DrawLineEx(Vector2{ track.x - 12, y }, Vector2{ track.x - 4, y }, k == 3 ? 2.f : 1.f, rgb(40, 40, 44));
    }
    const float zeroY = track.y + track.height * 0.5f, capY = track.y + track.height * (1 - t);
    const float lit = std::fabs(capY - zeroY);
    DrawRectangle((int)track.x + 1, (int)std::min(capY, zeroY), (int)track.width - 2, (int)lit, valueOf(i) >= 0 ? rgb(255, 150, 40, 170) : rgb(60, 170, 255, 170));
    const Rectangle cap{ track.x - 14, capY - 9, track.width + 28, 18 };
    DrawRectangleRounded(Rectangle{ cap.x + 2, cap.y + 3, cap.width, cap.height }, 0.3f, 6, rgb(0, 0, 0, 120));
    DrawRectangleGradientV((int)cap.x, (int)cap.y, (int)cap.width, (int)cap.height, rgb(235, 235, 238), rgb(150, 150, 156));
    DrawLineEx(Vector2{ cap.x + 3, capY }, Vector2{ cap.x + cap.width - 3, capY }, 2.f, rgb(30, 30, 30));
    text(p.label, track.x + track.width * 0.5f, track.y + track.height + 14, 13, rgb(30, 30, 34));
}

void drawEq() {
    struct Guard { Guard() { gNoInput = gPresetsOpen && CheckCollisionPointRec(gMouse, Rectangle{ EW - 560, 4, 540, EH - 10 }); } ~Guard() { gNoInput = false; } } guard;
    ClearBackground(rgb(20, 20, 22));
    const Rectangle rack{ 10, 10, EW - 20, EH - 20 };
    tile(gBrushed, rack);
    DrawRectangleLinesEx(rack, 2, rgb(90, 90, 96));
    // rack ears
    for (float y : { rack.y + 40.f, rack.y + rack.height - 40.f }) { DrawRectangleRounded(Rectangle{ rack.x + 8, y - 12, 14, 24 }, 0.9f, 6, rgb(25, 25, 28)); DrawRectangleRounded(Rectangle{ rack.x + rack.width - 22, y - 12, 14, 24 }, 0.9f, 6, rgb(25, 25, 28)); }
    text("LEPP", rack.x + 70, rack.y + 18, 30, rgb(30, 30, 34));
    text("10-BAND EQUALIZER", rack.x + 70, rack.y + 52, 13, rgb(60, 60, 66));

    // response display
    const Rectangle disp{ rack.x + 200, rack.y + 20, rack.width - 420, 170 };
    DrawRectangleRec(Rectangle{ disp.x - 4, disp.y - 4, disp.width + 8, disp.height + 8 }, rgb(10, 10, 12));
    DrawRectangleGradientV((int)disp.x, (int)disp.y, (int)disp.width, (int)disp.height, rgb(8, 22, 18), rgb(2, 10, 8));
    auto xOf = [&](float hz) { return disp.x + disp.width * (float)(std::log10(hz / 20.0) / 3.0); };
    auto yOf = [&](float db) { return disp.y + disp.height * 0.5f - db / 18.f * disp.height * 0.5f; };
    for (float hz : { 50.f, 100.f, 200.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f }) {
        DrawLineEx(Vector2{ xOf(hz), disp.y }, Vector2{ xOf(hz), disp.y + disp.height }, 1, rgb(40, 90, 70, 90));
        char b[16]; if (hz >= 1000) sprintf_s(b, "%gk", hz / 1000); else sprintf_s(b, "%g", hz);
        text(b, xOf(hz), disp.y + disp.height - 14, 10, rgb(90, 200, 150, 160));
    }
    for (float db : { -12.f, -6.f, 0.f, 6.f, 12.f })
        DrawLineEx(Vector2{ disp.x, yOf(db) }, Vector2{ disp.x + disp.width, yOf(db) }, db == 0 ? 1.5f : 1.f, rgb(40, 90, 70, db == 0 ? 160 : 80));
    Vector2 prev{};
    for (int k = 0; k < fxui::kCurvePoints; ++k) {
        const Vector2 pt{ xOf(fxui::curveHz(k)), std::clamp(yOf(g->curveDb[k]), disp.y, disp.y + disp.height) };
        if (k) {
            DrawLineEx(prev, pt, 6.f, rgb(80, 255, 170, 40));
            DrawLineEx(prev, pt, 2.2f, rgb(140, 255, 200));
        }
        prev = pt;
    }
    // meters next to the display
    for (int m = 0; m < 2; ++m) {
        const float lin = m ? g->meterOut : g->meterIn;
        const float t = std::clamp((20.f * std::log10(std::max(1e-5f, lin)) + 48.f) / 51.f, 0.f, 1.f);
        const Rectangle bar{ disp.x + disp.width + 24 + m * 26.f, disp.y, 16, disp.height };
        DrawRectangleRec(bar, rgb(10, 10, 12));
        for (int s = 0; s < 24; ++s) {
            const float st = (s + 1) / 24.f;
            const Color c = st > 0.94f ? rgb(255, 40, 30) : st > 0.8f ? rgb(255, 200, 40) : rgb(60, 230, 110);
            DrawRectangle((int)bar.x + 2, (int)(bar.y + bar.height - st * bar.height + 1), 12, (int)(bar.height / 24 - 2), st <= t ? c : Fade(c, 0.12f));
        }
        text(m ? "OUT" : "IN", bar.x + 8, bar.y + bar.height + 6, 11, rgb(30, 30, 34));
    }

    // fader bank
    int bands[10]; int nb = 0;
    for (int i = 0; i < g->paramCount && nb < 10; ++i) if (std::strcmp(g->params[i].group, "BANDS") == 0) bands[nb++] = i;
    const float fx0 = rack.x + 200, fw = (rack.width - 420) / std::max(1, nb);
    for (int k = 0; k < nb; ++k) fader(bands[k], Rectangle{ fx0 + fw * (k + 0.5f) - 4, rack.y + 230, 8, 230 });

    // shape section on the right
    std::vector<int> shape;
    for (int i = 0; i < g->paramCount; ++i) if (std::strcmp(g->params[i].group, "SHAPE") == 0) shape.push_back(i);
    const Color plate = rgb(200, 202, 206);
    float yy = rack.y + 250;
    for (size_t k = 0; k < shape.size(); ++k) {
        const Vector2 c{ rack.x + rack.width - 150 + ((int)k % 2) * 90.f, yy + ((int)k / 2) * 100.f };
        control(shape[k], c, plate, 22);
    }
    // HUM remover: the empty column under the title (mains frequency + how many multiples)
    {
        std::vector<int> hum;
        for (int i = 0; i < g->paramCount; ++i) if (std::strcmp(g->params[i].group, "HUM") == 0) hum.push_back(i);
        if (!hum.empty()) {
            const Rectangle box{ rack.x + 40, rack.y + 230, 130, 260 };
            DrawRectangleRounded(box, 0.08f, 6, rgb(185, 187, 192));
            DrawRectangleRoundedLinesEx(box, 0.08f, 6, 1.5f, rgb(120, 120, 126));
            text("HUM REMOVER", box.x + box.width * 0.5f, box.y + 10, 12, rgb(40, 40, 46));
            for (size_t k = 0; k < hum.size(); ++k) control(hum[k], Vector2{ box.x + box.width * 0.5f, box.y + 70 + (float)k * 110.f }, plate, 22);
        }
    }
    for (Vector2 c : { Vector2{ rack.x + 34, rack.y + 14 }, Vector2{ rack.x + rack.width - 34, rack.y + 14 },
                       Vector2{ rack.x + 34, rack.y + rack.height - 14 }, Vector2{ rack.x + rack.width - 34, rack.y + rack.height - 14 } }) screw(c);
}

constexpr float GuitarW = 1500, GuitarH = 860, FretW = 1400, FretH = 800, KeysW = 1300, KeysH = 730,
                MidiW = 1400, MidiH = 720, DrumW = 1240, DrumH = 640, ScopeW = 1000, ScopeH = 420, PanelW = 1240, PanelH = 620;
#include "FxUiInstruments.inl"
#include "FxUiGuitar3D.inl"

void drawTooltip() {
    const int i = gActive >= 0 ? gActive : gHot;
    if (i < 0) return;
    const std::string s = std::string(g->params[i].label) + "  " + fmtValue(g->params[i], valueOf(i));
    const Vector2 m = MeasureTextEx(gFont, s.c_str(), 14, 0.8f);
    const Rectangle r{ gMouse.x + 14, gMouse.y - 30, m.x + 14, 22 };
    DrawRectangleRounded(r, 0.3f, 6, rgb(10, 10, 12, 230));
    text(s.c_str(), r.x + 7, r.y + 4, 14, rgb(255, 225, 150), -1);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    g = fxuiOpenShared(argv[1]);
    if (!g) return 2;
    unsigned long parentPid = 0;
    if (const char* u = std::strstr(argv[1], "FXUI_")) parentPid = std::strtoul(u + 5, nullptr, 10);

    const std::string screen = g->screen;
    const bool isAmp = screen == "amp";
    float DW = EW, DH = EH;
    if (isAmp) { DW = AW; DH = AH; }
    else if (screen == "guitar") { DW = GuitarW; DH = GuitarH; }
    else if (screen == "fret") { DW = FretW; DH = FretH; }
    else if (screen == "keys") { DW = KeysW; DH = KeysH; }
    else if (screen == "midi") { DW = MidiW; DH = MidiH; }
    else if (screen == "drums") { DW = DrumW; DH = DrumH; }
    else if (screen == "scope") { DW = ScopeW; DH = ScopeH; }
    else if (screen == "sf") { DW = SfW; DH = SfH; }
    else if (screen == "leppew") { DW = LewW; DH = LewH; }
    else if (screen == "soundcard") { DW = CardW; DH = CardH; }
    else if (screen == "panel") { DW = PanelW; DH = gPanelH = g->paramCount <= 13 ? 360.f : g->paramCount <= 24 ? PanelH : 900.f; }
    constexpr float kDeckH = 30.f;   // only the slim strip: the drawer opens over the screen when clicked
    if (g->deckPresent) DH += kDeckH;   // the screen's own canvas stays as it was, the strip goes below it
    for (int i = 0; i < g->paramCount; ++i) gDefault[i] = gLocal[i] = g->params[i].value;

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow((int)(DW * (DH > 760 ? 0.85f : 1.f)), (int)(DH * (DH > 760 ? 0.85f : 1.f)), g->title);
    SetWindowMinSize(480, 300);
    SetTargetFPS(60);
    {   // ASCII, accents and Greek: device names can be in any of them
        std::vector<int> cp;
        for (int c = 32; c < 127; ++c) cp.push_back(c);
        for (int c = 0xA0; c < 0x180; ++c) cp.push_back(c);
        for (int c = 0x370; c < 0x400; ++c) cp.push_back(c);
        gFont = LoadFontEx("C:/Windows/Fonts/segoeuib.ttf", 48, cp.data(), (int)cp.size());
    }
    if (gFont.texture.id == 0 || gFont.glyphCount == 0) gFont = GetFontDefault();
    else { GenTextureMipmaps(&gFont.texture); SetTextureFilter(gFont.texture, TEXTURE_FILTER_TRILINEAR); }
    makeTextures();

    // LEPP_FXUI_SHOT=<file.png>: render ~40 frames, save a screenshot, exit (tests).
    const char* shot = std::getenv("LEPP_FXUI_SHOT");
    const bool demo = std::getenv("LEPP_FXUI_DEMO") != nullptr;   // tests: press things through the real command path
    int frame = 0, idleFrames = 0;
    Vector2 lastMouse = GetMousePosition();
    while (!WindowShouldClose()) {
        if (g->closeRequest) break;
        if (demo && frame == 8) {
            if (screen == "guitar") {
                if (const char* v = std::getenv("LEPP_FXUI_VIEW")) g3::setView(std::atoi(v));
                pushCmd(fxui::GtrPluck, 0, 3, kOpenHz[0] * std::pow(2.f, 3 / 12.f));
                pushCmd(fxui::GtrPluck, 1, 2, kOpenHz[1] * std::pow(2.f, 2 / 12.f));
                pushCmd(fxui::GtrPluck, 2, 0, kOpenHz[2]);
                pushCmd(fxui::GtrPluck, 3, 0, kOpenHz[3]);
                pushCmd(fxui::GtrPluck, 4, 0, kOpenHz[4]);
                pushCmd(fxui::GtrPluck, 5, 3, kOpenHz[5] * std::pow(2.f, 3 / 12.f));
                pushCmd(fxui::GtrPress, 3, 0, (float)(648.0 * (1 - std::pow(2.0, -4.6 / 12.0))));   // a finger on the G, fret 5
                pushCmd(fxui::GtrPress, 1, 0, 160.f);                                                  // the fretless A, between lines
                pushCmd(fxui::GtrBend, 3, 0, 9.f);
                pushCmd(fxui::GtrTrigger, 5, 0, 0.8f);
                pushCmd(fxui::GtrBar, 0, 1, 0.6f);
                pushCmd(fxui::GtrPianoKey, 4, 1, 0.8f);
            } else if (screen == "fret" && std::getenv("LEPP_FXUI_MAP")) {
                gFretMapMode = true; gFretTab = 1; gMapStr = 1; gMapFret = 3;
                pushCmd(fxui::FretAssignKey, 0, 0, (float)'9');
                pushCmd(fxui::FretBindFret, 1, 3);
            } else if (screen == "fret" && std::getenv("LEPP_FXUI_TUNE")) {
                gFretTab = 2; pushCmd(fxui::FretTuningPreset, 0); pushCmd(fxui::FretPress, 2, 4, 1.f); gSfKick[0] = 0.f;
            } else if (screen == "fret") { pushCmd(fxui::FretPress, 1, 2, 1.f); pushCmd(fxui::FretPress, 0, 4, 1.f); }
            else if (screen == "keys") { for (int vk : { (int)'Q', (int)'W', (int)'E', 0xBC }) pushCmd(fxui::KeyNote, vk, g->capNote[vk] >= 0 ? g->capNote[vk] : 60, 1.f); }
            else if (screen == "midi") { for (int n : { 60, 64, 67 }) pushCmd(fxui::MidiNote, n, 0, 1.f); }
            else if (screen == "drums") { pushCmd(fxui::DrumHit, 0); pushCmd(fxui::DrumHit, 2); }
            else if (screen == "sf") { pushCmd(fxui::SfPreset, 0, 29); pushCmd(fxui::SfPreset, 1, 33); pushCmd(fxui::SfMute, 3, 1); pushCmd(fxui::SfVolume, 2, 0, 0.4f); pushCmd(fxui::SfPan, 2, 0, 0.2f); pushCmd(fxui::SfPlayChannel, 1); }
        }
        if (demo && frame == 30 && std::getenv("LEPP_FXUI_SWITCH")) g->switchRequest = g->switchRequest + 1;
        if (shot && frame == 40) { Image im = LoadImageFromScreen(); ExportImage(im, shot); UnloadImage(im); break; }
        // Full 60 fps only while the user is touching it; 20 fps otherwise
        // (meters still move, CPU drops to a third).
        const Vector2 mp = GetMousePosition();
        const bool busy = gActive >= 0 || mp.x != lastMouse.x || mp.y != lastMouse.y || GetMouseWheelMove() != 0.f || GetKeyPressed() != 0;
        lastMouse = mp;
        idleFrames = busy ? 0 : idleFrames + 1;
        SetTargetFPS(idleFrames > 90 ? 20 : 60);
        if ((++frame % 60) == 0 && parentPid && !fxuiParentAlive(parentPid)) break;
        g->uiAlive = g->uiAlive + 1;

        // fit the design canvas into the window, letterboxed
        const float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
        gCam.zoom = std::min(sw / DW, sh / DH);
        gCam.offset = Vector2{ (sw - DW * gCam.zoom) * 0.5f, (sh - DH * gCam.zoom) * 0.5f };
        gCam.target = Vector2{ 0, 0 };
        gMouse = GetScreenToWorld2D(GetMousePosition(), gCam);
        gHot = -1;

        // Space = tap tempo (amp)
        if (isAmp && !gPresetsOpen && IsKeyPressed(KEY_SPACE)) g->tapCount = g->tapCount + 1;   // not while a name is typed

        BeginDrawing();
        ClearBackground(rgb(8, 8, 9));
        BeginMode2D(gCam);
        if (isAmp) drawAmp();
        else if (screen == "guitar") drawGuitar();
        else if (screen == "fret") drawFret();
        else if (screen == "keys") drawKeys();
        else if (screen == "midi") drawMidi();
        else if (screen == "drums") drawDrums();
        else if (screen == "scope") drawScope();
        else if (screen == "sf") drawSoundFont();
        else if (screen == "leppew") drawLeppew();
        else if (screen == "soundcard") drawSoundCard();
        else if (screen == "panel") drawPanel();
        else drawEq();
        if (isAmp || screen == "eq") classicSwitch(DW - 158, 4);
        if ((isAmp || screen == "eq") && !gGuideOpen) drawPresets(DW, DH);
        if (isAmp) { drawGuide(DW, DH); if (gGuideOpen) gNoInput = false; }   // the manual: modal, drawn last
        if (g->deckPresent) { gDrawingDeck = true; drawMidiDeck(Rectangle{ 0, DH - kDeckH, DW, kDeckH }); gDrawingDeck = false; }
        drawTooltip();
        EndMode2D();
        EndDrawing();
    }
    if (!g->closeRequest) g->uiClosed = 1;   // the user closed it (not the host)
    UnloadRenderTexture(gTolex); UnloadRenderTexture(gGrille); UnloadRenderTexture(gBrushed);
    CloseWindow();
    return 0;
}
