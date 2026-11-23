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
    addEffect(0, "Lepp-Eq");
    addEffect(0, "Lepp-Amp");
    addEffect(0, "cabinet");
    addEffect(0, "Lepp-Eq");
    const int g = lepp_group_id(m_rt, 0);
    if (g) {
        addEffect(g, "Lepp-Eq");
        m_showChannels[g] = true;
        const int f = lepp_effect_add_to_channel(m_rt, g, 0, "Lepp-Amp");
        if (f) m_chFx[g][0].push_back({ f, "Lepp-Amp" }); else fail();
        const int f2 = lepp_effect_add_to_channel(m_rt, g, 9, "Lepp-Eq");
        if (f2) m_chFx[g][9].push_back({ f2, "Lepp-Eq" });
    }
    lepp_metronome_set_enabled(m_rt, 1);
    if (std::getenv("LEPP_STUDIO_BARS")) { m_barView = true; lepp_metronome_set_accents(m_rt, 0x9u); }   // tests: bar view on, beats 1 and 4 accented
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
    lepp_fx_slot_add(m_rt, c2, "Lepp-Eq");
    const std::string wav = os::exeDir() + "/../../HotStuff/hotstuff_reference.wav";
    if (os::fileExists(wav) && !lepp_arr_import_wav(m_rt, wav.c_str())) fail();
    if (std::getenv("LEPP_STUDIO_EDITOR") && lepp_take_count(m_rt) > 0) {   // tests: the editor open on the newest take, a part selected
        openEditor(lepp_take_id(m_rt, 0), 0);
        m_ed.selA = (long long)m_ed.buf.size() / 2 / 4; m_ed.selB = (long long)m_ed.buf.size() / 2 / 2; m_ed.changed = true;
    }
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
    followInputRate();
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
        case Page::Memory:  drawMemory(body); break;
    }
    drawStoreModal();
    drawEditorModal();
    drawRealizeModal();
    drawFxModal();
    drawExportModal();
}

void StudioApp::drawSidebar(Rectangle r) {
    ui::woodCheek(r);
    // the brand plate
    const Rectangle plate{ 14, 16, r.width - 28, 70 };
    ui::rackPanel(plate, true);
    // the LEPP icon: next to the exe when shipped, or in the repo's assets
    static Texture2D logo{}; static bool logoTried = false;
    if (!logoTried) {
        logoTried = true;
        for (const char* rel : { "/assets/branding/icon_256.png", "/../../assets/branding/icon_256.png" }) {
            const std::string f = os::exeDir() + rel;
            if (os::fileExists(f)) { logo = LoadTexture(f.c_str()); SetTextureFilter(logo, TEXTURE_FILTER_BILINEAR); break; }
        }
    }
    float tx = plate.x + 26;
    if (logo.id) { DrawTexturePro(logo, { 0, 0, (float)logo.width, (float)logo.height }, { plate.x + 8, plate.y + 8, 54, 54 }, { 0, 0 }, 0, WHITE); tx = plate.x + 68; }
    ui::text("LEPP", tx, plate.y + 12, 34, Color{ 30, 30, 32, 255 }, true);
    ui::engrave("studio", tx + 2, plate.y + 48, 10, Color{ 40, 40, 44, 255 });
    ui::led({ plate.x + plate.width - 26, plate.y + 24 }, lepp_get_sample_rate(m_rt) > 0, T.good, 4);
    ui::engrave("power", plate.x + plate.width - 52, plate.y + 36, 8, Color{ 40, 40, 44, 255 });

    struct Item { Page p; const char* label; const char* hint; };
    const Item items[] = {
        { Page::Flow,    "Rack",    "inputs, engines, effects, mixer" },
        { Page::Studio,  "Studio",  "record, loops, takes" },
        { Page::Library, "Library", "plugins, settings, help" },
        { Page::Memory,  "Memory",  "RAM, audio, graphics" },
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
    const Rectangle st{ 14, r.height - 228, r.width - 28, 212 };
    ui::rackPanel(st);
    const Rectangle d{ st.x + 12, st.y + 26, st.width - 24, st.height - 38 };
    ui::lcd(d);
    const bool rec = lepp_is_recording(m_rt) != 0;
    const int sr = lepp_get_sample_rate(m_rt);
    char b[64];
    ui::lcdText(rec ? "* REC" : (lepp_take_playing(m_rt) ? "> PLAY" : "  IDLE"), { d.x + 8, d.y + 4, d.width, 18 }, 15, rec ? T.bad : T.lcdText);
    ui::lcdText(sr > 0 ? "REC " + std::to_string(sr) + " Hz" : "NO OUTPUT", { d.x + 8, d.y + 24, d.width, 18 }, 14, T.lcdText);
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
    // Every kind of crack, counted apart (SLOW = the computer missed a block,
    // LOCK = a block faded because the engine was busy, CARD = the input's sound
    // arrived too late for the take). Red the moment any of them happens.
    snprintf(b, sizeof(b), "SLOW %llu  LOCK %llu", overruns, misses);
    ui::lcdText(b, { d.x + 8, d.y + 96, d.width, 18 }, 14, overruns + misses ? T.bad : ui::withAlpha(T.lcdText, 0.6f));
    if (std::string(lepp_card_current(m_rt)).size()) {
        const long long gaps = lepp_card_underruns(m_rt), lost = lepp_card_lost(m_rt);
        snprintf(b, sizeof(b), "CARD gaps %lld lost %lld", gaps, lost);
        ui::lcdText(b, { d.x + 8, d.y + 114, d.width, 18 }, 14, gaps + lost ? T.bad : ui::withAlpha(T.lcdText, 0.6f));
        snprintf(b, sizeof(b), "IN +%.0fms %+.0fppm", lepp_card_buffer_ms(m_rt), lepp_card_drift_ppm(m_rt));
        ui::lcdText(b, { d.x + 8, d.y + 132, d.width, 18 }, 14, ui::withAlpha(T.lcdText, 0.6f));
    }
    if (shownLim < -0.1f) { snprintf(b, sizeof(b), "LIMIT %.1f dB", shownLim); ui::lcdText(b, { d.x + 8, d.y + 150, d.width, 18 }, 14, T.warn); }
}

// ── Memory: is everything fine? ───────────────────────────────────────────
void StudioApp::drawMemory(Rectangle r) {
    drawHeader(r, "Memory", "what the computer and LEPP are using, live (once a second)");
    static os::MemStats m; static double at = -10;
    static float dspAvg = 0, dspPeak = 0; static unsigned long long slow = 0, lock = 0;
    if (GetTime() - at >= 1.0) {
        at = GetTime(); m = os::sampleMemory();
        float lim = 0; lepp_audio_stats(m_rt, &dspAvg, &dspPeak, &slow, &lock, &lim);
    }
    const double MB = 1048576.0;
    const long long takes = lepp_take_memory_bytes(m_rt), engine = lepp_engine_memory_bytes(m_rt);
    struct Row { std::string name, value, note; float frac; bool bad; };
    char v[128];
    std::vector<Row> rows;
    auto pct = [](double a, double b) { return b > 0 ? (float)(a / b) : 0.0f; };
    const double tot = (double)m.sysTotal;
    snprintf(v, sizeof v, "%.1f of %.1f GB", m.sysUsed / (MB * 1024), m.sysTotal / (MB * 1024));
    rows.push_back({ "Computer RAM in use", v, "everything running on this PC", pct((double)m.sysUsed, tot), pct((double)m.sysUsed, tot) > 0.9f });
    snprintf(v, sizeof v, "%.0f MB  (%.1f%% of RAM)", m.lepWorking / MB, 100.0 * pct((double)m.lepWorking, tot));
    rows.push_back({ "LEPP's part", v, "LEPP Studio + lepp.dll, in RAM now", pct((double)m.lepWorking, tot), false });
    snprintf(v, sizeof v, "%.0f MB   peak %.0f MB", m.lepPrivate / MB, m.lepPeak / MB);
    rows.push_back({ "LEPP committed", v, "memory LEPP owns (some may be paged out)", pct((double)m.lepPrivate, tot), false });
    snprintf(v, sizeof v, "%.1f MB", takes / MB);
    rows.push_back({ "Takes in RAM", v, "recorded takes held for playback", pct((double)takes, tot), false });
    if (engine >= 0) { snprintf(v, sizeof v, "%.1f MB", engine / MB); rows.push_back({ "Engine", v, "the instrument's samples and voices", pct((double)engine, tot), false }); }
    snprintf(v, sizeof v, "%d open, %.0f MB", m.screens, m.screensWorking / MB);
    rows.push_back({ "Effect screens", v, "Lepp-Amp / Lepp-Eq / pedal windows (their own processes)", pct((double)m.screensWorking, tot), false });
    snprintf(v, sizeof v, "%.0f%% avg   %.0f%% peak", dspAvg * 100, dspPeak * 100);
    rows.push_back({ "Audio thread", v, "time used of each block's deadline (100% = a crack)", std::min(1.0f, dspPeak), dspPeak > 0.8f });
    snprintf(v, sizeof v, "SLOW %llu   LOCK %llu", slow, lock);
    rows.push_back({ "Audio misses", v, "blocks the computer could not finish in time (should stay 0)", 0, slow + lock > 0 });
    snprintf(v, sizeof v, "%.1f%% of the whole PC", m.cpuPercent);
    rows.push_back({ "LEPP CPU", v, std::to_string(m.cores) + " cores; audio, screens and drawing together", (float)m.cpuPercent / 100.0f, m.cpuPercent > 70 });
    if (m.gpuBudget) {
        snprintf(v, sizeof v, "%.0f of %.0f MB  (+%.0f MB shared)", m.gpuUsed / MB, m.gpuBudget / MB, m.gpuShared / MB);
        rows.push_back({ "Graphics memory", v, m.gpuName.empty() ? "this window's textures and buffers" : m.gpuName, pct((double)m.gpuUsed, (double)m.gpuBudget), pct((double)m.gpuUsed, (double)m.gpuBudget) > 0.9f });
    } else rows.push_back({ "Graphics memory", "not reported", "this graphics driver does not report it", 0, false });
    snprintf(v, sizeof v, "%u threads   %u handles", m.threads, m.handles);
    rows.push_back({ "Threads / handles", v, "should stay steady; growing forever = a leak", 0, false });

    float y = r.y + 70;
    const float x = r.x + 28, w = std::min(r.width - 56, 900.0f);
    for (const auto& row : rows) {
        const Rectangle p{ x, y, w, 46 };
        ui::rackPanel(p);
        ui::led({ p.x + 18, p.y + 23 }, true, row.bad ? T.bad : T.good, 4);
        ui::engrave(row.name.c_str(), p.x + 32, p.y + 8, 13, T.text);
        ui::text(row.note.c_str(), p.x + 32, p.y + 27, 11, T.faint);
        ui::text(row.value.c_str(), p.x + 330, p.y + 14, 15, row.bad ? T.bad : T.text);
        if (row.frac > 0) {
            const Rectangle bar{ p.x + w - 170, p.y + 18, 150, 10 };
            DrawRectangleRec(bar, ui::withAlpha(T.text, 0.12f));
            DrawRectangleRec({ bar.x, bar.y, bar.width * std::min(1.0f, std::max(0.01f, row.frac)), bar.height }, row.bad ? T.bad : T.accent);
        }
        y += 52;
    }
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
    if (n == "amp" || n == "Lepp-Amp")     return { 150, 38, 34, 255 };    // red
    if (n == "eq" || n == "Lepp-Eq")     return { 52, 86, 120, 255 };    // steel blue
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

    // The device, like Windows' own sound-output menu. "Windows default" follows
    // Windows live: unplug the headphones and it moves to the speakers, plug them
    // back and it follows again. A named device is held until it is unplugged.
    if (m_api.rfind("WASAPI", 0) == 0) {
        static std::vector<std::string> outs; static double outsAt = -10;
        if (GetTime() - outsAt > 2.0) {   // re-listed every 2 s: plugging shows up by itself
            outsAt = GetTime(); outs = { "Windows default" };
            const int n = lepp_output_device_count();
            for (int i = 0; i < n; ++i) outs.push_back(lepp_output_device_name(i));
        }
        std::string cur = lepp_output_device(m_rt);
        if (cur == "default" || cur == "-1") cur = "Windows default";
        label("device", x);
        if (ui::combo("outdev", { x, top.y + 32, 220, 34 }, cur, outs, picked)) {
            const std::string sel = picked == "Windows default" ? "default" : picked;
            if (lepp_set_output_device(m_rt, sel.c_str())) ui::toast("Sound goes to: " + picked); else fail();
        }
        ui::tooltip("Where the sound goes, like Windows' own output menu.\n"
                    "Windows default: follows Windows live (headphones in/out, speakers).\n"
                    "A named device: kept; if it is unplugged LEPP plays on the default and returns to it when it is back.");
        x += 240;
    }

    label("sample rate", x);
    const int sr = lepp_get_sample_rate(m_rt);
    const std::vector<std::string> rates = { "follow input", "44100", "48000", "88200", "96000", "176400", "192000" };
    if (ui::combo("rate", { x, top.y + 32, 120, 34 }, sr > 0 ? (m_followInput ? "in " : "") + std::to_string(sr) : "-", rates, picked)) {
        if (picked == "follow input") { m_followInput = true; m_followTried = 0; ui::toast("Recording follows the input's rate"); }
        else { m_followInput = false; if (lepp_set_audio_api_sample_rate(m_rt, std::stoi(picked))) ui::toast("Sample rate: " + picked + " Hz (fixed)"); else fail(); }
    }
    ui::tooltip("The rate everything is recorded at (engines, effects, takes).\n"
                "follow input (\"in ...\"): the rate of the sound coming in, so the input is never converted.\n"
                "The speakers get it at that rate if they can, otherwise Windows converts on the way out (never the recording).");
    x += 144;
    // where the sound goes: Windows' default (followed live: headphones <-> speakers) or one device
    if (m_api == "WASAPI_Exclusive") {
        label("output to", x);
        std::vector<std::string> devs = { "Windows default" };
        for (int i = 0, n = lepp_output_device_count(); i < n; ++i) devs.push_back(lepp_output_device_name(i));
        const std::string cur = lepp_output_device(m_rt);
        const std::string shown = cur == "default" ? "Windows default" : cur;
        if (ui::combo("outdev", { x, top.y + 32, 230, 34 }, shown, devs, picked)) {
            if (lepp_set_output_device(m_rt, picked == "Windows default" ? "default" : picked.c_str())) ui::toast("Output: " + picked);
            else fail();
        }
        ui::tooltip("Where the sound goes.\nWindows default: follows Windows, also mid-play (pull the headphones -> the speakers take over).\nA device: always that one.");
        x += 254;
    }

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
    if (ui::combo("cardin", { r.x + 84, r.y + 12, 200, 34 }, now.empty() ? "Off" : now, opts, picked) && !rec) {
        const int k = (int)(std::find(opts.begin(), opts.end(), picked) - opts.begin()) - 1;
        if (lepp_card_open(m_rt, k)) { if (k >= 0) ui::toast("Recording from: " + picked); } else fail();
    }
    ui::tooltip("What the record button captures from your sound card, as its own track.");
    if (ui::button({ r.x + 70, r.y + 46, 14, 10 }, "", ui::Style::Ghost, !rec, 8)) lepp_card_refresh(m_rt);
    ui::tooltip("Look for inputs again (a card was plugged in)");
    {   // the rate the card records at: LEPP sets it on the card itself (no Windows settings)
        const std::vector<std::string> rv = { "= output", "44100", "48000", "88200", "96000", "176400", "192000" };
        const int want = lepp_card_rate(m_rt);
        const std::string shown = want > 0 ? std::to_string(want) : "= output";
        std::string pr;
        if (ui::combo("cardrate", { r.x + 292, r.y + 12, 110, 34 }, shown, rv, pr) && !rec) {
            const int hz = pr == "= output" ? 0 : std::stoi(pr);
            if (!lepp_card_set_rate(m_rt, hz)) fail();
            else if (!now.empty()) ui::toast(std::string("Input: ") + std::to_string(lepp_card_capture_rate(m_rt)) + " Hz" + (lepp_card_exclusive(m_rt) ? ", exclusive (no converter)" : ", shared: LEPP converts"));
        }
        char tip[200];
        const int cap = lepp_card_capture_rate(m_rt), out = lepp_get_sample_rate(m_rt);
        snprintf(tip, sizeof tip, "The rate the card records at. LEPP sets it on the card itself.\nNow: %d Hz %s, output %d Hz%s", cap,
                 lepp_card_exclusive(m_rt) ? "(exclusive)" : "(shared)", out, cap && cap != out ? " -> LEPP's converter runs" : " -> no converter");
        ui::tooltip(tip);
        // the sample format the card hands over (exclusive); LEPP works in 32-bit float inside
        const std::vector<std::string> fv = { "auto fmt", "32 float", "32 int", "24 in 32", "24 bit", "16 bit" };
        std::string pf;
        const int fsel = std::clamp(lepp_card_format(m_rt), 0, 5);
        if (ui::combo("cardfmt", { r.x + 408, r.y + 12, 96, 34 }, fv[(size_t)fsel], fv, pf) && !rec) {
            const int f = (int)(std::find(fv.begin(), fv.end(), pf) - fv.begin());
            if (!lepp_card_set_format(m_rt, f)) fail();
        }
        snprintf(tip, sizeof tip, "How the card hands over each sample (exclusive mode).\nNow: %d-bit %s. Inside LEPP everything is 32-bit float.",
                 lepp_card_opened_bits(m_rt), lepp_card_opened_float(m_rt) ? "float" : "integer");
        ui::tooltip(tip);
    }
    const bool open = !now.empty();
    float x = r.x + 514;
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
        ui::text("Clips: MUTE = you hear it or not, REC = written or not", x, r.y + 22, 13, T.dim);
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
        else { lepp_take_play_stop(m_rt); if (!lepp_take_start_overdub(m_rt, m_countInBars, m_everyGroup, 3)) fail(); }
    }
    ui::tooltipFor(rb, rec ? "Stop recording" : "Record (every active stream into RAM)");
    const Rectangle pb{ rb.x + rb.width + 8, rb.y, 70, rb.height };
    const bool playClick = deckKey(pb, playing, T.good, !rec);
    if (playing) ui::iconStop({ pb.x + pb.width * 0.5f, pb.y + pb.height * 0.6f + 2 }, 18, Color{ 40, 40, 40, 255 });
    else ui::iconPlay({ pb.x + pb.width * 0.5f, pb.y + pb.height * 0.6f }, 22, rec ? Color{ 130, 130, 130, 255 } : Color{ 40, 40, 40, 255 });
    if (playClick) {
        if (playing) lepp_take_play_stop(m_rt);
        else if (lepp_arr_count(m_rt) > 0) lepp_arr_play_from(m_rt, m_cursor);   // from the yellow cursor (click a lane with Move off)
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
    if (ui::button({ cx + 248, r.y + 18, 26, 30 }, "-", ui::Style::Ghost, bpb > 1)) lepp_metronome_set_beats_per_bar(m_rt, bpb - 1);
    ui::textBox(std::to_string(bpb) + "/bar", { cx + 274, r.y + 18, 44, 30 }, 14, T.text, 1, true);
    ui::tooltip("Beats per bar: 1 to 16, any number");
    if (ui::button({ cx + 318, r.y + 18, 30, 30 }, "+", ui::Style::Ghost, bpb < 16)) lepp_metronome_set_beats_per_bar(m_rt, bpb + 1);
    float lvl = lepp_metronome_gain(m_rt);
    if (ui::slider("clicklvl", { cx + 12, r.y + 56, 150, 22 }, lvl, 0.0f, 1.0f, "click level %.2f", false, T.warn)) lepp_metronome_set_gain(m_rt, lvl);
    // the beats of the bar: click one to accent it (red = the high click), click again for a normal beat
    const int beat = lepp_metronome_beat(m_rt);
    const unsigned acc = lepp_metronome_accents(m_rt);
    const float step = std::min(20.0f, 160.0f / (float)std::max(1, bpb)), rad = std::min(7.0f, step * 0.38f);
    for (int k = 0; k < bpb; ++k) {
        const Vector2 c{ cx + 176 + k * step, r.y + 67 };
        const bool a = (acc >> k) & 1u;
        const Color base = a ? Color{ 120, 40, 40, 255 } : Color{ 50, 54, 66, 255 };
        DrawCircleV(c, rad, beat == k ? (a ? T.rec : T.good) : base);
        if (a) DrawCircleLinesV(c, rad + 1.5f, T.rec);
        const Rectangle hit{ c.x - step * 0.5f, c.y - 9, step, 18 };
        if (ui::hovered(hit) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) lepp_metronome_set_accents(m_rt, acc ^ (1u << k));
        ui::tooltipFor(hit, "Beat " + std::to_string(k + 1) + (a ? ": accented (high click). Click: normal" : ": normal. Click: accent it (high click)"));
    }
}

// ── Bar view: the metronome's bars and clicks, drawn from the LIVE metronome settings ──
// frameAtLeft = the frame at clip.x, pxPerFrame = zoom. Each bar gets a numbered line; each click inside it a small
// bar; clicks the player accented (the red dots in the transport) are red and taller. Works with the click off:
// it only reads BPM, beats per bar and the accents. rulerH is the height of the ruler strip at rulerY;
// lineFrom..lineTo (y) also gets faint lines through the lanes / the waveform (nothing if lineTo <= lineFrom).
static void drawBeatGrid(LeppRuntime* rt, int rate, Rectangle clip, double frameAtLeft, double pxPerFrame,
                         float rulerY, float rulerH, float lineFrom, float lineTo) {
    if (rate <= 0 || pxPerFrame <= 0) return;
    const double bpm = std::max(20.0f, lepp_metronome_bpm(rt));
    const int bpb = std::max(1, lepp_metronome_beats_per_bar(rt));
    const unsigned acc = lepp_metronome_accents(rt);
    const double fpb = (double)rate * 60.0 / bpm;
    const double pxBeat = fpb * pxPerFrame, pxBar = pxBeat * bpb;
    const bool showBeats = pxBeat >= 6.0;                               // too close together: bars only
    int barEvery = 1; while (pxBar * barEvery < 40.0 && barEvery < 4096) barEvery *= 2;   // number every 2nd / 4th ... bar when zoomed out
    const long long n0 = std::max(0LL, (long long)std::floor(frameAtLeft / fpb) - 1);
    const long long n1 = (long long)std::ceil((frameAtLeft + clip.width / pxPerFrame) / fpb) + 1;
    const Color red = T.rec, tick{ 120, 126, 144, 255 }, barCol{ 205, 210, 225, 255 };
    const float base = rulerY + rulerH;
    ui::pushClip(clip);
    for (long long n = n0; n <= n1; ++n) {
        const long long bar = n / bpb; const int k = (int)(n % bpb);
        if (k == 0 && bar % barEvery != 0) continue;
        if (k != 0 && (!showBeats || barEvery > 1)) continue;
        const float x = clip.x + (float)((n * fpb - frameAtLeft) * pxPerFrame);
        if (x < clip.x - 40 || x > clip.x + clip.width) continue;
        const bool accented = ((acc >> k) & 1u) != 0;
        if (k == 0) {
            if (lineTo > lineFrom) DrawLineV({ x, lineFrom }, { x, lineTo }, accented ? Color{ red.r, red.g, red.b, 70 } : Color{ 90, 96, 116, 110 });
            DrawLineEx({ x, base - rulerH * 0.62f }, { x, base }, 2.0f, barCol);
            ui::text(std::to_string(bar + 1), x + 4, rulerY + 1, 12, T.text);
            if (accented) DrawCircleV({ x, base - rulerH * 0.62f - 3 }, 2.6f, red);
        } else {
            if (lineTo > lineFrom) DrawLineV({ x, lineFrom }, { x, lineTo }, accented ? Color{ red.r, red.g, red.b, 38 } : Color{ 90, 96, 116, 38 });
            const float th = accented ? rulerH * 0.55f : rulerH * 0.32f;
            DrawLineEx({ x, base - th }, { x, base }, accented ? 2.0f : 1.0f, accented ? red : tick);
            if (accented) DrawCircleV({ x, base - th - 3 }, 2.4f, red);
        }
    }
    ui::popClip();
}
// "3.2" = bar 3, beat 2 (1-based, with the fraction) for a frame at this rate.
static std::string barLenText(LeppRuntime* rt, int rate, long long frames) {      // a LENGTH: "6.67 bars"
    const double fpb = (double)std::max(1, rate) * 60.0 / std::max(20.0f, lepp_metronome_bpm(rt));
    const int bpb = std::max(1, lepp_metronome_beats_per_bar(rt));
    char b[40]; snprintf(b, sizeof b, "%.2f bars", (double)frames / fpb / bpb);
    return b;
}
static std::string barBeatText(LeppRuntime* rt, int rate, long long frame) {
    const double fpb = (double)std::max(1, rate) * 60.0 / std::max(20.0f, lepp_metronome_bpm(rt));
    const int bpb = std::max(1, lepp_metronome_beats_per_bar(rt));
    const double beats = (double)frame / fpb;
    char b[48]; snprintf(b, sizeof b, "bar %d beat %.1f", (int)(beats / bpb) + 1, std::fmod(beats, (double)bpb) + 1.0);
    return b;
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
        // Amber = louder than full scale. The take is 32-bit float, so it is NOT
        // damaged (turn the clip down). Real clipping is counted from the samples
        // when the take stops and written in the take's line.
        const bool over = m_pkMax[(size_t)i] > 1.0f || m_pkMin[(size_t)i] < -1.0f;
        DrawLineV({ r.x + i + 0.5f, mid - hi * r.height * 0.46f }, { r.x + i + 0.5f, mid - lo * r.height * 0.46f }, over ? T.warn : c);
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
    if (ui::chip({ bx - 92, r.y + 10, 92, 24 }, m_barView ? "BARS" : "TIME", m_barView, T.warn)) m_barView = !m_barView;
    ui::tooltip("Time view: seconds.\nBar view: bars and the metronome's clicks (red = accented), live with the\nBPM / beats per bar / accents set at the top. Works with the click off too.");
    bx -= 100;
    ui::slider("zoom", { bx - 100, r.y + 12, 92, 20 }, m_pxPerSec, 10.0f, 400.0f, "%.0f px/s", true);
    bx -= 108;
    {
        const int n = (int)m_clipTicks.size();
        if (m_mergeAsk == 1 && n >= 2) {
            ui::text("Merge " + std::to_string(n) + " clips into:", r.x + 92, r.y + 15, 13, T.text, true);
            std::vector<int> list(m_clipTicks.begin(), m_clipTicks.end());
            if (ui::button({ r.x + 270, r.y + 8, 210, 28 }, "new clip (keep originals)", ui::Style::Good, true, 13)) {
                if (lepp_arr_merge_keep(m_rt, list.data(), (int)list.size())) { m_clipTicks.clear(); ui::toast("Merged into a new clip"); } else fail();
                m_mergeAsk = 0; }
            if (ui::button({ r.x + 488, r.y + 8, 150, 28 }, "replace them", ui::Style::Accent, true, 13)) {
                if (lepp_arr_merge(m_rt, list.data(), (int)list.size())) { m_clipTicks.clear(); ui::toast("Merged: one clip replaces them"); } else fail();
                m_mergeAsk = 0; }
            if (ui::button({ r.x + 646, r.y + 8, 80, 28 }, "cancel", ui::Style::Ghost, true, 13)) m_mergeAsk = 0;
        } else {
            if (m_mergeAsk == 1) m_mergeAsk = 0;
            if (ui::chip({ r.x + 92, r.y + 10, 62, 24 }, "Move", m_moveClips, T.accent)) m_moveClips = !m_moveClips;
            ui::tooltip("On: drag clips left and right.\nOff: click on a lane to put the playback cursor there (it jumps there if playing).");
            if (ui::button({ r.x + 162, r.y + 8, 110, 28 }, n >= 2 ? "Merge " + std::to_string(n) : "Merge", n >= 2 ? ui::Style::Accent : ui::Style::Ghost, n >= 2, 13)) m_mergeAsk = 1;
            ui::tooltip("Tick 2 or more clips (the box at the left of each), then merge them into one,\nwith their volumes and effects printed in.");
            ui::text(m_moveClips ? "drag a clip to move it  -  double-click: back to 0" : "click a lane: play from there  -  Move on: drag clips", r.x + 284, r.y + 16, 12, T.dim);
        }
    }

    const float headW = 390, laneH = 52;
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

    // ruler: seconds, or (bar view) bars with the metronome's clicks in them
    const bool bars = m_barView;
    const float rulerY = area.y - vOff;
    ui::pushClip(lanes);
    DrawRectangleRec({ lanes.x, rulerY, lanes.width, bars ? 26.0f : 20.0f }, Color{ 18, 19, 24, 255 });
    ui::popClip();
    if (bars) {
        drawBeatGrid(m_rt, sr, lanes, (double)hOff / m_pxPerSec * sr, m_pxPerSec / (double)sr, rulerY, 26.0f, rulerY + 26.0f, area.y + area.height);
    } else {
        const double step = (double)sr;
        ui::pushClip(lanes);
        for (int k = 0; k * step / sr <= secs; ++k) {
            const float xx = xOf(k * step);
            if (xx < lanes.x - 40 || xx > lanes.x + lanes.width) continue;
            DrawLineV({ xx, rulerY + 12 }, { xx, area.y + area.height }, Color{ 60, 64, 78, 90 });
            ui::text(std::to_string(k) + "s", xx + 4, rulerY + 2, 12, T.faint);
        }
        ui::popClip();
    }
    (void)fpb; (void)bpb;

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
        if (ui::chip({ hd.x + 68, hd.y + 26, 22, 22 }, "L", loop, T.good)) lepp_arr_set_loop(m_rt, id, !loop);
        ui::tooltip("Loop: repeats for ever from where it starts");
        {
            const bool me = lepp_arr_solo_clip(m_rt) == id && lepp_take_playing(m_rt) != 0;
            const bool canPlay = !lepp_is_recording(m_rt);
            if (ui::chip({ hd.x + 34, hd.y + 26, 30, 22 }, "", me, T.good) && canPlay) lepp_arr_toggle_clip(m_rt, id);
            ui::tooltip("Play or pause this part alone (not while recording).\nThe big play button plays the whole list.");
            const Color ic = me ? Color{ 25, 20, 15, 255 } : (canPlay ? T.text : T.faint);
            if (me) { DrawRectangle((int)hd.x + 43, (int)hd.y + 31, 4, 12, ic); DrawRectangle((int)hd.x + 51, (int)hd.y + 31, 4, 12, ic); }
            else DrawTriangle({ hd.x + 44, hd.y + 30 }, { hd.x + 44, hd.y + 44 }, { hd.x + 56, hd.y + 37 }, ic);
        }
        if (ui::chip({ hd.x + 94, hd.y + 26, 52, 22 }, "MUTE", muted, T.accent2)) lepp_arr_set_muted(m_rt, id, !muted);
        ui::tooltip("Mute: you do not hear it. Not exported.\nWith REC on it is still written into the next take.");
        const bool into = lepp_arr_into_take(m_rt, id) != 0;
        if (ui::chip({ hd.x + 150, hd.y + 26, 38, 22 }, "REC", into, T.rec)) lepp_arr_set_into_take(m_rt, id, !into);
        ui::tooltip("On: written into the next take at this volume, even if muted.\nOff: only heard while you record.");
        const int nfx = lepp_fx_slot_count(m_rt, id);
        if (ui::chip({ hd.x + 192, hd.y + 26, 38, 22 }, nfx ? "FX" + std::to_string(nfx) : "FX", nfx > 0, T.accent)) m_fxClip = id;
        ui::tooltip("This clip's own effects, on what is already recorded");
        float db = dbOf(lepp_arr_gain(m_rt, id));
        char sid[24];
        snprintf(sid, sizeof(sid), "cg%d", id);
        if (ui::slider(sid, { hd.x + 236, hd.y + 27, 100, 20 }, db, -60.0f, 6.0f, "%.1f dB", false, gc)) lepp_arr_set_gain(m_rt, id, gainOf(db));
        ui::tooltip("This part's volume. Works while it plays.");
        ui::text(clock((double)off / sr), hd.x + 338, hd.y + 30, 11, T.dim);
        if (loop) {
            if (ui::button({ hd.x + hd.width - 150, hd.y + 4, 72, 20 }, "realize", ui::Style::Accent, !lepp_is_recording(m_rt), 12)) { m_realizeClip = id; m_realizeEnd = 0; }
            ui::tooltip("Turn the loop into real audio up to a point you choose (the loop then ends there)");
        }
        if (ui::button({ hd.x + hd.width - 74, hd.y + 4, 44, 20 }, "edit", ui::Style::Ghost, true, 12)) openEditor(lepp_arr_clip_take(m_rt, id), lepp_arr_clip_track(m_rt, id));
        ui::tooltip("Edit the take this clip plays (in a popup)");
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
        if (false) {   // range selection lives in the editor now
            const auto frameAt = [&] { return std::clamp((long long)((double)(GetMouseX() - cx0) / m_pxPerSec * sr), 0LL, frames); };
            if (ui::hovered(grab) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { m_selClip = id; m_selA = m_selB = frameAt(); m_selDragging = true; }
            if (m_selDragging && m_selClip == id) { if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_selB = frameAt(); else m_selDragging = false; }
        } else if (m_moveClips && ui::hovered(grab)) {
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
    // the playback cursor (Move off): click anywhere on the lanes
    if (!m_moveClips && ui::hovered(lanes) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_dragClip) {
        double f = ((double)GetMouseX() - (lanes.x - hOff)) / m_pxPerSec * sr;
        if (m_snap) f = std::round(f / fpb) * fpb;
        m_cursor = std::max(0LL, (long long)f);
        if (lepp_take_playing(m_rt) && lepp_arr_solo_clip(m_rt) == 0) lepp_take_play_seek(m_rt, m_cursor);   // playing the list: jump (2 ms fade in)
    }
    {
        const float cxp = xOf((double)m_cursor);
        if (cxp >= lanes.x && cxp <= lanes.x + lanes.width) {
            DrawLineEx({ cxp, area.y }, { cxp, area.y + area.height }, 1.5f, Color{ 255, 200, 60, 200 });
            DrawTriangle({ cxp - 6, area.y + 2 }, { cxp, area.y + 10 }, { cxp + 6, area.y + 2 }, Color{ 255, 200, 60, 255 });
        }
    }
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
    if (m_mergeAsk == 2 && m_selected.size() >= 2) {
        if (rb(80, "cancel", ui::Style::Ghost, true)) m_mergeAsk = 0;
        if (rb(200, "replace first ticked", ui::Style::Accent, true)) { mergeRamTracks(true); m_mergeAsk = 0; }
        ui::tooltip("The first ticked track becomes the merge (its clips play it); the others stay as they are");
        if (rb(170, "new take + clip", ui::Style::Good, true)) { mergeRamTracks(false); m_mergeAsk = 0; }
        ui::tooltip("A new take in RAM with all ticked tracks summed, and a clip of it on the timeline");
    } else if (m_mergeAsk == 2) m_mergeAsk = 0;
    if (rb(96, m_selected.size() >= 2 ? "merge " + std::to_string(m_selected.size()) : "merge", m_selected.size() >= 2 ? ui::Style::Accent : ui::Style::Ghost, m_selected.size() >= 2)) m_mergeAsk = 2;
    ui::tooltip("Tick 2 or more tracks, then sum them into one (all start together)");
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
                const float ww = std::max(120.0f, tc.width - 44 - 270 - 400);   // room for the edit button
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
                    if (ui::button({ ax - 64, ty + 6, 58, 28 }, "edit", ui::Style::Accent, true, 13)) openEditor(id, t);
                    ui::tooltip("Open this track in the editor: select, trim, delete, fades, gain. Then keep it as a new clip or replace it.");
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
    y += 44;
    {   // the rate to store at: as recorded (default), or converted
        int rec = 0;
        for (const auto& row : m_storeRows) { rec = lepp_take_track_rate(m_rt, row.take, row.track); if (rec) break; }
        const std::vector<std::string> sv = { "as recorded", "44100", "48000", "88200", "96000", "176400", "192000" };
        std::string pr;
        ui::text("Rate", r.x + 24, y + 8, 14, T.faint, true);
        const std::string shown = m_storeRate == 0 ? "as recorded (" + std::to_string(rec) + ")" : std::to_string(m_storeRate);
        if (ui::combo("srate", { r.x + 90, y, 190, 32 }, shown, sv, pr)) m_storeRate = pr == "as recorded" ? 0 : std::stoi(pr);
        std::string note; Color nc = T.dim;
        if (m_storeRate == 0 || m_storeRate == rec) note = "Exactly the samples you recorded.";
        else if (m_storeRate < rec) { note = "Lower than recorded: everything above " + std::to_string(m_storeRate / 2000) + " kHz is removed. "
                                            + (m_storeRate >= 44100 ? "You hear up to ~20 kHz, so nothing audible is lost." : "That cuts audible highs."); nc = T.warn; }
        else { note = "Higher than recorded: the extra samples are computed between the real ones. No new detail appears, the file only gets bigger."; nc = T.warn; }
        ui::text(note, r.x + 292, y + 8, 13, nc);
        y += 44;
    }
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
            lepp_store_set_rate(m_rt, m_storeRate);
            if (lepp_take_mixdown_at(m_rt, ids.data(), trs.data(), offs.data(), (int)ids.size(), path.c_str(), m_format)) ++saved; else fail(); lepp_store_set_rate(m_rt, 0);
        } else {
            for (const auto& s : m_storeRows) {
                const std::string name = asNew ? uniqueName(folderOf(s), s.name) : s.name;
                const std::string path = (fs::path(folderOf(s)) / (name + ".wav")).string();
                lepp_store_set_rate(m_rt, m_storeRate);
                if (lepp_take_save_track(m_rt, s.take, s.track, path.c_str(), m_format)) ++saved; else fail();
                lepp_store_set_rate(m_rt, 0);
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

// ═════════════════════════════════════════════════════════════════════════
// THE TAKE EDITOR: a track in RAM, edited in a popup. Every edit works on a
// copy; DONE asks: a new clip (a new take in RAM), replace the track (its clips
// are rebuilt on the new audio), or keep editing. Nothing touches the original
// until then.
// ═════════════════════════════════════════════════════════════════════════
void StudioApp::openEditor(int take, int track) {
    const long long n = lepp_take_track_frames(m_rt, take, track);
    if (n <= 0) { ui::toast("That track is empty.", T.warn); return; }
    m_ed = TakeEditor{};
    m_ed.take = take; m_ed.track = track;
    m_ed.rate = std::max(1, lepp_take_track_rate(m_rt, take, track));
    m_ed.name = lepp_take_track_name(m_rt, take, track);
    m_ed.buf.assign((size_t)n * 2, 0.0f);
    const long long got = lepp_take_track_read(m_rt, take, track, 0, n, m_ed.buf.data());
    m_ed.buf.resize((size_t)std::max<long long>(got, 1) * 2);
    m_ed.viewA = 0; m_ed.viewB = got;
    edPeaks();
    m_ed.open = true;
}
void StudioApp::edPeaks() {
    const size_t frames = m_ed.buf.size() / 2, nb = frames / 256 + 1;
    m_ed.pkMin.assign(nb, 0.0f); m_ed.pkMax.assign(nb, 0.0f);
    for (size_t i = 0; i < frames; ++i) {
        const float v = 0.5f * (m_ed.buf[2 * i] + m_ed.buf[2 * i + 1]);
        float& lo = m_ed.pkMin[i / 256]; float& hi = m_ed.pkMax[i / 256];
        lo = std::min(lo, v); hi = std::max(hi, v);
    }
}
void StudioApp::edPush() {
    m_ed.undo.push_back(m_ed.buf);
    // RAM: at most 12 steps back AND at most ~400 MB of them (a long take is ~23 MB per minute per copy)
    size_t bytes = 0; for (const auto& u : m_ed.undo) bytes += u.size() * sizeof(float);
    while (m_ed.undo.size() > 1 && (m_ed.undo.size() > 12 || bytes > (size_t)400 << 20)) { bytes -= m_ed.undo.front().size() * sizeof(float); m_ed.undo.erase(m_ed.undo.begin()); }
    m_ed.changed = true;
}
void StudioApp::edStopAudition() {
    if (!m_ed.audition) return;
    lepp_take_play_stop(m_rt);
    lepp_take_delete(m_rt, m_ed.audition);
    m_ed.audition = 0;
}
void StudioApp::drawEditorModal() {
    if (!m_ed.open) return;
    auto& e = m_ed;
    const long long frames = (long long)e.buf.size() / 2;
    const Rectangle r = ui::beginModal("Edit: " + e.name, std::min(1400.0f, (float)GetScreenWidth() - 60), std::min(640.0f, (float)GetScreenHeight() - 60));
    const long long a = std::clamp(std::min(e.selA, e.selB), 0LL, frames), b = std::clamp(std::max(e.selA, e.selB), 0LL, frames);
    const bool sel = b - a > 0;
    const long long sa = sel ? a : 0, sb = sel ? b : frames;   // what an action works on: the selection, or everything
    auto secs = [&](long long f) { return clock((double)f / e.rate); };

    // ── tools ──
    float x = r.x + 24, y = r.y + 56;
    auto tool = [&](float w, const std::string& l, const std::string& tip, bool en = true, ui::Style st = ui::Style::Normal) {
        const bool c = ui::button({ x, y, w, 30 }, l, st, en, 14); ui::tooltip(tip); x += w + 8; return c; };
    const bool playing = e.audition != 0 && lepp_take_playing(m_rt);
    if (e.audition && !playing) edStopAudition();
    if (tool(96, playing ? "Stop" : (sel ? "Play sel." : "Play all"), "Listen to the selection (or everything), as it is now", !lepp_is_recording(m_rt), playing ? ui::Style::Good : ui::Style::Normal)) {
        if (playing) edStopAudition();
        else {
            e.audition = lepp_take_add_audio(m_rt, "audition", e.rate, e.buf.data() + 2 * sa, sb - sa);
            const int ids[1] = { e.audition }, tr[1] = { 0 };
            if (e.audition && lepp_take_select_playback(m_rt, ids, tr, 1)) lepp_take_play_selected(m_rt); else edStopAudition();
        }
    }
    x += 10;
    if (tool(64, "All", "Select everything")) { e.selA = 0; e.selB = frames; }
    if (tool(64, "None", "Clear the selection")) { e.selA = e.selB = 0; }
    x += 10;
    if (tool(70, "Trim", "Keep only the selection", sel)) { edPush(); e.buf = std::vector<float>(e.buf.begin() + 2 * a, e.buf.begin() + 2 * b); e.selA = e.selB = 0; e.viewA = 0; e.viewB = b - a; edPeaks(); }
    if (tool(76, "Delete", "Take the selection out (what follows moves up)", sel && b - a < frames)) {
        edPush(); e.buf.erase(e.buf.begin() + 2 * a, e.buf.begin() + 2 * b); e.selA = e.selB = a; e.viewA = 0; e.viewB = (long long)e.buf.size() / 2; edPeaks(); }
    if (tool(76, "Silence", "Make the selection silent (keeps its length)", sel)) { edPush(); std::fill(e.buf.begin() + 2 * a, e.buf.begin() + 2 * b, 0.0f); edPeaks(); }
    if (tool(80, "Fade in", "Fade in over the selection", sel)) {
        edPush(); for (long long i = a; i < b; ++i) { const float g = (float)(i - a) / (float)(b - a); e.buf[2 * i] *= g; e.buf[2 * i + 1] *= g; } edPeaks(); }
    if (tool(86, "Fade out", "Fade out over the selection", sel)) {
        edPush(); for (long long i = a; i < b; ++i) { const float g = 1.0f - (float)(i - a) / (float)(b - a); e.buf[2 * i] *= g; e.buf[2 * i + 1] *= g; } edPeaks(); }
    if (tool(64, "-3 dB", "Quieter (the selection, or everything)")) { edPush(); for (long long i = 2 * sa; i < 2 * sb; ++i) e.buf[(size_t)i] *= 0.7079f; edPeaks(); }
    if (tool(64, "+3 dB", "Louder (the selection, or everything). Inside LEPP nothing clips (32-bit float).")) { edPush(); for (long long i = 2 * sa; i < 2 * sb; ++i) e.buf[(size_t)i] *= 1.4125f; edPeaks(); }
    if (tool(96, "Normalize", "Loudest peak to -1 dBFS (the selection, or everything)")) {
        float pk = 0; for (long long i = 2 * sa; i < 2 * sb; ++i) pk = std::max(pk, std::fabs(e.buf[(size_t)i]));
        if (pk > 1e-6f) { edPush(); const float g = 0.891f / pk; for (long long i = 2 * sa; i < 2 * sb; ++i) e.buf[(size_t)i] *= g; edPeaks(); } }
    x += 10;
    if (tool(70, "Undo", "Back one step", !e.undo.empty())) { e.buf = e.undo.back(); e.undo.pop_back(); e.changed = !e.undo.empty() || e.changed; e.viewA = 0; e.viewB = (long long)e.buf.size() / 2; e.selA = e.selB = 0; edPeaks(); }
    x += 10;
    if (tool(84, "Zoom in", "Show only the selection", sel)) { e.viewA = a; e.viewB = b; }
    if (tool(90, "Zoom out", "Show everything")) { e.viewA = 0; e.viewB = frames; }
    x += 10;
    if (tool(86, m_barView ? "BARS" : "TIME", "Time view: seconds.\nBar view: bars and the metronome's clicks (red = accented), live with the BPM, beats per bar\nand accents set in the transport. The clip's start is bar 1, beat 1.", true, m_barView ? ui::Style::Accent : ui::Style::Normal)) m_barView = !m_barView;

    // ── waveform ──
    const long long fr = (long long)e.buf.size() / 2;
    e.viewB = std::clamp(e.viewB, 1LL, std::max(1LL, fr)); e.viewA = std::clamp(e.viewA, 0LL, e.viewB - 1);
    const Rectangle w{ r.x + 24, y + 48, r.width - 48, r.height - (y + 48 - r.y) - 120 };
    ui::card(w, Color{ 14, 15, 20, 255 }, 0.05f);
    const double fpp = (double)(e.viewB - e.viewA) / w.width;   // frames per pixel
    auto xOf = [&](long long f) { return w.x + (float)((double)(f - e.viewA) / fpp); };
    auto fAt = [&](float px) { return std::clamp(e.viewA + (long long)((px - w.x) * fpp), 0LL, fr); };
    const float mid = w.y + w.height * 0.5f;
    DrawLineV({ w.x, mid }, { w.x + w.width, mid }, Color{ 50, 54, 66, 255 });
    for (int px = 0; px < (int)w.width; ++px) {
        const long long f0 = e.viewA + (long long)(px * fpp), f1 = std::max(f0 + 1, e.viewA + (long long)((px + 1) * fpp));
        float lo = 0, hi = 0;
        if (fpp >= 256) { for (long long k = f0 / 256; k <= std::min<long long>((f1 - 1) / 256, (long long)e.pkMin.size() - 1); ++k) { lo = std::min(lo, e.pkMin[(size_t)k]); hi = std::max(hi, e.pkMax[(size_t)k]); } }
        else for (long long f = f0; f < std::min(f1, fr); ++f) { const float v = 0.5f * (e.buf[2 * f] + e.buf[2 * f + 1]); lo = std::min(lo, v); hi = std::max(hi, v); }
        const bool over = hi > 1.0f || lo < -1.0f;
        lo = std::max(lo, -1.0f); hi = std::min(hi, 1.0f);
        DrawLineV({ w.x + px + 0.5f, mid - hi * w.height * 0.47f }, { w.x + px + 0.5f, mid - lo * w.height * 0.47f + 1 }, over ? T.warn : T.accent2);
    }
    if (sel) { const float s0 = std::max(w.x, xOf(a)), s1 = std::min(w.x + w.width, xOf(b));
        if (s1 > s0) { DrawRectangleRec({ s0, w.y, s1 - s0, w.height }, Color{ 255, 255, 255, 40 }); DrawRectangleLinesEx({ s0, w.y, s1 - s0, w.height }, 1, WHITE); } }
    if (playing) { const float px = xOf(sa + lepp_take_play_position(m_rt)); if (px >= w.x && px <= w.x + w.width) DrawLineEx({ px, w.y }, { px, w.y + w.height }, 2, WHITE); }
    if (ui::hovered(w) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !e.askDone && !e.askDiscard) { e.selA = e.selB = fAt((float)GetMouseX()); e.dragging = true; }
    if (e.dragging) { if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) e.selB = fAt((float)GetMouseX()); else e.dragging = false; }
    // ruler: seconds, or bars with the metronome's clicks
    if (m_barView) {
        drawBeatGrid(m_rt, e.rate, Rectangle{ w.x, w.y, w.width, w.height + 34.0f }, (double)e.viewA, 1.0 / fpp, w.y + w.height + 2, 24.0f, w.y, w.y + w.height);
    } else {
        for (int k = 0; k <= 10; ++k) { const long long f = e.viewA + (e.viewB - e.viewA) * k / 10; const float px = w.x + w.width * k / 10.0f;
            DrawLineV({ px, w.y + w.height }, { px, w.y + w.height + 6 }, T.faint); ui::text(secs(f), px - 22, w.y + w.height + 8, 12, T.dim); }
    }
    char info[260];
    if (m_barView)
        snprintf(info, sizeof info, "length %s  |  selection %s  (%s - %s)  |  %.0f BPM, %d/bar  |  %d Hz  |  drag on the wave to select%s",
                 barLenText(m_rt, e.rate, fr).c_str(), sel ? barLenText(m_rt, e.rate, b - a).c_str() : "-",
                 sel ? barBeatText(m_rt, e.rate, a).c_str() : "-", sel ? barBeatText(m_rt, e.rate, b).c_str() : "-",
                 lepp_metronome_bpm(m_rt), lepp_metronome_beats_per_bar(m_rt), e.rate, e.changed ? "  |  EDITED" : "");
    else
    snprintf(info, sizeof info, "length %s  |  selection %s  (%s - %s)  |  %d Hz  |  drag on the wave to select%s", secs(fr).c_str(), sel ? secs(b - a).c_str() : "-",
             sel ? secs(a).c_str() : "-", sel ? secs(b).c_str() : "-", e.rate, e.changed ? "  |  EDITED" : "");
    ui::text(info, w.x, w.y + w.height + 30, 13, e.changed ? T.warn : T.dim);

    // ── done / cancel ──
    const float by = r.y + r.height - 56;
    if (!e.askDone && !e.askDiscard) {
        if (ui::button({ r.x + r.width - 170, by, 146, 38 }, "Done...", ui::Style::Accent, e.changed)) e.askDone = true;
        ui::tooltip("Keep the edit: as a new clip, or in place of this track");
        if (ui::button({ r.x + r.width - 330, by, 146, 38 }, "Cancel", ui::Style::Ghost)) { if (e.changed) e.askDiscard = true; else { edStopAudition(); e.open = false; } }
    } else if (e.askDone) {
        ui::text("Keep the edited audio as:", r.x + 24, by + 10, 15, T.text, true);
        if (ui::button({ r.x + 260, by, 220, 38 }, "A new clip (new take)", ui::Style::Good)) {
            edStopAudition();
            const int nt = lepp_take_add_audio(m_rt, (e.name + " (edit)").c_str(), e.rate, e.buf.data(), fr);
            if (nt && lepp_arr_add_track(m_rt, nt, 0)) { ui::toast("Added as a new clip"); e.open = false; } else fail();
        }
        ui::tooltip("The original stays as it was; the edit becomes a new take in RAM and a clip on the timeline");
        if (ui::button({ r.x + 490, by, 240, 38 }, "Replace this track", ui::Style::Accent)) {
            edStopAudition();
            if (lepp_take_replace_track(m_rt, e.take, e.track, e.buf.data(), fr)) { ui::toast("Track replaced (its clips now play the edit)"); e.open = false; } else fail();
        }
        ui::tooltip("The track in RAM becomes the edit. Clips made from it are rebuilt at the same place, volume and mute.");
        if (ui::button({ r.x + 740, by, 150, 38 }, "Keep editing", ui::Style::Ghost)) e.askDone = false;
    } else {
        ui::text("Throw away the edits?", r.x + 24, by + 10, 15, T.warn, true);
        if (ui::button({ r.x + 260, by, 160, 38 }, "Yes, discard", ui::Style::Normal)) { edStopAudition(); e.open = false; }
        if (ui::button({ r.x + 430, by, 160, 38 }, "No, go back", ui::Style::Ghost)) e.askDiscard = false;
    }
    if (IsKeyPressed(KEY_ESCAPE) && !e.askDone && !e.askDiscard) { if (e.changed) e.askDiscard = true; else { edStopAudition(); e.open = false; } }
    ui::endModal();
    if (!e.open) { e.buf.clear(); e.buf.shrink_to_fit(); e.undo.clear(); e.undo.shrink_to_fit(); }   // give the RAM back
}

// Sum the ticked RAM tracks (all from their start) into one.
void StudioApp::mergeRamTracks(bool replaceFirst) {
    std::vector<std::pair<int, int>> sel(m_selected.begin(), m_selected.end());
    if (sel.size() < 2) return;
    const int rate = lepp_take_track_rate(m_rt, sel[0].first, sel[0].second);
    std::vector<float> sum, tmp;
    for (const auto& [id, t] : sel) {
        if (lepp_take_track_rate(m_rt, id, t) != rate) { ui::toast("Those tracks have different sample rates: merge them as clips instead.", T.warn); return; }
        const long long n = lepp_take_track_frames(m_rt, id, t);
        tmp.assign((size_t)n * 2, 0.0f);
        const long long got = lepp_take_track_read(m_rt, id, t, 0, n, tmp.data());
        if ((long long)sum.size() < got * 2) sum.resize((size_t)got * 2, 0.0f);
        for (long long i = 0; i < got * 2; ++i) sum[(size_t)i] += tmp[(size_t)i];
    }
    if (sum.empty()) return;
    const long long frames = (long long)sum.size() / 2;
    if (replaceFirst) {
        if (lepp_take_replace_track(m_rt, sel[0].first, sel[0].second, sum.data(), frames)) ui::toast("Merged into the first ticked track"); else fail();
    } else {
        const int nt = lepp_take_add_audio(m_rt, "Merged", rate, sum.data(), frames);
        if (nt && lepp_arr_add_track(m_rt, nt, 0)) ui::toast("Merged: a new take and a clip"); else fail();
    }
    m_selected.clear();
}

// ── Realize a loop: the repeats become real audio up to a chosen point ──
void StudioApp::drawRealizeModal() {
    if (!m_realizeClip) return;
    const int id = m_realizeClip;
    const int sr = displayRate(m_rt);
    const long long off = lepp_arr_offset(m_rt, id), len = lepp_arr_clip_frames(m_rt, id);
    if (len <= 0 || !lepp_arr_loop(m_rt, id)) { m_realizeClip = 0; return; }
    const double fpb = (double)sr * 60.0 / std::max(20.0f, lepp_metronome_bpm(m_rt));
    const int bpb = std::max(1, lepp_metronome_beats_per_bar(m_rt));
    const double fpBar = fpb * bpb;
    // the other clips' end (non-looping): a natural place to stop
    long long others = 0;
    for (int i = 0, n = lepp_arr_count(m_rt); i < n; ++i) { const int c = lepp_arr_clip_id(m_rt, i); if (c != id && !lepp_arr_loop(m_rt, c)) others = std::max(others, lepp_arr_offset(m_rt, c) + lepp_arr_clip_frames(m_rt, c)); }
    if (m_realizeEnd <= off) m_realizeEnd = others > off + len ? others : off + 4 * len;   // first time: the other clips' end, or 4 repeats
    const Rectangle r = ui::beginModal(std::string("Realize the loop: ") + lepp_arr_clip_name(m_rt, id), 640, 300);
    float y = r.y + 60;
    ui::text("Until where? The loop is written out as real audio up to this point, then it stops looping.", r.x + 24, y, 14, T.dim); y += 36;
    const double bars = (double)m_realizeEnd / fpBar;
    char b[160];
    snprintf(b, sizeof b, "until %s   (bar %.2f, %.1f repeats)", clock((double)m_realizeEnd / sr).c_str(), bars + 1.0, (double)(m_realizeEnd - off) / len);
    ui::text(b, r.x + 24, y + 6, 17, T.text, true);
    y += 44;
    auto snapBar = [&](double f) { return (long long)(std::round(f / fpBar) * fpBar); };
    if (ui::button({ r.x + 24, y, 90, 32 }, "- 1 bar", ui::Style::Ghost, m_realizeEnd - (long long)fpBar > off)) m_realizeEnd = std::max(off + 1, snapBar((double)m_realizeEnd - fpBar));
    if (ui::button({ r.x + 122, y, 90, 32 }, "+ 1 bar", ui::Style::Ghost)) m_realizeEnd = snapBar((double)m_realizeEnd + fpBar);
    if (ui::button({ r.x + 220, y, 110, 32 }, "- 1 repeat", ui::Style::Ghost, m_realizeEnd - len > off)) m_realizeEnd -= len;
    if (ui::button({ r.x + 338, y, 110, 32 }, "+ 1 repeat", ui::Style::Ghost)) m_realizeEnd += len;
    if (ui::button({ r.x + 456, y, 160, 32 }, "end of other clips", ui::Style::Ghost, others > off)) m_realizeEnd = others;
    y += 46;
    if (lepp_fx_slot_count(m_rt, id) > 0) ui::text("Note: this clip's own effects (FX) are not copied to the realized clip: add them again.", r.x + 24, y, 13, T.warn);
    const float by = r.y + r.height - 56;
    if (ui::button({ r.x + r.width - 170, by, 146, 38 }, "Realize", ui::Style::Accent, m_realizeEnd > off)) { realizeLoop(id, m_realizeEnd); m_realizeClip = 0; }
    if (ui::button({ r.x + r.width - 330, by, 146, 38 }, "Cancel", ui::Style::Ghost) || IsKeyPressed(KEY_ESCAPE)) m_realizeClip = 0;
    ui::endModal();
}
void StudioApp::realizeLoop(int id, long long endFrame) {
    const int take = lepp_arr_clip_take(m_rt, id), track = lepp_arr_clip_track(m_rt, id);
    const long long off = lepp_arr_offset(m_rt, id), len = lepp_arr_clip_frames(m_rt, id), in = lepp_arr_trim_in(m_rt, id);
    const long long total = endFrame - off;
    if (len <= 0 || total <= 0) return;
    std::vector<float> one((size_t)len * 2, 0.0f);
    const long long got = lepp_take_track_read(m_rt, take, track, in, len, one.data());
    if (got <= 0) { fail("Could not read the loop."); return; }
    std::vector<float> out((size_t)total * 2);
    for (long long i = 0; i < total; ++i) { const long long k = i % got; out[2 * i] = one[2 * k]; out[2 * i + 1] = one[2 * k + 1]; }   // exactly what the loop played
    const int rate = lepp_take_track_rate(m_rt, take, track);
    const int nt = lepp_take_add_audio(m_rt, (std::string(lepp_arr_clip_name(m_rt, id)) + " (realized)").c_str(), rate, out.data(), total);
    const int nc = nt ? lepp_arr_add_track(m_rt, nt, 0) : 0;
    if (!nc) { fail(); return; }
    lepp_arr_set_offset(m_rt, nc, off);
    lepp_arr_set_gain(m_rt, nc, lepp_arr_gain(m_rt, id));
    lepp_arr_set_muted(m_rt, nc, lepp_arr_muted(m_rt, id));
    lepp_arr_set_into_take(m_rt, nc, lepp_arr_into_take(m_rt, id));
    m_clipTicks.erase(id);
    lepp_arr_remove(m_rt, id);
    ui::toast("Loop realized: real audio up to " + clock((double)endFrame / std::max(1, displayRate(m_rt))));
}

// "follow input": record at the incoming sound's own rate. When a live input
// runs at a rate different from the engine's, the engine (and the output) is
// reopened at that rate -- once per new rate, never while recording or playing.
void StudioApp::followInputRate() {
    if (!m_followInput || lepp_is_recording(m_rt) || lepp_take_playing(m_rt)) return;
    int want = 0;
    if (!std::string(lepp_card_current(m_rt)).empty()) want = lepp_card_capture_rate(m_rt);
    if (want <= 0) want = lepp_live_input_rate(m_rt);
    const int now = lepp_get_sample_rate(m_rt);
    if (want <= 0 || want == now || want == m_followTried) return;
    m_followTried = want;
    // Clips play their samples at the engine rate: switching with takes of another
    // rate around would play them too fast or too slow. Then: ask, never switch.
    for (int i = 0, n = lepp_take_count(m_rt); i < n; ++i) {
        const int id = lepp_take_id(m_rt, i);
        for (int t = 0, k = lepp_take_track_count(m_rt, id); t < k; ++t)
            if (lepp_take_track_rate(m_rt, id, t) > 0 && lepp_take_track_rate(m_rt, id, t) != want) {
                ui::toast("The input is at " + std::to_string(want) + " Hz but your takes are at " + std::to_string(lepp_take_track_rate(m_rt, id, t)) +
                          " Hz: kept " + std::to_string(now) + " Hz so they play right. Store them, then pick the rate in Rack.", T.warn);
                return;
            }
    }
    if (lepp_set_audio_api_sample_rate(m_rt, want)) ui::toast("Recording at " + std::to_string(want) + " Hz: the input's own rate (no conversion)");
    else fail("Could not switch to the input's rate (" + std::to_string(want) + " Hz).");
}

