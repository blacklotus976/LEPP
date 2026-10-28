// StudioApp.cpp -- see StudioApp.h. Everything here is a lepp_* call; the
// engine runs on its own audio thread and nothing drawn here can stall it.
#include "StudioApp.h"
#include "Ui.h"
#include "WinOs.h"
#include "ControlConfig.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

using ui::T;

namespace {
std::vector<std::string> names(size_t (*count)(void), const char* (*name)(size_t)) {
    std::vector<std::string> v;
    for (size_t i = 0, n = count(); i < n; ++i) v.emplace_back(name(i));
    return v;
}
const std::string kVst3 = "VST3: ";
const char* kFormats[] = { "16-bit PCM", "24-bit PCM", "32-bit PCM", "32-bit float", "64-bit float" };

std::string clock(double s) {
    char b[32];
    s = std::max(0.0, s);
    snprintf(b, sizeof(b), "%d:%05.2f", (int)(s / 60), std::fmod(s, 60.0));
    return b;
}
std::string pretty(const std::string& s) {
    if (s.size() < 15 || s[8] != '_') return s;
    return s.substr(0, 4) + "-" + s.substr(4, 2) + "-" + s.substr(6, 2) + "  " + s.substr(9, 2) + ":" + s.substr(11, 2) + ":" + s.substr(13, 2);
}
std::string fileSafe(std::string s) {
    for (char& c : s) if (!isalnum((unsigned char)c) && c != '-' && c != '_') c = '_';
    while (s.find("__") != std::string::npos) s.replace(s.find("__"), 2, "_");
    while (!s.empty() && s.back() == '_') s.pop_back();
    return s.empty() ? "track" : s;
}
std::string uniqueName(const std::string& folder, const std::string& name) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(fs::path(folder) / (name + ".wav"), ec)) return name;
    for (int i = 2; i < 10000; ++i) {
        const std::string n = name + "_" + std::to_string(i);
        if (!fs::exists(fs::path(folder) / (n + ".wav"), ec)) return n;
    }
    return name + "_new";
}
float dbOf(float g) { return g > 1e-4f ? 20.0f * std::log10(g) : -60.0f; }
float gainOf(float db) { return db <= -59.9f ? 0.0f : std::pow(10.0f, db / 20.0f); }

// Signal line between two points: a soft curve with dots flowing along it
// while the source is active.
void flowLine(Vector2 a, Vector2 b, Color c, float activity) {
    const Vector2 c1{ a.x + (b.x - a.x) * 0.5f, a.y }, c2{ a.x + (b.x - a.x) * 0.5f, b.y };
    DrawSplineSegmentBezierCubic(a, c1, c2, b, 2.0f, ui::withAlpha(c, 0.45f));
    if (activity <= 0.002f) return;
    const float t0 = (float)std::fmod(GetTime() * 0.9, 1.0);
    for (int k = 0; k < 3; ++k) {
        const float t = std::fmod(t0 + k / 3.0f, 1.0f);
        const Vector2 p = GetSplinePointBezierCubic(a, c1, c2, b, t);
        DrawCircleV(p, 3.0f + std::min(3.0f, activity * 6.0f), ui::withAlpha(c, 0.9f));
    }
}
} // namespace

// ─────────────────────────────────────────────────────────────────────────
StudioApp::StudioApp() {
    m_rt = lepp_runtime_create();
    registerSavedPlugins();
    m_storeFolder = lepp_recording_folder();
}
StudioApp::~StudioApp() {
    lepp_runtime_destroy(m_rt);
}
void StudioApp::afterFrame() { lepp_runtime_flush_pending_destroy(m_rt); }

void StudioApp::demoSetup() {
    if (lepp_group_add(m_rt, "SoundFontEngine", "None") == 0) fail();
    addEffect(0, "eq");
    addEffect(0, "amp");
    addEffect(0, "cabinet");
    addEffect(0, "eq");
    const int g = lepp_group_id(m_rt, 0);
    if (g) addEffect(g, "eq");
    lepp_metronome_set_enabled(m_rt, 1);
    // a short take so the studio page has something to show
    lepp_take_start_overdub(m_rt, 0, 1, 0);
    for (int i = 0; i < 6; ++i) { lepp_note_named(m_rt, i % 2 ? "E4" : "C4", 1, 100, 0); WaitTime(0.15); lepp_note_named(m_rt, i % 2 ? "E4" : "C4", 0, 0, 0); }
    lepp_take_stop(m_rt);
    const int t = lepp_take_id(m_rt, 0);
    lepp_arr_add_track(m_rt, t, 0);
    const int c2 = lepp_arr_add_track(m_rt, t, 1);
    lepp_arr_set_offset(m_rt, c2, lepp_get_sample_rate(m_rt) / 2);
    lepp_arr_set_loop(m_rt, c2, 1);
    m_selected.insert({ t, 1 });
    const std::string wav = os::exeDir() + "/../../HotStuff/hotstuff_reference.wav";
    if (os::fileExists(wav) && !lepp_arr_import_wav(m_rt, wav.c_str())) fail();
}

std::string StudioApp::lastError() const { const char* e = lepp_last_error(m_rt); return e ? e : ""; }
void StudioApp::fail(const std::string& fallback) {
    const std::string e = lastError();
    ui::toast(e.empty() ? fallback : e, T.bad);
}

void StudioApp::registerSavedPlugins() {
    auto& cfg = ControlConfig::instance();
    std::vector<ComponentDllEntry> bad;
    for (const auto& e : cfg.componentDlls)
        if (!lepp_register_plugin(m_rt, e.kind, e.name.c_str(), e.path.c_str(), e.component.c_str())) bad.push_back(e);
    for (const auto& e : bad) cfg.removeComponentDll(e.kind, e.name);
}

std::vector<std::string> StudioApp::engineOptions() const {
    auto v = names(lepp_music_engine_count, lepp_music_engine_name);
    for (const auto& e : ControlConfig::instance().vst3Plugins) if (e.kind == 1) v.push_back(kVst3 + e.name);
    return v;
}
std::vector<std::string> StudioApp::effectOptions() const {
    auto v = names(lepp_sound_effect_count, lepp_sound_effect_name);
    for (const auto& e : ControlConfig::instance().vst3Plugins) if (e.kind == 4) v.push_back(kVst3 + e.name);
    return v;
}
std::vector<std::string> StudioApp::inputOptions() const {
    auto v = names(lepp_input_mode_count, lepp_input_mode_name);
    if (std::find(v.begin(), v.end(), "None") == v.end()) v.insert(v.begin(), "None");
    return v;
}
int StudioApp::groupIndex(int id) const {
    if (id == 0) return 0;
    for (int i = 0, n = lepp_group_count(m_rt); i < n; ++i) if (lepp_group_id(m_rt, i) == id) return i + 1;
    return 0;
}
std::string StudioApp::groupName(int id) const {
    return id == 0 ? m_engine : std::string(lepp_group_engine(m_rt, id));
}

void StudioApp::setEngine(const std::string& name) {
    bool ok;
    if (name.rfind(kVst3, 0) == 0) {
        const Vst3Entry* v = ControlConfig::instance().findVst3(1, name.substr(kVst3.size()));
        ok = v && lepp_set_music_engine_vst3(m_rt, v->path.c_str(), v->cls.c_str());
    } else {
        ok = lepp_set_music_engine(m_rt, name.c_str()) != 0;
    }
    if (ok) { m_engine = name; ui::toast("Engine: " + name); } else fail("Engine '" + name + "' failed.");
}
void StudioApp::setInput(const std::string& name) {
    if (lepp_set_input(m_rt, name.c_str())) m_input = name; else fail();
}
void StudioApp::addEffect(int group, const std::string& name) {
    int id;
    if (name.rfind(kVst3, 0) == 0) {
        const Vst3Entry* v = ControlConfig::instance().findVst3(4, name.substr(kVst3.size()));
        id = v ? lepp_effect_add_vst3_to_group(m_rt, group, v->path.c_str(), v->cls.c_str()) : 0;
    } else {
        id = lepp_effect_add_to_group(m_rt, group, name.c_str());
    }
    if (id) m_fx[group].push_back({ id, name }); else fail("Effect '" + name + "' failed.");
}

// ─────────────────────────────────────────────────────────────────────────
void StudioApp::frame() {
    if (!m_booted) {
        m_booted = true;
        if (!lepp_set_audio_api(m_rt, m_api.c_str())) fail("No audio output could be opened.");
        if (const char* e = lepp_current_music_engine(m_rt); e && *e) m_engine = e;
    }
    lepp_game_tick(m_rt);
    if (!lepp_current_music_engine_is_vst3(m_rt)) if (const char* e = lepp_current_music_engine(m_rt); e && *e) m_engine = e;
    if (const char* in = lepp_current_input(m_rt); in && *in) m_input = in;

    const float W = (float)GetScreenWidth(), H = (float)GetScreenHeight();
    ClearBackground(T.bg);
    drawSidebar({ 0, 0, 210, H });
    const Rectangle body{ 210, 0, W - 210, H };
    switch (m_page) {
        case Page::Flow:    drawFlow(body); break;
        case Page::Studio:  drawStudio(body); break;
        case Page::Library: drawLibrary(body); break;
    }
    drawStoreModal();
}

void StudioApp::drawSidebar(Rectangle r) {
    DrawRectangleRec(r, T.side);
    DrawLine((int)(r.x + r.width), 0, (int)(r.x + r.width), (int)r.height, T.border);
    ui::text("LEPP", 26, 24, 34, T.text, true);
    ui::text("STUDIO", 112, 38, 15, T.accent, true);
    ui::text("modular audio engine", 26, 64, 13, T.faint);

    struct Item { Page p; const char* label; const char* hint; };
    const Item items[] = {
        { Page::Flow,    "Flow",    "engines, inputs, effects, mix" },
        { Page::Studio,  "Studio",  "record, loops, takes" },
        { Page::Library, "Library", "plugins, settings, help" },
    };
    float y = 110;
    for (const auto& it : items) {
        const Rectangle b{ 12, y, r.width - 24, 54 };
        const bool on = m_page == it.p, h = ui::hovered(b);
        if (on || h) ui::card(b, on ? T.card : ui::withAlpha(T.card, 0.5f), 0.2f);
        if (on) DrawRectangleRounded({ b.x, b.y + 12, 4, b.height - 24 }, 1.0f, 4, T.accent);
        // icon
        const Vector2 ic{ b.x + 26, b.y + 27 };
        const Color icc = on ? T.accent : T.dim;
        if (it.p == Page::Flow) { for (int k = 0; k < 3; ++k) DrawRectangleRounded({ ic.x - 9, ic.y - 9 + k * 7.0f, 18, 4 }, 1.0f, 4, icc); }
        else if (it.p == Page::Studio) ui::iconRec(ic, 18, on ? T.rec : T.dim);
        else { DrawRectangleRounded({ ic.x - 9, ic.y - 9, 8, 8 }, 0.3f, 4, icc); DrawRectangleRounded({ ic.x + 1, ic.y - 9, 8, 8 }, 0.3f, 4, icc);
               DrawRectangleRounded({ ic.x - 9, ic.y + 1, 8, 8 }, 0.3f, 4, icc); DrawRectangleRounded({ ic.x + 1, ic.y + 1, 8, 8 }, 0.3f, 4, icc); }
        ui::text(it.label, b.x + 50, b.y + 8, 19, on ? T.text : T.dim, true);
        ui::text(it.hint, b.x + 50, b.y + 31, 12, T.faint);
        if (h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) m_page = it.p;
        y += 62;
    }

    // status at the bottom
    const float by = r.height - 150;
    ui::card({ 12, by, r.width - 24, 136 }, T.panel, 0.1f);
    const bool rec = lepp_is_recording(m_rt) != 0;
    const int sr = lepp_get_sample_rate(m_rt);
    ui::iconRec({ 30, by + 22 }, 12, rec ? (std::fmod(GetTime(), 1.0) < 0.6 ? T.rec : ui::withAlpha(T.rec, 0.3f)) : T.faint);
    ui::text(rec ? "RECORDING" : (lepp_take_playing(m_rt) ? "PLAYING" : "idle"), 44, by + 13, 15, rec ? T.rec : T.dim, true);
    ui::text(sr > 0 ? (std::to_string(sr) + " Hz  -  " + m_api) : "no audio output", 22, by + 40, 14, sr > 0 ? T.dim : T.bad);
    ui::text(std::to_string(lepp_group_count(m_rt) + 1) + " engine group(s)", 22, by + 62, 14, T.dim);
    char b[64];
    snprintf(b, sizeof(b), "takes in RAM  %.1f MB", lepp_take_memory_bytes(m_rt) / 1048576.0);
    ui::text(b, 22, by + 84, 14, T.dim);
    snprintf(b, sizeof(b), "process  %.0f MB", os::processMemoryBytes() / 1048576.0);
    ui::text(b, 22, by + 106, 14, T.faint);
}

void StudioApp::drawHeader(Rectangle r, const char* title, const char* subtitle) {
    ui::text(title, r.x + 28, r.y + 20, 30, T.text, true);
    ui::text(subtitle, r.x + 30 + ui::textWidth(title, 30, true) + 16, r.y + 33, 15, T.dim);
}

// ═════════════════════════════════════════════════════════════════════════
// FLOW
// Lane layout: [INPUT] -> [ENGINE] -> [EFFECTS (wraps into rows)] -> [MIX]
namespace {
constexpr float kInW = 210, kEngW = 250, kMixW = 280, kGap = 30, kNodeH = 72, kFxRow = 42;
float fxWidthFor(float laneW) { return std::max(170.0f, laneW - 20 - kInW - kGap - kEngW - kGap - kGap - kMixW - 16); }
float chipWidth(const std::string& n) { return std::min(170.0f, ui::textWidth(n, 14, true) + 50); }
}

int StudioApp::fxRows(int id, float fxW) const {
    const float avail = fxW - 20;
    float x = 0;
    int rows = 1;
    auto it = m_fx.find(id);
    if (it != m_fx.end())
        for (const auto& f : it->second) {
            const float cw = chipWidth(f.name) + 14;
            if (x > 0 && x + cw > avail) { ++rows; x = 0; }
            x += cw;
        }
    if (x > 0 && x + 110 > avail) ++rows;   // "+ effect" goes on a row of its own
    return rows;
}

float StudioApp::laneHeight(int id, float laneW) const {
    auto ch = m_showChannels.find(id);
    return 150 + (fxRows(id, fxWidthFor(laneW)) - 1) * kFxRow + ((ch != m_showChannels.end() && ch->second) ? 46.0f : 0.0f);
}
// ═════════════════════════════════════════════════════════════════════════
void StudioApp::drawFlow(Rectangle r) {
    drawHeader(r, "Flow", "every engine group is a lane: input -> engine -> effects -> mix -> your speakers");

    // ── global strip ─────────────────────────────────────────────────────
    const Rectangle g{ r.x + 24, r.y + 70, r.width - 48, 86 };
    ui::card(g, T.panel, 0.12f);
    float x = g.x + 18;
    auto label = [&](const char* l, float lx) { ui::text(l, lx, g.y + 12, 12, T.faint, true); };
    std::string picked;

    label("SOUND OUTPUT", x);
    if (ui::combo("api", { x, g.y + 34, 190, 36 }, m_api, names(lepp_audio_api_count, lepp_audio_api_name), picked)) {
        if (lepp_set_audio_api(m_rt, picked.c_str())) { m_api = picked; ui::toast("Output: " + picked); } else fail();
    }
    if (lepp_component_has_ui(m_rt, LEPP_SLOT_AUDIO_API)) {
        if (ui::button({ x + 196, g.y + 34, 44, 36 }, "...", ui::Style::Ghost)) lepp_component_ui(m_rt, LEPP_SLOT_AUDIO_API, LEPP_UI_TOGGLE);
        ui::tooltip("Device settings (buffer size, device)");
    }
    x += 262;

    label("SAMPLE RATE", x);
    const int sr = lepp_get_sample_rate(m_rt);
    const std::vector<std::string> rates = { "44100", "48000", "88200", "96000", "192000" };
    if (ui::combo("rate", { x, g.y + 34, 120, 36 }, sr > 0 ? std::to_string(sr) : "-", rates, picked)) {
        if (lepp_set_audio_api_sample_rate(m_rt, std::stoi(picked))) ui::toast("Sample rate: " + picked + " Hz"); else fail();
    }
    ui::tooltip("The rate of the engines, effects and output.\nA guitar input keeps its own rate and is converted.");
    x += 142;

    label("TRANSLATION LAYER", x);
    if (ui::combo("layer", { x, g.y + 34, 180, 36 }, m_layer, names(lepp_translation_layer_count, lepp_translation_layer_name), picked)) {
        if (lepp_set_translation_layer(m_rt, picked.c_str())) m_layer = picked; else fail();
    }
    ui::tooltip("Reshapes every input event before it reaches an engine.");
    x += 202;

    label("GAME", x);
    std::vector<std::string> games = { "None" };
    for (const auto& n : names(lepp_game_count, lepp_game_name)) if (n != "None") games.push_back(n);
    if (ui::combo("game", { x, g.y + 34, 190, 36 }, m_game, games, picked)) {
        if (lepp_set_game(m_rt, picked.c_str())) m_game = picked; else fail();
    }
    x += 212;

    if (x + 200 < g.x + g.width) {
        label("GRAPHICSINFO", x);
        const std::string impl = lepp_graphics_info_impl(m_rt);
        if (ui::combo("gfx", { x, g.y + 34, 150, 36 }, impl, names(lepp_graphics_info_impl_count, lepp_graphics_info_impl_name), picked)) {
            lepp_set_graphics_info_impl(m_rt, picked.c_str());
            if (lepp_graphics_info_enabled(m_rt) && !lepp_reapply_graphics(m_rt)) fail();
        }
        bool on = lepp_graphics_info_enabled(m_rt) != 0;
        if (ui::toggle({ x + 160, g.y + 34, 60, 36 }, "", on)) { lepp_set_graphics_info_enabled(m_rt, on); if (!lepp_reapply_graphics(m_rt)) fail(); }
        ui::tooltip("Caches note/audio events of group 1 for games and visualisers.");
    }

    // ── lanes ────────────────────────────────────────────────────────────
    const Rectangle view{ r.x + 24, g.y + g.height + 18, r.width - 48, r.height - (g.y + g.height + 18) - 16 };
    std::vector<int> ids = { 0 };
    for (int i = 0, n = lepp_group_count(m_rt); i < n; ++i) ids.push_back(lepp_group_id(m_rt, i));
    float contentH = 0;
    const float outW = 150;
    const float laneW = view.width - outW - 70;
    for (int id : ids) contentH += laneHeight(id, laneW) + 16;
    contentH += 110;
    const float off = ui::beginScroll("lanes", view, contentH);
    float y = view.y - off;
    std::vector<std::pair<Vector2, Color>> anchors;
    std::vector<float> activity;
    for (size_t i = 0; i < ids.size(); ++i) {
        Vector2 a{};
        y += drawLane(ids[i], view.x, y, laneW, a) + 16;
        anchors.push_back({ a, ui::groupColor((int)i) });
        activity.push_back(std::max(lepp_group_peak(m_rt, ids[i], 0), 0.0f));
    }
    drawAddLane(view.x, y, laneW);

    // OUTPUT node: every lane flows into it
    const float lanesTop = view.y - off, lanesBottom = y;
    const Rectangle out{ view.x + view.width - outW - 8, std::max(view.y + 10, (lanesTop + lanesBottom) * 0.5f - 70), outW, 140 };
    for (size_t i = 0; i < anchors.size(); ++i)
        flowLine(anchors[i].first, { out.x, out.y + out.height * 0.5f }, anchors[i].second, activity[i]);
    ui::card(out, T.panel, 0.12f);
    ui::outline(out, T.border, 0.12f);
    ui::text("OUTPUT", out.x + 16, out.y + 14, 12, T.faint, true);
    ui::textBox(m_api, { out.x + 16, out.y + 32, out.width - 32, 24 }, 18, T.text, 0, true);
    ui::text(sr > 0 ? std::to_string(sr) + " Hz" : "closed", out.x + 16, out.y + 58, 14, sr > 0 ? T.dim : T.bad);
    // speaker icon
    const Vector2 sp{ out.x + out.width * 0.5f, out.y + 104 };
    DrawRectangleRounded({ sp.x - 22, sp.y - 8, 12, 16 }, 0.2f, 4, T.dim);
    DrawTriangle({ sp.x - 10, sp.y - 8 }, { sp.x - 10, sp.y + 8 }, { sp.x + 4, sp.y + 18 }, T.dim);
    DrawTriangle({ sp.x - 10, sp.y - 8 }, { sp.x + 4, sp.y + 18 }, { sp.x + 4, sp.y - 18 }, T.dim);
    for (int k = 1; k <= 2; ++k) DrawRing({ sp.x + 4, sp.y }, 8.0f * k + 2, 8.0f * k + 4, -45, 45, 12, T.dim);
    ui::endScroll();
}

float StudioApp::drawLane(int id, float x, float y, float w, Vector2& anchor) {
    const int idx = groupIndex(id);
    const Color gc = ui::groupColor(idx);
    const bool chOpen = m_showChannels[id];
    const float h = laneHeight(id, w);
    const float fxW = fxWidthFor(w);
    const int rows = fxRows(id, fxW);
    const Rectangle lane{ x, y, w, h };
    ui::card(lane, T.panel, 0.08f);
    DrawRectangleRounded({ x, y + 10, 5, h - 20 }, 1.0f, 4, gc);
    std::string picked;

    // title
    ui::text(std::to_string(idx + 1), x + 20, y + 12, 30, gc, true);
    ui::text(id == 0 ? "MAIN GROUP" : "ENGINE GROUP", x + 50, y + 14, 12, T.faint, true);
    ui::textBox(groupName(id), { x + 50, y + 28, 170, 22 }, 17, T.text, 0, true);
    if (id != 0) {
        if (ui::button({ x + w - 40, y + 10, 28, 28 }, "x", ui::Style::Ghost)) {
            lepp_group_remove(m_rt, id);
            m_fx.erase(id); m_channelMuted.erase(id); m_showChannels.erase(id);
            return h;
        }
        ui::tooltip("Remove this group (its engine, input and effects)");
    }

    const float cy = y + 62, ch = kNodeH;
    float cx = x + 20;
    auto node = [&](float nx, float nw, const char* lbl) {
        const Rectangle n{ nx, cy, nw, ch };
        ui::card(n, T.card, 0.12f);
        ui::text(lbl, nx + 12, cy + 8, 11, T.faint, true);
        return n;
    };

    // INPUT
    const Rectangle nIn = node(cx, kInW, "INPUT");
    {
        const auto opts = inputOptions();
        std::vector<std::string> notes(opts.size());
        for (size_t i = 0; i < opts.size(); ++i) {
            const int owner = lepp_group_input_owner(m_rt, opts[i].c_str());
            if (opts[i] != "None" && owner >= 0 && owner != id) notes[i] = "used by group " + std::to_string(groupIndex(owner) + 1);
        }
        const std::string cur = id == 0 ? m_input : std::string(lepp_group_input(m_rt, id));
        if (ui::combo((std::string("in") + std::to_string(id)).c_str(), { nIn.x + 10, cy + 28, kInW - 64, 34 }, cur.empty() ? "None" : cur, opts, picked, &notes)) {
            if (id == 0) setInput(picked);
            else if (!lepp_group_set_input(m_rt, id, picked.c_str())) fail();
        }
        const int vis = id == 0 ? lepp_component_ui(m_rt, LEPP_SLOT_INPUT, LEPP_UI_QUERY) : lepp_group_input_ui(m_rt, id, LEPP_UI_QUERY);
        if (vis >= 0 && ui::button({ nIn.x + kInW - 48, cy + 28, 38, 34 }, vis ? "hide" : "...", vis ? ui::Style::Accent : ui::Style::Ghost, true, 13)) {
            if (id == 0) lepp_component_ui(m_rt, LEPP_SLOT_INPUT, LEPP_UI_TOGGLE); else lepp_group_input_ui(m_rt, id, LEPP_UI_TOGGLE);
        }
    }
    cx += kInW + kGap;

    // ENGINE
    const Rectangle nEng = node(cx, kEngW, "ENGINE");
    {
        const std::string cur = groupName(id);
        std::vector<std::string> opts = id == 0 ? engineOptions() : names(lepp_music_engine_count, lepp_music_engine_name);
        if (ui::combo((std::string("eng") + std::to_string(id)).c_str(), { nEng.x + 10, cy + 28, kEngW - 104, 34 }, cur, opts, picked)) {
            if (id == 0) setEngine(picked);
            else if (!lepp_group_set_engine(m_rt, id, picked.c_str())) fail(); else m_channelMuted.erase(id);
        }
        const int vis = id == 0 ? lepp_component_ui(m_rt, LEPP_SLOT_ENGINE, LEPP_UI_QUERY) : lepp_group_engine_ui(m_rt, id, LEPP_UI_QUERY);
        if (vis >= 0 && ui::button({ nEng.x + kEngW - 90, cy + 28, 38, 34 }, vis ? "hide" : "...", vis ? ui::Style::Accent : ui::Style::Ghost, true, 13)) {
            if (id == 0) lepp_component_ui(m_rt, LEPP_SLOT_ENGINE, LEPP_UI_TOGGLE); else lepp_group_engine_ui(m_rt, id, LEPP_UI_TOGGLE);
        }
        ui::tooltip("The engine's own window");
        const int chans = lepp_group_channel_count(m_rt, id);
        if (chans > 1) {
            if (ui::button({ nEng.x + kEngW - 48, cy + 28, 40, 34 }, std::to_string(chans), chOpen ? ui::Style::Accent : ui::Style::Ghost, true, 14))
                m_showChannels[id] = !chOpen;
            ui::tooltip("Its " + std::to_string(chans) + " channels (mute each one)");
        }
    }
    cx += kEngW + kGap;

    // MIX (fixed at the right of the lane)
    const Rectangle nMix{ x + w - kMixW - 16, cy, kMixW, ch };

    // EFFECTS: chips in signal order, wrapping into more rows (the lane grows)
    const Rectangle nFx{ cx, cy, fxW, ch + (rows - 1) * kFxRow };
    ui::card(nFx, T.card, 0.08f);
    ui::text("EFFECTS  (in this order)", nFx.x + 12, cy + 8, 11, T.faint, true);
    {
        auto& list = m_fx[id];
        float fx = nFx.x + 10, fy = cy + 28;
        int removeIdx = -1;
        for (size_t i = 0; i < list.size(); ++i) {
            const float cw = chipWidth(list[i].name);
            if (fx > nFx.x + 10 && fx + cw > nFx.x + nFx.width - 10) { fx = nFx.x + 10; fy += kFxRow; }
            const Rectangle c{ fx, fy, cw, 34 };
            const int vis = lepp_effect_ui(m_rt, list[i].id, LEPP_UI_QUERY);
            if (ui::chip({ c.x, c.y, c.width - 26, c.height }, list[i].name, vis == 1, gc) && vis >= 0) lepp_effect_ui(m_rt, list[i].id, LEPP_UI_TOGGLE);
            ui::tooltip(vis >= 0 ? "Click: open / close its screen" : "No screen");
            if (ui::button({ c.x + c.width - 24, c.y + 5, 22, 24 }, "x", ui::Style::Ghost, true, 13)) removeIdx = (int)i;
            if (i + 1 < list.size()) DrawTriangle({ c.x + c.width + 3, fy + 12 }, { c.x + c.width + 3, fy + 22 }, { c.x + c.width + 10, fy + 17 }, T.faint);
            fx += cw + 14;
        }
        if (fx > nFx.x + 10 && fx + 100 > nFx.x + nFx.width - 10) { fx = nFx.x + 10; fy += kFxRow; }
        if (removeIdx >= 0) { lepp_effect_remove(m_rt, list[(size_t)removeIdx].id); list.erase(list.begin() + removeIdx); }
        if (ui::combo((std::string("addfx") + std::to_string(id)).c_str(), { fx, fy, 100, 34 }, "+ effect", effectOptions(), picked))
            addEffect(id, picked);
        ui::tooltip("Add an effect at the end of this group's chain.\nOnly this group goes through it.");
    }

    // MIX node
    ui::card(nMix, T.card, 0.12f);
    ui::text("MIX", nMix.x + 12, cy + 8, 11, T.faint, true);
    {
        float db = dbOf(lepp_group_gain(m_rt, id));
        char sid[32];
        snprintf(sid, sizeof(sid), "gain%d", id);
        if (ui::slider(sid, { nMix.x + 12, cy + 32, 120, 26 }, db, -60.0f, 6.0f, "%.1f dB", false, gc)) lepp_group_set_gain(m_rt, id, gainOf(db));
        char lb[16];
        snprintf(lb, sizeof(lb), db <= -59.9f ? "-inf" : "%+.1f", db);
        ui::text(lb, nMix.x + 50, cy + 8, 12, T.dim);
        float pan = lepp_group_pan(m_rt, id);
        snprintf(sid, sizeof(sid), "pan%d", id);
        if (ui::knob(sid, { nMix.x + 160, cy + 38 }, 16, pan, -1.0f, 1.0f, "", "pan %.2f", 0.0f)) lepp_group_set_pan(m_rt, id, pan);
        const bool m = lepp_group_mute(m_rt, id) != 0, s = lepp_group_solo(m_rt, id) != 0;
        if (ui::chip({ nMix.x + 186, cy + 24, 30, 22 }, "M", m, T.accent2)) lepp_group_set_mute(m_rt, id, !m);
        if (ui::chip({ nMix.x + 186, cy + 48, 30, 22 }, "S", s, T.warn)) lepp_group_set_solo(m_rt, id, !s);
        const float pl = lepp_group_peak(m_rt, id, 0), pr = lepp_group_peak(m_rt, id, 1);
        ui::meter({ nMix.x + 226, cy + 12, 10, ch - 24 }, pl, true);
        ui::meter({ nMix.x + 240, cy + 12, 10, ch - 24 }, pr, true);
        const float pk = std::max(pl, pr);
        ui::text(pk > 1e-5f ? std::to_string((int)std::lround(dbOf(pk))) : "-inf", nMix.x + 256, cy + 28, 13, T.dim);
    }

    // connectors inside the lane
    const float midY = cy + ch * 0.5f;
    const float act = std::max(lepp_group_peak(m_rt, id, 0), 0.0f);
    flowLine({ nIn.x + nIn.width, midY }, { nEng.x, midY }, gc, act);
    flowLine({ nEng.x + nEng.width, midY }, { nFx.x, midY }, gc, act);
    flowLine({ nFx.x + nFx.width, midY }, { nMix.x, midY }, gc, act);
    anchor = { nMix.x + nMix.width + 16, midY };

    // sub-channels
    if (chOpen) {
        const int chans = lepp_group_channel_count(m_rt, id);
        auto& st = m_channelMuted[id];
        st.resize((size_t)std::max(0, chans), false);
        float sx = x + 20;
        const float sy = y + h - 50;
        ui::text("channels", sx, sy + 6, 12, T.faint, true);
        sx += 70;
        for (int c = 0; c < chans && sx < x + w - 60; ++c) {
            if (ui::chip({ sx, sy, 44, 26 }, std::to_string(c + 1), !st[(size_t)c], gc)) {
                st[(size_t)c] = !st[(size_t)c];
                lepp_group_set_channel_muted(m_rt, id, c, st[(size_t)c] ? 1 : 0);
            }
            sx += 50;
        }
    }
    return h;
}

void StudioApp::drawAddLane(float x, float y, float w) {
    const Rectangle r{ x, y, w, 86 };
    ui::card(r, ui::withAlpha(T.panel, 0.6f), 0.12f);
    ui::outline(r, T.border, 0.12f);
    ui::text("ADD AN ENGINE GROUP", x + 20, y + 12, 12, T.faint, true);
    ui::text("another engine playing at the same time (e.g. a piano behind the guitar)", x + 20, y + 30, 14, T.dim);
    std::string picked;
    if (ui::combo("newEng", { x + 20, y + 48 + 0, 200, 30 }, m_newEngine, names(lepp_music_engine_count, lepp_music_engine_name), picked)) m_newEngine = picked;
    const auto opts = inputOptions();
    std::vector<std::string> notes(opts.size());
    for (size_t i = 0; i < opts.size(); ++i) {
        const int owner = lepp_group_input_owner(m_rt, opts[i].c_str());
        if (opts[i] != "None" && owner >= 0) notes[i] = "used by group " + std::to_string(groupIndex(owner) + 1);
    }
    if (ui::combo("newIn", { x + 230, y + 48, 200, 30 }, m_newInput, opts, picked, &notes)) m_newInput = picked;
    if (ui::button({ x + 440, y + 48, 120, 30 }, "+ Add group", ui::Style::Accent)) {
        if (lepp_group_add(m_rt, m_newEngine.c_str(), m_newInput.c_str())) { ui::toast("Added " + m_newEngine); m_newInput = "None"; }
        else fail();
    }
}

// ═════════════════════════════════════════════════════════════════════════
// STUDIO
// ═════════════════════════════════════════════════════════════════════════
void StudioApp::drawStudio(Rectangle r) {
    drawHeader(r, "Studio", "record every stream into RAM, build loops, store what you like");
    const Rectangle tr{ r.x + 24, r.y + 70, r.width - 48, 96 };
    drawTransport(tr);
    const float tlH = std::min(330.0f, std::max(170.0f, 70.0f + 54.0f * (float)std::max(1, lepp_arr_count(m_rt))));
    const Rectangle tl{ r.x + 24, tr.y + tr.height + 16, r.width - 48, tlH };
    drawTimeline(tl);
    const Rectangle tk{ r.x + 24, tl.y + tl.height + 16, r.width - 48, r.height - (tl.y + tl.height + 16) - 16 };
    drawTakes(tk);
}

void StudioApp::drawTransport(Rectangle r) {
    ui::card(r, T.panel, 0.12f);
    const int sr = std::max(1, lepp_get_sample_rate(m_rt));
    const bool rec = lepp_is_recording(m_rt) != 0, playing = lepp_take_playing(m_rt) != 0;
    const long long countIn = lepp_take_frames_until_start(m_rt);

    // big round buttons
    const Vector2 rc{ r.x + 56, r.y + r.height * 0.5f };
    const Rectangle rb{ rc.x - 34, rc.y - 34, 68, 68 };
    const bool rh = ui::hovered(rb);
    DrawCircleV(rc, 34, rec ? ui::mix(T.rec, WHITE, rh ? 0.15f : 0.0f) : (rh ? T.cardHi : T.card));
    DrawRing(rc, 31, 34, 0, 360, 48, rec ? T.rec : T.border);
    if (rec) ui::iconStop(rc, 22, WHITE); else ui::iconRec(rc, 30, T.rec);
    if (rh && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (rec) lepp_take_stop(m_rt);
        else { lepp_take_play_stop(m_rt); if (!lepp_take_start_overdub(m_rt, m_countInBars, m_everyGroup, m_overdubMode)) fail(); }
    }
    ui::tooltipFor(rb, rec ? "Stop recording" : "Record (every active stream into RAM)");

    const Vector2 pc{ r.x + 136, r.y + r.height * 0.5f };
    const Rectangle pb{ pc.x - 28, pc.y - 28, 56, 56 };
    const bool ph = !rec && ui::hovered(pb);
    DrawCircleV(pc, 28, ph ? T.cardHi : T.card);
    DrawRing(pc, 26, 28, 0, 360, 48, playing ? T.good : T.border);
    if (playing) ui::iconStop(pc, 18, T.good); else ui::iconPlay(pc, 22, rec ? T.faint : T.text);
    if (ph && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (playing) lepp_take_play_stop(m_rt);
        else if (lepp_arr_count(m_rt) > 0) lepp_arr_play(m_rt);
        else ui::toast("The loops are empty: add a track from TAKES or load a WAV.", T.warn);
    }
    ui::tooltipFor(pb, "Play the loops");

    // time display
    float x = r.x + 186;
    std::string big, small;
    Color bc = T.text;
    if (rec && countIn > 0) {
        const double fpb = sr * 60.0 / std::max(20.0f, lepp_metronome_bpm(m_rt));
        big = "COUNT-IN " + std::to_string(std::max(1, (int)std::ceil(countIn / fpb)));
        bc = T.warn; small = "beats to the downbeat";
    } else if (rec) {
        const int id = lepp_take_id(m_rt, 0);
        big = clock((double)lepp_take_track_frames(m_rt, id, 0) / sr); bc = T.rec;
        small = "recording " + std::to_string(lepp_take_track_count(m_rt, id)) + " streams";
    } else if (playing) {
        big = clock((double)lepp_take_play_position(m_rt) / sr); bc = T.good; small = "playing the loops";
    } else {
        big = "0:00.00"; bc = T.faint; small = "ready";
    }
    ui::card({ x, r.y + 14, 190, r.height - 28 }, Color{ 14, 15, 19, 255 }, 0.15f);
    ui::text(big, x + 14, r.y + 22, 30, bc, true);
    ui::text(small, x + 16, r.y + 60, 13, T.dim);
    x += 210;

    // options
    if (rec) {
        ui::text("MODE / COUNT-IN locked while recording", x, r.y + 40, 13, T.faint);
    } else {
        std::string picked;
        const std::vector<std::string> modes = { "Record alone", "Record over the loops", "Record WITH the loops" };
        ui::text("MODE", x, r.y + 14, 11, T.faint, true);
        if (ui::combo("mode", { x, r.y + 32, 220, 34 }, modes[(size_t)m_overdubMode], modes, picked))
            m_overdubMode = (int)(std::find(modes.begin(), modes.end(), picked) - modes.begin());
        ui::tooltip("Alone: nothing plays.\nOver the loops: you hear them, the new take does not contain them.\n"
                    "WITH the loops: they are in the new take's Mix (group tracks stay clean).\n"
                    "The loops start exactly on the take's downbeat.");
        ui::text("COUNT-IN", x + 236, r.y + 14, 11, T.faint, true);
        const std::vector<std::string> cis = { "none", "1 bar", "2 bars", "4 bars" };
        const int ci = m_countInBars == 0 ? 0 : m_countInBars == 1 ? 1 : m_countInBars == 2 ? 2 : 3;
        if (ui::combo("countin", { x + 236, r.y + 32, 110, 34 }, cis[(size_t)ci], cis, picked)) {
            const int k = (int)(std::find(cis.begin(), cis.end(), picked) - cis.begin());
            m_countInBars = k == 3 ? 4 : k;
        }
        ui::toggle({ x + 362, r.y + 32, 140, 34 }, "every group", m_everyGroup);
        ui::tooltip("Capture each engine group as its own track besides the Mix.");
    }

    // click
    const float cx = r.x + r.width - 360;
    ui::card({ cx, r.y + 12, 344, r.height - 24 }, T.card, 0.15f);
    bool click = lepp_metronome_enabled(m_rt) != 0;
    if (ui::toggle({ cx + 12, r.y + 18, 90, 30 }, "Click", click, T.warn)) lepp_metronome_set_enabled(m_rt, click);
    ui::tooltip("Metronome: you hear it, a take never contains it.");
    float bpm = lepp_metronome_bpm(m_rt);
    if (ui::button({ cx + 110, r.y + 18, 26, 30 }, "-", ui::Style::Ghost)) lepp_metronome_set_bpm(m_rt, std::round(bpm) - 1);
    char b[32];
    snprintf(b, sizeof(b), "%.0f BPM", bpm);
    ui::textBox(b, { cx + 136, r.y + 18, 80, 30 }, 17, T.text, 1, true);
    if (ui::button({ cx + 216, r.y + 18, 26, 30 }, "+", ui::Style::Ghost)) lepp_metronome_set_bpm(m_rt, std::round(bpm) + 1);
    int bpb = lepp_metronome_beats_per_bar(m_rt);
    if (ui::button({ cx + 252, r.y + 18, 80, 30 }, std::to_string(bpb) + " / bar", ui::Style::Ghost, true, 15))
        lepp_metronome_set_beats_per_bar(m_rt, bpb >= 7 ? 2 : bpb + 1);
    ui::tooltip("Beats per bar (click to change)");
    float lvl = lepp_metronome_gain(m_rt);
    if (ui::slider("clicklvl", { cx + 12, r.y + 56, 150, 22 }, lvl, 0.0f, 1.0f, "click level %.2f", false, T.warn)) lepp_metronome_set_gain(m_rt, lvl);
    const int beat = lepp_metronome_beat(m_rt);
    for (int k = 0; k < bpb; ++k)
        DrawCircleV({ cx + 186 + k * 20.0f, r.y + 67 }, 7, beat == k ? (k == 0 ? T.rec : T.good) : Color{ 50, 54, 66, 255 });
}

void StudioApp::drawWave(int take, int track, long long start, long long frames, Rectangle r, Color c) {
    const int buckets = std::max(1, (int)r.width);
    if (frames <= 0) return;
    m_pkMin.resize((size_t)buckets);
    m_pkMax.resize((size_t)buckets);
    const int n = lepp_take_track_peaks(m_rt, take, track, start, start + frames, buckets, m_pkMin.data(), m_pkMax.data());
    const float mid = r.y + r.height * 0.5f;
    for (int i = 0; i < n; ++i) {
        const float lo = std::clamp(m_pkMin[(size_t)i], -1.0f, 1.0f), hi = std::clamp(m_pkMax[(size_t)i], -1.0f, 1.0f);
        if (hi - lo < 1e-4f) continue;
        const bool clip = hi >= 0.999f || lo <= -0.999f;
        DrawLineV({ r.x + i + 0.5f, mid - hi * r.height * 0.46f }, { r.x + i + 0.5f, mid - lo * r.height * 0.46f }, clip ? T.bad : c);
    }
}

void StudioApp::drawTimeline(Rectangle r) {
    ui::card(r, T.panel, 0.06f);
    const int sr = std::max(1, lepp_get_sample_rate(m_rt));
    const int clips = lepp_arr_count(m_rt);
    ui::text("LOOPS", r.x + 18, r.y + 14, 13, T.faint, true);
    ui::text("what plays under the next take - drag to move, L loop, M mute", r.x + 76, r.y + 14, 13, T.dim);
    float bx = r.x + r.width - 18;
    auto rb = [&](float w, const std::string& l, ui::Style st = ui::Style::Ghost, bool en = true) {
        bx -= w; const bool c = ui::button({ bx, r.y + 8, w, 28 }, l, st, en, 14); bx -= 8; return c;
    };
    if (rb(150, "Clear loops", ui::Style::Ghost, clips > 0)) for (int i = clips - 1; i >= 0; --i) lepp_arr_remove(m_rt, lepp_arr_clip_id(m_rt, i));
    if (rb(130, "+ Load WAV...", ui::Style::Accent)) {
        const std::string p = os::openFile("WAV audio (*.wav)\0*.wav\0", "Load a WAV as a loop");
        if (!p.empty() && !lepp_arr_import_wav(m_rt, p.c_str())) fail();
    }
    if (ui::chip({ bx - 110, r.y + 10, 110, 24 }, "snap to beat", m_snap, T.accent)) m_snap = !m_snap;
    bx -= 120;
    ui::slider("zoom", { bx - 140, r.y + 12, 130, 20 }, m_pxPerSec, 10.0f, 400.0f, "zoom %.0f px/s", true);

    const float headW = 230, laneH = 46;
    const Rectangle area{ r.x + 12, r.y + 44, r.width - 24, r.height - 56 };
    const double fpb = (double)sr * 60.0 / std::max(20.0f, lepp_metronome_bpm(m_rt));
    const int bpb = std::max(1, lepp_metronome_beats_per_bar(m_rt));
    long long end = 0;
    for (int i = 0; i < clips; ++i) { const int id = lepp_arr_clip_id(m_rt, i); end = std::max(end, lepp_arr_offset(m_rt, id) + lepp_arr_clip_frames(m_rt, id)); }
    const Rectangle lanes{ area.x + headW, area.y, area.width - headW, area.height };
    const double secs = std::max((double)lanes.width / m_pxPerSec, (double)end / sr + 4.0);
    const float contentW = (float)(secs * m_pxPerSec);

    // vertical scroll for many clips; horizontal for time
    const float contentH = 24 + clips * (laneH + 6) + 10;
    const float vOff = ui::beginScroll("tlv", area, contentH);
    const float hOff = ui::beginHScroll("tlh", lanes, contentW);
    ui::popClip();   // beginHScroll clipped to the lanes; re-clip per element below
    auto xOf = [&](double frame) { return lanes.x - hOff + (float)(frame / sr * m_pxPerSec); };

    // ruler (bars when the click is on)
    const bool bars = lepp_metronome_enabled(m_rt) != 0;
    const double step = bars ? fpb * bpb : (double)sr;
    ui::pushClip(lanes);
    const float rulerY = area.y - vOff;
    DrawRectangleRec({ lanes.x, rulerY, lanes.width, 20 }, Color{ 18, 19, 24, 255 });
    for (int k = 0; k * step / sr <= secs; ++k) {
        const float xx = xOf(k * step);
        if (xx < lanes.x - 40 || xx > lanes.x + lanes.width) continue;
        DrawLineV({ xx, rulerY + 12 }, { xx, area.y + area.height }, Color{ 60, 64, 78, 90 });
        ui::text(bars ? std::to_string(k + 1) : std::to_string(k) + "s", xx + 4, rulerY + 2, 12, T.faint);
    }
    ui::popClip();

    if (clips == 0)
        ui::text("No loops yet. Use  -> loops  on a take's track, or  + Load WAV.", lanes.x + 16, area.y + 40, 15, T.faint);

    int removeId = 0;
    for (int i = 0; i < clips; ++i) {
        const int id = lepp_arr_clip_id(m_rt, i);
        const long long frames = lepp_arr_clip_frames(m_rt, id), off = lepp_arr_offset(m_rt, id);
        const bool loop = lepp_arr_loop(m_rt, id) != 0, muted = lepp_arr_muted(m_rt, id) != 0;
        const Color gc = ui::groupColor(i);
        const float y0 = area.y + 24 + i * (laneH + 6) - vOff;

        // header (fixed)
        const Rectangle hd{ area.x, y0, headW - 10, laneH };
        ui::card(hd, T.card, 0.15f);
        DrawRectangleRounded({ hd.x, hd.y + 8, 4, laneH - 16 }, 1.0f, 4, muted ? T.faint : gc);
        ui::textBox(lepp_arr_clip_name(m_rt, id), { hd.x + 12, hd.y + 2, hd.width - 20, 20 }, 14, muted ? T.faint : T.text, 0, true);
        if (ui::chip({ hd.x + 12, hd.y + 22, 24, 20 }, "L", loop, T.good)) lepp_arr_set_loop(m_rt, id, !loop);
        ui::tooltip("Loop: repeats for ever from where it starts");
        if (ui::chip({ hd.x + 40, hd.y + 22, 24, 20 }, "M", muted, T.accent2)) lepp_arr_set_muted(m_rt, id, !muted);
        float db = dbOf(lepp_arr_gain(m_rt, id));
        char sid[24];
        snprintf(sid, sizeof(sid), "cg%d", id);
        if (ui::slider(sid, { hd.x + 72, hd.y + 22, 80, 20 }, db, -60.0f, 6.0f, "%.1f dB", false, gc)) lepp_arr_set_gain(m_rt, id, gainOf(db));
        ui::text(clock((double)off / sr), hd.x + 158, hd.y + 25, 12, T.dim);
        if (ui::button({ hd.x + hd.width - 26, hd.y + 4, 22, 20 }, "x", ui::Style::Ghost, true, 13)) removeId = id;
        ui::tooltip("Remove from the loops (the take stays in RAM)");

        // lane
        ui::pushClip(lanes);
        DrawRectangleRec({ lanes.x, y0, lanes.width, laneH }, Color{ 18, 19, 24, 255 });
        const float cx0 = xOf((double)off), cw = std::max(4.0f, (float)((double)frames / sr * m_pxPerSec));
        auto box = [&](float bx0, bool ghost) {
            const Rectangle cr{ bx0, y0 + 3, cw, laneH - 6 };
            if (cr.x > lanes.x + lanes.width || cr.x + cr.width < lanes.x) return;
            ui::card(cr, ghost ? Color{ 40, 42, 52, 140 } : (muted ? Color{ 38, 40, 46, 255 } : ui::withAlpha(ui::mix(gc, T.bg, 0.78f), 1.0f)), 0.15f);
            drawWave(lepp_arr_clip_take(m_rt, id), lepp_arr_clip_track(m_rt, id), 0, frames, cr, ghost || muted ? Color{ 110, 112, 125, 150 } : gc);
            ui::outline(cr, ghost ? Color{ 80, 84, 96, 160 } : gc, 0.15f);
        };
        box(cx0, false);
        if (loop) for (float bx0 = cx0 + cw; bx0 < lanes.x + lanes.width; bx0 += cw) box(bx0, true);
        // drag
        const Rectangle grab{ cx0, y0 + 3, cw, laneH - 6 };
        if (ui::hovered(grab)) {
            SetMouseCursor(MOUSE_CURSOR_RESIZE_EW);
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                static double lastClick = 0; static int lastId = 0;
                if (lastId == id && GetTime() - lastClick < 0.35) lepp_arr_set_offset(m_rt, id, 0);   // double-click: back to 0
                else { m_dragClip = id; m_dragStart = off; m_dragAccum = 0; }
                lastClick = GetTime(); lastId = id;
            }
        }
        ui::popClip();
    }
    if (m_dragClip) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            m_dragAccum += GetMouseDelta().x;
            long long target = m_dragStart + (long long)((double)m_dragAccum / m_pxPerSec * sr);
            if (m_snap) target = (long long)(std::llround(target / fpb) * fpb);
            lepp_arr_set_offset(m_rt, m_dragClip, target);
            SetMouseCursor(MOUSE_CURSOR_RESIZE_EW);
            const Vector2 m = GetMousePosition();
            ui::card({ m.x + 14, m.y - 30, 80, 24 }, Color{ 10, 11, 15, 240 }, 0.3f);
            ui::text(clock((double)target / sr), m.x + 22, m.y - 26, 15, T.text);
        } else {
            m_dragClip = 0;
        }
    }
    if (!m_dragClip && !ui::hovered(lanes)) SetMouseCursor(MOUSE_CURSOR_DEFAULT);
    // playhead
    if (lepp_take_playing(m_rt)) {
        const float px = xOf((double)lepp_take_play_position(m_rt));
        if (px >= lanes.x && px <= lanes.x + lanes.width) DrawLineEx({ px, area.y }, { px, area.y + area.height }, 2, WHITE);
    }
    ui::pushClip(lanes);   // balance endHScroll's popClip
    ui::endHScroll();
    ui::endScroll();
    if (removeId) lepp_arr_remove(m_rt, removeId);
}

void StudioApp::drawTakes(Rectangle r) {
    ui::card(r, T.panel, 0.04f);
    const int sr = std::max(1, lepp_get_sample_rate(m_rt));
    const bool rec = lepp_is_recording(m_rt) != 0;
    // forget ticks on deleted takes
    for (auto it = m_selected.begin(); it != m_selected.end();) {
        bool ok = false;
        for (int i = 0, n = lepp_take_count(m_rt); i < n; ++i) ok = ok || lepp_take_id(m_rt, i) == it->first;
        it = ok ? std::next(it) : m_selected.erase(it);
    }
    ui::text("TAKES IN RAM", r.x + 18, r.y + 14, 13, T.faint, true);
    char b[96];
    snprintf(b, sizeof(b), "%zu ticked   -   %.1f MB in RAM   -   nothing is on disk until you STORE it", m_selected.size(),
             lepp_take_memory_bytes(m_rt) / 1048576.0);
    ui::text(b, r.x + 130, r.y + 14, 13, T.dim);
    const bool any = !m_selected.empty();
    float bx = r.x + r.width - 18;
    auto rb = [&](float w, const std::string& l, ui::Style st, bool en) { bx -= w; const bool c = ui::button({ bx, r.y + 8, w, 28 }, l, st, en, 14); bx -= 8; return c; };
    if (rb(90, "Untick", ui::Style::Ghost, any)) m_selected.clear();
    if (rb(110, "-> loops", ui::Style::Ghost, any)) { for (auto& [id, t] : m_selected) if (!lepp_arr_add_track(m_rt, id, t)) fail(); m_selected.clear(); }
    ui::tooltip("Put the ticked tracks into the loops");
    if (rb(150, "STORE ticked...", ui::Style::Accent, any)) openStore();

    const Rectangle view{ r.x + 8, r.y + 44, r.width - 16, r.height - 52 };
    const int count = lepp_take_count(m_rt);
    float contentH = 0;
    for (int i = 0; i < count; ++i) contentH += 40 + 40.0f * lepp_take_track_count(m_rt, lepp_take_id(m_rt, i)) + 12;
    const float off = ui::beginScroll("takes", view, contentH);
    if (count == 0) ui::text("No takes yet. Press the red button: the Mix and every engine group are captured into RAM.", view.x + 12, view.y + 12, 15, T.faint);
    float y = view.y - off;
    int deleteId = 0;
    for (int i = 0; i < count; ++i) {
        const int id = lepp_take_id(m_rt, i);
        const bool live = rec && i == 0;
        const int tracks = lepp_take_track_count(m_rt, id);
        long long span = 0;
        for (int t = 0; t < tracks; ++t) span = std::max(span, lepp_take_track_frames(m_rt, id, t));
        const float h = 40 + 40.0f * tracks;
        if (y + h >= view.y && y <= view.y + view.height) {
            const Rectangle tc{ view.x + 4, y, view.width - 16, h };
            ui::card(tc, T.card, 0.05f);
            const std::string stamp = lepp_take_stamp(m_rt, id);
            const std::string tag = live ? "REC" : (stamp == "loaded" ? "WAV" : "TAKE " + std::to_string(count - i));
            ui::card({ tc.x + 10, y + 9, 64, 22 }, live ? T.rec : (stamp == "loaded" ? T.accent2 : T.accent), 0.4f);
            ui::textBox(tag, { tc.x + 10, y + 9, 64, 22 }, 13, Color{ 15, 15, 20, 255 }, 1, true);
            ui::text(pretty(stamp) + "    " + clock((double)span / sr), tc.x + 84, y + 10, 16, T.text, true);
            ui::textBox(lepp_take_info(m_rt, id), { tc.x + 330, y + 8, tc.width - 520, 24 }, 13, T.dim);
            if (!live) {
                if (ui::button({ tc.x + tc.width - 180, y + 7, 80, 26 }, "tick all", ui::Style::Ghost, true, 13))
                    for (int t = 0; t < tracks; ++t) m_selected.insert({ id, t });
                if (ui::button({ tc.x + tc.width - 92, y + 7, 80, 26 }, "delete", ui::Style::Ghost, true, 13)) deleteId = id;
                ui::tooltip("Free this take from RAM (its loops go too)");
            }
            for (int t = 0; t < tracks; ++t) {
                const float ty = y + 40 + 40.0f * t;
                const bool ticked = m_selected.count({ id, t }) != 0;
                const Rectangle cb{ tc.x + 12, ty + 8, 22, 22 };
                if (!live && ui::hovered(cb) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    if (ticked) m_selected.erase({ id, t }); else m_selected.insert({ id, t });
                }
                ui::card(cb, ticked ? T.accent : T.bg, 0.3f);
                ui::outline(cb, ticked ? T.accent : T.border, 0.3f);
                if (ticked) { DrawLineEx({ cb.x + 5, cb.y + 11 }, { cb.x + 9, cb.y + 16 }, 2.5f, WHITE); DrawLineEx({ cb.x + 9, cb.y + 16 }, { cb.x + 17, cb.y + 6 }, 2.5f, WHITE); }
                const std::string nm = lepp_take_track_name(m_rt, id, t);
                ui::textBox(nm, { tc.x + 44, ty + 6, 260, 26 }, 14, t == 0 ? T.accent2 : T.text, 0, t == 0);
                const float ww = std::max(120.0f, tc.width - 44 - 270 - 330);
                const Rectangle wr{ tc.x + 314, ty + 5, ww, 30 };
                ui::card(wr, Color{ 16, 17, 22, 255 }, 0.2f);
                drawWave(id, t, 0, std::max<long long>(span, 1), wr, t == 0 ? T.accent2 : ui::groupColor(t - 1));
                const int notes = lepp_take_track_notes(m_rt, id, t);
                ui::text(clock((double)lepp_take_track_frames(m_rt, id, t) / sr) + (notes ? "   " + std::to_string(notes) + " notes" : ""),
                         wr.x + wr.width + 10, ty + 12, 13, T.dim);
                if (!live) {
                    const float ax = tc.x + tc.width - 230;
                    const bool me = lepp_take_playing(m_rt) && m_listening == std::make_pair(id, t);
                    if (ui::button({ ax, ty + 6, 64, 28 }, me ? "stop" : "listen", me ? ui::Style::Good : ui::Style::Ghost, true, 13)) {
                        if (me) lepp_take_play_stop(m_rt);
                        else { const int a[1] = { id }, k[1] = { t }; if (lepp_take_select_playback(m_rt, a, k, 1)) { lepp_take_play_selected(m_rt); m_listening = { id, t }; } }
                    }
                    if (ui::button({ ax + 70, ty + 6, 76, 28 }, "-> loops", ui::Style::Ghost, true, 13) && !lepp_arr_add_track(m_rt, id, t)) fail();
                    if (ui::button({ ax + 152, ty + 6, 66, 28 }, "store", ui::Style::Ghost, true, 13)) { m_selected = { { id, t } }; openStore(); }
                }
            }
        }
        y += h + 12;
    }
    ui::endScroll();
    if (deleteId && !lepp_take_delete(m_rt, deleteId)) fail();
}

// ── STORE ────────────────────────────────────────────────────────────────
void StudioApp::openStore() {
    m_storeRows.clear();
    for (const auto& [id, t] : m_selected) {
        StoreRow r;
        r.take = id; r.track = t;
        const std::string src = lepp_take_track_source(m_rt, id, t);
        if (!src.empty()) {
            const std::filesystem::path sp(src);
            r.name = sp.stem().string();
            r.folder = sp.parent_path().string();
        } else {
            r.name = std::string(lepp_take_stamp(m_rt, id)) + "_" + fileSafe(lepp_take_track_name(m_rt, id, t));
        }
        for (int i = 0, n = lepp_arr_count(m_rt); i < n; ++i) {
            const int c = lepp_arr_clip_id(m_rt, i);
            if (lepp_arr_clip_take(m_rt, c) == id && lepp_arr_clip_track(m_rt, c) == t) { r.offset = lepp_arr_offset(m_rt, c); break; }
        }
        m_storeRows.push_back(r);
    }
    if (m_storeFolder.empty()) m_storeFolder = lepp_recording_folder();
    m_storeMixName = os::timestamp() + "_mix";
    m_storeOpen = true;
}

void StudioApp::drawStoreModal() {
    if (!m_storeOpen) return;
    const float rowsH = m_storeTogether ? 60.0f + 24.0f * m_storeRows.size() : 42.0f * m_storeRows.size();
    const float h = std::min((float)GetScreenHeight() - 80, 250 + rowsH);
    const Rectangle r = ui::beginModal("Store tracks", 820, h);
    namespace fs = std::filesystem;
    std::error_code ec;
    float y = r.y + 56;
    ui::text("Folder", r.x + 24, y + 6, 14, T.faint, true);
    ui::textBox(m_storeFolder, { r.x + 90, y, 560, 28 }, 15, T.text);
    if (ui::button({ r.x + r.width - 150, y, 126, 28 }, "change...", ui::Style::Ghost, true, 14)) {
        const std::string f = os::pickFolder("Store the tracks in this folder");
        if (!f.empty()) m_storeFolder = f;
    }
    y += 40;
    std::string picked;
    ui::text("Format", r.x + 24, y + 8, 14, T.faint, true);
    if (ui::combo("sfmt", { r.x + 90, y, 160, 32 }, kFormats[m_format], std::vector<std::string>(kFormats, kFormats + 5), picked))
        m_format = (int)(std::find(kFormats, kFormats + 5, picked) - kFormats);
    ui::toggle({ r.x + 280, y, 300, 32 }, "as ONE mixed file (at their loop positions)", m_storeTogether);
    y += 48;
    DrawLine((int)r.x + 20, (int)y, (int)(r.x + r.width - 20), (int)y, T.border);
    y += 12;

    auto folderOf = [&](const StoreRow& s) { return s.folder.empty() ? m_storeFolder : s.folder; };
    bool anyExists = false;
    const Rectangle list{ r.x + 16, y, r.width - 32, r.y + r.height - 70 - y };
    const float off = ui::beginScroll("storelist", list, rowsH);
    float ly = list.y - off;
    if (m_storeTogether) {
        ui::text("File name", list.x + 8, ly + 8, 14, T.faint, true);
        ui::textInput("mixname", { list.x + 100, ly, 460, 32 }, m_storeMixName);
        if (fs::exists(fs::path(m_storeFolder) / (m_storeMixName + ".wav"), ec)) { anyExists = true; ui::text("exists", list.x + 572, ly + 8, 14, T.warn, true); }
        ly += 44;
        for (const auto& s : m_storeRows) {
            ui::text("-  " + pretty(lepp_take_stamp(m_rt, s.take)) + "   " + lepp_take_track_name(m_rt, s.take, s.track) +
                     "   at " + clock((double)s.offset / std::max(1, lepp_get_sample_rate(m_rt))), list.x + 12, ly, 14, T.dim);
            ly += 24;
        }
    } else {
        for (size_t i = 0; i < m_storeRows.size(); ++i) {
            StoreRow& s = m_storeRows[i];
            ui::textBox(lepp_take_track_name(m_rt, s.take, s.track), { list.x + 8, ly, 250, 32 }, 14, T.dim);
            const std::string sid = "sname" + std::to_string(i);
            ui::textInput(sid.c_str(), { list.x + 268, ly, 400, 32 }, s.name);
            if (fs::exists(fs::path(folderOf(s)) / (s.name + ".wav"), ec)) {
                anyExists = true;
                ui::text(s.folder.empty() ? "exists" : "loaded file", list.x + 680, ly + 8, 14, T.warn, true);
            }
            ly += 42;
        }
    }
    ui::endScroll();

    const float by = r.y + r.height - 54;
    if (anyExists) ui::text("Save overwrites the marked files.  Save as new adds _2, _3... and never overwrites.", r.x + 24, by - 22, 13, T.warn);
    auto doSave = [&](bool asNew) {
        int saved = 0;
        if (m_storeTogether) {
            std::vector<int> ids, trs; std::vector<long long> offs;
            for (const auto& s : m_storeRows) { ids.push_back(s.take); trs.push_back(s.track); offs.push_back(s.offset); }
            const std::string name = asNew ? uniqueName(m_storeFolder, m_storeMixName) : m_storeMixName;
            const std::string path = (fs::path(m_storeFolder) / (name + ".wav")).string();
            if (lepp_take_mixdown_at(m_rt, ids.data(), trs.data(), offs.data(), (int)ids.size(), path.c_str(), m_format)) ++saved; else fail();
        } else {
            for (const auto& s : m_storeRows) {
                const std::string name = asNew ? uniqueName(folderOf(s), s.name) : s.name;
                const std::string path = (fs::path(folderOf(s)) / (name + ".wav")).string();
                if (lepp_take_save_track(m_rt, s.take, s.track, path.c_str(), m_format)) ++saved; else fail();
            }
        }
        if (saved) ui::toast(std::to_string(saved) + " file(s) stored (each with a .txt log)\n" + m_storeFolder);
        m_selected.clear();
        m_storeOpen = false;
    };
    if (ui::button({ r.x + r.width - 450, by, 130, 38 }, "Cancel", ui::Style::Ghost)) m_storeOpen = false;
    if (ui::button({ r.x + r.width - 310, by, 130, 38 }, "Save", ui::Style::Accent)) doSave(false);
    if (ui::button({ r.x + r.width - 170, by, 150, 38 }, "Save as new", ui::Style::Good)) doSave(true);
    if (IsKeyPressed(KEY_ESCAPE)) m_storeOpen = false;
    ui::endModal();
}

// ═════════════════════════════════════════════════════════════════════════
// LIBRARY
// ═════════════════════════════════════════════════════════════════════════
void StudioApp::drawLibrary(Rectangle r) {
    drawHeader(r, "Library", "plugins, recordings folder, and how the engine works");
    auto& cfg = ControlConfig::instance();
    const float colW = (r.width - 72) * 0.5f;

    // ── plugins ──────────────────────────────────────────────────────────
    const Rectangle p{ r.x + 24, r.y + 70, colW, r.height - 94 };
    ui::card(p, T.panel, 0.04f);
    ui::text("PLUGINS", p.x + 18, p.y + 16, 13, T.faint, true);
    if (ui::button({ p.x + 18, p.y + 44, 170, 34 }, "+ VST3 instrument", ui::Style::Accent, true, 15) ||
        ui::button({ p.x + 196, p.y + 44, 150, 34 }, "+ VST3 effect", ui::Style::Accent, true, 15)) {
        const int kind = GetMouseX() < p.x + 192 ? 1 : 4;
        const std::string path = os::openFile("VST3 plugin (*.vst3)\0*.vst3\0", "Add a VST3 plugin");
        if (!path.empty()) {
            const int n = lepp_vst3_scan(path.c_str(), kind);
            if (n <= 0) ui::toast(lepp_vst3_scan_error(), T.bad);
            for (int i = 0; i < n; ++i) {
                const std::string cls = lepp_vst3_class_name(i);
                cfg.addVst3({ kind, cls, path, cls });
                ui::toast("Added " + std::string(kind == 1 ? "instrument" : "effect") + ": " + cls);
            }
        }
    }
    if (ui::button({ p.x + 354, p.y + 44, 170, 34 }, "+ component DLL", ui::Style::Ghost, true, 15)) {
        const std::string path = os::openFile("LEPP component DLL (*.dll)\0*.dll\0", "Add a LEPP component DLL");
        if (!path.empty()) {
            const int n = lepp_plugin_probe(path.c_str());
            if (n <= 0) ui::toast(n < 0 ? lepp_plugin_probe_error() : "This DLL offers no components.", T.bad);
            for (int i = 0; i < n; ++i) {
                const int kind = lepp_plugin_probe_kind(i);
                const std::string comp = lepp_plugin_probe_name(i);
                if (lepp_register_plugin(m_rt, kind, comp.c_str(), path.c_str(), comp.c_str())) {
                    cfg.addComponentDll({ kind, comp, path, comp });
                    ui::toast("Added: " + comp);
                } else fail();
            }
        }
    }
    ui::tooltip("Your own engine / effect / input / game built against lepp_plugin.h");

    static const char* kKinds[] = { "", "engine", "audio API", "input", "effect", "layer", "game", "GraphicsInfo" };
    const Rectangle lv{ p.x + 10, p.y + 92, p.width - 20, p.height - 102 };
    const float rows = (float)(cfg.vst3Plugins.size() + cfg.componentDlls.size());
    const float off = ui::beginScroll("plugins", lv, rows * 52 + 20);
    float y = lv.y - off;
    if (rows == 0) ui::text("Nothing added yet. Added plugins appear in the Flow page's dropdowns.", lv.x + 10, y + 10, 14, T.faint);
    int rmVst = -1, rmDll = -1;
    for (size_t i = 0; i < cfg.vst3Plugins.size(); ++i, y += 52) {
        const auto& v = cfg.vst3Plugins[i];
        ui::card({ lv.x, y, lv.width - 10, 46 }, T.card, 0.15f);
        ui::card({ lv.x + 10, y + 12, 80, 22 }, v.kind == 1 ? T.accent : T.good, 0.4f);
        ui::textBox(v.kind == 1 ? "VST3 inst" : "VST3 fx", { lv.x + 10, y + 12, 80, 22 }, 12, Color{ 15, 15, 20, 255 }, 1, true);
        ui::textBox(v.name, { lv.x + 100, y + 4, lv.width - 170, 20 }, 15, T.text, 0, true);
        ui::textBox(v.path, { lv.x + 100, y + 24, lv.width - 170, 18 }, 12, T.faint);
        if (ui::button({ lv.x + lv.width - 50, y + 10, 30, 26 }, "x", ui::Style::Ghost)) rmVst = (int)i;
    }
    for (size_t i = 0; i < cfg.componentDlls.size(); ++i, y += 52) {
        const auto& d = cfg.componentDlls[i];
        ui::card({ lv.x, y, lv.width - 10, 46 }, T.card, 0.15f);
        ui::card({ lv.x + 10, y + 12, 80, 22 }, T.accent2, 0.4f);
        ui::textBox(d.kind >= 1 && d.kind <= 7 ? kKinds[d.kind] : "?", { lv.x + 10, y + 12, 80, 22 }, 12, Color{ 15, 15, 20, 255 }, 1, true);
        ui::textBox(d.name, { lv.x + 100, y + 4, lv.width - 170, 20 }, 15, T.text, 0, true);
        ui::textBox(d.path, { lv.x + 100, y + 24, lv.width - 170, 18 }, 12, T.faint);
        if (ui::button({ lv.x + lv.width - 50, y + 10, 30, 26 }, "x", ui::Style::Ghost)) rmDll = (int)i;
    }
    ui::endScroll();
    if (rmVst >= 0) { const auto v = cfg.vst3Plugins[(size_t)rmVst]; cfg.removeVst3(v.kind, v.name); }
    if (rmDll >= 0) { const auto d = cfg.componentDlls[(size_t)rmDll]; lepp_unregister_plugin(d.kind, d.name.c_str()); cfg.removeComponentDll(d.kind, d.name); }

    // ── settings + how it works ──────────────────────────────────────────
    const Rectangle s{ p.x + colW + 24, r.y + 70, colW, r.height - 94 };
    ui::card(s, T.panel, 0.04f);
    ui::text("RECORDINGS", s.x + 18, s.y + 16, 13, T.faint, true);
    ui::textBox(lepp_recording_folder(), { s.x + 18, s.y + 40, s.width - 160, 26 }, 14, T.text);
    if (ui::button({ s.x + s.width - 130, s.y + 40, 112, 28 }, "open folder", ui::Style::Ghost, true, 14)) os::openInExplorer(lepp_recording_folder());

    ui::text("HOW THE SOUND FLOWS", s.x + 18, s.y + 96, 13, T.faint, true);
    // diagram
    struct Box { const char* t; Color c; };
    const Box chain[] = { { "input", T.accent }, { "engine", T.accent }, { "effects", T.accent }, { "fader", T.accent },
                          { "sum", T.accent2 }, { "looper", T.accent2 }, { "TAKE", T.rec }, { "click", T.warn }, { "out", T.good } };
    const float bw = (s.width - 36 - 8 * 10) / 9.0f;
    float bx = s.x + 18;
    const float dy = s.y + 124;
    for (int i = 0; i < 9; ++i) {
        ui::card({ bx, dy, bw, 40 }, ui::mix(chain[i].c, T.panel, 0.65f), 0.25f);
        ui::outline({ bx, dy, bw, 40 }, chain[i].c, 0.25f);
        ui::textBox(chain[i].t, { bx, dy, bw, 40 }, 13, T.text, 1, true);
        if (i < 8) DrawTriangle({ bx + bw + 2, dy + 15 }, { bx + bw + 2, dy + 25 }, { bx + bw + 8, dy + 20 }, T.dim);
        bx += bw + 10;
    }
    ui::text("one lane per engine group", s.x + 18, dy + 48, 12, T.accent);
    ui::text("all groups together", s.x + 18 + 4 * (bw + 10), dy + 48, 12, T.accent2);
    const char* lines[] = {
        "- Every engine group renders on the audio thread, through its OWN effects,",
        "  then its fader; all groups are added together.",
        "- A take copies the Mix (everything except the click) and each group's",
        "  own track (after its effects, before its fader) into lock-free buffers;",
        "  a background thread moves them into RAM. The audio thread never waits",
        "  for the disk or for this window.",
        "- The loops (clips) are only READ by the audio thread. Moving one changes",
        "  a single number -- no lock, no copy -- so dragging never stutters.",
        "- 'Record WITH the loops' adds them before the take is captured; 'over",
        "  the loops' adds them after, so you hear them but the take stays clean.",
        "- Effect and engine screens open in their own windows (amp, EQ, ...).",
        "  Any number can be open at once: each is its own small program.",
    };
    float ly = dy + 80;
    for (const char* l : lines) { ui::text(l, s.x + 18, ly, 14, T.dim); ly += 21; }
}
