#include <functional>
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
#include <map>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>
#include "../../src/SoundEffects/GuitarAmp/DrumKitTables.h"

fxui::Shared* fxuiOpenShared(const char* name);
bool fxuiParentAlive(unsigned long pid);
bool fxuiCursor(void* hwnd, float sw, float sh, float* x, float* y);   // FxUiShm.cpp: the pointer from Windows itself
static Vector2 gMouseDl{};   // this frame's pointer move, from uiMouse (raylib's GetMouseDelta has the same wrong unit)
static Vector2 uiMouse() {   // every mouse read: Windows' cursor, scaled to the logical screen (raylib's own is off on scaled displays with 5.5)
    if (!std::getenv("LEPP_FXUI_SHOT")) { float x, y; if (fxuiCursor(GetWindowHandle(), (float)GetScreenWidth(), (float)GetScreenHeight(), &x, &y)) return Vector2{ x, y }; }
    return GetMousePosition();
}
bool fxuiOpenManual();   // FxUiShm.cpp: the HTML manual in its own window (false: none found)
static const bool gManualDry = [] { if (const char* d = std::getenv("LEPP_FXUI_MANUAL_DRY")) if (*d == '1') fxuiOpenManual(); return true; }();   // tests: the help button's path, nothing opened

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
bool  gCtrlView = false; float gViewZoom = 1.0f;   // the view: Ctrl held (nothing takes a click), the zoom
bool  gUiHot = false;                    // hovering a UI-only control (the LIGHTS lever): not a param, but the pedal is not grabbed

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
// A knob's position 0..1 for a value, and back: a LOG knob (Param::taper 1) turns by equal ratios (a frequency knob spends as much travel
// on 1.5-3 kHz as on 6-12 kHz); a linear one exactly as before.
inline bool  isLogKnob(const fxui::Param& p) { return p.taper == 1 && p.lo > 0.f && p.hi > p.lo; }
inline float knobT(const fxui::Param& p, float v) {
    if (!isLogKnob(p)) return (v - p.lo) / std::max(1e-6f, p.hi - p.lo);
    return std::clamp(std::log(std::max(v, p.lo) / p.lo) / std::log(p.hi / p.lo), 0.f, 1.f);
}
inline float knobV(const fxui::Param& p, float t) { return p.lo * std::pow(p.hi / p.lo, std::clamp(t, 0.f, 1.f)); }   // (log knobs only)
int findParam(const char* name) {
    for (int i = 0; i < g->paramCount; ++i) if (std::strcmp(g->params[i].name, name) == 0) return i;
    return -1;
}

// ── Text ─────────────────────────────────────────────────────────────────────
// The screen's font is a distance field (FONT_SDF): every letter is sharp at any size and any zoom (the window scales the whole
// canvas, the large views magnify it 2x and more; a plain bitmap atlas went soft and grey there). Drawn through a small shader.
Shader gSdf{}; bool gSdfOn = false;
// (2026-12-04) small text (under 30 px on screen) is drawn with a font RASTERISED AT THAT PIXEL SIZE (hinted, like the system's own text)
// and placed on whole pixels: the distance field made thin, soft letters there. Each size is made once (a few ms) and kept.
std::vector<int> gGlyphSet;
Font pixelFont(int px) {
    static std::map<int, Font> cache; static bool failed = false;
    auto it = cache.find(px); if (it != cache.end()) return it->second;
    Font f{}; if (!failed && !gGlyphSet.empty()) { f = LoadFontEx("C:/Windows/Fonts/segoeuib.ttf", px, gGlyphSet.data(), (int)gGlyphSet.size()); if (f.texture.id == 0) failed = true; else SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR); }
    cache[px] = f; return f;
}
void fontDraw(Font f, const char* s, Vector2 p, float size, float spacing, Color c) {
    if (f.texture.id == gFont.texture.id && gCam.zoom > 0.f) {
        const float spx = size * gCam.zoom;
        if (spx >= 5.f && spx < 30.f) {
            const Font pf = pixelFont((int)std::lround(spx));
            if (pf.texture.id) {
                const Vector2 sp = GetWorldToScreen2D(p, gCam), snapped{ std::round(sp.x), std::round(sp.y) };
                DrawTextEx(pf, s, GetScreenToWorld2D(snapped, gCam), size, spacing, c);
                return;
            }
        }
    }
    const bool sdf = gSdfOn && f.texture.id == gFont.texture.id;
    if (sdf) BeginShaderMode(gSdf);
    DrawTextEx(f, s, p, size, spacing, c);
    if (sdf) EndShaderMode();
}
void text(const char* s, float x, float y, float size, Color c, int align = 0 /*-1 left 0 centre 1 right*/) {
    if (gCam.zoom > 0.f && size * gCam.zoom < 9.f) { const float grow = 9.f / gCam.zoom - size; y -= grow * 0.5f; size += grow; }   // never under 9 px on screen: readable on a small window too
    const Vector2 m = MeasureTextEx(gFont, s, size, size * 0.06f);
    float px = align < 0 ? x : align > 0 ? x - m.x : x - m.x * 0.5f;
    fontDraw(gFont, s, Vector2{ px, y }, size, size * 0.06f, c);
}

// (22) a name too long for its row SLIDES: it runs through the row a letter at a time (a pause at the start), so every name can be read
void slideText(const char* s, float x, float y, float size, Color c, float maxW) {
    if (maxW <= 0 || MeasureTextEx(gFont, s, size, size * 0.06f).x <= maxW) { text(s, x, y, size, c, -1); return; }
    const std::string loop = std::string(s) + "     " + s; const size_t len = std::strlen(s) + 5;
    const double t = GetTime() * 4.0; const size_t step = (size_t)std::fmod(t, (double)len + 8.0);   // 8 steps of pause at the start
    std::string w = loop.substr(step > 8 ? step - 8 : 0);
    while (w.size() > 1 && MeasureTextEx(gFont, w.c_str(), size, size * 0.06f).x > maxW) w.pop_back();
    text(w.c_str(), x, y, size, c, -1);
}
// a control's name under it: at most `maxW` wide (0 = any), the type shrinking to fit so neighbours never meet
float gLabelW = 0.f;
void label(const char* s, float x, float y, float size, Color c) {
    if (gLabelW > 0.f) { const float w = MeasureTextEx(gFont, s, size, size * 0.06f).x; if (w > gLabelW) size = std::max(8.f, size * gLabelW / w); }
    text(s, x, y, size, c);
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
bool hit(Rectangle r) { return !gNoInput && !gCtrlView && CheckCollisionPointRec(gMouse, r) && (gDrawingDeck || !CheckCollisionPointRec(gMouse, gDeckShield)); }
bool hitCircle(Vector2 c, float r) { return !gNoInput && !gCtrlView && CheckCollisionPointCircle(gMouse, c, r); }

// Vertical drag / wheel / right-click on a continuous control. Returns true if it moved.
void continuousInput(int i, bool hovered, float pixelsForFullRange) {
    const fxui::Param& p = g->params[i];
    if (hovered) gHot = i;
    if (hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { gActive = i; gLocal[i] = p.value; gDragAccum = 0.f; }
    if (hovered && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) send(i, gDefault[i]);
    const float wheel = hovered ? GetMouseWheelMove() : 0.f;
    if (wheel != 0.f) { gLocal[i] = p.value; const float st = IsKeyDown(KEY_LEFT_SHIFT) ? 0.005f : 0.02f;
                        send(i, isLogKnob(p) ? knobV(p, knobT(p, p.value) + wheel * st) : p.value + wheel * (p.hi - p.lo) * st); }
    if (gActive == i) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            const float dy = -gMouseDl.y / gCam.zoom;
            const float fine = IsKeyDown(KEY_LEFT_SHIFT) ? 0.15f : 1.f;
            if (dy != 0.f) send(i, isLogKnob(p) ? knobV(p, knobT(p, gLocal[i]) + dy * fine / pixelsForFullRange) : gLocal[i] + dy * fine * (p.hi - p.lo) / pixelsForFullRange);
        } else gActive = -1;
    }
}

// ── Widgets ──────────────────────────────────────────────────────────────────
// Skirted amp knob ("chicken-head" pointer on a black skirt with 0-10 scale).
bool gCompactSel = false;   // selectors on a pedal: drawn small, no window or label below
// A control that cannot be heard right now, by design (a parametric EQ's frequency with its gain at 0; the second microphone's controls
// with it switched off; the IR controls with no IR in use; the gate's timing with the gate off): drawn dimmed, so it is clear why
// turning it changes nothing yet. It still works: the moment its partner wakes up, it takes effect.
// a SECTION LEVER that is OFF greys every knob of its section (the engine holds them at the plain amp's values)
bool sectionLeverOff(int i) {
    const std::string n = g->params[i].name;
    static const char* const noise[] = { "hum", "mains", "hiss", "hiss_color", "buzz", "noise_floor" };
    const char* lever = nullptr;
    for (const char* q : noise) if (n == q) lever = "sec_noise";
    if (!lever && n.rfind("sec_", 0) != 0) { const std::string gr = g->params[i].group;
        lever = gr == "PREAMP+" ? "sec_feel" : gr == "SUPPLY" ? "sec_supply" : gr == "OUTPUT" ? "sec_output" : gr == "VOICING" ? "sec_voicing" : gr == "STAGES" ? "sec_stages"
              : gr == "GUITAR" ? "sec_guitar" : gr == "STACK PARTS" ? "sec_stack" : gr == "CAB+" ? "sec_cabplus" : nullptr; }
    if (lever) { const int j = findParam(lever); if (j >= 0 && valueOf(j) < 0.5f) return true; }
    return false;
}
bool inertNow(int i) {
    static const struct { const char* knob; const char* by; float offAt; bool prefix; } rules[] = {
        { "dist_midf", "dist_mid", 0.0f, false }, { "mic2_", "mic2_mode", 0.0f, true }, { "mic_align", "mic2_mode", 0.0f, false },
        { "ir_blend", "cab_mode", 0.0f, false }, { "ir_mix", "cab_mode", 0.0f, false }, { "gate_release", "noise_gate", 0.0f, false }, { "gate_hold", "noise_gate", 0.0f, false } };
    const std::string n = g->params[i].name;
    {   // (2026-12-11) the rest of the controls measured silent in a fresh amp (deadknobs.py): each needs a partner that is off
        const auto val = [&](const char* k, float dflt) { const int j = findParam(k); return j >= 0 ? valueOf(j) : dflt; };
        static const char* const voiced[] = { "gain_pos", "in_gain", "stage_gain", "stage_invert", "gain_split", "post_gain", "stack_pos", "last_bias",
                                              "miller_hz", "cath_hz", "cath_db", "bleed_hz", "bleed_db", "pot_bright_hz", "pot_lp_hz" };
        if (n == "boost_tstage") { const long bt = std::lround(val("boost_type", 0.f)); return bt < 1 || bt > 4; }                                       // (2026-12-16) the TS808 tone stage: Mid-hump only
        if (n == "boost_kdiode") return std::lround(val("boost_type", 0.f)) != 5;   // (2026-12-16) the Klon's clipping pair
        if (n == "boost_tone") { const long bt = std::lround(val("boost_type", 0.f)); return bt != 5 && bt != 6 && !(bt == 1 && val("boost_tstage", 0.f) >= 0.5f) && !(bt >= 1 && bt <= 4 && val("boost_tstage", 0.f) >= 1.5f); }   // Klon: TONE = its TREBLE; RAT: its FILTER
        if (n == "boost_asym" || n == "boost_lvl") { const long bt = std::lround(val("boost_type", 0.f)); if (bt == 5 || bt == 6) return true; }   // the Klon and RAT circuits have no bias knob; their level is always matched
        if (n == "gain_split") return val("stage_voice", 0.f) < 0.5f || val("gain_pos", 0.f) < 0.5f;   // (2026-12-15) GAIN POS 0: both parts of the pot sit before the first tube (probe: 0.00 dB)
        for (const char* q : voiced) if (n == q) return val("stage_voice", 0.f) < 0.5f;                  // the voiced preamp's own parts: VOICED off
        if (n == "clean_headroom") return val("preamp_bypass", 1.f) >= 0.5f;                              // only the PREAMP-off clean stage uses it
        if (n == "pickup_h" || n == "load_k") return val("cable_pf", 0.f) <= 0.f;                         // the guitar's load: CABLE pF 0 = off
        if (n == "pres_post") return val("power_model", 1.f) < 0.5f || std::fabs(val("presence", 5.f) - 5.f) < 0.01f;
        if (n == "res_post") return val("power_model", 1.f) < 0.5f || std::fabs(val("resonance", 5.f) - 5.f) < 0.01f;
        if (n == "room_size") return val("room", 0.f) <= 0.f;
        if (n == "mic1_pan" || n == "mic1_flip") return val("mic2_mode", 0.f) < 0.5f;
        if (n == "zpl_r" || n == "zpl_drive") return val("zpl_shape", 0.f) < 0.5f && val("zpl_dyn", 0.f) >= 0.5f;   // (2026-12-15) Z-PLANE z^p, DYN Even: a plain gain the level match takes back
        // (2026-12-15) amp controls a mode leaves out (amp_dep_audit.py: silent there by the circuit)
        static const char* const phys[] = { "bias_x", "pi_balance", "xfmr_drive", "xfmr_low", "xfmr_high", "xfmr_q", "pi_hz", "pres_hz", "spk_load", "spk_imp", "damping", "pwr_hard", "load_fc", "load_q" };
        for (const char* q : phys) if (n == q) return val("power_model", 1.f) < 0.5f;                                   // the PHYSICAL power amp's own parts
        if (n == "power_bias") return val("power_model", 1.f) < 0.5f || val("power_mode", 0.f) > 1.5f;              // and not in class A (cathode bias sets itself)
        if (n == "sag") return val("power_mode", 0.f) > 1.5f;                                                          // class A draws a steady current: nothing to sag
        if (n == "mid") return std::lround(val("stack_model", 0.f)) == 6 && val("tone_stack", 0.f) < 0.5f;            // the Deluxe circuit has no MIDDLE pot
        if (n == "bass_taper") return val("tone_stack", 0.f) >= 0.5f || std::lround(val("stack_model", 0.f)) == 4;
        if (n == "stage_hp") return 27.0 * std::pow(10.0, val("tight", 3.5f) / 10.0) >= 80.0;   // (2026-12-16) the later stages follow TIGHT at 90 %: above TIGHT 4.7 the floor never shows
        if (n == "treb_taper") return val("tone_stack", 0.f) >= 0.5f || std::lround(val("stack_model", 0.f)) == 4;     // the AC30's treble is audio taper already     // a pot taper: the Interacting stacks with a BASS pot
        if (n == "stack_c1" || n == "stack_c2" || n == "stack_c3" || n == "stack_r4") return val("tone_stack", 0.f) >= 0.5f;   // the Interacting stack's parts
        // (2026-12-15) the new parts: STACK MORPH (and its target), PRE TUBE, XFMR HYST
        if (n == "stack_morph") return val("tone_stack", 0.f) >= 0.5f;
        if (n == "stack_to") return val("tone_stack", 0.f) >= 0.5f || val("stack_morph", 0.f) <= 0.f;
        if (n == "pre_tube") return val("tube_model", 1.f) >= 0.5f;                                                    // only the Triode curve has a tube type
        if (n == "xfmr_hyst") return val("power_model", 1.f) < 0.5f || val("xfmr_drive", 0.12f) <= 0.005f;            // the memory of a core that saturates
        if (n == "box_res") { const long e = std::lround(val("cab_enclosure", 2.f)); return e == 3 || e == 6 || e == 7; }   // an open back has no closed-box resonance
        if (n == "bloom") return val("preamp_stages", 2.f) < 1.5f;                                                     // grid conduction charges the cap to the NEXT stage
        // (2026-12-15) pedal controls a mode leaves out (pedal_dep_audit.py: each is silent in that mode by the circuit, not by accident)
        if (n == "fuzz_bass") return val("fuzz_type", 0.f) >= 0.5f && val("fuzz_bpre", 0.f) < 0.5f;                   // (2026-12-16) BASS CUT ON All types: every type
        if (n == "fuzz_bpre") return val("fuzz_type", 0.f) < 0.5f;                                                    // the Classic fuzz has its BASS CUT anyway
        if (n == "fuzz_clip") return val("fuzz_type", 0.f) >= 0.5f; if (n == "fuzz_asym") { const float t = val("fuzz_type", 0.f); return t >= 0.5f && t < 2.5f; }   // (12-17) Face Ge / Si: ASYM = their BIAS (Q2 starve)   // (2026-12-17) Face Ge / Si: no clip or bias knob either          // the Classic fuzz's own parts
        if (n == "fuzz_tone") return val("fuzz_type", 0.f) >= 1.5f;   // (2026-12-17) Face Ge / Si have no tone control either                                                   // the Germanium (Face) circuit has no tone control
        if (n == "wah_rate") return val("wah_auto", 0.f) >= 0.5f;
        if (n == "talk_edge") return val("talk_vowel", 0.f) + val("talk_talk", 0.6f) <= 1.0f;                         // VOWEL + TALK never reaches the end                                                      // MODE Pick: the playing moves it, no LFO
        if (n == "reverb_tlaw") { const float t = val("reverb_type", 0.f); return t < 0.5f || (t > 1.5f && t < 2.5f); }   // Hall and Room only
        if (n == "dop_len") { const float m = val("dop_mode", 0.f); return (m > 0.5f && m < 1.5f) || m > 2.5f; }      // the Follow modes capture nothing
        if (n == "sinh_drive" || n == "sinh_mode" || n == "sinh_tame") return val("sinh_harm", 8.f) < 1.5f && val("sinh_type", 0.f) < 0.5f;   // one odd term: sinh's z alone, a straight line
    }
    if (sectionLeverOff(i)) return true;
    for (const auto& r : rules) {
        if (r.prefix ? n.rfind(r.knob, 0) != 0 || n == "mic2_mode" : n != r.knob) continue;
        const int j = findParam(r.by); if (j < 0) return false;
        if (n == "ir_mix") return valueOf(j) < 1.5f;   // the blend of the model and the IRs: only in CAB MODE Both
        return std::fabs(valueOf(j) - r.offAt) < 0.05f;
    }
    return false;
}
// ── The 3D look (the amp head and the cabinet; the pedals keep the flat look for now, to compare) ──
// One light from the upper left. A control is a short cylinder: a soft contact shadow on the panel, the side wall seen below
// the top face (darker), a top face shaded by a gradient towards the light, a bright rim arc on the lit side, a knurled edge
// whose ridges catch the light by angle, and a specular spot. Printed parts (ticks, numbers, names) are sized to the row so
// neighbours never meet: gKnobNumbers off draws the scale without numbers and the name closer.
bool gStyle3D = false;      // set while the head and the cabinet draw
bool gKnobNumbers = true;   // the 0-10 numbers around a knob (off where rows are tight)
void softShadow(Vector2 c, float r, float lift) {
    for (int k = 4; k >= 1; --k) DrawCircleV(Vector2{ c.x + lift * 0.6f, c.y + lift }, r + k * lift * 0.35f, rgb(0, 0, 0, 22));
    DrawCircleV(Vector2{ c.x + lift * 0.35f, c.y + lift * 0.6f }, r + 0.5f, rgb(0, 0, 0, 110));
}
void litDisc(Vector2 c, float r, Color base, float shade) {   // a top face lit from the upper left
    DrawCircleV(c, r, mix(base, BLACK, shade));
    for (int k = 0; k < 10; ++k) {   // the lit side builds up towards the light
        const float f = 1.f - k / 10.f;
        DrawCircleV(Vector2{ c.x - r * 0.28f * (1.f - f), c.y - r * 0.34f * (1.f - f) }, r * (0.35f + 0.65f * f), Fade(mix(base, WHITE, 0.10f), 0.13f));
    }
}
void cylinder3D(Vector2 c, float r, float h, Color body, int ridges) {
    softShadow(c, r, h * 0.9f);
    // the side wall: a darker copy below, joined by a band
    DrawCircleV(Vector2{ c.x, c.y + h }, r, mix(body, BLACK, 0.55f));
    DrawRectangleV(Vector2{ c.x - r, c.y }, Vector2{ 2 * r, h }, mix(body, BLACK, 0.55f));
    DrawCircleSector(Vector2{ c.x, c.y + h }, r, 0, 180, 32, mix(body, BLACK, 0.62f));
    if (ridges > 0) for (int k = 0; k < ridges; ++k) {   // the knurl on the wall: ridges lit by their angle to the light
        const float a = 180.f * (k + 0.5f) / ridges * DEG2RAD, x = c.x + std::cos(a) * r;
        const float lit = 0.5f + 0.5f * std::cos(a - 2.6f);
        DrawLineEx(Vector2{ x, c.y + std::sin(a) * r * 0.15f }, Vector2{ x, c.y + h + std::sin(a) * r }, 1.1f, Fade(mix(body, WHITE, 0.35f), 0.15f + 0.45f * lit));
    }
    litDisc(c, r, body, 0.25f);
    DrawRing(c, r - 1.4f, r, 190, 300, 24, Fade(WHITE, 0.30f));   // the rim catches the light
    DrawRing(c, r - 1.2f, r, 10, 120, 24, Fade(BLACK, 0.45f));    // and is in shade opposite
}
// (20) a SUPER's lock on a control: a blue arc = the range it is held in, a red ring = locked (a real amp knob drives it)
// a control that is not heard right now (inertNow): dimmed with a panel of ITS OWN cell's width (gLabelW), never wider: the old disc
// (r + 13) covered the neighbour's knob and name
void dimCell(Vector2 c, float r, float above, float below, Color plate) {
    const float w = gLabelW > 0.f ? std::min(gLabelW, 2.f * r + 36.f) : 2.f * r + 24.f;
    DrawRectangleRounded(Rectangle{ c.x - w * 0.5f, c.y - r - above, w, 2.f * r + above + below }, 0.35f, 8, Color{ plate.r, plate.g, plate.b, 150 });
}
bool inertNow(int i);
// test hook LEPP_FXUI_RECTS=<file>: while a pedal is open large, every control's place on the screenshot is written down (the manual's
// numbered pictures are made from it). kind: k knob/selector/toggle, f footswitch, b button.
struct CtlMark { int i; char kind; float x, y, r; }; std::vector<CtlMark> gCtlLog; bool gCtlLogOn = false;
void ctlMark(int i, char kind, Vector2 c, float r) { if (!gCtlLogOn) return; const Vector2 s = GetWorldToScreen2D(c, gCam); gCtlLog.push_back({ i, kind, s.x, s.y, r * gCam.zoom }); }
void lockMark(int i, Vector2 c, float r) {
    ctlMark(i, 'k', c, r);
    if (i < 0 || i >= g->paramCount || g->lockKind[i] == 0) return;
    const fxui::Param& p = g->params[i];
    if (g->lockKind[i] == 2) { DrawRing(c, r + 1, r + 4, 0, 360, 48, rgb(230, 90, 60, 200)); return; }
    const float span = std::max(1e-6f, p.hi - p.lo);
    (void)span; float a0 = 135.f + 270.f * std::clamp(knobT(p, g->lockLo[i]), 0.f, 1.f), a1 = 135.f + 270.f * std::clamp(knobT(p, g->lockHi[i]), 0.f, 1.f);
    if (a1 - a0 < 4.f) { const float m = 0.5f * (a0 + a1); a0 = m - 2.f; a1 = m + 2.f; }
    DrawRing(c, r + 1, r + 6, 135.f, 405.f, 48, rgb(20, 30, 50, 140));
    DrawRing(c, r, r + 7, a0, a1, 24, rgb(80, 200, 255, 240));
}
void knob3D(int i, Vector2 c, float r, Color plate) {
    const fxui::Param& p = g->params[i];
    continuousInput(i, hitCircle(c, r + 4), 220.f);
    const float t = knobT(p, valueOf(i));
    const Color ink = mix(plate, BLACK, 0.78f);
    const float tick0 = r + 3, tick1 = r + (gKnobNumbers ? 8 : 6);
    for (int k = 0; k <= 10; ++k) {   // the printed scale on the panel
        const float a = (135.f + 27.f * k) * DEG2RAD; const Vector2 d{ std::cos(a), std::sin(a) };
        DrawLineEx(Vector2{ c.x + d.x * tick0, c.y + d.y * tick0 }, Vector2{ c.x + d.x * (tick1 + (k % 5 ? 0 : 2)), c.y + d.y * (tick1 + (k % 5 ? 0 : 2)) }, k % 5 ? 1.f : 1.8f, ink);
        if (gKnobNumbers && k % 2 == 0 && !((k == 2 || k == 8) && gLabelW > 0.f && gLabelW < 84.f)) { char b[4]; sprintf_s(b, "%d", k); text(b, c.x + d.x * (r + 17), c.y + d.y * (r + 17) - 5, 10, ink); }   // (narrow cells: the side marks 2 and 8 would meet the neighbour's)
    }
    const float h = std::max(2.f, r * 0.22f);   // the skirt's height
    cylinder3D(c, r, h, rgb(34, 34, 37), 0);
    // the skirt's top is a cone: its outer ring shaded by angle, the pointer line printed on it
    for (int k = 0; k < 36; ++k) {
        const float a0 = k * 10.f, lit = 0.5f + 0.5f * std::cos((a0 + 5.f - 225.f) * DEG2RAD);
        DrawRing(c, r * 0.66f, r - 1.5f, a0, a0 + 10.5f, 2, Fade(lit > 0.5f ? WHITE : BLACK, std::fabs(lit - 0.5f) * 0.28f));
    }
    const float a = (135.f + 270.f * t) * DEG2RAD; const Vector2 d{ std::cos(a), std::sin(a) };
    DrawLineEx(Vector2{ c.x + d.x * r * 0.68f, c.y + d.y * r * 0.68f }, Vector2{ c.x + d.x * (r - 1.5f), c.y + d.y * (r - 1.5f) }, std::max(1.5f, r * 0.11f), rgb(236, 232, 214));
    // the cap: a smaller cylinder standing on the skirt, knurled
    const Vector2 cc{ c.x, c.y - h * 0.5f };
    cylinder3D(cc, r * 0.6f, h * 1.1f, rgb(30, 30, 32), 14);
    DrawLineEx(Vector2{ cc.x + d.x * r * 0.12f, cc.y + d.y * r * 0.12f }, Vector2{ cc.x + d.x * r * 0.56f, cc.y + d.y * r * 0.56f }, std::max(1.4f, r * 0.09f), rgb(236, 232, 214));   // the cap's line
    DrawCircleGradient(Vector2{ cc.x - r * 0.2f, cc.y - r * 0.24f }, r * 0.26f, rgb(255, 255, 255, 70), rgb(255, 255, 255, 0));   // specular
    if (gActive == i || gHot == i) DrawRing(c, r + 1.f, r + 2.2f, 0, 360, 40, Fade(rgb(255, 210, 120), 0.6f));
    label(p.label, c.x, c.y + r + (gKnobNumbers ? 20.f : 10.f), 12, ink);
    if (inertNow(i)) dimCell(c, r, gKnobNumbers ? 16.f : 6.f, gKnobNumbers ? 30.f : 18.f, plate);
}
void toggle3D(int i, Vector2 c, Color plate) {   // a chrome bat-handle toggle on a hex nut, and the jewel lamp
    const bool on = valueOf(i) >= 0.5f;
    const Rectangle area{ c.x - 22, c.y - 22, 44, 50 };
    if (hit(area)) { gHot = i; if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) send(i, on ? 0.f : 1.f); }
    softShadow(c, 11, 2.5f);
    DrawPoly(c, 6, 11.5f, 0, rgb(120, 120, 126));                                    // the hex nut
    DrawPoly(Vector2{ c.x - 0.8f, c.y - 1.f }, 6, 10.f, 0, rgb(200, 200, 206));
    DrawPolyLinesEx(c, 6, 11.5f, 0, 1.f, rgb(70, 70, 76));
    DrawCircleGradient(c, 6.5f, rgb(240, 240, 245), rgb(110, 110, 118));            // the bushing
    // the lever leans towards the viewer: shorter than it is long, a tapered chrome bat with a ball end
    const float dir = on ? -1.f : 1.f, len = 19.f;
    const Vector2 tip{ c.x + 1.5f, c.y + dir * len };
    DrawLineEx(Vector2{ c.x + 3, c.y + 4 }, Vector2{ tip.x + 4, tip.y + 6 }, 5.f, rgb(0, 0, 0, 70));   // its shadow
    for (int k = 0; k < 5; ++k) { const float w = 6.f - k * 0.9f; DrawLineEx(c, tip, w, mix(rgb(110, 110, 118), rgb(250, 250, 252), k / 4.f)); }
    DrawCircleGradient(tip, 5.f, rgb(255, 255, 255), rgb(130, 130, 138));
    DrawCircleV(Vector2{ tip.x - 1.5f, tip.y - 1.6f }, 1.5f, WHITE);
    const Vector2 lamp{ c.x + 22, c.y - 14 };   // the jewel: a domed red lens in a chrome bezel
    DrawRing(lamp, 5.5f, 7.5f, 0, 360, 24, rgb(180, 180, 186)); DrawRing(lamp, 5.5f, 7.5f, 200, 340, 24, rgb(240, 240, 244));
    if (on) { DrawCircleGradient(lamp, 15, rgb(255, 40, 20, 110), rgb(255, 0, 0, 0)); DrawCircleGradient(lamp, 5.5f, rgb(255, 150, 120), rgb(220, 30, 20)); }
    else DrawCircleGradient(lamp, 5.5f, rgb(140, 30, 26), rgb(60, 6, 6));
    DrawCircleV(Vector2{ lamp.x - 1.8f, lamp.y - 1.8f }, 1.6f, rgb(255, 255, 255, 190));
    text(g->params[i].label, c.x, c.y + 28, 12, mix(plate, BLACK, 0.78f));
}
void knob(int i, Vector2 c, float r, Color plate, bool numbers = true) {
    lockMark(i, c, r);
    if (gStyle3D) { const bool keep = gKnobNumbers; gKnobNumbers = gKnobNumbers && numbers; knob3D(i, c, r, plate); gKnobNumbers = keep; return; }
    const fxui::Param& p = g->params[i];
    continuousInput(i, hitCircle(c, r + 4), 220.f);
    const float t = knobT(p, valueOf(i));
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
    label(p.label, c.x, c.y + r + 20, 12, ink);
    if (inertNow(i)) dimCell(c, r, 16.f, 30.f, plate);   // dimmed: not heard right now (see inertNow)
}

// Chrome bat-handle toggle + red jewel lamp (faceplate).
void toggleSwitch(int i, Vector2 c, Color plate) {
    lockMark(i, c, 12);
    if (gStyle3D) { toggle3D(i, c, plate); return; }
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
    lockMark(i, c, r);
    const fxui::Param& p = g->params[i];
    const int n = std::max(1, (int)p.optionCount);
    int cur = std::clamp((int)std::lround(valueOf(i)), 0, n - 1);
    const Color inkD = mix(plate, BLACK, 0.78f);
    if (gStyle3D) {   // a rolling drum, like an old counter or a combination lock: the words are printed round a drum seen through
        // a window; a knurled thumbwheel beside it turns it. Click the top half for the previous word, the bottom half for the next,
        // or roll the mouse wheel / drag up and down. The drum rolls to the new word.
        static float pos[fxui::kMaxParams] = {}; static bool init[fxui::kMaxParams] = {};
        if (!init[i]) { init[i] = true; pos[i] = (float)cur; }
        pos[i] += ((float)cur - pos[i]) * 0.25f; if (std::fabs(pos[i] - cur) < 0.002f) pos[i] = (float)cur;
        float widest = 0.f; for (int k = 0; k < n; ++k) widest = std::max(widest, MeasureTextEx(gFont, p.options[k], 11, 0.6f).x);
        const float maxW = gCompactSel ? r * 4.2f : gLabelW > 0.f ? gLabelW - 14.f : 80.f;
        const float ww = std::clamp(widest + 12.f, 34.f, std::max(34.f, maxW)), wh = std::max(22.f, r * 2.0f);
        const Rectangle win{ c.x - ww * 0.5f - 6.f, c.y - wh * 0.5f, ww, wh };
        const Rectangle wheelR{ win.x + win.width + 3, win.y - 2, 9, wh + 4 };
        // the click areas: the window and the wheel (the previous/next by the half you click; a drag rolls it)
        {   const Rectangle all{ win.x - 2, win.y - 4, win.width + 16, win.height + 8 };
            if (hit(all)) {
                gHot = i;
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) send(i, (float)(gMouse.y < c.y ? std::max(0, cur - 1) : std::min(n - 1, cur + 1)));
                if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) send(i, (float)((cur + 1) % n));   // round and round
                const float w = GetMouseWheelMove();
                if (w > 0) send(i, (float)std::max(0, cur - 1)); else if (w < 0) send(i, (float)std::min(n - 1, cur + 1));
            } }
        // the bezel: a recess in the panel, darker at the top (the light comes from above)
        DrawRectangleRounded(Rectangle{ win.x - 3, win.y - 3, win.width + 6, win.height + 6 }, 0.25f, 6, mix(plate, BLACK, 0.45f));
        DrawRectangleRounded(Rectangle{ win.x - 3, win.y - 3, win.width + 6, 3 }, 0.5f, 4, Fade(BLACK, 0.35f));
        DrawRectangleRounded(Rectangle{ win.x - 3, win.y + win.height, win.width + 6, 3 }, 0.5f, 4, Fade(WHITE, 0.30f));
        // the drum: a cylinder, lit in the middle, falling off to dark at the top and bottom
        DrawRectangleRec(win, rgb(26, 22, 18));
        DrawRectangleGradientV((int)win.x, (int)win.y, (int)win.width, (int)(win.height * 0.5f) + 1, rgb(18, 15, 12), rgb(64, 56, 46));
        DrawRectangleGradientV((int)win.x, (int)(win.y + win.height * 0.5f), (int)win.width, (int)(win.height * 0.5f) + 1, rgb(64, 56, 46), rgb(14, 12, 10));
        BeginScissorMode((int)GetWorldToScreen2D(Vector2{ win.x, win.y }, gCam).x, (int)GetWorldToScreen2D(Vector2{ win.x, win.y }, gCam).y,
                         (int)(win.width * gCam.zoom) + 1, (int)(win.height * gCam.zoom) + 1);
        const float R = wh * 0.62f;   // the drum's radius: the neighbours show, bent away, above and below
        for (int k = std::max(0, (int)std::floor(pos[i]) - 2); k <= std::min(n - 1, (int)std::ceil(pos[i]) + 2); ++k) {
            const float th = (k - pos[i]) * 0.95f;
            if (std::fabs(th) > 1.45f) continue;
            const float cs = std::cos(th), y = c.y + std::sin(th) * R;
            const float sz = 11.f * (0.55f + 0.45f * cs);
            const unsigned char a = (unsigned char)(255 * std::clamp(cs * cs, 0.f, 1.f));
            text(p.options[k], win.x + win.width * 0.5f, y - sz * 0.55f, sz, k == cur ? Color{ 255, 196, 96, a } : Color{ 200, 170, 120, (unsigned char)(a * 0.7f) });
        }
        EndScissorMode();
        DrawRectangleGradientV((int)win.x, (int)win.y, (int)win.width, 4, rgb(255, 255, 255, 30), rgb(255, 255, 255, 0));   // the glass
        DrawLineEx(Vector2{ win.x, c.y }, Vector2{ win.x + 3, c.y }, 1.f, rgb(200, 30, 20));   // the index marks
        DrawLineEx(Vector2{ win.x + win.width - 3, c.y }, Vector2{ win.x + win.width, c.y }, 1.f, rgb(200, 30, 20));
        // the thumbwheel: knurled, its ridges roll with the drum
        DrawRectangleRounded(Rectangle{ wheelR.x + 1, wheelR.y + 2, wheelR.width, wheelR.height }, 0.5f, 4, rgb(0, 0, 0, 90));
        DrawRectangleRounded(wheelR, 0.5f, 4, rgb(52, 52, 56));
        for (int k = 0; k < 14; ++k) {
            const float th = std::fmod(k / 14.f * 6.2832f + pos[i] * 0.9f, 6.2832f) - 3.1416f;
            if (std::fabs(th) > 1.5f) continue;
            const float y = wheelR.y + wheelR.height * 0.5f + std::sin(th) * wheelR.height * 0.48f;
            DrawLineEx(Vector2{ wheelR.x + 1, y }, Vector2{ wheelR.x + wheelR.width - 1, y }, 1.2f, Fade(mix(rgb(52, 52, 56), WHITE, 0.6f), 0.25f + 0.6f * std::cos(th)));
        }
        DrawRectangleGradientH((int)wheelR.x, (int)wheelR.y, (int)(wheelR.width * 0.5f), (int)wheelR.height, rgb(255, 255, 255, 40), rgb(255, 255, 255, 0));
        if (!gCompactSel) label(p.label, c.x, win.y + win.height + 5, 12, inkD);
        return;
    }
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
        if (gStyle3D) cylinder3D(c, r, std::max(2.f, r * 0.3f), rgb(40, 40, 43), 16);
        else { DrawCircleV(Vector2{ c.x + 2, c.y + 3 }, r, rgb(0, 0, 0, 90)); DrawCircleGradient(Vector2{ c.x, c.y }, r, rgb(80, 80, 82), rgb(15, 15, 16)); }
        const float aa = (a0 + (n > 1 ? span * cur / (n - 1) : 0.f)) * DEG2RAD;
        DrawLineEx(c, Vector2{ c.x + std::cos(aa) * (r - 2), c.y + std::sin(aa) * (r - 2) }, 3.f, rgb(240, 236, 220));
        const Rectangle tag{ c.x - 22, c.y + r + 17, 44, 14 };
        DrawRectangleRounded(tag, 0.3f, 4, rgb(16, 12, 8));
        text(p.options[cur], c.x, tag.y + 2, 10, rgb(255, 190, 90));
        return;
    }
    if (false) {   // (the pointer knob of the first 3D pass, kept for reference)
        const float h = std::max(2.f, r * 0.3f);
        cylinder3D(c, r, h, rgb(40, 40, 43), 18);
        const float a = (a0 + (n > 1 ? span * cur / (n - 1) : 0.f)) * DEG2RAD; const Vector2 d{ std::cos(a), std::sin(a) };
        DrawLineEx(Vector2{ c.x - d.x * r * 0.5f, c.y - d.y * r * 0.5f }, Vector2{ c.x + d.x * (r - 1.5f), c.y + d.y * (r - 1.5f) }, std::max(3.f, r * 0.32f), rgb(22, 22, 24));   // the raised bar
        DrawLineEx(Vector2{ c.x + d.x * r * 0.2f, c.y + d.y * r * 0.2f }, Vector2{ c.x + d.x * (r - 2.f), c.y + d.y * (r - 2.f) }, 1.8f, rgb(236, 232, 214));
        DrawCircleGradient(Vector2{ c.x - r * 0.3f, c.y - r * 0.35f }, r * 0.4f, rgb(255, 255, 255, 55), rgb(255, 255, 255, 0));
        const Rectangle win{ c.x - 30, c.y + r + h + 3, 60, 14 };
        DrawRectangleRounded(Rectangle{ win.x - 1, win.y - 1, win.width + 2, win.height + 2 }, 0.25f, 4, mix(plate, BLACK, 0.55f));
        DrawRectangleRec(win, rgb(16, 12, 8));
        DrawRectangleGradientV((int)win.x, (int)win.y, (int)win.width, 5, rgb(60, 48, 30, 120), rgb(0, 0, 0, 0));   // the glass
        text(p.options[cur], c.x, win.y + 2, 10, rgb(255, 190, 90));
        label(p.label, c.x, win.y + win.height + 2, 12, ink);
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
    {   // grille cloth: a real basket weave, made pixel by pixel. Pairs of threads cross over and under each other; each thread
        // is round (bright along its middle, dark at its edges) and swells where it passes over; the gaps show the dark baffle.
        // Salt and pepper: tan, cream and near-black threads with a few gold flecks, every fibre a little different.
        constexpr int T = 3, C = 2 * T, N = 252;   // thread width, a basket cell (two threads), the tile (a whole number of cells)
        Image im = GenImageColor(N, N, BLACK);
        Color* px = (Color*)im.data;
        const auto hash = [](uint32_t v) { v ^= v >> 16; v *= 0x7feb352dU; v ^= v >> 15; v *= 0x846ca68bU; v ^= v >> 16; return v; };
        const auto thread = [&](int idx, bool warp) -> Vector3 {
            // even, like a woven product: warp alternates tan and pepper, weft is cream and tan; a slight random tint per thread
            const float v = (float)((int)(hash((uint32_t)idx * 2654435761u + (warp ? 977u : 0u)) % 17) - 8);
            if (warp) return (idx & 1) ? Vector3{ 70 + v, 56 + v, 42 + v } : Vector3{ 176 + v, 150 + v, 108 + v };
            return (idx % 3 == 0) ? Vector3{ 205 + v, 186 + v, 146 + v } : Vector3{ 150 + v, 126 + v, 92 + v };
        };
        for (int y = 0; y < N; ++y) for (int x = 0; x < N; ++x) {
            const bool warpOver = (((x / C) + (y / C)) & 1) == 0;
            const float fx = ((x % T) + 0.5f) / T, fy = ((y % T) + 0.5f) / T;
            const float ax = ((x % C) + 0.5f) / C, ay = ((y % C) + 0.5f) / C;
            const float cross = warpOver ? std::sin(3.14159f * fx) : std::sin(3.14159f * fy);
            const float swell = 0.72f + 0.28f * std::sin(3.14159f * (warpOver ? ay : ax));
            const Vector3 tc = thread(warpOver ? x / T : y / T, warpOver);
            const float fib = ((int)(hash((uint32_t)(y * N + x)) % 21) - 10) / 100.f;   // fibres
            float sh = (0.30f + 0.80f * std::pow(cross, 0.7f)) * swell + fib;
            sh *= 1.0f + 0.10f * (warpOver ? -(fy - 0.5f) : -(fx - 0.5f));   // the light from above: the top edge of a crossing is lit
            const float gap = std::clamp((cross - 0.18f) * 4.f, 0.f, 1.f);   // between threads: the dark baffle behind
            const auto ch = [&](float c, float back) { return (unsigned char)std::clamp(back + (c * sh - back) * gap, 0.f, 255.f); };
            px[y * N + x] = Color{ ch(tc.x, 10), ch(tc.y, 8), ch(tc.z, 7), 255 };
        }
        Texture2D tx = LoadTextureFromImage(im); UnloadImage(im);
        gGrille = LoadRenderTexture(N, N);
        BeginTextureMode(gGrille); ClearBackground(BLACK); DrawTexture(tx, 0, 0, WHITE); EndTextureMode();
        UnloadTexture(tx);
        SetTextureFilter(gGrille.texture, TEXTURE_FILTER_BILINEAR);
    }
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
// Grille cloth stretched over a baffle: the weave, the speakers seen faintly through it (the cloth is darker where a cone's
// hole is behind it and a little lighter on the baffle wood), a sheen from the light above, and the edges pulled into the
// frame (darker). `cones` speakers in a row; `pulse` moves them with the sound.
void grilleCloth(Rectangle r, int cones, float pulse) {
    {   constexpr float s = 0.4f;   // the weave drawn fine: a thread is about one screen pixel, as real cloth looks from a metre away
        const float tw = gGrille.texture.width * s, th = gGrille.texture.height * s;
        for (float y = r.y; y < r.y + r.height; y += th)
            for (float x = r.x; x < r.x + r.width; x += tw) {
                const float w = std::min(tw, r.x + r.width - x), h = std::min(th, r.y + r.height - y);
                DrawTexturePro(gGrille.texture, Rectangle{ 0, 0, w / s, -h / s }, Rectangle{ x, y, w, h }, Vector2{ 0, 0 }, 0.f, WHITE);
            }
    }
    BeginScissorMode((int)GetWorldToScreen2D(Vector2{ r.x, r.y }, gCam).x, (int)GetWorldToScreen2D(Vector2{ r.x, r.y }, gCam).y,
                     (int)(r.width * gCam.zoom) + 1, (int)(r.height * gCam.zoom) + 1);
    if (cones > 0) {
        const float cw = r.width / cones, cr = std::min(cw, r.height) * 0.44f;
        for (int k = 0; k < cones; ++k) {
            const Vector2 c{ r.x + cw * (k + 0.5f), r.y + r.height * 0.5f };
            DrawCircleV(c, cr + 4 + pulse, rgb(0, 0, 0, 95));                                        // the hole in the baffle
            DrawCircleGradient(c, cr + pulse, rgb(0, 0, 0, 40), rgb(0, 0, 0, 70));                  // the cone, deeper at its edge
            DrawRing(c, cr + 4, cr + 8, 0, 360, 48, rgb(0, 0, 0, 55));                              // the speaker's gasket
            DrawCircleGradient(c, cr * 0.34f + pulse * 0.4f, rgb(0, 0, 0, 90), rgb(0, 0, 0, 30));  // the dust cap
            DrawRing(c, cr * 0.33f, cr * 0.37f + pulse * 0.3f, 200, 330, 24, rgb(255, 240, 210, 18));
        }
    }
    DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)(r.height * 0.45f), rgb(255, 245, 225, 26), rgb(255, 245, 225, 0));   // the sheen
    const float e = std::min(14.f, r.height * 0.12f);   // the cloth pulled over the frame's edge
    DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)e, rgb(0, 0, 0, 120), rgb(0, 0, 0, 0));
    DrawRectangleGradientV((int)r.x, (int)(r.y + r.height - e), (int)r.width, (int)e + 1, rgb(0, 0, 0, 0), rgb(0, 0, 0, 140));
    DrawRectangleGradientH((int)r.x, (int)r.y, (int)e, (int)r.height, rgb(0, 0, 0, 110), rgb(0, 0, 0, 0));
    DrawRectangleGradientH((int)(r.x + r.width - e), (int)r.y, (int)e + 1, (int)r.height, rgb(0, 0, 0, 0), rgb(0, 0, 0, 110));
    EndScissorMode();
}
void screw(Vector2 c) {
    DrawCircleGradient(Vector2{ (float)(c.x), (float)(c.y) }, 5, rgb(230, 230, 232), rgb(120, 120, 125));
    DrawLineEx(Vector2{ c.x - 3, c.y - 3 }, Vector2{ c.x + 3, c.y + 3 }, 1.2f, rgb(70, 70, 75));
}

// ── The amp ──────────────────────────────────────────────────────────────────
float AW = 1900, AH = 1560;   // (2026-12-04) the amp canvas grows with the window: at least 1900 x 1560, the rest of the window's shape added (more board, more room)   // the pedal menu on the left, the rate unit and the head on top, the board and the cabinet below

// A pattern for each pedal's body, made once (192 x 288, white with alpha) and cached; drawn tinted over the body colour
// (black on a light body, a lighter shade on a dark one). Twelve families of fractals, handed out down the pedal list so
// that neighbours differ; the pedal's name then picks the family's own parameters (constant, zoom, angle, depth).
namespace frac {
constexpr int W = 192, H = 288;
struct Canvas {
    std::vector<float> a = std::vector<float>((size_t)W * H, 0.0f);
    void plot(float x, float y, float v) { const int ix = (int)x, iy = (int)y; if (ix >= 0 && iy >= 0 && ix < W && iy < H) { float& c = a[(size_t)iy * W + ix]; c = std::min(1.0f, c + v); } }
    void line(float x0, float y0, float x1, float y1, float v) { const int n = (int)std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)) + 1; for (int i = 0; i <= n; ++i) { const float t = (float)i / n; plot(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, v); } }
};
// a cute Santa face, line-art in the alpha (CROONER's pattern instead of a fractal): hat, fur brim, pompom, round face, eyes, rosy
// cheeks, a button nose, a moustache and a fluffy beard. Antialiased by distance (each shape one smooth step wide).
void santaFace(Canvas& c) {
    const auto ss = [](float d) { return std::clamp(0.5f - d, 0.0f, 1.0f); };                       // inside -> 1, a pixel of edge
    const auto circ = [&](float x, float y, float cx, float cy, float r) { return ss(std::hypot(x - cx, y - cy) - r); };
    const auto ring = [&](float x, float y, float cx, float cy, float r, float w) { return ss(std::fabs(std::hypot(x - cx, y - cy) - r) - w); };
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const float px = x + 0.5f, py = y + 0.5f; float v = 0;
        // the face
        v = std::max(v, 0.22f * circ(px, py, 96, 150, 44)); v = std::max(v, 0.9f * ring(px, py, 96, 150, 44, 1.6f));
        // the hat: a curved cone, its tip leaning right, and the pompom
        { const float t = std::clamp((118 - py) / 78.0f, 0.0f, 1.0f); const float cxh = 96 + 40 * t * t, half = 52 * (1 - t) + 3;
          if (py <= 118 && py >= 40) v = std::max(v, 0.6f * ss(std::fabs(px - cxh) - half)); }
        v = std::max(v, 0.95f * circ(px, py, 140, 42, 12));
        // the fur brim: a rounded bar
        { const float dx = std::max(std::fabs(px - 96) - 48, 0.0f), dy = std::max(std::fabs(py - 118) - 5, 0.0f); v = std::max(v, 0.95f * ss(std::hypot(dx, dy) - 6)); }
        // eyes (with a glint cut out), cheeks, nose
        for (const float ex : { 80.0f, 112.0f }) { v = std::max(v, circ(px, py, ex, 146, 5) * (1 - circ(px, py, ex - 1.8f, 144.2f, 1.6f))); v = std::max(v, 0.45f * circ(px, py, ex + (ex < 96 ? -8 : 8), 160, 8)); }
        v = std::max(v, 0.8f * circ(px, py, 96, 160, 6.5f));
        // the beard: fluffy scallops round the chin, and the moustache
        for (int k = 0; k <= 8; ++k) { const float a = 3.1416f * (0.08f + 0.84f * k / 8.0f), bx = 96 + std::cos(a) * 40, by = 166 + std::sin(a) * 34; v = std::max(v, 0.95f * circ(px, py, bx, by, 15)); }
        v = std::max(v, 0.95f * circ(px, py, 96, 186, 26));
        for (const float dir : { -1.0f, 1.0f }) { const float mx = 96 + dir * 13, my = 170; const float d = std::hypot((px - mx) / 1.7f, (py - my)) - 7; v = std::max(v, ss(d * 1.5f)); }
        // the smile: a small dark arc in the beard
        v = std::min(v, 1.0f - 0.85f * ss(std::fabs(std::hypot(px - 96, py - 172) - 12) - 1.2f) * (py > 178 ? 1.0f : 0.0f));
        c.a[(size_t)y * W + x] = v;
    }
}
// escape-time sets share the banding
float bands(int it, int maxIt, float nb) { if (it >= maxIt) return 0.55f; const float t = it / (float)maxIt; return (0.5f + 0.5f * std::sin(t * 6.2831853f * nb)) * std::min(1.0f, t * 3.0f); }
void julia(Canvas& c, float cr, float ci, float zoom, float rot, float nb) {
    const float cs = std::cos(rot), sn = std::sin(rot);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const float u = ((x + 0.5f) / W - 0.5f) * 2.0f * zoom * 0.66f, v = ((y + 0.5f) / H - 0.5f) * 2.0f * zoom;
        float zr = u * cs - v * sn, zi = u * sn + v * cs; int it = 0;
        for (; it < 48 && zr * zr + zi * zi < 16.0f; ++it) { const float t = zr * zr - zi * zi + cr; zi = 2.0f * zr * zi + ci; zr = t; }
        c.a[(size_t)y * W + x] = bands(it, 48, nb);
    }
}
void mandel(Canvas& c, float cx, float cy, float span, bool ship, float nb) {   // the Mandelbrot set (or the Burning Ship: |Re|, |Im| before squaring)
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const float pr = cx + ((x + 0.5f) / W - 0.5f) * span * 0.66f, pi = cy + ((y + 0.5f) / H - 0.5f) * span;
        float zr = 0, zi = 0; int it = 0;
        for (; it < 64 && zr * zr + zi * zi < 16.0f; ++it) { if (ship) { zr = std::fabs(zr); zi = std::fabs(zi); } const float t = zr * zr - zi * zi + pr; zi = 2.0f * zr * zi + pi; zr = t; }
        c.a[(size_t)y * W + x] = bands(it, 64, nb);
    }
}
void sierpinskiTri(Canvas& c, int depthBits, bool flip) {   // Pascal's triangle mod 2: a cell is filled when its column's bits sit inside its row's
    const int N = 1 << depthBits;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const int row = (int)((flip ? H - 1 - y : y) * (float)N / H), col = (int)((x - W * 0.5f) * (float)N / W + row * 0.5f + 0.5f);
        if (col < 0 || col > row) continue;
        if ((col & (row - col)) == 0) c.a[(size_t)y * W + x] = 0.8f;
    }
}
void carpet(Canvas& c, int depth, bool vicsek) {   // the Sierpinski carpet (the middle ninth removed) or the Vicsek cross (only the cross kept)
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        int u = x * 729 / W, v = (y * 729 / H); bool on = true;
        for (int d = 0; d < depth; ++d) { const int a = u % 3, b = v % 3; if (vicsek ? !(a == 1 || b == 1) : (a == 1 && b == 1)) { on = false; break; } u /= 3; v /= 3; }
        if (on) c.a[(size_t)y * W + x] = 0.75f;
    }
}
void koch(Canvas& c, int depth, float rot) {   // the Koch snowflake, its outline
    std::vector<Vector2> p; const float R = W * 0.42f; const Vector2 o{ W * 0.5f, H * 0.5f };
    for (int k = 0; k < 3; ++k) { const float a = rot + k * 2.0943951f; p.push_back(Vector2{ o.x + R * std::cos(a), o.y + R * std::sin(a) }); }
    p.push_back(p[0]);
    for (int d = 0; d < depth; ++d) {
        std::vector<Vector2> q;
        for (size_t i = 0; i + 1 < p.size(); ++i) {
            const Vector2 A = p[i], B = p[i + 1], d3{ (B.x - A.x) / 3, (B.y - A.y) / 3 };
            const Vector2 P1{ A.x + d3.x, A.y + d3.y }, P2{ A.x + 2 * d3.x, A.y + 2 * d3.y };
            const Vector2 T{ P1.x + d3.x * 0.5f + d3.y * 0.8660254f, P1.y + d3.y * 0.5f - d3.x * 0.8660254f };
            q.insert(q.end(), { A, P1, T, P2 });
        }
        q.push_back(p.back()); p.swap(q);
    }
    for (int s = 0; s < 3; ++s) { const float k = 1.0f - s * 0.28f;   // three nested snowflakes
        for (size_t i = 0; i + 1 < p.size(); ++i) c.line(o.x + (p[i].x - o.x) * k, o.y + (p[i].y - o.y) * k, o.x + (p[i + 1].x - o.x) * k, o.y + (p[i + 1].y - o.y) * k, 0.9f); }
}
void dragon(Canvas& c, int depth, float rot) {   // the Heighway dragon: the turns are the bits of the paper folds
    const int n = 1 << depth; std::vector<Vector2> p(1, Vector2{ 0, 0 }); float a = rot, x = 0, y = 0;
    for (int i = 1; i <= n; ++i) { x += std::cos(a); y += std::sin(a); p.push_back(Vector2{ x, y }); const int t = i & -i; a += ((i / t) & 2) ? -1.5707963f : 1.5707963f; }
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f; for (const Vector2& q : p) { x0 = std::min(x0, q.x); x1 = std::max(x1, q.x); y0 = std::min(y0, q.y); y1 = std::max(y1, q.y); }
    const float k = std::min((W - 12) / (x1 - x0 + 1e-3f), (H - 12) / (y1 - y0 + 1e-3f));
    for (size_t i = 0; i + 1 < p.size(); ++i) c.line(6 + (p[i].x - x0) * k, 6 + (p[i].y - y0) * k, 6 + (p[i + 1].x - x0) * k, 6 + (p[i + 1].y - y0) * k, 0.9f);
}
void fern(Canvas& c, uint32_t seed) {   // Barnsley's fern: four affine maps chosen at random (the chaos game)
    float x = 0, y = 0; uint32_t r = seed | 1;
    for (int i = 0; i < 90000; ++i) {
        r = r * 1664525u + 1013904223u; const float u = (r >> 8) / 16777216.0f, nx = x;
        if (u < 0.01f) { x = 0; y = 0.16f * y; } else if (u < 0.86f) { x = 0.85f * x + 0.04f * y; y = -0.04f * nx + 0.85f * y + 1.6f; }
        else if (u < 0.93f) { x = 0.2f * x - 0.26f * y; y = 0.23f * nx + 0.22f * y + 1.6f; } else { x = -0.15f * x + 0.28f * y; y = 0.26f * nx + 0.24f * y + 0.44f; }
        if (i > 20) c.plot(W * 0.5f + x * W * 0.17f, H - 4 - y * H * 0.094f, 0.25f);
    }
}
void newton(Canvas& c, float zoom, float rot) {   // Newton's method on z^3 = 1: which of the three roots each start runs to, shaded by how fast
    const float cs = std::cos(rot), sn = std::sin(rot);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const float u = ((x + 0.5f) / W - 0.5f) * zoom * 0.66f, v = ((y + 0.5f) / H - 0.5f) * zoom;
        float zr = u * cs - v * sn, zi = u * sn + v * cs; int it = 0;
        for (; it < 30; ++it) {
            const float r2 = zr * zr - zi * zi, i2 = 2 * zr * zi, d = 3 * (r2 * r2 + i2 * i2); if (d < 1e-9f) break;
            const float fr = r2 * zr - i2 * zi - 1, fi = r2 * zi + i2 * zr;   // z^3 - 1, divided by 3 z^2
            const float nr = (fr * r2 + fi * i2) / d * 3, ni = (fi * r2 - fr * i2) / d * 3; zr -= nr / 3; zi -= ni / 3;
            if (nr * nr + ni * ni < 1e-6f) break;
        }
        const int root = zr > 0 ? 0 : (zi > 0 ? 1 : 2);
        c.a[(size_t)y * W + x] = (0.25f + 0.25f * root) * (1.0f - it / 30.0f) + 0.1f;
    }
}
void lorenz(Canvas& c, float rot) {   // the Lorenz attractor, seen from a turned angle
    double x = 0.1, y = 0, z = 0; const float cs = std::cos(rot), sn = std::sin(rot);
    for (int i = 0; i < 60000; ++i) {
        const double dt = 0.004, dx = 10 * (y - x), dy = x * (28 - z) - y, dz = x * y - 8.0 / 3.0 * z; x += dx * dt; y += dy * dt; z += dz * dt;
        if (i > 500) c.plot(W * 0.5f + (float)(x * cs - y * sn) * W * 0.021f, H * 0.95f - (float)z * H * 0.0165f, 0.35f);
    }
}
void pythagoras(Canvas& c, float x, float y, float len, float ang, int depth, float spread) {   // the Pythagoras tree: each branch two smaller ones
    if (depth == 0 || len < 1.0f) return;
    const float x1 = x + std::cos(ang) * len, y1 = y - std::sin(ang) * len;
    for (int w = -1; w <= 1; ++w) c.line(x + w * 0.5f, y, x1 + w * 0.5f, y1, 0.8f);
    pythagoras(c, x1, y1, len * 0.72f, ang + spread, depth - 1, spread);
    pythagoras(c, x1, y1, len * 0.72f, ang - spread * 0.8f, depth - 1, spread);
}
} // namespace frac

Texture2D pedalPattern(const std::string& key) {
    static std::map<std::string, Texture2D> cache;
    const auto it = cache.find(key); if (it != cache.end()) return it->second;
    uint32_t h = 2166136261u; for (char ch : key) { h ^= (uint8_t)ch; h *= 16777619u; }
    const auto rnd = [&](int k) { uint32_t x = h ^ (0x9E3779B9u * (uint32_t)(k + 1)); x ^= x >> 13; x *= 0x5BD1E995u; x ^= x >> 15; return (x & 0xFFFF) / 65535.0f; };
    // the family, down the default pedal order so that pedals side by side get different ones
    static const char* order[] = { "tuner", "ngate", "acou", "comp", "opto", "wah", "envf", "ladder", "oct", "whammy", "sinh", "od", "cboost", "dist", "fuzz", "fold", "cheb", "zpl",
        "talk", "vibe", "ph90", "mod", "chorus", "apan", "tzf", "rotary", "ring", "fshift", "crush", "harm", "dop", "htr", "lor", "cor", "drop", "gli", "swl", "tape", "delay", "bbd",
        "revdly", "string", "grn", "spc", "reverb", "box", "shim", "loop", "vol" };
    int fam = (int)(h % 12u);
    for (int k = 0; k < (int)(sizeof order / sizeof order[0]); ++k) if (key == order[k]) fam = (k * 5) % 12;   // 5 and 12 share no factor: every family, spread out
    if (key == "lor") fam = 9;   // LORENZ: its own attractor
    else if (key == "frost" || key == "snow") fam = 3;   // the Christmas ones: snowflakes (Koch) on the frost and the snowfall,
    else if (key == "crooner") fam = 12;                 // little Santa faces on the crooner,
    else if (key == "bells") fam = 1;                    // Sierpinski's triangles (a bell's shape) on the bells,
    else if (key == "sleigh") fam = 6;                   // a fern (Barnsley: a fir branch) on the sleigh,
    else if (key == "under") fam = 4;                    // and the Mandelbrot set under the undertones
    else if (fam == 9) fam = 5;  // the attractor is LORENZ's alone: the others that drew it get the dragon curve
    if (key == "rain") {   // TRÄNEN REGEN: falling teardrops (round below, pointed above), big and small, a few streaks, drawn straight down
        const int W = frac::W, H = frac::H; Image im = GenImageColor(W, H, BLANK); Color* px = (Color*)im.data; std::vector<float> acc((size_t)W * H, 0.0f);
        for (int k = 0; k < 70; ++k) {
            const float cx = W * rnd(100 + 3 * k), cy = H * rnd(101 + 3 * k), r = 2.0f + 7.0f * rnd(102 + 3 * k) * rnd(103 + 3 * k), wgt = 0.45f + 0.55f * rnd(200 + k);
            for (int y = (int)(cy - 3.2f * r) - 1; y <= (int)(cy + r) + 1; ++y) for (int x = (int)(cx - r) - 1; x <= (int)(cx + r) + 1; ++x) {
                if (x < 0 || y < 0 || x >= W || y >= H) continue;
                const float dx = (x - cx) / r, dy = (y - cy) / r;
                // the teardrop: a circle below, narrowing to a point 3.2 r above (its half-width there falls as the cone)
                const float half = dy >= 0.0f ? std::sqrt(std::max(0.0f, 1.0f - dy * dy)) : std::max(0.0f, 1.0f + dy / 3.2f) * std::sqrt(std::max(0.0f, 1.0f - 0.0f));
                float v = std::clamp((half - std::fabs(dx)) * r * 0.9f, 0.0f, 1.0f);
                if (dy < -3.2f) v = 0.0f;
                const float hl = std::exp(-((dx + 0.35f) * (dx + 0.35f) + (dy - 0.1f) * (dy - 0.1f)) * 9.0f);   // a little highlight
                float& o = acc[(size_t)y * W + x]; o = std::max(o, v * wgt * (0.75f + 0.25f * hl));
            }
            if (rnd(300 + k) < 0.35f) for (int y = 0; y < (int)(5.0f * r); ++y) { const int yy = (int)(cy - 3.4f * r) - y, xx = (int)cx; if (yy >= 0 && xx >= 0 && xx < W) { float& o = acc[(size_t)yy * W + xx]; o = std::max(o, 0.35f * wgt * (1.0f - y / (5.0f * r))); } }
        }
        for (size_t i = 0; i < acc.size(); ++i) px[i] = Color{ 255, 255, 255, (unsigned char)(std::clamp(acc[i], 0.0f, 1.0f) * 255) };
        Texture2D tex = LoadTextureFromImage(im); UnloadImage(im); GenTextureMipmaps(&tex); SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
        cache[key] = tex; return tex;
    }
    frac::Canvas c;
    switch (fam) {
        case 0:  frac::julia(c, -0.80f + 0.45f * rnd(0), 0.156f + 0.50f * (rnd(1) - 0.5f), 1.3f + 0.9f * rnd(2), 6.2832f * rnd(3), 2.0f + 3.0f * rnd(4)); break;
        case 1:  frac::sierpinskiTri(c, 6 + (int)(rnd(0) * 2), rnd(1) > 0.5f); break;
        case 2:  frac::carpet(c, 4 + (int)(rnd(0) * 2), false); break;
        case 3:  frac::koch(c, 4, 6.2832f * rnd(0)); break;
        case 4:  frac::mandel(c, -0.75f + 0.3f * (rnd(0) - 0.5f), 0.1f * (rnd(1) - 0.5f), 2.6f + 0.6f * rnd(2), false, 2.0f + 3.0f * rnd(3)); break;
        case 5:  frac::dragon(c, 12, 6.2832f * rnd(0)); break;
        case 6:  frac::fern(c, h); break;
        case 7:  frac::newton(c, 2.4f + 1.2f * rnd(0), 6.2832f * rnd(1)); break;
        case 8:  frac::mandel(c, -1.75f + 0.05f * rnd(0), -0.03f, 0.18f + 0.1f * rnd(1), true, 2.0f + 2.0f * rnd(2)); break;   // the Burning Ship's little ship
        case 9:  frac::lorenz(c, 6.2832f * rnd(0)); break;
        case 10: frac::carpet(c, 5, true); break;
        case 12: frac::santaFace(c); break;
        default: frac::pythagoras(c, frac::W * 0.5f, frac::H - 6.0f, frac::H * 0.27f, 1.5707963f, 11, 0.45f + 0.35f * rnd(0)); break;
    }
    Image im = GenImageColor(frac::W, frac::H, BLANK);
    Color* px = (Color*)im.data;
    // Not one fractal in the centre: copies of it scattered over the whole face, each turned to its own angle and zoomed in or out, some
    // strong and some faint (as if turning into and out of the paint), one very large and faint underneath, so the pattern covers the
    // whole colour lightly. Placed by the pedal's own seed: the same pedal always looks the same.
    {
        const int W = frac::W, H = frac::H; std::vector<float> acc((size_t)W * H, 0.0f);
        const auto sample = [&](float x, float y) {   // bilinear, zero outside
            if (x < 0 || y < 0 || x >= W - 1 || y >= H - 1) return 0.0f; const int ix = (int)x, iy = (int)y; const float fx = x - ix, fy = y - iy;
            const float* a = &c.a[(size_t)iy * W + ix]; return (a[0] * (1 - fx) + a[1] * fx) * (1 - fy) + (a[W] * (1 - fx) + a[W + 1] * fx) * fy; };
        const bool faces = key == "crooner";
        if (faces) {   // the Santa faces stand in a square grid: one in the centre, one above, below, left and right at a gap, and so on to the
                       // edges, where they are cut off by the enclosure (like a printed wallpaper)
            const float sc = 0.36f, gx = 80.0f, gy = 80.0f;
            for (int j = -2; j <= 2; ++j) for (int i = -1; i <= 1; ++i) {
                const float cx = W * 0.5f + i * gx, cy = H * 0.5f + j * gy;
                for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
                    const float ux = (x - cx) / sc + W * 0.5f, uy = (y - cy) / sc + H * 0.5f;
                    const float v = sample(ux, uy); if (v > 0) { float& o = acc[(size_t)y * W + x]; o = std::max(o, v); }
                }
            }
        }
        const int nCopy = faces ? -1 : 9;
        for (int k = 0; k <= nCopy; ++k) {
            if (faces && k == nCopy) break; const bool under = k == nCopy;                                       // the big faint one
            const float cx = under ? W * 0.5f : W * (-0.1f + 1.2f * rnd(10 + 4 * k)), cy = under ? H * 0.5f : H * (-0.05f + 1.1f * rnd(11 + 4 * k));
            const float ang = faces ? 0.7f * (rnd(12 + 4 * k) - 0.5f) : 6.2832f * rnd(12 + 4 * k), sc = under ? 2.4f : faces ? 0.24f + 0.16f * rnd(13 + 4 * k) : 0.32f + 0.95f * rnd(13 + 4 * k);
            const float wgt = under ? 0.22f : 0.35f + 0.65f * rnd(50 + k);
            const float ca = std::cos(ang), sa = std::sin(ang);
            for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {        // where this pixel falls in the copy (the inverse turn and zoom)
                const float dx = x - cx, dy = y - cy, ux = (dx * ca + dy * sa) / sc + W * 0.5f, uy = (-dx * sa + dy * ca) / sc + H * 0.5f;
                const float v = sample(ux, uy); if (v > 0) { float& o = acc[(size_t)y * W + x]; o = std::max(o, v * wgt); }
            }
        }
        for (size_t i = 0; i < acc.size(); ++i) px[i] = Color{ 255, 255, 255, (unsigned char)(std::clamp(acc[i], 0.0f, 1.0f) * 255) };
    }
    Texture2D tex = LoadTextureFromImage(im); UnloadImage(im); GenTextureMipmaps(&tex); SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    cache[key] = tex; return tex;
}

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

void controlDraw(int i, Vector2 c, Color plate, float r);
int gNumberN = 0;
int gBoardMenuFor = -1; Vector2 gBoardMenuAt{ 0, 0 };
int gPalFor = -1; Vector2 gPalAt{ 0, 0 }; bool gPalFromSide = false;   // the colour palette: for which pedal (chain position), where, opened from the menu
int gSideDrag = -1; bool gSideMoved = false; Vector2 gSideGrab{ 0, 0 }; int gSideDropFull = -1; Rectangle gSideDropRect{ 0, 0, 0, 0 }; Color gSideDragCol{ 0, 0, 0, 255 }; std::string gSideDragName;   // a mini pedal dragged from the menu onto the board   // a pedal's right-click menu on the board (chain position, where)   // test hook LEPP_FXUI_NUMBERS: each amp / cabinet control gets a numbered badge (screenshots that count them)
void control(int i, Vector2 c, Color plate, float r = 22) {
    static const bool numbers = std::getenv("LEPP_FXUI_NUMBERS") != nullptr;
    if (numbers) {
        static const char* const ampGroups[] = { "PREAMP", "TONE STACK", "POWER AMP", "PREAMP+", "SUPPLY", "OUTPUT", "VOICING", "STAGES", "STACK PARTS", "GUITAR", "CABINET", "CAB+" };
        bool amp = false; for (const char* gr : ampGroups) amp = amp || std::strcmp(g->params[i].group, gr) == 0;
        if (amp) { struct Later { Vector2 c; float r; ~Later() {
                char t[8]; std::snprintf(t, sizeof t, "%d", ++gNumberN); const Vector2 b{ c.x + r * 0.9f, c.y - r * 0.9f };
                DrawCircleV(b, 9.f, rgb(200, 30, 30)); DrawCircleLinesV(b, 9.f, WHITE); text(t, b.x, b.y - 6, 11, WHITE); } } later{ c, r }; controlDraw(i, c, plate, r); return; }
    }
    controlDraw(i, c, plate, r);
}
void controlDraw(int i, Vector2 c, Color plate, float r) {
    switch ((fxui::Kind)g->params[i].kind) {
        case fxui::Kind::Toggle:   toggleSwitch(i, c, plate); break;
        case fxui::Kind::Selector: selector(i, c, r * 0.75f, plate); break;
        default:                   knob(i, c, r, plate); break;
    }
    if ((fxui::Kind)g->params[i].kind != fxui::Kind::Knob && inertNow(i))   // a switch or selector in a section that is OFF: greyed like the knobs
        dimCell(c, r * 0.9f, 4.f, 22.f, plate);
    if (g->lockKind[i] == 2 && (fxui::Kind)g->params[i].kind != fxui::Kind::Knob) {   // a locked switch / selector: a red frame and a tag
        const Rectangle fr{ c.x - r * 2.1f, c.y - r * 0.95f, r * 4.2f, r * 1.9f };
        DrawRectangleRoundedLinesEx(fr, 0.3f, 6, 2.f, rgb(230, 90, 60, 220));
        text("LOCKED", fr.x + fr.width - 2, fr.y - 9, 8, rgb(230, 90, 60), 1);
    }
}

float gPedalPitch = 62.f;   // the distance between knob rows; the zoomed pedal uses more, so a name never meets the knob under it

// ── Pedal faces: how the name is printed on the enclosure, as real pedals do it ─────────────────────────────────
// No white label: each pedal gets one of four print styles (script lettering, a dark stripe with bold letters, an oval
// badge, stencil letters) and a small drawn logo for its kind of effect, in an ink that stands out from its paint.
// The fonts come from the system when present (Windows' script / stencil faces); without them the screen's own font.
// (For the product: ship free fonts with it instead, e.g. OFL-licensed script and stencil faces.)
Font faceFont(int which) {   // 0 script, 1 bold condensed, 2 stencil
    static Font f[3]; static bool tried[3] = {};
    if (!tried[which]) {
        tried[which] = true;
        static const char* files[3][3] = { { "C:/Windows/Fonts/FRSCRIPT.TTF", "C:/Windows/Fonts/BRUSHSCI.TTF", "C:/Windows/Fonts/segoesc.ttf" },
                                           { "C:/Windows/Fonts/impact.ttf", "C:/Windows/Fonts/segoeuib.ttf", nullptr },
                                           { "C:/Windows/Fonts/STENCIL.TTF", "C:/Windows/Fonts/impact.ttf", nullptr } };
        for (const char* fn : files[which]) {
            if (!fn || !FileExists(fn)) continue;
            static int lat[224]; for (int c = 0; c < 224; ++c) lat[c] = 32 + c;   // ASCII + Latin-1 (the umlaut in TRÄNEN REGEN)
            f[which] = LoadFontEx(fn, 96, lat, 224);
            if (f[which].texture.id != 0) { GenTextureMipmaps(&f[which].texture); SetTextureFilter(f[which].texture, TEXTURE_FILTER_TRILINEAR); break; }
        }
        if (f[which].texture.id == 0) f[which] = gFont;
    }
    return f[which];
}
// text in a font, shrunk until it fits the width; returns the size used
float fitText(Font fnt, const char* s, Rectangle box, float maxSize, Color c, float spacing = 0.04f) {
    float size = maxSize; Vector2 m = MeasureTextEx(fnt, s, size, size * spacing);
    if (m.x > box.width) { size *= box.width / m.x; m = MeasureTextEx(fnt, s, size, size * spacing); }
    fontDraw(fnt, s, Vector2{ box.x + (box.width - m.x) * 0.5f, box.y + (box.height - m.y) * 0.5f }, size, size * spacing, c);
    return size;
}
// the logo: what kind of effect it is, drawn small
void faceGlyph(int kind, Vector2 c, float s, Color ink) {
    const float t = std::max(2.0f, s * 0.14f);
    // triangles in either winding (raylib draws only one): the logos never lose a piece
    const auto tri = [&](Vector2 a, Vector2 b, Vector2 c2) { DrawTriangle(a, b, c2, ink); DrawTriangle(a, c2, b, ink); };
    switch (kind) {
    case 0: {   // drive: a lightning bolt
        const Vector2 a{ c.x + s * 0.15f, c.y - s * 0.5f }, b{ c.x - s * 0.25f, c.y + s * 0.05f }, d{ c.x + s * 0.05f, c.y + s * 0.05f }, e{ c.x - s * 0.15f, c.y + s * 0.5f }, f{ c.x + s * 0.25f, c.y - s * 0.05f }, h{ c.x - s * 0.05f, c.y - s * 0.05f };
        tri(a, b, d); tri(a, d, f); tri(h, e, f); tri(b, d, h); break; }
    case 1: {   // modulation: a sine wave
        Vector2 prev{}; for (int i = 0; i <= 24; ++i) { const float x = c.x - s * 0.5f + s * i / 24.f, y = c.y - std::sin(i / 24.f * 6.2832f) * s * 0.3f; if (i) DrawLineEx(prev, Vector2{ x, y }, t, ink); prev = Vector2{ x, y }; } break; }
    case 2:     // delay: repeats getting smaller
        for (int k = 0; k < 3; ++k) DrawCircleV(Vector2{ c.x - s * 0.32f + k * s * 0.32f, c.y }, s * (0.2f - k * 0.05f), Fade(ink, 1.0f - k * 0.3f)); break;
    case 3:     // space: arcs spreading out
        for (int k = 0; k < 3; ++k) DrawRing(Vector2{ c.x - s * 0.4f, c.y }, s * (0.25f + k * 0.25f) - t * 0.5f, s * (0.25f + k * 0.25f) + t * 0.5f, -50, 50, 16, Fade(ink, 1.0f - k * 0.25f)); break;
    case 4:     // pitch: up and down
        tri(Vector2{ c.x - s * 0.22f, c.y - s * 0.5f }, Vector2{ c.x - s * 0.42f, c.y - s * 0.1f }, Vector2{ c.x - s * 0.02f, c.y - s * 0.1f });
        tri(Vector2{ c.x + s * 0.22f, c.y + s * 0.5f }, Vector2{ c.x + s * 0.42f, c.y + s * 0.1f }, Vector2{ c.x + s * 0.02f, c.y + s * 0.1f });
        DrawLineEx(Vector2{ c.x - s * 0.22f, c.y - s * 0.1f }, Vector2{ c.x - s * 0.22f, c.y + s * 0.45f }, t, ink); DrawLineEx(Vector2{ c.x + s * 0.22f, c.y + s * 0.1f }, Vector2{ c.x + s * 0.22f, c.y - s * 0.45f }, t, ink); break;
    case 5: {   // filter: a resonant peak
        Vector2 prev{}; for (int i = 0; i <= 24; ++i) { const float u = i / 24.f, x = c.x - s * 0.5f + s * u, y = c.y + s * 0.3f - s * 0.75f * std::exp(-std::pow((u - 0.6f) * 6.f, 2.f)) - s * 0.1f * (1 - u); if (i) DrawLineEx(prev, Vector2{ x, y }, t, ink); prev = Vector2{ x, y }; } break; }
    case 6:     // dynamics: a meter
        for (int k = 0; k < 4; ++k) { const float hh = s * (0.25f + 0.2f * (k < 3 ? k : 1)); DrawRectangleRec(Rectangle{ c.x - s * 0.45f + k * s * 0.25f, c.y + s * 0.4f - hh, s * 0.17f, hh }, ink); } break;
    case 7: {   // maths: a spiral
        Vector2 prev{}; for (int i = 0; i <= 40; ++i) { const float a = i * 0.42f, rr = s * 0.05f + s * 0.45f * i / 40.f, x = c.x + std::cos(a) * rr, y = c.y + std::sin(a) * rr * 0.8f; if (i) DrawLineEx(prev, Vector2{ x, y }, t * 0.8f, ink); prev = Vector2{ x, y }; } break; }
    case 8:     // texture: grains
        for (int k = 0; k < 9; ++k) { const float jx = std::sin(k * 12.9898f) * 0.5f, jy = std::sin(k * 78.233f) * 0.5f; DrawCircleV(Vector2{ c.x + jx * s * 0.9f, c.y + jy * s * 0.7f }, s * (0.05f + 0.04f * (k % 3)), ink); } break;
    default:    // utility: a ring with a needle
        DrawRing(c, s * 0.38f - t * 0.5f, s * 0.38f + t * 0.5f, 200, 340, 16, ink); DrawLineEx(c, Vector2{ c.x + s * 0.12f, c.y - s * 0.36f }, t, ink); DrawCircleV(c, t, ink); break;
    }
}
// The footswitch every pedal has: a stomp switch you would step on. A hex nut on the enclosure, a knurled chrome collar, and a domed cap
// in the pedal's own colour (made richer, so it reads on any body), lit from the top-left; hovering lifts a soft rim light, pressing
// sinks the cap a little and shrinks its shadow. The red LED beside it still says on / off.
void stompSwitch(Vector2 c, float s, Color body, bool hot, bool down) {
    // the cap's colour: the body's hue, saturated and kept in a mid brightness
    float h, sat, v; { const float rr = body.r / 255.f, gg = body.g / 255.f, bb = body.b / 255.f, mx = std::max({ rr, gg, bb }), mn = std::min({ rr, gg, bb });
        v = mx; sat = mx > 0 ? (mx - mn) / mx : 0; const float d = mx - mn;
        h = d < 1e-4f ? 0 : mx == rr ? 60.f * std::fmod((gg - bb) / d, 6.f) : mx == gg ? 60.f * ((bb - rr) / d + 2.f) : 60.f * ((rr - gg) / d + 4.f); if (h < 0) h += 360.f; }
    const bool grey = sat < 0.12f;
    const Color cap = grey ? ColorFromHSV(0.f, 0.f, std::clamp(v < 0.5f ? 0.78f : 0.32f, 0.f, 1.f)) : ColorFromHSV(h, std::clamp(sat * 1.15f + 0.15f, 0.f, 0.95f), std::clamp(0.55f + 0.25f * v, 0.f, 0.9f));
    const float sink = down ? 1.2f * s : 0.f;
    // the hex nut
    DrawPoly(Vector2{ c.x + 1.2f * s, c.y + 1.8f * s }, 6, 14.5f * s, 30.f, rgb(0, 0, 0, 120));
    DrawPoly(c, 6, 14.f * s, 30.f, rgb(96, 98, 104));
    DrawPoly(c, 6, 12.6f * s, 30.f, rgb(150, 152, 158));
    DrawPolyLinesEx(c, 6, 14.f * s, 30.f, 1.f, rgb(60, 62, 66));
    // the knurled collar
    DrawCircleGradient(c, 11.f * s, rgb(230, 232, 236), rgb(120, 122, 128));
    for (int k = 0; k < 36; ++k) { const float a = k * 10.f * DEG2RAD;
        DrawLineEx(Vector2{ c.x + std::cos(a) * 9.6f * s, c.y + std::sin(a) * 9.6f * s }, Vector2{ c.x + std::cos(a) * 11.f * s, c.y + std::sin(a) * 11.f * s }, 1.f, rgb(110, 112, 118, 160)); }
    // the cap: its shadow, the dome, the light on it
    const Vector2 cc{ c.x, c.y + sink };
    DrawCircleV(Vector2{ cc.x + 0.8f * s, cc.y + (down ? 0.6f : 1.6f) * s }, 8.6f * s, rgb(0, 0, 0, down ? 70 : 120));
    DrawCircleGradient(cc, 8.4f * s, mix(cap, WHITE, 0.25f), mix(cap, BLACK, 0.45f));
    DrawCircleV(Vector2{ cc.x - 2.6f * s, cc.y - 2.8f * s }, 3.6f * s, Fade(WHITE, 0.28f));
    DrawCircleV(Vector2{ cc.x - 3.0f * s, cc.y - 3.3f * s }, 1.5f * s, Fade(WHITE, 0.75f));
    DrawRing(cc, 8.0f * s, 8.6f * s, 0, 360, 40, mix(cap, BLACK, 0.55f));
    if (hot) DrawRing(cc, 8.6f * s, 10.2f * s, 0, 360, 40, Fade(mix(cap, WHITE, 0.5f), 0.55f));
}

void drawPedalFace(const char* key, const char* title, Rectangle r, Color body) {
    static const std::pair<const char*, int> kind[] = {   // the logo
        { "od", 0 }, { "fuzz", 0 }, { "dist", 0 }, { "cboost", 0 }, { "crush", 0 },
        { "mod", 1 }, { "chorus", 1 }, { "vibe", 1 }, { "rotary", 1 }, { "ph90", 1 }, { "tzf", 1 }, { "apan", 1 }, { "htr", 1 }, { "ring", 1 }, { "fshift", 1 }, { "dop", 1 },
        { "delay", 2 }, { "tape", 2 }, { "bbd", 2 }, { "revdly", 2 },
        { "reverb", 3 }, { "shim", 3 }, { "box", 3 },
        { "oct", 4 }, { "under", 4 }, { "crooner", 4 }, { "snow", 4 }, { "bells", 3 }, { "sleigh", 8 }, { "frost", 3 }, { "whammy", 4 }, { "harm", 4 }, { "drop", 4 },
        { "wah", 5 }, { "envf", 5 }, { "talk", 5 }, { "ladder", 5 }, { "acou", 5 },
        { "comp", 6 }, { "opto", 6 }, { "ngate", 6 }, { "swl", 6 },
        { "sinh", 7 }, { "fold", 7 }, { "cheb", 7 }, { "zpl", 7 }, { "lor", 7 },
        { "gli", 8 }, { "grn", 8 }, { "spc", 8 }, { "string", 8 }, { "cor", 8 } };
    static const std::pair<const char*, int> style[] = {   // 0 script, 1 stripe, 2 badge, 3 stencil
        { "bells", 0 }, { "sleigh", 0 }, { "crooner", 0 }, { "snow", 0 }, { "frost", 0 }, { "under", 3 }, { "wah", 0 }, { "vibe", 0 }, { "chorus", 0 }, { "tape", 0 }, { "shim", 0 }, { "harm", 0 }, { "string", 0 }, { "swl", 0 }, { "acou", 0 }, { "talk", 0 }, { "revdly", 0 }, { "reverb", 0 }, { "box", 0 },
        { "comp", 1 }, { "od", 1 }, { "dist", 1 }, { "ngate", 1 }, { "cboost", 1 }, { "opto", 1 }, { "crush", 1 }, { "ladder", 1 }, { "envf", 1 }, { "vol", 1 },
        { "fuzz", 2 }, { "oct", 2 }, { "whammy", 2 }, { "rotary", 2 }, { "ring", 2 }, { "ph90", 2 }, { "tzf", 2 }, { "apan", 2 }, { "bbd", 2 }, { "delay", 2 }, { "mod", 2 }, { "tuner", 2 }, { "loop", 2 },
        { "sinh", 3 }, { "fold", 3 }, { "cheb", 3 }, { "zpl", 3 }, { "lor", 3 }, { "gli", 3 }, { "grn", 3 }, { "spc", 3 }, { "cor", 3 }, { "htr", 3 }, { "dop", 3 }, { "drop", 3 }, { "fshift", 3 } };
    int gk = 9, st = 2;
    for (const auto& e : kind) if (key && std::strcmp(key, e.first) == 0) gk = e.second;
    for (const auto& e : style) if (key && std::strcmp(key, e.first) == 0) st = e.second;
    const int lum = (body.r * 299 + body.g * 587 + body.b * 114) / 1000;
    const Color ink = lum > 150 ? rgb(24, 22, 20) : rgb(245, 238, 222), deep = lum > 150 ? rgb(245, 238, 222) : rgb(18, 16, 15);
    const float gs = std::min(r.height * 0.75f, r.width * 0.22f);
    switch (st) {
    case 0: {   // script lettering, the logo small above its first letter
        std::string t = title; bool up = true;
        for (char& ch : t) { if (std::isalpha((unsigned char)ch)) { ch = up ? (char)std::toupper((unsigned char)ch) : (char)std::tolower((unsigned char)ch); up = false; } else if (ch == ' ' || ch == '-') up = true; }
        const Rectangle tb{ r.x + 2, r.y - r.height * 0.15f, r.width - 4, r.height * 1.2f };
        const Font f = faceFont(0);
        fitText(f, t.c_str(), Rectangle{ tb.x + 1.5f, tb.y + 2, tb.width, tb.height }, r.height * 1.15f, Fade(deep, 0.55f), 0.0f);   // the shadow
        fitText(f, t.c_str(), tb, r.height * 1.15f, ink, 0.0f);
        DrawLineEx(Vector2{ r.x + r.width * 0.2f, r.y + r.height + 1 }, Vector2{ r.x + r.width * 0.8f, r.y + r.height - 2 }, std::max(1.f, r.height * 0.05f), Fade(ink, 0.7f));   // the swash under it
        break; }
    case 1: {   // a dark stripe across the enclosure, bold letters, the logo at its left
        const Rectangle band{ r.x - 2, r.y + r.height * 0.12f, r.width + 4, r.height * 0.76f };
        DrawRectangleRec(band, deep);
        DrawRectangleRec(Rectangle{ band.x, band.y + 1, band.width, std::max(1.f, band.height * 0.06f) }, Fade(ink, 0.35f));
        faceGlyph(gk, Vector2{ band.x + band.height * 0.62f, band.y + band.height * 0.5f }, band.height * 0.62f, ink);
        fitText(faceFont(1), title, Rectangle{ band.x + band.height * 1.15f, band.y, band.width - band.height * 1.3f, band.height }, band.height * 0.82f, ink, 0.06f);
        break; }
    case 2: {   // an oval badge with a rim: the logo, the name under it
        const Vector2 c{ r.x + r.width * 0.5f, r.y + r.height * 0.5f };
        const float rx = r.width * 0.46f, ry = r.height * 0.55f;
        DrawEllipse((int)c.x, (int)c.y, rx + 2, ry + 2, Fade(ink, 0.85f));
        DrawEllipse((int)c.x, (int)c.y, rx, ry, deep);
        if (key && !std::strcmp(key, "rain")) {   // TRÄNEN REGEN: the name centred in the badge, a small drop either side
            fitText(faceFont(1), title, Rectangle{ c.x - rx * 0.7f, c.y - ry * 0.7f, rx * 1.4f, ry * 1.4f }, ry * 1.1f, ink, 0.05f);
            for (const float sx : { -0.86f, 0.86f }) { const Vector2 d{ c.x + rx * sx, c.y + ry * 0.12f };
                DrawCircleV(d, ry * 0.2f, rgb(120, 180, 255)); DrawTriangle(Vector2{ d.x, d.y - ry * 0.55f }, Vector2{ d.x - ry * 0.19f, d.y - ry * 0.05f }, Vector2{ d.x + ry * 0.19f, d.y - ry * 0.05f }, rgb(120, 180, 255)); }
        } else {
        faceGlyph(gk, Vector2{ c.x - rx * 0.62f, c.y }, ry * 1.1f, ink);
        fitText(faceFont(1), title, Rectangle{ c.x - rx * 0.32f, c.y - ry * 0.7f, rx * 1.2f, ry * 1.4f }, ry * 1.1f, ink, 0.05f);
        }
        break; }
    default: {  // stencil letters straight on the paint, with an outline, the logo after them
        const Rectangle tb{ r.x, r.y, r.width - gs - 4, r.height };
        const Font f = faceFont(2);
        for (const Vector2 o : { Vector2{ -1, 0 }, Vector2{ 1, 0 }, Vector2{ 0, -1 }, Vector2{ 0, 1 } }) fitText(f, title, Rectangle{ tb.x + o.x, tb.y + o.y, tb.width, tb.height }, r.height * 0.9f, deep, 0.08f);
        fitText(f, title, tb, r.height * 0.9f, ink, 0.08f);
        faceGlyph(gk, Vector2{ r.x + r.width - gs * 0.6f, r.y + r.height * 0.5f }, gs, ink);
        break; }
    }
}
// ── The Christmas pedals dress up: CROONER wears a Santa hat, SLEIGH a reindeer headband (rainbow antlers, ears, a jingle bell),
// and a snowman sits on SNOWFALL's corner. Each is drawn as worn: it sits on the enclosure's top edge, follows it, and casts a soft
// shadow onto the paint. All in the pedal's own units (they scale with it).
namespace decor {
struct Xf { Vector2 o; float c, s, k; Vector2 at(float x, float y) const { return Vector2{ o.x + k * (x * c - y * s), o.y + k * (x * s + y * c) }; } };   // place, turn, scale
inline Vector2 bez(Vector2 a, Vector2 b, Vector2 c, Vector2 d, float t) { const float u = 1 - t; return Vector2{ u*u*u*a.x + 3*u*u*t*b.x + 3*u*t*t*c.x + t*t*t*d.x, u*u*u*a.y + 3*u*u*t*b.y + 3*u*t*t*c.y + t*t*t*d.y }; }
inline void fill(const std::vector<Vector2>& p, Color col) {   // a filled outline (any winding: each triangle drawn both ways)
    if (p.size() < 3) return; Vector2 c{ 0, 0 }; for (const auto& q : p) { c.x += q.x; c.y += q.y; } c.x /= p.size(); c.y /= p.size();
    for (size_t i = 0; i < p.size(); ++i) { const Vector2 a = p[i], b = p[(i + 1) % p.size()]; DrawTriangle(c, a, b, col); DrawTriangle(c, b, a, col); }
}
inline void taper(Vector2 a, Vector2 b, Vector2 c, Vector2 d, float w0, float w1, Color c0, Color c1, int n = 18, bool rainbow = false, float hue0 = 0, float hue1 = 300) {
    Vector2 prev = a;
    for (int i = 1; i <= n; ++i) {
        const float t = (float)i / n; const Vector2 p = bez(a, b, c, d, t); const float w = w0 + (w1 - w0) * t;
        const Color col = rainbow ? ColorFromHSV(hue0 + (hue1 - hue0) * t, 0.78f, 0.97f) : Color{ (unsigned char)(c0.r + (c1.r - c0.r) * t), (unsigned char)(c0.g + (c1.g - c0.g) * t), (unsigned char)(c0.b + (c1.b - c0.b) * t), 255 };
        DrawLineEx(prev, p, w, col); DrawCircleV(p, w * 0.5f, col); prev = p;
    }
}
inline void shadow(Vector2 c, float rx, float ry, unsigned char a = 70) { for (int k = 4; k >= 1; --k) DrawEllipse((int)c.x, (int)c.y, rx * (0.55f + 0.12f * k), ry * (0.55f + 0.12f * k), Color{ 0, 0, 0, (unsigned char)(a / 4) }); }
inline void ball(Vector2 c, float r, Color lit, Color mid, Color dark) {   // a shaded sphere: lit from the top left
    DrawCircleV(c, r, dark); DrawCircleGradient(Vector2{ c.x - r * 0.18f, c.y - r * 0.2f }, r * 0.9f, lit, mid);
    DrawCircleV(Vector2{ c.x - r * 0.38f, c.y - r * 0.42f }, r * 0.16f, Fade(WHITE, 0.55f));
}
inline void fluff(Vector2 c, float r, unsigned seed) {   // a tuft of fur
    for (int k = 0; k < 7; ++k) { const float a = (seed * 37 + k * 53) % 360 * DEG2RAD, d = r * (0.25f + 0.08f * (k % 3)); DrawCircleV(Vector2{ c.x + std::cos(a) * d, c.y + std::sin(a) * d }, r * (0.55f + 0.06f * (k % 2)), rgb(236, 236, 232)); }
    DrawCircleV(Vector2{ c.x - r * 0.15f, c.y - r * 0.2f }, r * 0.5f, rgb(252, 252, 250));
}
} // namespace decor

void drawDecor(const char* key, Rectangle r) {
    if (!key) return;
    using namespace decor;
    const float s = r.width / 150.0f * 1.45f;   // the pedal's layout is 150 wide; the decorations a little large, to be seen
    if (std::strcmp(key, "crooner") == 0) {   // ── a Santa hat pulled down over the top-left corner, like a hat on a head ──
        // The opening is stretched over the corner: the fur brim crosses the face diagonally and bows toward the corner (the elastic pull),
        // the cloth is taut over the corner (stretch creases fan out from it) and darker where it wraps round the two sides; the crown
        // rises up-left and its tip flops over and hangs down the left side, the pompom swinging below it.
        const float u = r.width / 150.0f * 1.05f;
        const float ang = -45.0f * DEG2RAD;                                  // local x runs along the brim (lower-left to upper-right), -y outward
        const Xf X{ Vector2{ r.x + 27 * u, r.y + 27 * u }, std::cos(ang), std::sin(ang), u };
        const auto brimY = [](float x) { return 3.5f * (1.0f - (x / 40.0f) * (x / 40.0f)); };   // the brim bows toward the corner
        // the outline, in hat space
        std::vector<Vector2> outline;
        const auto addBez = [&](Vector2 a, Vector2 b, Vector2 c, Vector2 d, int n) { for (int i = 1; i <= n; ++i) { const Vector2 p = bez(a, b, c, d, (float)i / n); outline.push_back(X.at(p.x, p.y)); } };
        for (int i = 0; i <= 14; ++i) { const float x = -40 + 80.0f * i / 14; outline.push_back(X.at(x, brimY(x))); }   // along the brim, left to right
        addBez({ 40, 0 }, { 36, -16 }, { 18, -38 }, { -6, -42 }, 16);        // the right side, taut, up to the crown
        addBez({ -6, -42 }, { -26, -46 }, { -44, -36 }, { -50, -16 }, 14);   // over the top, the tip falling
        addBez({ -50, -16 }, { -47, -10 }, { -43, -4 }, { -40, 0 }, 8);   // the underside of the fold
        // its shadow on the pedal, below the brim
        for (int k = 0; k < 4; ++k) { std::vector<Vector2> sh; for (int i = 0; i <= 12; ++i) { const float x = -40 + 80.0f * i / 12; sh.push_back(X.at(x, brimY(x) + 2 + k * 1.6f)); }
            for (int i = 12; i >= 0; --i) { const float x = -40 + 80.0f * i / 12; sh.push_back(X.at(x * 0.96f, brimY(x) + 9 + k * 1.6f)); } fill(sh, Color{ 0, 0, 0, 22 }); }
        // the cloth: solid, heavy knitted wool. A dark rim (its thickness), a matte body with soft shading (no gloss), and rows of knit
        // stitches (little Vs) running along the hat; nothing of the pedal shows through.
        fill(outline, rgb(120, 10, 22));
        { std::vector<Vector2> in; Vector2 cc{ 0, 0 }; for (const auto& q : outline) { cc.x += q.x; cc.y += q.y; } cc.x /= outline.size(); cc.y /= outline.size();
          for (const auto& q : outline) in.push_back(Vector2{ cc.x + (q.x - cc.x) * 0.95f, cc.y + (q.y - cc.y) * 0.95f }); fill(in, rgb(178, 22, 36)); }
        const auto inside = [&](Vector2 p) { bool in = false; for (size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
            const Vector2 a = outline[i], b = outline[j]; if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in; } return in; };
        for (float ly = -44; ly <= -2; ly += 3.2f) for (float lx = -50; lx <= 40; lx += 3.0f) {
            const float ox = ((int)std::lround((ly + 44) / 3.2f) & 1) ? 1.5f : 0.0f;
            const Vector2 c0 = X.at(lx + ox, ly); if (!inside(c0) || !inside(X.at(lx + ox, ly + 2.4f))) continue;
            const float shade = std::clamp(0.5f + 0.012f * (lx + ox) - 0.008f * ly, 0.0f, 1.0f);   // lit from the upper left, matte
            const Color lo = Color{ (unsigned char)(130 + 40 * shade), (unsigned char)(12 + 14 * shade), (unsigned char)(24 + 12 * shade), 255 };
            const Color hi = Color{ (unsigned char)(190 + 40 * shade), (unsigned char)(34 + 24 * shade), (unsigned char)(46 + 18 * shade), 255 };
            DrawLineEx(X.at(lx + ox - 1.1f, ly), X.at(lx + ox, ly + 2.2f), 1.25f * u, lo); DrawLineEx(X.at(lx + ox + 1.1f, ly), X.at(lx + ox, ly + 2.2f), 1.25f * u, lo);
            DrawLineEx(X.at(lx + ox - 0.9f, ly - 0.3f), X.at(lx + ox - 0.1f, ly + 1.4f), 0.6f * u, hi);
        }
        // the fold: a soft shadow where the tip turns over (wool, no shine)
        taper(X.at(-4, -40), X.at(-20, -43), X.at(-36, -36), X.at(-45, -20), 2.0f * u, 0.8f * u, rgb(120, 10, 22), rgb(130, 12, 24), 12);
        // the fur brim: a soft shade, then rows of tufts along the bowed line
        for (int k = 0; k <= 13; ++k) { const float x = -41 + 82.0f * k / 13; DrawCircleV(X.at(x, brimY(x) + 1.5f), 6.4f * u, rgb(186, 186, 182)); }
        for (int k = 0; k <= 13; ++k) { const float x = -41 + 82.0f * k / 13; fluff(X.at(x, brimY(x) - 0.5f), 5.4f * u, (unsigned)k + 3); }
        for (int k = 0; k <= 12; ++k) { const float x = -37 + 74.0f * k / 12; DrawCircleV(X.at(x - 1, brimY(x) - 3.0f), 1.6f * u, rgb(255, 255, 253)); }
        // the pompom, hanging from the tip, with its shadow
        const Vector2 tip = X.at(-50, -16), pp{ tip.x - 1.0f * u, tip.y + 6.0f * u };
        DrawCircleV(Vector2{ pp.x + 2 * u, pp.y + 2.5f * u }, 8.0f * u, Fade(BLACK, 0.25f));
        for (int k = 0; k < 10; ++k) { const float a = k * 36 * DEG2RAD; DrawCircleV(Vector2{ pp.x + std::cos(a) * 4.2f * u, pp.y + std::sin(a) * 4.2f * u }, 4.4f * u, rgb(228, 228, 224)); }
        for (int k = 0; k < 6; ++k) { const float a = (k * 60 + 20) * DEG2RAD; DrawCircleV(Vector2{ pp.x - 0.8f * u + std::cos(a) * 2.2f * u, pp.y - 1.0f * u + std::sin(a) * 2.2f * u }, 3.4f * u, rgb(246, 246, 243)); }
        DrawCircleGradient(Vector2{ pp.x - 1.6f * u, pp.y - 1.8f * u }, 4.0f * u, WHITE, rgb(244, 244, 240));
        return;
    }
    if (std::strcmp(key, "sleigh") == 0) {    // ── a reindeer headband: felt band over the top edge, ears, two rainbow antlers, a jingle bell ──
        const float x1 = r.x + r.width * 0.5f - 34 * s, x2 = r.x + r.width * 0.5f + 34 * s, ty = r.y + 1 * s;   // centred on the top edge, as worn
        shadow(Vector2{ (x1 + x2) * 0.5f, ty + 6 * s }, 38 * s, 5 * s, 80);
        // the band follows the top edge and wraps round the corner
        std::vector<Vector2> band; for (int i = 0; i <= 14; ++i) { const float t = i / 14.0f; band.push_back(Vector2{ x1 + (x2 - x1) * t, ty - 3 * s - 1.5f * s * std::sin(t * PI) }); }
        for (int i = 14; i >= 0; --i) { const float t = i / 14.0f; band.push_back(Vector2{ x1 + (x2 - x1) * t, ty + 3 * s - 1.5f * s * std::sin(t * PI) }); }
        fill(band, rgb(120, 22, 30)); DrawLineEx(Vector2{ x1, ty - 2.6f * s }, Vector2{ x2, ty - 2.6f * s }, 1.0f * s, rgb(170, 50, 60));
        const auto antler = [&](float bx, float dir, float hue0) {   // the beam curls up and out, tapering, the rainbow running along it; three tines
            const Vector2 a{ bx, ty - 2 * s }, b{ bx + dir * 2 * s, ty - 18 * s }, c{ bx + dir * 16 * s, ty - 30 * s }, d{ bx + dir * 22 * s, ty - 44 * s };
            for (int k = 0; k < 3; ++k) {
                const float t = 0.35f + 0.22f * k; const Vector2 p = bez(a, b, c, d, t);
                taper(p, Vector2{ p.x - dir * 2 * s, p.y - 6 * s }, Vector2{ p.x - dir * 6 * s, p.y - 9 * s }, Vector2{ p.x - dir * 9 * s, p.y - 12 * s - k * 2 * s }, 3.6f * s * (1 - 0.15f * k), 1.4f * s, WHITE, WHITE, 10, true, hue0 + 300 * t, hue0 + 300 * t + 40);
            }
            taper(a, b, c, d, 6.0f * s, 2.0f * s, WHITE, WHITE, 26, true, hue0, hue0 + 300);
            DrawCircleV(Vector2{ a.x, a.y + 0.5f * s }, 4.0f * s, ColorFromHSV(hue0, 0.6f, 0.75f));   // where it is sewn on
        };
        antler(x1 + 20 * s, -1.0f, 0.0f); antler(x1 + 50 * s, 1.0f, 0.0f);
        const auto ear = [&](float ex, float dir) {   // a soft felt ear, leaning out, with a pink inside
            std::vector<Vector2> e; for (int i = 0; i <= 12; ++i) { const float t = i / 12.0f, w = std::sin(t * PI); e.push_back(Vector2{ ex + dir * (14 * s * t) + w * 3 * s * (dir > 0 ? -1 : 1), ty - 2 * s - 8 * s * t - w * 5 * s }); }
            for (int i = 12; i >= 0; --i) { const float t = i / 12.0f, w = std::sin(t * PI); e.push_back(Vector2{ ex + dir * (14 * s * t) - w * 2 * s * (dir > 0 ? -1 : 1), ty - 2 * s - 8 * s * t + w * 4 * s }); }
            fill(e, rgb(140, 96, 64));
            std::vector<Vector2> in; for (const auto& q : e) in.push_back(Vector2{ ex + (q.x - ex) * 0.62f + dir * 2 * s, (ty - 2 * s) + (q.y - (ty - 2 * s)) * 0.6f - 1 * s }); fill(in, rgb(232, 160, 160));
        };
        ear(x1 + 8 * s, -1.0f); ear(x1 + 62 * s, 1.0f);
        // the jingle bell in the middle, gold, with its slit and a ribbon bow
        const Vector2 jb{ x1 + 35 * s, ty + 5 * s };
        DrawCircleV(Vector2{ jb.x + 1 * s, jb.y + 1.5f * s }, 5.2f * s, Fade(BLACK, 0.3f));
        ball(jb, 5 * s, rgb(255, 240, 150), rgb(226, 178, 40), rgb(150, 100, 20));
        DrawLineEx(Vector2{ jb.x - 3 * s, jb.y + 1.5f * s }, Vector2{ jb.x + 3 * s, jb.y + 1.5f * s }, 1.2f * s, rgb(110, 70, 10)); DrawCircleV(Vector2{ jb.x, jb.y + 3 * s }, 0.9f * s, rgb(90, 55, 10));
        for (const float dir : { -1.0f, 1.0f }) fill({ Vector2{ jb.x, jb.y - 5 * s }, Vector2{ jb.x + dir * 6 * s, jb.y - 9 * s }, Vector2{ jb.x + dir * 6 * s, jb.y - 2 * s } }, rgb(40, 130, 60));
        DrawCircleV(Vector2{ jb.x, jb.y - 5 * s }, 1.6f * s, rgb(30, 100, 46));
        return;
    }
    if (std::strcmp(key, "snow") == 0) {      // ── a snowman sitting on the corner ──
        const float cx = r.x + r.width - 20 * s, by = r.y - 2 * s;
        shadow(Vector2{ cx + 2 * s, r.y + 5 * s }, 16 * s, 4 * s, 110);
        const Color lit = rgb(255, 255, 255), mid = rgb(236, 242, 250), dark = rgb(184, 198, 222);
        // twig arms, behind the body: one resting, one waving
        taper(Vector2{ cx - 8 * s, by - 18 * s }, Vector2{ cx - 16 * s, by - 20 * s }, Vector2{ cx - 22 * s, by - 18 * s }, Vector2{ cx - 28 * s, by - 13 * s }, 2.2f * s, 1.0f * s, rgb(110, 72, 40), rgb(90, 58, 32), 12);
        DrawLineEx(Vector2{ cx - 24 * s, by - 16.5f * s }, Vector2{ cx - 27 * s, by - 21 * s }, 1.0f * s, rgb(90, 58, 32));
        taper(Vector2{ cx + 8 * s, by - 19 * s }, Vector2{ cx + 15 * s, by - 24 * s }, Vector2{ cx + 18 * s, by - 32 * s }, Vector2{ cx + 22 * s, by - 38 * s }, 2.2f * s, 1.0f * s, rgb(110, 72, 40), rgb(90, 58, 32), 12);
        DrawLineEx(Vector2{ cx + 19 * s, by - 33 * s }, Vector2{ cx + 25 * s, by - 34 * s }, 1.0f * s, rgb(90, 58, 32)); DrawLineEx(Vector2{ cx + 21 * s, by - 37 * s }, Vector2{ cx + 20 * s, by - 42 * s }, 1.0f * s, rgb(90, 58, 32));
        // the body and the head
        ball(Vector2{ cx, by - 6 * s }, 13 * s, lit, mid, dark);
        ball(Vector2{ cx, by - 26 * s }, 9.5f * s, lit, mid, dark);
        for (int k = 0; k < 3; ++k) { const Vector2 b{ cx + 0.5f * s, by - 12 * s + k * 5 * s }; DrawCircleV(b, 1.6f * s, rgb(34, 34, 40)); DrawCircleV(Vector2{ b.x - 0.5f * s, b.y - 0.5f * s }, 0.5f * s, rgb(140, 140, 150)); }
        // the scarf: wrapped round the neck, striped, its tail hanging with a fringe
        DrawRectangleRounded(Rectangle{ cx - 10 * s, by - 19.5f * s, 20 * s, 5 * s }, 0.8f, 8, rgb(196, 30, 44));
        for (int k = 0; k < 4; ++k) DrawLineEx(Vector2{ cx - 7 * s + k * 5 * s, by - 19.5f * s }, Vector2{ cx - 8 * s + k * 5 * s, by - 14.5f * s }, 1.2f * s, rgb(245, 235, 225));
        fill({ Vector2{ cx + 3 * s, by - 16 * s }, Vector2{ cx + 8 * s, by - 16 * s }, Vector2{ cx + 9.5f * s, by - 6 * s }, Vector2{ cx + 4.5f * s, by - 6.5f * s } }, rgb(176, 24, 38));
        DrawLineEx(Vector2{ cx + 5 * s, by - 11 * s }, Vector2{ cx + 9 * s, by - 11 * s }, 1.2f * s, rgb(245, 235, 225));
        for (int k = 0; k < 4; ++k) DrawLineEx(Vector2{ cx + 5 * s + k * 1.4f * s, by - 6.4f * s }, Vector2{ cx + 5 * s + k * 1.4f * s, by - 4 * s }, 0.8f * s, rgb(176, 24, 38));
        // the face: coal eyes with a glint, a carrot with its grooves, a coal smile
        for (const float dx : { -3.4f, 3.4f }) { DrawCircleV(Vector2{ cx + dx * s, by - 28 * s }, 1.5f * s, rgb(25, 25, 30)); DrawCircleV(Vector2{ cx + dx * s - 0.4f * s, by - 28.5f * s }, 0.5f * s, WHITE); }
        fill({ Vector2{ cx, by - 26.2f * s }, Vector2{ cx, by - 23.6f * s }, Vector2{ cx + 11 * s, by - 24 * s } }, rgb(240, 120, 30));
        fill({ Vector2{ cx, by - 26.2f * s }, Vector2{ cx + 11 * s, by - 24 * s }, Vector2{ cx + 4 * s, by - 25.8f * s } }, rgb(255, 160, 70));
        for (int k = 1; k <= 2; ++k) DrawLineEx(Vector2{ cx + k * 3 * s, by - 25.5f * s }, Vector2{ cx + k * 3 * s + 0.6f * s, by - 24 * s }, 0.6f * s, rgb(190, 80, 20));
        for (int k = 0; k < 5; ++k) { const float t = (k - 2) / 2.0f; DrawCircleV(Vector2{ cx + t * 4 * s, by - 21.5f * s + t * t * 1.2f * s }, 0.7f * s, rgb(40, 40, 46)); }
        // the top hat, tipped a little, with a red ribbon and a sprig of holly
        const float ha = -10 * DEG2RAD; const Xf H{ Vector2{ cx, by - 34.5f * s }, std::cos(ha), std::sin(ha), s };
        fill({ H.at(-11, 0), H.at(11, 0), H.at(11, 2.4f), H.at(-11, 2.4f) }, rgb(24, 24, 30));
        fill({ H.at(-7, 0.5f), H.at(7, 0.5f), H.at(6.5f, -12), H.at(-6.5f, -12) }, rgb(30, 30, 38));
        fill({ H.at(-6.5f, -12), H.at(6.5f, -12), H.at(6.5f, -11), H.at(-6.5f, -11) }, rgb(60, 60, 70));
        fill({ H.at(-7, -1.5f), H.at(7, -1.5f), H.at(6.9f, -4.2f), H.at(-6.9f, -4.2f) }, rgb(196, 30, 44));
        DrawLineEx(H.at(-5, -9), H.at(-5, -2), 1.2f * s, rgb(70, 70, 82));   // the hat's sheen
        for (const float dir : { -1.0f, 1.0f }) fill({ H.at(4, -3), H.at(4 + dir * 4, -7), H.at(4 + dir * 7, -4), H.at(4 + dir * 4, -2) }, rgb(30, 120, 50));
        for (int k = 0; k < 3; ++k) { const Vector2 b = H.at(3.2f + k * 1.6f, -2.8f - (k == 1 ? 1.2f : 0)); DrawCircleV(b, 1.2f * s, rgb(210, 20, 30)); DrawCircleV(Vector2{ b.x - 0.3f * s, b.y - 0.3f * s }, 0.4f * s, rgb(255, 160, 160)); }
        return;
    }
}

// ── Fairy lights round the Christmas pedals, and the LIGHTS lever that switches them ──
// A string of small glass bulbs on a twisted green wire, wrapped round the enclosure's rim: the wire hugs the edge and sags a little
// between the clips, each bulb pokes outward on its socket. Switched on, they glow and drift slowly through warm colours (amber, gold,
// candle red, coral, rose), each bulb a little behind its neighbour, with a soft flicker. A UI-only switch (no sound): remembered per
// pedal in lepp_lights.txt beside the program.
bool isXmasKey(const char* k) {
    return k && (!std::strcmp(k, "bells") || !std::strcmp(k, "sleigh") || !std::strcmp(k, "crooner") || !std::strcmp(k, "snow") || !std::strcmp(k, "frost"));
}
std::map<std::string, bool>& lightsOn() {
    static std::map<std::string, bool> m; static bool loaded = false;
    if (!loaded) {
        loaded = true;
        if (FILE* f = std::fopen((std::string(GetApplicationDirectory()) + "lepp_lights.txt").c_str(), "r")) {
            char k[32]; int v; while (std::fscanf(f, "%31s %d", k, &v) == 2) m[k] = v != 0; std::fclose(f);
        }
    }
    return m;
}
void saveLights() {
    if (FILE* f = std::fopen((std::string(GetApplicationDirectory()) + "lepp_lights.txt").c_str(), "w")) {
        for (const auto& kv : lightsOn()) std::fprintf(f, "%s %d\n", kv.first.c_str(), kv.second ? 1 : 0); std::fclose(f);
    }
}
// the warm colour of bulb i at time t: a slow walk round the palette, smoothly blended
Color warmGlow(int i, double t) {
    static const Color pal[6] = { rgb(255, 168, 52), rgb(255, 214, 120), rgb(255, 96, 48), rgb(255, 136, 96), rgb(246, 112, 140), rgb(255, 190, 80) };
    const double ph = t * 0.18 + i * 0.37; const int a = (int)std::floor(ph) % 6, b = (a + 1) % 6; double f = ph - std::floor(ph);
    f = f * f * (3 - 2 * f);
    return Color{ (unsigned char)(pal[a].r + (pal[b].r - pal[a].r) * f), (unsigned char)(pal[a].g + (pal[b].g - pal[a].g) * f), (unsigned char)(pal[a].b + (pal[b].b - pal[a].b) * f), 255 };
}
void drawLights(const char* key, Rectangle r) {
    using namespace decor;
    const bool lit = lightsOn()[key];
    const double t = GetTime();
    // the path: the rim of the rounded enclosure, walked at an even pace (corners included)
    const float rc = 0.08f * std::min(r.width, r.height) * 0.5f, w = r.width - 2 * rc, h = r.height - 2 * rc, arc = 0.5f * PI * rc;
    const float L = 2 * (w + h) + 4 * arc;
    const auto at = [&](float d, Vector2& n) {   // point on the rim at distance d, and the outward normal
        d = std::fmod(d + L, L);
        const float segs[8] = { w, arc, h, arc, w, arc, h, arc };
        int k = 0; while (k < 7 && d > segs[k]) { d -= segs[k]; ++k; }
        const float u = segs[k] > 0 ? d / segs[k] : 0;
        switch (k) {
            case 0: n = { 0, -1 }; return Vector2{ r.x + rc + w * u, r.y };
            case 2: n = { 1, 0 };  return Vector2{ r.x + r.width, r.y + rc + h * u };
            case 4: n = { 0, 1 };  return Vector2{ r.x + r.width - rc - w * u, r.y + r.height };
            case 6: n = { -1, 0 }; return Vector2{ r.x, r.y + r.height - rc - h * u };
            default: {
                const Vector2 c = k == 1 ? Vector2{ r.x + r.width - rc, r.y + rc } : k == 3 ? Vector2{ r.x + r.width - rc, r.y + r.height - rc } : k == 5 ? Vector2{ r.x + rc, r.y + r.height - rc } : Vector2{ r.x + rc, r.y + rc };
                const float a0 = k == 1 ? -0.5f * PI : k == 3 ? 0.0f : k == 5 ? 0.5f * PI : PI, a = a0 + 0.5f * PI * u;
                n = { std::cos(a), std::sin(a) }; return Vector2{ c.x + n.x * rc, c.y + n.y * rc };
            }
        }
    };
    const int nb = std::max(12, (int)std::lround(L / 15.0f)); const float step = L / nb;
    // the wire: two twisted strands, sagging outward a little between the clips
    for (int strand = 0; strand < 2; ++strand) {
        Vector2 n0, prev = at(0, n0); prev = Vector2{ prev.x + n0.x * 1.0f, prev.y + n0.y * 1.0f };
        const int sub = nb * 8;
        for (int j = 1; j <= sub; ++j) {
            const float d = L * j / sub, ph = std::fmod(d, step) / step; Vector2 n; const Vector2 p = at(d, n);
            const float sag = 1.0f + 1.6f * std::sin(ph * PI), tw = 0.45f * std::sin(ph * PI * 6 + strand * PI);
            const Vector2 q{ p.x + n.x * (sag + tw), p.y + n.y * (sag + tw) };
            DrawLineEx(prev, q, 1.1f, strand ? rgb(30, 74, 36) : rgb(46, 98, 50)); prev = q;
        }
    }
    // glow first (additive), then the glass
    if (lit) {
        BeginBlendMode(BLEND_ADDITIVE);
        for (int i = 0; i < nb; ++i) {
            Vector2 n; const Vector2 p = at(i * step, n); const Color c = warmGlow(i, t);
            const float fl = 0.82f + 0.18f * (float)std::sin(t * (2.1 + 0.37 * (i % 5)) + i * 1.7);
            const Vector2 g{ p.x + n.x * 7.5f, p.y + n.y * 7.5f };
            DrawCircleGradient(g, 15.0f, Color{ c.r, c.g, c.b, (unsigned char)(70 * fl) }, Color{ c.r, c.g, c.b, 0 });
            DrawCircleGradient(g, 6.0f, Color{ c.r, c.g, c.b, (unsigned char)(120 * fl) }, Color{ c.r, c.g, c.b, 0 });
        }
        EndBlendMode();
    }
    for (int i = 0; i < nb; ++i) {
        Vector2 n; const Vector2 p = at(i * step, n);
        const Vector2 tn{ -n.y, n.x };
        const auto P = [&](float a, float b) { return Vector2{ p.x + n.x * a + tn.x * b, p.y + n.y * a + tn.y * b }; };
        // the socket: a little green cap on the wire
        fill({ P(1.2f, -1.7f), P(1.2f, 1.7f), P(4.4f, 1.5f), P(4.4f, -1.5f) }, rgb(34, 86, 40));
        DrawLineEx(P(2.0f, -1.2f), P(3.8f, -1.2f), 0.6f, rgb(80, 140, 80));
        // the bulb: a small glass drop, round at the socket and pointed at the tip
        const Color c = lit ? warmGlow(i, t) : warmGlow(i, 0);
        const float fl = lit ? 0.82f + 0.18f * (float)std::sin(t * (2.1 + 0.37 * (i % 5)) + i * 1.7) : 0.0f;
        const auto mix = [](Color a, Color b, float k) { return Color{ (unsigned char)(a.r + (b.r - a.r) * k), (unsigned char)(a.g + (b.g - a.g) * k), (unsigned char)(a.b + (b.b - a.b) * k), 255 }; };
        const Color glass = lit ? mix(c, WHITE, 0.25f * fl) : mix(c, rgb(40, 34, 30), 0.62f);
        std::vector<Vector2> drop; float al[17], ac[17];
        for (int k = 0; k <= 16; ++k) {                                    // round at the socket, swelling, then narrowing to a soft point
            const float u = k / 16.0f;
            al[k] = 4.2f + 6.4f * u; ac[k] = 2.5f * std::pow(std::sin(PI * std::pow(u, 0.75f)), 0.8f) + (k == 0 ? 1.2f : 0.0f);
        }
        for (int k = 0; k <= 16; ++k) drop.push_back(P(al[k], ac[k]));
        for (int k = 16; k >= 0; --k) drop.push_back(P(al[k], -ac[k]));
        fill(drop, glass);
        if (lit) DrawCircleV(P(7.0f, 0.0f), 1.3f, mix(c, WHITE, 0.75f));   // the hot filament
        DrawCircleV(P(6.0f, -0.9f), 0.65f, Fade(WHITE, lit ? 0.85f : 0.45f));   // the glint on the glass
    }
}
// the LIGHTS lever: a chrome bat switch on a small plate, up = on
void lightsLever(const char* key, Vector2 c) {
    bool& on = lightsOn()[key];
    const Rectangle plate{ c.x - 9, c.y - 11, 18, 22 };
    DrawRectangleRounded(Rectangle{ plate.x + 1, plate.y + 1.5f, plate.width, plate.height }, 0.35f, 6, rgb(0, 0, 0, 110));
    DrawRectangleRounded(plate, 0.35f, 6, rgb(70, 70, 76));
    DrawRectangleRounded(Rectangle{ plate.x + 1.5f, plate.y + 1.5f, plate.width - 3, plate.height - 3 }, 0.35f, 6, rgb(118, 118, 126));
    DrawCircleGradient(c, 4.6f, rgb(225, 225, 232), rgb(96, 96, 104));   // the nut
    DrawRing(c, 3.2f, 4.6f, 0, 360, 24, rgb(70, 70, 78));
    const Vector2 tip{ c.x, c.y + (on ? -13.0f : 13.0f) };              // the bat, tapering out to a rounded end
    DrawLineEx(c, tip, 3.4f, rgb(170, 170, 178)); DrawLineEx(c, Vector2{ (c.x + tip.x) * 0.5f - 0.6f, (c.y + tip.y) * 0.5f }, 1.2f, rgb(240, 240, 246));
    DrawCircleGradient(tip, 3.0f, rgb(250, 250, 255), rgb(140, 140, 150));
    if (on) DrawCircleGradient(Vector2{ c.x + 13, c.y - 6 }, 5.0f, Color{ 255, 190, 80, 160 }, Color{ 255, 190, 80, 0 });
    DrawCircleV(Vector2{ c.x + 13, c.y - 6 }, 2.0f, on ? warmGlow(0, GetTime()) : rgb(60, 44, 30));   // a little pilot bulb
    text("LIGHTS", c.x, c.y + 13, 7, rgb(30, 30, 30, 200));
    const Rectangle hb{ c.x - 10, c.y - 16, 20, 32 };
    if (hit(hb)) { gUiHot = true; if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { on = !on; saveLights(); } }
}

#include "FxUiDrums.inl"
void drawPedal(const Unit& u, Rectangle r, Color body, bool tuner = false, const char* patternKey = nullptr) {
    if (patternKey && !std::strcmp(patternKey, "drums")) { drawDrumPedal(u, r, body); return; }   // its own face: a screen, buttons, a kit
    const bool keep3 = gStyle3D; gStyle3D = true;   // the pedals use the 3D controls too
    struct Restore { bool v; ~Restore() { gStyle3D = v; } } restore{ keep3 };
    // enclosure
    DrawRectangleRounded(Rectangle{ r.x + 3, r.y + 5, r.width, r.height }, 0.08f, 8, rgb(0, 0, 0, 120));
    DrawRectangleRounded(r, 0.08f, 8, body);
    if (patternKey) {   // the pedal's own fractal, under the knobs: dark on a light body, light on a dark one
        const Texture2D t = pedalPattern(patternKey);
        const int lum = (body.r * 299 + body.g * 587 + body.b * 114) / 1000;
        const Color tint = !std::strcmp(patternKey, "rain") ? Color{ 110, 175, 255, 190 } : lum < 70 ? Color{ (unsigned char)std::min(255, body.r + 90), (unsigned char)std::min(255, body.g + 90), (unsigned char)std::min(255, body.b + 100), 70 } : Color{ 0, 0, 0, 95 };
        DrawTexturePro(t, Rectangle{ 0, 0, (float)t.width, (float)t.height }, Rectangle{ r.x + 5, r.y + 5, r.width - 10, r.height - 10 }, Vector2{ 0, 0 }, 0.0f, tint);
    }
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
    float knobTop = r.y + 16;
    if (patternKey && !std::strcmp(patternKey, "crooner")) knobTop += 34;   // its Santa hat sits on the top-left corner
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
        {   // (2026-12-15) why it is silent: OUTPUT Mute cuts the sound while the tuner is on (as a hardware tuner pedal does)
            int outIdx = -1; for (int i : u.params) if (std::strcmp(g->params[i].name, "tuner_out") == 0) outIdx = i;
            if (on && outIdx >= 0 && valueOf(outIdx) >= 0.5f) text("MUTED WHILE TUNING  (OUTPUT: Thru plays)", win.x + win.width * 0.5f, win.y + win.height + 4, 10, rgb(230, 170, 70));
        }
        knobTop = win.y + win.height + 22;
    }
    if (patternKey && !std::strcmp(patternKey, "rpm")) {   // RPM: a tachometer, a GAS pedal (held = gas; the G key too) and the LINK levers; VOLUME / TOP stay knobs
        int thr = -1, lk[3] = { -1, -1, -1 }; static const char* const lkKey[3] = { "rpm_drums", "rpm_engine", "rpm_rain" }; static const char* const lkLab[3] = { "DRUMS", "ENGINE", "RAIN" };
        for (size_t q = 0; q < rest.size();) { const char* nm = g->params[rest[q]].name; bool take = false;
            if (!std::strcmp(nm, "rpm_throttle")) { thr = rest[q]; take = true; }
            for (int j = 0; j < 3; ++j) if (!std::strcmp(nm, lkKey[j])) { lk[j] = rest[q]; take = true; }
            if (take) rest.erase(rest.begin() + (std::ptrdiff_t)q); else ++q; }
        // the gauge: a black dial in a chrome ring, 0..7 x1000, red from 6
        const float W = r.width - 16; const Rectangle win{ r.x + 8, knobTop - 6, W, std::min(150.f, W * 0.62f) };
        DrawRectangleRounded(win, 0.10f, 8, rgb(14, 12, 12)); DrawRectangleRoundedLinesEx(win, 0.10f, 8, 2.f, rgb(120, 110, 105));
        const float R = std::min(win.width * 0.30f, win.height * 0.44f); const Vector2 c{ win.x + win.width * 0.36f, win.y + win.height * 0.55f };
        DrawCircleV(c, R + 6, rgb(180, 180, 186)); DrawCircleV(c, R + 3, rgb(70, 70, 76)); DrawCircleV(c, R + 1, rgb(18, 18, 20));
        const auto ang = [](float v) { return (135.f + 270.f * v / 7000.f) * DEG2RAD; };
        DrawRing(c, R * 0.86f, R * 0.96f, 135.f + 270.f * 6.f / 7.f, 405.f, 24, rgb(200, 40, 34));
        for (int k = 0; k <= 70; ++k) { const float a = ang(k * 100.f), L = k % 10 == 0 ? 0.78f : k % 5 == 0 ? 0.84f : 0.90f; const Color tc = k >= 60 ? rgb(240, 80, 70) : rgb(225, 220, 210);
            DrawLineEx(Vector2{ c.x + std::cos(a) * R * L, c.y + std::sin(a) * R * L }, Vector2{ c.x + std::cos(a) * R * 0.97f, c.y + std::sin(a) * R * 0.97f }, k % 10 == 0 ? 2.f : 1.f, tc);
            if (k % 10 == 0) { char t[4]; std::snprintf(t, sizeof t, "%d", k / 10); text(t, c.x + std::cos(a) * R * 0.62f, c.y + std::sin(a) * R * 0.62f - 6, 11, tc); } }
        text("x1000 r/min", c.x, c.y + R * 0.28f, 8, rgb(150, 145, 140));
        const float rv = std::clamp(g->rpmShow, 0.f, 7000.f), na = ang(rv);
        DrawLineEx(Vector2{ c.x - std::cos(na) * R * 0.15f, c.y - std::sin(na) * R * 0.15f }, Vector2{ c.x + std::cos(na) * R * 0.92f, c.y + std::sin(na) * R * 0.92f }, 3.f, rgb(255, 110, 30));
        DrawCircleV(c, R * 0.12f, rgb(60, 60, 64)); DrawCircleV(c, R * 0.07f, rgb(200, 200, 205));
        {   // the readout: revs and the speed it sends
            const Rectangle lcd{ c.x - R * 0.48f, c.y + R * 0.46f, R * 0.96f, 18 };
            DrawRectangleRec(lcd, rgb(40, 8, 6)); char t[32]; std::snprintf(t, sizeof t, "%4.0f  x%.2f", rv, g->rpmNow); text(t, lcd.x + lcd.width * 0.5f, lcd.y + 3, 10, rgb(255, 140, 70)); }
        if (thr >= 0) {   // the GAS pedal: a ribbed plate that sinks while held
            const bool now = valueOf(thr) >= 0.5f;
            ctlMark(thr, 'b', Vector2{ win.x + win.width * 0.825f, win.y + win.height * 0.5f }, win.width * 0.14f);
            const Rectangle pad{ win.x + win.width * 0.70f, win.y + 12, win.width * 0.25f, win.height - 24 };
            const bool hot = hit(pad), held = (hot && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) || (!gNoInput && IsKeyDown(KEY_G)); if (hot) gUiHot = true;
            const float sink = (held || now) ? 4.f : 0.f; const Rectangle pp{ pad.x + sink * 0.5f, pad.y + sink, pad.width - sink, pad.height - sink };
            DrawRectangleRounded(Rectangle{ pad.x + 2, pad.y + 4, pad.width, pad.height }, 0.25f, 6, rgb(0, 0, 0, 140));
            DrawRectangleRounded(pp, 0.25f, 6, (held || now) ? rgb(150, 150, 156) : rgb(190, 190, 196));
            for (float y = pp.y + 10; y < pp.y + pp.height - 8; y += 7) DrawRectangle((int)(pp.x + 6), (int)y, (int)(pp.width - 12), 3, rgb(90, 90, 96));
            text("GAS", pp.x + pp.width * 0.5f, pp.y + pp.height + 2 - 14, 9, (held || now) ? rgb(255, 120, 40) : rgb(40, 40, 44));
            static bool mine = false;
            if (held && !now) { send(thr, 1.0f); mine = true; } else if (!held && now && mine) { send(thr, 0.0f); mine = false; }   // (a value from automation / MIDI is left alone)
        }
        knobTop = win.y + win.height + 10;
        {   // LINK: which pedals the revs drive (each glues itself next to RPM on the board)
            text("LINK", r.x + r.width * 0.5f, knobTop, 9, rgb(240, 210, 200)); knobTop += 13;
            const float bw = (W - 16) / 3.f;
            for (int j = 0; j < 3; ++j) { if (lk[j] < 0) continue;
                const Rectangle bt{ r.x + 8 + j * (bw + 8), knobTop, bw, 24 }; ctlMark(lk[j], 'b', Vector2{ bt.x + bt.width * 0.5f, bt.y + 12 }, bw * 0.5f); const bool on2 = valueOf(lk[j]) >= 0.5f, hot = hit(bt); if (hot) gUiHot = true;
                DrawRectangleRounded(bt, 0.3f, 6, on2 ? rgb(60, 20, 18) : rgb(34, 30, 30)); DrawRectangleRoundedLinesEx(bt, 0.3f, 6, 1.f, hot ? rgb(255, 200, 160) : rgb(120, 90, 84));
                DrawCircleV(Vector2{ bt.x + 10, bt.y + 12 }, 4, on2 ? rgb(255, 70, 40) : rgb(70, 30, 26));
                text(lkLab[j], bt.x + bt.width * 0.5f + 5, bt.y + 6, 10, on2 ? rgb(255, 225, 210) : rgb(150, 130, 126));
                if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) send(lk[j], on2 ? 0.f : 1.f); }
            knobTop += 34;
        }
        {   // (2026-12-15) why it is silent: RPM makes no sound of its own, it sets the speed of the pedals it is LINKed to
            static const char* const swKey[3] = { "drums_bypass", "engine_bypass", "rain_bypass" };
            bool heard = false, linkedOff = false;
            for (int j = 0; j < 3; ++j) if (lk[j] >= 0 && valueOf(lk[j]) >= 0.5f) { const int sw = findParam(swKey[j]); if (sw >= 0 && valueOf(sw) >= 0.5f) heard = true; else linkedOff = true; }
            const bool small = gPedalPitch <= 62.f;   // on the board (drawn full size, then scaled down small): the short form
            const char* why = !on ? nullptr : !heard ? (linkedOff ? (small ? "LINK OFF" : "SILENT: SWITCH THE LINKED PEDAL ON") : (small ? "NO LINK" : "SILENT: RPM DRIVES DRUMS / ENGINE / RAIN: LINK ONE"))
                            : g->rpmFoot < 0.5f ? (small ? "GAS: HOLD" : "NO FOOT SWITCH FOUND: HOLD GAS (OR G)") : nullptr;
            if (why) { text(why, r.x + r.width * 0.5f, knobTop - 6, 9, rgb(230, 170, 70)); knobTop += 8; }
        }
    }
    if (patternKey && !std::strcmp(patternKey, "loop")) {   // (2026-12-15) the looper says what it is doing, and why it is silent
        const int st = (int)std::lround(g->loopState), mi = findParam("loop_mode"), md = mi >= 0 ? (int)std::lround(valueOf(mi)) : 0;
        const float L = g->loopLen, P = g->loopPos; const bool empty = L <= 0.0f, small = gPedalPitch <= 62.f; char t[64];   // small: on the board (not opened large), the short form
        if (!on) std::snprintf(t, sizeof t, "off");
        else if (st == 1) std::snprintf(t, sizeof t, small ? "REC %.1f s" : "REC  %.1f s  (up to 12 s)", P);
        else if ((md == 2 || md == 3) && empty) std::snprintf(t, sizeof t, "%s", small ? "NO LOOP" : "SILENT: NOTHING RECORDED (MODE Rec first)");
        else if (st >= 2 && small) std::snprintf(t, sizeof t, "%s %.1f", st == 3 ? "DUB" : "PLAY", P);
        else if (st >= 2) std::snprintf(t, sizeof t, "%s  %.1f / %.1f s", st == 3 ? "DUB" : "PLAY", P, L);
        else if (empty) std::snprintf(t, sizeof t, "%s", small ? "EMPTY" : "EMPTY: MODE Rec records a loop");
        else std::snprintf(t, sizeof t, small ? "STOP %.1f s" : "STOPPED  (loop %.1f s)", L);
        text(t, r.x + r.width * 0.5f, knobTop, 10, on && (md == 2 || md == 3) && empty ? rgb(230, 170, 70) : st == 1 ? rgb(255, 90, 80) : rgb(200, 210, 220));
        knobTop += 16;
    }
    // knobs: laid out from the room the pedal has. Few controls get two a row (or one) and grow; the size is the largest that fits both
    // the width (the scale's ticks reach r + 10) and the height (ticks above, the name below: 2r + 38 a row), so every pedal looks
    // balanced; the block is centred, with a calm gap between rows, and what is left stays for the pedal's art.
    const int nC = (int)rest.size();
    // sections: some pedals group their rows under printed headings (the rain: RAIN, THUNDER, VOLUME), each with its own row width
    struct Sec { const char* name; int count, perRow; };
    std::vector<Sec> secs;
    if (patternKey && !std::strcmp(patternKey, "rain") && nC == 14) secs = { { "RAIN", 8, 4 }, { "THUNDER", 3, 3 }, { "VOLUME", 3, 3 } };
    if (!secs.empty()) {
        const float head = 13.f;
        const float avail2 = (r.y + r.height - 70.f) - knobTop - head * (float)secs.size();
        int rowsT = 0; for (const Sec& sc : secs) rowsT += (sc.count + sc.perRow - 1) / sc.perRow;
        float kr2 = 21.f; for (const Sec& sc : secs) kr2 = std::min(kr2, (r.width - 12) / sc.perRow * 0.5f - 11.f);
        kr2 = std::clamp(std::min(kr2, (avail2 / rowsT - 40.f) * 0.5f), 9.f, 21.f);
        const float rowH2 = 2 * kr2 + 36.f, gap2 = std::clamp((avail2 - rowH2 * rowsT) / (float)(rowsT + secs.size()), 0.f, 10.f);
        const Color ink = mix(body, BLACK, 0.78f), inkL = mix(body, WHITE, 0.75f);
        float y = knobTop + gap2 * 0.5f; int k = 0;
        for (const Sec& sc : secs) {
            // the heading: a thin rule with the section's name in it
            const float tw = (float)MeasureText(sc.name, 10);
            DrawLineEx(Vector2{ r.x + 10, y + 6 }, Vector2{ r.x + r.width * 0.5f - tw * 0.5f - 6, y + 6 }, 1.f, Fade(inkL, 0.6f));
            DrawLineEx(Vector2{ r.x + r.width * 0.5f + tw * 0.5f + 6, y + 6 }, Vector2{ r.x + r.width - 10, y + 6 }, 1.f, Fade(inkL, 0.6f));
            text(sc.name, r.x + r.width * 0.5f, y, 10, inkL); (void)ink;
            y += head;
            const float cell2 = (r.width - 12) / sc.perRow;
            gLabelW = cell2 - 4.f;
            for (int j = 0; j < sc.count && k < nC; ++j, ++k) {
                const int row = j / sc.perRow, col = j % sc.perRow, inRow = std::min(sc.perRow, sc.count - row * sc.perRow);
                const Vector2 c{ r.x + (r.width - cell2 * inRow) * 0.5f + cell2 * (col + 0.5f), y + kr2 + 10.f + row * (rowH2 + gap2) };
                knob(rest[(size_t)k], c, kr2, body, false);
            }
            y += ((sc.count + sc.perRow - 1) / sc.perRow) * (rowH2 + gap2) + gap2 * 0.3f;
        }
        gLabelW = 0.f;
    }
    const float avail = (r.y + r.height - 70.f) - knobTop;            // down to the name plate
    const auto sizeFor = [&](int pr) {   // the largest knob that fits pr a row
        const int rows = (nC + pr - 1) / pr; const float cl = (r.width - 12) / pr;
        return std::clamp(std::min({ cl * 0.5f - 11.f, (avail / std::max(1, rows) - 46.f) * 0.5f, 21.f }), 10.f, 21.f); };
    int perRow = nC <= 2 ? std::max(1, nC) : 3;
    if (nC >= 4 && sizeFor(2) > sizeFor(3) + 1.5f) perRow = 2;          // two a row when that makes them clearly bigger
    const int nRows = (nC + perRow - 1) / perRow;
    const float cell = (r.width - 12) / perRow;
    const float kr = sizeFor(perRow);
    const float rowH = 2 * kr + 38.f;
    const float gap = std::clamp((avail - rowH * nRows) / (nRows + 1), 4.f, gPedalPitch > 62.f ? 22.f : 12.f);
    // Too many controls to fit at a readable size (the ENGINE: 20+)? Lay them out at FULL size (as the opened view does) and draw that
    // whole block shrunk to fit -- knobs, ticks, labels and selectors all scale together, nothing is hidden, and every control still
    // works (the mouse goes through the same shrinking camera). Opened large, the pedal is at full size again.
    const bool shrink = secs.empty() && rowH * nRows > avail + 1.f;
    if (shrink) {
        const float cw = 86.f, rh = 82.f;
        int pr = 3; float sc = 0.f;
        for (int t = 3; t <= 5; ++t) { const int rows = (nC + t - 1) / t; const float s2 = std::min({ (r.width - 12) / (t * cw), avail / (rows * rh), 1.f }); if (s2 > sc + 0.01f) { sc = s2; pr = t; } }
        const int rows = (nC + pr - 1) / pr; const float bw = pr * cw, bh = rows * rh;
        const Vector2 org{ r.x + (r.width - bw * sc) * 0.5f, knobTop + (avail - bh * sc) * 0.5f };
        Camera2D zc = gCam; zc.target = Vector2{ 0, 0 }; zc.offset = GetWorldToScreen2D(org, gCam); zc.zoom = gCam.zoom * sc;
        EndMode2D(); BeginMode2D(zc);
        const Vector2 keepMouse = gMouse; const Camera2D keepCam = gCam;
        gMouse = GetScreenToWorld2D(uiMouse(), zc); gCam = zc;
        gLabelW = cw - 4.f;
        for (int k = 0; k < nC; ++k) {
            const int row = k / pr, col = k % pr, inRow = std::min(pr, nC - row * pr);
            const Vector2 c{ (bw - cw * inRow) * 0.5f + cw * (col + 0.5f), row * rh + 31.f };
            const fxui::Param& p = g->params[rest[(size_t)k]];
            if (p.kind == (uint8_t)fxui::Kind::Selector) { gCompactSel = true; selector(rest[(size_t)k], c, 19.f, body); gCompactSel = false; }
            else knob(rest[(size_t)k], c, 21.f, body, false);
        }
        gMouse = keepMouse; gCam = keepCam;
        EndMode2D(); BeginMode2D(gCam);
    }
    gLabelW = cell - 4.f;
    for (int k = 0; k < (secs.empty() && !shrink ? nC : 0); ++k) {
        const int row = k / perRow, col = k % perRow;
        const int inRow = std::min(perRow, nC - row * perRow);
        const float rowW = cell * inRow;
        const Vector2 c{ r.x + (r.width - rowW) * 0.5f + cell * (col + 0.5f), knobTop + gap * 0.6f + kr + 10.f + row * (rowH + gap) };
        const fxui::Param& p = g->params[rest[(size_t)k]];
        if (p.kind == (uint8_t)fxui::Kind::Selector) { gCompactSel = true; selector(rest[(size_t)k], c, kr * 0.9f, body); gCompactSel = false; }
        else knob(rest[(size_t)k], c, kr, body, false);
    }
    gLabelW = 0.f;
    // name plate, LED, footswitch
    drawPedalFace(patternKey, title, Rectangle{ r.x + 8, r.y + r.height - 66, r.width - 16, 28 }, body);   // its name, printed as a real pedal's is
    const Vector2 led{ r.x + r.width * 0.5f - 26, r.y + r.height - 20 };
    if (on) DrawCircleGradient(Vector2{ led.x, led.y }, 11, rgb(255, 30, 20, 120), rgb(255, 0, 0, 0));
    DrawCircleV(led, 4.f, on ? rgb(255, 50, 30) : rgb(70, 10, 10));
    const Vector2 fs{ r.x + r.width * 0.5f + 6, r.y + r.height - 20 };
    ctlMark(toggle >= 0 ? toggle : (isOd ? u.params[0] : -1), 'f', fs, 13.f);
    stompSwitch(fs, 1.f, body, hitCircle(fs, 13), hitCircle(fs, 13) && IsMouseButtonDown(MOUSE_BUTTON_LEFT));
    if (hitCircle(fs, 13) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (toggle >= 0) send(toggle, on ? 0.f : 1.f);
        else if (isOd) send(u.params[0], on ? 0.f : 1.f);
    }
    if (hitCircle(fs, 13)) gHot = toggle >= 0 ? toggle : (isOd ? u.params[0] : -1);
    if (isXmasKey(patternKey)) { drawLights(patternKey, r); lightsLever(patternKey, Vector2{ r.x + 22, r.y + r.height - 20 }); }
    drawDecor(patternKey, r);   // the Christmas ones dress up
}

// ── Presets: the settings panel ─────────────────────────────────────────────
bool gPresetsOpen = std::getenv("LEPP_FXUI_PRESETS") != nullptr;   // tests can open it
char gPresetName[48] = "";
bool gSideButtons = false;                      // the amp: PRESETS and GUIDE live in the pedal menu, not along the top
Rectangle gPresetRect{ 0, 0, 0, 0 };            // where the presets panel is (what is under it takes no clicks)
void drawPresets(float W, float Hh) {
    const Rectangle btn{ W - 330, 4, 160, 26 };
    if (!gSideButtons && pillButton(btn, gPresetsOpen ? "CLOSE SETTINGS" : "SETTINGS", gPresetsOpen, rgb(120, 200, 255))) gPresetsOpen = !gPresetsOpen;
    {   // FREEZE: lock everything as it is now; remembered after a restart
        const Rectangle fb{ btn.x - 128, btn.y, 120, btn.height };
        if (pillButton(fb, g->frozen ? "FROZEN" : "FREEZE", g->frozen != 0, rgb(130, 190, 255))) pushCmd(fxui::AmpFreeze, 0, g->frozen ? 0 : 1);
        if (g->chainCount > 0) {   // ECO / HQ: every pedal at the rate it needs, or at half of it (and the amp at half its oversampling): for a laptop, or many instances
            const Rectangle qb{ fb.x - 128, fb.y, 120, fb.height };
            if (pillButton(qb, g->quality ? "ECO" : "HQ", g->quality != 0, rgb(120, 220, 140))) pushCmd(fxui::AmpQuality, 0, g->quality ? 0 : 1);
            if (hit(qb)) { const char* tip = g->quality ? "ECO: pedals at half the rate they need, the amp at half its oversampling. Click for HQ." : "HQ: every pedal at the rate it needs. Click for ECO (about half the CPU)."; text(tip, qb.x + qb.width, qb.y + 32, 12, rgb(220, 220, 228), 1); }
        }
        if (g->frozen) {   // a padlock on the button
            DrawRectangleRounded(Rectangle{ fb.x + 10, fb.y + 11, 12, 9 }, 0.2f, 4, rgb(20, 30, 50));
            DrawRing(Vector2{ fb.x + 16, fb.y + 11 }, 3.0f, 4.6f, 180, 360, 12, rgb(20, 30, 50));
        }
    }
    if (!gPresetsOpen) return;
    const Rectangle p = gSideButtons ? Rectangle{ 312, 16, 540, std::min(520.f, Hh - 46.f) } : Rectangle{ W - 560, 36, 540, std::min(520.f, Hh - 46.f) };
    gPresetRect = p;
    if (gSideButtons) { const bool was = gNoInput; gNoInput = false;
        if (pillButton(Rectangle{ p.x + p.width - 398, p.y + 12, 120, 28 }, "CLOSE", false, rgb(230, 90, 80))) gPresetsOpen = false;
        if (IsKeyPressed(KEY_ESCAPE)) gPresetsOpen = false;
        gNoInput = was; }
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
    // (22) the list scrolls (the wheel) through ALL the presets; the engine sends the window of names around what is shown
    static int top = 0; static int asked = -1;
    const int rows = std::max(1, (int)((p.y + p.height - 70 - y) / 34));
    if (hit(p)) { const float wh = GetMouseWheelMove(); if (wh > 0) --top; else if (wh < 0) ++top; }
    top = std::clamp(top, 0, std::max(0, g->ampPresetCount - rows));
    {   const int want = std::clamp(top - fxui::kPage / 4, 0, std::max(0, g->ampPresetCount - fxui::kPage));
        if ((top < g->presetOffset || top + rows > g->presetOffset + fxui::kPage) && asked != want) { asked = want; pushCmd(fxui::AmpListPage, 4, want); } }
    for (int k = top; k < g->ampPresetCount && k < top + rows; ++k, y += 34) {
        const Rectangle row{ p.x + 14, y, p.width - 28, 30 };
        if (hit(row)) DrawRectangleRounded(row, 0.2f, 6, rgb(38, 40, 46));
        const int w = k - g->presetOffset; const char* nm = w >= 0 && w < fxui::kPage ? g->presetList[w] : "...";
        slideText(nm, row.x + 8, row.y + 7, 15, rgb(225, 225, 230), row.width - 210);
        if (pillButton(Rectangle{ row.x + row.width - 190, row.y + 2, 90, 26 }, "LOAD", false, rgb(120, 200, 255))) pushCmd(fxui::AmpPresetLoad, k);
        if (pillButton(Rectangle{ row.x + row.width - 94, row.y + 2, 90, 26 }, "DELETE", false, rgb(230, 90, 80))) pushCmd(fxui::AmpPresetDelete, k);
    }
    text(g->presetStatus, p.x + 20, p.y + p.height - 54, 13, rgb(140, 220, 160), -1);
    text(g->presetDir, p.x + 20, p.y + p.height - 30, 11, rgb(110, 112, 120), -1);
}

#include "FxUiGuide.inl"
#include "FxUiHelp.inl"
// the help line of the control the mouse rests on (0.35 s), in a box beside it, over everything
void drawHelp(float W, float H) {
    static int last = -1; static double since = 0.0;
    int i = gHot;
    if (const char* e = std::getenv("LEPP_FXUI_HELP")) { i = findParam(e); if (i >= 0) { last = i; since = -10.0; gMouse = Vector2{ W * 0.3f, H * 0.12f }; } }   // test hook (screenshots)
    if (i != last) { last = i; since = GetTime(); }
    if (i < 0 || i >= g->paramCount || GetTime() - since < 0.35 || IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return;
    const char* t = helpFor(g->params[i].name); if (!t) return;
    const float fs = std::max(14.f, 13.f / std::max(0.2f, gCam.zoom) * 0.75f), maxW = 420.f; std::vector<std::string> lines; std::string cur, word; const std::string all = t;
    const auto width = [&](const std::string& q) { return MeasureTextEx(gFont, q.c_str(), fs, fs * 0.06f).x; };
    for (size_t k = 0; k <= all.size(); ++k) { const char ch = k < all.size() ? all[k] : ' ';
        if (ch == ' ') { const std::string tryL = cur.empty() ? word : cur + " " + word; if (width(tryL) > maxW && !cur.empty()) { lines.push_back(cur); cur = word; } else cur = tryL; word.clear(); } else word += ch; }
    if (!cur.empty()) lines.push_back(cur);
    float w = 0; for (const auto& l : lines) w = std::max(w, width(l));
    const float lh = fs * 1.25f, bw = w + 24, bh = lh * lines.size() + 16;
    float x = gMouse.x + 18, y = gMouse.y + 22; if (x + bw > W - 8) x = gMouse.x - 18 - bw; if (y + bh > H - 8) y = gMouse.y - 12 - bh;
    DrawRectangleRounded(Rectangle{ x + 3, y + 4, bw, bh }, 0.12f, 6, rgb(0, 0, 0, 140));
    DrawRectangleRounded(Rectangle{ x, y, bw, bh }, 0.12f, 6, rgb(24, 26, 32, 245)); DrawRectangleRoundedLinesEx(Rectangle{ x, y, bw, bh }, 0.12f, 6, 1.5f, rgb(255, 200, 90));
    for (size_t k = 0; k < lines.size(); ++k) text(lines[k].c_str(), x + 12, y + 8 + lh * k, fs, k == 0 ? rgb(255, 225, 160) : rgb(230, 230, 236), -1);
}

// ── The rate unit: a vintage digital box at the top right ─────────────────────
// Left screen: the control panel. IN / OUT (the module's rate, the last block), then every pedal that is ON with the rate it
// runs at (its own default, or the player's choice), and RESET TO DEFAULTS. Right screen: the chain as a circuit; each chip is
// coloured by what its rate costs in converters (grey: nothing happens, green: free or shared, yellow: a converter each side,
// red: converters that a reorder or a WRAP would remove). Buttons: < > change the rate, ^ v move, ENTER applies, CANCEL undoes.
// LIVE: ENTER applies a rate and the pedal is remade at it between blocks. A fresh amp starts every pedal at its default (AUTO);
// the rates are kept with a project, and stored and recalled as presets on TONE PRESETS (its SR tab).
const char* shortKey(const char* k) {
    static const std::pair<const char*, const char*> n[] = { { "comp", "COMP" }, { "wah", "WAH" }, { "od", "OD" }, { "fuzz", "FUZZ" }, { "oct", "OCT" }, { "amp", "AMP" },
        { "mod", "MOD" }, { "delay", "DELAY" }, { "reverb", "REVRB" }, { "ngate", "GATE" }, { "cboost", "BOOST" }, { "tuner", "TUNER" }, { "vol", "VOL" },
        { "whammy", "PITCH" }, { "harm", "HARMO" }, { "envf", "ENVF" }, { "vibe", "VIBE" }, { "rotary", "ROTRY" }, { "ring", "RING" }, { "crush", "CRUSH" },
        { "tape", "TAPE" }, { "shim", "SHIM" }, { "acou", "ACOU" }, { "talk", "TALK" }, { "sinh", "SINH" }, { "dop", "DOPPL" }, { "fold", "FOLD" },
        { "cheb", "HARMC" }, { "under", "UNDER" }, { "bells", "BELLS" }, { "sleigh", "SLEIGH" }, { "crooner", "CROON" }, { "snow", "SNOW" }, { "frost", "FROST" }, { "engine", "ENGIN" }, { "rpm", "RPM" }, { "rain", "REGEN" }, { "zpl", "ZPLN" }, { "lor", "LORNZ" }, { "gli", "GLTCH" }, { "grn", "GRAIN" }, { "spc", "SPCTR" },
        { "string", "STRNG" }, { "cor", "CORPT" }, { "htr", "HTREM" }, { "swl", "SWELL" }, { "revdly", "REVDL" }, { "drop", "DROP" }, { "dist", "DIST" },
        { "chorus", "CHORS" }, { "fshift", "FSHFT" }, { "tzf", "TZF" }, { "ladder", "LADDR" }, { "box", "ROOM" }, { "apan", "APAN" }, { "loop", "LOOP" },
        { "bbd", "BBD" }, { "opto", "OPTO" }, { "ph90", "PHASE" }, { "drums", "DRUMS" } };
    for (const auto& e : n) if (std::strcmp(k, e.first) == 0) return e.second;
    return k;
}
void rateText(char* b, size_t n, int hz) {   // 44.1k, 192k
    if (hz % 1000 == 0) std::snprintf(b, n, "%dk", hz / 1000); else std::snprintf(b, n, "%.1fk", hz / 1000.0);
}
void drawRateUnit(Rectangle u) {
    static int sel = 0, top = 0;
    static int pend[fxui::kMaxChain] = {}; static bool pendSet[fxui::kMaxChain] = {};
    static const int options[] = { 0, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000, 384000 };
    const int host = g->srHost > 0 ? g->srHost : (int)std::lround(g->sampleRate);
    // the pedals that are ON, in chain order (the tuner only listens)
    // GEN: the page of the pedals that MAKE sound (drums, engine): they calculate at their own rate whatever comes in, and are filtered
    // down to the host's rate on the way out. The page shows both and sets the first (the second is always the host's).
    static bool genPage = std::getenv("LEPP_FXUI_GENPAGE") != nullptr;   // test hook (screenshots)
    const auto isGen = [](const char* k) { return std::strcmp(k, "drums") == 0 || std::strcmp(k, "engine") == 0 || std::strcmp(k, "rain") == 0; };
    std::vector<int> act;
    for (int k = 0; k < g->chainCount && k < fxui::kMaxChain; ++k) {
        if (genPage) { if (isGen(g->chainKey[k])) act.push_back(k); continue; }
        if (g->srOn[k] && std::strcmp(g->chainKey[k], "tuner") != 0) act.push_back(k);
    }
    // the CABINET (-1): runs after the amp at its own rate (the host's, or 2x / 4x of it), when it is on
    static int cabPend = 0; static bool cabPendSet = false;
    {   const int ci = findParam("cab_on"); const bool cabOn = ci >= 0 && g->params[ci].value > 0.5f;
        if (cabOn && !genPage) { size_t at = act.size(); for (size_t q = 0; q < act.size(); ++q) if (std::strcmp(g->chainKey[act[q]], "amp") == 0) at = q + 1; act.insert(act.begin() + (std::ptrdiff_t)at, -1); } }
    const int rows = (int)act.size() + 1;   // + RESET TO DEFAULTS
    sel = std::clamp(sel, 0, rows - 1);
    const auto rateOf = [&](int k) { if (k < 0) return cabPendSet ? (cabPend > 0 ? cabPend : host) : (g->srCabUser > 0 ? g->srCabNow : host);
                                     return pendSet[k] ? (pend[k] > 0 ? pend[k] : g->srOwn[k]) : (g->srUser[k] > 0 ? g->srUser[k] : g->srOwn[k]); };

    // ── the body: warm grey plastic, a bevel, the name ──
    DrawRectangleRounded(Rectangle{ u.x + 5, u.y + 8, u.width, u.height }, 0.05f, 8, rgb(0, 0, 0, 150));
    DrawRectangleRounded(u, 0.05f, 8, rgb(196, 194, 184));
    DrawRectangleRoundedLinesEx(u, 0.05f, 8, 2.f, rgb(120, 118, 110));
    DrawRectangleRounded(Rectangle{ u.x + 4, u.y + 4, u.width - 8, 6 }, 0.5f, 4, rgb(225, 223, 214));
    text("LEPP", u.x + 18, u.y + 12, 16, rgb(46, 46, 110), -1);
    text(genPage ? "GENERATORS" : "RATE ROUTER", u.x + 70, u.y + 15, 12, rgb(70, 70, 120), -1);
    {   const Rectangle gb{ u.x + 160, u.y + 12, 40, 16 }; const bool hot = hit(gb); if (hot) gUiHot = true;
        DrawRectangleRounded(gb, 0.4f, 4, genPage ? rgb(200, 90, 60) : hot ? rgb(150, 150, 160) : rgb(120, 120, 130));
        text("GEN", gb.x + gb.width * 0.5f, gb.y + 1, 11, rgb(20, 20, 30));
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { genPage = !genPage; sel = 0; top = 0; } }
    DrawRectangleRounded(Rectangle{ u.x + u.width - 64, u.y + 12, 46, 16 }, 0.4f, 4, rgb(90, 190, 100));
    text("LIVE", u.x + u.width - 41, u.y + 13, 11, rgb(16, 50, 20));
    {   // AUTO: every pedal at the rate it prefers (a constant of the pedal: right for anyone who never opens this). CUSTOM: the player chose some.
        int custom = g->srCabUser > 0 ? 1 : 0; for (int k = 0; k < g->chainCount && k < fxui::kMaxChain; ++k) if (g->srUser[k] > 0) ++custom;
        const Rectangle bd{ u.x + u.width - 150, u.y + 12, 80, 16 };
        DrawRectangleRounded(bd, 0.4f, 4, custom ? rgb(230, 170, 60) : rgb(90, 190, 100));
        char t[24]; if (custom) std::snprintf(t, sizeof t, "CUSTOM %d", custom); else std::snprintf(t, sizeof t, "AUTO");
        text(t, bd.x + bd.width * 0.5f, bd.y + 1, 11, rgb(30, 30, 20));
    }

    // ── the screen bezel and its two LCDs ──
    const Rectangle bez{ u.x + 12, u.y + 38, u.width - 24, 250 };
    DrawRectangleRounded(bez, 0.06f, 8, rgb(72, 74, 90));
    DrawCircleV(Vector2{ bez.x + 12, bez.y + 12 }, 3.5f, host > 0 ? rgb(230, 40, 40) : rgb(80, 30, 30));   // the battery LED
    const Color lcd = rgb(156, 174, 98), ink = rgb(30, 48, 26), mid = rgb(76, 98, 52), faint = rgb(118, 140, 76);
    const Rectangle L{ bez.x + 10, bez.y + 22, (bez.width - 28) * 0.5f, bez.height - 32 };
    const Rectangle R{ L.x + L.width + 8, L.y, L.width, L.height };
    DrawRectangleRec(L, lcd); DrawRectangleRec(R, lcd);
    DrawRectangleLinesEx(L, 1, rgb(50, 60, 40)); DrawRectangleLinesEx(R, 1, rgb(50, 60, 40));
    text("CONTROL", L.x + L.width * 0.5f, bez.y + 6, 10, rgb(200, 200, 210));
    text("CIRCUIT", R.x + R.width * 0.5f, bez.y + 6, 10, rgb(200, 200, 210));

    // left: IN / OUT, the list, reset
    char a[32], b2[32], line[96];
    rateText(a, sizeof a, host);
    std::snprintf(line, sizeof line, "IN  %s  blk %d", a, g->srBlock); text(line, L.x + 6, L.y + 4, 13, ink, -1);
    std::snprintf(line, sizeof line, "OUT %s", a); text(line, L.x + 6, L.y + 18, 13, ink, -1);   // the module always gives the host its own rate back
    const bool mismatch = false;   // OUT is the host's rate: it can only differ once an OUT override exists
    text(mismatch ? "! OUT differs" : "= IN ok", L.x + L.width - 6, L.y + 18, 10, mismatch ? rgb(150, 30, 20) : mid, 1);
    // the TEST's answer: the chain's delay, measured once (the sound in is paused for 0.75 s, the output muted)
    if (g->srTestState == 2) std::snprintf(line, sizeof line, "LAT  testing...");
    else if (g->srTestRuns == 0) std::snprintf(line, sizeof line, "LAT  press TEST");
    else if (g->srTestLag < 0) std::snprintf(line, sizeof line, "LAT  no signal out");
    else std::snprintf(line, sizeof line, "LAT  %d smp  %.2f ms", g->srTestLag, g->srTestMs);
    text(line, L.x + 6, L.y + 32, 11, g->srTestState == 2 ? rgb(150, 30, 20) : ink, -1);
    text(g->quality == 1 ? "ECO x0.5" : "HQ x1", L.x + L.width - 6, L.y + 32, 10, mid, 1);   // HQ: each pedal at the rate it prefers; ECO: half of it
    DrawLine((int)L.x + 4, (int)(L.y + 46), (int)(L.x + L.width - 4), (int)(L.y + 46), mid);
    const float rowH = 16.f; const int vis = std::max(1, (int)((L.height - 52) / rowH));
    if (sel < top) top = sel; if (sel >= top + vis) top = sel - vis + 1;
    for (int r = top; r < std::min(rows, top + vis); ++r) {
        const float y = L.y + 50 + (r - top) * rowH;
        const bool on = r == sel;
        if (on) DrawRectangleRec(Rectangle{ L.x + 2, y - 1, L.width - 4, rowH }, ink);
        const Color c = on ? lcd : ink;
        if (r == rows - 1) { text("RESET TO DEFAULTS", L.x + 6, y, 12, on ? lcd : rgb(120, 40, 30), -1); continue; }
        const int k = act[(size_t)r];
        rateText(b2, sizeof b2, rateOf(k));
        const char mark = k < 0 ? (cabPendSet ? '>' : g->srCabUser > 0 ? '*' : ' ') : pendSet[k] ? '>' : (g->srUser[k] > 0 ? '*' : ' ');
        std::snprintf(line, sizeof line, "%-6s", k < 0 ? "CAB" : shortKey(g->chainKey[k])); text(line, L.x + 6, y, 12, c, -1);
        if (genPage) { char o[16]; rateText(o, sizeof o, host); std::snprintf(line, sizeof line, "CALC %c%s > OUT %s", mark, b2, o); text(line, L.x + L.width - 6, y, 11, c, 1); }
        else { std::snprintf(line, sizeof line, "%c%s", mark, b2); text(line, L.x + L.width - 6, y, 12, c, 1); }
    }
    if (rows > vis) { const float h = (L.height - 52) * vis / rows, y0 = L.y + 50 + (L.height - 52) * top / rows; DrawRectangleRec(Rectangle{ L.x + L.width - 3, y0, 2, h }, mid); }

    // right: the circuit as it runs. Each chip is a pedal that is on, at the rate it gets (the rate unit decides, the amp converts).
    // Neighbouring pedals at the same rate share one pair of converters; the amp converts for itself (it counts as the host rate).
    const auto isAmpK = [&](int k) { return k < 0 || std::strcmp(g->chainKey[k], "amp") == 0; };   // the cabinet converts for itself, inside the amp, like the amp
    std::vector<int> eff; for (int k : act) eff.push_back(isAmpK(k) ? host : rateOf(k));
    const int nA = (int)act.size();
    const auto convOf = [&](const std::vector<int>& e, const std::vector<int>& ks) {   // two per run of pedals at a rate other than the host's (never across the amp)
        int c = 0; for (int i = 0; i < (int)e.size(); ++i) { if (e[(size_t)i] == host) continue; const bool start = i == 0 || e[(size_t)i - 1] != e[(size_t)i] || isAmpK(ks[(size_t)i - 1]); if (start) c += 2; } return c; };
    const int conv = convOf(eff, act);
    // the reorders that would save converters: a pedal alone at its rate, and another pedal at the same rate on the same side of the amp
    struct Sol { int from, to, save; std::string text; };
    std::vector<Sol> sols;
    {   int ampAt = -1; for (int i = 0; i < nA; ++i) if (isAmpK(act[(size_t)i])) ampAt = i;
        for (int i = 0; i < nA && sols.size() < 3; ++i) {
            if (eff[(size_t)i] == host) continue;
            for (int j2 = 0; j2 < nA; ++j2) {
                if (std::abs(j2 - i) <= 1 || eff[(size_t)j2] != eff[(size_t)i] || isAmpK(act[(size_t)j2])) continue;
                if (ampAt >= 0 && ((i < ampAt) != (j2 < ampAt))) continue;   // never across the amp: that is a different sound, not a reorder
                std::vector<int> e2 = eff, k2 = act; const int v = e2[(size_t)i], kk = k2[(size_t)i];
                e2.erase(e2.begin() + i); k2.erase(k2.begin() + i); const int at = j2 > i ? j2 : j2 + 1;
                e2.insert(e2.begin() + (j2 > i ? j2 : j2 + 1) - (j2 > i ? 0 : 0), v); k2.insert(k2.begin() + (j2 > i ? j2 : j2 + 1), kk); (void)at;
                const int save = conv - convOf(e2, k2);
                if (save <= 0) continue;
                bool dup = false; for (const Sol& q : sols) dup = dup || (q.from == act[(size_t)i]);
                if (dup) continue;
                char t[64]; std::snprintf(t, sizeof t, "%s NEXT TO %s  -%d", shortKey(g->chainKey[act[(size_t)i]]), shortKey(g->chainKey[act[(size_t)j2]]), save);
                const int to = act[(size_t)j2] > act[(size_t)i] ? act[(size_t)j2] : act[(size_t)j2] + 1;   // chain positions: just after the mate
                sols.push_back({ act[(size_t)i], to, save, t }); break;
            }
        }
    }
    // the chips, fitted to the screen: as many columns as it takes, smaller when there are many
    const float solH = sols.empty() ? 30.f : 34.f + 14.f * (float)sols.size();
    const float areaH = R.height - 22 - solH;
    int cols = 3; float chH = 24, gapY = 34;
    for (cols = 3; cols <= 8; ++cols) { const int rws = (nA + cols - 1) / cols; gapY = std::min(34.f, areaH / std::max(1, rws)); chH = std::min(24.f, gapY - 6.f); if (chH >= 14.f) break; }
    cols = std::min(cols, 8);
    const float cw = (R.width - 12) / cols;
    const auto chipAt = [&](int i) { const int r = i / cols, c0 = i % cols, c = (r % 2) ? cols - 1 - c0 : c0;   // a snake: the wire turns at each end
        return Rectangle{ R.x + 6 + c * cw + 2, R.y + 20 + r * gapY, cw - 4, chH }; };
    text("IN", R.x + 6, R.y + 5, 10, ink, -1);
    const float fs = std::clamp(chH * 0.42f, 7.f, 10.f);
    for (int i = 0; i < nA; ++i) {
        const Rectangle c = chipAt(i);
        if (i > 0) { const Rectangle pv = chipAt(i - 1); DrawLineEx(Vector2{ pv.x + pv.width * 0.5f, pv.y + pv.height * 0.5f }, Vector2{ c.x + c.width * 0.5f, c.y + c.height * 0.5f }, 2.f, mid); }
        const int prev = i == 0 ? host : eff[(size_t)i - 1], next = i == nA - 1 ? host : eff[(size_t)i + 1];
        const bool lc = eff[(size_t)i] != prev, rc = eff[(size_t)i] != next;
        bool canShare = false; for (const Sol& q : sols) canShare = canShare || q.from == act[(size_t)i];
        Color col = rgb(150, 150, 140);                                       // grey: at the host rate, nothing converts
        if (eff[(size_t)i] != host) {
            if (canShare) col = rgb(206, 62, 48);                             // red: a reorder would share its converters
            else if (lc && rc) col = rgb(222, 180, 50);                       // yellow: a converter each side
            else col = rgb(70, 160, 70);                                      // green: shares its rate with a neighbour
        }
        if (isAmpK(act[(size_t)i])) col = rgb(176, 160, 110);                // the amp and the cabinet: their own conversion, inside
        DrawRectangleRec(c, col); DrawRectangleLinesEx(c, 1, ink);
        text(act[(size_t)i] < 0 ? "CAB" : shortKey(g->chainKey[act[(size_t)i]]), c.x + c.width * 0.5f, c.y + 1, fs, ink);
        if (chH >= 20.f) { rateText(b2, sizeof b2, act[(size_t)i] < 0 ? rateOf(-1) : isAmpK(act[(size_t)i]) ? g->srOwn[act[(size_t)i]] : eff[(size_t)i]); text(b2, c.x + c.width * 0.5f, c.y + 1 + fs + 1, fs, ink); }
    }
    {   // the bottom: what runs now (the engine's own count), and the possible solutions (tap one to apply it)
        const float y0 = R.y + R.height - solH + 2;
        DrawLine((int)R.x + 4, (int)y0 - 2, (int)(R.x + R.width - 4), (int)y0 - 2, mid);
        std::snprintf(line, sizeof line, "CONVERTERS %d   LIVE %d", conv, g->srConvNow); text(line, R.x + 6, y0 + 1, 11, ink, -1);
        if (sols.empty()) text(nA ? "no reorder saves any" : "no pedals on", R.x + 6, y0 + 15, 10, mid, -1);
        for (size_t q = 0; q < sols.size(); ++q) {
            const Rectangle row{ R.x + 4, y0 + 15 + 14.f * q, R.width - 8, 13 };
            const bool hot = hit(row); if (hot) gUiHot = true;
            if (hot) DrawRectangleRec(row, ink);
            text(sols[q].text.c_str(), row.x + 2, row.y + 1, 10, hot ? lcd : rgb(150, 30, 20), -1);
            if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pushCmd(fxui::AmpMove, sols[q].from, sols[q].to);   // the player's choice: it can change the sound
        }
        if (!sols.empty()) text("tap to move (can change the sound)", R.x + R.width - 4, y0 + 1, 8, mid, 1);
    }

    // ── the buttons: a cross pad, ENTER and CANCEL ──
    const float by = bez.y + bez.height + 22, cx = u.x + 78, cy = by + 52;
    const auto padBtn = [&](Rectangle r, const char* lab) {
        const bool hot = hit(r), down = hot && IsMouseButtonDown(MOUSE_BUTTON_LEFT); if (hot) gUiHot = true;
        DrawRectangleRounded(Rectangle{ r.x + 1, r.y + 3, r.width, r.height }, 0.3f, 6, rgb(0, 0, 0, 120));
        DrawRectangleRounded(Rectangle{ r.x, r.y + (down ? 2.f : 0.f), r.width, r.height }, 0.3f, 6, hot ? rgb(60, 60, 66) : rgb(40, 40, 46));
        text(lab, r.x + r.width * 0.5f, r.y + r.height * 0.5f - 7 + (down ? 2.f : 0.f), 13, rgb(200, 200, 205));
        return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT); };
    const float s = 34;
    const bool hov = hit(u);
    const bool up = padBtn(Rectangle{ cx - s / 2, cy - s * 1.5f, s, s }, "^") || (hov && IsKeyPressed(KEY_UP));
    const bool dn = padBtn(Rectangle{ cx - s / 2, cy + s * 0.5f, s, s }, "v") || (hov && IsKeyPressed(KEY_DOWN));
    bool lf = padBtn(Rectangle{ cx - s * 1.5f, cy - s / 2, s, s }, "<") || (hov && IsKeyPressed(KEY_LEFT));
    bool rt = padBtn(Rectangle{ cx + s * 0.5f, cy - s / 2, s, s }, ">") || (hov && IsKeyPressed(KEY_RIGHT));
    DrawRectangleRec(Rectangle{ cx - s / 2, cy - s / 2, s, s }, rgb(40, 40, 46));
    const auto roundBtn = [&](Vector2 c, const char* lab, Color col) {
        const bool hot = hitCircle(c, 22), down = hot && IsMouseButtonDown(MOUSE_BUTTON_LEFT); if (hot) gUiHot = true;
        DrawCircleV(Vector2{ c.x + 1, c.y + 3 }, 22, rgb(0, 0, 0, 120));
        DrawCircleV(Vector2{ c.x, c.y + (down ? 2.f : 0.f) }, 22, hot ? mix(col, WHITE, 0.15f) : col);
        text(lab, c.x, c.y + 26, 10, rgb(60, 60, 90));
        return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT); };
    const bool ent = roundBtn(Vector2{ u.x + u.width - 64, cy - 14 }, "ENTER", rgb(150, 30, 70)) || (hov && IsKeyPressed(KEY_ENTER));
    const bool can = roundBtn(Vector2{ u.x + u.width - 122, cy + 14 }, "CANCEL", rgb(150, 30, 70)) || (hov && IsKeyPressed(KEY_BACKSPACE));
    text("RATE", cx, by - 14, 10, rgb(60, 60, 90));
    {   // TEST: one latency measurement through the whole chain as it is now (a short burst, the output muted meanwhile)
        const Rectangle tb{ u.x + u.width * 0.5f - 26, by + 72, 52, 18 };
        const bool hot = hit(tb), busy = g->srTestState == 2; if (hot) gUiHot = true;
        DrawRectangleRounded(Rectangle{ tb.x, tb.y + 2, tb.width, tb.height }, 0.6f, 6, rgb(0, 0, 0, 110));
        DrawRectangleRounded(tb, 0.6f, 6, busy ? rgb(200, 60, 50) : hot ? rgb(120, 120, 128) : rgb(96, 96, 104));
        text("TEST", tb.x + tb.width * 0.5f, tb.y + 23, 10, rgb(60, 60, 90));
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !busy) pushCmd(fxui::AmpSrTest);
    }

    if (up) sel = (sel + rows - 1) % rows;
    if (dn) sel = (sel + 1) % rows;
    // the rain renders at its own rate (>= 88.2 kHz) and decimates itself: the engine ignores a rate set for it, so the unit does not offer one
    if ((lf || rt) && sel < rows - 1 && act[(size_t)sel] >= 0 && std::strcmp(g->chainKey[act[(size_t)sel]], "rain") == 0) lf = rt = false;
    if ((lf || rt) && sel < rows - 1 && act[(size_t)sel] < 0) {   // the cabinet: the host's, 2x, 4x
        const int opts[3] = { 0, host * 2, host * 4 }; const int cur = cabPendSet ? cabPend : g->srCabUser;
        int idx = 0; for (int i = 0; i < 3; ++i) if (opts[i] == cur) idx = i;
        idx = (idx + (rt ? 1 : 2)) % 3; cabPend = opts[idx]; cabPendSet = true; lf = rt = false;
    }
    if ((lf || rt) && sel < rows - 1) {   // the next / previous rate for the selected pedal (0 = its own default)
        const int k = act[(size_t)sel];
        const int cur = pendSet[k] ? pend[k] : g->srUser[k];
        int idx = 0; for (int i = 0; i < (int)(sizeof options / sizeof options[0]); ++i) if (options[i] == cur) idx = i;
        const int nOpt = (int)(sizeof options / sizeof options[0]);
        idx = (idx + (rt ? 1 : nOpt - 1)) % nOpt;
        pend[k] = options[idx]; pendSet[k] = true;
    }
    if (ent) {
        if (sel == rows - 1) { pushCmd(fxui::AmpSrReset); pushCmd(fxui::AmpSrCab, 0, 0); for (bool& p : pendSet) p = false; cabPendSet = false; }
        else { for (int k = 0; k < fxui::kMaxChain; ++k) if (pendSet[k]) { pushCmd(fxui::AmpSrSet, k, pend[k]); pendSet[k] = false; }
               if (cabPendSet) { pushCmd(fxui::AmpSrCab, 0, cabPend); cabPendSet = false; } }
    }
    if (can) { for (bool& p : pendSet) p = false; cabPendSet = false; }
}

// ── TONE PRESETS: the board unit for every preset. Dark blue, a backlit LCD, like the rate unit's family.
//    Tabs, moved with < >:
//      ALL     whole presets: everything loaded (amp, cabinet, every pedal, the order, the rates, the SUPERs on). A start: nothing is locked.
//      PEDALS  one pedal each ("DRUMS - name"): applied to that pedal only (put on the board if it is not), nothing else changes.
//      AMP / CAB   the head / the cabinet only.
//      DELETED the presets deleted in the last 30 days (newest first, the days left on the right): OK brings one back to its list.
//              (This slot was SUPER presets until 2026-12-08: docs/deprecated/SUPER_presets.md.)
//      SR      the rate unit's choices.    TUNE  the fitter's home (later).
//    Row 0 of ALL / PEDALS / AMP / CAB / SR is FREEZE: store what is loaded now as a preset (PEDALS first asks which pedal). Every
//    preset is an .ini file. The red button deletes the selected preset after a confirm (CANCEL chosen first).
void drawTonePresets(Rectangle u) {
    enum { TAll, TPed, TAmp, TCab, TSuper, TSr, TTune, NTabs };
    static const char* const tabName[NTabs] = { "ALL", "PEDALS", "AMP", "CAB", "DELETED", "SR", "TUNE" };
    static const int partOf[NTabs] = { 4, 2, 0, 1, -1, 3, -1 };            // the engine's part for each list tab
    static const char* const freezeWhat[NTabs] = { "EVERYTHING LOADED", "ONE PEDAL", "THE AMP", "THE CABINET", "", "THE RATES", "" };
    static int tab = TAll, sel[NTabs] = {}, top[NTabs] = {};
    static int mode = 0;            // 0 browse, 1 confirm a delete, 2 type a name, 3 choose the pedal to freeze, 4 a SUPER that is on: REAPPLY / UNLOCK
    static int choice = 0;          // the confirm: 0 CANCEL (first), 1 CONFIRM; mode 4: 0 REAPPLY, 1 UNLOCK, 2 CANCEL
    static int freezeTab = TAll, freezePos = 0, pedSel = 0; static char name[40] = "";
    static bool pendOk = false; static int pendTab = -1, pendChoice = -1;   // the mouse on the screen (last frame): a row clicked twice = OK, a tab, a choice box
    if (const char* e = std::getenv("LEPP_FXUI_TONETAB")) { static bool once = false; if (!once) { once = true; tab = std::clamp(std::atoi(e), 0, NTabs - 1); } }   // test hook
    const bool listTab = partOf[tab] >= 0;
    const auto presetsOf = [&](int t) { return partOf[t] == 4 ? g->ampPresetCount : g->partCount[partOf[t]]; };
    // (22) the lists are PAGED: the engine sends a window of kPage names (from its offset); a row outside it reads "..." until the
    // window the UI asks for (around what it shows) arrives. Counts are of ALL the presets, so a list can be any length.
    const auto presetName = [&](int t, int i) -> const char* {
        const int off = partOf[t] == 4 ? g->presetOffset : g->partOffset[partOf[t]], k = i - off;
        if (k < 0 || k >= fxui::kPage) return "...";
        return partOf[t] == 4 ? g->presetList[k] : g->partList[partOf[t]][k]; };
    const auto wantPage = [&](int t, int around) {   // ask for the window around row 'around' (once per change)
        static int asked[6] = { -1, -1, -1, -1, -1, -1 }; const int pt = partOf[t]; if (pt < 0) return;
        const int want = std::clamp(around - fxui::kPage / 2, 0, std::max(0, presetsOf(t) - fxui::kPage));
        const int have = pt == 4 ? g->presetOffset : g->partOffset[pt];
        if (want != have && std::abs(around - (have + fxui::kPage / 2)) > fxui::kPage / 4 && asked[pt] != want) { asked[pt] = want; pushCmd(fxui::AmpListPage, pt, want); } };
    // SUPER rows: the amps, the cabinets, then (while an amp SUPER is on) its real knobs
    const int nAmpS = g->superCount, nCabS = 0, superKnobs = 0;   // (the DELETED tab: the engine's bin list in the old SUPER slots)
    const int superRows = nAmpS + nCabS;
    // the pedals that can be frozen: on the board, not the amp, not the tuner (chain positions)
    std::vector<int> peds; for (int k = 0; k < g->chainCount && k < fxui::kMaxChain; ++k) if (g->boardOn[k] && std::strcmp(g->chainKey[k], "amp") != 0 && std::strcmp(g->chainKey[k], "tuner") != 0) peds.push_back(k);
    const auto count = [&](int t) { return listTab && t == tab ? 1 + presetsOf(t) : partOf[t] >= 0 ? 1 + presetsOf(t) : t == TSuper ? superRows + superKnobs : 3; };
    const bool hov = hit(u), keys = !gNoInput && (hov || mode == 2);
    // ── the body: deep blue enamel, a bevel, the name ──
    DrawRectangleRounded(Rectangle{ u.x + 5, u.y + 8, u.width, u.height }, 0.05f, 8, rgb(0, 0, 0, 150));
    DrawRectangleGradientV((int)u.x, (int)u.y, (int)u.width, (int)u.height, rgb(34, 52, 92), rgb(16, 24, 48));
    DrawRectangleRoundedLinesEx(u, 0.05f, 8, 2.f, rgb(70, 96, 150));
    DrawRectangleRounded(Rectangle{ u.x + 4, u.y + 4, u.width - 8, 5 }, 0.5f, 4, rgb(90, 120, 180, 120));
    text("LEPP", u.x + 18, u.y + 12, 16, rgb(170, 200, 255), -1);
    text("TONE PRESETS", u.x + 70, u.y + 15, 12, rgb(130, 160, 220), -1);
    DrawCircleV(Vector2{ u.x + u.width - 22, u.y + 21 }, 5, rgb(60, 170, 255));   // the power LED
    DrawCircleGradient(Vector2{ u.x + u.width - 22, u.y + 21 }, 12, rgb(60, 170, 255, 90), rgb(0, 0, 0, 0));

    // ── the buttons first (their presses drive the screen below): a cross pad, the red DELETE, CANCEL and OK ──
    const Rectangle bez{ u.x + 12, u.y + 38, u.width - 24, u.height - 150 };
    const float cy = bez.y + bez.height + 56, s = 28, px = u.x + 64;
    const auto padBtn = [&](Rectangle r, int dir) {   // dir: 0 up 1 down 2 left 3 right
        const bool hot = hit(r), down = hot && IsMouseButtonDown(MOUSE_BUTTON_LEFT); if (hot) gUiHot = true;
        DrawRectangleRounded(Rectangle{ r.x + 1, r.y + 3, r.width, r.height }, 0.3f, 6, rgb(0, 0, 0, 130));
        const Rectangle b{ r.x, r.y + (down ? 2.f : 0.f), r.width, r.height };
        DrawRectangleRounded(b, 0.3f, 6, hot ? rgb(66, 84, 124) : rgb(44, 58, 92));
        DrawRectangleRounded(Rectangle{ b.x + 2, b.y + 1, b.width - 4, 3 }, 0.5f, 4, rgb(120, 150, 210, 70));
        const float mx = b.x + b.width * 0.5f, my = b.y + b.height * 0.5f, a = b.width * 0.22f;
        const Color ac = rgb(190, 215, 250);
        if (dir == 0) DrawTriangle(Vector2{ mx, my - a }, Vector2{ mx - a, my + a * 0.7f }, Vector2{ mx + a, my + a * 0.7f }, ac);
        if (dir == 1) DrawTriangle(Vector2{ mx - a, my - a * 0.7f }, Vector2{ mx, my + a }, Vector2{ mx + a, my - a * 0.7f }, ac);
        if (dir == 2) DrawTriangle(Vector2{ mx - a, my }, Vector2{ mx + a * 0.7f, my + a }, Vector2{ mx + a * 0.7f, my - a }, ac);
        if (dir == 3) DrawTriangle(Vector2{ mx + a, my }, Vector2{ mx - a * 0.7f, my - a }, Vector2{ mx - a * 0.7f, my + a }, ac);
        return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT); };
    bool up = padBtn(Rectangle{ px - s / 2, cy - s * 1.5f, s, s }, 0) || (keys && mode != 2 && IsKeyPressed(KEY_UP));
    bool dn = padBtn(Rectangle{ px - s / 2, cy + s * 0.5f, s, s }, 1) || (keys && mode != 2 && IsKeyPressed(KEY_DOWN));
    bool lf = padBtn(Rectangle{ px - s * 1.5f, cy - s / 2, s, s }, 2) || (keys && mode != 2 && IsKeyPressed(KEY_LEFT));
    bool rt = padBtn(Rectangle{ px + s * 0.5f, cy - s / 2, s, s }, 3) || (keys && mode != 2 && IsKeyPressed(KEY_RIGHT));
    DrawRectangleRec(Rectangle{ px - s / 2, cy - s / 2, s, s }, rgb(44, 58, 92));
    const auto roundBtn = [&](Vector2 c, float r, const char* lab, Color col) {
        const bool hot = hitCircle(c, r), down = hot && IsMouseButtonDown(MOUSE_BUTTON_LEFT); if (hot) gUiHot = true;
        DrawCircleV(Vector2{ c.x + 1, c.y + 3 }, r, rgb(0, 0, 0, 130));
        const Vector2 b{ c.x, c.y + (down ? 2.f : 0.f) };
        DrawCircleV(b, r, hot ? mix(col, WHITE, 0.15f) : col);
        DrawCircleGradient(Vector2{ b.x - r * 0.3f, b.y - r * 0.35f }, r * 0.55f, Fade(WHITE, 0.25f), Fade(WHITE, 0.f));
        DrawRing(b, r - 3, r, 0, 360, 32, Fade(BLACK, 0.25f));
        text(lab, c.x, c.y + r + 4, 10, rgb(130, 160, 220));
        return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT); };
    // test hook: LEPP_FXUI_TONEKEYS = "r,d,ok,..." presses the unit's buttons, one every 10 frames (u d l r ok can)
    bool tU = false, tD = false, tL = false, tR = false, tOk = false, tCan = false, tDel = false;
    if (const char* e = std::getenv("LEPP_FXUI_TONEKEYS")) {
        static std::vector<std::string> script; static bool parsed = false; static int fr = 0;
        if (!parsed) { parsed = true; std::string t; for (const char* q = e;; ++q) { if (*q == ',' || !*q) { if (!t.empty()) script.push_back(t); t.clear(); if (!*q) break; } else t += *q; } }
        if (++fr >= 20 && fr % 10 == 0 && (size_t)(fr / 10 - 2) < script.size()) { const std::string& k = script[(size_t)(fr / 10 - 2)]; tU = k == "u"; tD = k == "d"; tL = k == "l"; tR = k == "r"; tOk = k == "ok"; tCan = k == "can"; tDel = k == "del"; }
    }
    const bool del = roundBtn(Vector2{ u.x + u.width * 0.5f - 18, cy + 8 }, 13, "DELETE", rgb(200, 40, 36)) || (keys && mode == 0 && IsKeyPressed(KEY_DELETE)) || tDel;
    const bool can = roundBtn(Vector2{ u.x + u.width - 118, cy + 6 }, 20, "CANCEL", rgb(70, 80, 110)) || (keys && IsKeyPressed(KEY_ESCAPE)) || (keys && mode != 2 && IsKeyPressed(KEY_BACKSPACE)) || tCan;
    const bool ok = roundBtn(Vector2{ u.x + u.width - 58, cy - 6 }, 22, "OK", rgb(40, 130, 210)) || (keys && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER))) || tOk || pendOk;
    pendOk = false;
    if (pendTab >= 0 && mode == 0) { tab = pendTab; } pendTab = -1;
    if (pendChoice >= 0 && (mode == 1 || mode == 4)) choice = pendChoice; pendChoice = -1;
    if (hov && mode == 0) { const float wh = GetMouseWheelMove(); if (wh > 0) up = true; else if (wh < 0) dn = true; }   // the wheel moves the selection
    up = up || tU; dn = dn || tD; lf = lf || tL; rt = rt || tR;

    // ── what the buttons do ──
    const int n = count(tab);
    sel[tab] = std::clamp(sel[tab], 0, std::max(0, n - 1));
    if (listTab) wantPage(tab, sel[tab] - 1);
    const bool onKnob = tab == TSuper && sel[TSuper] >= superRows;   // an amp SUPER's real knob: < > turn it
    const auto startName = [&](const char* base) {   // a name not taken yet: "AMP 3"
        const int have = presetsOf(freezeTab);
        for (int k = 1;; ++k) {
            std::snprintf(name, sizeof name, "%s %d", base, k);
            char full[64]; std::snprintf(full, sizeof full, "%s", name);
            if (freezeTab == TPed) { char up[16]; std::snprintf(up, sizeof up, "%s", shortKey(g->chainKey[freezePos])); std::snprintf(full, sizeof full, "%s - %s", up, name); }
            bool taken = false; for (int i = 0; i < have; ++i) taken = taken || _stricmp(presetName(freezeTab, i), full) == 0;
            if (!taken) break;
        }
        mode = 2; };
    if (mode == 0 && onKnob && (lf || rt)) {
        const int k = sel[TSuper] - superRows;
        const float step = IsKeyDown(KEY_LEFT_SHIFT) ? 0.1f : 0.5f;
        pushCmd(fxui::AmpSuperKnob, k, 0, std::clamp(g->superKnobVal[k] + (rt ? step : -step), 0.f, 10.f));
    } else if (mode == 0 && tab == TSuper && ok && !onKnob && superRows > 0) {
        pushCmd(fxui::AmpSuperLoad, sel[TSuper], 2);   // DELETED: bring it back
    } else if (mode == 0) {
        if (lf) { tab = (tab + NTabs - 1) % NTabs; }
        else if (rt) { tab = (tab + 1) % NTabs; }
        else if (up && n > 0) sel[tab] = (sel[tab] + n - 1) % n;
        else if (dn && n > 0) sel[tab] = (sel[tab] + 1) % n;
        else if (ok && listTab && sel[tab] == 0) {   // FREEZE
            freezeTab = tab;
            if (tab == TPed) { if (!peds.empty()) { mode = 3; pedSel = 0; } }
            else startName(tab == TAll ? "RIG" : tab == TAmp ? "AMP" : tab == TCab ? "CAB" : "SR");
        }
        else if (ok && listTab && n > 1) pushCmd(fxui::AmpPartLoad, partOf[tab], sel[tab] - 1);   // apply: only what differs changes
        else if (del && listTab && sel[tab] > 0) { mode = 1; choice = 0; }
    } else if (mode == 1) {   // the confirm: CANCEL is chosen first
        if (lf || rt || up || dn) choice ^= 1;
        if (can) mode = 0;
        else if (ok) { if (choice == 1) { pushCmd(fxui::AmpPartDelete, partOf[tab], sel[tab] - 1); if (sel[tab] > 1) --sel[tab]; } mode = 0; }
    } else if (mode == 3) {   // which pedal to freeze
        const int np = (int)peds.size();
        if (up && np) pedSel = (pedSel + np - 1) % np; if (dn && np) pedSel = (pedSel + 1) % np;
        if (can) mode = 0;
        else if (ok && np) { freezePos = peds[(size_t)pedSel]; startName("PRESET"); }
    } else if (mode == 4) {   // REAPPLY / UNLOCK / CANCEL
        if (lf || up) choice = (choice + 2) % 3; if (rt || dn) choice = (choice + 1) % 3;
        if (can) mode = 0;
        else if (ok) {
            const int r = sel[TSuper]; const bool cab = r >= nAmpS; const int idx = cab ? r - nAmpS : r;
            if (choice == 0) pushCmd(fxui::AmpSuperLoad, idx, cab ? 1 : 0);
            else if (choice == 1) pushCmd(fxui::AmpSuperLoad, -1, cab ? 1 : 0);
            mode = 0;
        }
    } else if (mode == 2) {   // typing a name
        if (!gNoInput) {
            for (int ch = GetCharPressed(); ch > 0; ch = GetCharPressed()) { const size_t len = std::strlen(name); if (ch >= 32 && ch < 127 && len + 1 < sizeof name) { name[len] = (char)ch; name[len + 1] = 0; } }
            if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && name[0]) name[std::strlen(name) - 1] = 0;
        }
        strncpy_s(g->ampPresetName, sizeof(g->ampPresetName), name, _TRUNCATE);   // the host reads it every tick, long before OK
        if (can) mode = 0;
        else if (ok && name[0]) { pushCmd(fxui::AmpPartStore, partOf[freezeTab], freezeTab == TPed ? freezePos + 1 : 0); mode = 0; }
    }

    // ── the screen ──
    DrawRectangleRounded(bez, 0.05f, 8, rgb(10, 14, 26));
    const Rectangle L{ bez.x + 8, bez.y + 8, bez.width - 16, bez.height - 16 };
    const Color lcd = rgb(28, 60, 118), ink = rgb(190, 225, 255), dim = rgb(96, 136, 196), warn = rgb(255, 120, 110), good = rgb(120, 230, 170);
    DrawRectangleRec(L, lcd); DrawRectangleLinesEx(L, 1, rgb(8, 20, 46));
    {   float w = 0; for (const char* t : tabName) w += MeasureTextEx(gFont, t, 10, 0.6f).x;
        const float gap = (L.width - 8 - w) / (NTabs - 1); float x = L.x + 4;
        for (int t = 0; t < NTabs; ++t) {
            const float tw = MeasureTextEx(gFont, tabName[t], 10, 0.6f).x;
            if (t == tab) DrawRectangleRec(Rectangle{ x - 3, L.y + 2, tw + 6, 14 }, ink);
            { const Rectangle tr{ x - 4, L.y + 1, tw + 8, 16 }; if (hit(tr)) { gUiHot = true; if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pendTab = t; } }
            text(tabName[t], x, L.y + 3, 10, t == tab ? lcd : dim, -1);
            x += tw + gap;
        }
        DrawLineEx(Vector2{ L.x + 2, L.y + 18 }, Vector2{ L.x + L.width - 2, L.y + 18 }, 1.f, dim); }
    // what is on now: the SUPER amp and cabinet (always shown, every tab)
    if (false) {   char t[96];   // (SUPER deprecated: no "Inspired by" amp / cabinet line)
        std::snprintf(t, sizeof t, "AMP  %s%s", g->superActive >= 0 && g->superActive < nAmpS ? "Inspired by " : "", g->superActive >= 0 && g->superActive < nAmpS ? g->superList[g->superActive] : "custom (free)");
        text(t, L.x + 6, L.y + 21, 9, g->superActive >= 0 ? good : dim, -1);
        std::snprintf(t, sizeof t, "CAB  %s%s", g->cabSuperActive >= 0 && g->cabSuperActive < nCabS ? "Inspired by " : "", g->cabSuperActive >= 0 && g->cabSuperActive < nCabS ? g->cabSuperList[g->cabSuperActive] : "custom (free)");
        text(t, L.x + 6, L.y + 31, 9, g->cabSuperActive >= 0 ? good : dim, -1);
        DrawLineEx(Vector2{ L.x + 2, L.y + 42 }, Vector2{ L.x + L.width - 2, L.y + 42 }, 1.f, Fade(dim, 0.5f)); }
    const float bodyY = L.y + 46, rowH = 15.f, bodyH = L.height - 46 - 16;
    const int vis = std::max(1, (int)(bodyH / rowH));
    const auto scrollRows = [&](int nn, int& sl, int& tp, const std::function<void(int, float, bool)>& row) {
        if (sl < tp) tp = sl; if (sl >= tp + vis) tp = sl - vis + 1;
        for (int i = tp; i < std::min(nn, tp + vis); ++i) { const float y = bodyY + (i - tp) * rowH; const bool on = i == sl;
            if (on) DrawRectangleRec(Rectangle{ L.x + 2, y - 1, L.width - 4, rowH }, ink);
            { const Rectangle rr{ L.x + 2, y - 1, L.width - 4, rowH }; if (hit(rr)) { gUiHot = true; if (!on) DrawRectangleLinesEx(rr, 1, Fade(ink, 0.5f));
                  if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { if (on) pendOk = true; else sl = i; } } }   // click: choose; click the chosen one: OK
            row(i, y, on); }
        if (nn > vis) { const float h = bodyH * vis / nn, y0 = bodyY + bodyH * tp / nn; DrawRectangleRec(Rectangle{ L.x + L.width - 3, y0, 2, h }, dim); } };
    if (mode == 1) {
        char q[80]; std::snprintf(q, sizeof q, "DELETE \"%s\" ?", sel[tab] > 0 ? presetName(tab, sel[tab] - 1) : "");
        text(q, L.x + L.width * 0.5f, bodyY + 6, 12, warn);
        text("kept 30 days in DELETED", L.x + L.width * 0.5f, bodyY + 22, 10, dim);
        for (int k = 0; k < 2; ++k) {
            const Rectangle b{ L.x + L.width * (k ? 0.56f : 0.14f), bodyY + 42, L.width * 0.3f, 18 };
            if (choice == k) DrawRectangleRec(b, k ? warn : ink); else DrawRectangleLinesEx(b, 1, dim);
            text(k ? "CONFIRM" : "CANCEL", b.x + b.width * 0.5f, b.y + 3, 11, choice == k ? lcd : ink);
            if (hit(b)) { gUiHot = true; if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { pendChoice = k; pendOk = true; } }
        }
    } else if (mode == 2) {
        char q[80];
        if (freezeTab == TPed) std::snprintf(q, sizeof q, "FREEZE THE %s PEDAL AS:", shortKey(g->chainKey[freezePos])); else std::snprintf(q, sizeof q, "FREEZE %s AS:", freezeWhat[freezeTab]);
        text(q, L.x + 8, bodyY + 4, 11, dim, -1);
        const Rectangle f{ L.x + 8, bodyY + 22, L.width - 16, 20 };
        DrawRectangleRec(f, rgb(14, 34, 76)); DrawRectangleLinesEx(f, 1, ink);
        char shown[48]; std::snprintf(shown, sizeof shown, "%s%s", name, std::fmod(GetTime(), 1.0) < 0.5 ? "_" : ""); text(shown, f.x + 6, f.y + 4, 12, ink, -1);
        text("type a name   OK store   CANCEL back", L.x + L.width * 0.5f, bodyY + 50, 9, dim);
    } else if (mode == 3) {
        static int tp3 = 0;
        text("WHICH PEDAL?", L.x + L.width - 8, bodyY - 14, 9, ink, 1);
        scrollRows((int)peds.size(), pedSel, tp3, [&](int i, float y, bool on) {
            const int k = peds[(size_t)i]; text(shortKey(g->chainKey[k]), L.x + 8, y, 12, on ? lcd : ink, -1);
            text(g->srOn[k] ? "on" : "off", L.x + L.width - 8, y + 1, 10, on ? lcd : dim, 1); });
    } else if (mode == 4) {
        const int r = sel[TSuper]; const bool cab = r >= nAmpS;
        char q[96]; std::snprintf(q, sizeof q, "Inspired by %s", cab ? g->cabSuperList[r - nAmpS] : g->superList[r]);
        text(q, L.x + L.width * 0.5f, bodyY + 4, 12, ink);
        text(cab ? "the cabinet is held in its ranges" : "the amp is held in its ranges", L.x + L.width * 0.5f, bodyY + 20, 10, dim);
        static const char* const lab[3] = { "REAPPLY", "UNLOCK", "CANCEL" };
        for (int k = 0; k < 3; ++k) {
            const Rectangle b{ L.x + 8 + k * (L.width - 16) / 3.f + 3, bodyY + 40, (L.width - 16) / 3.f - 6, 18 };
            if (choice == k) DrawRectangleRec(b, k == 1 ? warn : ink); else DrawRectangleLinesEx(b, 1, dim);
            text(lab[k], b.x + b.width * 0.5f, b.y + 3, 11, choice == k ? lcd : ink);
            if (hit(b)) { gUiHot = true; if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { pendChoice = k; pendOk = true; } }
        }
    } else if (tab == TSuper) {
        scrollRows(n, sel[tab], top[tab], [&](int i, float y, bool on) {
            const Color c = on ? lcd : ink;
            if (i < superRows) {
                slideText(g->superList[i], L.x + 12, y, 11, c, L.width - 50);   // "AMP  name": its list, its name
                char d[16]; std::snprintf(d, sizeof d, "%dd", g->superFitted[i]);   // the days before it is gone for good
                text(d, L.x + L.width - 8, y + 1, 9, on ? lcd : dim, 1);
            } else {   // the real amp's own knob: its name, a bar, its value
                const int k = i - superRows; const float v = g->superKnobVal[k];
                text(g->superKnobName[k], L.x + 14, y, 12, c, -1);
                const Rectangle bar{ L.x + L.width * 0.38f, y + 3, L.width * 0.44f, rowH - 6 };
                DrawRectangleLinesEx(bar, 1, on ? lcd : dim);
                DrawRectangleRec(Rectangle{ bar.x + 1, bar.y + 1, (bar.width - 2) * v / 10.f, bar.height - 2 }, on ? lcd : ink);
                char vb[16]; std::snprintf(vb, sizeof vb, "%.1f", v); text(vb, L.x + L.width - 8, y, 12, c, 1);
            } });
    } else if (tab == TTune) {
        static const char* const t[3] = { "FIT FROM A RECORDING", "MATCH A REFERENCE TONE", "CAPTURE MY DI TAKE" };
        for (int i = 0; i < 3; ++i) { const float y = bodyY + i * rowH; if (i == sel[tab]) DrawRectangleRec(Rectangle{ L.x + 2, y - 1, L.width - 4, rowH }, Fade(ink, 0.35f)); text(t[i], L.x + 8, y, 12, dim, -1); }
        text("coming next: the tone fitter", L.x + L.width * 0.5f, bodyY + 3 * rowH + 4, 10, dim);
    } else {
        scrollRows(n, sel[tab], top[tab], [&](int i, float y, bool on) {
            if (i == 0) { char t[48]; std::snprintf(t, sizeof t, "+ FREEZE %s", freezeWhat[tab]); text(t, L.x + 8, y, 12, on ? lcd : good, -1); if (on) text("OK: name it", L.x + L.width - 8, y + 1, 10, lcd, 1); return; }
            slideText(presetName(tab, i - 1), L.x + 8, y, 12, on ? lcd : ink, L.width - 80);
            if (on) text("OK: apply", L.x + L.width - 8, y + 1, 10, lcd, 1); });
        if (n == 1) text("no presets yet", L.x + L.width * 0.5f, bodyY + rowH + 6, 11, dim);
    }
    const char* hint = mode == 1 ? "< >  choose    OK  do it    CANCEL  back"
                     : mode == 3 ? "^ v  the pedal    OK  name it    CANCEL  back"
                     : mode == 4 ? (choice == 0 ? "REAPPLY: back to its starting settings" : choice == 1 ? "UNLOCK: every knob free, the sound kept" : "CANCEL: leave it as it is")
                     : tab == TTune ? "not yet" : tab == TSuper ? (superRows ? "^ v  choose    OK  bring it back    kept 30 days" : "nothing deleted in the last 30 days")
                     : "< >  tabs    ^ v  choose    OK  freeze / apply    red  delete";
    static int seenSeq = 0; static double shownAt = -10.0;
    if (g->presetSeq != seenSeq) { seenSeq = g->presetSeq; shownAt = GetTime(); }
    const bool fresh = g->presetStatus[0] && GetTime() - shownAt < 4.0;
    text(fresh ? g->presetStatus : hint, L.x + L.width * 0.5f, L.y + L.height - 13, 9, fresh ? ink : dim);
}

void drawAmp() {
    // the presets panel sits on top: what is under it must not take its clicks
    struct Guard { Guard() { gNoInput = gGuideOpen || (gPresetsOpen && CheckCollisionPointRec(gMouse, gPresetRect)); } ~Guard() { gNoInput = false; } } guard;
    ClearBackground(rgb(12, 12, 14));
    // ── Left: the pedal menu. Then the head on top and the pedalboard under it. The right column: the cabinet, the rate
    //    unit under it, the CPU meter at the bottom (the extra controls and the logs). ──
    constexpr float kSideW = 34, kSideOpenW = 280, kUnitW = 372;   // the menu: a thin strip that opens wide while the mouse is on it
    const Rectangle side{ 20, 16, kSideW, AH - 32 }, sideWide{ 20, 16, kSideOpenW, AH - 32 };
    static const bool sideForce = std::getenv("LEPP_FXUI_SIDE") != nullptr;   // test hook: the menu stays open
    static bool sideOpen = sideForce;
    if (sideOpen && CheckCollisionPointRec(gMouse, sideWide)) gNoInput = true;   // what is under the open menu takes no clicks
    const float x0 = side.x + side.width + 14;
    static int zoomIdx = -1;                 // the pedal opened large (a chain position), -1 none
    const bool zoomOpen = zoomIdx >= 0;
    if (zoomOpen) gNoInput = true;           // the zoomed pedal takes every click
    const float colW = kUnitW, colX = AW - 20 - colW;     // the right column
    // DEPTH (1 2 3 on the head and on the cabinet): the fitters use every value, the panels cannot show them all at once.
    // Depth 1 = the panel as it was; depth 2 grows it downward by one more plate of knobs, depth 3 by another. What is below
    // makes room: the pedalboard under the head gets shorter, the rate unit and TONE PRESETS under the cabinet are drawn smaller.
    static int headDepth = 1, cabDepth = 1;
    { static bool once = false; if (!once) { once = true;   // test hooks (screenshots)
        if (const char* e = std::getenv("LEPP_FXUI_DEPTH")) headDepth = std::clamp(std::atoi(e), 1, 3);
        if (const char* e = std::getenv("LEPP_FXUI_ADVANCED")) headDepth = std::clamp(std::atoi(e) + 1, 1, 3);
        if (const char* e = std::getenv("LEPP_FXUI_CABDEPTH")) cabDepth = std::clamp(std::atoi(e), 1, 3);
        if (const char* e = std::getenv("LEPP_FXUI_CABMORE")) if (e[0] == '1') cabDepth = 2; } }
    constexpr float kCabPlate2 = 270, kCabPlate3 = 140, kHeadPlate = 230;
    const float cabH = 560 + (cabDepth >= 2 ? kCabPlate2 : 0) + (cabDepth >= 3 ? kCabPlate3 : 0), topY = 38;   // the top row starts under the button bar
    // the rate unit and TONE PRESETS keep their own (virtual) size; on screen they are scaled into what the cabinet leaves
    const Rectangle unitR{ colX, topY + 560 + 14, colW, 420 };
    const Rectangle toneR{ colX, unitR.y + unitR.height + 14, colW, 290 };   // TONE PRESETS (the fitter's home; design only for now)
    const float colK = std::clamp((AH - 16 - (topY + cabH + 14) - 14 - 120) / (420.f + 290.f + 14.f), 0.3f, 1.f);   // 120: the CPU meter's least
    const Rectangle unitD{ colX + colW * (1 - colK) * 0.5f, topY + cabH + 14, colW * colK, 420 * colK };
    const Rectangle toneD{ colX + colW * (1 - colK) * 0.5f, unitD.y + unitD.height + 14 * colK, colW * colK, 290 * colK };
    const auto drawScaled = [&](Rectangle src, Rectangle dst, auto&& fn) {
        if (dst.width >= src.width - 0.5f) { fn(src); return; }
        Camera2D zc = gCam; zc.target = Vector2{ src.x, src.y }; zc.offset = GetWorldToScreen2D(Vector2{ dst.x, dst.y }, gCam); zc.zoom = gCam.zoom * dst.width / src.width;
        EndMode2D(); BeginMode2D(zc);
        const Vector2 keepMouse = gMouse; const Camera2D keepCam = gCam;
        gMouse = GetScreenToWorld2D(uiMouse(), zc); gCam = zc;
        fn(src);
        gMouse = keepMouse; gCam = keepCam;
        EndMode2D(); BeginMode2D(gCam);
    };
    // a depth switch: DEPTH and three small engraved boxes, the chosen one filled
    const auto depthSwitch = [&](float x, float y, int& d, Color ink, Color fill, Color onInk) {
        text("DEPTH", x - 4, y + 3, 11, ink, 1);
        for (int k = 1; k <= 3; ++k) {
            const Rectangle b{ x + (k - 1) * 24.f, y, 20, 18 };
            const bool hot = hit(b), on = k == d;
            if (on) DrawRectangleRounded(b, 0.4f, 6, fill);
            DrawRectangleRoundedLinesEx(b, 0.4f, 6, hot ? 1.8f : 1.f, ink);
            const char l[2] = { (char)('0' + k), 0 };
            text(l, b.x + 10, b.y + 3, 11, on ? onInk : ink);
            if (hot) { gUiHot = true; if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) d = k; }
        }
    };
    // A click on the head, the cabinet, the rate unit or TONE PRESETS -- on the panel, not on a knob or a button -- opens it large in
    // the middle, like a pedal; a click on the dark background (or Esc) folds it back.
    static int panelZoom = 0;   // 0 none, 1 head, 2 cabinet, 3 rate unit, 4 tone presets
    if (const char* e = std::getenv("LEPP_FXUI_PANELZOOM")) { static bool once = false; if (!once) { once = true; panelZoom = std::atoi(e); } }   // test hook (screenshots)
    if (panelZoom) gNoInput = true;
    const auto zoomOnClick = [&](int id, Rectangle r) {
        if (!panelZoom && !zoomOpen && gActive < 0 && gHot < 0 && !gUiHot && hit(r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) panelZoom = id;
    };
    // the rate unit and TONE PRESETS: their screens take every click (rows, tabs, buttons), so their TOP STRIP (the name) opens them large,
    // with a magnifier drawn there to say so
    const auto zoomByTitle = [&](int id, Rectangle d, float srcH) {
        const Rectangle strip{ d.x, d.y, d.width, d.height * 34.f / srcH };
        const Vector2 m{ strip.x + strip.width - 16, strip.y + strip.height * 0.5f }; const float rr = std::max(4.f, strip.height * 0.22f);
        const bool hot = !panelZoom && !zoomOpen && hit(strip) && gActive < 0;
        DrawRing(m, rr - 1.5f, rr, 0, 360, 24, hot ? rgb(255, 220, 120) : rgb(150, 150, 160)); DrawLineEx(Vector2{ m.x + rr * 0.7f, m.y + rr * 0.7f }, Vector2{ m.x + rr * 1.5f, m.y + rr * 1.5f }, 2.f, hot ? rgb(255, 220, 120) : rgb(150, 150, 160));
        if (hot) { gUiHot = true; text("click: open large", strip.x + strip.width - 30, strip.y + strip.height + 2, 10, rgb(255, 220, 120), 1); if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) panelZoom = id; }
        // anywhere on the unit: a RIGHT-click, or a DOUBLE-click, opens it large too
        static double lastClick[8] = {}; 
        if (!panelZoom && !zoomOpen && hit(d)) {
            if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) panelZoom = id;
            else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { const double now = GetTime(); if (now - lastClick[id] < 0.35 || (gHot < 0 && gActive < 0 && !gUiHot)) panelZoom = id; lastClick[id] = now; }   // a left click on a free spot (not a knob) opens it
        }
    };
    drawScaled(unitR, unitD, [&](Rectangle r) { drawRateUnit(r); });
    zoomByTitle(3, unitD, unitR.height);
    drawScaled(toneR, toneD, [&](Rectangle r) { drawTonePresets(r); });
    zoomByTitle(4, toneD, toneR.height);
    const Rectangle headR{ x0, topY, colX - 14 - x0, 440 + (headDepth - 1) * (kHeadPlate + 12) };   // (+12 a plate: the last row's names were cut off by the frame)
    const auto drawHead = [&](const Rectangle head) {
    DrawRectangleRounded(Rectangle{ head.x + 6, head.y + 10, head.width, head.height }, 0.04f, 8, rgb(0, 0, 0, 160));
    tile(gTolex, head);
    DrawRectangleLinesEx(head, 3, rgb(40, 40, 42));
    for (Vector2 c : { Vector2{ head.x + 14, head.y + 14 }, Vector2{ head.x + head.width - 14, head.y + 14 },
                       Vector2{ head.x + 14, head.y + head.height - 14 }, Vector2{ head.x + head.width - 14, head.y + head.height - 14 } }) {
        DrawCircleGradient(Vector2{ (float)(c.x), (float)(c.y) }, 11, rgb(210, 210, 215), rgb(90, 90, 95));     // chrome corners
    }
    // grille + piping + logo
    const Rectangle grille{ head.x + 34, head.y + 30, head.width - 68, 150 };
    grilleCloth(grille, 0, 0.f);   // a head has no speaker behind its cloth
    DrawRectangleLinesEx(Rectangle{ grille.x - 4, grille.y - 4, grille.width + 8, grille.height + 8 }, 3, rgb(225, 210, 170));
    const Rectangle logo{ head.x + head.width * 0.5f - 130, grille.y + 44, 260, 62 };
    DrawRectangleRounded(Rectangle{ logo.x + 3, logo.y + 4, logo.width, logo.height }, 0.3f, 8, rgb(0, 0, 0, 120));
    DrawRectangleRounded(logo, 0.3f, 8, rgb(30, 22, 14));
    DrawRectangleRoundedLinesEx(logo, 0.3f, 8, 2.f, rgb(230, 195, 110));
    text("LEPP", logo.x + logo.width * 0.5f, logo.y + 8, 40, rgb(240, 205, 120));
    text(g->title + 6 /* skip "LEPP  " */, logo.x + logo.width * 0.5f, logo.y + logo.height + 10, 13, rgb(225, 210, 170));

    // ── Gold faceplates: the first as it always was; DEPTH 2 and 3 add one plate each under it ──
    const Rectangle face{ head.x + 34, grille.y + grille.height + 18, head.width - 68, 220 };
    const Color gold = rgb(214, 182, 112);
    const auto plate = [&](const Rectangle f) {
        DrawRectangleGradientV((int)f.x, (int)f.y, (int)f.width, (int)f.height, rgb(236, 210, 150), rgb(190, 156, 90));
        tile(gBrushed, f, rgb(255, 230, 170, 60));
        DrawRectangleLinesEx(f, 2, rgb(120, 90, 40));
        for (Vector2 c : { Vector2{ f.x + 10, f.y + 10 }, Vector2{ f.x + f.width - 10, f.y + 10 },
                           Vector2{ f.x + 10, f.y + f.height - 10 }, Vector2{ f.x + f.width - 10, f.y + f.height - 10 } }) screw(c);
    };
    plate(face);

    // pilot light + meters on the left
    // the POWER lamp is the amp's master switch (AMP ON): click it. Off, the lamp is dark, the head and the cabinet are off and the AMP
    // tile leaves the pedalboard (the pedals and the drums keep playing)
    const Vector2 pilot{ face.x + 44, face.y + 60 };
    const int pw = findParam("amp_bypass"); const bool powered = pw < 0 || valueOf(pw) >= 0.5f;
    const bool pHot = pw >= 0 && hitCircle(pilot, 18); if (pHot) { gHot = pw; gUiHot = true; if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) send(pw, powered ? 0.f : 1.f); }
    if (powered) DrawCircleGradient(Vector2{ (float)(pilot.x), (float)(pilot.y) }, 30, rgb(255, 60, 20, 120), rgb(255, 0, 0, 0));
    DrawCircleV(pilot, 15, pHot ? rgb(120, 110, 100) : rgb(40, 36, 32));   // the bezel
    DrawCircleV(pilot, 13, rgb(60, 0, 0));
    if (powered) DrawCircleGradient(Vector2{ (float)(pilot.x - 2), (float)(pilot.y - 2) }, 11, rgb(255, 120, 80), rgb(200, 20, 10));
    else DrawCircleGradient(Vector2{ (float)(pilot.x - 2), (float)(pilot.y - 2) }, 11, rgb(110, 40, 34), rgb(50, 8, 6));
    text(powered ? "POWER" : "POWER OFF", pilot.x, pilot.y + 24, 11, powered ? rgb(60, 40, 15) : rgb(150, 50, 25));
    vuMeter(Rectangle{ face.x + 18, face.y + 110, 92, 46 }, "IN", g->meterIn);
    vuMeter(Rectangle{ face.x + 18, face.y + 164, 92, 46 }, "OUT", g->meterOut);

    // DEPTH (top right of the first plate): 1 BASIC; 2 adds ADVANCED (dynamics, supply, output) under it; 3 adds VOICING (the
    // design values a fitted amp is made of: the voiced stages, their shelves and corners, the tone stack's parts, the guitar's load)
    depthSwitch(face.x + face.width - 84, face.y + 6, headDepth, rgb(110, 78, 30), rgb(90, 60, 20), rgb(240, 210, 150));
    const char* const basicGroups[] = { "PREAMP", "TONE STACK", "POWER AMP" }, * const advGroups[] = { "PREAMP+", "SUPPLY", "OUTPUT" }, * const voiceGroups[] = { "VOICING", "STAGES", "STACK PARTS" };
    const char* const guitarGroup = "GUITAR";   // the guitar's own load: with VOICING, before STACK PARTS
    const float keepW = gLabelW; gStyle3D = true;
    struct StyleOff { float w; ~StyleOff() { gStyle3D = false; gLabelW = w; } } styleOff{ keepW };
    const auto knobs = [&](const Rectangle f, int page, float xs) {
        const char* const* headGroups = page == 2 ? voiceGroups : page == 1 ? advGroups : basicGroups;
        std::vector<int> row[3];
        int total = 0;
        for (int s = 0; s < 3; ++s) { for (const Unit& u : unitsOf(headGroups[s], false)) row[s] = u.params; if (page == 2 && s == 2) for (const Unit& u : unitsOf(guitarGroup, false)) row[s].insert(row[s].begin(), u.params.begin(), u.params.end()); total += ((int)row[s].size() + 1) / 2; }
        // every section is a padded area: its knobs, their scale numbers (they reach 38 px out from a 20 px knob) and their names all stay
        // inside it, with a clear gap to the next section
        constexpr float pad = 16.f, gap = 10.f;
        float x = xs;
        const float cell = (f.x + f.width - 20 - xs - 3 * (2 * pad) - 2 * gap) / std::max(1, total);
        gLabelW = cell - 6.f;   // 3D controls; a name never wider than its cell
        // each section's switch: OFF washes its whole area darker (its knobs are held at the plain amp's values)
        const auto leverOf = [&](const std::string& gname) -> const char* {
            if (gname == "PREAMP") return "preamp_bypass"; if (gname == "TONE STACK") return "eq_bypass"; if (gname == "POWER AMP") return "power_bypass";
            if (gname == "PREAMP+") return "sec_feel"; if (gname == "SUPPLY") return "sec_supply"; if (gname == "OUTPUT") return "sec_output";
            if (gname == "VOICING") return "sec_voicing"; if (gname == "STAGES") return "sec_stages"; return nullptr; };
        for (int s = 0; s < 3; ++s) {
            bool sectionOff = false;
            const float x0 = x;
            const int cols = ((int)row[s].size() + 1) / 2;
            const Rectangle area{ x0, f.y + 24, cell * cols + 2 * pad, f.height - 30 };
            DrawRectangleRounded(area, 0.05f, 6, rgb(120, 85, 30, 26));                                        // the section: a slightly deeper panel in the plate
            DrawRectangleRoundedLinesEx(area, 0.05f, 6, 1.2f, rgb(140, 105, 45, 90));
            DrawRectangleRounded(Rectangle{ area.x + 3, area.y + 2, area.width - 6, 2 }, 0.5f, 4, rgb(255, 240, 200, 60));   // its top edge catches the light
            for (size_t k = 0; k < row[s].size(); ++k)
                control(row[s][k], Vector2{ x0 + pad + cell * ((int)k % std::max(1, cols) + 0.5f), f.y + ((int)k < cols ? 66.f : 164.f) }, gold, 20);
            {   const char* lv = leverOf(headGroups[s]); const int li = lv ? findParam(lv) : -1;
                const bool off = li >= 0 && valueOf(li) < 0.5f;
                if (off) DrawRectangleRounded(area, 0.06f, 6, rgb(60, 40, 10, 70));
                sectionOff = off; }
            x += cell * cols + 2 * pad;
            {   const char* nm = page == 2 && s == 2 ? "GUITAR + STACK" : headGroups[s]; const float cx = (x0 + x) * 0.5f - (page == 0 && s == 2 ? 40.f : 0.f);
                text(nm, cx, f.y + 14, 14, rgb(70, 45, 15));   // left of the depth switch
                if (sectionOff) text("OFF", cx + MeasureTextEx(gFont, nm, 14, 0.84f).x * 0.5f + 20, f.y + 15, 11, rgb(160, 55, 25)); }   // its switch is off
            if (s < 2) x += gap;   // the gap between two sections (their panels make the line between them)
        }
    };
    knobs(face, 0, face.x + 140);
    for (int d = 2; d <= headDepth; ++d) {
        const Rectangle f{ face.x, face.y + (d - 1) * kHeadPlate, face.width, 220 };
        plate(f);
        knobs(f, d - 1, f.x + 140);
    }
    };   // drawHead
    const Rectangle& head = headR;
    // a SUPER amp is on: the head is that amp, every knob held inside the range the fit found (blue arcs), the ones its real knobs
    // drive locked (red rings: turn the real amp's knobs on TONE PRESETS > SUPER). UNLOCK there frees them, the sound kept.
    const auto drawHeadL = [&](const Rectangle h) {
        drawHead(h);
        if (g->superActive >= 0 && g->superActive < g->superCount) {
            char t1[96]; std::snprintf(t1, sizeof t1, "SUPER  Inspired by %s  -  held in its ranges", g->superList[g->superActive]);
            const float w = MeasureTextEx(gFont, t1, 11, 0.6f).x + 20;
            const Rectangle band{ h.x + h.width - w - 14, h.y + 6, w, 18 };
            DrawRectangleRounded(band, 0.5f, 6, rgb(10, 16, 30, 225)); DrawRectangleRoundedLinesEx(band, 0.5f, 6, 1.5f, rgb(90, 140, 220));
            text(t1, band.x + band.width * 0.5f, band.y + 3, 11, rgb(190, 220, 255));
        }
    };
    drawHeadL(headR);
    zoomOnClick(1, headR);

    // a right-click menu or the colour palette over the board: under the mouse, they take the click (nothing beneath it reacts)
    const bool overPopup = (gBoardMenuFor >= 0 && CheckCollisionPointRec(gMouse, Rectangle{ gBoardMenuAt.x - 4, gBoardMenuAt.y - 4, 208, 82 }))
                        || (gPalFor >= 0 && CheckCollisionPointRec(gMouse, Rectangle{ gPalAt.x - 4, gPalAt.y - 4, 4 * 30 + 20, 4 * 30 + 52 }));
    const bool keepNoInput = gNoInput; if (overPopup) gNoInput = true;
    // ── Pedalboard: the whole signal chain, in order, the amp a card in it ──
    const float cabW = colW;      // 18 controls, three a row
    const Rectangle board{ x0, head.y + head.height + 16, head.width, AH - 16 - (head.y + head.height + 16) };
    const Rectangle under{ colX, toneD.y + toneD.height + 14, colW, AH - 16 - (toneD.y + toneD.height + 14) };   // the CPU meter
    DrawRectangleRounded(under, 0.03f, 8, rgb(36, 36, 40));
    DrawRectangleRounded(board, 0.02f, 8, rgb(36, 36, 40));
    for (float yy = board.y + 24; yy < board.y + board.height - 8; yy += 26)   // velcro rails
        DrawRectangle((int)board.x + 10, (int)yy, (int)board.width - 20, 14, rgb(28, 28, 31));
    std::vector<Unit> all = unitsOf("PEDALS", true);
    for (const Unit& u : unitsOf("EFFECTS", true)) all.push_back(u);
    // Which pedal a unit is: its first control's name up to the "_" ("boost_type" is the overdrive).
    const auto keyOf = [&](const Unit& u) -> std::string {
        const std::string n = g->params[u.params[0]].name;
        if (n.rfind("boost", 0) == 0) return "od";
        return n.substr(0, n.find('_'));
    };
    struct Slot { std::string key; int unit; int full; };   // full: the position in the whole chain (the engine's order)
    std::vector<Slot> chain, every;                          // chain: only what is on the pedalboard; every: all pedals (the menu)
    if (g->chainCount > 0) {
        for (int k = 0; k < g->chainCount && k < fxui::kMaxChain; ++k) {
            const std::string key = g->chainKey[k];
            int unit = -1;
            for (size_t u = 0; u < all.size(); ++u) if (keyOf(all[u]) == key) unit = (int)u;
            if (key == "amp" || unit >= 0) { every.push_back({ key, unit, k }); if (g->boardOn[k]) chain.push_back({ key, unit, k }); }
        }
    } else for (size_t u = 0; u < all.size(); ++u) { chain.push_back({ keyOf(all[u]), (int)u, (int)u }); every.push_back(chain.back()); }
    { static bool once = false;   // test hook: LEPP_FXUI_ZOOM=<pedal key> opens that pedal large at start (screenshots)
      if (!once && !every.empty()) { once = true; if (const char* z = std::getenv("LEPP_FXUI_ZOOM")) for (const Slot& s : every) if (s.key == z) zoomIdx = s.full; } }
    const auto colorOf = [&](const std::string& k) {
        static const std::pair<const char*, Color> c[] = {
            { "comp", rgb(40, 90, 170) }, { "wah", rgb(30, 30, 34) }, { "od", rgb(30, 140, 70) }, { "fuzz", rgb(170, 40, 40) },
            { "oct", rgb(200, 150, 30) }, { "mod", rgb(120, 60, 160) }, { "delay", rgb(30, 160, 170) }, { "reverb", rgb(90, 90, 100) },
            { "ngate", rgb(60, 60, 66) }, { "cboost", rgb(210, 200, 60) }, { "tuner", rgb(24, 24, 28) }, { "vol", rgb(70, 70, 76) },
            { "whammy", rgb(190, 30, 60) }, { "harm", rgb(60, 120, 200) }, { "envf", rgb(220, 110, 30) }, { "vibe", rgb(110, 40, 120) },
            { "rotary", rgb(140, 90, 50) }, { "ring", rgb(40, 140, 120) }, { "crush", rgb(120, 140, 40) }, { "tape", rgb(150, 120, 80) },
            { "shim", rgb(110, 150, 210) }, { "acou", rgb(176, 124, 72) }, { "talk", rgb(200, 60, 130) },
            { "sinh", rgb(24, 34, 78) }, { "dop", rgb(80, 196, 222) },
            { "fold", rgb(30, 80, 120) }, { "cheb", rgb(52, 64, 140) }, { "zpl", rgb(22, 100, 128) },   // the math pedals: blues and violets
            { "lor", rgb(150, 44, 96) }, { "gli", rgb(205, 84, 40) }, { "grn", rgb(64, 138, 84) }, { "spc", rgb(94, 156, 176) }, { "string", rgb(124, 94, 54) }, { "cor", rgb(166, 164, 62) },   // chaos and texture
            { "htr", rgb(122, 80, 52) }, { "swl", rgb(72, 112, 152) }, { "revdly", rgb(104, 82, 144) }, { "drop", rgb(62, 62, 114) }, { "dist", rgb(150, 24, 24) }, { "chorus", rgb(20, 120, 140) }, { "fshift", rgb(110, 60, 160) }, { "tzf", rgb(150, 90, 20) }, { "ladder", rgb(170, 60, 40) }, { "box", rgb(120, 128, 96) }, { "apan", rgb(40, 110, 150) }, { "loop", rgb(150, 40, 60) }, { "bbd", rgb(100, 70, 30) }, { "opto", rgb(190, 175, 140) }, { "ph90", rgb(220, 120, 20) }, { "under", rgb(42, 36, 64) }, { "bells", rgb(184, 29, 42) }, { "sleigh", rgb(122, 20, 20) }, { "crooner", rgb(31, 74, 46) }, { "snow", rgb(216, 230, 242) }, { "frost", rgb(111, 183, 214) }, { "drums", rgb(46, 48, 56) }, { "engine", rgb(150, 34, 24) }, { "rpm", rgb(96, 22, 22) }, { "rain", rgb(106, 44, 145) } };   // sinh(z): midnight blue (the complex plane), doppler: sky
        for (const auto& e : c) if (k == e.first) return e.second;
        return rgb(80, 80, 86);
    };
    // the player's colour if set, else the pedal's own
    const auto colorFor = [&](const Slot& s) { const uint32_t c = s.full >= 0 && s.full < fxui::kMaxChain ? g->pedalColor[s.full] : 0u;
        return c ? rgb((int)((c >> 16) & 255), (int)((c >> 8) & 255), (int)(c & 255)) : colorOf(s.key); };
    text("IN  >  left to right, row by row  >  OUT.   Drag to move, click to see it large, right-click a pedal: its colour, or remove it. Drag pedals in from the menu on the left.", board.x + 16, board.y + 5, 12, rgb(170, 170, 178), -1);
    const int n = (int)chain.size();
    // One board in the shape of an L: the rows that pass below the cabinet are simply longer, they carry on to the right
    // under it. One pedal size for all: the largest at which every pedal fits (a fixed shape, capped so a few pedals do
    // not grow huge). Fewer pedals: they grow; more: they shrink.
    // The pedals live on the board only (the space under the cabinet is the CPU panel). One size for all: as large as fits,
    // capped so a few pedals do not grow huge; more pedals, smaller, down to a floor.
    constexpr float kAspect = 2.3f, kMaxAspect = 2.65f, kMaxPw = 210.f, kMinPw = 28.f, gap = 8.f;
    float pw = kMinPw, ph = kMinPw * kAspect; int perRow = 1, boardRows = 1;
    const float bw = board.width - 16, bh = board.height - 30;   // the board's edge: the title line on top, a thin rim round the rest
    float by = board.y + 22;
    for (float w = kMaxPw; w >= kMinPw; w -= 0.5f) {
        const float h = w * kAspect;
        const int c = std::max(1, (int)((bw + gap) / (w + gap))), r = std::max(1, (int)((bh + gap) / (h + gap)));
        pw = w; ph = h; perRow = c; boardRows = r;
        if (c * r >= n) break;
    }
    // they sit in the middle of the board, not crowded into its top-left corner
    const int usedCols = std::min(perRow, std::max(1, n)), usedRows = std::max(1, (n + perRow - 1) / perRow);
    // a crowded board: the pedals grow taller (up to a slightly longer shape) to fill its height, no empty band top and bottom
    if (usedRows > 1) ph = std::max(ph, std::min(pw * kMaxAspect, (bh - (usedRows - 1) * gap) / usedRows));
    by += std::max(0.f, (bh - (usedRows * (ph + gap) - gap)) * 0.5f);
    const float bx = board.x + 8 + (bw - (usedCols * (pw + gap) - gap)) * 0.5f;
    const auto slotRect = [&](int k) { const int r = k / perRow, c = k % perRow; return Rectangle{ bx + c * (pw + gap), by + r * (ph + gap), pw, ph }; };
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
    gSideDropFull = -1;   // a mini pedal from the menu over the board: it goes in front of the nearest place (after the last one, past it)
    if (gSideDrag >= 0 && gSideMoved && CheckCollisionPointRec(gMouse, board) && n > 0) {
        float best = 1e9f; int bk = 0;
        for (int k = 0; k < n; ++k) { const Rectangle r = slotRect(k); const float dx = gMouse.x - (r.x + r.width * 0.5f), dy = gMouse.y - (r.y + r.height * 0.5f), d = dx * dx + dy * dy; if (d < best) { best = d; bk = k; } }
        const Rectangle r = slotRect(bk); const bool after = gMouse.x > r.x + r.width * 0.5f;
        gSideDropFull = chain[(size_t)bk].full + (after ? 1 : 0); gSideDropRect = Rectangle{ after ? r.x + r.width + 2 : r.x - 6, r.y, 4, r.height };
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
        } else {   // one layout for every pedal (150 wide), scaled to the size it has on the board: knobs and print grow and shrink with it
            constexpr float kLW = 150.f; const float k = r.width / kLW;
            Camera2D zc = gCam; zc.target = Vector2{ 0, 0 }; zc.offset = GetWorldToScreen2D(Vector2{ r.x, r.y }, gCam); zc.zoom = gCam.zoom * k;
            EndMode2D(); BeginMode2D(zc);
            const Vector2 keepMouse = gMouse; const Camera2D keepCam = gCam;
            gMouse = GetScreenToWorld2D(uiMouse(), zc); gCam = zc;
            drawPedal(all[(size_t)s.unit], Rectangle{ 0, 0, kLW, r.height / k }, colorFor(s), s.key == "tuner", s.key.c_str());
            gMouse = keepMouse; gCam = keepCam;
            EndMode2D(); BeginMode2D(gCam);
        }
    };
    for (int k = 0; k < n; ++k) {
        const Rectangle r = slotRect(k);
        if (shown[k] == dragFrom) {   // the gap it would land in
            DrawRectangleRounded(r, 0.08f, 8, rgb(255, 200, 80, 30));
            DrawRectangleRoundedLinesEx(r, 0.08f, 8, 2.f, rgb(255, 200, 80));
            continue;
        }
        drawSlot(shown[k], r);
        {   // right-click a pedal's body (not a control): a menu with REMOVE FROM PEDALBOARD (on or off; the amp stays)
            const Slot& s = chain[(size_t)shown[k]];
            if (dragFrom < 0 && gActive < 0 && gHot < 0 && !gUiHot && gPalFor < 0 && s.key != "amp" && hit(r) && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) { gBoardMenuFor = s.full; gBoardMenuAt = gMouse; }
        }
        // grab a pedal by its body: not on a knob, a selector or a footswitch
        if (dragFrom < 0 && gActive < 0 && gHot < 0 && !gUiHot && gBoardMenuFor < 0 && gPalFor < 0 && hit(r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {   // (a menu or the palette open: its click is its own)
            dragFrom = shown[k]; grabOff = gMouse; moved = false;
        }
    }
    if (const char* e = std::getenv("LEPP_FXUI_BOARDMENU")) { static bool once = false; if (!once && n > 2) { once = true; gBoardMenuFor = chain[(size_t)std::min(n - 1, std::atoi(e))].full; const Rectangle r0 = slotRect(std::min(n - 1, std::atoi(e))); gBoardMenuAt = Vector2{ r0.x + r0.width * 0.5f, r0.y + 40 }; } }   // test hook (screenshots)
    gNoInput = keepNoInput;
    if (gSideDropFull >= 0) DrawRectangleRounded(gSideDropRect, 0.5f, 4, rgb(255, 200, 80));   // where the dragged mini pedal will land
    if (dragFrom >= 0) {
        const Rectangle home = slotRect(dragFrom);
        const Rectangle at{ gMouse.x - (grabOff.x - home.x), gMouse.y - (grabOff.y - home.y), pw, ph };
        gNoInput = true;
        drawSlot(dragFrom, at);
        DrawRectangleRounded(at, 0.08f, 8, rgb(36, 36, 40, 120));   // faded
        gNoInput = false;
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            // the engine moves in its WHOLE chain: board places map to the whole chain's positions (pedals off the board keep theirs)
            if (moved && dropAt >= 0 && dropAt != dragFrom) pushCmd(fxui::AmpMove, chain[(size_t)dragFrom].full, chain[(size_t)dropAt].full);
            else if (!moved && chain[(size_t)dragFrom].key != "amp") zoomIdx = chain[(size_t)dragFrom].full;   // a click, not a drag: open it large
            dragFrom = -1;
        }
    }

    // ── Under the cabinet: the CPU meter, the rate unit's sister. Only what really runs is listed, each part as measured on
    // the audio thread: the amp, every pedal that is switched on (or still fading), the cabinet, and the output stage (the
    // volume, the limiter, the timing itself: what is left of the module's own time). The host's work is not counted.
    {
        struct Part { std::string name; float v; };
        std::vector<Part> parts;
        for (int k = 0; k < g->chainCount && k < fxui::kMaxChain; ++k) if (g->cpuSlot[k] > 0.0f) {
            const std::string key = g->chainKey[k];
            std::string nm = key == "amp" ? std::string("AMP") : std::string(shortKey(key.c_str()));
            for (const Slot& s2 : every) if (s2.full == k && key != "amp") { if (key == "od") nm = "OVERDRIVE"; else if (s2.unit >= 0) for (int pi : all[(size_t)s2.unit].params) if (g->params[pi].kind == (uint8_t)fxui::Kind::Toggle) { nm = g->params[pi].label; break; } }
            parts.push_back({ nm, g->cpuSlot[k] });
        }
        if (g->cpuCab > 0.0f) parts.push_back({ "CABINET", g->cpuCab });
        if (g->cpuConv > 0.0f) parts.push_back({ "CONVERTERS", g->cpuConv });   // the rate unit's converters (the amp converts, not the pedals)
        if (g->cpuOther > 0.0f) parts.push_back({ "OUTPUT STAGE", g->cpuOther });
        std::sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.v > b.v; });
        const Rectangle u{ under.x + 6, under.y + 6, under.width - 12, under.height - 12 };
        DrawRectangleRounded(Rectangle{ u.x + 5, u.y + 8, u.width, u.height }, 0.04f, 8, rgb(0, 0, 0, 150));
        DrawRectangleRounded(u, 0.04f, 8, rgb(196, 194, 184));
        DrawRectangleRoundedLinesEx(u, 0.04f, 8, 2.f, rgb(120, 118, 110));
        DrawRectangleRounded(Rectangle{ u.x + 4, u.y + 4, u.width - 8, 6 }, 0.5f, 4, rgb(225, 223, 214));
        text("LEPP", u.x + 18, u.y + 12, 16, rgb(46, 46, 110), -1);
        text("CPU METER", u.x + 70, u.y + 15, 12, rgb(70, 70, 120), -1);
        const Rectangle bez{ u.x + 12, u.y + 38, u.width - 24, u.height - 60 };
        DrawRectangleRounded(bez, 0.04f, 8, rgb(72, 74, 90));
        DrawCircleV(Vector2{ bez.x + 12, bez.y + 12 }, 3.5f, rgb(230, 40, 40));
        text("ONE CORE = 100%", bez.x + bez.width * 0.5f, bez.y + 6, 10, rgb(200, 200, 210));
        const Color lcd = rgb(156, 174, 98), ink = rgb(30, 48, 26), faint = rgb(140, 158, 88);
        const Rectangle L{ bez.x + 10, bez.y + 22, bez.width - 20, bez.height - 32 };
        DrawRectangleRec(L, lcd); DrawRectangleLinesEx(L, 1, rgb(50, 60, 40));
        for (float yy = L.y + 2; yy < L.y + L.height; yy += 3) DrawLineEx(Vector2{ L.x, yy }, Vector2{ L.x + L.width, yy }, 1.f, Fade(rgb(120, 140, 70), 0.25f));   // the LCD's rows
        // the total and its history: a bar per point, in LCD blocks
        char b[48]; float pkAll = 0.f; for (int q = 0; q < fxui::kCpuPoints; ++q) pkAll = std::max(pkAll, g->cpuPeak[q]);
        std::snprintf(b, sizeof b, "TOTAL %5.1f%%", g->cpuNow * 100.f); text(b, L.x + 8, L.y + 6, 15, ink, -1);
        std::snprintf(b, sizeof b, "WORST BLOCK %5.1f%%", pkAll * 100.f); text(b, L.x + L.width - 8, L.y + 8, 11, ink, 1);
        std::snprintf(b, sizeof b, "%s   PEDALS LOADED %d / %d", g->quality ? "ECO" : "HQ", g->pedalsMade, g->pedalsTotal); text(b, L.x + 8, L.y + L.height - 15, 10, ink, -1);
        const bool compact = L.height < 200.f;   // a short meter: the total and the biggest parts, no history graph
        const Rectangle gr{ L.x + 8, L.y + 28, L.width - 16, compact ? 0.f : std::min(90.f, L.height * 0.25f) };
        if (!compact) DrawRectangleLinesEx(gr, 1, faint);
        if (!compact) { const float scale = std::max(0.1f, std::ceil(pkAll * 1.25f * 10.f) / 10.f); const int cols = (int)(gr.width / 4);
          for (int c2 = 0; c2 < cols; ++c2) {
              const int q = fxui::kCpuPoints - cols + c2; if (q < 0) continue;
              const int on = (int)std::lround(std::clamp(g->cpuAvg[q] / scale, 0.f, 1.f) * (gr.height - 4) / 4);
              for (int r2 = 0; r2 < on; ++r2) DrawRectangleRec(Rectangle{ gr.x + 2 + c2 * 4.f, gr.y + gr.height - 5 - r2 * 4.f, 3, 3 }, ink);
          }
          std::snprintf(b, sizeof b, "%.0f%%", scale * 100.f); text(b, gr.x + gr.width - 3, gr.y + 2, 9, ink, 1); }
        // part by part: segmented bars (full = the largest part)
        float topV = 1e-6f; for (const Part& q : parts) topV = std::max(topV, q.v);
        const float y0 = gr.y + gr.height + (compact ? 0.f : 10.f), rowH = compact ? 17.f : 19.f; const int rows = std::max(0, (int)((L.y + L.height - 18 - y0) / rowH));
        if (parts.empty()) text("ALL QUIET", L.x + L.width * 0.5f, y0 + 6, 13, ink);
        for (int i2 = 0; i2 < (int)parts.size() && i2 < rows; ++i2) {
            const Part& q = parts[(size_t)i2]; const float y = y0 + i2 * rowH;
            std::string nm = q.name; if (nm.size() > 13) nm = nm.substr(0, 13);
            text(nm.c_str(), L.x + 8, y + 2, 11, ink, -1);
            const float bx2 = L.x + 98, bw2 = L.width - 98 - 56; const int segs = (int)(bw2 / 5), lit = (int)std::lround(segs * q.v / topV);
            for (int k2 = 0; k2 < segs; ++k2) DrawRectangleRec(Rectangle{ bx2 + k2 * 5.f, y + 3, 4, rowH - 8 }, k2 < lit ? ink : faint);
            std::snprintf(b, sizeof b, "%.2f%%", q.v * 100.f); text(b, L.x + L.width - 8, y + 2, 11, ink, 1);
        }
        if ((int)parts.size() > rows) { std::snprintf(b, sizeof b, "+%d MORE", (int)parts.size() - rows); text(b, L.x + L.width - 8, L.y + L.height - 15, 10, ink, 1); }   // right, beside the footer
    }

    // ── Cabinet panel: the speaker, its controls two a row ──
    const Rectangle cabR{ colX, topY, cabW, cabH };
    const auto drawCab = [&](const Rectangle cab) {
    tile(gTolex, cab);
    DrawRectangleLinesEx(cab, 3, rgb(40, 40, 42));
    const Rectangle cloth{ cab.x + 12, cab.y + 12, cab.width - 24, 96 };
    {   const float pulse = std::clamp(g->meterOut, 0.f, 1.f) * 3.f;   // the speakers move with the output
        const int ei = findParam("cab_enclosure");
        static const int conesOf[8] = { 1, 2, 4, 2, 8, 4, 1, 4 };   // 1x12, 2x12, 4x12, open back, 8x10, 4x12 big, 1x12 open, 4x10 open
        grilleCloth(cloth, ei >= 0 ? conesOf[std::clamp((int)std::lround(valueOf(ei)), 0, 7)] : 1, pulse); }
    text("CABINET", cab.x + 70, cloth.y + cloth.height + 8, 15, rgb(225, 210, 170));
    // DEPTH 1: the speaker, enclosure and mics (CABINET); 2 adds a plate with the rest of CAB+ (polarity, alignment, pans, the
    // speaker's compression and shifts, the room's air); 3 adds the IR slots with their mode and blends
    depthSwitch(cab.x + 170, cloth.y + cloth.height + 6, cabDepth, rgb(225, 210, 170), rgb(225, 210, 170), rgb(40, 34, 26));
    std::vector<int> cabParams, cabMore, cabIr;
    for (const Unit& u : unitsOf("CABINET", false)) cabParams = u.params;
    for (const Unit& u : unitsOf("CAB+", false)) for (int pi : u.params) {
        const std::string nm = g->params[pi].name;
        (nm == "cab_mode" || nm == "ir_blend" || nm == "ir_mix" ? cabIr : cabMore).push_back(pi);
    }
    const Color cabPlate = rgb(210, 200, 175);
    // a plate of knobs, `per` a row; the knob's size from the row: the scale above and the name below must fit in one row,
    // so a name never meets the ticks of the knob under it. Tight rows lose the 0-10 numbers, not the names.
    const auto grid = [&](const std::vector<int>& ps, Rectangle cp, int per, float spare) {
        if (ps.empty()) return;
        const float cw = cp.width / per, rh = std::min(96.f, cp.height / (std::max(1.f, std::ceil(ps.size() / (float)per)) + spare));
        const bool keepN = gKnobNumbers, keep3 = gStyle3D; const float keepW = gLabelW;
        gStyle3D = true; gKnobNumbers = false; gLabelW = cw - 8.f;
        const float r = std::clamp(std::min((rh - 36.f) / 2.f, (rh - 42.f) / 1.55f), 9.f, 17.f);
        const float lift = r * 0.25f;   // the centre sits a little high: the names below take more room than the ticks above
        for (size_t k = 0; k < ps.size(); ++k)
            control(ps[k], Vector2{ cp.x + cw * ((int)k % per + 0.5f), cp.y + rh * 0.5f - lift + ((int)k / per) * rh }, cabPlate, r);
        gStyle3D = keep3; gKnobNumbers = keepN; gLabelW = keepW;
    };
    const float base = cab.y + 560;   // where depth 1 ends
    {   const Rectangle cp{ cab.x + 12, cloth.y + cloth.height + 34, cab.width - 24, base - (cloth.y + cloth.height + 34) - 12 };
        DrawRectangleRec(cp, cabPlate);
        grid(cabParams, cp, cabParams.size() > 12 ? 3 : 2, 0.45f);
        { const int li = findParam("cab_on"); if (li >= 0 && valueOf(li) < 0.5f) { DrawRectangleRec(cp, rgb(40, 34, 24, 80)); text("CABINET OFF", cp.x + cp.width * 0.5f, cp.y + cp.height - 16, 12, rgb(150, 55, 25)); } } }   // its switch off: the area washed
    if (cabDepth >= 2) {
        const Rectangle cp{ cab.x + 12, base - 2, cab.width - 24, kCabPlate2 - 10 };
        DrawRectangleRec(cp, cabPlate);
        DrawLineEx(Vector2{ cp.x + 8, cp.y + 1 }, Vector2{ cp.x + cp.width - 8, cp.y + 1 }, 1.f, rgb(150, 140, 120));
        grid(cabMore, cp, cabMore.size() > 16 ? 5 : 4, 0.45f);
        { const int li = findParam("sec_cabplus"); if (li >= 0 && valueOf(li) < 0.5f) { DrawRectangleRec(cp, rgb(40, 34, 24, 80)); text("CAB+ OFF", cp.x + cp.width * 0.5f, cp.y + cp.height - 16, 12, rgb(150, 55, 25)); } }
    }
    if (cabDepth >= 3) {   // the two IR slots: LOAD opens a file picker (in the amp), the name shows what is loaded, x empties the slot
        Rectangle cp{ cab.x + 12, base + kCabPlate2 - 2, cab.width - 24, kCabPlate3 - 10 };
        DrawRectangleRec(cp, cabPlate);
        DrawLineEx(Vector2{ cp.x + 8, cp.y + 1 }, Vector2{ cp.x + cp.width - 8, cp.y + 1 }, 1.f, rgb(150, 140, 120));
        for (int w = 0; w < 2; ++w) {
            const Rectangle slot{ cp.x + 6, cp.y + 6 + w * 26.f, cp.width - 12, 22 };
            DrawRectangleRounded(slot, 0.3f, 6, rgb(40, 36, 30));
            const Rectangle load{ slot.x + 2, slot.y + 2, 54, 18 }, clr{ slot.x + slot.width - 22, slot.y + 2, 20, 18 };
            DrawRectangleRounded(load, 0.3f, 6, hit(load) ? rgb(250, 200, 110) : rgb(220, 170, 80));
            text(w ? "IR B" : "IR A", load.x + load.width * 0.5f, load.y + 3, 11, rgb(30, 22, 10));
            const char* nm = g->irName[w][0] ? g->irName[w] : "(empty: click to load a .wav)";
            text(nm, load.x + load.width + 8, slot.y + 5, 11, g->irName[w][0] ? rgb(240, 225, 190) : rgb(150, 140, 120), -1);
            if (hit(load) || hit(clr)) gUiHot = true;
            if (hit(load) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pushCmd(fxui::AmpIrPick, w);
            if (g->irName[w][0]) { text("x", clr.x + 10, clr.y + 2, 13, hit(clr) ? rgb(255, 120, 100) : rgb(200, 170, 150)); if (hit(clr) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pushCmd(fxui::AmpIrClear, w); }
        }
        cp.y += 58; cp.height -= 58;
        grid(cabIr, cp, 3, 0.25f);
    }

    // ── Tap tempo footswitch (or Space) ──
    const Vector2 tap{ cab.x + cab.width - 34, cloth.y + cloth.height + 18 };
    static int flash = 0;
    DrawCircleGradient(tap, 14, rgb(235, 235, 240), rgb(100, 100, 108));
    DrawRing(tap, 10, 14, 0, 360, 32, rgb(80, 80, 86));
    if (flash > 0) { DrawCircleGradient(tap, 24, rgb(80, 200, 255, 120), rgb(0, 0, 0, 0)); --flash; }
    text("TAP", tap.x - 34, tap.y - 7, 12, rgb(225, 210, 170));
    if (hitCircle(tap, 16)) gUiHot = true;
    if (hitCircle(tap, 16) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { g->tapCount = g->tapCount + 1; flash = 8; }
    };   // drawCab
    drawCab(cabR);
    zoomOnClick(2, cabR);

    // ── The pedal menu (left): every pedal; click puts it on / takes it off the board, right-click picks its colour ──
    const auto titleOf = [&](const Slot& s) -> std::string {
        if (s.key == "od") return "OVERDRIVE";
        if (s.unit >= 0) for (int i : all[(size_t)s.unit].params) if (g->params[i].kind == (uint8_t)fxui::Kind::Toggle) return g->params[i].label;
        return shortKey(s.key.c_str());
    };
    gNoInput = zoomOpen || gGuideOpen || panelZoom != 0;
    static int tab = 0, scroll = 0; int& palFor = gPalFor; Vector2& palAt = gPalAt;
    static char search[32] = ""; static bool searchFocus = false;
    static std::map<std::string, bool> catOpen;
    { static bool once = false; if (!once) { once = true;   // test hooks: a search, an open category
        if (const char* q = std::getenv("LEPP_FXUI_SEARCH")) strncpy_s(search, q, _TRUNCATE);
        if (const char* c = std::getenv("LEPP_FXUI_CAT")) catOpen[c] = true; } }
    if (!zoomOpen && !gGuideOpen && (CheckCollisionPointRec(gMouse, side) || (sideOpen && CheckCollisionPointRec(gMouse, sideWide)) || (palFor >= 0 && gPalFromSide) || searchFocus) && !(gSideDrag >= 0 && gSideMoved)) sideOpen = true;   // (a mini pedal being dragged: the menu steps aside for the board)
    else if (!sideForce) sideOpen = false;
    if (!sideOpen) {   // closed: a strip with the words down it
        DrawRectangleRounded(side, 0.3f, 8, rgb(26, 26, 30));
        DrawRectangleRoundedLinesEx(side, 0.3f, 8, 1.5f, rgb(70, 70, 78));
        for (int k = 0; k < 3; ++k) DrawRectangle((int)(side.x + 9), (int)(side.y + 14 + k * 7), 16, 3, rgb(170, 170, 180));
        const char* word = "PEDALS  PRESETS  GUIDE";
        for (int k = 0; word[k]; ++k) { const char ch[2] = { word[k], 0 }; text(ch, side.x + side.width * 0.5f, side.y + 50 + k * 17, 14, rgb(170, 170, 180)); }
    } else {
    // Categories, in the order a signal usually meets them. A pedal not listed lands in OTHER.
    const auto catOf = [](const std::string& k) -> const char* {
        static const std::pair<const char*, const char*> m[] = {
            { "tuner", "UTILITY" }, { "loop", "UTILITY" }, { "vol", "UTILITY" }, { "rpm", "UTILITY" },
            { "comp", "DYNAMICS" }, { "opto", "DYNAMICS" }, { "ngate", "DYNAMICS" }, { "swl", "DYNAMICS" },
            { "od", "DRIVE" }, { "fuzz", "DRIVE" }, { "dist", "DRIVE" }, { "cboost", "DRIVE" }, { "crush", "DRIVE" },
            { "wah", "FILTER" }, { "envf", "FILTER" }, { "talk", "FILTER" }, { "ladder", "FILTER" }, { "acou", "FILTER" },
            { "oct", "PITCH" }, { "under", "PITCH" }, { "bells", "CHRISTMAS" }, { "sleigh", "CHRISTMAS" }, { "crooner", "CHRISTMAS" }, { "snow", "CHRISTMAS" }, { "frost", "CHRISTMAS" }, { "whammy", "PITCH" }, { "harm", "PITCH" }, { "drop", "PITCH" },
            { "mod", "MODULATION" }, { "chorus", "MODULATION" }, { "vibe", "MODULATION" }, { "rotary", "MODULATION" }, { "ph90", "MODULATION" },
            { "tzf", "MODULATION" }, { "apan", "MODULATION" }, { "htr", "MODULATION" }, { "ring", "MODULATION" }, { "fshift", "MODULATION" }, { "dop", "MODULATION" },
            { "delay", "DELAY & SPACE" }, { "tape", "DELAY & SPACE" }, { "bbd", "DELAY & SPACE" }, { "revdly", "DELAY & SPACE" },
            { "reverb", "DELAY & SPACE" }, { "shim", "DELAY & SPACE" }, { "box", "DELAY & SPACE" },
            { "sinh", "MATH" }, { "fold", "MATH" }, { "cheb", "MATH" }, { "zpl", "MATH" }, { "lor", "MATH" },
            { "gli", "TEXTURE" }, { "grn", "TEXTURE" }, { "spc", "TEXTURE" }, { "string", "TEXTURE" }, { "cor", "TEXTURE" }, { "engine", "GENERATORS (play by themselves)" }, { "rain", "GENERATORS (play by themselves)" }, { "drums", "GENERATORS (play by themselves)" } };
        for (const auto& e : m) if (k == e.first) return e.second;
        return "OTHER";
    };
    static const char* cats[] = { "UTILITY", "DYNAMICS", "DRIVE", "FILTER", "PITCH", "MODULATION", "DELAY & SPACE", "MATH", "TEXTURE", "GENERATORS (play by themselves)", "CHRISTMAS", "OTHER" };
    const Rectangle sw = sideWide;
    DrawRectangleRounded(Rectangle{ sw.x + 4, sw.y + 6, sw.width, sw.height }, 0.02f, 8, rgb(0, 0, 0, 150));
    DrawRectangleRounded(sw, 0.02f, 8, rgb(26, 26, 30));
    DrawRectangleRoundedLinesEx(sw, 0.02f, 8, 1.5f, rgb(70, 70, 78));
    // presets and the guide
    const float bw = (sw.width - 24) * 0.5f;
    if (pillButton(Rectangle{ sw.x + 8, sw.y + 10, bw, 26 }, gPresetsOpen ? "CLOSE PRESETS" : "PRESETS", gPresetsOpen, rgb(120, 200, 255))) { gPresetsOpen = !gPresetsOpen; searchFocus = false; }
    if (pillButton(Rectangle{ sw.x + 16 + bw, sw.y + 10, bw, 26 }, "GUIDE / HELP", false, rgb(255, 210, 110))) { if (!fxuiOpenManual()) gGuideOpen = true;   // the full manual in its own window; the built-in guide if it is missing
         gGuideScroll = 0.f; gPresetsOpen = false; searchFocus = false; }
    text("PEDALS", sw.x + sw.width * 0.5f, sw.y + 46, 16, rgb(235, 235, 240));
    // the search field: click it and type; Esc clears
    const Rectangle sf{ sw.x + 8, sw.y + 70, sw.width - 16, 26 };
    DrawRectangleRounded(sf, 0.3f, 6, rgb(10, 11, 13));
    DrawRectangleRoundedLinesEx(sf, 0.3f, 6, 1.5f, searchFocus ? rgb(120, 200, 255) : rgb(70, 70, 78));
    DrawCircleLines((int)(sf.x + 14), (int)(sf.y + 12), 5, rgb(150, 150, 160));
    DrawLineEx(Vector2{ sf.x + 18, sf.y + 16 }, Vector2{ sf.x + 22, sf.y + 20 }, 2.f, rgb(150, 150, 160));
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !gNoInput) { if (CheckCollisionPointRec(gMouse, sf)) { searchFocus = true; gPresetsOpen = false; } else searchFocus = false; }
    if (searchFocus) {
        for (int ch = GetCharPressed(); ch > 0; ch = GetCharPressed()) { const size_t len = std::strlen(search); if (ch >= 32 && ch < 127 && len + 1 < sizeof(search)) { search[len] = (char)ch; search[len + 1] = 0; } }
        if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && search[0]) search[std::strlen(search) - 1] = 0;
        if (IsKeyPressed(KEY_ESCAPE)) { search[0] = 0; searchFocus = false; }
    }
    { const bool caret = searchFocus && std::fmod(GetTime(), 1.0) < 0.5; char shownS[40]; sprintf_s(shownS, "%s%s", search, caret ? "|" : "");
      text(search[0] || caret ? shownS : "search pedals", sf.x + 30, sf.y + 6, 13, search[0] ? rgb(235, 235, 240) : rgb(110, 112, 120), -1);
      if (search[0] && pillButton(Rectangle{ sf.x + sf.width - 24, sf.y + 3, 20, 20 }, "x")) search[0] = 0; }
    { const char* tabs[3] = { "ALL", "ON BOARD", "OFF BOARD" };
      for (int t = 0; t < 3; ++t) { const Rectangle b{ sw.x + 8 + t * (sw.width - 16) / 3.f, sw.y + 104, (sw.width - 16) / 3.f - 4, 22 };
          if (pillButton(b, tabs[t], tab == t, rgb(120, 200, 255))) { tab = t; scroll = 0; } } }
    // the rows: a header per category (closed unless opened, or a search is on), its pedals under it
    std::string q = search; for (char& c : q) c = (char)std::tolower((unsigned char)c);
    struct Row { const Slot* s; const char* cat; int count; };
    std::vector<Row> rows;
    for (const char* cat : cats) {
        std::vector<const Slot*> in;
        for (const Slot& s : every) {
            if (s.key == "amp" || std::strcmp(catOf(s.key), cat) != 0) continue;
            const bool on = g->boardOn[s.full] != 0;
            if (!(tab == 0 || (tab == 1 && on) || (tab == 2 && !on))) continue;
            if (!q.empty()) { std::string t = titleOf(s) + " " + s.key + " " + cat; for (char& c : t) c = (char)std::tolower((unsigned char)c); if (t.find(q) == std::string::npos) continue; }
            in.push_back(&s);
        }
        if (in.empty()) continue;
        rows.push_back({ nullptr, cat, (int)in.size() });
        if (catOpen[cat] || !q.empty()) for (const Slot* s : in) rows.push_back({ s, cat, 0 });
    }
    const float lrow = 26, prow = 44, ltop = sw.y + 134, lbot = sw.y + sw.height - 74;
    const int lvis = (int)((lbot - ltop) / lrow);
    if (hit(sw)) scroll -= (int)GetMouseWheelMove() * 3;
    scroll = std::clamp(scroll, 0, std::max(0, (int)rows.size() - 1));
    if (rows.empty()) text("nothing matches", sw.x + sw.width * 0.5f, ltop + 10, 13, rgb(130, 132, 140));
    float yAt = ltop; int lastShown = scroll;   // headers are short rows, pedals tall ones (their mini pedal)
    for (int i = scroll; i < (int)rows.size(); ++i) {
        const Row& rw = rows[(size_t)i];
        const float rh = rw.s ? prow : lrow; if (yAt + rh > lbot + 1) break; const float ry = yAt; yAt += rh; lastShown = i;
        if (!rw.s) {   // a category header: click opens / closes it
            const Rectangle row{ sw.x + 6, ry, sw.width - 12, lrow - 3 };
            const bool open = catOpen[rw.cat] || !q.empty();
            DrawRectangleRounded(row, 0.3f, 6, hit(row) ? rgb(60, 60, 70) : rgb(44, 44, 52));
            const Vector2 c{ row.x + 12, row.y + row.height * 0.5f };
            if (open) DrawTriangle(Vector2{ c.x - 5, c.y - 3 }, Vector2{ c.x, c.y + 4 }, Vector2{ c.x + 5, c.y - 3 }, rgb(200, 200, 210));
            else DrawTriangle(Vector2{ c.x - 3, c.y - 5 }, Vector2{ c.x - 3, c.y + 5 }, Vector2{ c.x + 4, c.y }, rgb(200, 200, 210));
            text(rw.cat, row.x + 24, row.y + 5, 12, rgb(220, 220, 228), -1);
            char cnt[8]; sprintf_s(cnt, "%d", rw.count); text(cnt, row.x + row.width - 8, row.y + 5, 12, rgb(150, 150, 160), 1);
            if (hit(row) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && q.empty()) catOpen[rw.cat] = !catOpen[rw.cat];
            continue;
        }
        const Slot& s = *rw.s;
        const Rectangle row{ sw.x + 14, ry, sw.width - 20, prow - 4 };
        const bool on = g->boardOn[s.full] != 0, hot = hit(row), swOn = g->srOn[s.full] != 0;
        DrawRectangleRounded(row, 0.2f, 6, hot ? rgb(48, 48, 56) : rgb(32, 32, 38));
        {   // the mini pedal: its colour, two knobs, a footswitch, its LED
            const Color bc = colorFor(s); const Rectangle ic{ row.x + 5, row.y + 3, 30, row.height - 6 };
            DrawRectangleRounded(Rectangle{ ic.x + 1, ic.y + 2, ic.width, ic.height }, 0.25f, 4, rgb(0, 0, 0, 120));
            DrawRectangleRounded(ic, 0.25f, 4, bc); DrawRectangleRoundedLinesEx(ic, 0.25f, 4, 1.f, mix(bc, BLACK, 0.5f));
            for (int kk = 0; kk < 2; ++kk) { const Vector2 kc{ ic.x + 9 + kk * 12, ic.y + 9 }; DrawCircleV(kc, 4.2f, rgb(20, 20, 22)); DrawLineEx(kc, Vector2{ kc.x + 2, kc.y - 3 }, 1.f, rgb(230, 230, 230)); }
            DrawCircleV(Vector2{ ic.x + ic.width * 0.5f, ic.y + ic.height - 8 }, 4.f, rgb(190, 190, 196));
            DrawCircleV(Vector2{ ic.x + ic.width * 0.5f, ic.y + ic.height - 17 }, 2.f, swOn ? rgb(255, 60, 40) : rgb(70, 20, 20));
        }
        text(titleOf(s).c_str(), row.x + 44, row.y + 6, 13, on ? rgb(235, 235, 240) : rgb(130, 130, 138), -1);
        text(on ? (swOn ? "on the board, on" : "on the board, off") : "drag onto the board", row.x + 44, row.y + 23, 9, on ? (swOn ? rgb(110, 230, 150) : rgb(240, 170, 80)) : rgb(110, 110, 120), -1);
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { gSideDrag = s.full; gSideMoved = false; gSideGrab = gMouse; gSideDragCol = colorFor(s); gSideDragName = titleOf(s); }
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) { palFor = s.full; palAt = Vector2{ sw.x + sw.width + 8, row.y }; gPalFromSide = true; }
    }
    if ((int)rows.size() > lvis) { const float h = (lbot - ltop) * lvis / rows.size(), y = ltop + (lbot - ltop) * scroll / rows.size(); DrawRectangleRec(Rectangle{ sw.x + sw.width - 4, y, 3, h }, rgb(110, 110, 120)); }
    text("drag a pedal onto the board", sw.x + 10, lbot + 8, 11, rgb(150, 150, 160), -1);
    text("click: on / off the board   right-click: colour", sw.x + 10, lbot + 24, 11, rgb(150, 150, 160), -1);
    text("on the board, right-click a pedal: colour, remove", sw.x + 10, lbot + 40, 11, rgb(150, 150, 160), -1);
    }
    if (palFor >= 0) {   // the colour palette: 16 colours that read well under the pattern, and the pedal's own
        static const uint32_t pal[16] = { 0x1e1e22, 0xb02a2a, 0xd8641e, 0xd2b432, 0x2e8c46, 0x1e7c8c, 0x2a5aa8, 0x6a3ca0, 0xb43c82, 0x8c6a3c, 0xcfc4a6, 0x5a5a64, 0x14325a, 0x5a1414, 0x3c5a14, 0xe6e6ea };
        const Rectangle box{ palAt.x, palAt.y, 4 * 30 + 12, 4 * 30 + 44 };
        gNoInput = false;
        DrawRectangleRounded(Rectangle{ box.x + 3, box.y + 4, box.width, box.height }, 0.08f, 6, rgb(0, 0, 0, 140));
        DrawRectangleRounded(box, 0.08f, 6, rgb(40, 40, 46)); DrawRectangleRoundedLinesEx(box, 0.08f, 6, 1.5f, rgb(120, 120, 130));
        for (int i = 0; i < 16; ++i) { const Rectangle c{ box.x + 6 + (i % 4) * 30, box.y + 6 + (i / 4) * 30, 26, 26 };
            DrawRectangleRounded(c, 0.2f, 4, rgb((int)(pal[i] >> 16), (int)((pal[i] >> 8) & 255), (int)(pal[i] & 255)));
            if (hit(c)) DrawRectangleRoundedLinesEx(c, 0.2f, 4, 2.f, WHITE);
            if (hit(c) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { pushCmd(fxui::AmpColor, palFor, (int)pal[i]); palFor = -1; } }
        if (palFor >= 0 && pillButton(Rectangle{ box.x + 6, box.y + box.height - 34, box.width - 12, 26 }, "ITS OWN")) { pushCmd(fxui::AmpColor, palFor, 0); palFor = -1; }
        if (palFor >= 0 && (IsKeyPressed(KEY_ESCAPE) || (!hit(box) && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))))) palFor = -1;
    }

    if (gBoardMenuFor >= 0) {   // the pedal's menu, on top of the board: its COLOUR (the palette), REMOVE FROM PEDALBOARD
        static const char* const item[2] = { "COLOUR...", "REMOVE FROM PEDALBOARD" };
        const Rectangle m{ gBoardMenuAt.x, gBoardMenuAt.y, 200, 2 * 26 + 22 };
        DrawRectangleRounded(Rectangle{ m.x + 3, m.y + 4, m.width, m.height }, 0.12f, 6, rgb(0, 0, 0, 150));
        DrawRectangleRounded(m, 0.12f, 6, rgb(36, 36, 42)); DrawRectangleRoundedLinesEx(m, 0.12f, 6, 1.f, rgb(110, 110, 120));
        text(shortKey(g->chainKey[gBoardMenuFor]), m.x + 10, m.y + 5, 10, rgb(160, 160, 170), -1);
        int picked = -1; bool anyHot = false;
        for (int k = 0; k < 2; ++k) { const Rectangle it{ m.x + 4, m.y + 20 + k * 26, m.width - 8, 24 }; const bool hot = hit(it); anyHot |= hot; if (hot) gUiHot = true;
            if (hot) DrawRectangleRounded(it, 0.25f, 6, k ? rgb(150, 40, 36) : rgb(60, 70, 100));
            if (k == 0) DrawRectangleRounded(Rectangle{ it.x + 6, it.y + 6, 12, 12 }, 0.3f, 4, rgb(200, 120, 60));
            text(item[k], it.x + (k ? 8 : 24), it.y + 6, 11, rgb(235, 235, 240), -1);
            if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) picked = k; }
        if (picked == 0) { gPalFor = gBoardMenuFor; gPalAt = Vector2{ m.x + m.width + 6, m.y }; gPalFromSide = false; gBoardMenuFor = -1; }
        else if (picked == 1) { pushCmd(fxui::AmpBoard, gBoardMenuFor, 0); gBoardMenuFor = -1; }
        else if (IsKeyPressed(KEY_ESCAPE) || (!anyHot && !hit(m) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))) gBoardMenuFor = -1;
    }
    if (gSideDrag >= 0) {   // a mini pedal from the menu: it follows the mouse; let go on the board and it goes there (put on the board if it was not)
        if (std::fabs(gMouse.x - gSideGrab.x) > 5 || std::fabs(gMouse.y - gSideGrab.y) > 5) gSideMoved = true;
        if (gSideMoved) { const Rectangle ic{ gMouse.x - 22, gMouse.y - 32, 44, 64 };
            DrawRectangleRounded(Rectangle{ ic.x + 3, ic.y + 5, ic.width, ic.height }, 0.2f, 6, rgb(0, 0, 0, 120)); DrawRectangleRounded(ic, 0.2f, 6, Fade(gSideDragCol, 0.9f));
            DrawCircleV(Vector2{ ic.x + 14, ic.y + 14 }, 6, rgb(20, 20, 22)); DrawCircleV(Vector2{ ic.x + 30, ic.y + 14 }, 6, rgb(20, 20, 22)); DrawCircleV(Vector2{ ic.x + 22, ic.y + 50 }, 6, rgb(190, 190, 196));
            text(gSideDragName.c_str(), gMouse.x, ic.y + ic.height + 4, 11, rgb(255, 220, 140)); }
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            if (!gSideMoved) pushCmd(fxui::AmpBoard, gSideDrag, g->boardOn[gSideDrag] ? 0 : 1);   // a click: on / off the board, as before
            else if (gSideDropFull >= 0) {
                if (!g->boardOn[gSideDrag]) pushCmd(fxui::AmpBoard, gSideDrag, 1);
                const int to = gSideDropFull > gSideDrag ? gSideDropFull - 1 : gSideDropFull;   // the place, counted without the pedal itself
                if (to != gSideDrag) pushCmd(fxui::AmpMove, gSideDrag, std::clamp(to, 0, fxui::kMaxChain - 1));
            }
            gSideDrag = -1; gSideMoved = false;
        }
    }
    // ── The zoomed pedal: the same controls, large ──
    if (zoomOpen) {
        gNoInput = false;
        const Slot* z = nullptr; for (const Slot& s : every) if (s.full == zoomIdx) z = &s;
        if (!z || z->unit < 0) zoomIdx = -1;
        else {
            DrawRectangle(0, 0, (int)AW, (int)AH, rgb(0, 0, 0, 170));
            // The pedal at its own size, seen through a magnifying camera: knobs, labels and values all grow, and the mouse is
            // mapped through the same camera, so every control still works.
            // Laid out afresh for the zoom: each knob gets a cell as wide as its longest label (so no name touches the next),
            // and the body is as tall as its rows need, then the whole pedal is magnified to fill the middle of the screen.
            const Unit& zu = all[(size_t)z->unit];
            int nRest = 0; bool hasToggle = false; float widest = 0.f;
            for (int i : zu.params) {
                if (!hasToggle && g->params[i].kind == (uint8_t)fxui::Kind::Toggle) { hasToggle = true; continue; }
                ++nRest;
                widest = std::max(widest, MeasureTextEx(gFont, g->params[i].label, 12, 0.8f).x);
                if (g->params[i].kind == (uint8_t)fxui::Kind::Selector) widest = std::max(widest, 48.f);
            }
            const int zPer = z->key == "rain" ? 4 : nRest > 12 ? 5 : nRest > 9 ? 4 : std::max(1, std::min(3, nRest)), zRows = (nRest + zPer - 1) / zPer;   // crowded pedals open wide, not tall
            float lw = std::max(pw, 12.f + zPer * std::max(60.f, widest + 14.f));
            float lh = std::max(ph, 30.f + 14.f + std::max(0, zRows - 1) * 80.f + 44.f + 108.f + (z->key == "tuner" ? 80.f : z->key == "rpm" ? 200.f : 0.f));
            if (z->key == "drums") { lw = 300.f; lh = 540.f; }   // its own face, laid out at 300 x 540
            const float k = std::min({ AH * 0.86f / lh, AW * 0.62f / lw, 2.2f });   // as large as the screen allows (the main view while open)
            const float zw = lw * k, zh = lh * k;
            const Rectangle zr{ AW * 0.5f - zw * 0.5f, AH * 0.5f - zh * 0.5f, zw, zh };
            Camera2D zc = gCam; zc.target = Vector2{ 0, 0 }; zc.offset = GetWorldToScreen2D(Vector2{ zr.x, zr.y }, gCam); zc.zoom = gCam.zoom * k;
            EndMode2D(); BeginMode2D(zc);
            const Vector2 keepMouse = gMouse; const Camera2D keepCam = gCam;
            gMouse = GetScreenToWorld2D(uiMouse(), zc); gCam = zc;   // drawPedal's clipping uses gCam too
            gCtlLogOn = std::getenv("LEPP_FXUI_RECTS") != nullptr; gCtlLog.clear();
            { const Vector2 p0 = GetWorldToScreen2D(Vector2{ 0, 0 }, gCam), p1 = GetWorldToScreen2D(Vector2{ lw, lh }, gCam); if (gCtlLogOn) { gCtlLog.push_back({ -1, 'P', p0.x, p0.y, 0 }); gCtlLog.push_back({ -1, 'Q', p1.x, p1.y, 0 }); } }
            gPedalPitch = 80.f; drawPedal(zu, Rectangle{ 0, 0, lw, lh }, colorFor(*z), z->key == "tuner", z->key.c_str());
            gPedalPitch = 62.f; gCtlLogOn = false;
            gMouse = keepMouse; gCam = keepCam;
            EndMode2D(); BeginMode2D(gCam);
            // no close button: a click on the dark background (or Esc) folds it back
            if (IsKeyPressed(KEY_ESCAPE) || (!hit(zr) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && gActive < 0)) zoomIdx = -1;
            text("click anywhere outside the pedal to go back", AW * 0.5f, zr.y + zr.height + 14, 14, rgb(200, 200, 210));
        }
    }
    // ── The head, the cabinet, the rate unit or TONE PRESETS, large: the same drawing seen through a magnifying camera ──
    if (panelZoom) {
        gNoInput = false;
        const Rectangle src = panelZoom == 1 ? headR : panelZoom == 2 ? cabR : panelZoom == 3 ? unitR : toneR;
        DrawRectangle(0, 0, (int)AW, (int)AH, rgb(0, 0, 0, 170));
        const float k = std::min({ AW * 0.94f / src.width, AH * 0.86f / src.height, 2.4f });
        const Rectangle zr{ AW * 0.5f - src.width * k * 0.5f, AH * 0.5f - src.height * k * 0.5f, src.width * k, src.height * k };
        Camera2D zc = gCam; zc.target = Vector2{ src.x, src.y }; zc.offset = GetWorldToScreen2D(Vector2{ zr.x, zr.y }, gCam); zc.zoom = gCam.zoom * k;
        EndMode2D(); BeginMode2D(zc);
        const Vector2 keepMouse = gMouse; const Camera2D keepCam = gCam;
        gMouse = GetScreenToWorld2D(uiMouse(), zc); gCam = zc;
        gCtlLogOn = std::getenv("LEPP_FXUI_RECTS") != nullptr; gCtlLog.clear();
        { const Vector2 p0 = GetWorldToScreen2D(Vector2{ zr.x, zr.y }, keepCam), p1 = GetWorldToScreen2D(Vector2{ zr.x + zr.width, zr.y + zr.height }, keepCam); if (gCtlLogOn) { gCtlLog.push_back({ -1, 'P', p0.x, p0.y, 0 }); gCtlLog.push_back({ -1, 'Q', p1.x, p1.y, 0 }); } }
        if (panelZoom == 1) drawHeadL(src); else if (panelZoom == 2) drawCab(src); else if (panelZoom == 3) drawRateUnit(src); else drawTonePresets(src);
        gCtlLogOn = false;
        gMouse = keepMouse; gCam = keepCam;
        EndMode2D(); BeginMode2D(gCam);
        if (IsKeyPressed(KEY_ESCAPE) || (!CheckCollisionPointRec(gMouse, zr) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && gActive < 0)) panelZoom = 0;
        text("click anywhere outside to go back", AW * 0.5f, std::min(AH - 22.f, zr.y + zr.height + 14), 14, rgb(200, 200, 210));
    }
}

// ── The EQ rack ──────────────────────────────────────────────────────────────
constexpr float EW = 1180, EH = 560;

void fader(int i, Rectangle track) {
    const fxui::Param& p = g->params[i];
    continuousInput(i, hit(Rectangle{ track.x - 18, track.y - 10, track.width + 36, track.height + 20 }), track.height);
    const float t = knobT(p, valueOf(i));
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

// (2026-12-15) why a dimmed control is silent right now (inertNow), said on its tooltip: it is dimmed by design, waiting for its partner
const char* inertWhy(int i) {
    if (!inertNow(i)) return nullptr;
    if (sectionLeverOff(i)) return "its section lever is OFF";
    const std::string n = g->params[i].name; const std::string gr = g->params[i].group;
    static const char* const voiced[] = { "gain_pos", "in_gain", "stage_gain", "stage_invert", "gain_split", "post_gain", "stack_pos", "last_bias",
                                          "miller_hz", "cath_hz", "cath_db", "bleed_hz", "bleed_db", "pot_bright_hz", "pot_lp_hz" };
    if (n == "gain_split") return "needs the VOICED preamp and GAIN POS above 0 (at 0 both parts of the pot sit before the first tube)";
    for (const char* q : voiced) if (n == q) return "needs the VOICED preamp";
    if (n == "clean_headroom") return "only with the PREAMP off";
    if (n == "pickup_h" || n == "load_k") return "needs CABLE pF above 0";
    if (n == "pres_post") return "needs PRESENCE off 5 and the PHYSICAL power amp";
    if (n == "res_post") return "needs RESONANCE off 5 and the PHYSICAL power amp";
    if (n == "room_size") return "needs ROOM above 0";
    if (n == "zpl_r" || n == "zpl_drive") return "acts in the sin z and Moebius maps, or with DYN z^p";
    { static const char* const phys[] = { "bias_x", "pi_balance", "xfmr_drive", "xfmr_low", "xfmr_high", "xfmr_q", "pi_hz", "pres_hz", "spk_load", "spk_imp", "damping", "pwr_hard", "load_fc", "load_q" };
      for (const char* q : phys) if (n == q) return "needs the PHYSICAL power amp"; }
    if (n == "power_bias") return "needs the PHYSICAL power amp, not class A";
    if (n == "sag") return "class A draws a steady current: nothing to sag";
    if (n == "mid") return "the Deluxe circuit has no MIDDLE";
    if (n == "bass_taper") return "only in an Interacting stack with a BASS pot (not AC30)";
    if (n == "boost_tstage") return "only with TYPE Mid-hump, Blues, Distort or Treble (the Tube Screamer's tone stage; All types puts it after the last three too)";
    if (n == "boost_kdiode") return "only with TYPE Klon (its clipping diodes)";
    if (n == "boost_tone") return "needs TYPE Klon (its TREBLE) or RAT (its FILTER), or TYPE Mid-hump with TONE STAGE Circuit";
    if ((n == "boost_asym" || n == "boost_lvl") && findParam("boost_type") >= 0 && std::lround(valueOf(findParam("boost_type"))) >= 5) return "the Klon and RAT circuits have no bias knob, and their level is always matched";
    if (n == "stage_hp") return "acts only while TIGHT is under 4.7 (the later stages follow TIGHT at 90 %)";
    if (n == "treb_taper") return "only in an Interacting stack (the AC30's treble pot is audio taper already)";
    if (n == "stack_c1" || n == "stack_c2" || n == "stack_c3" || n == "stack_r4") return "only with STACK Interacting";
    if (n == "stack_morph") return "only with STACK Interacting";
    if (n == "stack_to") return "needs STACK Interacting and MORPH above 0";
    if (n == "pre_tube") return "only with TUBE Triode (the Soft clip curve has no tube type)";
    if (n == "xfmr_hyst") return "needs the PHYSICAL power amp and XFMR DRIVE above 0 (it is the memory of a saturating core)";
    if (n == "box_res") return "an open-back cabinet has no box resonance";
    if (n == "bloom") return "needs 2 or more preamp stages";
    if (n == "fuzz_bass") return "only in TYPE Classic, or with BASS CUT ON All types";
    if (n == "fuzz_bpre") return "the Classic fuzz has its BASS CUT anyway";
    if (n == "fuzz_clip" || n == "fuzz_asym") return "only in TYPE Classic";
    if (n == "fuzz_tone") return "the Germanium circuit has no tone control";
    if (n == "wah_rate") return "only in MODE LFO";
    if (n == "talk_edge") return "acts only when VOWEL + TALK runs past U";
    if (n == "reverb_tlaw") return "acts on Hall and Room";
    if (n == "dop_len") return "only in the Capture modes";
    if (n == "sinh_drive" || n == "sinh_mode" || n == "sinh_tame") return "HARM 1 (odd) is a straight line: turn HARM up";
    if (n == "ir_blend") return "needs CAB MODE IR or Both";
    if (n == "ir_mix") return "needs CAB MODE Both";
    if (n == "gate_release" || n == "gate_hold") return "needs the GATE on";
    if (n == "dist_midf") return "needs DIST MID above 0";
    if (n.rfind("mic2_", 0) == 0 || n == "mic_align" || n == "mic1_pan" || n == "mic1_flip") return "needs MIC 2 on";
    return "its section lever is OFF";
}
void drawTooltip() {
    const int i = gActive >= 0 ? gActive : gHot;
    if (i < 0) return;
    const std::string s = std::string(g->params[i].label) + "  " + fmtValue(g->params[i], valueOf(i)) + (inertWhy(i) ? std::string("   (silent now: ") + inertWhy(i) + ")" : std::string());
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

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI);   // HIGHDPI: drawn at the screen's real resolution (Windows no longer stretches a smaller picture)
    SetTraceLogLevel(LOG_WARNING);
    InitWindow((int)(DW * (DH > 760 ? 0.85f : 1.f)), (int)(DH * (DH > 760 ? 0.85f : 1.f)), g->title);
    SetWindowMinSize(480, 300);
    {   // never taller than the screen: the amp (1560 high) was cut off at the top on a 1080p display. The content scales to the window.
        const int mon = GetCurrentMonitor(), mw = GetMonitorWidth(mon), mh = GetMonitorHeight(mon);
        const float k = std::min({ 1.0f, mh > 0 ? 0.88f * mh / (float)GetScreenHeight() : 1.0f, mw > 0 ? 0.95f * mw / (float)GetScreenWidth() : 1.0f });
        if (k < 1.0f) { SetWindowSize((int)(GetScreenWidth() * k), (int)(GetScreenHeight() * k)); SetWindowPosition((int)((mw - GetScreenWidth()) / 2), 30); }
        if (const char* ws = std::getenv("LEPP_FXUI_WINSIZE")) { int w = 0, h = 0; if (std::sscanf(ws, "%dx%d", &w, &h) == 2 && w > 0 && h > 0) SetWindowSize(w, h); }   // test hook: screenshots at a chosen size
    }
    SetTargetFPS(60);
    {   // ASCII, accents and Greek: device names can be in any of them
        std::vector<int> cp;
        for (int c = 32; c < 127; ++c) cp.push_back(c);
        for (int c = 0xA0; c < 0x180; ++c) cp.push_back(c);
        for (int c = 0x370; c < 0x400; ++c) cp.push_back(c);
        gGlyphSet = cp;
        // a distance-field atlas (sharp at every size); the plain one if that fails
        int bytes = 0; unsigned char* ttf = LoadFileData("C:/Windows/Fonts/segoeuib.ttf", &bytes);
        if (ttf && bytes > 0) {
            constexpr int kBase = 48;
            gFont.baseSize = kBase; gFont.glyphCount = (int)cp.size(); gFont.glyphPadding = 0;
            int got = 0;
#if defined(RAYLIB_VERSION_MAJOR) && (RAYLIB_VERSION_MAJOR > 5 || (RAYLIB_VERSION_MAJOR == 5 && RAYLIB_VERSION_MINOR > 5))
            gFont.glyphs = LoadFontData(ttf, bytes, kBase, cp.data(), (int)cp.size(), FONT_SDF, &got);
#else   // raylib 5.5 has no glyph-count out-parameter: every requested glyph is returned
            gFont.glyphs = LoadFontData(ttf, bytes, kBase, cp.data(), (int)cp.size(), FONT_SDF);
            got = gFont.glyphs ? (int)cp.size() : 0;
#endif
            if (gFont.glyphs && got > 0) {
                gFont.glyphCount = got;
                Image atlas = GenImageFontAtlas(gFont.glyphs, &gFont.recs, got, kBase, 0, 1);
                gFont.texture = LoadTextureFromImage(atlas); UnloadImage(atlas);
                SetTextureFilter(gFont.texture, TEXTURE_FILTER_BILINEAR);
                static const char* fs =
                    "#version 330\n"
                    "in vec2 fragTexCoord; in vec4 fragColor; uniform sampler2D texture0; uniform vec4 colDiffuse; out vec4 finalColor;\n"
                    "void main() { float d = texture(texture0, fragTexCoord).a; float w = max(fwidth(d), 1e-4) * 0.75;\n"
                    "  float a = smoothstep(0.5 - w, 0.5 + w, d); finalColor = vec4(fragColor.rgb, fragColor.a * a) * colDiffuse; }\n";
                gSdf = LoadShaderFromMemory(nullptr, fs);
                gSdfOn = gSdf.id != 0 && gSdf.id != rlGetShaderIdDefault();
            }
            UnloadFileData(ttf);
        }
        if (!gSdfOn) {
            if (gFont.texture.id) UnloadFont(gFont);
            gFont = LoadFontEx("C:/Windows/Fonts/segoeuib.ttf", 48, cp.data(), (int)cp.size());
            if (gFont.texture.id != 0 && gFont.glyphCount != 0) { GenTextureMipmaps(&gFont.texture); SetTextureFilter(gFont.texture, TEXTURE_FILTER_TRILINEAR); }
        }
    }
    if (gFont.texture.id == 0 || gFont.glyphCount == 0) { gFont = GetFontDefault(); gSdfOn = false; }
    makeTextures();

    // LEPP_FXUI_SHOT=<file.png>: render ~40 frames, save a screenshot, exit (tests).
    const char* shot = std::getenv("LEPP_FXUI_SHOT");
    const bool demo = std::getenv("LEPP_FXUI_DEMO") != nullptr;   // tests: press things through the real command path
    int frame = 0, idleFrames = 0;
    Vector2 lastMouse = uiMouse();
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
        // test hook LEPP_FXUI_SHOTSIZE=WxH: the frame is drawn into an offscreen picture of that size (any size, whatever the monitor allows)
        static RenderTexture2D shotRT{}; static bool shotRTOn = false;
        if (!shotRTOn && shot) if (const char* ss = std::getenv("LEPP_FXUI_SHOTSIZE")) { int w = 0, h = 0; if (std::sscanf(ss, "%dx%d", &w, &h) == 2 && w > 0 && h > 0) { shotRT = LoadRenderTexture(w, h); SetTextureFilter(shotRT.texture, TEXTURE_FILTER_BILINEAR); shotRTOn = shotRT.id != 0; } }
        if (shot && frame == (std::getenv("LEPP_FXUI_SHOTFRAME") ? std::atoi(std::getenv("LEPP_FXUI_SHOTFRAME")) : 40)) {
            Image im = shotRTOn ? LoadImageFromTexture(shotRT.texture) : LoadImageFromScreen(); if (shotRTOn) ImageFlipVertical(&im);
            if (const char* rf = std::getenv("LEPP_FXUI_RECTS")) if (FILE* f = std::fopen(rf, "w")) {
                for (const CtlMark& m : gCtlLog) std::fprintf(f, "%s|%s|%c|%.1f|%.1f|%.1f\n", m.i >= 0 ? g->params[m.i].name : "-", m.i >= 0 ? g->params[m.i].label : "-", m.kind, m.x, m.y, m.r);
                std::fclose(f); }
            ExportImage(im, shot); UnloadImage(im); break; }
        // Full 60 fps only while the user is touching it; 20 fps otherwise
        // (meters still move, CPU drops to a third).
        const Vector2 mp = uiMouse(); gMouseDl = Vector2{ mp.x - lastMouse.x, mp.y - lastMouse.y };
        const bool busy = gActive >= 0 || mp.x != lastMouse.x || mp.y != lastMouse.y || GetMouseWheelMove() != 0.f || GetKeyPressed() != 0;
        lastMouse = mp;
        idleFrames = busy ? 0 : idleFrames + 1;
        SetTargetFPS(idleFrames > 90 ? 20 : 60);
        if ((++frame % 60) == 0 && parentPid && !fxuiParentAlive(parentPid)) break;
        g->uiAlive = g->uiAlive + 1;

        // fit the design canvas into the window, letterboxed
        const float sw = shotRTOn ? (float)shotRT.texture.width : (float)GetScreenWidth(), sh = shotRTOn ? (float)shotRT.texture.height : (float)GetScreenHeight();
        if (isAmp) {   // the amp uses the whole window: the base canvas fits, and whatever the window has beyond its shape becomes canvas too
            const float deck = g->deckPresent ? kDeckH : 0.f, z = std::min(sw / 1900.f, sh / (1560.f + deck));
            AW = sw / z; AH = sh / z - deck; DW = AW; DH = AH + deck;
        }
        gCam.zoom = std::min(sw / DW, sh / DH);
        gCam.offset = Vector2{ (sw - DW * gCam.zoom) * 0.5f, (sh - DH * gCam.zoom) * 0.5f };
        gCam.target = Vector2{ 0, 0 };
        {   // THE VIEW: Ctrl + wheel zooms in and out around the mouse (100 % .. 400 %), Ctrl + left-drag moves it, Ctrl+0 puts it back.
            // Only with Ctrl: without it the wheel turns knobs and clicks play as always. While Ctrl is held nothing on screen takes a click.
            static float vz = std::getenv("LEPP_FXUI_VIEWZOOM") ? std::clamp((float)std::atof(std::getenv("LEPP_FXUI_VIEWZOOM")), 1.0f, 4.0f) : 1.0f; static Vector2 pan{ 0, 0 };   // (test hook: a starting zoom)
            const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
            gCtrlView = ctrl;
            const float zb = gCam.zoom; const Vector2 ob = gCam.offset, m = uiMouse();
            if (ctrl) {
                if (IsKeyPressed(KEY_ZERO) || IsKeyPressed(KEY_KP_0)) { vz = 1.0f; pan = Vector2{ 0, 0 }; }
                const float wh = GetMouseWheelMove();
                if (wh != 0.0f) {   // the point under the mouse stays under it
                    const float z0 = zb * vz, nz = std::clamp(vz * std::pow(1.15f, wh), 1.0f, 4.0f), z1 = zb * nz;
                    const Vector2 o0{ ob.x + pan.x, ob.y + pan.y }, w{ (m.x - o0.x) / z0, (m.y - o0.y) / z0 };
                    pan = Vector2{ m.x - w.x * z1 - ob.x, m.y - w.y * z1 - ob.y }; vz = nz;
                }
                if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) { const Vector2 dl = gMouseDl; pan.x += dl.x; pan.y += dl.y; }
            }
            if (vz <= 1.0001f) pan = Vector2{ 0, 0 };
            else {   // the canvas always covers the window: no empty space dragged in
                const float cw = DW * zb * vz, chh = DH * zb * vz;
                pan.x = std::clamp(pan.x, std::min(0.0f, sw - cw) - ob.x, -ob.x); pan.y = std::clamp(pan.y, std::min(0.0f, sh - chh) - ob.y, -ob.y);
            }
            gCam.zoom = zb * vz; gCam.offset = Vector2{ ob.x + pan.x, ob.y + pan.y };
            gViewZoom = vz;
        }
        gMouse = GetScreenToWorld2D(uiMouse(), gCam);
        gHot = -1; gUiHot = false;

        // Space = tap tempo (amp)
        if (isAmp && !gPresetsOpen && IsKeyPressed(KEY_SPACE)) g->tapCount = g->tapCount + 1;   // not while a name is typed

        BeginDrawing(); gNumberN = 0;
        if (shotRTOn) BeginTextureMode(shotRT);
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
        gSideButtons = isAmp;
        if ((isAmp || screen == "eq") && !gGuideOpen) drawPresets(DW, DH);
        if (isAmp && !gGuideOpen) drawHelp(DW, DH);   // the hovered control's help line
        if (gViewZoom > 1.001f || gCtrlView) {   // the view's own badge, in screen space (it does not zoom)
            EndMode2D(); char vb[128]; std::snprintf(vb, sizeof vb, "VIEW %d %%   Ctrl + wheel zoom   Ctrl + drag move   Ctrl+0 reset", (int)std::lround(gViewZoom * 100));
            const Font pf0 = pixelFont(16); const Font& pf = pf0.texture.id ? pf0 : gFont;
            const Vector2 ms = MeasureTextEx(pf, vb, 16, 0.9f); const Rectangle bx{ 12, sh - ms.y - 20, ms.x + 24, ms.y + 12 };   // measured with the font it is drawn in
            DrawRectangleRounded(bx, 0.4f, 6, rgb(10, 12, 16, 220)); DrawTextEx(pf, vb, Vector2{ bx.x + 12, bx.y + 6 }, 16, 0.9f, rgb(255, 210, 120));
            BeginMode2D(gCam); }
        if (isAmp) { drawGuide(DW, DH); if (gGuideOpen) gNoInput = false; }   // the manual: modal, drawn last
        if (g->deckPresent) { gDrawingDeck = true; drawMidiDeck(Rectangle{ 0, DH - kDeckH, DW, kDeckH }); gDrawingDeck = false; }
        drawTooltip();
        if (isAmp) {   // (2026-12-11) the host's answer (a refused knob says why; a preset loaded; ...): a toast at the bottom for 4 s, in screen space
            static int seenToast = 0; static double toastAt = -10.0;
            if (g->presetSeq != seenToast) { seenToast = g->presetSeq; toastAt = GetTime(); }
            if (g->presetStatus[0] && GetTime() - toastAt < 4.0) {
                EndMode2D();
                const float a = (float)std::clamp(4.0 - (GetTime() - toastAt), 0.0, 1.0);
                const Vector2 ms = MeasureTextEx(gFont, g->presetStatus, 18, 1.0f); const Rectangle bx{ (sw - ms.x) * 0.5f - 16, sh - ms.y - 64, ms.x + 32, ms.y + 16 };
                DrawRectangleRounded(bx, 0.4f, 6, Fade(rgb(10, 12, 16), 0.88f * a)); DrawRectangleRoundedLinesEx(bx, 0.4f, 6, 1.5f, Fade(rgb(255, 190, 90), a));
                DrawTextEx(gFont, g->presetStatus, Vector2{ bx.x + 16, bx.y + 8 }, 18, 1.0f, Fade(rgb(255, 225, 170), a));
                BeginMode2D(gCam);
            }
        }
        EndMode2D();
        if (shotRTOn) EndTextureMode();
        EndDrawing();
    }
    if (!g->closeRequest) g->uiClosed = 1;   // the user closed it (not the host)
    UnloadRenderTexture(gTolex); UnloadRenderTexture(gGrille); UnloadRenderTexture(gBrushed);
    CloseWindow();
    return 0;
}
