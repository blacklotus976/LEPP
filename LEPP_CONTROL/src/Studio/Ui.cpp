// Ui.cpp -- see Ui.h.
#include "Ui.h"
#include "../../../LEPPDLL/tools/fxui/RaylibCompat.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

namespace ui {

Theme T;

namespace {
Font g_font{}, g_bold{}, g_mono{};
bool g_fontsOk = false, g_monoOk = false;
Texture2D g_brushed{}, g_brushedSilver{}, g_wood{}, g_wall{};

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
std::map<unsigned, float> g_needle;   // VU ballistics

float g_dragStart = 0, g_dragVal = 0;
int g_cursor = 0;

bool inClip(Vector2 m) {
    for (const auto& r : g_clip) if (!CheckCollisionPointRec(m, r)) return false;
    return true;
}
bool coveredAbove(Vector2 m) {
    for (const auto& b : g_blocksPrev) if (b.layer > g_layer && CheckCollisionPointRec(m, b.r)) return true;
    for (const auto& b : g_blocks)     if (b.layer > g_layer && CheckCollisionPointRec(m, b.r)) return true;
    return false;
}
const Font& font(bool bold) { return g_fontsOk ? (bold ? g_bold : g_font) : g_font; }

// Deterministic noise for the generated textures.
unsigned g_seed = 1234567;
float rnd() { g_seed = g_seed * 1664525u + 1013904223u; return (float)(g_seed >> 8) / 16777216.0f; }

Texture2D brushed(Color base, float streak) {
    const int w = 512, h = 128;
    Image img = GenImageColor(w, h, base);
    Color* px = (Color*)img.data;
    for (int y = 0; y < h; ++y) {
        const float row = (rnd() - 0.5f) * streak;            // a horizontal brush stroke per row
        float run = 0;
        for (int x = 0; x < w; ++x) {
            run = run * 0.92f + (rnd() - 0.5f) * 0.6f;         // streaks stretched along x
            const float d = row + run * streak * 0.5f;
            Color c = base;
            c.r = (unsigned char)std::clamp(c.r + d, 0.0f, 255.0f);
            c.g = (unsigned char)std::clamp(c.g + d, 0.0f, 255.0f);
            c.b = (unsigned char)std::clamp(c.b + d, 0.0f, 255.0f);
            px[y * w + x] = c;
        }
    }
    Texture2D t = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
    SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    return t;
}
Texture2D woodTex() {
    const int w = 64, h = 512;
    Image img = GenImageColor(w, h, Color{ 92, 54, 30, 255 });
    Color* px = (Color*)img.data;
    for (int x = 0; x < w; ++x) {
        const float phase = rnd() * 6.28f, freq = 0.02f + rnd() * 0.02f;
        for (int y = 0; y < h; ++y) {
            const float g = std::sin(y * freq + phase + std::sin(y * 0.003f + x * 0.2f) * 3.0f);
            const float d = g * 14.0f + (rnd() - 0.5f) * 8.0f + (x % 9 == 0 ? -10.0f : 0.0f);
            Color c{ 92, 54, 30, 255 };
            c.r = (unsigned char)std::clamp(c.r + d, 0.0f, 255.0f);
            c.g = (unsigned char)std::clamp(c.g + d * 0.6f, 0.0f, 255.0f);
            c.b = (unsigned char)std::clamp(c.b + d * 0.35f, 0.0f, 255.0f);
            px[y * w + x] = c;
        }
    }
    Texture2D t = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
    SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    return t;
}
Texture2D wallTex() {   // fabric-like acoustic panel
    const int w = 256, h = 256;
    Image img = GenImageColor(w, h, T.bg);
    Color* px = (Color*)img.data;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float d = (rnd() - 0.5f) * 6.0f + ((x + y) % 4 == 0 ? 2.0f : 0.0f);
            Color c = T.bg;
            c.r = (unsigned char)std::clamp(c.r + d, 0.0f, 255.0f);
            c.g = (unsigned char)std::clamp(c.g + d, 0.0f, 255.0f);
            c.b = (unsigned char)std::clamp(c.b + d, 0.0f, 255.0f);
            px[y * w + x] = c;
        }
    Texture2D t = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
    return t;
}
void tiled(Texture2D t, Rectangle r) {
    DrawTexturePro(t, { r.x, r.y, r.width, r.height }, r, { 0, 0 }, 0, WHITE);
}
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
    // muted paint / tape colours, not neon
    static const Color c[] = { { 214, 154, 64, 255 }, { 96, 150, 196, 255 }, { 120, 170, 96, 255 },
                               { 196, 92, 84, 255 }, { 170, 130, 190, 255 }, { 200, 186, 120, 255 }, { 90, 170, 160, 255 } };
    return c[(i % 7 + 7) % 7];
}

void init() {
    const char* reg = "C:/Windows/Fonts/segoeui.ttf";
    const char* bld = "C:/Windows/Fonts/segoeuib.ttf";
    const char* mon = "C:/Windows/Fonts/consolab.ttf";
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
    if (FileExists(mon)) {
        g_mono = LoadFontEx(mon, 64, nullptr, 0);
        GenTextureMipmaps(&g_mono.texture);
        SetTextureFilter(g_mono.texture, TEXTURE_FILTER_TRILINEAR);
        g_monoOk = true;
    } else {
        g_mono = g_font;
    }
    g_brushed = brushed(T.panel, 7.0f);
    g_brushedSilver = brushed(Color{ 150, 152, 156, 255 }, 12.0f);
    g_wood = woodTex();
    g_wall = wallTex();
}
void shutdown() {
    if (g_fontsOk) { UnloadFont(g_font); if (g_bold.texture.id != g_font.texture.id) UnloadFont(g_bold); }
    if (g_monoOk) UnloadFont(g_mono);
    UnloadTexture(g_brushed); UnloadTexture(g_brushedSilver); UnloadTexture(g_wood); UnloadTexture(g_wall);
}

void beginFrame() {
    g_blocksPrev = g_blocks;
    g_blocks.clear();
    g_layer = 0;
    g_layerStack.clear();
    g_clip.clear();
    g_tooltip.clear();
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) g_active = 0;
    if (g_popup.id) g_blocks.push_back({ g_popup.list, g_popup.layer + 1 });
}

void pushLayer(int l) { g_layerStack.push_back(g_layer); g_layer = l; }
void popLayer() { if (!g_layerStack.empty()) { g_layer = g_layerStack.back(); g_layerStack.pop_back(); } }
void blockRect(Rectangle r) { g_blocks.push_back({ r, g_layer }); }

void pushClip(Rectangle r) {
    if (!g_clip.empty()) {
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
void engrave(const std::string& s, float x, float y, float size, Color c) {
    std::string u = s;
    for (char& ch : u) ch = (char)toupper((unsigned char)ch);
    const float sp = size * 0.16f;
    DrawTextEx(font(true), u.c_str(), { std::round(x), std::round(y) + 1 }, size, sp, Color{ 0, 0, 0, 150 });
    DrawTextEx(font(true), u.c_str(), { std::round(x), std::round(y) }, size, sp, c);
}
void lcdText(const std::string& s, Rectangle r, float size, Color c, int align) {
    std::string t = s;
    auto w = [&](const std::string& x) { return MeasureTextEx(g_mono, x.c_str(), size, 0).x; };
    if (w(t) > r.width) { while (!t.empty() && w(t + "~") > r.width) t.pop_back(); t += "~"; }
    const float tw = w(t);
    const float x = align == 1 ? r.x + (r.width - tw) * 0.5f : align == 2 ? r.x + r.width - tw : r.x;
    const Vector2 p{ std::round(x), std::round(r.y + (r.height - size) * 0.5f) };
    DrawTextEx(g_mono, t.c_str(), { p.x, p.y }, size, 0, withAlpha(c, 0.18f * c.a / 255.0f));   // phosphor bleed
    DrawTextEx(g_mono, t.c_str(), p, size, 0, c);
}

// ── hardware drawing ─────────────────────────────────────────────────────
void card(Rectangle r, Color c, float round) { DrawRectangleRounded(r, round, 8, c); }
void outline(Rectangle r, Color c, float round, float thick) { DrawRectangleRoundedLinesEx(r, round, 8, thick, c); }

void room(Rectangle r) {
    tiled(g_wall, r);
    // the light falls from above
    DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)(r.height * 0.5f), Color{ 255, 240, 220, 10 }, Color{ 0, 0, 0, 0 });
}

void screw(Vector2 c, float r) {
    DrawCircleV(c, r + 1, Color{ 10, 10, 10, 160 });
    DrawCircleGradient((int)c.x, (int)c.y, r, Color{ 200, 200, 204, 255 }, Color{ 96, 96, 100, 255 });
    const float a = std::fmod(c.x * 0.37f + c.y * 0.61f, 3.14159f);   // each screw turned differently
    const Vector2 d{ std::cos(a) * r * 0.75f, std::sin(a) * r * 0.75f };
    DrawLineEx({ c.x - d.x, c.y - d.y }, { c.x + d.x, c.y + d.y }, 1.6f, Color{ 50, 50, 54, 255 });
}

void rackPanel(Rectangle r, bool silver) {
    DrawRectangleRec({ r.x + 2, r.y + 3, r.width, r.height }, Color{ 0, 0, 0, 110 });          // drop shadow
    tiled(silver ? g_brushedSilver : g_brushed, r);
    DrawLineEx({ r.x, r.y + 0.5f }, { r.x + r.width, r.y + 0.5f }, 1, withAlpha(WHITE, silver ? 0.35f : 0.12f));   // bevel
    DrawLineEx({ r.x, r.y + r.height - 0.5f }, { r.x + r.width, r.y + r.height - 0.5f }, 1, Color{ 0, 0, 0, 180 });
    DrawRectangleLinesEx(r, 1, Color{ 0, 0, 0, 120 });
    const float s = 5.0f, m = 12.0f;
    screw({ r.x + m, r.y + m }, s); screw({ r.x + r.width - m, r.y + m }, s);
    screw({ r.x + m, r.y + r.height - m }, s); screw({ r.x + r.width - m, r.y + r.height - m }, s);
}

void rackRails(Rectangle r) {
    for (int side = 0; side < 2; ++side) {
        const Rectangle rail{ side ? r.x + r.width - 18 : r.x, r.y, 18, r.height };
        tiled(g_brushedSilver, rail);
        DrawRectangleLinesEx(rail, 1, Color{ 0, 0, 0, 140 });
        for (float y = rail.y + 10; y < rail.y + rail.height - 6; y += 22)
            DrawRectangleRounded({ rail.x + 5, y, 8, 12 }, 0.6f, 4, Color{ 14, 14, 15, 255 });
    }
}

void woodCheek(Rectangle r) {
    tiled(g_wood, r);
    DrawRectangleGradientH((int)r.x, (int)r.y, (int)r.width, (int)r.height, Color{ 0, 0, 0, 60 }, Color{ 255, 255, 255, 10 });
    DrawRectangleLinesEx(r, 1, Color{ 0, 0, 0, 160 });
}

void led(Vector2 c, bool on, Color col, float r) {
    if (on) DrawCircleV(c, r * 2.4f, withAlpha(col, 0.18f));
    DrawCircleV(c, r + 1, Color{ 10, 10, 10, 255 });
    DrawCircleV(c, r, on ? col : mix(col, Color{ 20, 20, 20, 255 }, 0.8f));
    DrawCircleV({ c.x - r * 0.3f, c.y - r * 0.3f }, r * 0.35f, withAlpha(WHITE, on ? 0.7f : 0.15f));
}

void lcd(Rectangle r) {
    DrawRectangleRec({ r.x - 1, r.y - 1, r.width + 2, r.height + 2 }, Color{ 8, 8, 8, 255 });   // bezel
    DrawRectangleRec(r, T.lcdBg);
    DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)(r.height * 0.45f), Color{ 255, 255, 255, 12 }, Color{ 0, 0, 0, 0 });
}

void tape(Rectangle r, const std::string& label, Color c) {
    const Color paper = mix(Color{ 226, 214, 180, 255 }, c, 0.25f);
    DrawRectangleRec({ r.x + 1, r.y + 2, r.width, r.height }, Color{ 0, 0, 0, 90 });
    DrawRectangleRec(r, paper);
    // torn ends
    for (float y = r.y; y < r.y + r.height; y += 4) {
        DrawTriangle({ r.x, y }, { r.x, y + 4 }, { r.x - 2, y + 2 }, paper);
        DrawTriangle({ r.x + r.width, y }, { r.x + r.width + 2, y + 2 }, { r.x + r.width, y + 4 }, paper);
    }
    DrawRectangle((int)r.x, (int)r.y, (int)r.width, 4, withAlpha(c, 0.75f));
    textBox(label, { r.x + 6, r.y + 3, r.width - 12, r.height - 3 }, std::min(18.0f, r.height - 8), Color{ 40, 34, 28, 255 }, 1, true);
}

void meter(Rectangle r, float peak, bool vertical) {
    DrawRectangleRec(r, Color{ 10, 10, 10, 255 });
    const float db = peak > 1e-6f ? 20.0f * std::log10(peak) : -120.0f;
    const int segs = vertical ? std::max(6, (int)(r.height / 5)) : std::max(6, (int)(r.width / 5));
    for (int i = 0; i < segs; ++i) {
        const float segDb = -60.0f + 60.0f * (i + 1) / segs;
        const Color c = segDb > -1.5f ? T.bad : segDb > -12.0f ? T.warn : T.good;
        const bool on = db >= segDb - 60.0f / segs;
        Rectangle s = vertical ? Rectangle{ r.x + 1, r.y + r.height - (i + 1) * (r.height / segs) + 1, r.width - 2, r.height / segs - 2 }
                               : Rectangle{ r.x + i * (r.width / segs) + 1, r.y + 1, r.width / segs - 2, r.height - 2 };
        DrawRectangleRec(s, on ? c : mix(c, Color{ 12, 12, 12, 255 }, 0.85f));
    }
}

void vu(const char* sid, Rectangle r, float peak, const std::string& label) {
    // needle ballistics: ~300 ms rise/fall, like a real VU
    const unsigned id = idOf(sid);
    const float db = peak > 1e-6f ? 20.0f * std::log10(peak) : -60.0f;
    const float target = std::clamp((db + 26.0f) / 29.0f, 0.0f, 1.0f);   // -26..+3 dB across the scale
    float& n = g_needle[id];
    n += (target - n) * std::min(1.0f, GetFrameTime() * 9.0f);
    DrawRectangleRec({ r.x - 2, r.y - 2, r.width + 4, r.height + 4 }, Color{ 10, 10, 10, 255 });
    DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)r.height, Color{ 250, 232, 190, 255 }, Color{ 222, 196, 140, 255 });
    const Vector2 pivot{ r.x + r.width * 0.5f, r.y + r.height * 1.05f };
    const float rad = r.height * 0.86f;
    auto at = [&](float t, float rr) { const float a = (-140 + t * 100) * DEG2RAD; return Vector2{ pivot.x + std::cos(a) * rr, pivot.y + std::sin(a) * rr }; };
    // scale: black up to 0 VU, red above
    for (int i = 0; i <= 29; ++i) {
        const float t = i / 29.0f;
        const bool major = i % 5 == 0 || i == 26;
        DrawLineEx(at(t, rad), at(t, rad - (major ? 9 : 5)), major ? 1.6f : 1.0f, i > 26 ? Color{ 190, 40, 30, 255 } : Color{ 40, 32, 24, 255 });
    }
    DrawRing(pivot, rad - 1, rad, -140 + 26 / 29.0f * 100, -40, 12, Color{ 190, 40, 30, 255 });
    textBox(label, { r.x, r.y + r.height * 0.52f, r.width, 14 }, 11, Color{ 60, 50, 40, 255 }, 1, true);
    DrawLineEx(pivot, at(n, rad - 2), 1.6f, Color{ 20, 16, 14, 255 });
    DrawRectangleGradientV((int)r.x, (int)(r.y + r.height * 0.82f), (int)r.width, (int)(r.height * 0.18f), Color{ 0, 0, 0, 0 }, Color{ 0, 0, 0, 80 });
    DrawLineEx({ r.x, r.y + 1 }, { r.x + r.width, r.y + 1 }, 2, withAlpha(WHITE, 0.25f));   // glass
}

void jack(Vector2 c, float r) {
    DrawCircleV(c, r + 2, Color{ 170, 170, 174, 255 });
    DrawCircleV(c, r, Color{ 70, 70, 74, 255 });
    DrawCircleV(c, r * 0.5f, Color{ 8, 8, 8, 255 });
}

void iconPlay(Vector2 c, float s, Color col) {
    DrawTriangle({ c.x - s * 0.4f, c.y - s * 0.5f }, { c.x - s * 0.4f, c.y + s * 0.5f }, { c.x + s * 0.5f, c.y }, col);
}
void iconStop(Vector2 c, float s, Color col) { DrawRectangleRec({ c.x - s * 0.4f, c.y - s * 0.4f, s * 0.8f, s * 0.8f }, col); }
void iconRec(Vector2 c, float s, Color col) { DrawCircleV(c, s * 0.48f, col); }

// ── widgets ──────────────────────────────────────────────────────────────
namespace {
// a rubber key: dark body, soft top highlight, pressed = sunk 1px
void key(Rectangle r, bool h, bool down, bool enabled) {
    const float dy = down ? 1.0f : 0.0f;
    DrawRectangleRounded({ r.x, r.y + 2, r.width, r.height }, 0.25f, 6, Color{ 0, 0, 0, 140 });
    const Rectangle b{ r.x, r.y + dy, r.width, r.height - 1 };
    const Color top = enabled ? (h ? Color{ 74, 74, 78, 255 } : Color{ 62, 62, 66, 255 }) : Color{ 46, 46, 48, 255 };
    const Color bot = enabled ? Color{ 40, 40, 43, 255 } : Color{ 36, 36, 38, 255 };
    DrawRectangleRounded(b, 0.25f, 6, bot);
    DrawRectangleRounded({ b.x + 1, b.y + 1, b.width - 2, b.height * 0.55f }, 0.3f, 6, top);
    DrawRectangleRoundedLinesEx(b, 0.25f, 6, 1.0f, Color{ 0, 0, 0, 200 });
}
} // namespace

bool button(Rectangle r, const std::string& label, Style st, bool enabled, float ts) {
    const bool h = enabled && hovered(r);
    const bool down = h && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    key(r, h, down, enabled);
    Color lamp{};
    bool hasLamp = true;
    switch (st) {
        case Style::Accent: lamp = T.accent; break;
        case Style::Good:   lamp = T.good; break;
        case Style::Rec:
        case Style::Danger: lamp = T.bad; break;
        default: hasLamp = false;
    }
    float tx = r.x + 8;
    if (hasLamp) { led({ r.x + 13, r.y + r.height * 0.5f + (down ? 1 : 0) }, enabled, lamp, 3.5f); tx = r.x + 22; }
    textBox(label, { tx, r.y + (down ? 1 : 0), r.x + r.width - 8 - tx, r.height }, ts, enabled ? T.text : T.faint, hasLamp ? 0 : 1, true);
    return h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

bool toggle(Rectangle r, const std::string& label, bool& v, Color on) {
    // a bat-handle toggle switch on a hex nut, with a status LED
    const bool h = hovered(r);
    const Vector2 c{ r.x + 13, r.y + r.height * 0.5f };
    DrawPoly(c, 6, 10, 0, Color{ 150, 150, 154, 255 });
    DrawPolyLinesEx(c, 6, 10, 0, 1, Color{ 60, 60, 64, 255 });
    DrawCircleV(c, 4, Color{ 30, 30, 32, 255 });
    const Vector2 tip{ c.x + (v ? 7.0f : -7.0f), c.y - 9 };
    DrawLineEx(c, tip, 4, Color{ 200, 200, 204, 255 });
    DrawCircleV(tip, 3, Color{ 230, 230, 234, 255 });
    led({ r.x + 34, c.y }, v, on, 3.5f);
    if (!label.empty()) textBox(label, { r.x + 44, r.y, r.width - 44, r.height }, 14, h ? T.text : T.dim, 0, true);
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { v = !v; return true; }
    return false;
}

bool chip(Rectangle r, const std::string& label, bool active, Color c) {
    // illuminated push-button: the cap glows when on
    const bool h = hovered(r);
    const bool down = h && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    DrawRectangleRounded({ r.x, r.y + 2, r.width, r.height }, 0.25f, 6, Color{ 0, 0, 0, 140 });
    const Rectangle b{ r.x, r.y + (down ? 1.0f : 0.0f), r.width, r.height - 1 };
    const Color cap = active ? c : mix(c, Color{ 34, 34, 36, 255 }, h ? 0.72f : 0.82f);
    DrawRectangleRounded(b, 0.25f, 6, cap);
    DrawRectangleRounded({ b.x + 2, b.y + 2, b.width - 4, b.height * 0.42f }, 0.3f, 6, withAlpha(WHITE, active ? 0.28f : 0.06f));
    DrawRectangleRoundedLinesEx(b, 0.25f, 6, 1, Color{ 0, 0, 0, 220 });
    if (active) DrawRectangleRounded({ b.x - 3, b.y - 3, b.width + 6, b.height + 6 }, 0.3f, 6, withAlpha(c, 0.12f));
    textBox(label, b, std::min(14.0f, r.height - 6), active ? Color{ 25, 20, 15, 255 } : T.dim, 1, true);
    return h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

bool slider(const char* sid, Rectangle r, float& v, float lo, float hi, const char* fmt, bool lg, Color c) {
    // horizontal fader: a slot with a scale and a ribbed cap
    const unsigned id = idOf(sid);
    const bool h = hovered(r);
    auto toT = [&](float x) { return lg ? (std::log(x / lo) / std::log(hi / lo)) : (x - lo) / (hi - lo); };
    auto fromT = [&](float t) { return lg ? lo * std::pow(hi / lo, t) : lo + t * (hi - lo); };
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) g_active = id;
    bool changed = false;
    if (g_active == id) {
        const float t = std::clamp((GetMouseX() - r.x - 6) / (r.width - 12), 0.0f, 1.0f);
        const float nv = fromT(t);
        if (nv != v) { v = nv; changed = true; }
    }
    const float t = std::clamp(toT(v), 0.0f, 1.0f);
    const float my = r.y + r.height * 0.5f;
    for (int k = 0; k <= 10; ++k) {
        const float x = r.x + 6 + (r.width - 12) * k / 10.0f;
        DrawLineEx({ x, my - (k % 5 ? 4.0f : 6.0f) - 3 }, { x, my - 3 }, 1, T.faint);
    }
    DrawRectangleRec({ r.x + 4, my - 1.5f, r.width - 8, 4 }, Color{ 8, 8, 8, 255 });
    DrawRectangleRec({ r.x + 4, my - 1.5f, (r.width - 8) * t, 4 }, withAlpha(c, 0.55f));
    const float cx = r.x + 6 + (r.width - 12) * t;
    const Rectangle cap{ cx - 6, my - 9, 12, 18 };
    DrawRectangleRounded({ cap.x, cap.y + 2, cap.width, cap.height }, 0.3f, 4, Color{ 0, 0, 0, 150 });
    DrawRectangleRounded(cap, 0.3f, 4, (h || g_active == id) ? Color{ 214, 214, 216, 255 } : Color{ 190, 190, 194, 255 });
    DrawLineEx({ cx, cap.y + 2 }, { cx, cap.y + cap.height - 2 }, 1.5f, Color{ 30, 30, 30, 255 });
    if ((h || g_active == id) && fmt) {
        char b[48]; snprintf(b, sizeof(b), fmt, v);
        g_tooltip = b; g_tipAt = GetMousePosition();
    }
    return changed;
}

bool fader(const char* sid, Rectangle r, float& v, float lo, float hi, const char* fmt, float defaultV) {
    const unsigned id = idOf(sid);
    const bool h = hovered(r);
    bool changed = false;
    const float top = r.y + 12, bot = r.y + r.height - 12;
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { g_active = id; g_dragStart = (float)GetMouseY(); g_dragVal = v; }
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) { v = defaultV; changed = true; }
    if (g_active == id) {
        const float fine = IsKeyDown(KEY_LEFT_SHIFT) ? 0.2f : 1.0f;
        const float nv = std::clamp(g_dragVal + (g_dragStart - GetMouseY()) / (bot - top) * (hi - lo) * fine, lo, hi);
        if (nv != v) { v = nv; changed = true; }
    }
    const float t = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
    const float cx = r.x + r.width * 0.5f;
    // scale
    for (int k = 0; k <= 12; ++k) {
        const float y = bot - (bot - top) * k / 12.0f;
        DrawLineEx({ r.x + 2, y }, { r.x + (k % 3 ? 7.0f : 11.0f), y }, 1, T.faint);
        DrawLineEx({ r.x + r.width - (k % 3 ? 7.0f : 11.0f), y }, { r.x + r.width - 2, y }, 1, T.faint);
    }
    // the slot
    DrawRectangleRec({ cx - 2.5f, top - 4, 5, bot - top + 8 }, Color{ 6, 6, 6, 255 });
    // the cap: wide, ribbed, with a white line
    const float y = bot - (bot - top) * t;
    const Rectangle cap{ cx - 15, y - 12, 30, 24 };
    DrawRectangleRounded({ cap.x, cap.y + 3, cap.width, cap.height }, 0.2f, 4, Color{ 0, 0, 0, 160 });
    DrawRectangleRounded(cap, 0.2f, 4, (h || g_active == id) ? Color{ 70, 70, 74, 255 } : Color{ 54, 54, 58, 255 });
    for (int k = -2; k <= 2; ++k) if (k) DrawLineEx({ cap.x + 3, y + k * 4.0f }, { cap.x + cap.width - 3, y + k * 4.0f }, 1, Color{ 30, 30, 32, 255 });
    DrawLineEx({ cap.x + 2, y }, { cap.x + cap.width - 2, y }, 2, Color{ 240, 236, 226, 255 });
    if ((h || g_active == id) && fmt) {
        char b[48]; snprintf(b, sizeof(b), fmt, v);
        g_tooltip = std::string(b) + "   (drag, shift = fine, right-click = reset)"; g_tipAt = GetMousePosition();
    }
    return changed;
}

bool knob(const char* sid, Vector2 c, float rad, float& v, float lo, float hi, const std::string& label, const char* fmt, float defaultV, Color capCol) {
    const unsigned id = idOf(sid);
    const Rectangle r{ c.x - rad - 4, c.y - rad - 4, rad * 2 + 8, rad * 2 + 8 };
    const bool h = hovered(r);
    bool changed = false;
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { g_active = id; g_dragStart = (float)GetMouseY(); g_dragVal = v; }
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) { v = defaultV; changed = true; }
    if (g_active == id) {
        const float fine = IsKeyDown(KEY_LEFT_SHIFT) ? 0.2f : 1.0f;
        const float nv = std::clamp(g_dragVal + (g_dragStart - GetMouseY()) / 160.0f * (hi - lo) * fine, lo, hi);
        if (nv != v) { v = nv; changed = true; }
    }
    const float t = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
    const float a0 = 135.0f, a1 = 405.0f;
    // tick marks printed on the panel
    for (int k = 0; k <= 10; ++k) {
        const float a = (a0 + (a1 - a0) * k / 10.0f) * DEG2RAD;
        DrawLineEx({ c.x + std::cos(a) * (rad + 3), c.y + std::sin(a) * (rad + 3) },
                   { c.x + std::cos(a) * (rad + (k % 5 ? 6.0f : 8.0f)), c.y + std::sin(a) * (rad + (k % 5 ? 6.0f : 8.0f)) }, 1, T.dim);
    }
    // skirt, body, cap
    DrawCircleV({ c.x + 1, c.y + 3 }, rad + 1, Color{ 0, 0, 0, 150 });
    DrawCircleGradient((int)c.x, (int)c.y, rad, Color{ 70, 70, 74, 255 }, Color{ 18, 18, 20, 255 });
    DrawCircleGradient((int)c.x, (int)(c.y - 1), rad * 0.72f, mix(capCol, WHITE, 0.15f), capCol);
    const float ang = (a0 + (a1 - a0) * t) * DEG2RAD;
    DrawLineEx({ c.x + std::cos(ang) * rad * 0.25f, c.y + std::sin(ang) * rad * 0.25f },
               { c.x + std::cos(ang) * (rad - 2), c.y + std::sin(ang) * (rad - 2) }, 2.2f, Color{ 245, 240, 230, 255 });
    if (!label.empty()) engrave(label, c.x - textWidth(label, 10, true) * 0.6f, c.y + rad + 8, 10, T.dim);
    if ((h || g_active == id) && fmt) {
        char b[48]; snprintf(b, sizeof(b), fmt, v);
        g_tooltip = std::string(b) + "   (drag up/down, shift = fine, right-click = reset)"; g_tipAt = GetMousePosition();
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
    // an LCD window with a small rubber "select" key at the right
    const Rectangle win{ r.x, r.y, r.width - 26, r.height };
    lcd(win);
    lcdText(current, { win.x + 8, win.y, win.width - 12, win.height }, std::min(17.0f, r.height - 10), h || open ? T.lcdText : mix(T.lcdText, T.lcdBg, 0.12f));
    const Rectangle k{ r.x + r.width - 22, r.y + 2, 22, r.height - 4 };
    key(k, h, open, true);
    const float ax = k.x + k.width * 0.5f, ay = k.y + k.height * 0.5f;
    DrawTriangle({ ax - 4, ay - 2 }, { ax, ay + 3 }, { ax + 4, ay - 2 }, T.text);
    if (h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (open) g_popup = Popup{};
        else {
            Popup p;
            p.id = id; p.anchor = r; p.options = options; p.layer = g_layer;
            if (notes) p.notes = *notes;
            const float itemH = 28, w = std::max(r.width, 230.0f);
            const float hgt = std::min(itemH * (float)options.size() + 10, 420.0f);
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
    lcd(r);
    if (f) DrawRectangleLinesEx(r, 1, withAlpha(T.lcdText, 0.6f));
    pushClip({ r.x + 4, r.y, r.width - 8, r.height });
    const float size = std::min(17.0f, r.height - 10);
    lcdText(s, { r.x + 8, r.y, 10000, r.height }, size, T.lcdText);
    if (f && std::fmod(GetTime(), 1.0) < 0.6) {
        const float cx = r.x + 8 + MeasureTextEx(g_mono, s.substr(0, (size_t)g_cursor).c_str(), size, 0).x;
        DrawRectangle((int)cx, (int)(r.y + 6), 2, (int)(r.height - 12), T.lcdText);
    }
    popClip();
    return changed;
}

int stomp(Rectangle r, const std::string& name, bool lit, Color body) {
    // a stompbox: painted cast body, two knobs, the LED, the footswitch, the name
    const bool h = hovered(r);
    DrawRectangleRounded({ r.x + 2, r.y + 4, r.width, r.height }, 0.12f, 6, Color{ 0, 0, 0, 150 });
    DrawRectangleRounded(r, 0.12f, 6, h ? mix(body, WHITE, 0.08f) : body);
    DrawRectangleRounded({ r.x + 3, r.y + 3, r.width - 6, r.height * 0.4f }, 0.15f, 6, withAlpha(WHITE, 0.08f));
    DrawRectangleRoundedLinesEx(r, 0.12f, 6, 1.0f, Color{ 0, 0, 0, 200 });
    const float kr = std::min(7.0f, r.width * 0.09f);
    for (int k = 0; k < 2; ++k) {
        const Vector2 kc{ r.x + r.width * (k ? 0.72f : 0.28f), r.y + 13 };
        DrawCircleV(kc, kr, Color{ 20, 20, 20, 255 });
        DrawLineEx(kc, { kc.x + (k ? 3.0f : -3.0f), kc.y - kr + 2 }, 1.5f, WHITE);
    }
    led({ r.x + r.width * 0.5f, r.y + 13 }, lit, T.bad, 3.0f);
    textBox(name, { r.x + 4, r.y + 24, r.width - 8, 18 }, 13, Color{ 245, 240, 230, 255 }, 1, true);
    const Vector2 fs{ r.x + r.width * 0.5f, r.y + r.height - 15 };
    DrawCircleV(fs, 9, Color{ 160, 160, 164, 255 });
    DrawCircleGradient((int)fs.x, (int)fs.y, 7, Color{ 225, 225, 228, 255 }, Color{ 120, 120, 124, 255 });
    // the remove button
    const Rectangle rm{ r.x + r.width - 22, r.y + 3, 19, 19 };
    const bool rh = hovered(rm);
    DrawRectangleRounded(rm, 0.25f, 4, rh ? Color{ 230, 60, 50, 255 } : Color{ 120, 30, 28, 255 });
    DrawLineEx({ rm.x + 5, rm.y + 5 }, { rm.x + 14, rm.y + 14 }, 2.0f, WHITE);
    DrawLineEx({ rm.x + 14, rm.y + 5 }, { rm.x + 5, rm.y + 14 }, 2.0f, WHITE);
    if (rh) tooltip("Remove this effect");
    if (rh && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return 2;
    if (h && !rh && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return 1;
    return 0;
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
    DrawRectangleRounded({ s.view.x + s.view.width - 7, y, 5, barH }, 1.0f, 4, withAlpha(T.metal, 0.6f));
}
float beginHScroll(const char* sid, Rectangle view, float contentW) {
    const unsigned id = idOf(sid);
    float& off = g_scroll[id];
    const float maxOff = std::max(0.0f, contentW - view.width);
    const Vector2 m = GetMousePosition();
    if (CheckCollisionPointRec(m, view) && inClip(m) && !coveredAbove(m) && IsKeyDown(KEY_LEFT_SHIFT))
        off -= GetMouseWheelMove() * 60.0f;
    if (maxOff > 0) {
        const float bw = std::max(40.0f, view.width * view.width / contentW);
        const Rectangle thumb{ view.x + (view.width - bw) * (off / maxOff), view.y + view.height - 8, bw, 6 };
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
    DrawRectangleRounded({ x, s.view.y + s.view.height - 7, bw, 5 }, 1.0f, 4, withAlpha(T.metal, 0.7f));
}

// ── modal ────────────────────────────────────────────────────────────────
Rectangle beginModal(const std::string& title, float w, float h) {
    pushLayer(1);
    const Rectangle screen{ 0, 0, (float)GetScreenWidth(), (float)GetScreenHeight() };
    blockRect(screen);
    DrawRectangleRec(screen, Color{ 0, 0, 0, 160 });
    const Rectangle r{ (screen.width - w) * 0.5f, (screen.height - h) * 0.5f, w, h };
    rackPanel(r);
    engrave(title, r.x + 30, r.y + 18, 15, T.text);
    return r;
}
void endModal() { popLayer(); }

void toast(const std::string& msg, Color c) { g_toasts.push_back({ msg, c, 5.0f }); }

void endFrame() {
    // ── dropdown list: a backlit LCD menu ────────────────────────────────
    if (g_popup.id) {
        Popup& p = g_popup;
        const Rectangle r = p.list;
        DrawRectangleRec({ r.x + 3, r.y + 5, r.width, r.height }, Color{ 0, 0, 0, 120 });
        DrawRectangleRec({ r.x - 3, r.y - 3, r.width + 6, r.height + 6 }, Color{ 50, 50, 54, 255 });
        lcd(r);
        const float itemH = 28;
        const float content = itemH * (float)p.options.size() + 10;
        const Vector2 m = GetMousePosition();
        if (CheckCollisionPointRec(m, r)) p.scroll = std::clamp(p.scroll - GetMouseWheelMove() * 40.0f, 0.0f, std::max(0.0f, content - r.height));
        BeginScissorMode((int)r.x, (int)r.y, (int)r.width, (int)r.height);
        for (size_t i = 0; i < p.options.size(); ++i) {
            const Rectangle it{ r.x + 4, r.y + 5 + itemH * (float)i - p.scroll, r.width - 8, itemH - 2 };
            const bool disabled = i < p.notes.size() && !p.notes[i].empty();
            const bool h = CheckCollisionPointRec(m, it) && CheckCollisionPointRec(m, r);
            if (h && !disabled) DrawRectangleRec(it, withAlpha(T.lcdText, 0.85f));
            lcdText(p.options[i], { it.x + 8, it.y, it.width - 16, it.height }, 16, disabled ? withAlpha(T.lcdText, 0.3f) : (h ? T.lcdBg : T.lcdText));
            if (disabled) lcdText(p.notes[i], { it.x + 8, it.y, it.width - 16, it.height }, 12, withAlpha(T.lcdText, 0.45f), 2);
            if (h && !disabled && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !p.openedThisFrame) p.result = (int)i;
        }
        EndScissorMode();
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !p.openedThisFrame && !CheckCollisionPointRec(m, r) && !CheckCollisionPointRec(m, p.anchor))
            g_popup = Popup{};
        else if (IsKeyPressed(KEY_ESCAPE)) g_popup = Popup{};
        else p.openedThisFrame = false;
    }
    // ── tooltip: a paper note ────────────────────────────────────────────
    auto paper = [&](float x, float y, float w, float h) {
        DrawRectangleRec({ x + 2, y + 3, w, h }, Color{ 0, 0, 0, 110 });
        DrawRectangleRec({ x, y, w, h }, Color{ 236, 228, 204, 250 });
    };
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
        paper(x, y, w + 20, h);
        for (size_t i = 0; i < lines.size(); ++i) text(lines[i], x + 10, y + 6 + 20.0f * i, 15, Color{ 44, 38, 30, 255 });
    } else if (!g_tooltip.empty() && g_active) {
        const std::string v = g_tooltip.substr(0, g_tooltip.find("   ("));
        const float w = MeasureTextEx(g_mono, v.c_str(), 16, 0).x;
        lcd({ g_tipAt.x + 14, g_tipAt.y - 32, w + 16, 24 });
        lcdText(v, { g_tipAt.x + 22, g_tipAt.y - 32, w + 4, 24 }, 16, T.lcdText);
    }
    // ── toasts: notes pinned bottom right ────────────────────────────────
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
        const Rectangle r{ GetScreenWidth() - w - 52.0f, y - h, w + 32, h };
        DrawRectangleRec({ r.x + 2, r.y + 3, r.width, r.height }, withAlpha(Color{ 0, 0, 0, 255 }, 0.4f * alpha));
        DrawRectangleRec(r, withAlpha(Color{ 236, 228, 204, 255 }, alpha));
        led({ r.x + 12, r.y + 15 }, true, withAlpha(t.c, alpha), 3.5f);
        for (size_t k = 0; k < lines.size(); ++k) text(lines[k], r.x + 22, r.y + 8 + 22.0f * k, 16, withAlpha(Color{ 44, 38, 30, 255 }, alpha));
        y -= h + 10;
    }
}

} // namespace ui
