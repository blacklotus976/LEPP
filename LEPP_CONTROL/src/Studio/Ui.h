// Ui.h -- a small immediate-mode widget kit on raylib for LEPP Studio.
//
// Every widget takes an absolute rectangle and returns true when the user
// changed something this frame. Overlays (dropdown lists, modal windows) live
// on higher LAYERS: a widget is only hot when no overlay of a higher layer
// covers the mouse, so clicks never fall through a popup.
#pragma once
#include "raylib.h"
#include <string>
#include <vector>

namespace ui {

struct Theme {
    Color bg      { 14, 15, 19, 255 };
    Color side    { 20, 22, 28, 255 };
    Color panel   { 24, 26, 33, 255 };
    Color card    { 32, 35, 44, 255 };
    Color cardHi  { 42, 46, 58, 255 };
    Color border  { 52, 57, 72, 255 };
    Color text    { 232, 234, 240, 255 };
    Color dim     { 140, 146, 162, 255 };
    Color faint   { 90, 95, 110, 255 };
    Color accent  { 99, 140, 255, 255 };    // blue
    Color accent2 { 255, 160, 70, 255 };    // amber
    Color good    { 80, 210, 130, 255 };
    Color warn    { 245, 200, 70, 255 };
    Color bad     { 240, 80, 80, 255 };
    Color rec     { 230, 55, 65, 255 };
};
extern Theme T;

// Per-group colours (lane stripes, clips, meters).
Color groupColor(int index);
Color withAlpha(Color c, float a);
Color mix(Color a, Color b, float t);

void init();                 // fonts -- after InitWindow
void shutdown();
void beginFrame();
void endFrame();             // draws dropdown lists, tooltips, toasts

// ── layers / clipping ───────────────────────────────────────────────────
void pushLayer(int layer);   // 0 = page, 1 = modal, 2 = popup inside a modal
void popLayer();
void blockRect(Rectangle r); // this frame, at the current layer: covers lower layers
void pushClip(Rectangle r);  // scissor + hit-test clip
void popClip();
bool hovered(Rectangle r);   // mouse over r, not covered, inside the clip

// ── text ─────────────────────────────────────────────────────────────────
void text(const std::string& s, float x, float y, float size, Color c, bool bold = false);
float textWidth(const std::string& s, float size, bool bold = false);
// Draws s inside width w (ellipsis if too long). align: 0 left, 1 centre, 2 right.
void textBox(const std::string& s, Rectangle r, float size, Color c, int align = 0, bool bold = false);

// ── drawing helpers ──────────────────────────────────────────────────────
void card(Rectangle r, Color c, float round = 0.18f);
void outline(Rectangle r, Color c, float round = 0.18f, float thick = 1.0f);
void meter(Rectangle r, float peak, bool vertical = false);
void iconPlay(Vector2 c, float s, Color col);
void iconStop(Vector2 c, float s, Color col);
void iconRec(Vector2 c, float s, Color col);

// ── widgets ──────────────────────────────────────────────────────────────
enum class Style { Normal, Accent, Danger, Ghost, Rec, Good };
bool button(Rectangle r, const std::string& label, Style st = Style::Normal, bool enabled = true, float textSize = 17);
bool toggle(Rectangle r, const std::string& label, bool& v, Color on = T.accent);     // pill switch + label
bool chip(Rectangle r, const std::string& label, bool active, Color c);               // small toggle-looking button
bool slider(const char* id, Rectangle r, float& v, float lo, float hi, const char* fmt, bool log = false, Color c = T.accent);
bool knob(const char* id, Vector2 center, float radius, float& v, float lo, float hi, const std::string& label, const char* fmt, float defaultV);
// Dropdown. Returns true (and sets `picked`) the frame an option is chosen.
bool combo(const char* id, Rectangle r, const std::string& current, const std::vector<std::string>& options,
           std::string& picked, const std::vector<std::string>* disabledNotes = nullptr);
bool textInput(const char* id, Rectangle r, std::string& s);
void tooltip(const std::string& s);      // shown if the LAST widget/rect checked with hovered() is hovered
void tooltipFor(Rectangle r, const std::string& s);

// ── scrolling ────────────────────────────────────────────────────────────
// Returns the scroll offset; draw content at y - offset. Wheel scrolls it.
float beginScroll(const char* id, Rectangle view, float contentH);
void endScroll();
float beginHScroll(const char* id, Rectangle view, float contentW);   // horizontal (shift+wheel / bar)
void endHScroll();

// ── modal ────────────────────────────────────────────────────────────────
// Dims the page and returns the window rect; call pushLayer(1) is done for you.
Rectangle beginModal(const std::string& title, float w, float h);
void endModal();

// ── notifications ────────────────────────────────────────────────────────
void toast(const std::string& msg, Color c = T.good);

// Ids hashed from strings.
unsigned idOf(const char* s);
// Mouse is being dragged by the widget with this id.
bool isActive(unsigned id);

} // namespace ui
