// Ui.h -- a small immediate-mode widget kit on raylib for LEPP Studio, drawn
// like studio hardware: brushed-metal rack panels with screws and engraved
// labels, amber LCD selectors, rubber push-buttons with LEDs, skirted knobs,
// fader caps, VU meters with a needle, stompbox pedals, tape labels.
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
    Color bg      { 22, 21, 20, 255 };     // the room
    Color side    { 30, 29, 28, 255 };
    Color panel   { 38, 39, 42, 255 };     // anodised rack panel
    Color card    { 48, 49, 53, 255 };
    Color cardHi  { 60, 62, 67, 255 };
    Color border  { 18, 18, 19, 255 };     // panel seams
    Color text    { 226, 220, 205, 255 };  // cream engraving
    Color dim     { 160, 154, 140, 255 };
    Color faint   { 108, 104, 96, 255 };
    Color accent  { 255, 176, 64, 255 };   // amber (LCD, lamps)
    Color accent2 { 214, 120, 60, 255 };   // orange
    Color good    { 70, 210, 110, 255 };   // green LED
    Color warn    { 245, 200, 70, 255 };
    Color bad     { 230, 64, 52, 255 };    // red LED
    Color rec     { 222, 48, 40, 255 };
    Color lcdBg   { 26, 20, 10, 255 };
    Color lcdText { 255, 178, 70, 255 };
    Color metal   { 150, 152, 156, 255 };
};
extern Theme T;

// Per-group colours (tape labels, knob caps, clips).
Color groupColor(int index);
Color withAlpha(Color c, float a);
Color mix(Color a, Color b, float t);

void init();                 // fonts + generated textures -- after InitWindow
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
// Engraved panel lettering (uppercase, spaced, with a dark cut shadow).
void engrave(const std::string& s, float x, float y, float size = 11, Color c = T.text);
void lcdText(const std::string& s, Rectangle r, float size, Color c, int align = 0);   // monospaced LCD font

// ── hardware drawing ─────────────────────────────────────────────────────
void card(Rectangle r, Color c, float round = 0.18f);
void outline(Rectangle r, Color c, float round = 0.18f, float thick = 1.0f);
void room(Rectangle r);                                  // wall + desk background
void rackPanel(Rectangle r, bool silver = false);        // brushed panel, bevel, 4 screws
void rackRails(Rectangle r);                             // the two side rails with holes
void woodCheek(Rectangle r);                             // wooden side panel
void screw(Vector2 c, float r = 5.0f);
void led(Vector2 c, bool on, Color col, float r = 4.0f);
void lcd(Rectangle r);                                   // the dark window of a display
void tape(Rectangle r, const std::string& label, Color c);   // masking-tape label
void meter(Rectangle r, float peak, bool vertical = false);  // LED ladder
// Analog VU meter with a needle (ballistics kept per id).
void vu(const char* id, Rectangle r, float peak, const std::string& label = "VU");
void jack(Vector2 c, float r = 7.0f);
void iconPlay(Vector2 c, float s, Color col);
void iconStop(Vector2 c, float s, Color col);
void iconRec(Vector2 c, float s, Color col);

// ── widgets ──────────────────────────────────────────────────────────────
enum class Style { Normal, Accent, Danger, Ghost, Rec, Good };
// Rubber push-button; Accent/Good/Rec/Danger light its LED.
bool button(Rectangle r, const std::string& label, Style st = Style::Normal, bool enabled = true, float textSize = 15);
bool toggle(Rectangle r, const std::string& label, bool& v, Color on = T.accent);     // bat toggle switch + label
bool chip(Rectangle r, const std::string& label, bool active, Color c);               // illuminated push-button
bool slider(const char* id, Rectangle r, float& v, float lo, float hi, const char* fmt, bool log = false, Color c = T.accent);
// Vertical console fader (long throw, cap, scale).
bool fader(const char* id, Rectangle r, float& v, float lo, float hi, const char* fmt, float defaultV);
bool knob(const char* id, Vector2 center, float radius, float& v, float lo, float hi, const std::string& label, const char* fmt,
          float defaultV, Color cap = Color{ 40, 40, 42, 255 });
// LCD selector. Returns true (and sets `picked`) the frame an option is chosen.
bool combo(const char* id, Rectangle r, const std::string& current, const std::vector<std::string>& options,
           std::string& picked, const std::vector<std::string>* disabledNotes = nullptr);
bool textInput(const char* id, Rectangle r, std::string& s);
// A stompbox pedal: returns 1 = body clicked, 2 = the red x (remove) clicked.
int stomp(Rectangle r, const std::string& name, bool lit, Color body);
void tooltip(const std::string& s);      // shown if the LAST widget/rect checked with hovered() is hovered
void tooltipFor(Rectangle r, const std::string& s);

// ── scrolling ────────────────────────────────────────────────────────────
float beginScroll(const char* id, Rectangle view, float contentH);
void endScroll();
float beginHScroll(const char* id, Rectangle view, float contentW);   // horizontal (shift+wheel / bar)
void endHScroll();

// ── modal ────────────────────────────────────────────────────────────────
Rectangle beginModal(const std::string& title, float w, float h);
void endModal();

// ── notifications ────────────────────────────────────────────────────────
void toast(const std::string& msg, Color c = T.good);

unsigned idOf(const char* s);
bool isActive(unsigned id);

} // namespace ui
