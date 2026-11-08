// Ui.cpp -- see Ui.h.
#include "Ui.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ui {

namespace {
Font g_regular{}, g_bold{};
std::vector<Rectangle> g_blocks, g_nextBlocks;
bool g_overlay = false, g_clickConsumed = false;
std::string g_tip;
int g_sliderId = -1;
struct Level { std::vector<Item> items; float x, y; Rectangle rect{}; int hover = -1; };
std::vector<Level> g_menus;
bool g_inMenus = false;

Font load(const char* path) {
    std::vector<int> cp;
    for (int c = 32; c < 127; ++c) cp.push_back(c);
    for (int c = 0xA0; c < 0x180; ++c) cp.push_back(c);
    for (int c = 0x370; c < 0x400; ++c) cp.push_back(c);
    for (int c : { 0x2190, 0x2191, 0x2192, 0x2193, 0x2197, 0x2198, 0x2022, 0x2026, 0x2013, 0x2014, 0x00B7, 0x25B6, 0x266A, 0x266D, 0x266F, 0x00D7 }) cp.push_back(c);
    Font f = LoadFontEx(path, 40, cp.data(), (int)cp.size());
    if (f.texture.id == 0 || f.glyphCount == 0) return GetFontDefault();
    GenTextureMipmaps(&f.texture);
    SetTextureFilter(f.texture, TEXTURE_FILTER_TRILINEAR);
    return f;
}
Font& fontOf(bool bold) { return bold ? g_bold : g_regular; }
bool inBlocks(Vector2 m) {
    for (const Rectangle& r : g_blocks) if (CheckCollisionPointRec(m, r)) return true;
    return false;
}
} // namespace

Color mixc(Color a, Color b, float t) {
    t = std::clamp(t, 0.f, 1.f);
    return rgb((int)(a.r + (b.r - a.r) * t), (int)(a.g + (b.g - a.g) * t), (int)(a.b + (b.b - a.b) * t), (int)(a.a + (b.a - a.a) * t));
}

void init() {
    g_regular = load("C:/Windows/Fonts/segoeui.ttf");
    g_bold = load("C:/Windows/Fonts/seguisb.ttf");
    if (g_bold.texture.id == GetFontDefault().texture.id) g_bold = g_regular;
}
void shutdown() {
    if (g_regular.texture.id != GetFontDefault().texture.id) UnloadFont(g_regular);
    if (g_bold.texture.id != GetFontDefault().texture.id && g_bold.texture.id != g_regular.texture.id) UnloadFont(g_bold);
}

float textWidth(const std::string& s, float size, bool bold) { return MeasureTextEx(fontOf(bold), s.c_str(), size, 0.0f).x; }
void text(const std::string& s, float x, float y, float size, Color c, int align, bool bold) {
    Font& f = fontOf(bold);
    const float w = MeasureTextEx(f, s.c_str(), size, 0.0f).x;
    const float px = align < 0 ? x : align > 0 ? x - w : x - w * 0.5f;
    DrawTextEx(f, s.c_str(), Vector2{ std::round(px), std::round(y) }, size, 0.0f, c);
}
void textFit(const std::string& s, Rectangle r, float size, Color c, int align, bool bold) {
    std::string t = s;
    if (textWidth(t, size, bold) > r.width) {
        while (!t.empty() && textWidth(t + "..", size, bold) > r.width) t.pop_back();
        t += "..";
    }
    const float x = align < 0 ? r.x : align > 0 ? r.x + r.width : r.x + r.width * 0.5f;
    text(t, x, r.y + (r.height - size) * 0.5f - 1, size, c, align, bold);
}

Vector2 mouse() { return GetMousePosition(); }
bool over(Rectangle r) {
    const Vector2 m = mouse();
    if (!CheckCollisionPointRec(m, r)) return false;
    // An open menu is on top of everything, modal screens too. Its own items test their own rectangles.
    if (!g_inMenus) for (const Level& l : g_menus) if (CheckCollisionPointRec(m, l.rect)) return false;
    return g_overlay || !inBlocks(m);
}
bool pressed(Rectangle r, int button) { return !g_clickConsumed && IsMouseButtonPressed(button) && over(r); }
bool anyPress() { return !g_clickConsumed && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)); }
void consumeClick() { g_clickConsumed = true; }
void block(Rectangle r) { g_nextBlocks.push_back(r); }
void setOverlay(bool on) { g_overlay = on; }

bool button(Rectangle r, const std::string& label, bool on, Color onColor, float size) {
    const bool hot = over(r);
    const bool held = hot && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    const Color fill = on ? onColor : held ? T.line : hot ? rgb(46, 48, 55) : T.panel2;
    DrawRectangleRounded(r, 0.12f, 4, fill);
    textFit(label, Rectangle{ r.x + 5, r.y, r.width - 10, r.height }, size, on ? rgb(255, 255, 255) : T.text, 0);
    if (pressed(r)) { consumeClick(); return true; }
    return false;
}
bool iconToggle(Rectangle r, const char* label, bool on, Color onColor) {
    const bool hot = over(r);
    DrawRectangleRounded(r, 0.25f, 4, on ? onColor : hot ? rgb(52, 54, 62) : rgb(35, 37, 42));
    text(label, r.x + r.width * 0.5f, r.y + (r.height - 13) * 0.5f - 1, 13, on ? rgb(255, 255, 255) : T.dim, 0, true);
    if (pressed(r)) { consumeClick(); return true; }
    return false;
}
bool slider(int id, Rectangle r, float& v, float lo, float hi) {
    const float t = hi > lo ? std::clamp((v - lo) / (hi - lo), 0.f, 1.f) : 0.f;
    const Rectangle track{ r.x, r.y + r.height * 0.5f - 2, r.width, 4 };
    DrawRectangleRounded(track, 0.5f, 4, rgb(12, 13, 16));
    DrawRectangleRounded(Rectangle{ track.x, track.y, track.width * t, track.height }, 0.5f, 4, T.accent);
    DrawCircleV(Vector2{ r.x + r.width * t, r.y + r.height * 0.5f }, g_sliderId == id ? 6.f : 5.f, rgb(226, 228, 232));
    if (pressed(Rectangle{ r.x - 6, r.y - 2, r.width + 12, r.height + 4 })) { g_sliderId = id; consumeClick(); }
    if (g_sliderId == id) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            const float nv = lo + std::clamp((mouse().x - r.x) / std::max(1.f, r.width), 0.f, 1.f) * (hi - lo);
            const bool changed = nv != v;
            v = nv;
            return changed;
        }
        g_sliderId = -1;
    }
    return false;
}
bool dragging() { return g_sliderId >= 0; }
void tooltip(const std::string& s) { g_tip = s; }
bool hoverTip(Rectangle r, const std::string& s) { const bool h = over(r); if (h) g_tip = s; return h; }
void panel(Rectangle r, Color c, float round) { DrawRectangleRounded(r, round, 4, c); }

void scrollArea(Rectangle r, float& offset, float contentH, float step) {
    if (over(r)) offset -= GetMouseWheelMove() * step;
    offset = std::clamp(offset, 0.f, std::max(0.f, contentH - r.height));
    if (contentH > r.height + 1.f) {   // where you are
        const float h = std::max(24.f, r.height * r.height / contentH);
        const float y = r.y + (r.height - h) * offset / (contentH - r.height);
        DrawRectangleRounded(Rectangle{ r.x + r.width - 5, y, 3, h }, 0.5f, 3, rgb(120, 124, 134, 150));
    }
}

// The press that opens a menu must not also count as a click on it or outside it.
static bool g_menuFresh = false;
void openMenu(std::vector<Item> items, float x, float y) {
    g_menuFresh = true;
    g_menus.clear();
    g_menus.push_back({ std::move(items), x, y });
}
bool menuOpen() { return !g_menus.empty(); }
void closeMenus() { g_menus.clear(); }

static void drawMenus() {
    if (g_menus.empty()) return;
    g_inMenus = true;
    g_overlay = true;
    std::function<void()> run;
    bool clickedInside = false;
    int openChild = -1;
    for (size_t li = 0; li < g_menus.size(); ++li) {
        Level& L = g_menus[li];
        float w = 150, h = 6;
        for (const Item& it : L.items) {
            if (it.separator) { h += 8; continue; }
            w = std::max(w, textWidth(it.label, 15) + textWidth(it.keys, 13) + 62);
            h += 25;
        }
        // Stay on screen; long lists fold into columns' worth of height by moving up.
        float x = std::min(L.x, (float)GetScreenWidth() - w - 2), y = std::min(L.y, (float)GetScreenHeight() - h - 2);
        x = std::max(0.f, x); y = std::max(0.f, y);
        L.rect = Rectangle{ x, y, w, h };
        block(L.rect);
        DrawRectangleRounded(Rectangle{ x + 2, y + 4, w, h }, 0.02f, 4, rgb(0, 0, 0, 120));
        DrawRectangleRounded(L.rect, 0.02f, 4, rgb(38, 40, 48));
        DrawRectangleRoundedLinesEx(L.rect, 0.02f, 4, 1.f, T.line);
        float iy = y + 3;
        for (size_t i = 0; i < L.items.size(); ++i) {
            const Item& it = L.items[i];
            if (it.separator) { DrawLineEx(Vector2{ x + 8, iy + 4 }, Vector2{ x + w - 8, iy + 4 }, 1.f, T.line); iy += 8; continue; }
            const Rectangle row{ x + 2, iy, w - 4, 25 };
            const bool hot = CheckCollisionPointRec(mouse(), row) && it.enabled;
            if (hot) { DrawRectangleRounded(row, 0.2f, 4, rgb(70, 72, 88)); L.hover = (int)i; }
            if (it.checked) DrawCircleV(Vector2{ x + 13, iy + 12.5f }, 3.5f, T.accent);
            text(it.label, x + 24, iy + 3, 15, it.enabled ? T.text : T.faint);
            if (!it.keys.empty()) text(it.keys, x + w - 10, iy + 5, 13, T.dim, 1);
            if (!it.children.empty()) text(">", x + w - 12, iy + 3, 15, T.dim, 0);
            if (hot) {
                if (!it.children.empty()) openChild = (int)((li + 1) * 1000 + i);
                else if (!g_menuFresh && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) run = it.action ? it.action : []() {};
            }
            iy += 25;
        }
        if (CheckCollisionPointRec(mouse(), L.rect)) clickedInside = true;
    }
    if (openChild >= 0) {
        const size_t li = (size_t)openChild / 1000 - 1, i = (size_t)openChild % 1000;
        Level& L = g_menus[li];
        const bool already = g_menus.size() > li + 1 && g_menus[li + 1].x == L.rect.x + L.rect.width - 2;
        float iy = L.rect.y + 3;
        for (size_t k = 0; k < i; ++k) iy += L.items[k].separator ? 8 : 25;
        if (!already || g_menus[li + 1].items.size() != L.items[i].children.size()) {
            g_menus.resize(li + 1);
            g_menus.push_back({ L.items[i].children, L.rect.x + L.rect.width - 2, iy - 3 });
        }
    }
    if (run) { g_menus.clear(); consumeClick(); run(); }
    else if (!g_menuFresh && !clickedInside && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))) { g_menus.clear(); consumeClick(); }
    g_menuFresh = false;
    g_overlay = false;
    g_inMenus = false;
}

void beginFrame() {
    g_blocks.swap(g_nextBlocks);
    g_nextBlocks.clear();
    g_overlay = false;
    g_clickConsumed = false;
    g_tip.clear();
    for (const Level& L : g_menus) if (L.rect.width > 0) g_blocks.push_back(L.rect);
}
void endFrame() {
    drawMenus();
    if (!g_tip.empty()) {
        float w = 0, lines = 1;
        size_t start = 0;
        for (size_t i = 0; i <= g_tip.size(); ++i)
            if (i == g_tip.size() || g_tip[i] == '\n') {
                w = std::max(w, textWidth(g_tip.substr(start, i - start), 14));
                if (i < g_tip.size()) ++lines;
                start = i + 1;
            }
        const float h = lines * 18 + 8;
        Vector2 m = mouse();
        const float x = std::min(m.x + 14, (float)GetScreenWidth() - w - 16), y = std::clamp(m.y - h - 6, 2.f, (float)GetScreenHeight() - h - 2);
        DrawRectangleRounded(Rectangle{ x, y, w + 14, h }, 0.1f, 4, rgb(10, 10, 14, 240));
        float ty = y + 4;
        start = 0;
        for (size_t i = 0; i <= g_tip.size(); ++i)
            if (i == g_tip.size() || g_tip[i] == '\n') {
                text(g_tip.substr(start, i - start), x + 7, ty, 14, T.text);
                ty += 18; start = i + 1;
            }
    }
}

} // namespace ui
