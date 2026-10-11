// UiKit.h -- a tiny immediate-mode toolkit on top of raylib: palette, fonts,
// glow / leaf / icon drawing, animated buttons, hover dropdowns, particles.
//
// All coordinates are in a fixed 1280x720 "virtual canvas"; the frame scales
// it to the window with rlgl matrices and maps the mouse back, so every
// widget works at any window size.
//
// NOTE: includes raylib.h, which clashes with <windows.h> (Rectangle,
// CloseWindow, ShowCursor...). Nothing that includes this header may include
// windows.h.
#pragma once
#include "raylib.h"
#include "rlgl.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace wr { namespace ui {

constexpr float kW = 1280.f, kH = 720.f;                 // virtual canvas

inline Color rgba(int r, int g, int b, int a = 255) { return Color{(unsigned char)r, (unsigned char)g, (unsigned char)b, (unsigned char)a}; }
inline Color alpha(Color c, float a) { c.a = (unsigned char)std::clamp(a * 255.f, 0.f, 255.f); return c; }
inline Color mix(Color a, Color b, float t) {
    t = std::clamp(t, 0.f, 1.f);
    return rgba((int)(a.r + (b.r - a.r) * t), (int)(a.g + (b.g - a.g) * t), (int)(a.b + (b.b - a.b) * t), (int)(a.a + (b.a - a.a) * t));
}
inline Color brighten(Color c, float k) { return rgba(std::min(255, (int)(c.r * k)), std::min(255, (int)(c.g * k)), std::min(255, (int)(c.b * k)), c.a); }

// ── palette: smoky night-garden green, amber for the reaper ─────────────
namespace pal {
inline const Color bg0    = rgba(7, 11, 9);
inline const Color bg1    = rgba(14, 22, 17);
inline const Color panel  = rgba(20, 31, 24, 190);
inline const Color panel2 = rgba(27, 41, 32, 240);
inline const Color line   = rgba(48, 70, 54);
inline const Color text   = rgba(232, 243, 234);
inline const Color dim    = rgba(140, 165, 148);
inline const Color faint  = rgba(86, 110, 94);
inline const Color leaf   = rgba(70, 255, 138);
inline const Color leafD  = rgba(30, 150, 80);
inline const Color amber  = rgba(255, 200, 87);
inline const Color red    = rgba(255, 82, 110);
inline const Color cyan   = rgba(77, 216, 255);
inline const Color white  = rgba(244, 248, 244);
}

// ── fonts ────────────────────────────────────────────────────────────────
struct Fonts { Font regular{}, bold{}; bool custom = false; };
inline Fonts& fonts() { static Fonts f; return f; }

inline void loadFonts() {
    Fonts& f = fonts();
    std::vector<int> cp;
    for (int c = 32; c <= 126; ++c) cp.push_back(c);
    for (int c : {0xB7, 0x2013, 0x2014, 0x2022, 0x2192, 0xD7, 0xB0}) cp.push_back(c);
    const char* reg[]  = {"C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf"};
    const char* bld[]  = {"C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/arialbd.ttf"};
    auto tryLoad = [&](const char* const* list, int n) -> Font {
        for (int i = 0; i < n; ++i) if (FileExists(list[i])) {
            Font fo = LoadFontEx(list[i], 84, cp.data(), (int)cp.size());
            if (fo.texture.id) { GenTextureMipmaps(&fo.texture); SetTextureFilter(fo.texture, TEXTURE_FILTER_TRILINEAR); return fo; }
        }
        return Font{};
    };
    f.regular = tryLoad(reg, 2);
    f.bold = tryLoad(bld, 2);
    f.custom = f.regular.texture.id != 0;
    if (!f.custom) f.regular = GetFontDefault();
    if (!f.bold.texture.id) f.bold = f.regular;
}
inline void unloadFonts() {
    Fonts& f = fonts();
    if (f.custom) { UnloadFont(f.regular); if (f.bold.texture.id != f.regular.texture.id) UnloadFont(f.bold); }
    f = Fonts();
}

// ── frame state / input in canvas space ──────────────────────────────────
struct Frame {
    float scale = 1, ox = 0, oy = 0;
    Vector2 mouse{0, 0};
    bool pressed = false, released = false, down = false;
    float dt = 0.016f; double time = 0;
    bool blocked = false;                   // an open dropdown swallows other widgets' input
    std::string activeId;                   // widget that received the press
    std::unordered_map<std::string, float> anim;      // per-widget hover/press animation
    std::vector<std::function<void()>> overlays;      // drawn last (dropdown panels)
    std::unordered_map<std::string, int> menuResult;  // result of last frame's overlay pass
    std::string openMenu; int openGroup = -1; double openSince = 0;
};
inline Frame& F() { static Frame f; return f; }

inline bool hit(const Rectangle& r, Vector2 p) { return p.x >= r.x && p.x <= r.x + r.width && p.y >= r.y && p.y <= r.y + r.height; }
inline float ease(float& v, float target, float speed) { v += (target - v) * std::min(1.f, speed * F().dt); return v; }

inline void beginFrame() {
    Frame& f = F();
    const float w = (float)GetScreenWidth(), h = (float)GetScreenHeight();
    f.scale = std::min(w / kW, h / kH);
    f.ox = (w - kW * f.scale) * 0.5f; f.oy = (h - kH * f.scale) * 0.5f;
    const Vector2 m = GetMousePosition();
    f.mouse = { (m.x - f.ox) / f.scale, (m.y - f.oy) / f.scale };
    f.pressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    f.released = IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
    f.down = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    f.dt = std::min(0.05f, GetFrameTime());
    f.time = GetTime();
    f.blocked = !f.openMenu.empty();
    f.overlays.clear();
}
inline void pushCanvas() {
    Frame& f = F();
    rlPushMatrix(); rlTranslatef(f.ox, f.oy, 0.f); rlScalef(f.scale, f.scale, 1.f);
}
inline void popCanvas() { rlPopMatrix(); }

// ── text ─────────────────────────────────────────────────────────────────
inline Vector2 measure(const std::string& s, float size, bool bold = false) {
    return MeasureTextEx(bold ? fonts().bold : fonts().regular, s.c_str(), size, size * 0.01f);
}
inline void text(const std::string& s, float x, float y, float size, Color c, bool bold = false) {
    DrawTextEx(bold ? fonts().bold : fonts().regular, s.c_str(), Vector2{x, y}, size, size * 0.01f, c);
}
inline void textC(const std::string& s, Rectangle r, float size, Color c, bool bold = false) {
    const Vector2 m = measure(s, size, bold);
    text(s, r.x + (r.width - m.x) * 0.5f, r.y + (r.height - m.y) * 0.5f, size, c, bold);
}
inline void textR(const std::string& s, float xRight, float y, float size, Color c, bool bold = false) {
    text(s, xRight - measure(s, size, bold).x, y, size, c, bold);
}

// ── shapes ───────────────────────────────────────────────────────────────
inline float roundness(Rectangle r, float radius) { return std::clamp(radius * 2.f / std::max(1.f, std::min(r.width, r.height)), 0.f, 1.f); }
inline void rrect(Rectangle r, float radius, Color c) { DrawRectangleRounded(r, roundness(r, radius), 10, c); }
inline void rrectLines(Rectangle r, float radius, float thick, Color c) { DrawRectangleRoundedLinesEx(r, roundness(r, radius), 10, thick, c); }
inline void glow(Vector2 c, float radius, Color col) {            // soft additive halo
    BeginBlendMode(BLEND_ADDITIVE);
    DrawCircleGradient((int)c.x, (int)c.y, radius, col, alpha(col, 0.f));
    EndBlendMode();
}
inline void softShadow(Rectangle r, float radius, float spread, float a) {
    for (int i = 3; i >= 1; --i) {
        const float g = spread * i / 3.f;
        rrect(Rectangle{r.x - g, r.y - g + spread * 0.5f, r.width + 2 * g, r.height + 2 * g}, radius + g, Color{0, 0, 0, (unsigned char)(a * 255 / (float)(i * 2.2f))});
    }
}
inline void fillPoly(const std::vector<Vector2>& pts, Color c) {   // convex polygon, either winding
    if (pts.size() < 3) return;
    Vector2 cen{0, 0}; for (auto& p : pts) { cen.x += p.x; cen.y += p.y; } cen.x /= (float)pts.size(); cen.y /= (float)pts.size();
    float area = 0;
    for (size_t i = 0; i < pts.size(); ++i) { const Vector2 &a = pts[i], &b = pts[(i + 1) % pts.size()]; area += a.x * b.y - b.x * a.y; }
    std::vector<Vector2> fan; fan.push_back(cen);
    if (area < 0) for (auto& p : pts) fan.push_back(p);                               // y-down screen: area<0 == CCW for raylib
    else for (size_t i = pts.size(); i-- > 0;) fan.push_back(pts[i]);
    fan.push_back(fan[1]);
    DrawTriangleFan(fan.data(), (int)fan.size(), c);
}

inline void drawLeaflet(Vector2 base, float angRad, float len, float wid, Color c) {
    std::vector<Vector2> pts;
    const Vector2 d{std::sin(angRad), -std::cos(angRad)}, n{-d.y, d.x};
    for (int i = 0; i <= 8; ++i) {
        const float t = i / 8.f, w = wid * std::pow(std::sin(3.14159f * std::pow(t, 0.8f)), 1.1f);
        pts.push_back({base.x + d.x * len * t + n.x * w, base.y + d.y * len * t + n.y * w});
    }
    for (int i = 7; i >= 1; --i) {
        const float t = i / 8.f, w = wid * std::pow(std::sin(3.14159f * std::pow(t, 0.8f)), 1.1f);
        pts.push_back({base.x + d.x * len * t - n.x * w, base.y + d.y * len * t - n.y * w});
    }
    fillPoly(pts, c);
}
// seven-leaflet leaf, drawn from its stem base
inline void drawLeaf(Vector2 base, float size, float rotDeg, Color c, bool veins = true) {
    static const float ang[7] = {-78, -50, -22, 0, 22, 50, 78};
    static const float len[7] = {0.52f, 0.78f, 0.98f, 1.12f, 0.98f, 0.78f, 0.52f};
    const float rot = rotDeg * 3.14159f / 180.f;
    for (int i = 0; i < 7; ++i) {
        const float a = ang[i] * 3.14159f / 180.f + rot;
        drawLeaflet(base, a, size * len[i], size * 0.11f * (0.8f + 0.25f * len[i]), c);
        if (veins) {
            const Vector2 d{std::sin(a), -std::cos(a)};
            DrawLineEx(base, Vector2{base.x + d.x * size * len[i] * 0.92f, base.y + d.y * size * len[i] * 0.92f}, 1.2f, alpha(brighten(c, 0.55f), 0.65f));
        }
    }
    const Vector2 sd{std::sin(rot + 3.14159f), -std::cos(rot + 3.14159f)};
    DrawLineEx(base, Vector2{base.x + sd.x * size * 0.35f, base.y + sd.y * size * 0.35f}, 2.4f, brighten(c, 0.6f));
}

// ── icons (no glyph dependencies) ────────────────────────────────────────
inline void iconPlay(Vector2 c, float s, Color col)   { DrawTriangle(Vector2{c.x - s * 0.5f, c.y - s * 0.6f}, Vector2{c.x - s * 0.5f, c.y + s * 0.6f}, Vector2{c.x + s * 0.65f, c.y}, col); }
inline void iconPause(Vector2 c, float s, Color col)  { DrawRectangleRounded(Rectangle{c.x - s * 0.55f, c.y - s * 0.6f, s * 0.38f, s * 1.2f}, 0.3f, 4, col); DrawRectangleRounded(Rectangle{c.x + s * 0.17f, c.y - s * 0.6f, s * 0.38f, s * 1.2f}, 0.3f, 4, col); }
inline void iconRestart(Vector2 c, float s, Color col) {
    DrawRing(c, s * 0.55f, s * 0.8f, -50.f, 230.f, 28, col);
    const float a = 230.f * 3.14159f / 180.f, r = s * 0.68f;
    const Vector2 tip{c.x + std::cos(a) * r, c.y + std::sin(a) * r};
    DrawTriangle(Vector2{tip.x - s * 0.3f, tip.y - s * 0.55f}, Vector2{tip.x - s * 0.35f, tip.y + s * 0.2f}, Vector2{tip.x + s * 0.35f, tip.y - s * 0.05f}, col);
}
inline void iconSpeaker(Vector2 c, float s, Color col, bool on) {
    DrawRectangleRec(Rectangle{c.x - s * 0.7f, c.y - s * 0.28f, s * 0.4f, s * 0.56f}, col);
    DrawTriangle(Vector2{c.x - s * 0.3f, c.y - s * 0.28f}, Vector2{c.x - s * 0.3f, c.y + s * 0.28f}, Vector2{c.x + s * 0.15f, c.y + s * 0.7f}, col);
    DrawTriangle(Vector2{c.x - s * 0.3f, c.y - s * 0.28f}, Vector2{c.x + s * 0.15f, c.y + s * 0.7f}, Vector2{c.x + s * 0.15f, c.y - s * 0.7f}, col);
    if (on) { DrawRing(c, s * 0.5f, s * 0.62f, -42.f, 42.f, 12, col); DrawRing(c, s * 0.82f, s * 0.94f, -42.f, 42.f, 12, col); }
    else DrawLineEx(Vector2{c.x - s * 0.8f, c.y - s * 0.8f}, Vector2{c.x + s * 0.8f, c.y + s * 0.8f}, 2.6f, pal::red);
}
inline void iconBack(Vector2 c, float s, Color col) { DrawLineEx(Vector2{c.x + s * 0.3f, c.y - s * 0.6f}, Vector2{c.x - s * 0.3f, c.y}, 3.f, col); DrawLineEx(Vector2{c.x - s * 0.3f, c.y}, Vector2{c.x + s * 0.3f, c.y + s * 0.6f}, 3.f, col); }
inline void iconCheck(Vector2 c, float s, Color col, float th = 4.f) { DrawLineEx(Vector2{c.x - s * 0.5f, c.y + s * 0.02f}, Vector2{c.x - s * 0.12f, c.y + s * 0.42f}, th, col); DrawLineEx(Vector2{c.x - s * 0.12f, c.y + s * 0.42f}, Vector2{c.x + s * 0.55f, c.y - s * 0.45f}, th, col); }
inline void iconCross(Vector2 c, float s, Color col, float th = 4.f) { DrawLineEx(Vector2{c.x - s * 0.45f, c.y - s * 0.45f}, Vector2{c.x + s * 0.45f, c.y + s * 0.45f}, th, col); DrawLineEx(Vector2{c.x + s * 0.45f, c.y - s * 0.45f}, Vector2{c.x - s * 0.45f, c.y + s * 0.45f}, th, col); }
inline void iconSkip(Vector2 c, float s, Color col) { iconPlay(Vector2{c.x - s * 0.3f, c.y}, s * 0.8f, col); iconPlay(Vector2{c.x + s * 0.45f, c.y}, s * 0.8f, col); }
inline void iconNote(Vector2 c, float s, Color col) { DrawCircleV(Vector2{c.x - s * 0.2f, c.y + s * 0.45f}, s * 0.32f, col); DrawLineEx(Vector2{c.x + s * 0.1f, c.y + s * 0.4f}, Vector2{c.x + s * 0.1f, c.y - s * 0.7f}, 2.6f, col); DrawLineEx(Vector2{c.x + s * 0.1f, c.y - s * 0.7f}, Vector2{c.x + s * 0.55f, c.y - s * 0.35f}, 2.6f, col); }

// ── widgets ──────────────────────────────────────────────────────────────
struct BtnStyle {
    Color fill = pal::panel2, hover = pal::line, text = pal::text, border = pal::line, accent = pal::leaf;
    float radius = 12, font = 20; bool bold = true;
};
inline BtnStyle primaryStyle() { BtnStyle s; s.fill = pal::leafD; s.hover = pal::leaf; s.text = pal::bg0; s.border = pal::leaf; s.font = 26; return s; }
inline BtnStyle ghostStyle()   { BtnStyle s; s.fill = alpha(pal::panel2, 0.0f); s.hover = pal::panel2; s.border = pal::line; s.bold = false; return s; }

// returns true on click. `active` draws the chip as selected.
inline bool button(const std::string& id, Rectangle r, const std::string& label, const BtnStyle& st = BtnStyle(),
                   bool enabled = true, bool active = false, const std::function<void(Rectangle, Color)>& icon = {}) {
    Frame& f = F();
    const bool hov = enabled && !f.blocked && hit(r, f.mouse);
    float& a = f.anim[id];
    ease(a, hov ? (f.down && f.activeId == id ? 1.4f : 1.f) : 0.f, 14.f);
    if (hov && f.pressed) f.activeId = id;
    const bool clicked = hov && f.released && f.activeId == id;
    if (f.released && f.activeId == id) f.activeId.clear();

    Rectangle rr = r;
    const float grow = a * 1.6f; rr.x -= grow; rr.y -= grow; rr.width += grow * 2; rr.height += grow * 2;
    Color fill = active ? mix(st.fill, st.accent, 0.85f) : mix(st.fill, st.hover, std::min(1.f, a));
    Color tc = active ? pal::bg0 : (enabled ? st.text : pal::faint);
    if (!enabled) fill = alpha(fill, 0.45f);
    if (active || a > 0.2f) glow(Vector2{rr.x + rr.width * 0.5f, rr.y + rr.height * 0.5f}, std::max(rr.width, rr.height) * 0.7f, alpha(st.accent, active ? 0.10f : 0.07f * a));
    rrect(rr, st.radius, fill);
    rrectLines(rr, st.radius, 1.6f, active ? st.accent : mix(st.border, st.accent, a * 0.6f));
    if (icon) { icon(rr, tc); }
    if (!label.empty()) {
        Rectangle tr = rr;
        if (icon) { tr.x += rr.height * 0.55f; tr.width -= rr.height * 0.55f; }
        textC(label, tr, st.font, tc, st.bold);
    }
    return clicked;
}

// A dropdown that opens when hovered. Two levels: groups on the left, items on the
// right of the hovered group. Pass a single unnamed group for a flat list.
struct MenuGroup { std::string name; std::vector<std::string> items; };
// Returns -1 or a packed (group << 16 | item) chosen in the PREVIOUS frame's overlay pass.
inline int menu(const std::string& id, Rectangle r, const std::string& value, const std::vector<MenuGroup>& groups,
                bool grid = false, int gridCols = 4) {
    Frame& f = F();
    int result = -1;
    if (auto it = f.menuResult.find(id); it != f.menuResult.end()) { result = it->second; f.menuResult.erase(it); }

    const bool isOpen = (f.openMenu == id);
    const bool hovHead = (!f.blocked || isOpen) && hit(r, f.mouse);
    float& a = f.anim["m:" + id];
    ease(a, (hovHead || isOpen) ? 1.f : 0.f, 14.f);
    Rectangle rr = r;
    rrect(rr, 12, mix(pal::panel2, pal::line, a * 0.7f));
    rrectLines(rr, 12, 1.6f, mix(pal::line, pal::leaf, a));
    text(value, rr.x + 16, rr.y + (rr.height - 20.f) * 0.5f, 20.f, pal::text, true);
    // chevron
    const Vector2 cc{rr.x + rr.width - 24, rr.y + rr.height * 0.5f};
    const float k = isOpen ? -1.f : 1.f;
    DrawLineEx(Vector2{cc.x - 6, cc.y - 3 * k}, Vector2{cc.x, cc.y + 3 * k}, 2.4f, pal::dim);
    DrawLineEx(Vector2{cc.x, cc.y + 3 * k}, Vector2{cc.x + 6, cc.y - 3 * k}, 2.4f, pal::dim);

    if (hovHead && !isOpen && !f.blocked) { f.openMenu = id; f.openGroup = groups.size() == 1 ? 0 : -1; f.openSince = f.time; }

    if (f.openMenu == id) {
        f.overlays.push_back([id, r, groups, grid, gridCols]() {
            Frame& f = F();
            const bool flat = groups.size() == 1;
            const float rowH = 34.f, pad = 8.f;
            // geometry
            float gW = 0;
            if (!flat) for (auto& g : groups) gW = std::max(gW, measure(g.name, 19.f, true).x + 52.f);
            gW = std::max(gW, r.width);
            const float gH = flat ? 0.f : groups.size() * rowH + pad * 2;
            Rectangle groupPanel{r.x, r.y + r.height + 6, gW, gH};
            auto itemsRect = [&](int g) -> Rectangle {
                const auto& items = groups[(size_t)g].items;
                if (grid) {
                    const int cols = gridCols, rows = ((int)items.size() + cols - 1) / cols;
                    const float cw = 64.f, ch = 40.f;
                    return Rectangle{r.x, r.y + r.height + 6, cols * cw + pad * 2, rows * ch + pad * 2};
                }
                float w = r.width;
                for (auto& s : items) w = std::max(w, measure(s, 19.f, false).x + 44.f);
                const float h = items.size() * rowH + pad * 2;
                if (flat) return Rectangle{r.x, r.y + r.height + 6, w, h};
                const float gy = groupPanel.y + pad + (float)g * rowH;
                return Rectangle{groupPanel.x + groupPanel.width + 6, std::min(gy - pad, kH - h - 8.f), w, h};
            };
            // hover bookkeeping
            if (!flat) {
                int hg = -1;
                for (size_t g = 0; g < groups.size(); ++g) {
                    Rectangle gr{groupPanel.x, groupPanel.y + pad + (float)g * rowH, groupPanel.width, rowH};
                    if (hit(gr, f.mouse)) hg = (int)g;
                }
                if (hg >= 0) f.openGroup = hg;
            }
            Rectangle ir = f.openGroup >= 0 ? itemsRect(f.openGroup) : Rectangle{0, 0, 0, 0};
            const bool inside = hit(r, f.mouse) || (!flat && hit(groupPanel, f.mouse)) || (f.openGroup >= 0 && hit(ir, f.mouse)) ||
                                (hit(Rectangle{r.x, r.y + r.height, std::max(gW, r.width), 8.f}, f.mouse));
            if (!inside && (f.time - f.openSince > 0.12)) { f.openMenu.clear(); return; }

            // draw
            if (!flat) {
                softShadow(groupPanel, 12, 14, 0.5f);
                rrect(groupPanel, 12, rgba(16, 26, 20, 250)); rrectLines(groupPanel, 12, 1.4f, pal::line);
                for (size_t g = 0; g < groups.size(); ++g) {
                    Rectangle gr{groupPanel.x + 4, groupPanel.y + pad + (float)g * rowH, groupPanel.width - 8, rowH};
                    const bool sel = (int)g == f.openGroup;
                    if (sel) rrect(gr, 8, alpha(pal::leaf, 0.16f));
                    text(groups[g].name, gr.x + 12, gr.y + 6, 19.f, sel ? pal::leaf : pal::text, true);
                    DrawLineEx(Vector2{gr.x + gr.width - 22, gr.y + rowH * 0.5f - 5}, Vector2{gr.x + gr.width - 15, gr.y + rowH * 0.5f}, 2.2f, sel ? pal::leaf : pal::dim);
                    DrawLineEx(Vector2{gr.x + gr.width - 15, gr.y + rowH * 0.5f}, Vector2{gr.x + gr.width - 22, gr.y + rowH * 0.5f + 5}, 2.2f, sel ? pal::leaf : pal::dim);
                }
            }
            if (f.openGroup >= 0) {
                const auto& items = groups[(size_t)f.openGroup].items;
                softShadow(ir, 12, 14, 0.5f);
                rrect(ir, 12, rgba(16, 26, 20, 250)); rrectLines(ir, 12, 1.4f, pal::leaf);
                for (size_t i = 0; i < items.size(); ++i) {
                    Rectangle cell;
                    if (grid) { const int cols = gridCols; const float cw = 64.f, ch = 40.f;
                        cell = Rectangle{ir.x + pad + (float)((int)i % cols) * cw, ir.y + pad + (float)((int)i / cols) * ch, cw - 4, ch - 4}; }
                    else cell = Rectangle{ir.x + 4, ir.y + pad + (float)i * rowH, ir.width - 8, rowH};
                    const bool h = hit(cell, f.mouse);
                    if (h) rrect(cell, 8, alpha(pal::leaf, 0.22f));
                    if (grid) textC(items[i], cell, 20.f, h ? pal::leaf : pal::text, true);
                    else text(items[i], cell.x + 14, cell.y + 6, 19.f, h ? pal::leaf : pal::text, false);
                    if (h && f.released) { f.menuResult[id] = (f.openGroup << 16) | (int)i; f.openMenu.clear(); return; }
                }
            }
        });
    }
    return result;
}

// ── particles ────────────────────────────────────────────────────────────
struct Particle { Vector2 p, v; float life, max, size, rot, spin; Color c; int kind; };   // kind 0 spark, 1 leaf, 2 smoke
struct Particles {
    std::vector<Particle> list;
    uint32_t rng = 12345;
    float rnd() { rng = rng * 1664525u + 1013904223u; return (rng >> 8) * (1.f / 16777216.f); }
    void burst(Vector2 at, int n, Color c, float speed, int kind) {
        for (int i = 0; i < n; ++i) {
            const float a = rnd() * 6.2831f, s = speed * (0.3f + rnd());
            list.push_back({at, Vector2{std::cos(a) * s, std::sin(a) * s - speed * 0.25f}, 0.f, 0.8f + rnd() * 0.9f, 3.f + rnd() * (kind == 1 ? 14.f : 4.f), rnd() * 360.f, (rnd() - 0.5f) * 400.f, c, kind});
        }
    }
    void update(float dt) {
        for (auto& p : list) {
            p.life += dt; p.p.x += p.v.x * dt; p.p.y += p.v.y * dt;
            p.v.y += (p.kind == 2 ? -6.f : 260.f) * dt; p.v.x *= 0.995f; p.rot += p.spin * dt;
        }
        list.erase(std::remove_if(list.begin(), list.end(), [](const Particle& p) { return p.life >= p.max; }), list.end());
        if (list.size() > 600) list.erase(list.begin(), list.begin() + (long)(list.size() - 600));
    }
    void draw() {
        for (auto& p : list) {
            const float t = p.life / p.max, a = (1.f - t);
            if (p.kind == 1) drawLeaf(p.p, p.size, p.rot, alpha(p.c, a * 0.95f), false);
            else if (p.kind == 2) glow(p.p, p.size * (1.f + t * 2.f), alpha(p.c, a * 0.5f));
            else { DrawCircleV(p.p, p.size * (1.f - t * 0.6f), alpha(p.c, a)); glow(p.p, p.size * 3.f, alpha(p.c, a * 0.35f)); }
        }
    }
};

}} // namespace wr::ui
