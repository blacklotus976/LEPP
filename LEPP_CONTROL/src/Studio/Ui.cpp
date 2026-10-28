// Ui.cpp -- see Ui.h.
#include "Ui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

namespace ui {

Theme T;

namespace {
Font g_font{}, g_bold{};
bool g_fontsOk = false;

struct Block { Rectangle r; int layer; };
std::vector<Block> g_blocksPrev, g_blocks;
int g_layer = 0;
std::vector<int> g_layerStack;
std::vector<Rectangle> g_clip;

unsigned g_active = 0;        // widget holding the mouse (drag)
unsigned g_focus = 0;         // text input with keyboard focus
bool g_lastHovered = false;
std::string g_tooltip;
Vector2 g_tipAt{};

struct Popup {
    unsigned id = 0;
    Rectangle anchor{}, list{};
    std::vector<std::string> options, notes;
    int layer = 0;
    int result = -1;          // chosen index, delivered to combo() next frame
    float scroll = 0;
    bool openedThisFrame = false;
};
Popup g_popup;

struct Toast { std::string msg; Color c; float t; };
std::vector<Toast> g_toasts;

std::map<unsigned, float> g_scroll;
struct ScrollCtx { unsigned id; Rectangle view; float content; bool horizontal; };
std::vector<ScrollCtx> g_scrollStack;

float g_knobStart = 0, g_knobVal = 0;
int g_cursor = 0;            // text input caret

bool inClip(Vector2 m) {
    for (const auto& r : g_clip) if (!CheckCollisionPointRec(m, r)) return false;
    return true;
}
bool coveredAbove(Vector2 m) {
    for (const auto& b : g_blocksPrev) if (b.layer > g_layer && CheckCollisionPointRec(m, b.r)) return true;
    for (const auto& b : g_blocks)     if (b.layer > g_layer && CheckCollisionPointRec(m, b.r)) return true;
    return false;
}
Color styleColor(Style st) {
    switch (st) {
        case Style::Accent: return T.accent;
        case Style::Danger: return T.bad;
        case Style::Ghost:  return withAlpha(T.card, 0.0f);
        case Style::Rec:    return T.rec;
        case Style::Good:   return T.good;
        default:            return T.card;
    }
}
const Font& font(bool bold) { return g_fontsOk ? (bold ? g_bold : g_font) : g_font; }
} // namespace

unsigned idOf(const char* s) {
    unsigned h = 2166136261u;
    for (; *s; ++s) h = (h ^ (unsigned char)*s) * 16777619u;
    return h ? h : 1;
}
bool isActive(unsigned id) { return g_active == id; }

Color withAlpha(Color c, float a) { c.a = (unsigned char)std::clamp(a * 255.0f, 0.0f, 255.0f); return c; }
Color mix(Color a, Color b, float t) {
    auto l = [&](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x + (y - x) * t); };
    return Color{ l(a.r, b.r), l(a.g, b.g), l(a.b, b.b), l(a.a, b.a) };
}
Color groupColor(int i) {
    static const Color c[] = { {99, 140, 255, 255}, {255, 160, 70, 255}, {90, 210, 140, 255},
                               {230, 110, 200, 255}, {240, 215, 90, 255}, {150, 120, 255, 255}, {80, 200, 220, 255} };
    return c[(i % 7 + 7) % 7];
}

void init() {
    const char* reg = "C:/Windows/Fonts/segoeui.ttf";
    const char* bld = "C:/Windows/Fonts/segoeuib.ttf";
    if (FileExists(reg)) {
        g_font = LoadFontEx(reg, 64, nullptr, 0);
        g_bold = FileExists(bld) ? LoadFontEx(bld, 64, nullptr, 0) : g_font;
        GenTextureMipmaps(&g_font.texture);
        GenTextureMipmaps(&g_bold.texture);
        SetTextureFilter(g_font.texture, TEXTURE_FILTER_TRILINEAR);
        SetTextureFilter(g_bold.texture, TEXTURE_FILTER_TRILINEAR);
        g_fontsOk = true;
    } else {
        g_font = g_bold = GetFontDefault();
    }
}
void shutdown() {
    if (g_fontsOk) { UnloadFont(g_font); if (g_bold.texture.id != g_font.texture.id) UnloadFont(g_bold); }
}

void beginFrame() {
    g_blocksPrev = g_blocks;
    g_blocks.clear();
    g_layer = 0;
    g_layerStack.clear();
    g_clip.clear();
    g_tooltip.clear();
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) g_active = 0;
    // An open popup blocks what is under it (registered before anything draws).
    if (g_popup.id) g_blocks.push_back({ g_popup.list, g_popup.layer + 1 });
}

void pushLayer(int l) { g_layerStack.push_back(g_layer); g_layer = l; }
void popLayer() { if (!g_layerStack.empty()) { g_layer = g_layerStack.back(); g_layerStack.pop_back(); } }
void blockRect(Rectangle r) { g_blocks.push_back({ r, g_layer }); }

void pushClip(Rectangle r) {
    if (!g_clip.empty()) {   // intersect with the enclosing clip
        const Rectangle& o = g_clip.back();
        const float x0 = std::max(r.x, o.x), y0 = std::max(r.y, o.y);
        const float x1 = std::min(r.x + r.width, o.x + o.width), y1 = std::min(r.y + r.height, o.y + o.height);
        r = { x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0) };
    }
    g_clip.push_back(r);
    BeginScissorMode((int)r.x, (int)r.y, (int)r.width, (int)r.height);
}
void popClip() {
    if (g_clip.empty()) return;
    g_clip.pop_back();
    EndScissorMode();
    if (!g_clip.empty()) { const Rectangle& r = g_clip.back(); BeginScissorMode((int)r.x, (int)r.y, (int)r.width, (int)r.height); }
}

bool hovered(Rectangle r) {
    const Vector2 m = GetMousePosition();
    g_lastHovered = CheckCollisionPointRec(m, r) && inClip(m) && !coveredAbove(m);
    return g_lastHovered;
}

// ── text ─────────────────────────────────────────────────────────────────
void text(const std::string& s, float x, float y, float size, Color c, bool bold) {
    DrawTextEx(font(bold), s.c_str(), Vector2{ std::round(x), std::round(y) }, size, size * 0.02f, c);
}
float textWidth(const std::string& s, float size, bool bold) {
    return MeasureTextEx(font(bold), s.c_str(), size, size * 0.02f).x;
}
void textBox(const std::string& s, Rectangle r, float size, Color c, int align, bool bold) {
    std::string t = s;
    if (textWidth(t, size, bold) > r.width) {
        while (!t.empty() && textWidth(t + "...", size, bold) > r.width) t.pop_back();
        t += "...";
    }
    const float w = textWidth(t, size, bold);
    const float x = align == 1 ? r.x + (r.width - w) * 0.5f : align == 2 ? r.x + r.width - w : r.x;
    text(t, x, r.y + (r.height - size) * 0.5f, size, c, bold);
}

// ── drawing ──────────────────────────────────────────────────────────────
void card(Rectangle r, Color c, float round) { DrawRectangleRounded(r, round, 8, c); }
void outline(Rectangle r, Color c, float round, float thick) { DrawRectangleRoundedLinesEx(r, round, 8, thick, c); }

void meter(Rectangle r, float peak, bool vertical) {
    DrawRectangleRounded(r, 0.4f, 4, Color{ 16, 17, 22, 255 });
    const float db = peak > 1e-6f ? 20.0f * std::log10(peak) : -120.0f;
    const float t = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
    if (t <= 0) return;
    const Color c = db > -1.0f ? T.bad : db > -12.0f ? T.warn : T.good;
    if (vertical) DrawRectangleRounded({ r.x, r.y + r.height * (1 - t), r.width, r.height * t }, 0.4f, 4, c);
    else          DrawRectangleRounded({ r.x, r.y, r.width * t, r.height }, 0.4f, 4, c);
}
void iconPlay(Vector2 c, float s, Color col) {
    DrawTriangle({ c.x - s * 0.4f, c.y - s * 0.5f }, { c.x - s * 0.4f, c.y + s * 0.5f }, { c.x + s * 0.5f, c.y }, col);
}
void iconStop(Vector2 c, float s, Color col) { DrawRectangleRounded({ c.x - s * 0.42f, c.y - s * 0.42f, s * 0.84f, s * 0.84f }, 0.2f, 4, col); }
void iconRec(Vector2 c, float s, Color col) { DrawCircleV(c, s * 0.48f, col); }

// ── widgets ──────────────────────────────────────────────────────────────
bool button(Rectangle r, const std::string& label, Style st, bool enabled, float ts) {
    const bool h = enabled && hovered(r);
    const bool down = h && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    Color base = styleColor(st);
    if (st == Style::Ghost) base = h ? T.cardHi : withAlpha(T.card, 0.0f);
    else if (h) base = mix(base, WHITE, down ? 0.05f : 0.12f);
    if (!enabled) base = mix(base, T.panel, 0.55f);
    card(r, base, 0.3f);
    if (st == Style::Normal || st == Style::Ghost) outline(r, h ? T.faint : T.border, 0.3f);
    textBox(label, { r.x + 8, r.y, r.width - 16, r.height }, ts, enabled ? T.text : T.faint, 1, st != Style::Normal && st != Style::Ghost);
    return h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

bool toggle(Rectangle r, const std::string& label, bool& v, Color on) {
    const Rectangle sw{ r.x, r.y + (r.height - 20) * 0.5f, 38, 20 };
    const bool h = hovered(r);
    DrawRectangleRounded(sw, 1.0f, 8, v ? on : (h ? T.cardHi : T.card));
    outline(sw, v ? on : T.border, 1.0f);
    DrawCircleV({ v ? sw.x + sw.width - 10 : sw.x + 10, sw.y + 10 }, 7, v ? WHITE : T.dim);
    if (!label.empty()) textBox(label, { sw.x + sw.width + 8, r.y, r.width - sw.width - 8, r.height }, 16, h ? T.text : T.dim);
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { v = !v; return true; }
    return false;
}

bool chip(Rectangle r, const std::string& label, bool active, Color c) {
    const bool h = hovered(r);
    card(r, active ? withAlpha(c, h ? 0.95f : 0.8f) : (h ? T.cardHi : T.card), 0.5f);
    if (!active) outline(r, h ? c : T.border, 0.5f);
    textBox(label, r, 14, active ? Color{ 15, 15, 20, 255 } : T.dim, 1, true);
    return h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

bool slider(const char* sid, Rectangle r, float& v, float lo, float hi, const char* fmt, bool lg, Color c) {
    const unsigned id = idOf(sid);
    const bool h = hovered(r);
    auto toT = [&](float x) { return lg ? (std::log(x / lo) / std::log(hi / lo)) : (x - lo) / (hi - lo); };
    auto fromT = [&](float t) { return lg ? lo * std::pow(hi / lo, t) : lo + t * (hi - lo); };
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) g_active = id;
    bool changed = false;
    if (g_active == id) {
        const float t = std::clamp((GetMouseX() - r.x) / r.width, 0.0f, 1.0f);
        const float nv = fromT(t);
        if (nv != v) { v = nv; changed = true; }
    }
    const float t = std::clamp(toT(v), 0.0f, 1.0f);
    const Rectangle track{ r.x, r.y + r.height * 0.5f - 3, r.width, 6 };
    DrawRectangleRounded(track, 1.0f, 6, Color{ 16, 17, 22, 255 });
    DrawRectangleRounded({ track.x, track.y, track.width * t, track.height }, 1.0f, 6, c);
    DrawCircleV({ r.x + r.width * t, r.y + r.height * 0.5f }, (h || g_active == id) ? 8.0f : 7.0f, WHITE);
    if ((h || g_active == id) && fmt) {
        char b[48]; snprintf(b, sizeof(b), fmt, v);
        g_tooltip = b; g_tipAt = GetMousePosition();
    }
    return changed;
}

bool knob(const char* sid, Vector2 c, float rad, float& v, float lo, float hi, const std::string& label, const char* fmt, float defaultV) {
    const unsigned id = idOf(sid);
    const Rectangle r{ c.x - rad, c.y - rad, rad * 2, rad * 2 };
    const bool h = hovered(r);
    bool changed = false;
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { g_active = id; g_knobStart = (float)GetMouseY(); g_knobVal = v; }
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) { v = defaultV; changed = true; }
    if (g_active == id) {
        const float nv = std::clamp(g_knobVal + (g_knobStart - GetMouseY()) / 160.0f * (hi - lo), lo, hi);
        if (nv != v) { v = nv; changed = true; }
    }
    const float t = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
    const float a0 = 135.0f, a1 = 405.0f;
    DrawCircleV(c, rad, T.card);
    DrawRing(c, rad - 3, rad, a0, a1, 32, Color{ 16, 17, 22, 255 });
    if (t > 0) DrawRing(c, rad - 3, rad, a0, a0 + (a1 - a0) * t, 32, T.accent);
    const float ang = (a0 + (a1 - a0) * t) * DEG2RAD;
    DrawLineEx(c, { c.x + std::cos(ang) * (rad - 6), c.y + std::sin(ang) * (rad - 6) }, 2.5f, WHITE);
    if (!label.empty()) textBox(label, { c.x - 40, c.y + rad + 2, 80, 16 }, 13, T.dim, 1);
    if ((h || g_active == id) && fmt) {
        char b[48]; snprintf(b, sizeof(b), fmt, v);
        g_tooltip = std::string(b) + "   (drag up/down, right-click = reset)"; g_tipAt = GetMousePosition();
    }
    return changed;
}

bool combo(const char* sid, Rectangle r, const std::string& current, const std::vector<std::string>& options,
           std::string& picked, const std::vector<std::string>* notes) {
    const unsigned id = idOf(sid);
    if (g_popup.id == id && g_popup.result >= 0) {
        const int k = g_popup.result;
        g_popup = Popup{};
        if (k < (int)options.size()) { picked = options[(size_t)k]; return true; }
        return false;
    }
    const bool open = g_popup.id == id;
    const bool h = hovered(r);
    card(r, h || open ? T.cardHi : T.card, 0.3f);
    outline(r, open ? T.accent : (h ? T.faint : T.border), 0.3f);
    textBox(current, { r.x + 10, r.y, r.width - 34, r.height }, 16, T.text);
    const float ax = r.x + r.width - 18, ay = r.y + r.height * 0.5f;
    DrawTriangle({ ax - 5, ay - 3 }, { ax, ay + 3 }, { ax + 5, ay - 3 }, T.dim);
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (open) g_popup = Popup{};
        else {
            Popup p;
            p.id = id; p.anchor = r; p.options = options; p.layer = g_layer;
            if (notes) p.notes = *notes;
            const float itemH = 30, w = std::max(r.width, 220.0f);
            const float hgt = std::min(itemH * (float)options.size() + 8, 420.0f);
            float y = r.y + r.height + 4;
            if (y + hgt > GetScreenHeight() - 8) y = std::max(8.0f, r.y - hgt - 4);
            const float x = std::min(r.x, (float)GetScreenWidth() - w - 8);
            p.list = { x, y, w, hgt };
            p.openedThisFrame = true;
            g_popup = p;
        }
    }
    return false;
}

bool textInput(const char* sid, Rectangle r, std::string& s) {
    const unsigned id = idOf(sid);
    const bool h = hovered(r);
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (h) { g_focus = id; g_cursor = (int)s.size(); }
        else if (g_focus == id) g_focus = 0;
    }
    bool changed = false;
    if (g_focus == id) {
        for (int ch = GetCharPressed(); ch > 0; ch = GetCharPressed())
            if (ch >= 32 && ch < 127 && s.size() < 150) { s.insert((size_t)g_cursor, 1, (char)ch); ++g_cursor; changed = true; }
        if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && g_cursor > 0) { s.erase((size_t)--g_cursor, 1); changed = true; }
        if ((IsKeyPressed(KEY_DELETE) || IsKeyPressedRepeat(KEY_DELETE)) && g_cursor < (int)s.size()) { s.erase((size_t)g_cursor, 1); changed = true; }
        if (IsKeyPressed(KEY_LEFT) || IsKeyPressedRepeat(KEY_LEFT)) g_cursor = std::max(0, g_cursor - 1);
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressedRepeat(KEY_RIGHT)) g_cursor = std::min((int)s.size(), g_cursor + 1);
        if (IsKeyPressed(KEY_HOME)) g_cursor = 0;
        if (IsKeyPressed(KEY_END)) g_cursor = (int)s.size();
        if ((IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_V)) {
            if (const char* clip = GetClipboardText()) { std::string c = clip; s.insert((size_t)g_cursor, c); g_cursor += (int)c.size(); changed = true; }
        }
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_ESCAPE)) g_focus = 0;
        g_cursor = std::clamp(g_cursor, 0, (int)s.size());
    }
    const bool f = g_focus == id;
    card(r, f ? Color{ 18, 20, 26, 255 } : T.card, 0.25f);
    outline(r, f ? T.accent : (h ? T.faint : T.border), 0.25f);
    pushClip({ r.x + 6, r.y, r.width - 12, r.height });
    text(s, r.x + 10, r.y + (r.height - 16) * 0.5f, 16, T.text);
    if (f && std::fmod(GetTime(), 1.0) < 0.6) {
        const float cx = r.x + 10 + textWidth(s.substr(0, (size_t)g_cursor), 16);
        DrawRectangle((int)cx, (int)(r.y + 7), 2, (int)(r.height - 14), T.accent);
    }
    popClip();
    return changed;
}

void tooltip(const std::string& s) { if (g_lastHovered) { g_tooltip = s; g_tipAt = GetMousePosition(); } }
void tooltipFor(Rectangle r, const std::string& s) { if (hovered(r)) { g_tooltip = s; g_tipAt = GetMousePosition(); } }

// ── scrolling ────────────────────────────────────────────────────────────
float beginScroll(const char* sid, Rectangle view, float contentH) {
    const unsigned id = idOf(sid);
    float& off = g_scroll[id];
    const float maxOff = std::max(0.0f, contentH - view.height);
    const Vector2 m = GetMousePosition();
    if (CheckCollisionPointRec(m, view) && inClip(m) && !coveredAbove(m) && !IsKeyDown(KEY_LEFT_SHIFT))
        off -= GetMouseWheelMove() * 48.0f;
    off = std::clamp(off, 0.0f, maxOff);
    g_scrollStack.push_back({ id, view, contentH, false });
    pushClip(view);
    return off;
}
void endScroll() {
    popClip();
    if (g_scrollStack.empty()) return;
    const ScrollCtx s = g_scrollStack.back(); g_scrollStack.pop_back();
    if (s.content <= s.view.height) return;
    const float off = g_scroll[s.id];
    const float barH = std::max(30.0f, s.view.height * s.view.height / s.content);
    const float y = s.view.y + (s.view.height - barH) * (off / (s.content - s.view.height));
    DrawRectangleRounded({ s.view.x + s.view.width - 6, y, 4, barH }, 1.0f, 4, withAlpha(T.faint, 0.7f));
}
float beginHScroll(const char* sid, Rectangle view, float contentW) {
    const unsigned id = idOf(sid);
    float& off = g_scroll[id];
    const float maxOff = std::max(0.0f, contentW - view.width);
    const Vector2 m = GetMousePosition();
    if (CheckCollisionPointRec(m, view) && inClip(m) && !coveredAbove(m) && IsKeyDown(KEY_LEFT_SHIFT))
        off -= GetMouseWheelMove() * 60.0f;
    // drag the bar
    const Rectangle bar{ view.x, view.y + view.height - 8, view.width, 8 };
    if (maxOff > 0) {
        const float bw = std::max(40.0f, view.width * view.width / contentW);
        const Rectangle thumb{ view.x + (view.width - bw) * (off / maxOff), bar.y, bw, 6 };
        if (hovered(thumb) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) g_active = id;
        if (g_active == id) off += GetMouseDelta().x * contentW / view.width;
    }
    off = std::clamp(off, 0.0f, maxOff);
    g_scrollStack.push_back({ id, view, contentW, true });
    pushClip(view);
    return off;
}
void endHScroll() {
    popClip();
    if (g_scrollStack.empty()) return;
    const ScrollCtx s = g_scrollStack.back(); g_scrollStack.pop_back();
    if (s.content <= s.view.width) return;
    const float off = g_scroll[s.id];
    const float bw = std::max(40.0f, s.view.width * s.view.width / s.content);
    const float x = s.view.x + (s.view.width - bw) * (off / (s.content - s.view.width));
    DrawRectangleRounded({ x, s.view.y + s.view.height - 7, bw, 5 }, 1.0f, 4, withAlpha(T.faint, 0.8f));
}

// ── modal ────────────────────────────────────────────────────────────────
Rectangle beginModal(const std::string& title, float w, float h) {
    pushLayer(1);
    const Rectangle screen{ 0, 0, (float)GetScreenWidth(), (float)GetScreenHeight() };
    blockRect(screen);
    DrawRectangleRec(screen, Color{ 0, 0, 0, 150 });
    const Rectangle r{ (screen.width - w) * 0.5f, (screen.height - h) * 0.5f, w, h };
    card(r, T.panel, 0.04f);
    outline(r, T.border, 0.04f);
    text(title, r.x + 22, r.y + 16, 22, T.text, true);
    return r;
}
void endModal() { popLayer(); }

void toast(const std::string& msg, Color c) { g_toasts.push_back({ msg, c, 5.0f }); }

void endFrame() {
    // ── dropdown list ────────────────────────────────────────────────────
    if (g_popup.id) {
        Popup& p = g_popup;
        const Rectangle r = p.list;
        DrawRectangleRounded({ r.x + 3, r.y + 5, r.width, r.height }, 0.06f, 6, Color{ 0, 0, 0, 90 });
        card(r, T.panel, 0.06f);
        outline(r, T.border, 0.06f);
        const float itemH = 30;
        const float content = itemH * (float)p.options.size() + 8;
        const Vector2 m = GetMousePosition();
        if (CheckCollisionPointRec(m, r)) p.scroll = std::clamp(p.scroll - GetMouseWheelMove() * 40.0f, 0.0f, std::max(0.0f, content - r.height));
        BeginScissorMode((int)r.x, (int)r.y, (int)r.width, (int)r.height);
        for (size_t i = 0; i < p.options.size(); ++i) {
            const Rectangle it{ r.x + 4, r.y + 4 + itemH * (float)i - p.scroll, r.width - 8, itemH - 2 };
            const bool disabled = i < p.notes.size() && !p.notes[i].empty();
            const bool h = CheckCollisionPointRec(m, it) && CheckCollisionPointRec(m, r);
            if (h && !disabled) card(it, T.cardHi, 0.25f);
            textBox(p.options[i], { it.x + 10, it.y, it.width - 20, it.height }, 16, disabled ? T.faint : T.text);
            if (disabled) textBox(p.notes[i], { it.x + 10, it.y, it.width - 20, it.height }, 13, T.faint, 2);
            if (h && !disabled && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !p.openedThisFrame) p.result = (int)i;
        }
        EndScissorMode();
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !p.openedThisFrame && !CheckCollisionPointRec(m, r) && !CheckCollisionPointRec(m, p.anchor))
            g_popup = Popup{};
        else if (IsKeyPressed(KEY_ESCAPE)) g_popup = Popup{};
        else p.openedThisFrame = false;
    }
    // ── tooltip ──────────────────────────────────────────────────────────
    if (!g_tooltip.empty() && !g_active) {
        std::vector<std::string> lines;
        size_t a = 0;
        for (size_t b; (b = g_tooltip.find('\n', a)) != std::string::npos; a = b + 1) lines.push_back(g_tooltip.substr(a, b - a));
        lines.push_back(g_tooltip.substr(a));
        float w = 0;
        for (auto& l : lines) w = std::max(w, textWidth(l, 15));
        const float h = 20.0f * lines.size() + 12;
        float x = g_tipAt.x + 16, y = g_tipAt.y + 18;
        if (x + w + 20 > GetScreenWidth()) x = GetScreenWidth() - w - 24;
        if (y + h > GetScreenHeight()) y = g_tipAt.y - h - 8;
        card({ x, y, w + 20, h }, Color{ 10, 11, 15, 240 }, 0.15f);
        outline({ x, y, w + 20, h }, T.border, 0.15f);
        for (size_t i = 0; i < lines.size(); ++i) text(lines[i], x + 10, y + 6 + 20.0f * i, 15, T.text);
    } else if (!g_tooltip.empty() && g_active) {
        // a dragged slider/knob: show its value near the mouse
        const float w = textWidth(g_tooltip.substr(0, g_tooltip.find("   (")), 15);
        card({ g_tipAt.x + 14, g_tipAt.y - 30, w + 16, 24 }, Color{ 10, 11, 15, 240 }, 0.3f);
        text(g_tooltip.substr(0, g_tooltip.find("   (")), g_tipAt.x + 22, g_tipAt.y - 26, 15, T.text);
    }
    // ── toasts ───────────────────────────────────────────────────────────
    float y = GetScreenHeight() - 20.0f;
    const float dt = GetFrameTime();
    for (int i = (int)g_toasts.size() - 1; i >= 0; --i) {
        Toast& t = g_toasts[(size_t)i];
        t.t -= dt;
        if (t.t <= 0) { g_toasts.erase(g_toasts.begin() + i); continue; }
        std::vector<std::string> lines;
        size_t a = 0;
        for (size_t b; (b = t.msg.find('\n', a)) != std::string::npos; a = b + 1) lines.push_back(t.msg.substr(a, b - a));
        lines.push_back(t.msg.substr(a));
        float w = 0;
        for (auto& l : lines) w = std::max(w, textWidth(l, 16));
        const float h = 22.0f * lines.size() + 16;
        const float alpha = std::min(1.0f, t.t * 2.0f);
        const Rectangle r{ GetScreenWidth() - w - 48.0f, y - h, w + 28, h };
        card(r, withAlpha(Color{ 20, 22, 28, 255 }, alpha), 0.15f);
        DrawRectangleRounded({ r.x, r.y, 5, r.height }, 1.0f, 4, withAlpha(t.c, alpha));
        for (size_t k = 0; k < lines.size(); ++k) text(lines[k], r.x + 16, r.y + 8 + 22.0f * k, 16, withAlpha(T.text, alpha));
        y -= h + 10;
    }
}

} // namespace ui
