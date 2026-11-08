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
// Rate for drawing time. With no audio running the engine reports 0; a fallback
// of 1 would make a loaded WAV millions of "seconds" long and freeze the timeline.
int displayRate(LeppRuntime* rt) { const int sr = lepp_get_sample_rate(rt); return sr > 0 ? sr : 48000; }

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
    if (g) {
        addEffect(g, "eq");
        m_showChannels[g] = true;
        const int f = lepp_effect_add_to_channel(m_rt, g, 0, "amp");
        if (f) m_chFx[g][0].push_back({ f, "amp" }); else fail();
        const int f2 = lepp_effect_add_to_channel(m_rt, g, 9, "eq");
        if (f2) m_chFx[g][9].push_back({ f2, "eq" });
    }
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
    lepp_arr_set_into_take(m_rt, c2, 1);
    lepp_fx_slot_add(m_rt, c2, "eq");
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
        if (!lepp_set_audio_api(m_rt, m_api.c_str()) && !lepp_set_audio_api(m_rt, (m_api = "PortAudio").c_str())) fail("No audio output could be opened.");
        if (const char* e = lepp_current_music_engine(m_rt); e && *e) m_engine = e;
    }
    lepp_game_tick(m_rt);
    if (!lepp_current_music_engine_is_vst3(m_rt)) if (const char* e = lepp_current_music_engine(m_rt); e && *e) m_engine = e;
    if (const char* in = lepp_current_input(m_rt); in && *in) m_input = in;

    const float W = (float)GetScreenWidth(), H = (float)GetScreenHeight();
    ui::room({ 0, 0, W, H });
    drawSidebar({ 0, 0, 200, H });
    const Rectangle body{ 200, 0, W - 200, H };
    switch (m_page) {
        case Page::Flow:    drawFlow(body); break;
        case Page::Studio:  drawStudio(body); break;
        case Page::Library: drawLibrary(body); break;
    }
    drawStoreModal();
    drawFxModal();
    drawExportModal();
}

void StudioApp::drawSidebar(Rectangle r) {
    ui::woodCheek(r);
    // the brand plate
    const Rectangle plate{ 14, 16, r.width - 28, 70 };
    ui::rackPanel(plate, true);
    ui::text("LEPP", plate.x + 26, plate.y + 12, 34, Color{ 30, 30, 32, 255 }, true);
    ui::engrave("studio", plate.x + 28, plate.y + 48, 10, Color{ 40, 40, 44, 255 });
    ui::led({ plate.x + plate.width - 26, plate.y + 24 }, lepp_get_sample_rate(m_rt) > 0, T.good, 4);
    ui::engrave("power", plate.x + plate.width - 52, plate.y + 36, 8, Color{ 40, 40, 44, 255 });

    struct Item { Page p; const char* label; const char* hint; };
    const Item items[] = {
        { Page::Flow,    "Rack",    "inputs, engines, effects, mixer" },
        { Page::Studio,  "Studio",  "record, loops, takes" },
        { Page::Library, "Library", "plugins, settings, help" },
    };
    float y = 110;
    for (const auto& it : items) {
        const Rectangle b{ 14, y, r.width - 28, 58 };
        const bool on = m_page == it.p;
        ui::rackPanel(b);
        ui::led({ b.x + 24, b.y + 29 }, on, T.accent, 4.5f);
        ui::engrave(it.label, b.x + 40, b.y + 14, 15, on ? T.text : T.dim);
        ui::text(it.hint, b.x + 40, b.y + 34, 11, T.faint);
        if (ui::hovered(b) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) m_page = it.p;
        y += 66;
    }

    // status: a little LCD
    const Rectangle st{ 14, r.height - 192, r.width - 28, 176 };
    ui::rackPanel(st);
    const Rectangle d{ st.x + 12, st.y + 26, st.width - 24, st.height - 38 };
    ui::lcd(d);
    const bool rec = lepp_is_recording(m_rt) != 0;
    const int sr = lepp_get_sample_rate(m_rt);
    char b[64];
    ui::lcdText(rec ? "* REC" : (lepp_take_playing(m_rt) ? "> PLAY" : "  IDLE"), { d.x + 8, d.y + 4, d.width, 18 }, 15, rec ? T.bad : T.lcdText);
    ui::lcdText(sr > 0 ? std::to_string(sr) + " Hz" : "NO OUTPUT", { d.x + 8, d.y + 24, d.width, 18 }, 14, T.lcdText);
    snprintf(b, sizeof(b), "%d GROUP%s", lepp_group_count(m_rt) + 1, lepp_group_count(m_rt) ? "S" : "");
    ui::lcdText(b, { d.x + 8, d.y + 42, d.width, 18 }, 14, T.lcdText);
    snprintf(b, sizeof(b), "RAM %.0f MB", lepp_take_memory_bytes(m_rt) / 1048576.0 + 0.5);
    ui::lcdText(b, { d.x + 8, d.y + 60, d.width, 18 }, 14, T.lcdText);
    float loadAvg = 0, loadPeak = 0, limDb = 0; unsigned long long overruns = 0, misses = 0;
    lepp_audio_stats(m_rt, &loadAvg, &loadPeak, &overruns, &misses, &limDb);
    static float shownPeak = 0, shownLim = 0;
    shownPeak = std::max(loadPeak, shownPeak * 0.97f); shownLim = std::min(limDb, shownLim * 0.97f);
    snprintf(b, sizeof(b), "DSP %.0f%% / %.0f%%", loadAvg * 100.0f, shownPeak * 100.0f);
    ui::lcdText(b, { d.x + 8, d.y + 78, d.width, 18 }, 14, shownPeak > 0.8f ? T.bad : T.lcdText);
    snprintf(b, sizeof(b), "DROPS %llu", overruns + misses);
    ui::lcdText(b, { d.x + 8, d.y + 96, d.width, 18 }, 14, overruns + misses ? T.bad : ui::withAlpha(T.lcdText, 0.6f));
    if (shownLim < -0.1f) { snprintf(b, sizeof(b), "LIMIT %.1f dB", shownLim); ui::lcdText(b, { d.x + 8, d.y + 114, d.width, 18 }, 14, T.warn); }
}

void StudioApp::drawHeader(Rectangle r, const char* title, const char* subtitle) {
    ui::engrave(title, r.x + 28, r.y + 20, 22, T.text);
    ui::text(subtitle, r.x + 30 + ui::textWidth(title, 22, true) * 1.35f + 18, r.y + 26, 14, T.dim);
}

// ═════════════════════════════════════════════════════════════════════════
// RACK (the Flow page): the output unit on top, one rack unit per engine
// group on the left, the mixing console on the right.
// ═════════════════════════════════════════════════════════════════════════
namespace {
constexpr float kRowH = 74;        // the module row (input / layer / engine / graphics)
constexpr float kPedalW = 104, kPedalH = 92, kPedalGap = 12;
constexpr float kChanColW = 132, kChanH = 112;
float chipWidth(const std::string& n) { (void)n; return kPedalW; }
const Color kPedalColors[] = { { 150, 40, 36, 255 }, { 36, 92, 140, 255 }, { 42, 116, 70, 255 }, { 170, 120, 30, 255 },
                               { 96, 60, 130, 255 }, { 40, 40, 44, 255 }, { 150, 150, 150, 255 } };
// (chipWidth: kept for the pedal layout's width rule)
Color pedalColor(const std::string& n) {
    if (n == "amp")     return { 150, 38, 34, 255 };    // red
    if (n == "eq")      return { 52, 86, 120, 255 };    // steel blue
    if (n == "cabinet") return { 44, 44, 48, 255 };     // black tolex
    if (n == "water")   return { 36, 110, 112, 255 };   // teal
    unsigned h = 7;
    for (char c : n) h = h * 31 + (unsigned char)c;
    return kPedalColors[h % 7];
}
}

int StudioApp::fxRows(int id, float fxW) const {
    const int perRow = std::max(1, (int)((fxW - 120) / (kPedalW + kPedalGap)));
    auto it = m_fx.find(id);
    const int n = it == m_fx.end() ? 0 : (int)it->second.size();
    return std::max(1, (n + perRow) / perRow);   // +1: the "add" slot
}

float StudioApp::laneHeight(int id, float laneW) const {
    float h = 44 + kRowH + 14 + fxRows(id, laneW - 60) * (kPedalH + 14) + 16;
    auto ch = m_showChannels.find(id);
    if (ch != m_showChannels.end() && ch->second) {
        const int chans = std::max(1, lepp_group_channel_count(m_rt, id));
        const int perRow = std::max(1, (int)((laneW - 60) / (kChanColW + 8)));
        h += 30 + ((chans + perRow - 1) / perRow) * (kChanH + 10);
    }
    return h;
}

void StudioApp::drawFlow(Rectangle r) {
    drawHeader(r, "Rack", "each engine group is a rack unit; the console mixes them into your speakers");

    // ── the output unit (global) ─────────────────────────────────────────
    const Rectangle top{ r.x + 20, r.y + 60, r.width - 40, 86 };
    ui::rackPanel(top, true);
    const Color ink{ 34, 34, 38, 255 };
    float x = top.x + 34;
    std::string picked;
    auto label = [&](const char* l, float lx) { ui::engrave(l, lx, top.y + 12, 10, ink); };

    label("sound output", x);
    if (ui::combo("api", { x, top.y + 32, 200, 34 }, m_api, names(lepp_audio_api_count, lepp_audio_api_name), picked)) {
        if (lepp_set_audio_api(m_rt, picked.c_str())) { m_api = picked; ui::toast("Output: " + picked); } else fail();
    }
    if (lepp_component_has_ui(m_rt, LEPP_SLOT_AUDIO_API)) {
        const bool vis = lepp_component_ui(m_rt, LEPP_SLOT_AUDIO_API, LEPP_UI_QUERY) == 1;
        if (ui::button({ x + 208, top.y + 32, 70, 34 }, vis ? "hide" : "show", vis ? ui::Style::Accent : ui::Style::Normal, true, 13))
            lepp_component_ui(m_rt, LEPP_SLOT_AUDIO_API, LEPP_UI_TOGGLE);
        ui::tooltip("The output device's own screen (device, buffer size)");
    }
    x += 300;

    label("sample rate", x);
    const int sr = lepp_get_sample_rate(m_rt);
    const std::vector<std::string> rates = { "44100", "48000", "88200", "96000", "192000" };
    if (ui::combo("rate", { x, top.y + 32, 120, 34 }, sr > 0 ? std::to_string(sr) : "-", rates, picked)) {
        if (lepp_set_audio_api_sample_rate(m_rt, std::stoi(picked))) ui::toast("Sample rate: " + picked + " Hz"); else fail();
    }
    ui::tooltip("The rate of every engine, effect and the output.\nA guitar input keeps its own rate and is converted.");
    x += 144;

    label("game", x);
    std::vector<std::string> games = { "None" };
    for (const auto& n : names(lepp_game_count, lepp_game_name)) if (n != "None") games.push_back(n);
    if (ui::combo("game", { x, top.y + 32, 200, 34 }, m_game, games, picked)) {
        if (lepp_set_game(m_rt, picked.c_str())) m_game = picked; else fail();
    }
    if (lepp_component_has_ui(m_rt, LEPP_SLOT_GAME)) {
        const bool vis = lepp_component_ui(m_rt, LEPP_SLOT_GAME, LEPP_UI_QUERY) == 1;
        if (ui::button({ x + 208, top.y + 32, 70, 34 }, vis ? "hide" : "show", vis ? ui::Style::Accent : ui::Style::Normal, true, 13))
            lepp_component_ui(m_rt, LEPP_SLOT_GAME, LEPP_UI_TOGGLE);
    }
    x += 300;
    if (x + 120 < top.x + top.width - 40) {
        label("output", x);
        const Rectangle d{ x, top.y + 32, std::min(220.0f, top.x + top.width - 40 - x), 34 };
        ui::lcd(d);
        ui::lcdText(sr > 0 ? m_api + "  " + std::to_string(sr / 1000) + "k" : "CLOSED", { d.x + 8, d.y, d.width - 16, d.height }, 16, sr > 0 ? T.lcdText : T.bad);
    }

    // ── layout: rack on the left, console on the right ───────────────────
    std::vector<int> ids = { 0 };
    for (int i = 0, n = lepp_group_count(m_rt); i < n; ++i) ids.push_back(lepp_group_id(m_rt, i));
    const float area = r.height - (top.y + top.height + 16) - 16;
    const float consoleW = std::min(r.width * 0.36f, std::max(260.0f, 112.0f * (float)ids.size() + 40));
    const Rectangle rack{ r.x + 20, top.y + top.height + 16, r.width - 40 - consoleW - 16, area };
    const Rectangle console{ rack.x + rack.width + 16, rack.y, consoleW, area };

    ui::rackRails(rack);
    const Rectangle inner{ rack.x + 18, rack.y, rack.width - 36, rack.height };
    float contentH = 0;
    for (int id : ids) contentH += laneHeight(id, inner.width) + 8;
    contentH += 110;
    const float off = ui::beginScroll("rack", inner, contentH);
    float y = inner.y - off;
    Vector2 dummy{};
    for (int id : ids) y += drawLane(id, inner.x, y, inner.width, dummy) + 8;
    drawAddLane(inner.x, y, inner.width);
    ui::endScroll();

    drawConsole(console, ids);
}

void StudioApp::drawConsole(Rectangle r, const std::vector<int>& ids) {
    ui::woodCheek({ r.x, r.y, 16, r.height });
    ui::woodCheek({ r.x + r.width - 16, r.y, 16, r.height });
    const Rectangle desk{ r.x + 16, r.y, r.width - 32, r.height };
    ui::rackPanel(desk);
    ui::engrave("console", desk.x + 26, desk.y + 10, 11, T.dim);
    const float stripW = 104;
    const float contentW = stripW * ids.size();
    const Rectangle view{ desk.x + 8, desk.y + 28, desk.width - 16, desk.height - 36 };
    const float off = ui::beginHScroll("console", view, contentW);
    for (size_t i = 0; i < ids.size(); ++i) {
        const int id = ids[i];
        const Color gc = ui::groupColor((int)i);
        const Rectangle s{ view.x + i * stripW - off, view.y, stripW - 6, view.height - 10 };
        DrawRectangleRec(s, Color{ 30, 31, 34, 255 });
        DrawRectangleLinesEx(s, 1, Color{ 12, 12, 13, 255 });
        ui::tape({ s.x + 6, s.y + 6, s.width - 12, 26 }, std::to_string(i + 1) + " " + groupName(id), gc);
        char sid[32];
        snprintf(sid, sizeof(sid), "vu%d", id);
        const float pk = std::max(lepp_group_peak(m_rt, id, 0), lepp_group_peak(m_rt, id, 1));
        ui::vu(sid, { s.x + 8, s.y + 40, s.width - 16, 54 }, pk);
        float pan = lepp_group_pan(m_rt, id);
        snprintf(sid, sizeof(sid), "pan%d", id);
        if (ui::knob(sid, { s.x + s.width * 0.5f, s.y + 128 }, 16, pan, -1.0f, 1.0f, "pan", "pan %+.2f", 0.0f, gc)) lepp_group_set_pan(m_rt, id, pan);
        const bool m = lepp_group_mute(m_rt, id) != 0, so = lepp_group_solo(m_rt, id) != 0;
        if (ui::chip({ s.x + 10, s.y + 172, (s.width - 26) * 0.5f, 26 }, "MUTE", m, T.accent2)) lepp_group_set_mute(m_rt, id, !m);
        if (ui::chip({ s.x + 16 + (s.width - 26) * 0.5f, s.y + 172, (s.width - 26) * 0.5f, 26 }, "SOLO", so, T.warn)) lepp_group_set_solo(m_rt, id, !so);
        // fader + LED ladder
        float db = dbOf(lepp_group_gain(m_rt, id));
        snprintf(sid, sizeof(sid), "fad%d", id);
        const float fy = s.y + 210, fh = std::max(120.0f, s.height - 210 - 34);
        if (ui::fader(sid, { s.x + 10, fy, 50, fh }, db, -60.0f, 6.0f, "%.1f dB", 0.0f)) lepp_group_set_gain(m_rt, id, gainOf(db));
        ui::meter({ s.x + 68, fy + 8, 8, fh - 16 }, lepp_group_peak(m_rt, id, 0), true);
        ui::meter({ s.x + 80, fy + 8, 8, fh - 16 }, lepp_group_peak(m_rt, id, 1), true);
        char lb[16];
        snprintf(lb, sizeof(lb), db <= -59.9f ? "-INF" : "%+.1f", db);
        const Rectangle d{ s.x + 10, s.y + s.height - 28, s.width - 20, 22 };
        ui::lcd(d);
        ui::lcdText(lb, d, 14, T.lcdText, 1);
    }
    ui::endHScroll();
}

float StudioApp::drawLane(int id, float x, float y, float w, Vector2& anchor) {
    (void)anchor;
    const int idx = groupIndex(id);
    const Color gc = ui::groupColor(idx);
    const float h = laneHeight(id, w);
    const Rectangle unit{ x, y, w, h };
    ui::rackPanel(unit);
    std::string picked;

    // ── tape label + remove ──────────────────────────────────────────────
    ui::tape({ x + 30, y + 10, 230, 26 }, std::to_string(idx + 1) + "  " + groupName(id), gc);
    ui::engrave(id == 0 ? "main group" : "engine group", x + 274, y + 17, 10, T.faint);
    if (id != 0) {
        if (ui::button({ x + w - 120, y + 8, 90, 28 }, "remove", ui::Style::Danger, true, 12)) {
            lepp_group_remove(m_rt, id);
            m_fx.erase(id); m_chFx.erase(id); m_channelMuted.erase(id); m_showChannels.erase(id);
            return h;
        }
        ui::tooltip("Remove this group (its engine, input, layer and effects)");
    }

    // ── module row: INPUT -> LAYER -> ENGINE -> GRAPHICSINFO ─────────────
    const float rowY = y + 44;
    const float modW = (w - 60 - 3 * 28) / 4.0f;
    float mx = x + 30;
    auto module = [&](const char* title) {
        const Rectangle m{ mx, rowY, modW, kRowH };
        DrawRectangleRec(m, Color{ 0, 0, 0, 60 });
        DrawRectangleLinesEx(m, 1, Color{ 0, 0, 0, 120 });
        ui::engrave(title, m.x + 10, m.y + 7, 10, T.dim);
        return m;
    };
    auto arrow = [&](float ax) {   // patch cable between modules
        const float cy = rowY + kRowH * 0.5f + 8;
        ui::jack({ ax - 2, cy }, 4);
        ui::jack({ ax + 26, cy }, 4);
        DrawSplineSegmentBezierCubic({ ax - 2, cy }, { ax + 8, cy + 14 }, { ax + 16, cy + 14 }, { ax + 26, cy }, 3.0f, ui::mix(gc, Color{ 0, 0, 0, 255 }, 0.25f));
    };
    // a selector + show/hide key in a module
    auto selector = [&](Rectangle m, const std::string& sid, const std::string& cur, const std::vector<std::string>& opts,
                        const std::vector<std::string>* notes, int vis) {
        const float kw = vis >= 0 ? 62.0f : 0.0f;
        bool chosen = ui::combo(sid.c_str(), { m.x + 10, m.y + 28, m.width - 20 - (kw ? kw + 6 : 0), 34 }, cur, opts, picked, notes);
        int toggled = 0;
        if (vis >= 0 && ui::button({ m.x + m.width - 10 - kw, m.y + 28, kw, 34 }, vis ? "hide" : "show", vis ? ui::Style::Accent : ui::Style::Normal, true, 13))
            toggled = 1;
        return std::make_pair(chosen, toggled);
    };

    // INPUT
    {
        const Rectangle m = module("input");
        const auto opts = inputOptions();
        std::vector<std::string> notes(opts.size());
        for (size_t i = 0; i < opts.size(); ++i) {
            const int owner = lepp_group_input_owner(m_rt, opts[i].c_str());
            if (opts[i] != "None" && owner >= 0 && owner != id) notes[i] = "group " + std::to_string(groupIndex(owner) + 1);
        }
        const std::string cur = id == 0 ? m_input : std::string(lepp_group_input(m_rt, id));
        const int vis = id == 0 ? lepp_component_ui(m_rt, LEPP_SLOT_INPUT, LEPP_UI_QUERY) : lepp_group_input_ui(m_rt, id, LEPP_UI_QUERY);
        auto [chosen, tog] = selector(m, "in" + std::to_string(id), cur.empty() ? "None" : cur, opts, &notes, vis);
        if (chosen) { if (id == 0) setInput(picked); else if (!lepp_group_set_input(m_rt, id, picked.c_str())) fail(); }
        if (tog) { if (id == 0) lepp_component_ui(m_rt, LEPP_SLOT_INPUT, LEPP_UI_TOGGLE); else lepp_group_input_ui(m_rt, id, LEPP_UI_TOGGLE); }
        mx += modW + 28;
        arrow(mx - 28);
    }
    // TRANSLATION LAYER
    {
        const Rectangle m = module("translation layer");
        std::vector<std::string> opts = names(lepp_translation_layer_count, lepp_translation_layer_name);
        if (std::find(opts.begin(), opts.end(), "None") == opts.end()) opts.insert(opts.begin(), "None");
        const std::string cur = lepp_group_layer(m_rt, id);
        const int vis = lepp_group_layer_ui(m_rt, id, LEPP_UI_QUERY);
        auto [chosen, tog] = selector(m, "lay" + std::to_string(id), cur.empty() ? "None" : cur, opts, nullptr, vis);
        if (chosen && !lepp_group_set_layer(m_rt, id, picked.c_str())) fail();
        if (tog) lepp_group_layer_ui(m_rt, id, LEPP_UI_TOGGLE);
        ui::tooltipFor(m, "Reshapes this group's input events before its engine sees them.");
        mx += modW + 28;
        arrow(mx - 28);
    }
    // ENGINE
    {
        const Rectangle m = module("engine");
        const std::vector<std::string> opts = id == 0 ? engineOptions() : names(lepp_music_engine_count, lepp_music_engine_name);
        const int vis = id == 0 ? lepp_component_ui(m_rt, LEPP_SLOT_ENGINE, LEPP_UI_QUERY) : lepp_group_engine_ui(m_rt, id, LEPP_UI_QUERY);
        auto [chosen, tog] = selector(m, "eng" + std::to_string(id), groupName(id), opts, nullptr, vis);
        if (chosen) {
            if (id == 0) setEngine(picked);
            else if (!lepp_group_set_engine(m_rt, id, picked.c_str())) fail();
            m_channelMuted.erase(id); m_chFx.erase(id);
        }
        if (tog) { if (id == 0) lepp_component_ui(m_rt, LEPP_SLOT_ENGINE, LEPP_UI_TOGGLE); else lepp_group_engine_ui(m_rt, id, LEPP_UI_TOGGLE); }
        const int chans = lepp_group_channel_count(m_rt, id);
        if (chans > 1) {
            const bool open = m_showChannels[id];
            if (ui::chip({ m.x + m.width - 110, m.y + 4, 100, 20 }, std::to_string(chans) + " channels", open, gc)) m_showChannels[id] = !open;
            ui::tooltip("Show its channels: mute each one, give each its own effects");
        }
        mx += modW + 28;
        arrow(mx - 28);
    }
    // GRAPHICSINFO (the tap games read; one group at a time)
    {
        const Rectangle m = module("graphicsinfo");
        const bool here = lepp_graphics_info_enabled(m_rt) && lepp_graphics_group(m_rt) == id;
        bool on = here;
        if (ui::toggle({ m.x + 10, m.y + 30, 64, 30 }, "", on, T.good)) {
            if (on) {
                if (std::string(lepp_graphics_info_impl(m_rt)) == "None") {
                    const auto impls = names(lepp_graphics_info_impl_count, lepp_graphics_info_impl_name);
                    for (const auto& n : impls) if (n != "None") { lepp_set_graphics_info_impl(m_rt, n.c_str()); break; }
                }
                lepp_set_graphics_info_enabled(m_rt, 1);
                if (!lepp_set_graphics_group(m_rt, id)) fail();
            } else {
                lepp_set_graphics_info_enabled(m_rt, 0);
                if (!lepp_reapply_graphics(m_rt)) fail();
            }
        }
        ui::tooltip("Feed this group's notes/audio to GraphicsInfo (games and visualisers).\nOnly one group at a time: switching it on here moves it.");
        const std::string impl = lepp_graphics_info_impl(m_rt);
        if (ui::combo(("gfx" + std::to_string(id)).c_str(), { m.x + 60, m.y + 28, m.width - 70, 34 }, here ? impl : "off",
                      names(lepp_graphics_info_impl_count, lepp_graphics_info_impl_name), picked)) {
            lepp_set_graphics_info_impl(m_rt, picked.c_str());
            lepp_set_graphics_info_enabled(m_rt, picked != "None");
            if (!lepp_set_graphics_group(m_rt, id)) fail();
        }
    }

    // ── pedalboard: this group's effect chain ────────────────────────────
    const float pbY = rowY + kRowH + 14;
    const Rectangle board{ x + 30, pbY, w - 60, fxRows(id, w - 60) * (kPedalH + 14) + 4 };
    DrawRectangleRec(board, Color{ 24, 24, 26, 255 });
    for (float gy = board.y + 6; gy < board.y + board.height; gy += 10) DrawLineEx({ board.x, gy }, { board.x + board.width, gy }, 1, Color{ 18, 18, 20, 255 });  // carpet
    ui::engrave("inserts -  signal flows left to right", board.x + 10, board.y + 4, 9, T.faint);
    {
        auto& list = m_fx[id];
        const int perRow = std::max(1, (int)((board.width - 120) / (kPedalW + kPedalGap)));
        int removeIdx = -1;
        for (size_t i = 0; i <= list.size(); ++i) {
            const int row = (int)i / perRow, col = (int)i % perRow;
            const Rectangle p{ board.x + 14 + col * (kPedalW + kPedalGap), board.y + 18 + row * (kPedalH + 14), kPedalW, kPedalH - 8 };
            if (i == list.size()) {   // the empty slot: add an effect
                DrawRectangleRoundedLinesEx(p, 0.12f, 6, 1.5f, ui::withAlpha(T.dim, 0.5f));
                ui::engrave("add", p.x + p.width * 0.5f - 12, p.y + 14, 10, T.faint);
                if (ui::combo(("addfx" + std::to_string(id)).c_str(), { p.x + 6, p.y + p.height - 36, p.width - 12, 28 }, "+ fx", effectOptions(), picked))
                    addEffect(id, picked);
                ui::tooltip("Add an effect at the end of this group's chain (only this group goes through it)");
                break;
            }
            const int vis = lepp_effect_ui(m_rt, list[i].id, LEPP_UI_QUERY);
            const int hit = ui::stomp(p, list[i].name, vis == 1, pedalColor(list[i].name));
            ui::tooltipFor(p, vis >= 0 ? "Click: show / hide its screen" : "This effect has no screen");
            if (hit == 1 && vis >= 0) lepp_effect_ui(m_rt, list[i].id, LEPP_UI_TOGGLE);
            if (hit == 2) removeIdx = (int)i;
            if (col + 1 < perRow && i + 1 <= list.size()) {   // cable to the next pedal
                const float cy = p.y + 30;
                DrawSplineSegmentBezierCubic({ p.x + p.width, cy }, { p.x + p.width + 6, cy + 10 }, { p.x + p.width + kPedalGap - 6, cy + 10 },
                                             { p.x + p.width + kPedalGap, cy }, 2.5f, Color{ 14, 14, 14, 255 });
            }
        }
        if (removeIdx >= 0) { lepp_effect_remove(m_rt, list[(size_t)removeIdx].id); list.erase(list.begin() + removeIdx); }
    }

    // ── channels: mute + per-channel inserts ─────────────────────────────
    if (m_showChannels[id]) {
        const int chans = lepp_group_channel_count(m_rt, id);
        const bool split = lepp_group_can_split_channels(m_rt, id) != 0;
        float cy = board.y + board.height + 12;
        ui::engrave("channels", x + 30, cy, 10, T.dim);
        ui::text(split ? "each channel can have its own effects (they run on that channel alone, before the group's inserts)"
                       : "this engine cannot split its channels: per-channel effects need e.g. SoundFontEngine",
                 x + 110, cy - 2, 12, split ? T.faint : T.warn);
        cy += 20;
        auto& muted = m_channelMuted[id];
        muted.resize((size_t)std::max(0, chans), false);
        auto& chFx = m_chFx[id];
        const int perRow = std::max(1, (int)((w - 60) / (kChanColW + 8)));
        for (int c = 0; c < chans; ++c) {
            const Rectangle col{ x + 30 + (c % perRow) * (kChanColW + 8), cy + (c / perRow) * (kChanH + 10), kChanColW, kChanH };
            DrawRectangleRec(col, Color{ 0, 0, 0, 70 });
            DrawRectangleLinesEx(col, 1, Color{ 0, 0, 0, 140 });
            ui::engrave("ch " + std::to_string(c + 1), col.x + 8, col.y + 7, 10, T.dim);
            const bool on = !muted[(size_t)c];
            if (ui::chip({ col.x + col.width - 58, col.y + 4, 50, 20 }, on ? "ON" : "MUTE", on, on ? T.good : T.accent2)) {
                muted[(size_t)c] = on;
                lepp_group_set_channel_muted(m_rt, id, c, on ? 1 : 0);
            }
            auto& list = chFx[c];
            float py = col.y + 30;
            int removeIdx = -1;
            for (size_t i = 0; i < list.size() && py + 26 < col.y + col.height - 34; ++i, py += 28) {
                const Rectangle pr{ col.x + 6, py, col.width - 12, 24 };
                const int vis = lepp_effect_ui(m_rt, list[i].id, LEPP_UI_QUERY);
                if (ui::chip({ pr.x, pr.y, pr.width - 26, pr.height }, list[i].name, vis == 1, pedalColor(list[i].name)) && vis >= 0)
                    lepp_effect_ui(m_rt, list[i].id, LEPP_UI_TOGGLE);
                if (ui::button({ pr.x + pr.width - 22, pr.y, 22, 24 }, "x", ui::Style::Normal, true, 11)) removeIdx = (int)i;
            }
            if (removeIdx >= 0) { lepp_effect_remove(m_rt, list[(size_t)removeIdx].id); list.erase(list.begin() + removeIdx); }
            if (!split) continue;
            if (ui::combo(("chfx" + std::to_string(id) + "_" + std::to_string(c)).c_str(), { col.x + 6, col.y + col.height - 32, col.width - 12, 26 },
                          "+ fx", effectOptions(), picked)) {
                int fid;
                if (picked.rfind(kVst3, 0) == 0) {
                    const Vst3Entry* v = ControlConfig::instance().findVst3(4, picked.substr(kVst3.size()));
                    fid = v ? lepp_effect_add_vst3_to_channel(m_rt, id, c, v->path.c_str(), v->cls.c_str()) : 0;
                } else {
                    fid = lepp_effect_add_to_channel(m_rt, id, c, picked.c_str());
                }
                if (fid) list.push_back({ fid, picked }); else fail();
            }
        }
    }
    return h;
}

void StudioApp::drawAddLane(float x, float y, float w) {
    const Rectangle r{ x, y, w, 96 };
    ui::rackPanel(r);
    DrawRectangleRec({ x + 30, y + 14, w - 60, 68 }, Color{ 0, 0, 0, 50 });
    ui::engrave("blank unit - add an engine group", x + 40, y + 20, 11, T.dim);
    ui::text("another engine playing at the same time (e.g. a piano behind the guitar)", x + 40, y + 38, 13, T.faint);
    std::string picked;
    if (ui::combo("newEng", { x + 40, y + 56, 220, 30 }, m_newEngine, names(lepp_music_engine_count, lepp_music_engine_name), picked)) m_newEngine = picked;
    const auto opts = inputOptions();
    std::vector<std::string> notes(opts.size());
    for (size_t i = 0; i < opts.size(); ++i) {
        const int owner = lepp_group_input_owner(m_rt, opts[i].c_str());
        if (opts[i] != "None" && owner >= 0) notes[i] = "group " + std::to_string(groupIndex(owner) + 1);
    }
    if (ui::combo("newIn", { x + 270, y + 56, 220, 30 }, m_newInput, opts, picked, &notes)) m_newInput = picked;
    if (ui::button({ x + 500, y + 56, 150, 30 }, "install unit", ui::Style::Accent, true, 14)) {
        if (lepp_group_add(m_rt, m_newEngine.c_str(), m_newInput.c_str())) { ui::toast("Added " + m_newEngine); m_newInput = "None"; }
        else fail();
    }
}

// ═════════════════════════════════════════════════════════════════════════
// STUDIO
// ═════════════════════════════════════════════════════════════════════════
void StudioApp::drawStudio(Rectangle r) {
    drawHeader(r, "Studio", "record the sound card and the engines, edit the clips, add effects, export");
    const Rectangle tr{ r.x + 24, r.y + 70, r.width - 48, 96 };
    drawTransport(tr);
    const Rectangle in{ r.x + 24, tr.y + tr.height + 10, r.width - 48, 58 };
    drawInputStrip(in);
    const float tlH = std::min(320.0f, std::max(170.0f, 74.0f + 58.0f * (float)std::max(1, lepp_arr_count(m_rt))));
    const Rectangle tl{ r.x + 24, in.y + in.height + 10, r.width - 48, tlH };
    drawTimeline(tl);
    const Rectangle tk{ r.x + 24, tl.y + tl.height + 10, r.width - 48, r.height - (tl.y + tl.height + 10) - 12 };
    drawTakes(tk);
}

// The sound card: pick what comes in, watch it, hear it or not, put effects on it.
void StudioApp::drawInputStrip(Rectangle r) {
    ui::rackPanel(r);
    ui::engrave("input", r.x + 28, r.y + 22, 12, T.text);
    const bool rec = lepp_is_recording(m_rt) != 0;
    std::vector<std::string> opts = { "Off" };
    for (int i = 0, n = lepp_card_device_count(m_rt); i < n; ++i) opts.push_back(lepp_card_device_name(m_rt, i));
    const std::string now = lepp_card_current(m_rt);
    std::string picked;
    if (ui::combo("cardin", { r.x + 84, r.y + 12, 260, 34 }, now.empty() ? "Off" : now, opts, picked) && !rec) {
        const int k = (int)(std::find(opts.begin(), opts.end(), picked) - opts.begin()) - 1;
        if (lepp_card_open(m_rt, k)) { if (k >= 0) ui::toast("Recording from: " + picked); } else fail();
    }
    ui::tooltip("What the record button captures from your sound card, as its own track.");
    if (ui::button({ r.x + 70, r.y + 46, 14, 10 }, "", ui::Style::Ghost, !rec, 8)) lepp_card_refresh(m_rt);
    ui::tooltip("Look for inputs again (a card was plugged in)");
    const bool open = !now.empty();
    float x = r.x + 356;
    const float pl = lepp_card_peak(m_rt, 0), pr = lepp_card_peak(m_rt, 1);
    if (pl >= 0.999f || pr >= 0.999f) m_clipUntil = GetTime() + 2.0;
    if (GetTime() < m_clipUntil) { DrawRectangleRec({ x - 3, r.y + 11, 96, 36 }, T.bad); ui::tooltipFor({ x - 3, r.y + 11, 96, 36 }, "Clipping: the input is too loud, it will distort. Lower it on the card."); }
    ui::meter({ x, r.y + 14, 90, 12 }, pl, false);
    ui::meter({ x, r.y + 32, 90, 12 }, pr, false);
    x += 102;
    float db = dbOf(lepp_card_gain(m_rt));
    if (ui::slider("cardg", { x, r.y + 18, 140, 22 }, db, -40.0f, 12.0f, "in %.1f dB", false, T.accent)) lepp_card_set_gain(m_rt, gainOf(db));
    x += 152;
    bool mon = lepp_card_monitor(m_rt) != 0;
    if (ui::toggle({ x, r.y + 14, 96, 30 }, "Hear it", mon, T.warn)) lepp_card_set_monitor(m_rt, mon);
    ui::tooltip("Play the input through the speakers.\nLeave off with a microphone near speakers: it howls.");
    x += 106;
    const int nfx = lepp_fx_slot_count(m_rt, 0);
    if (ui::button({ x, r.y + 14, 96, 30 }, nfx ? "Effects: " + std::to_string(nfx) : "Effects", nfx ? ui::Style::Accent : ui::Style::Ghost, true, 13)) m_fxClip = 0;
    ui::tooltip("Effects on the input. They are recorded into the take.");
    x += 106;
    bool keep = lepp_metronome_in_take(m_rt) != 0;
    if (ui::toggle({ x, r.y + 14, 140, 30 }, "Click in take", keep, T.warn)) lepp_metronome_set_in_take(m_rt, keep);
    ui::tooltip("On: the BPM click is recorded into the take's Mix.\nOff: only you hear it.");
    x += 150;
    if (!rec && x + 190 < r.x + r.width) {
        ui::toggle({ x, r.y + 14, 190, 30 }, "Play clips on record", m_playWhileRec, T.good);
        ui::tooltip("Clips play while you record. Each clip's REC box says if it also goes into the take.");
    }
}

void StudioApp::addSlotEffect(int clip, const std::string& name) {
    int id;
    if (name.rfind(kVst3, 0) == 0) {
        const Vst3Entry* v = ControlConfig::instance().findVst3(4, name.substr(kVst3.size()));
        id = v ? lepp_fx_slot_add_vst3(m_rt, clip, v->path.c_str(), v->cls.c_str()) : 0;
    } else {
        id = lepp_fx_slot_add(m_rt, clip, name.c_str());
    }
    if (!id) fail("Effect '" + name + "' failed.");
}

void StudioApp::drawFxModal() {
    if (m_fxClip < 0) return;
    if (m_fxClip > 0) {   // its clip may be gone
        bool there = false;
        for (int i = 0, n = lepp_arr_count(m_rt); i < n; ++i) there = there || lepp_arr_clip_id(m_rt, i) == m_fxClip;
        if (!there) { m_fxClip = -1; return; }
    }
    const int n = lepp_fx_slot_count(m_rt, m_fxClip);
    const std::string title = m_fxClip == 0 ? std::string("Effects on the input") : "Effects on " + std::string(lepp_arr_clip_name(m_rt, m_fxClip));
    const Rectangle r = ui::beginModal(title.c_str(), 620, std::min((float)GetScreenHeight() - 80, 210.0f + 44.0f * n));
    float y = r.y + 54;
    ui::text(m_fxClip == 0 ? "Recorded into the take as you play." : "The recording stays as it is: these run on playback, and are printed on merge and export.", r.x + 24, y, 13, T.dim);
    y += 28;
    int removeId = 0;
    for (int i = 0; i < n; ++i, y += 44) {
        const int id = lepp_fx_slot_id(m_rt, m_fxClip, i);
        ui::card({ r.x + 20, y, r.width - 40, 38 }, T.card, 0.15f);
        ui::textBox(std::to_string(i + 1) + "   " + lepp_fx_slot_name(m_rt, id), { r.x + 34, y + 8, 300, 22 }, 15, T.text, 0, true);
        const int vis = lepp_effect_ui(m_rt, id, LEPP_UI_QUERY);
        if (vis >= 0 && ui::button({ r.x + r.width - 170, y + 5, 70, 28 }, vis ? "hide" : "show", vis ? ui::Style::Accent : ui::Style::Normal, true, 13))
            lepp_effect_ui(m_rt, id, LEPP_UI_TOGGLE);
        if (ui::button({ r.x + r.width - 92, y + 5, 62, 28 }, "remove", ui::Style::Ghost, true, 12)) removeId = id;
    }
    std::string picked;
    if (ui::combo("slotfx", { r.x + 20, y + 4, 240, 34 }, "+ add effect", effectOptions(), picked)) addSlotEffect(m_fxClip, picked);
    if (ui::button({ r.x + r.width - 120, r.y + r.height - 50, 100, 34 }, "Done", ui::Style::Accent) || IsKeyPressed(KEY_ESCAPE)) m_fxClip = -1;
    ui::endModal();
    if (removeId) lepp_effect_remove(m_rt, removeId);
}

void StudioApp::drawExportModal() {
    if (m_exportWaiting) {
        const int st = lepp_arr_export_state(m_rt);
        if (st != 1) {
            m_exportWaiting = false;
            if (st == 2) ui::toast(std::string("Exported: ") + lepp_arr_export_message(m_rt)); else ui::toast(lepp_arr_export_message(m_rt), T.bad);
        }
    }
    if (!m_exportOpen) return;
    const Rectangle r = ui::beginModal("Export", 560, 300);
    std::string picked;
    float y = r.y + 58;
    const std::vector<std::string> fmts = { "MP3 (320 kbps)", "WAV 16-bit", "WAV 24-bit", "WAV 32-bit float" };
    const int fi = m_exportFormat == 5 ? 0 : m_exportFormat == 0 ? 1 : m_exportFormat == 1 ? 2 : 3;
    ui::text("Format", r.x + 24, y + 8, 14, T.faint, true);
    if (ui::combo("xfmt", { r.x + 120, y, 240, 32 }, fmts[(size_t)fi], fmts, picked)) {
        const int k = (int)(std::find(fmts.begin(), fmts.end(), picked) - fmts.begin());
        m_exportFormat = k == 0 ? 5 : k == 1 ? 0 : k == 2 ? 1 : 3;
    }
    y += 46;
    const std::vector<std::string> rates = { "As recorded", "44100", "48000", "96000" };
    const std::string curRate = m_exportRate ? std::to_string(m_exportRate) : rates[0];
    ui::text("Rate", r.x + 24, y + 8, 14, T.faint, true);
    if (ui::combo("xrate", { r.x + 120, y, 240, 32 }, curRate, rates, picked)) m_exportRate = picked == rates[0] ? 0 : std::stoi(picked);
    y += 46;
    const bool anyTicks = !m_clipTicks.empty();
    if (anyTicks) ui::toggle({ r.x + 24, y, 300, 30 }, "Only the ticked clips", m_exportTicked);
    else ui::text("Every clip that is not muted, with its fader, cuts and effects.", r.x + 24, y + 6, 13, T.dim);
    if (ui::button({ r.x + r.width - 250, r.y + r.height - 54, 110, 38 }, "Cancel", ui::Style::Ghost) || IsKeyPressed(KEY_ESCAPE)) m_exportOpen = false;
    if (ui::button({ r.x + r.width - 130, r.y + r.height - 54, 110, 38 }, "Export...", ui::Style::Accent)) {
        const bool mp3 = m_exportFormat == 5;
        const std::string path = os::saveFile(os::timestamp() + (mp3 ? "_mix.mp3" : "_mix.wav"),
            mp3 ? "MP3 audio (*.mp3)\0*.mp3\0" : "WAV audio (*.wav)\0*.wav\0", mp3 ? "mp3" : "wav", "Export the clips");
        if (!path.empty()) {
            std::vector<int> list;
            if (m_exportTicked && anyTicks) list.assign(m_clipTicks.begin(), m_clipTicks.end());
            if (lepp_arr_export(m_rt, list.empty() ? nullptr : list.data(), (int)list.size(), path.c_str(), m_exportRate, m_exportFormat)) { m_exportWaiting = true; m_exportOpen = false; }
            else fail();
        }
    }
    ui::endModal();
}

void StudioApp::drawTransport(Rectangle r) {
    ui::rackPanel(r);
    const int sr = displayRate(m_rt);
    const bool rec = lepp_is_recording(m_rt) != 0, playing = lepp_take_playing(m_rt) != 0;
    // A finished take is at once a clip, ready to play under the next one (REC box off).
    if (m_wasRecording && !rec) {
        const int id = lepp_take_id(m_rt, 0);
        const int cardTrack = std::string(lepp_take_track_name(m_rt, id, 1)).rfind("Sound card", 0) == 0 ? 1 : 0;
        if (id && !lepp_arr_add_track(m_rt, id, cardTrack)) fail();
    }
    m_wasRecording = rec;
    const long long countIn = lepp_take_frames_until_start(m_rt);

    // big round buttons
    // tape-deck keys: RECORD (red cap) and PLAY
    auto deckKey = [&](Rectangle k, bool lit, Color lamp, bool enabled) {
        const bool h = enabled && ui::hovered(k);
        const bool down = h && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
        DrawRectangleRec({ k.x, k.y + 4, k.width, k.height }, Color{ 0, 0, 0, 150 });
        const Rectangle c{ k.x, k.y + (down || lit ? 2.0f : 0.0f), k.width, k.height - 2 };
        DrawRectangleGradientV((int)c.x, (int)c.y, (int)c.width, (int)c.height, h ? Color{ 236, 234, 228, 255 } : Color{ 220, 218, 212, 255 },
                               Color{ 170, 168, 162, 255 });
        DrawRectangleLinesEx(c, 1, Color{ 40, 40, 40, 255 });
        ui::led({ c.x + c.width * 0.5f, c.y + 10 }, lit, lamp, 3.5f);
        return h && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    };
    const Rectangle rb{ r.x + 30, r.y + 16, 70, r.height - 32 };
    const bool recClick = deckKey(rb, rec, T.bad, true);
    ui::iconRec({ rb.x + rb.width * 0.5f, rb.y + rb.height * 0.6f + (rec ? 2 : 0) }, 24, T.rec);
    if (recClick) {
        if (rec) lepp_take_stop(m_rt);
        else { lepp_take_play_stop(m_rt); if (!lepp_take_start_overdub(m_rt, m_countInBars, m_everyGroup, m_playWhileRec ? 3 : 0)) fail(); }
    }
    ui::tooltipFor(rb, rec ? "Stop recording" : "Record (every active stream into RAM)");
    const Rectangle pb{ rb.x + rb.width + 8, rb.y, 70, rb.height };
    const bool playClick = deckKey(pb, playing, T.good, !rec);
    if (playing) ui::iconStop({ pb.x + pb.width * 0.5f, pb.y + pb.height * 0.6f + 2 }, 18, Color{ 40, 40, 40, 255 });
    else ui::iconPlay({ pb.x + pb.width * 0.5f, pb.y + pb.height * 0.6f }, 22, rec ? Color{ 130, 130, 130, 255 } : Color{ 40, 40, 40, 255 });
    if (playClick) {
        if (playing) lepp_take_play_stop(m_rt);
        else if (lepp_arr_count(m_rt) > 0) lepp_arr_play(m_rt);
        else ui::toast("No clips yet: add a track from TAKES or load a WAV.", T.warn);
    }
    ui::tooltipFor(pb, "Play the clips");

    // the counter
    float x = pb.x + pb.width + 20;
    std::string big, small;
    Color bc = T.lcdText;
    if (rec && countIn > 0) {
        const double fpb = sr * 60.0 / std::max(20.0f, lepp_metronome_bpm(m_rt));
        big = "IN " + std::to_string(std::max(1, (int)std::ceil(countIn / fpb)));
        small = "COUNT-IN";
    } else if (rec) {
        const int id = lepp_take_id(m_rt, 0);
        big = clock((double)lepp_take_track_frames(m_rt, id, 0) / sr); bc = T.bad;
        small = "REC " + std::to_string(lepp_take_track_count(m_rt, id)) + " STREAMS";
    } else if (playing) {
        big = clock((double)lepp_take_play_position(m_rt) / sr); small = "PLAY CLIPS";
    } else {
        big = "0:00.00"; bc = ui::withAlpha(T.lcdText, 0.55f); small = "READY";
    }
    const Rectangle d{ x, r.y + 16, 200, r.height - 32 };
    ui::lcd(d);
    ui::lcdText(big, { d.x + 12, d.y + 4, d.width - 24, 40 }, 32, bc);
    ui::lcdText(small, { d.x + 14, d.y + d.height - 22, d.width - 24, 18 }, 13, ui::withAlpha(T.lcdText, 0.7f));
    x += 220;

    // options
    if (rec) {
        ui::text("COUNT-IN locked while recording", x, r.y + 40, 13, T.faint);
    } else {
        std::string picked;
        ui::text("COUNT-IN", x, r.y + 14, 11, T.faint, true);
        const std::vector<std::string> cis = { "none", "1 bar", "2 bars", "4 bars" };
        const int ci = m_countInBars == 0 ? 0 : m_countInBars == 1 ? 1 : m_countInBars == 2 ? 2 : 3;
        if (ui::combo("countin", { x, r.y + 32, 110, 34 }, cis[(size_t)ci], cis, picked)) {
            const int k = (int)(std::find(cis.begin(), cis.end(), picked) - cis.begin());
            m_countInBars = k == 3 ? 4 : k;
        }
        ui::toggle({ x + 126, r.y + 32, 140, 34 }, "every group", m_everyGroup);
        ui::tooltip("Capture each engine group as its own track besides the Mix.");
        ui::text("INPUT LATE " + std::to_string((int)lepp_card_latency_ms(m_rt)) + " MS", x + 280, r.y + 14, 11, T.faint, true);
        float lat = lepp_card_latency_ms(m_rt);
        if (ui::slider("cardlat", { x + 280, r.y + 38, 180, 22 }, lat, 0.0f, 400.0f, "input late %.0f ms", false, T.accent)) lepp_card_set_latency_ms(m_rt, lat);
        ui::tooltip("If a new take lands behind the clips you played along to,\nset how many ms late it is. Takes are then put back in time.");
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
    ui::rackPanel(r);
    const int sr = displayRate(m_rt);
    const int clips = lepp_arr_count(m_rt);
    ui::engrave("clips", r.x + 28, r.y + 14, 12, T.text);
    float bx = r.x + r.width - 18;
    auto rb = [&](float w, const std::string& l, ui::Style st = ui::Style::Ghost, bool en = true) {
        bx -= w; const bool c = ui::button({ bx, r.y + 8, w, 28 }, l, st, en, 14); bx -= 8; return c;
    };
    if (rb(90, "Export...", ui::Style::Good, clips > 0)) { m_exportOpen = true; m_exportTicked = !m_clipTicks.empty(); }
    if (rb(70, "Clear", ui::Style::Ghost, clips > 0)) { for (int i = clips - 1; i >= 0; --i) lepp_arr_remove(m_rt, lepp_arr_clip_id(m_rt, i)); m_selClip = 0; }
    if (rb(110, "+ Load WAV", ui::Style::Accent)) {
        const std::string p = os::openFile("WAV audio (*.wav)\0*.wav\0", "Load a WAV as a loop");
        if (!p.empty() && !lepp_arr_import_wav(m_rt, p.c_str())) fail();
    }
    if (ui::chip({ bx - 60, r.y + 10, 60, 24 }, "snap", m_snap, T.accent)) m_snap = !m_snap;
    bx -= 68;
    ui::slider("zoom", { bx - 100, r.y + 12, 92, 20 }, m_pxPerSec, 10.0f, 400.0f, "%.0f px/s", true);
    bx -= 108;
    // the tool, and what it can do to a dragged range
    {
        float tx = r.x + 92;
        if (ui::chip({ tx, r.y + 10, 54, 24 }, "Move", m_toolSelect == 0, T.accent)) m_toolSelect = 0;
        if (ui::chip({ tx + 58, r.y + 10, 58, 24 }, "Select", m_toolSelect == 1, T.accent)) m_toolSelect = 1;
        ui::tooltip("Select: drag across a clip to mark a part of it.");
        tx += 128;
        const bool sel = m_selClip != 0 && m_selB > m_selA;
        const long long a = std::min(m_selA, m_selB), b = std::max(m_selA, m_selB);
        std::string err;
        if (ui::button({ tx, r.y + 8, 56, 28 }, "Crop", ui::Style::Ghost, sel, 13)) { if (lepp_arr_crop(m_rt, m_selClip, a, b)) m_selClip = 0; else fail(); }
        ui::tooltip("Keep only the marked part");
        if (ui::button({ tx + 60, r.y + 8, 52, 28 }, "Cut", ui::Style::Ghost, sel, 13)) { if (lepp_arr_cut(m_rt, m_selClip, a, b)) m_selClip = 0; else fail(); }
        ui::tooltip("Take the marked part out");
        if (ui::button({ tx + 116, r.y + 8, 56, 28 }, "Split", ui::Style::Ghost, sel, 13)) { if (lepp_arr_split(m_rt, m_selClip, a)) m_selClip = 0; else fail(); }
        ui::tooltip("Two clips, at the start of the marked part");
        const bool canMerge = m_clipTicks.size() >= 2;
        if (ui::button({ tx + 176, r.y + 8, 62, 28 }, "Merge", ui::Style::Ghost, canMerge, 13)) {
            std::vector<int> list(m_clipTicks.begin(), m_clipTicks.end());
            if (lepp_arr_merge(m_rt, list.data(), (int)list.size())) m_clipTicks.clear(); else fail();
        }
        ui::tooltip("One new clip from the ticked ones, with gains and effects printed in");
    }

    const float headW = 300, laneH = 52;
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
        ui::text("No clips yet. Use  -> clips  on a take's track, or  + Load WAV.", lanes.x + 16, area.y + 40, 15, T.faint);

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
        const bool ticked = m_clipTicks.count(id) != 0;
        if (ui::chip({ hd.x + 8, hd.y + 26, 22, 22 }, ticked ? "x" : "", ticked, T.accent)) { if (ticked) m_clipTicks.erase(id); else m_clipTicks.insert(id); }
        ui::tooltip("Tick for Merge, or for exporting only some clips");
        if (ui::chip({ hd.x + 34, hd.y + 26, 22, 22 }, "L", loop, T.good)) lepp_arr_set_loop(m_rt, id, !loop);
        ui::tooltip("Loop: repeats for ever from where it starts");
        if (ui::chip({ hd.x + 60, hd.y + 26, 22, 22 }, "M", muted, T.accent2)) lepp_arr_set_muted(m_rt, id, !muted);
        ui::tooltip("Mute: not heard, not exported");
        const bool into = lepp_arr_into_take(m_rt, id) != 0;
        if (ui::chip({ hd.x + 86, hd.y + 26, 38, 22 }, "REC", into, T.rec)) lepp_arr_set_into_take(m_rt, id, !into);
        ui::tooltip("On: goes into the new take while recording.\nOff: only played back while you record.");
        const int nfx = lepp_fx_slot_count(m_rt, id);
        if (ui::chip({ hd.x + 128, hd.y + 26, 38, 22 }, nfx ? "FX" + std::to_string(nfx) : "FX", nfx > 0, T.accent)) m_fxClip = id;
        ui::tooltip("This clip's own effects, on what is already recorded");
        float db = dbOf(lepp_arr_gain(m_rt, id));
        char sid[24];
        snprintf(sid, sizeof(sid), "cg%d", id);
        if (ui::slider(sid, { hd.x + 172, hd.y + 27, 82, 20 }, db, -60.0f, 6.0f, "%.1f dB", false, gc)) lepp_arr_set_gain(m_rt, id, gainOf(db));
        ui::text(clock((double)off / sr), hd.x + 256, hd.y + 30, 11, T.dim);
        if (ui::button({ hd.x + hd.width - 26, hd.y + 4, 22, 20 }, "x", ui::Style::Ghost, true, 13)) removeId = id;
        ui::tooltip("Remove this clip (the take stays in RAM)");

        // lane
        ui::pushClip(lanes);
        DrawRectangleRec({ lanes.x, y0, lanes.width, laneH }, Color{ 18, 19, 24, 255 });
        const float cx0 = xOf((double)off), cw = std::max(4.0f, (float)((double)frames / sr * m_pxPerSec));
        auto box = [&](float bx0, bool ghost) {
            const Rectangle cr{ bx0, y0 + 3, cw, laneH - 6 };
            if (cr.x > lanes.x + lanes.width || cr.x + cr.width < lanes.x) return;
            ui::card(cr, ghost ? Color{ 40, 42, 52, 140 } : (muted ? Color{ 38, 40, 46, 255 } : ui::withAlpha(ui::mix(gc, T.bg, 0.78f), 1.0f)), 0.15f);
            drawWave(lepp_arr_clip_take(m_rt, id), lepp_arr_clip_track(m_rt, id), lepp_arr_trim_in(m_rt, id), frames, cr, ghost || muted ? Color{ 110, 112, 125, 150 } : gc);
            ui::outline(cr, ghost ? Color{ 80, 84, 96, 160 } : gc, 0.15f);
        };
        box(cx0, false);
        if (loop) for (float bx0 = cx0 + cw; bx0 < lanes.x + lanes.width; bx0 += cw) box(bx0, true);
        // drag
        const Rectangle grab{ cx0, y0 + 3, cw, laneH - 6 };
        if (m_selClip == id && m_selB != m_selA) {
            const float sx0 = cx0 + (float)((double)std::min(m_selA, m_selB) / sr * m_pxPerSec), sx1 = cx0 + (float)((double)std::max(m_selA, m_selB) / sr * m_pxPerSec);
            DrawRectangleRec({ sx0, y0 + 3, sx1 - sx0, laneH - 6 }, Color{ 255, 255, 255, 60 });
            DrawRectangleLinesEx({ sx0, y0 + 3, sx1 - sx0, laneH - 6 }, 1, WHITE);
        }
        if (m_toolSelect == 1) {
            const auto frameAt = [&] { return std::clamp((long long)((double)(GetMouseX() - cx0) / m_pxPerSec * sr), 0LL, frames); };
            if (ui::hovered(grab) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { m_selClip = id; m_selA = m_selB = frameAt(); m_selDragging = true; }
            if (m_selDragging && m_selClip == id) { if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_selB = frameAt(); else m_selDragging = false; }
        } else if (ui::hovered(grab)) {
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
    ui::rackPanel(r);
    const int sr = displayRate(m_rt);
    const bool rec = lepp_is_recording(m_rt) != 0;
    // forget ticks on deleted takes
    for (auto it = m_selected.begin(); it != m_selected.end();) {
        bool ok = false;
        for (int i = 0, n = lepp_take_count(m_rt); i < n; ++i) ok = ok || lepp_take_id(m_rt, i) == it->first;
        it = ok ? std::next(it) : m_selected.erase(it);
    }
    ui::engrave("takes in ram", r.x + 28, r.y + 14, 12, T.text);
    char b[96];
    snprintf(b, sizeof(b), "%zu ticked   -   %.1f MB in RAM   -   nothing is on disk until you STORE it", m_selected.size(),
             lepp_take_memory_bytes(m_rt) / 1048576.0);
    ui::text(b, r.x + 130, r.y + 14, 13, T.dim);
    const bool any = !m_selected.empty();
    float bx = r.x + r.width - 18;
    auto rb = [&](float w, const std::string& l, ui::Style st, bool en) { bx -= w; const bool c = ui::button({ bx, r.y + 8, w, 28 }, l, st, en, 14); bx -= 8; return c; };
    if (rb(90, "Untick", ui::Style::Ghost, any)) m_selected.clear();
    if (rb(110, "-> clips", ui::Style::Ghost, any)) { for (auto& [id, t] : m_selected) if (!lepp_arr_add_track(m_rt, id, t)) fail(); m_selected.clear(); }
    ui::tooltip("Put the ticked tracks on the timeline as clips");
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
                    if (ui::button({ ax + 70, ty + 6, 76, 28 }, "-> clips", ui::Style::Ghost, true, 13) && !lepp_arr_add_track(m_rt, id, t)) fail();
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
                     "   at " + clock((double)s.offset / displayRate(m_rt)), list.x + 12, ly, 14, T.dim);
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
    ui::rackPanel(p);
    ui::engrave("plugins", p.x + 28, p.y + 16, 12, T.text);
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
    if (rows == 0) ui::text("Nothing added yet. Added plugins appear in the Rack page's selectors.", lv.x + 10, y + 10, 14, T.faint);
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
    ui::rackPanel(s);
    ui::engrave("recordings", s.x + 28, s.y + 16, 12, T.text);
    ui::textBox(lepp_recording_folder(), { s.x + 18, s.y + 40, s.width - 160, 26 }, 14, T.text);
    if (ui::button({ s.x + s.width - 130, s.y + 40, 112, 28 }, "open folder", ui::Style::Ghost, true, 14)) os::openInExplorer(lepp_recording_folder());

    ui::engrave("how the sound flows", s.x + 28, s.y + 96, 12, T.text);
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
