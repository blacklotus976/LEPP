// TheoryPracticeGame.cpp
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "TheoryPracticeGame.h"
#include "TheoryDatabase.h"
#include "IMusicEngine.h"
#include "IGraphicsInfo.h"
#include "GraphicsPayloads.h"
#include "ImGuiPanel.h"
#include "imgui.h"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <set>

using json = nlohmann::json;

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {

const char* PITCH_NAMES[12] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };

std::string pitchToNoteName(int pitch) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "note_%s%d",
                  PITCH_NAMES[((pitch % 12) + 12) % 12], pitch / 12 - 1);
    return buf;
}
std::string shortNoteName(int pitch) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%s%d",
                  PITCH_NAMES[((pitch % 12) + 12) % 12], pitch / 12 - 1);
    return buf;
}

// Engine note names -> MIDI pitch. Accepts an optional "note_" prefix, sharps and flats.
int noteNameToPitch(std::string n) {
    if (n.rfind("note_", 0) == 0) n = n.substr(5);
    if (n.empty()) return -1;
    static const int base[7] = { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
    char L = (char)std::toupper((unsigned char)n[0]);
    if (L < 'A' || L > 'G') return -1;
    int pc = base[L - 'A'];
    size_t i = 1;
    while (i < n.size() && (n[i] == '#' || n[i] == 'b')) { pc += (n[i] == '#') ? 1 : -1; ++i; }
    if (i >= n.size()) return -1;
    int oct = 0;
    try { oct = std::stoi(n.substr(i)); } catch (...) { return -1; }
    int pitch = (oct + 1) * 12 + pc;
    return (pitch >= 0 && pitch < 128) ? pitch : -1;
}

std::vector<int> parseIntervalsJson(const std::string& s) {
    try { return json::parse(s).get<std::vector<int>>(); }
    catch (...) { return {}; }
}
std::vector<std::string> parseStringArrayJson(const std::string& s) {
    try { return json::parse(s).get<std::vector<std::string>>(); }
    catch (...) { return {}; }
}

std::string moduleDir() {
    char modPath[MAX_PATH] = {};
    HMODULE self = nullptr;
    GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCSTR>(&__ImageBase),
        &self);
    GetModuleFileNameA(self, modPath, MAX_PATH);
    std::string dir = modPath;
    size_t slash = dir.find_last_of("\\/");
    if (slash != std::string::npos) dir = dir.substr(0, slash);
    return dir;
}

enum class LoadPart { None, Chord, Scale, Progression };
enum class Mode { FreePlay, Practice };

struct GuitarTuning { const char* name; int openPitches[6]; };
const GuitarTuning kTunings[] = {
    { "Standard",   { 40, 45, 50, 55, 59, 64 } },
    { "Drop D",     { 38, 45, 50, 55, 59, 64 } },
    { "Half-Step",  { 39, 44, 49, 54, 58, 63 } },
    { "Open G",     { 38, 43, 50, 55, 59, 62 } },
    { "DADGAD",     { 38, 45, 50, 55, 57, 62 } },
    { "Open D",     { 38, 45, 50, 54, 57, 62 } },
};
const int kNumTunings = sizeof(kTunings) / sizeof(kTunings[0]);
const int kNumGuitarFrets = 22;

struct WhiteKeyDef { int pc; int octave; };
struct BlackKeyDef { int pc; int octave; int leftWhiteIdx; };

const WhiteKeyDef kWhites[] = {
    {0,3},{2,3},{4,3},{5,3},{7,3},{9,3},{11,3},
    {0,4},{2,4},{4,4},{5,4},{7,4},{9,4},{11,4},
};
const int kNumWhites = sizeof(kWhites) / sizeof(kWhites[0]);

const BlackKeyDef kBlacks[] = {
    {1,3,0},{3,3,1},{6,3,3},{8,3,4},{10,3,5},
    {1,4,7},{3,4,8},{6,4,10},{8,4,11},{10,4,12},
};
const int kNumBlacks = sizeof(kBlacks) / sizeof(kBlacks[0]);
const int kLowPitch = 48, kHighPitch = 71;   // C3 .. B4: the 2 octaves drawn

// Fold a pitch into the drawn keyboard range, keeping its pitch class.
int foldToKeyboard(int pitch) {
    while (pitch < kLowPitch) pitch += 12;
    while (pitch > kHighPitch) pitch -= 12;
    return pitch;
}

// Fan triangulation from centroid — works for star-shaped polygons (SG body).
void fillStarPoly(ImDrawList* dl, const ImVec2* pts, int n, ImU32 col) {
    if (n < 3) return;
    ImVec2 c(0.0f, 0.0f);
    for (int i = 0; i < n; ++i) { c.x += pts[i].x; c.y += pts[i].y; }
    c.x /= (float)n; c.y /= (float)n;
    for (int i = 0; i < n; ++i) {
        dl->AddTriangleFilled(pts[i], pts[(i + 1) % n], c, col);
    }
}

// Stroke a poly outline.
void strokePoly(ImDrawList* dl, const ImVec2* pts, int n, ImU32 col, float thickness) {
    for (int i = 0; i < n; ++i)
        dl->AddLine(pts[i], pts[(i + 1) % n], col, thickness);
}

} // namespace

// ─────────────────────────────────────────────────────────────────────────
// Panel
// ─────────────────────────────────────────────────────────────────────────
class TheoryPracticeGame::Panel : public ImGuiPanel {
public:
    // Called after the screen thread has stopped: nothing may keep sounding.
    void silenceAll() {
        if (m_pressedPitch >= 0) { sendNote(m_pressedPitch, false); m_pressedPitch = -1; }
        stopGuide();
        m_playing = false;
    }

    explicit Panel(TheoryPracticeGame* owner) : m_owner(owner) {
        for (int i = 0; i < 6; ++i) m_openPitches[i] = kTunings[0].openPitches[i];
        m_lastFrameTime = std::chrono::steady_clock::now();
    }

protected:
    void onFrame(ImGuiIO& io, int, int) override {
        drainExternalQueue();

        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - m_lastFrameTime).count();
        m_lastFrameTime = now;
        if (dt < 0.001f) dt = 0.016f;
        for (int s = 0; s < 6; ++s) {
            m_stringVibration[s] *= std::exp(-dt * 3.5f);
            if (m_stringVibration[s] < 0.01f) m_stringVibration[s] = 0.0f;
            m_tunerSpin[s] *= std::exp(-dt * 6.0f);
        }

        drawToolbar();
        ImGui::Separator();
        rebuildHighlights();

        float availH = ImGui::GetContentRegionAvail().y - 8.0f;
        float infoH  = availH * m_infoPct;
        float guitH  = availH * m_guitarPct;
        float fallH  = availH * m_fallPct;
        float keysH  = availH - infoH - guitH - fallH - 12.0f;
        if (keysH < 40.0f) keysH = 40.0f;

        ImGui::BeginChild("##info",   ImVec2(0, infoH), true); drawInfoPanel();      ImGui::EndChild();
        ImGui::BeginChild("##guitar", ImVec2(0, guitH), true); drawGuitarPanel(io);  ImGui::EndChild();
        ImGui::BeginChild("##fall",   ImVec2(0, fallH), true); drawFallingNotes(io); ImGui::EndChild();
        ImGui::BeginChild("##keys",   ImVec2(0, keysH), true); drawPianoKeys();      ImGui::EndChild();

        drawStringColorPopup();
        drawLayoutPopup();
    }

private:
    TheoryPracticeGame* m_owner;

    Mode     m_mode     = Mode::FreePlay;
    LoadPart m_loadPart = LoadPart::None;
    int      m_chordIdx = -1;
    int      m_scaleIdx = -1;
    int      m_progIdx  = -1;

    int         m_progRootPc = 0;
    std::string m_progScaleType = "major";

    std::vector<ChordRow>       m_chords;
    std::vector<ScaleRow>       m_scales;
    std::vector<ProgressionRow> m_progressions;
    bool                        m_loaded = false;

    Annotation  m_annotation;
    std::string m_emotionTags;
    std::vector<int> m_activePcs;

    struct Falling { int pitch; double beat; double length; int channel; bool user;
                     bool sounding = false; bool done = false;
                     int judged = 0; };   // 0 = pending, 1 = hit, 2 = missed
    int m_hits = 0, m_misses = 0;
    std::vector<Falling> m_sequence;
    bool   m_playing = false;
    double m_playhead = 0.0;
    float  m_tempo = 1.0f;
    float  m_fallSpeedSec = 4.0f;   // seconds for a note to fall from top to hit line

    // Layout (fractions of the available vertical space)
    float m_infoPct   = 0.12f;
    float m_guitarPct = 0.28f;
    float m_fallPct   = 0.24f;

    // Piano / guitar state
    int m_pressedPitch = -1;          // the key held with the mouse (-1 = none)
    std::set<int> m_externalHeld;     // notes held in LEPP (keyboard / MIDI), via GraphicsInfo
    std::set<int> m_guideHeld;        // practice guide notes currently sounding
    bool m_guideSound = true;         // practice mode plays the falling notes

    int m_openPitches[6] = {40, 45, 50, 55, 59, 64};
    int m_tuningIdx = 0;
    float m_stringVibration[6] = {0,0,0,0,0,0};
    float m_tunerSpin[6] = {0,0,0,0,0,0};
    ImU32 m_stringColors[6] = {
        IM_COL32(200, 170, 110, 255),
        IM_COL32(215, 185, 125, 255),
        IM_COL32(225, 200, 145, 255),
        IM_COL32(225, 225, 215, 255),
        IM_COL32(240, 240, 240, 255),
        IM_COL32(250, 250, 250, 255),
    };
    struct FretPos { int string; int fret; };
    std::vector<FretPos> m_highlightPositions;

    std::chrono::steady_clock::time_point m_lastFrameTime;

    struct GuitarFalling { int pitch; double beat; double length; int stringIdx; int fret; };
    std::vector<std::pair<ImVec2, std::string>> m_guitarText;   // labels drawn after the mirror
    std::vector<GuitarFalling> m_guitarSequence;

    // ── DB loading ──────────────────────────────────────────────────
    void ensureLoaded() {
        if (m_loaded) return;
        if (!m_owner->m_db || !m_owner->m_db->isOpen()) { m_loaded = true; return; }
        m_chords       = m_owner->m_db->loadChords();
        m_scales       = m_owner->m_db->loadScales();
        m_progressions = m_owner->m_db->loadProgressions();
        m_loaded = true;
    }
    void drainExternalQueue() {
        std::vector<ExternalNote> q;
        {
            std::lock_guard<std::mutex> lk(m_owner->m_externalMutex);
            q.swap(m_owner->m_externalQueue);
        }
        for (auto& e : q) {
            int pitch = noteNameToPitch(e.name);
            if (pitch < 0) continue;
            if (e.isOn) { m_externalHeld.insert(pitch); pluckGuitar(pitch); judgeUserNote(pitch); }
            else        m_externalHeld.erase(pitch);
        }
    }

    // ── Sound (through the host's note sink -> the active music engine) ──
    void sendNote(int pitch, bool on) {
        if (!m_owner->m_noteSink) return;
        m_owner->m_noteSink(pitchToNoteName(pitch), on, on ? 0.8f : 0.0f, 0);
    }
    // Practice: a played note hits the pending falling note of the same pitch class
    // whose start is within the hit window of the playhead (octave-free, so any
    // keyboard / instrument range works).
    static constexpr double kHitWindowBeats = 0.35;
    void judgeUserNote(int pitch) {
        if (m_mode != Mode::Practice || !m_playing) return;
        Falling* best = nullptr; double bestD = kHitWindowBeats;
        for (auto& n : m_sequence) {
            if (n.judged || (n.pitch % 12) != (pitch % 12)) continue;
            double d = std::abs(n.beat - m_playhead);
            if (d <= bestD) { bestD = d; best = &n; }
        }
        if (best) { best->judged = 1; ++m_hits; }
    }

    void stopGuide() {
        for (auto& n : m_sequence) {
            if (n.sounding) sendNote(n.pitch, false);
            n.sounding = false; n.done = false;
        }
        m_guideHeld.clear();
    }
    // Vibrate the strings that can play this pitch (lowest fret per string).
    void pluckGuitar(int pitch) {
        for (int s = 0; s < 6; ++s) {
            int f = pitch - m_openPitches[s];
            if (f >= 0 && f <= kNumGuitarFrets) m_stringVibration[s] = 1.0f;
        }
    }
    bool isHeld(int pitch) const {
        return pitch == m_pressedPitch || m_externalHeld.count(pitch) || m_guideHeld.count(pitch);
    }
    // Fret positions of every held note (mouse, LEPP, practice guide).
    void rebuildHighlights() {
        m_highlightPositions.clear();
        std::set<int> held = m_externalHeld;
        held.insert(m_guideHeld.begin(), m_guideHeld.end());
        if (m_pressedPitch >= 0) held.insert(m_pressedPitch);
        for (int pitch : held)
            for (int s = 0; s < 6; ++s) {
                int f = pitch - m_openPitches[s];
                if (f >= 0 && f <= kNumGuitarFrets) { m_highlightPositions.push_back({ s, f }); break; }
            }
    }

    // ── Toolbar ─────────────────────────────────────────────────────
    void drawToolbar() {
        ensureLoaded();

        if (ImGui::RadioButton("Free Play", m_mode == Mode::FreePlay)) { m_mode = Mode::FreePlay; m_playing = false; stopGuide(); }
        ImGui::SameLine();
        if (ImGui::RadioButton("Practice", m_mode == Mode::Practice)) m_mode = Mode::Practice;
        ImGui::SameLine(0, 20);

        if (ImGui::Button(m_playing ? "Pause" : "Play")) {
            if (m_mode == Mode::Practice) {
                if (m_sequence.empty()) buildSequence();
                m_playing = !m_playing;
                if (m_playing && m_playhead == 0.0) {   // a fresh run: clear the previous score
                    for (auto& n : m_sequence) { n.judged = 0; n.done = false; }
                    m_hits = m_misses = 0;
                    // Lead-in (like Synthesia): start one full fall-time early so the
                    // first notes drop from the top instead of appearing on the line.
                    m_playhead = -(double)m_fallSpeedSec * 2.0 * (double)m_tempo;
                }
                if (!m_playing) releaseGuideNotes();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop")) {
            m_playing = false; m_playhead = 0.0; stopGuide();
            for (auto& n : m_sequence) n.judged = 0;
            m_hits = m_misses = 0;
        }
        ImGui::SameLine();
        ImGui::Checkbox("Guide sound", &m_guideSound);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90);
        ImGui::SliderFloat("Tempo", &m_tempo, 0.25f, 2.0f, "%.2fx");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120);
        ImGui::SliderFloat("Fall", &m_fallSpeedSec, 1.0f, 8.0f, "%.1fs");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Seconds for a falling note to reach the hit line");

        ImGui::SameLine(0, 20);
        ImGui::TextUnformatted("Load:");
        ImGui::SameLine();
        if (ImGui::Button("Chords ##dd"))       ImGui::OpenPopup("popChords");
        ImGui::SameLine();
        if (ImGui::Button("Scales ##dd"))       ImGui::OpenPopup("popScales");
        ImGui::SameLine();
        if (ImGui::Button("Progressions ##dd")) ImGui::OpenPopup("popProgs");
        drawChordPopup();
        drawScalePopup();
        drawProgressionPopup();

        ImGui::SameLine(0, 16);
        if (m_loadPart == LoadPart::Chord && m_chordIdx >= 0 && m_chordIdx < (int)m_chords.size())
            ImGui::TextColored(ImVec4(0.6f, 1, 0.6f, 1), ">> %s", m_chords[m_chordIdx].canonical.c_str());
        else if (m_loadPart == LoadPart::Scale && m_scaleIdx >= 0 && m_scaleIdx < (int)m_scales.size())
            ImGui::TextColored(ImVec4(0.6f, 1, 0.6f, 1), ">> %s", m_scales[m_scaleIdx].canonical.c_str());
        else if (m_loadPart == LoadPart::Progression && m_progIdx >= 0 && m_progIdx < (int)m_progressions.size())
            ImGui::TextColored(ImVec4(0.6f, 1, 0.6f, 1), ">> %s", m_progressions[m_progIdx].id.c_str());

        ImGui::SameLine(ImGui::GetWindowWidth() - 320);
        ImGui::SetNextItemWidth(120);
        if (ImGui::BeginCombo("##tuning", kTunings[m_tuningIdx].name)) {
            for (int t = 0; t < kNumTunings; ++t) {
                if (ImGui::Selectable(kTunings[t].name, t == m_tuningIdx)) {
                    m_tuningIdx = t;
                    for (int i = 0; i < 6; ++i) m_openPitches[i] = kTunings[t].openPitches[i];
                    m_highlightPositions.clear();
                    buildGuitarSequence();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("Colors")) ImGui::OpenPopup("popStringColors");
        ImGui::SameLine();
        if (ImGui::Button("Layout")) ImGui::OpenPopup("popLayout");
    }

    void drawChordPopup() {
        if (!ImGui::BeginPopup("popChords")) return;
        ImGui::TextDisabled("Chords by root note:");
        ImGui::Separator();
        for (int rootPc = 0; rootPc < 12; ++rootPc) {
            if (ImGui::BeginMenu(PITCH_NAMES[rootPc])) {
                for (size_t i = 0; i < m_chords.size(); ++i) {
                    if (m_chords[i].root_pc != rootPc) continue;
                    std::string label = m_chords[i].canonical + "##c" + std::to_string(i);
                    if (ImGui::MenuItem(label.c_str())) {
                        m_loadPart = LoadPart::Chord; m_chordIdx = (int)i;
                        m_playing = false; refreshSelection();
                    }
                }
                ImGui::EndMenu();
            }
        }
        ImGui::EndPopup();
    }
    void drawScalePopup() {
        if (!ImGui::BeginPopup("popScales")) return;
        ImGui::TextDisabled("Scales by root note:");
        ImGui::Separator();
        for (int rootPc = 0; rootPc < 12; ++rootPc) {
            if (ImGui::BeginMenu(PITCH_NAMES[rootPc])) {
                for (size_t i = 0; i < m_scales.size(); ++i) {
                    if (m_scales[i].root_pc != rootPc) continue;
                    std::string label = m_scales[i].canonical + "##s" + std::to_string(i);
                    if (ImGui::MenuItem(label.c_str())) {
                        m_loadPart = LoadPart::Scale; m_scaleIdx = (int)i;
                        m_playing = false; refreshSelection();
                    }
                }
                ImGui::EndMenu();
            }
        }
        ImGui::EndPopup();
    }
    void drawProgressionPopup() {
        if (!ImGui::BeginPopup("popProgs")) return;
        ImGui::TextDisabled("Pick a progression, then key + scale:");
        ImGui::Separator();
        for (size_t i = 0; i < m_progressions.size(); ++i) {
            std::string label = m_progressions[i].id + "##p" + std::to_string(i);
            if (ImGui::BeginMenu(label.c_str())) {
                for (int rootPc = 0; rootPc < 12; ++rootPc) {
                    if (ImGui::BeginMenu(PITCH_NAMES[rootPc])) {
                        const char* scaleChoices[] = { "major", "natural_minor", "harmonic_minor", "melodic_minor" };
                        for (const char* sc : scaleChoices) {
                            std::string slabel = std::string(sc) + "##p" + std::to_string(i) + "_" + std::to_string(rootPc);
                            if (ImGui::MenuItem(slabel.c_str())) {
                                m_loadPart = LoadPart::Progression; m_progIdx = (int)i;
                                m_progRootPc = rootPc; m_progScaleType = sc;
                                m_playing = false; refreshSelection();
                            }
                        }
                        ImGui::EndMenu();
                    }
                }
                ImGui::EndMenu();
            }
        }
        ImGui::EndPopup();
    }
    void drawStringColorPopup() {
        if (!ImGui::BeginPopup("popStringColors")) return;
        ImGui::Text("Per-string colors:");
        ImGui::Separator();
        static const char* sn[6] = { "Low E", "A", "D", "G", "B", "High E" };
        for (int s = 0; s < 6; ++s) {
            ImGui::PushID(s);
            ImVec4 c = ImGui::ColorConvertU32ToFloat4(m_stringColors[s]);
            if (ImGui::ColorEdit4(sn[s], (float*)&c, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel))
                m_stringColors[s] = ImGui::ColorConvertFloat4ToU32(c);
            ImGui::SameLine();
            ImGui::Text("%s", sn[s]);
            ImGui::PopID();
        }
        ImGui::EndPopup();
    }
    void drawLayoutPopup() {
        if (!ImGui::BeginPopup("popLayout")) return;
        ImGui::Text("Panel sizes (fractions of window height):");
        ImGui::Separator();
        ImGui::SliderFloat("Info",   &m_infoPct,   0.05f, 0.30f, "%.2f");
        ImGui::SliderFloat("Guitar", &m_guitarPct, 0.15f, 0.50f, "%.2f");
        ImGui::SliderFloat("Falling",&m_fallPct,   0.10f, 0.40f, "%.2f");
        float used = m_infoPct + m_guitarPct + m_fallPct;
        ImGui::Separator();
        ImGui::Text("Piano gets: %.2f", 1.0f - used);
        if (used > 0.90f) ImGui::TextColored(ImVec4(1,0.4f,0.4f,1), "Warning: over 90%% used");
        if (ImGui::Button("Reset")) {
            m_infoPct = 0.12f; m_guitarPct = 0.28f; m_fallPct = 0.24f;
        }
        ImGui::EndPopup();
    }

    // ── Selection ───────────────────────────────────────────────────
    // Pausing: silence sounding guide notes (they replay from where they are on resume).
    void releaseGuideNotes() {
        for (auto& n : m_sequence) if (n.sounding) { sendNote(n.pitch, false); n.sounding = false; }
        m_guideHeld.clear();
    }

    void refreshSelection() {
        stopGuide();
        m_activePcs.clear();
        m_annotation = Annotation{};
        m_emotionTags.clear();
        m_sequence.clear();
        m_guitarSequence.clear();
        m_playhead = 0.0;
        m_highlightPositions.clear();
        if (!m_owner->m_db || !m_owner->m_db->isOpen()) return;

        if (m_loadPart == LoadPart::Chord && m_chordIdx >= 0 && m_chordIdx < (int)m_chords.size()) {
            auto& c = m_chords[m_chordIdx];
            for (int iv : parseIntervalsJson(c.intervals)) m_activePcs.push_back((c.root_pc + iv) % 12);
            std::string slug = c.canonical;
            for (auto& ch : slug) if (ch == ' ') ch = '_';
            m_owner->m_db->getChordAnnotation(slug, m_annotation);
        }
        else if (m_loadPart == LoadPart::Scale && m_scaleIdx >= 0 && m_scaleIdx < (int)m_scales.size()) {
            auto& s = m_scales[m_scaleIdx];
            for (int iv : parseIntervalsJson(s.intervals)) m_activePcs.push_back((s.root_pc + iv) % 12);
            std::string slug = s.canonical;
            for (auto& ch : slug) if (ch == ' ') ch = '_';
            m_owner->m_db->getScaleAnnotation(slug, m_annotation);
        }
        else if (m_loadPart == LoadPart::Progression && m_progIdx >= 0 && m_progIdx < (int)m_progressions.size()) {
            auto& p = m_progressions[m_progIdx];
            auto romans = parseStringArrayJson(p.romans);
            for (auto& r : romans) {
                RomanResolved rr;
                if (m_owner->m_db->resolveRoman(m_progScaleType, r, rr)) {
                    for (int iv : parseIntervalsJson(rr.chord_intervals))
                        m_activePcs.push_back((m_progRootPc + iv) % 12);
                }
            }
            m_owner->m_db->getProgressionAnnotation(p.id, m_annotation);
            m_emotionTags = m_owner->m_db->getProgressionEmotions(p.id);
        }

        std::sort(m_activePcs.begin(), m_activePcs.end());
        m_activePcs.erase(std::unique(m_activePcs.begin(), m_activePcs.end()), m_activePcs.end());
    }

    // ── Info panel ──────────────────────────────────────────────────
    void drawInfoPanel() {
        if (m_loadPart == LoadPart::None) {
            ImGui::TextDisabled("Choose Chords, Scales, or Progressions from the Load row above.");
            return;
        }
        if (m_loadPart == LoadPart::Chord && m_chordIdx >= 0 && m_chordIdx < (int)m_chords.size()) {
            auto& c = m_chords[m_chordIdx];
            ImGui::TextColored(ImVec4(0.8f, 1.0f, 0.8f, 1.0f), "%s %s", c.root_name.c_str(), c.canonical.c_str());
            ImGui::SameLine(); ImGui::TextDisabled("| Formula: %s", c.formula.c_str());
        } else if (m_loadPart == LoadPart::Scale && m_scaleIdx >= 0 && m_scaleIdx < (int)m_scales.size()) {
            auto& s = m_scales[m_scaleIdx];
            ImGui::TextColored(ImVec4(0.8f, 1.0f, 0.8f, 1.0f), "%s %s", s.root_name.c_str(), s.canonical.c_str());
            ImGui::SameLine(); ImGui::TextDisabled("| Pattern: %s", s.pattern.c_str());
        } else if (m_loadPart == LoadPart::Progression && m_progIdx >= 0 && m_progIdx < (int)m_progressions.size()) {
            auto& p = m_progressions[m_progIdx];
            ImGui::TextColored(ImVec4(0.8f, 1.0f, 0.8f, 1.0f), "%s (%s) in %s %s",
                               p.id.c_str(), p.category.c_str(), PITCH_NAMES[m_progRootPc], m_progScaleType.c_str());
            if (!m_emotionTags.empty())
                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.4f, 1.0f), "Emotions: %s", m_emotionTags.c_str());
        }
        if (!m_annotation.text.empty()) ImGui::TextWrapped("%s", m_annotation.text.c_str());
        else ImGui::TextDisabled("(no source text available for this item)");
    }

    // ═════════════════════════════════════════════════════════════════
    // GUITAR
    // ═════════════════════════════════════════════════════════════════
    struct GuitarLayout {
        float headstockX0, headstockX1;
        float nutX, neckEndX, bridgeX;
        float bodyX0, bodyX1;
        float stringY[6];
        float neckTopY[2], neckBotY[2];
        float fretX[kNumGuitarFrets + 1];
    };

    GuitarLayout computeGuitarLayout(ImVec2 origin, ImVec2 size) const {
        GuitarLayout L;
        float W = size.x;

        L.headstockX0 = origin.x + 0.010f * W;
        L.headstockX1 = origin.x + 0.140f * W;
        L.nutX        = L.headstockX1;
        L.neckEndX    = origin.x + 0.660f * W;
        L.bridgeX     = origin.x + 0.900f * W;
        L.bodyX0      = origin.x + 0.640f * W;
        L.bodyX1      = origin.x + 0.995f * W;

        float cy = origin.y + size.y * 0.50f;
        float spread = size.y * 0.44f;
        float spacing = spread / 5.0f;
        // LOW E (E2) at top, high E at the bottom: the guitar as you hold it
        for (int s = 0; s < 6; ++s)
            L.stringY[s] = cy - spread * 0.5f + s * spacing;

        // Neck taper
        L.neckTopY[0] = L.stringY[0] - 10.0f;  // near nut
        L.neckBotY[0] = L.stringY[5] + 10.0f;
        L.neckTopY[1] = L.stringY[0] - 14.0f;  // near body
        L.neckBotY[1] = L.stringY[5] + 14.0f;

        float scaleLen = L.bridgeX - L.nutX;
        L.fretX[0] = L.nutX;
        for (int f = 1; f <= kNumGuitarFrets; ++f)
            L.fretX[f] = L.nutX + scaleLen * (1.0f - std::pow(2.0f, -(float)f / 12.0f));
        return L;
    }

    float neckTopAt(const GuitarLayout& L, float x) const {
        float t = std::clamp((x - L.nutX) / (L.neckEndX - L.nutX), 0.0f, 1.0f);
        return L.neckTopY[0] + (L.neckTopY[1] - L.neckTopY[0]) * t;
    }
    float neckBotAt(const GuitarLayout& L, float x) const {
        float t = std::clamp((x - L.nutX) / (L.neckEndX - L.nutX), 0.0f, 1.0f);
        return L.neckBotY[0] + (L.neckBotY[1] - L.neckBotY[0]) * t;
    }

    void drawGuitarPanel(ImGuiIO& io) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 origin = ImGui::GetCursorScreenPos();
        ImVec2 avail  = ImGui::GetContentRegionAvail();
        ImGui::InvisibleButton("##guitarArea", avail);

        dl->AddRectFilled(origin, ImVec2(origin.x + avail.x, origin.y + avail.y),
                          IM_COL32(15, 15, 20, 255));

        GuitarLayout L = computeGuitarLayout(origin, avail);

        // The guitar is laid out headstock-left, then MIRRORED so the body sits on
        // the left and the tuning keys on the right (as you hold it). Geometry is
        // flipped vertex by vertex; text is drawn after the flip so it stays readable.
        const float mirror = 2.0f * origin.x + avail.x;   // x' = mirror - x
        m_guitarText.clear();
        const int v0 = dl->VtxBuffer.Size;
        // Draw order: body → neck → frets → dots → headstock → strings → hardware → falling notes
        drawGuitarBody(dl, L, origin, avail);
        drawGuitarNeck(dl, L);
        drawGuitarHeadstock(dl, L);
        drawGuitarStrings(dl, L);
        drawSelectionOnGuitar(dl, L);
        drawGuitarFallingNotes(dl, L, origin, avail);
        for (int i = v0; i < dl->VtxBuffer.Size; ++i)
            dl->VtxBuffer[i].pos.x = mirror - dl->VtxBuffer[i].pos.x;

        // text, placed at the mirrored positions
        const float scale = 0.72f;
        for (auto& t : m_guitarText) {
            ImVec2 tsz = ImGui::CalcTextSize(t.second.c_str());
            ImVec2 c(mirror - t.first.x, t.first.y);
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * scale,
                        ImVec2(c.x - tsz.x * scale * 0.5f, c.y - tsz.y * scale * 0.5f), IM_COL32(10, 10, 10, 255), t.second.c_str());
        }
        drawGuitarStringLabels(dl, L, origin, avail);

        if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            ImVec2 m = ImGui::GetIO().MousePos;
            m.x = mirror - m.x;                    // back into the unmirrored layout
            handleTunerClick(m, L);
        }
    }

    // ── BODY: SG silhouette via fan triangulation ───────────────────
    void drawGuitarBody(ImDrawList* dl, const GuitarLayout& L, ImVec2 origin, ImVec2 avail) {
        float cy = origin.y + avail.y * 0.50f;
        float h2 = avail.y * 0.44f;
        float bx0 = L.bodyX0;
        float bx1 = L.bodyX1;
        float bw = bx1 - bx0;

        ImU32 bodyRed   = IM_COL32(155, 28, 30, 255);
        ImU32 bodyHi    = IM_COL32(200, 55, 55, 255);
        ImU32 bodyDark  = IM_COL32(85, 12, 15, 255);
        ImU32 edge      = IM_COL32(30, 5, 6, 255);

        // SG silhouette as a normalized polygon (0..1 across, 0..1 vertical from cy-h2 to cy+h2)
        // High E at top → top of body has the upper horn pointing left
        struct P { float x, y; };
        const P outline[] = {
            {0.02f, -0.55f},   // neck joint top
            {0.00f, -0.80f},   // upper horn base
            {-0.05f, -1.00f},  // upper horn TIP (topmost-left)
            {0.06f, -0.88f},   // upper horn inner
            {0.10f, -0.62f},   // horn inner curve
            {0.14f, -0.40f},   // waist top
            {0.16f, -0.10f},   // deepest waist (between horns)
            {0.14f,  0.30f},   // waist bottom
            {0.10f,  0.58f},   // lower horn inner curve
            {0.06f,  0.85f},   // lower horn inner
            {-0.05f, 1.00f},   // lower horn TIP (bottommost-left)
            {0.00f,  0.80f},   // lower horn base
            {0.02f,  0.55f},   // neck joint bottom
            {0.20f,  0.72f},   // body bottom-inner
            {0.50f,  0.95f},   // body bottom curve
            {0.80f,  1.00f},   // body bottom-right
            {0.96f,  0.88f},   // right corner bottom
            {1.00f,  0.50f},   // rightmost
            {1.00f, -0.50f},   // rightmost top
            {0.96f, -0.88f},   // right corner top
            {0.80f, -1.00f},   // body top-right
            {0.50f, -0.95f},   // body top curve
            {0.20f, -0.72f},   // body top-inner
        };
        const int N = sizeof(outline) / sizeof(outline[0]);

        ImVec2 pts[N];
        for (int i = 0; i < N; ++i) {
            pts[i].x = bx0 + outline[i].x * bw;
            pts[i].y = cy   + outline[i].y * h2;
        }

        // Fill with fan triangulation
        fillStarPoly(dl, pts, N, bodyRed);

        // Highlight along top-left edge (light source upper-left)
        strokePoly(dl, pts, N, edge, 2.0f);

        // Subtle top highlight arc
        dl->AddLine(pts[21], pts[22], bodyHi, 2.0f);
        dl->AddLine(pts[22], pts[23], bodyHi, 1.5f);

        // ── Pickguard (black, SG-style: covers lower-left of body) ──
        {
            const P pg[] = {
                {0.24f, -0.10f}, {0.38f, -0.35f}, {0.55f, -0.20f}, {0.62f, 0.15f},
                {0.55f, 0.55f},  {0.35f, 0.75f},  {0.20f, 0.60f},  {0.15f, 0.20f},
            };
            ImVec2 ppts[8];
            for (int i = 0; i < 8; ++i) {
                ppts[i].x = bx0 + pg[i].x * bw;
                ppts[i].y = cy + pg[i].y * h2;
            }
            fillStarPoly(dl, ppts, 8, IM_COL32(12, 12, 12, 255));
            strokePoly(dl, ppts, 8, IM_COL32(0, 0, 0, 255), 1.5f);
        }

        // ── Two humbucker pickups ──
        auto drawPickup = [&](float cx01, float cy01) {
            float px = bx0 + cx01 * bw;
            float py = cy + cy01 * h2;
            float pw = bw * 0.075f;
            float ph = h2 * 0.55f;
            ImVec2 a(px - pw * 0.5f, py - ph * 0.5f);
            ImVec2 b(px + pw * 0.5f, py + ph * 0.5f);
            dl->AddRectFilled(a, b, IM_COL32(28, 28, 30, 255), 3.0f);
            dl->AddRect(a, b, IM_COL32(90, 90, 95, 255), 3.0f, 0, 1.5f);
            // 6 pole pieces vertically
            for (int k = 0; k < 6; ++k) {
                float ky = a.y + (b.y - a.y) * (k + 0.5f) / 6.0f;
                dl->AddCircleFilled(ImVec2((a.x + b.x) * 0.5f, ky), 1.8f, IM_COL32(190, 190, 200, 255));
            }
        };
        drawPickup(0.55f, -0.05f);  // neck pickup
        drawPickup(0.72f, -0.05f);  // bridge pickup

        // ── Bridge / tailpiece ──
        {
            float bxp = bx0 + 0.86f * bw;
            ImVec2 a(bxp - bw * 0.03f, cy - h2 * 0.35f);
            ImVec2 b(bxp + bw * 0.03f, cy + h2 * 0.35f);
            dl->AddRectFilled(a, b, IM_COL32(150, 150, 160, 255), 3.0f);
            dl->AddRect(a, b, IM_COL32(60, 60, 65, 255), 3.0f, 0, 1.5f);
            // Bridge saddles (6 small lines)
            for (int k = 0; k < 6; ++k) {
                float ky = a.y + (b.y - a.y) * (k + 0.5f) / 6.0f;
                dl->AddLine(ImVec2(a.x + 2, ky), ImVec2(b.x - 2, ky), IM_COL32(50, 50, 55, 255), 1.5f);
            }
        }

        // ── 4 control knobs (2x2, bottom-right of body) ──
        auto drawKnob = [&](float kx01, float ky01) {
            float kx = bx0 + kx01 * bw;
            float ky = cy + ky01 * h2;
            dl->AddCircleFilled(ImVec2(kx, ky), 8.0f, IM_COL32(210, 210, 220, 255));
            dl->AddCircle(ImVec2(kx, ky), 8.0f, IM_COL32(40, 40, 45, 255), 0, 2.0f);
            // pointer line
            dl->AddLine(ImVec2(kx, ky - 6), ImVec2(kx, ky), IM_COL32(40, 40, 45, 255), 2.0f);
        };
        drawKnob(0.76f, 0.55f);
        drawKnob(0.88f, 0.55f);
        drawKnob(0.76f, 0.72f);
        drawKnob(0.88f, 0.72f);

        // ── Output jack ──
        dl->AddCircleFilled(ImVec2(bx1 - 6, cy + h2 * 0.50f), 5.0f, IM_COL32(30, 30, 30, 255));
        dl->AddCircle(ImVec2(bx1 - 6, cy + h2 * 0.50f), 5.0f, IM_COL32(90, 90, 90, 255), 0, 1.5f);
    }

    // ── NECK (fretboard from nut to body) ───────────────────────────
    void drawGuitarNeck(ImDrawList* dl, const GuitarLayout& L) {
        // Neck wood (extends from nut past body edge, so it visually "enters" the body)
        float neckEndX = L.bodyX0 + (L.bodyX1 - L.bodyX0) * 0.20f;
        ImVec2 neck[4] = {
            ImVec2(L.nutX,     neckTopAt(L, L.nutX)),
            ImVec2(neckEndX,   neckTopAt(L, neckEndX)),
            ImVec2(neckEndX,   neckBotAt(L, neckEndX)),
            ImVec2(L.nutX,     neckBotAt(L, L.nutX)),
        };
        dl->AddConvexPolyFilled(neck, 4, IM_COL32(48, 30, 20, 255));
        dl->AddLine(neck[0], neck[1], IM_COL32(230, 220, 190, 255), 2.0f);
        dl->AddLine(neck[3], neck[2], IM_COL32(230, 220, 190, 255), 2.0f);

        // Fret wires (from fret 1 up to whichever is last within neckEndX)
        for (int f = 1; f <= kNumGuitarFrets; ++f) {
            float fx = L.fretX[f];
            if (fx > neckEndX) break;
            float topY = neckTopAt(L, fx);
            float botY = neckBotAt(L, fx);
            // subtle shadow under fret
            dl->AddLine(ImVec2(fx + 0.7f, topY + 0.7f), ImVec2(fx + 0.7f, botY + 0.7f), IM_COL32(0, 0, 0, 120), 1.5f);
            // fret wire
            dl->AddLine(ImVec2(fx, topY), ImVec2(fx, botY), IM_COL32(200, 200, 210, 240), 1.6f);
        }

        // Nut (thick cream bar)
        dl->AddLine(ImVec2(L.nutX, neckTopAt(L, L.nutX)),
                    ImVec2(L.nutX, neckBotAt(L, L.nutX)),
                    IM_COL32(240, 232, 200, 255), 5.0f);

        // Dot markers
        int markers[] = { 3, 5, 7, 9, 12, 15, 17, 19, 21 };
        for (int m : markers) {
            if (m > kNumGuitarFrets) continue;
            float fx = (L.fretX[m - 1] + L.fretX[m]) * 0.5f;
            if (fx > neckEndX) continue;
            float topY = neckTopAt(L, fx);
            float botY = neckBotAt(L, fx);
            float cyy = (topY + botY) * 0.5f;
            ImU32 dc = IM_COL32(240, 235, 210, 240);
            if (m == 12) {
                dl->AddCircleFilled(ImVec2(fx, cyy - h2Dot(fx)), 3.5f, dc);
                dl->AddCircleFilled(ImVec2(fx, cyy + h2Dot(fx)), 3.5f, dc);
            } else {
                dl->AddCircleFilled(ImVec2(fx, cyy), 3.5f, dc);
            }
        }
    }
    float h2Dot(float) const { return 8.0f; }

    // ── HEADSTOCK ───────────────────────────────────────────────────
    void drawGuitarHeadstock(ImDrawList* dl, const GuitarLayout& L) {
        float top = neckTopAt(L, L.nutX) - 8.0f;
        float bot = neckBotAt(L, L.nutX) + 8.0f;
        ImU32 headCol = IM_COL32(22, 22, 24, 255);
        ImU32 edgeCol = IM_COL32(70, 70, 75, 255);

        // Headstock trapezoid
        ImVec2 head[4] = {
            ImVec2(L.headstockX0 + 6, top + 12),
            ImVec2(L.headstockX1,     top),
            ImVec2(L.headstockX1,     bot),
            ImVec2(L.headstockX0 + 6, bot - 12),
        };
        dl->AddConvexPolyFilled(head, 4, headCol);
        strokePoly(dl, head, 4, edgeCol, 2.0f);

        // Truss rod cover (small triangle near nut)
        ImVec2 tr[3] = {
            ImVec2(L.headstockX1 - 12, top + 14),
            ImVec2(L.headstockX1 - 4,  top + 16),
            ImVec2(L.headstockX1 - 10, bot - 14),
        };
        dl->AddTriangleFilled(tr[0], tr[1], tr[2], IM_COL32(12, 12, 12, 255));

        // Tuner pegs: 3 on top (strings 5,4,3 = high E, B, G), 3 on bottom (strings 2,1,0 = D, A, low E)
        int topStrings[3] = {0, 1, 2};
        int botStrings[3] = {3, 4, 5};
        float span = (L.headstockX1 - L.headstockX0) - 30.0f;
        float startX = L.headstockX0 + 15.0f;
        float topY = top + 4.0f;
        float botY = bot - 4.0f;

        for (int i = 0; i < 3; ++i) {
            float px = startX + i * (span / 3.0f);
            drawTunerPeg(dl, ImVec2(px, topY), topStrings[i]);
            drawTunerPeg(dl, ImVec2(px, botY), botStrings[i]);
        }
    }
    void drawTunerPeg(ImDrawList* dl, ImVec2 pos, int stringIdx) {
        float r = 7.5f;
        dl->AddCircleFilled(ImVec2(pos.x + 1, pos.y + 1), r, IM_COL32(20, 20, 20, 180));
        dl->AddCircleFilled(pos, r, IM_COL32(215, 215, 220, 255));
        dl->AddCircle(pos, r, IM_COL32(70, 70, 75, 255), 0, 1.5f);
        float angle = m_tunerSpin[stringIdx] * 6.28f;
        float dx = std::cos(angle) * r * 0.55f;
        float dy = std::sin(angle) * r * 0.55f;
        dl->AddLine(ImVec2(pos.x - dx, pos.y - dy), ImVec2(pos.x + dx, pos.y + dy),
                    IM_COL32(40, 40, 45, 255), 2.5f);
    }
    void handleTunerClick(ImVec2 mouse, const GuitarLayout& L) {
        float top = neckTopAt(L, L.nutX) - 8.0f;
        float bot = neckBotAt(L, L.nutX) + 8.0f;
        float span = (L.headstockX1 - L.headstockX0) - 30.0f;
        float startX = L.headstockX0 + 15.0f;
        float topY = top + 4.0f;
        float botY = bot - 4.0f;
        float r = 13.0f;
        int topStrings[3] = {0, 1, 2};
        int botStrings[3] = {3, 4, 5};
        for (int i = 0; i < 3; ++i) {
            float px = startX + i * (span / 3.0f);
            auto hit = [&](ImVec2 p) {
                float dx = mouse.x - p.x, dy = mouse.y - p.y;
                return dx * dx + dy * dy < r * r;
            };
            if (hit(ImVec2(px, topY))) {
                m_openPitches[topStrings[i]] += 1;
                buildGuitarSequence();
                m_tunerSpin[topStrings[i]] += 0.4f;
                m_stringVibration[topStrings[i]] = 0.9f;
                return;
            }
            if (hit(ImVec2(px, botY))) {
                m_openPitches[botStrings[i]] += 1;
                buildGuitarSequence();
                m_tunerSpin[botStrings[i]] += 0.4f;
                m_stringVibration[botStrings[i]] = 0.9f;
                return;
            }
        }
    }

    // ── STRINGS ─────────────────────────────────────────────────────
    void drawGuitarStrings(ImDrawList* dl, const GuitarLayout& L) {
        float t = (float)ImGui::GetTime();
        for (int s = 0; s < 6; ++s) {
            float baseY = L.stringY[s];
            // Low E (s=0) is thickest
            float thickness = 3.2f - s * 0.42f;
            if (thickness < 0.9f) thickness = 0.9f;

            float amp = m_stringVibration[s] * 5.0f;
            float phase = t * 70.0f + s * 1.7f;

            float x0 = L.headstockX0 + 20.0f;
            float x1 = L.bridgeX;
            int segments = 100;
            ImVec2 prev(x0, baseY);
            for (int i = 1; i <= segments; ++i) {
                float xx = x0 + (x1 - x0) * (float)i / segments;
                float rel = (float)i / segments;
                float env = std::sin(rel * 3.14159f);
                // Subtract nut region for wobble (strings behind nut shouldn't wobble much)
                float wx = std::clamp((xx - L.nutX) / (L.bridgeX - L.nutX), 0.0f, 1.0f);
                float wobble = (amp > 0.05f) ? std::sin(phase + wx * 10.0f) * amp * env : 0.0f;
                ImVec2 cur(xx, baseY + wobble);
                dl->AddLine(prev, cur, m_stringColors[s], thickness);
                prev = cur;
            }
        }

        // Highlight exact (string, fret) positions
        for (auto& hp : m_highlightPositions) {
            if (hp.string < 0 || hp.string > 5) continue;
            if (hp.fret < 0 || hp.fret > kNumGuitarFrets) continue;
            float fx0 = (hp.fret == 0) ? L.nutX : L.fretX[hp.fret];
            float fx1 = (hp.fret < kNumGuitarFrets) ? L.fretX[hp.fret + 1] : (L.bodyX0 + 6);
            float baseY = L.stringY[hp.string];
            float topY = neckTopAt(L, (fx0 + fx1) * 0.5f);
            float botY = neckBotAt(L, (fx0 + fx1) * 0.5f);
            float y0 = std::max(topY, baseY - 12.0f);
            float y1 = std::min(botY, baseY + 12.0f);

            ImU32 hiCol = (m_stringColors[hp.string] & 0x00FFFFFF) | 0xC0000000;
            dl->AddRectFilled(ImVec2(fx0 + 1, y0), ImVec2(fx1 - 1, y1), hiCol, 3.0f);
            dl->AddRect(ImVec2(fx0 + 1, y0), ImVec2(fx1 - 1, y1), IM_COL32(255, 255, 255, 240), 3.0f, 0, 2.0f);
        }
    }

    // Every fret where the loaded chord / scale / progression's notes are played,
    // for the current tuning. Root = white ring. Updates live with the tuning.
    int selectionRootPc() const {
        if (m_loadPart == LoadPart::Chord && m_chordIdx >= 0 && m_chordIdx < (int)m_chords.size()) return m_chords[m_chordIdx].root_pc;
        if (m_loadPart == LoadPart::Scale && m_scaleIdx >= 0 && m_scaleIdx < (int)m_scales.size()) return m_scales[m_scaleIdx].root_pc;
        if (m_loadPart == LoadPart::Progression) return m_progRootPc;
        return -1;
    }
    void drawSelectionOnGuitar(ImDrawList* dl, const GuitarLayout& L) {
        if (m_activePcs.empty()) return;
        const float neckEnd = L.bodyX0 + (L.bodyX1 - L.bodyX0) * 0.20f;
        const int rootPc = selectionRootPc();
        for (int s = 0; s < 6; ++s) {
            for (int f = 0; f <= kNumGuitarFrets; ++f) {
                int pc = (m_openPitches[s] + f) % 12;
                if (std::find(m_activePcs.begin(), m_activePcs.end(), pc) == m_activePcs.end()) continue;
                float cx = (f == 0) ? L.nutX - 9.0f : (L.fretX[f - 1] + L.fretX[f]) * 0.5f;
                if (cx > neckEnd) break;
                ImVec2 c(cx, L.stringY[s]);
                const bool root = (pc == rootPc);
                ImU32 fill = (m_stringColors[s] & 0x00FFFFFF) | 0xE6000000;
                dl->AddCircleFilled(c, 8.5f, IM_COL32(0, 0, 0, 160));
                dl->AddCircleFilled(c, 7.5f, root ? IM_COL32(255, 210, 90, 255) : fill);
                dl->AddCircle(c, 8.5f, root ? IM_COL32(255, 255, 255, 255) : IM_COL32(20, 20, 20, 255), 0, root ? 2.5f : 1.2f);
                m_guitarText.push_back({ c, PITCH_NAMES[pc] });   // drawn after the mirror
            }
        }
    }

    void drawGuitarStringLabels(ImDrawList* dl, const GuitarLayout& L, ImVec2 origin, ImVec2 avail) {
        for (int s = 0; s < 6; ++s) {
            std::string name = shortNoteName(m_openPitches[s]);
            ImVec2 tsz = ImGui::CalcTextSize(name.c_str());
            ImVec2 p(origin.x + avail.x - tsz.x - 4, L.stringY[s] - 7);   // by the tuning keys (right)
            dl->AddText(ImVec2(p.x + 1, p.y + 1), IM_COL32(0, 0, 0, 220), name.c_str());
            dl->AddText(p, m_stringColors[s], name.c_str());
        }
    }

    // ── GUITAR FALLING NOTES ────────────────────────────────────────
    void drawGuitarFallingNotes(ImDrawList* dl, const GuitarLayout& L, ImVec2 origin, ImVec2 avail) {
        if (m_mode != Mode::Practice || !m_playing || m_guitarSequence.empty()) return;

        double beatsPerSec = 2.0 * (double)m_tempo;
        double lookaheadBeats = (double)m_fallSpeedSec * beatsPerSec;
        double beatNow = m_playhead;
        float topPad = origin.y + 2.0f;

        for (auto& gn : m_guitarSequence) {
            double rel = gn.beat - beatNow;
            if (rel < -0.4 || rel > lookaheadBeats) continue;

            float targetY = L.stringY[gn.stringIdx];
            float fx0 = (gn.fret == 0) ? L.nutX : L.fretX[gn.fret];
            float fx1 = (gn.fret < kNumGuitarFrets) ? L.fretX[gn.fret + 1] : (L.bodyX0 + 6);
            float cx = (fx0 + fx1) * 0.5f;
            float nw = std::max(12.0f, fx1 - fx0 - 3.0f);

            // The block's bottom edge reaches the string at the note's start beat;
            // its height is the note's length (like the piano strip).
            float travel = targetY - topPad;
            float t = (float)(rel / lookaheadBeats);
            float ny = targetY - travel * t;
            if (ny > targetY + 4.0f) ny = targetY + 4.0f;
            float nh = std::max(14.0f, (float)(gn.length / lookaheadBeats) * travel);
            if (ny - nh < topPad) nh = std::max(0.0f, ny - topPad);
            if (nh <= 1.0f) continue;
            ImU32 col = m_stringColors[gn.stringIdx];
            dl->AddRectFilled(ImVec2(cx - nw * 0.5f, ny - nh),
                              ImVec2(cx + nw * 0.5f, ny), col, 4.0f);
            dl->AddRect(ImVec2(cx - nw * 0.5f, ny - nh),
                        ImVec2(cx + nw * 0.5f, ny), IM_COL32(255, 255, 255, 220), 4.0f, 0, 1.8f);
        }
    }

    // ═════════════════════════════════════════════════════════════════
    // FALLING NOTES STRIP (piano) — aligned with piano keys below
    // ═════════════════════════════════════════════════════════════════
    float pitchToStripX(int pitch, float originX, float width) const {
        float wkW = width / (float)kNumWhites;
        int pc = ((pitch % 12) + 12) % 12;
        int oct = pitch / 12 - 1;
        int relOct = oct - 3;
        // white?
        for (int i = 0; i < kNumWhites; ++i) {
            if (kWhites[i].pc == pc && kWhites[i].octave == oct)
                return originX + (i + 0.5f) * wkW;
        }
        // black?
        for (int i = 0; i < kNumBlacks; ++i) {
            if (kBlacks[i].pc == pc && kBlacks[i].octave == oct)
                return originX + (kBlacks[i].leftWhiteIdx + 1) * wkW;
        }
        (void)relOct;
        return originX + width * 0.5f;
    }

    void drawFallingNotes(ImGuiIO& io) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 origin = ImGui::GetCursorScreenPos();
        ImVec2 avail  = ImGui::GetContentRegionAvail();

        dl->AddRectFilled(origin, ImVec2(origin.x + avail.x, origin.y + avail.y),
                          IM_COL32(10, 10, 14, 255));

        float hitY = origin.y + avail.y - 8.0f;
        dl->AddLine(ImVec2(origin.x, hitY), ImVec2(origin.x + avail.x, hitY),
                    IM_COL32(255, 90, 90, 220), 2.5f);

        // Grid lines aligned with white keys
        float wkW = avail.x / (float)kNumWhites;
        for (int i = 0; i <= kNumWhites; ++i) {
            float x = origin.x + i * wkW;
            dl->AddLine(ImVec2(x, origin.y), ImVec2(x, hitY), IM_COL32(40, 40, 48, 180), 1.0f);
        }
        // Black key strips (darker column highlighting)
        for (int i = 0; i < kNumBlacks; ++i) {
            float cx = origin.x + (kBlacks[i].leftWhiteIdx + 1) * wkW;
            float half = wkW * 0.30f;
            dl->AddRectFilled(ImVec2(cx - half, origin.y), ImVec2(cx + half, hitY),
                              IM_COL32(30, 30, 36, 90));
        }

        if (m_mode == Mode::Practice && m_playing && !m_sequence.empty()) {
            double beatsPerSec = 2.0 * (double)m_tempo;
            double lookaheadBeats = (double)m_fallSpeedSec * beatsPerSec;
            m_playhead += io.DeltaTime * beatsPerSec;

            double beatNow = m_playhead;
            float stripTop = origin.y + 4.0f;
            float stripBot = hitY - 3.0f;
            float travel = stripBot - stripTop;

            // Judge: a pending note whose hit window has passed is a miss.
            for (auto& n : m_sequence)
                if (!n.judged && beatNow > n.beat + kHitWindowBeats) { n.judged = 2; ++m_misses; }

            for (auto& n : m_sequence) {
                double rel = n.beat - beatNow;
                if (rel + n.length < -0.1 || rel > lookaheadBeats) continue;
                // bottom edge on the hit line at the start beat; height = length
                float t = (float)(rel / lookaheadBeats);
                float y = stripBot - travel * t;
                float nh = std::max(12.0f, (float)(n.length / lookaheadBeats) * travel);
                if (y - nh < stripTop) nh = std::max(0.0f, y - stripTop);
                if (y > stripBot) {   // already past the line: shrink into it
                    nh -= (y - stripBot); y = stripBot;
                }
                if (nh <= 1.0f) continue;
                float nwBase = wkW * 0.85f;
                float x = pitchToStripX(n.pitch, origin.x, avail.x);
                bool black = false;
                for (int b = 0; b < kNumBlacks; ++b)
                    if (kBlacks[b].pc == n.pitch % 12 && kBlacks[b].octave == n.pitch / 12 - 1) { black = true; break; }
                float nw = black ? nwBase * 0.65f : nwBase;

                ImU32 col = n.judged == 1 ? IM_COL32(90, 220, 120, 245)
                          : n.judged == 2 ? IM_COL32(230, 80, 80, 220)
                          : n.user        ? IM_COL32(120, 200, 255, 240)
                                          : IM_COL32(120, 120, 130, 180);
                dl->AddRectFilled(ImVec2(x - nw * 0.5f, y - nh), ImVec2(x + nw * 0.5f, y), col, 4.0f);
                dl->AddRect(ImVec2(x - nw * 0.5f, y - nh), ImVec2(x + nw * 0.5f, y),
                            IM_COL32(255, 255, 255, 220), 4.0f, 0, 1.6f);
                // Note label at bottom of the falling block
                if (nh > 22.0f) {
                    std::string nm = shortNoteName(n.pitch);
                    ImVec2 tsz = ImGui::CalcTextSize(nm.c_str());
                    dl->AddText(ImVec2(x - tsz.x * 0.5f, y - 18.0f), IM_COL32(255, 255, 255, 220), nm.c_str());
                }
            }

            // Guide sound: a note sounds while the playhead is inside it.
            for (auto& n : m_sequence) {
                bool inside = beatNow >= n.beat && beatNow < n.beat + n.length;
                if (inside && !n.sounding && !n.done) {
                    n.sounding = true;
                    m_guideHeld.insert(n.pitch);
                    pluckGuitar(n.pitch);
                    if (m_guideSound) sendNote(n.pitch, true);
                } else if (!inside && n.sounding) {
                    n.sounding = false; n.done = true;
                    m_guideHeld.erase(n.pitch);
                    sendNote(n.pitch, false);
                }
            }

            int total = (int)m_sequence.size();
            char score[96];
            std::snprintf(score, sizeof(score), "Hits %d / %d   Missed %d", m_hits, total, m_misses);
            dl->AddText(ImVec2(origin.x + 10, origin.y + 6), IM_COL32(220, 230, 240, 255), score);

            double lastBeat = 0.0;
            for (auto& n : m_sequence) lastBeat = std::max(lastBeat, n.beat + n.length);
            if (beatNow > lastBeat + 0.5) { m_playing = false; m_playhead = 0.0; stopGuide(); }
        } else {
            dl->AddText(ImVec2(origin.x + 10, origin.y + 8), IM_COL32(150, 150, 160, 255),
                        m_mode == Mode::Practice
                            ? "Press Play to begin practice — notes will fall to the red line."
                            : "Free play — click the piano keys below.");
        }
    }

    // ═════════════════════════════════════════════════════════════════
    // PIANO (2 octaves)
    // ═════════════════════════════════════════════════════════════════
    void drawPianoKeys() {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 origin = ImGui::GetCursorScreenPos();
        ImVec2 avail  = ImGui::GetContentRegionAvail();
        ImGui::InvisibleButton("##keys", avail);

        float wkW = avail.x / (float)kNumWhites;
        float wkH = avail.y - 4.0f;
        float bkW = wkW * 0.62f;
        float bkH = wkH * 0.62f;

        auto isActivePc = [&](int pc) {
            return std::find(m_activePcs.begin(), m_activePcs.end(), pc) != m_activePcs.end();
        };

        for (int i = 0; i < kNumWhites; ++i) {
            float x0 = origin.x + i * wkW;
            int pc = kWhites[i].pc;
            bool match = isActivePc(pc);
            bool pressed = isHeld((kWhites[i].octave + 1) * 12 + pc);

            ImU32 fill = pressed ? IM_COL32(180, 200, 230, 255)
                       : match   ? IM_COL32(250, 225, 145, 255)
                                 : IM_COL32(248, 248, 250, 255);
            dl->AddRectFilled(ImVec2(x0 + 1, origin.y + 2), ImVec2(x0 + wkW - 1, origin.y + wkH), fill);
            dl->AddRect(ImVec2(x0 + 1, origin.y + 2), ImVec2(x0 + wkW - 1, origin.y + wkH),
                        IM_COL32(35, 35, 35, 255), 0, 1.0f);

            char buf[8];
            std::snprintf(buf, sizeof(buf), "%s%d", PITCH_NAMES[pc], kWhites[i].octave);
            ImVec2 tsz = ImGui::CalcTextSize(buf);
            dl->AddText(ImVec2(x0 + (wkW - tsz.x) * 0.5f, origin.y + wkH - 20),
                        IM_COL32(70, 70, 70, 255), buf);
        }
        for (int i = 0; i < kNumBlacks; ++i) {
            float cx = origin.x + (kBlacks[i].leftWhiteIdx + 1) * wkW;
            float x0 = cx - bkW * 0.5f;
            int pc = kBlacks[i].pc;
            bool match = isActivePc(pc);
            bool pressed = isHeld((kBlacks[i].octave + 1) * 12 + pc);

            ImU32 fill = pressed ? IM_COL32(80, 80, 95, 255)
                       : match   ? IM_COL32(200, 160, 80, 255)
                                 : IM_COL32(22, 22, 26, 255);
            dl->AddRectFilled(ImVec2(x0, origin.y + 2), ImVec2(x0 + bkW, origin.y + bkH), fill, 3.0f);
            dl->AddRect(ImVec2(x0, origin.y + 2), ImVec2(x0 + bkW, origin.y + bkH),
                        IM_COL32(8, 8, 8, 255), 3.0f, 0, 1.0f);

            char buf[8];
            std::snprintf(buf, sizeof(buf), "%s%d", PITCH_NAMES[pc], kBlacks[i].octave);
            ImVec2 tsz = ImGui::CalcTextSize(buf);
            dl->AddText(ImVec2(x0 + (bkW - tsz.x) * 0.5f, origin.y + bkH - 16),
                        IM_COL32(220, 220, 220, 255), buf);
        }

        if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            ImVec2 mp = ImGui::GetIO().MousePos;
            int clickedPitch = -1;
            for (int i = 0; i < kNumBlacks; ++i) {
                float cx = origin.x + (kBlacks[i].leftWhiteIdx + 1) * wkW;
                float x0 = cx - bkW * 0.5f;
                if (mp.x >= x0 && mp.x <= x0 + bkW && mp.y >= origin.y + 2 && mp.y <= origin.y + bkH) {
                    clickedPitch = (kBlacks[i].octave + 1) * 12 + kBlacks[i].pc;
                    break;
                }
            }
            if (clickedPitch < 0) {
                for (int i = 0; i < kNumWhites; ++i) {
                    float x0 = origin.x + i * wkW;
                    if (mp.x >= x0 && mp.x <= x0 + wkW) {
                        clickedPitch = (kWhites[i].octave + 1) * 12 + kWhites[i].pc;
                        break;
                    }
                }
            }
            if (clickedPitch >= 0) {
                if (m_pressedPitch >= 0) sendNote(m_pressedPitch, false);
                m_pressedPitch = clickedPitch;
                pluckGuitar(clickedPitch);
                sendNote(clickedPitch, true);     // held until the mouse button is released
                judgeUserNote(clickedPitch);
            }
        }
        if (m_pressedPitch >= 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            sendNote(m_pressedPitch, false);
            m_pressedPitch = -1;
        }
    }

    // ── Sequence builder ────────────────────────────────────────────
    void buildSequence() {
        stopGuide();
        m_sequence.clear();
        m_guitarSequence.clear();

        // Voicings keep their intervals from the root (a 9th stays above the octave);
        // anything past the drawn 2 octaves is folded back in by octave.
        if (m_loadPart == LoadPart::Chord && m_chordIdx >= 0 && m_chordIdx < (int)m_chords.size()) {
            auto& c = m_chords[m_chordIdx];
            for (int iv : parseIntervalsJson(c.intervals))
                m_sequence.push_back({ foldToKeyboard(kLowPitch + c.root_pc + iv), 0.0, 2.0, 0, true });
        }
        else if (m_loadPart == LoadPart::Scale && m_scaleIdx >= 0 && m_scaleIdx < (int)m_scales.size()) {
            auto& s = m_scales[m_scaleIdx];
            auto ivs = parseIntervalsJson(s.intervals);
            for (size_t i = 0; i < ivs.size(); ++i)
                m_sequence.push_back({ foldToKeyboard(kLowPitch + s.root_pc + ivs[i]), (double)i, 0.9, 0, true });
            // ...and the octave on top, so the scale resolves
            m_sequence.push_back({ foldToKeyboard(kLowPitch + s.root_pc + 12), (double)ivs.size(), 0.9, 0, true });
        }
        else if (m_loadPart == LoadPart::Progression && m_progIdx >= 0) {
            auto& p = m_progressions[m_progIdx];
            auto romans = parseStringArrayJson(p.romans);
            double beat = 0.0;
            for (auto& r : romans) {
                RomanResolved rr;
                if (m_owner->m_db->resolveRoman(m_progScaleType, r, rr)) {
                    for (int iv : parseIntervalsJson(rr.chord_intervals))
                        m_sequence.push_back({ foldToKeyboard(kLowPitch + m_progRootPc + iv), beat, 1.8, 0, true });
                }
                beat += 2.0;   // one chord per 2 beats
            }
        }
        std::sort(m_sequence.begin(), m_sequence.end(),
                  [](const Falling& a, const Falling& b) { return a.beat < b.beat || (a.beat == b.beat && a.pitch < b.pitch); });
        m_hits = m_misses = 0;
        buildGuitarSequence();
        m_playhead = 0.0;
    }

    // Finger the sequence on the guitar for the current tuning: notes that sound
    // together go on DIFFERENT strings (low notes on low strings), staying near
    // one hand position; the guitar may play an octave higher than the piano
    // (guitar is written an octave up), so try the written pitch and +12.
    void buildGuitarSequence() {
        m_guitarSequence.clear();
        size_t i = 0;
        while (i < m_sequence.size()) {
            size_t j = i;
            while (j < m_sequence.size() && m_sequence[j].beat == m_sequence[i].beat) ++j;
            bool used[6] = {};
            int anchor = -1;   // fret of the first placed note: keeps the shape compact
            for (size_t k = i; k < j; ++k) {
                const auto& n = m_sequence[k];
                int bestS = -1, bestF = 0, bestCost = 1 << 30;
                for (int oct : { 0, 12 }) {
                    for (int st = 0; st < 6; ++st) {
                        if (used[st]) continue;
                        int f = n.pitch + oct - m_openPitches[st];
                        if (f < 0 || f > 15) continue;          // stay in the playable lower neck
                        int cost = (anchor < 0 ? f : std::abs(f - anchor) * 4) + oct;
                        if (cost < bestCost) { bestCost = cost; bestS = st; bestF = f; }
                    }
                }
                if (bestS < 0) continue;
                used[bestS] = true;
                if (anchor < 0 && bestF > 0) anchor = bestF;
                m_guitarSequence.push_back({ n.pitch, n.beat, n.length, bestS, bestF });
            }
            i = j;
        }
    }
};

// ─────────────────────────────────────────────────────────────────────────
TheoryPracticeGame::TheoryPracticeGame() = default;
TheoryPracticeGame::~TheoryPracticeGame() { shutdown(); }

bool TheoryPracticeGame::init(const std::map<std::string, std::string>& params) {
    m_db = std::make_unique<TheoryDatabase>();
    auto it = params.find("theory_db");
    std::string path = (it != params.end()) ? it->second : "";
    if (path.empty()) {
        path = "theory_practice.db";
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) path = moduleDir() + "\\theory_practice.db";
        else std::fclose(f);
    }
    if (!m_db->open(path)) std::cerr << "[TheoryPractice] could not open DB at: " << path << std::endl;
    else std::cout << "[TheoryPractice] opened DB: " << path << std::endl;
    return true;
}

void TheoryPracticeGame::shutdown() { destroyScreen(); }
void TheoryPracticeGame::setNoteSink(NoteSink sink) {
    std::cout << "[TheoryPractice] setNoteSink called — sink " << (sink ? "VALID" : "EMPTY") << std::endl;
    m_noteSink = std::move(sink);
}
void TheoryPracticeGame::setActiveEngine(IMusicEngine* engine) {
    std::cout << "[TheoryPractice] setActiveEngine: " << (void*)engine << std::endl;
    m_engine = engine;
}
void TheoryPracticeGame::setGraphicsInfo(IGraphicsInfo* gi) {
    m_graphicsInfo = gi;
    m_lastGraphicsSeq = gi ? gi->lastSeq() : 0;
}
void TheoryPracticeGame::tick() {
    if (!m_graphicsInfo) return;
    const auto* blob = m_graphicsInfo->readSince(m_lastGraphicsSeq);
    if (!blob || !blob->data || blob->totalBytes == 0) return;
    const uint8_t* p = static_cast<const uint8_t*>(blob->data);
    const uint8_t* end = p + blob->totalBytes;
    while (p + 20 <= end) {
        uint64_t seq; uint64_t tsUs; uint32_t bytes;
        std::memcpy(&seq, p, 8); p += 8;
        std::memcpy(&tsUs, p, 8); p += 8;
        std::memcpy(&bytes, p, 4); p += 4;
        if (p + bytes > end) break;
        if (bytes == sizeof(NoteEventPayload)) {
            NoteEventPayload note{};
            std::memcpy(&note, p, sizeof(note));
            char nameBuf[sizeof(note.name) + 1] = {};
            std::memcpy(nameBuf, note.name, sizeof(note.name));
            std::lock_guard<std::mutex> lk(m_externalMutex);
            m_externalQueue.push_back({ std::string(nameBuf), note.isOn != 0 });
        }
        p += bytes;
        (void)seq; (void)tsUs;
    }
    m_lastGraphicsSeq = blob->newestSeq;
}
bool TheoryPracticeGame::isUIVisible() const { return m_panel && m_panel->isAlive(); }

bool TheoryPracticeGame::createScreen() {
    if (!m_panel) m_panel = std::make_unique<Panel>(this);
    m_panel->start("Theory Practice", 1280, 820);
    return true;
}
void TheoryPracticeGame::destroyScreen() {
    if (!m_panel) return;
    m_panel->stop();          // joins the screen thread
    m_panel->silenceAll();    // release any note still held by the mouse or the practice guide
}