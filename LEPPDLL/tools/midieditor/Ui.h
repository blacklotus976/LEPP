// Ui.h -- immediate-mode widgets for the editor window: text, buttons, sliders,
// menus and modal screens that sit on top of everything else.
#pragma once
#include "raylib.h"
#if RAYLIB_VERSION_MAJOR < 5 || (RAYLIB_VERSION_MAJOR == 5 && RAYLIB_VERSION_MINOR < 5)
#define DrawRectangleRoundedLinesEx(r, round, seg, thick, col) DrawRectangleRoundedLines(r, round, seg, thick, col)   // raylib 5.0 name
#endif
#include <functional>
#include <string>
#include <vector>

namespace ui {

// Colours
inline Color rgb(int r, int g, int b, int a = 255) { return Color{ (unsigned char)r, (unsigned char)g, (unsigned char)b, (unsigned char)a }; }
inline Color fromU32(unsigned int c) { return Color{ (unsigned char)(c >> 24), (unsigned char)(c >> 16), (unsigned char)(c >> 8), (unsigned char)c }; }
Color mixc(Color a, Color b, float t);
inline Color alpha(Color c, float a) { c.a = (unsigned char)(c.a * a); return c; }
struct Theme {
    Color bg = rgb(17, 18, 21), panel = rgb(25, 26, 30), panel2 = rgb(35, 37, 42), line = rgb(50, 52, 59);
    Color text = rgb(226, 228, 232), dim = rgb(148, 152, 162), faint = rgb(100, 104, 114);
    Color accent = rgb(74, 136, 228), good = rgb(62, 178, 132), bad = rgb(222, 84, 84), blue = rgb(92, 156, 246);
    Color strip = rgb(21, 22, 26), stripDim = rgb(18, 19, 22);
};
inline const Theme T;

void init();
void shutdown();
void beginFrame();
void endFrame();                 // menus, tooltips, then the frame's input state rolls over

// Text. align: -1 left, 0 centre, 1 right.
float textWidth(const std::string& s, float size, bool bold = false);
void text(const std::string& s, float x, float y, float size, Color c, int align = -1, bool bold = false);
void textFit(const std::string& s, Rectangle r, float size, Color c, int align = -1, bool bold = false);   // cut to fit, vertically centred

// Input. While an overlay is up, what lies under it does not react.
Vector2 mouse();
bool over(Rectangle r);
bool pressed(Rectangle r, int button = MOUSE_BUTTON_LEFT);
bool anyPress();
void consumeClick();
void block(Rectangle r);         // nothing below this rectangle reacts, starting next frame
void setOverlay(bool on);        // the widgets that follow sit on top

// Widgets
bool button(Rectangle r, const std::string& label, bool on = false, Color onColor = T.accent, float size = 14.0f);
bool iconToggle(Rectangle r, const char* label, bool on, Color onColor);   // small square letter buttons
bool slider(int id, Rectangle r, float& v, float lo, float hi);
void tooltip(const std::string& s);
bool hoverTip(Rectangle r, const std::string& s);
void panel(Rectangle r, Color c = T.panel, float round = 0.02f);
bool dragging();                 // a slider is being dragged

// Scroll area state: wheel over r moves `offset`, clamped so the content stays reachable.
void scrollArea(Rectangle r, float& offset, float contentH, float step = 40.0f);

// Menus. Items may have children (a submenu) or an action.
struct Item {
    std::string label, keys;
    std::function<void()> action;
    std::vector<Item> children;
    bool enabled = true, checked = false, separator = false;
    Item() = default;
    Item(std::string l, std::function<void()> a, std::string k = "", bool en = true, bool ch = false)
        : label(std::move(l)), keys(std::move(k)), action(std::move(a)), enabled(en), checked(ch) {}
    Item(std::string l, std::vector<Item> kids, bool en = true) : label(std::move(l)), children(std::move(kids)), enabled(en) {}
    static Item sep() { Item i; i.separator = true; return i; }
};
void openMenu(std::vector<Item> items, float x, float y);
bool menuOpen();
void closeMenus();

} // namespace ui
