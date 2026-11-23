#include "GuitarFretboardInputHandler.h"
#include "Win32Panel.h"
#include <nlohmann/json.hpp>
#include <iostream>
#include <cctype>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <fstream>

using json = nlohmann::json;
using std::max;

// ── Physical-model fretboard window. Each string is a card with four rotary
//    knobs (length / diameter / density / tension) that TUNE it via the string
//    equation and show the resulting note live; a FretPos knob + "ADD FRET"
//    places frets by fractional position; clicking a fret removes it. Add/remove
//    whole strings from the top bar. Held strings/frets highlight while played. ─
class GuitarFretPanel : public Win32Panel {
public:
    explicit GuitarFretPanel(GuitarFretboardInputHandler* h) : m_h(h) {}
protected:


    void onClose()  {   // Win32Panel does not have a virtual onClose, but we can override it as a normal method
        if (m_h) m_h->onScreenClosed();
    }

    bool inR(int x, int y, int w, int h) {
        int mx = m_mx.load(), my = m_my.load();
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    void onPaint(HDC dc, int W, int H) override {
        const bool down    = m_lDown.load();
        const bool clicked = down && !m_prev;      // rising edge = a fresh click
        m_prev = down;
        const bool rdown    = m_rDown.load();
        const bool rclicked = rdown && !m_rPrev;   // right-click edge (rebind keys)
        m_rPrev = rdown;

        // ── title bar + ADD STRING ────────────────────────────────────────────
        fillRect(dc, 8, 8, W - 8, 34, RGB(12, 18, 40));
        frameRect(dc, 8, 8, W - 8, 34, RGB(0, 80, 160));
        text(dc, 16, 12, "GUITAR PHYSICAL MODEL  —  tune by length / width / density / tension",
             RGB(0, 210, 255), 14, FW_BOLD);

        // ── "cumulative hit" toggle (strings only) ───────────────────────────
        bool cum = m_h->cumulative();
        int tgx = W - 366, tgy = 10, tgw = 190, tgh = 20;
        bool tgHot = inR(tgx, tgy, tgw, tgh);
        fillRect(dc, tgx, tgy, tgx + tgw, tgy + tgh, cum ? RGB(90, 60, 10) : RGB(24, 30, 54));
        frameRect(dc, tgx, tgy, tgx + tgw, tgy + tgh, cum ? RGB(240, 180, 40) : RGB(0, 110, 180));
        char tb[48]; sprintf_s(tb, "CUMULATIVE HIT: %s", cum ? "ON" : "OFF");
        text(dc, tgx + 10, tgy + 3, tb, cum ? RGB(255, 225, 150) : RGB(150, 180, 220), 12, FW_BOLD);
        if (clicked && tgHot) { m_h->setCumulative(!cum); return; }

        int asx = W - 168, asy = 10, asw = 150, ash = 20;
        bool asHot = inR(asx, asy, asw, ash);
        fillRect(dc, asx, asy, asx + asw, asy + ash, asHot ? RGB(0, 120, 62) : RGB(20, 60, 36));
        frameRect(dc, asx, asy, asx + asw, asy + ash, RGB(0, 180, 90));
        text(dc, asx + 12, asy + 3, "+  ADD STRING", RGB(185, 255, 212), 13, FW_BOLD);
        if (clicked && asHot) { m_h->addString(); return; }

        auto rows = m_h->snapshot();
        if (m_addPos.size() < rows.size()) m_addPos.resize(rows.size(), 0.25f);

        const int CH = 190;
        for (int i = 0; i < (int)rows.size(); ++i) {
            auto& s = rows[i];
            int cy0 = 44 + i * CH;
            if (cy0 > H) break;                    // clip to window (resize to see more)

            fillRect(dc, 8, cy0, W - 8, cy0 + CH - 8, RGB(13, 18, 34));
            frameRect(dc, 8, cy0, W - 8, cy0 + CH - 8, s.engaged ? RGB(0, 150, 95) : RGB(0, 70, 130));

            // ── vertical NUT (open string) on the LEFT of the whole box ──────
            //    Shows the string's note + engage key like a real guitar nut;
            //    right-click it to rebind the engage key.
            int nx = 14, nw = 74, ntop = cy0 + 8, nbot = cy0 + CH - 14;
            bool listenStr = (m_h->bindStr() == i);
            COLORREF nutBg = listenStr ? RGB(74, 62, 20)
                             : (s.engaged ? RGB(0, 150, 95) : RGB(26, 34, 58));
            fillRect(dc, nx, ntop, nx + nw, nbot, nutBg);
            frameRect(dc, nx, ntop, nx + nw, nbot, RGB(0, 140, 200));
            text(dc, nx + 12, ntop + 8,  "OPEN", RGB(150, 180, 215), 11, FW_BOLD);
            text(dc, nx + 8,  ntop + 26, s.openNote, RGB(120, 235, 255), 18, FW_BOLD);
            char nk[24]; sprintf_s(nk, "[%s]", s.engageKey.c_str());
            text(dc, nx + 8,  ntop + 58, nk, s.engaged ? RGB(120, 255, 170) : RGB(205, 224, 248), 14, FW_BOLD);
            if (listenStr) text(dc, nx + 8, nbot - 22, "press key...", RGB(255, 230, 150), 11, FW_BOLD);
            else { text(dc, nx + 8, nbot - 32, "right-click", RGB(110, 140, 175), 10);
                   text(dc, nx + 8, nbot - 18, "to set key", RGB(110, 140, 175), 10); }
            if (rclicked && inR(nx, ntop, nw, nbot - ntop)) m_h->beginBindString(i);

            const int cL = nx + nw + 10;   // content column, right of the nut

            // header + remove
            char hb[48]; sprintf_s(hb, "STRING %d", i + 1);
            text(dc, cL, cy0 + 6, hb, s.engaged ? RGB(0, 230, 150) : RGB(200, 220, 245), 14, FW_BOLD);
            int rx = W - 40, ry = cy0 + 6;
            bool rHot = inR(rx, ry, 26, 22);
            fillRect(dc, rx, ry, rx + 26, ry + 22, rHot ? RGB(120, 30, 30) : RGB(48, 20, 20));
            frameRect(dc, rx, ry, rx + 26, ry + 22, RGB(160, 60, 60));
            text(dc, rx + 8, ry + 4, "X", RGB(240, 170, 170), 13, FW_BOLD);
            if (clicked && rHot) { m_h->removeString(i); return; }   // indices shift → bail

            // ── four physical knobs → setStringPhysical ──────────────────────
            int ky = cy0 + 74;
            float L = (float)s.L, dia = (float)s.diamMM, den = (float)s.density, ten = (float)s.tension;
            bool ch = false;
            ch |= knob(dc, cL + 34,  ky, 22, "Len m",  L,   0.20f,  1.20f,   i * 10 + 0);
            ch |= knob(dc, cL + 118, ky, 22, "Dia mm", dia, 0.20f,  2.00f,   i * 10 + 1);
            ch |= knob(dc, cL + 202, ky, 22, "Dens",   den, 1000.f, 20000.f, i * 10 + 2);
            ch |= knob(dc, cL + 286, ky, 22, "Ten N",  ten, 5.0f,   1000.f,  i * 10 + 3);
            if (ch) m_h->setStringPhysical(i, L, dia, den, ten);

            // live open note from the CURRENT knob values (note name + cents)
            double f0 = GuitarFretboardInputHandler::stringFreq(L, dia, den, ten);
            double midi = (f0 > 0) ? 69.0 + 12.0 * std::log2(f0 / 440.0) : 0.0;
            int    mm = (int)std::lround(midi);
            int    cents = (int)std::lround((midi - mm) * 100.0);
            int noX = cL + 340;
            text(dc, noX, cy0 + 26, "OPEN STRING", RGB(120, 150, 190), 12);
            text(dc, noX, cy0 + 42, GuitarFretboardInputHandler::nearestNoteName(f0),
                 RGB(120, 235, 255), 20, FW_BOLD);
            char fh[64]; sprintf_s(fh, "%.1f Hz  %+d cents", f0, cents);
            text(dc, noX, cy0 + 72, fh, RGB(150, 180, 215), 12);

            // ── fret placement: pos knob + preview + ADD FRET ────────────────
            float& pos = m_addPos[(size_t)i];
            int fpX = cL + 500;
            knob(dc, fpX, ky, 22, "FretPos", pos, 0.01f, 0.96f, i * 10 + 4);
            double ff = (pos < 0.999) ? f0 / (1.0 - pos) : f0;   // f = f0·L/(L−x)
            text(dc, fpX + 44, cy0 + 28, "FRET @ pos", RGB(120, 150, 190), 12);
            text(dc, fpX + 44, cy0 + 44, GuitarFretboardInputHandler::freqToNoteName(ff),
                 RGB(180, 255, 180), 15, FW_BOLD);
            int afx = fpX + 44, afy = cy0 + 68, afw = 104, afh = 22;
            bool afHot = inR(afx, afy, afw, afh);
            fillRect(dc, afx, afy, afx + afw, afy + afh, afHot ? RGB(0, 110, 70) : RGB(20, 55, 40));
            frameRect(dc, afx, afy, afx + afw, afy + afh, RGB(0, 170, 100));
            text(dc, afx + 10, afy + 4, "+ ADD FRET", RGB(190, 255, 215), 12, FW_BOLD);
            if (clicked && afHot) m_h->addFret(i, pos);

            // ── frets, sorted nut→bridge.  L-click = remove,  R-click = set key ─
            text(dc, cL, cy0 + 108, "frets (sorted nut->bridge)   L-click = remove,   R-click = set key",
                 RGB(90, 120, 160), 11);
            int fyy = cy0 + 126, chh = 40, cw = 92, fx = cL;
            for (int fi = 0; fi < (int)s.frets.size(); ++fi) {
                auto& fr = s.frets[fi];
                if (fx + cw > W - 12) break;
                bool fHot    = inR(fx, fyy, cw, chh);
                bool fListen = (m_h->bindFretStr() == i && m_h->bindFretIdx() == fi);
                COLORREF bg = fListen ? RGB(74, 62, 20)
                              : (fr.held ? RGB(0, 155, 100) : (fHot ? RGB(60, 40, 66) : RGB(18, 26, 48)));
                fillRect(dc, fx, fyy, fx + cw, fyy + chh, bg);
                frameRect(dc, fx, fyy, fx + cw, fyy + chh, RGB(0, 80, 140));
                char cb[48];
                if (fListen) sprintf_s(cb, "press key...");
                else         sprintf_s(cb, "[%s] %s", fr.key.c_str(), fr.note.c_str());
                text(dc, fx + 4, fyy + 3, cb, fListen ? RGB(255, 230, 150) : RGB(210, 225, 245), 12, FW_BOLD);
                char pb[40]; sprintf_s(pb, "pos %.0f%%  +%.1f st", fr.pos * 100.0, fr.semitone);
                text(dc, fx + 4, fyy + 20, pb, RGB(120, 150, 185), 11);
                if (clicked  && fHot) { m_h->removeFret(i, fi); return; }
                if (rclicked && fHot) m_h->beginBindFret(i, fi);
                fx += cw + 4;
            }
        }
        text(dc, 12, H - 20,
             "hold a string key = pluck  |  fret keys raise pitch (highest wins)  |  turn knobs to tune  |  right-click a nut/fret to set its key",
             RGB(70, 90, 130), 12);
    }
private:
    GuitarFretboardInputHandler* m_h;
    bool               m_prev  = false;
    bool               m_rPrev = false;   // right-click edge state
    std::vector<float> m_addPos;   // per-string pending fret position for ADD FRET
};

static GuitarFretboardInputHandler* g_activeGuitarHandler = nullptr;

// ── VK lookup (own copy — matches the convention in NativeKeyboardInputHandler) ─
static const std::unordered_map<std::string, int> kStringToVk = {
    {"A",0x41},{"B",0x42},{"C",0x43},{"D",0x44},{"E",0x45},{"F",0x46},{"G",0x47},
    {"H",0x48},{"I",0x49},{"J",0x4A},{"K",0x4B},{"L",0x4C},{"M",0x4D},{"N",0x4E},
    {"O",0x4F},{"P",0x50},{"Q",0x51},{"R",0x52},{"S",0x53},{"T",0x54},{"U",0x55},
    {"V",0x56},{"W",0x57},{"X",0x58},{"Y",0x59},{"Z",0x5A},
    {"0",0x30},{"1",0x31},{"2",0x32},{"3",0x33},{"4",0x34},{"5",0x35},{"6",0x36},
    {"7",0x37},{"8",0x38},{"9",0x39},
    {"Tab",VK_TAB},{"CapsLock",VK_CAPITAL},{"Shift",VK_SHIFT},{"LeftShift",VK_LSHIFT},
    {"RightShift",VK_RSHIFT},{"Ctrl",VK_CONTROL},{"LeftCtrl",VK_LCONTROL},
    {"RightCtrl",VK_RCONTROL},{"Alt",VK_MENU},{"Enter",VK_RETURN},{"Backspace",VK_BACK},
    {"Space",VK_SPACE},{",",VK_OEM_COMMA},{".",VK_OEM_PERIOD},{"/",VK_OEM_2},
    {";",VK_OEM_1},{"'",VK_OEM_7},{"[",VK_OEM_4},{"]",VK_OEM_6},{"-",VK_OEM_MINUS},
    {"=",VK_OEM_PLUS},{"\\",VK_OEM_5},{"`",VK_OEM_3},
};

int GuitarFretboardInputHandler::vkFromKeyName(const std::string& name) {
    auto it = kStringToVk.find(name);
    return (it != kStringToVk.end()) ? it->second : -1;
}

// reverse: VK code → readable key name (for display after a rebind)
static std::string vkToKeyName(int vk) {
    for (auto& kv : kStringToVk) if (kv.second == vk) return kv.first;
    if (vk >= 'A' && vk <= 'Z') return std::string(1, (char)vk);
    if (vk >= '0' && vk <= '9') return std::string(1, (char)vk);
    char b[16]; sprintf_s(b, "VK%d", vk); return b;
}

double GuitarFretboardInputHandler::noteNameToFreq(const std::string& name) {
    if (name.empty()) return 110.0;
    char p = (char)std::toupper((unsigned char)name[0]);
    int pc = 0;
    switch (p) {
        case 'C': pc=0; break; case 'D': pc=2; break; case 'E': pc=4; break;
        case 'F': pc=5; break; case 'G': pc=7; break; case 'A': pc=9; break;
        case 'B': pc=11; break; default: return 110.0;
    }
    size_t idx = 1;
    if (name.size() > idx && name[idx] == '#') { ++pc; ++idx; }
    else if (name.size() > idx && name[idx] == 'b') { --pc; ++idx; }
    int oct = 4;
    try { if (idx < name.size()) oct = std::stoi(name.substr(idx)); } catch (...) {}
    int midi = (oct + 1) * 12 + pc;
    return 440.0 * std::pow(2.0, (midi - 69) / 12.0);
}

// ─── Candidate keys the panel auto-assigns when you add strings / frets ──────
//    Strings grab the number row + modifiers; frets grab the letter rows. The
//    two pools are disjoint, and nextFree*() skips any key already in use.
static const std::vector<std::pair<std::string,int>> kEngagePool = {
    // easy, non-modifier keys FIRST so an added string is instantly playable
    {"1",0x31},{"2",0x32},{"3",0x33},{"4",0x34},{"5",0x35},{"6",0x36},
    {"7",0x37},{"8",0x38},{"9",0x39},{"0",0x30},{"`",VK_OEM_3},
    {"Tab",VK_TAB},{"CapsLock",VK_CAPITAL},{"LeftShift",VK_LSHIFT},{"LeftCtrl",VK_LCONTROL},
};
static const std::vector<std::pair<std::string,int>> kFretPool = {
    {"Q",0x51},{"W",0x57},{"E",0x45},{"R",0x52},{"T",0x54},{"Y",0x59},{"U",0x55},{"I",0x49},
    {"O",0x4F},{"P",0x50},{"A",0x41},{"S",0x53},{"D",0x44},{"F",0x46},{"G",0x47},{"H",0x48},
    {"J",0x4A},{"K",0x4B},{"L",0x4C},{"Z",0x5A},{"X",0x58},{"C",0x43},{"V",0x56},{"B",0x42},
    {"N",0x4E},{"M",0x4D},
};

// ─── String physics ─────────────────────────────────────────────────────────
// Ideal flexible string clamped at both ends. The fundamental is
//     f0 = (1 / 2L) · sqrt(T / μ),
// where μ is the linear mass density (mass per unit length). For a solid
// cylindrical string of diameter d and material density ρ,
//     μ = ρ · A = ρ · π · (d/2)².
// So pitch falls with length and diameter, and rises with tension; density
// tunes it the same way diameter² does (heavier wire = lower note).
double GuitarFretboardInputHandler::stringFreq(double L, double diamMM,
                                               double density, double T) {
    const double PI = 3.14159265358979323846;
    double r  = (diamMM * 1e-3) * 0.5;   // radius, metres
    double A  = PI * r * r;              // cross-section, m²
    double mu = density * A;             // linear mass density, kg/m
    if (mu <= 1e-12 || L <= 1e-6 || T <= 0.0) return 0.0;
    return (1.0 / (2.0 * L)) * std::sqrt(T / mu);
}

// Invert the equation: hold L, d, ρ and solve for the tension that puts the
// open string exactly on `targetHz`:  T = μ · (2 L f)².  This anchors a string
// to a musical note, after which length/width/density knobs detune it from there.
void GuitarFretboardInputHandler::anchorTension(StringDef& s, double targetHz) {
    const double PI = 3.14159265358979323846;
    double r  = (s.diamMM * 1e-3) * 0.5;
    double A  = PI * r * r;
    double mu = s.density * A;
    double w  = 2.0 * s.L * targetHz;
    s.tension = mu * w * w;
    s.openFreq = targetHz;
    s.openNote = nearestNoteName(targetHz);
}

std::string GuitarFretboardInputHandler::freqToNoteName(double hz) {
    if (hz <= 0.0) return "--";
    double midi  = 69.0 + 12.0 * std::log2(hz / 440.0);
    int    m     = (int)std::lround(midi);
    int    cents = (int)std::lround((midi - m) * 100.0);
    static const char* nn[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    int pc  = ((m % 12) + 12) % 12;
    int oct = m / 12 - 1;
    char buf[40]; sprintf_s(buf, "%s%d %+d c", nn[pc], oct, cents);
    return buf;
}

std::string GuitarFretboardInputHandler::nearestNoteName(double hz) {
    if (hz <= 0.0) return "A2";
    int m = (int)std::lround(69.0 + 12.0 * std::log2(hz / 440.0));
    static const char* nn[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    return std::string(nn[((m % 12) + 12) % 12]) + std::to_string(m / 12 - 1);
}

std::pair<std::string,int> GuitarFretboardInputHandler::nextFreeEngage() const {
    for (auto& kv : kEngagePool)
        if (!engageVkToString.count(kv.second) && !fretVkToString.count(kv.second)) return kv;
    return {"--", -1};
}
std::pair<std::string,int> GuitarFretboardInputHandler::nextFreeFret() const {
    for (auto& kv : kFretPool)
        if (!engageVkToString.count(kv.second) && !fretVkToString.count(kv.second)) return kv;
    return {"--", -1};
}

void GuitarFretboardInputHandler::rebuildKeyMaps() {
    engageVkToString.clear(); fretVkToString.clear();
    for (int i = 0; i < (int)strings.size(); ++i) {
        if (strings[(size_t)i].engageVk >= 0) engageVkToString[strings[(size_t)i].engageVk] = i;
        for (auto& f : strings[(size_t)i].fretList)
            if (f.vk >= 0) fretVkToString[f.vk] = i;
    }
}

// ─── Helper: Update the highest fret cache ──────────────────────────────────
void GuitarFretboardInputHandler::updateHighestFret(StringDef& s) {
    s.highestFretVk = -1;
    double highestSemi = -1.0;
    for (int vk : s.heldFretVks) {
        auto it = s.fretVkToSemitone.find(vk);
        if (it != s.fretVkToSemitone.end() && it->second > highestSemi) {
            highestSemi = it->second;
            s.highestFretVk = vk;
        }
    }
}

// highest-held fret (largest semitone offset) wins; 0 = open string
double GuitarFretboardInputHandler::currentFreq(const StringDef& s) const {
    double maxSemi = 0.0;
    for (int vk : s.heldFretVks) {
        auto it = s.fretVkToSemitone.find(vk);
        if (it != s.fretVkToSemitone.end()) maxSemi = max(maxSemi, it->second);
    }
    return s.openFreq * std::pow(2.0, maxSemi / 12.0);
}

// ─── noteNameFromSemitone (now public) ──────────────────────────────────────
std::string GuitarFretboardInputHandler::noteNameFromSemitone(const std::string& openNote, double semi) {
    if (openNote.empty()) return "?";
    char p = (char)std::toupper(openNote[0]);
    int pc = 0;
    switch (p) {
        case 'C': pc = 0; break; case 'D': pc = 2; break; case 'E': pc = 4; break;
        case 'F': pc = 5; break; case 'G': pc = 7; break; case 'A': pc = 9; break;
        case 'B': pc = 11; break;
        default: return "?";
    }
    size_t idx = 1;
    int acc = 0; // -1 for flat, +1 for sharp
    if (idx < openNote.size() && openNote[idx] == '#') { acc = 1; ++idx; }
    else if (idx < openNote.size() && openNote[idx] == 'b') { acc = -1; ++idx; }
    int oct = 4;
    try { if (idx < openNote.size()) oct = std::stoi(openNote.substr(idx)); } catch (...) {}
    int midi = (oct + 1) * 12 + pc + acc;
    // Add semitone offset (round to nearest int)
    int newMidi = midi + (int)std::lround(semi);
    // Convert back to note name
    static const char* noteNames[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    int newPc = newMidi % 12;
    int newOct = newMidi / 12 - 1;
    if (newOct < 0) newOct = 0;
    return std::string(noteNames[newPc]) + std::to_string(newOct);
}

void GuitarFretboardInputHandler::buildLayout(const std::map<std::string, std::string>& params) {
    auto get = [&](const std::string& k, const std::string& d) {
        auto it = params.find(k); return (it != params.end()) ? it->second : d;
    };

    strings.clear(); engageVkToString.clear(); fretVkToString.clear();

    if (int vk = vkFromKeyName(get("pinch_key", "Space")); vk > 0) m_pinchVk = vk;
    try { m_pinchHarmonic = std::clamp(std::stoi(get("pinch_harmonic", "0")), 0, 16); } catch (...) {}
    try { m_pickSpot = std::clamp(std::stof(get("pick_spot", "0")), 0.0f, 0.5f); } catch (...) {}

    // tuning: { "Tab":"E2", "CapsLock":"A2", ... } — defines strings + open pitches
    std::unordered_map<std::string, int> stringIdxByKey;
    try {
        auto tuning = json::parse(get("tuning", "{}"));
        for (auto it = tuning.begin(); it != tuning.end(); ++it) {
            int vk = vkFromKeyName(it.key());
            if (vk < 0) { std::cerr << "[GuitarInput] unknown string key '" << it.key() << "'\n"; continue; }
            StringDef sd;
            sd.engageVk  = vk;
            sd.openNote  = it.value().get<std::string>();
            sd.engageKey = it.key();
            sd.L = 0.648; sd.diamMM = 0.90; sd.density = 7850.0;
            anchorTension(sd, noteNameToFreq(sd.openNote));  // solve T so f0 == the tuning
            sd.highestFretVk = -1;
            int idx = (int)strings.size();
            stringIdxByKey[it.key()] = idx;
            engageVkToString[vk] = idx;
            strings.push_back(std::move(sd));
        }
    } catch (const std::exception& e) {
        std::cerr << "[GuitarInput] bad 'tuning': " << e.what() << "\n";
    }

    // fret_rows: { "Tab":["Q","W",...] } — ordered fret keys per string.
    // Default semitone offset = position in the row (1,2,3,...) = chromatic guitar.
    // Optional 'fret_offsets' overrides with arbitrary (incl. microtonal) offsets.
    json offsetsJson;
    bool haveOffsets = false;
    try { offsetsJson = json::parse(get("fret_offsets", "{}")); haveOffsets = offsetsJson.is_object(); }
    catch (...) { haveOffsets = false; }

    try {
        auto rows = json::parse(get("fret_rows", "{}"));
        for (auto it = rows.begin(); it != rows.end(); ++it) {
            auto sit = stringIdxByKey.find(it.key());
            if (sit == stringIdxByKey.end()) {
                std::cerr << "[GuitarInput] fret_rows references unknown string '" << it.key() << "'\n";
                continue;
            }
            int idx = sit->second;
            StringDef& sd = strings[(size_t)idx];
            int fretNo = 1;
            for (const auto& keyName : it.value()) {
                int vk = vkFromKeyName(keyName.get<std::string>());
                if (vk >= 0) {
                    double semi = (double)fretNo;   // chromatic default
                    if (haveOffsets && offsetsJson.contains(it.key())) {
                        const auto& arr = offsetsJson[it.key()];
                        if (arr.is_array() && (size_t)(fretNo - 1) < arr.size())
                            semi = arr[fretNo - 1].get<double>();
                    }
                    sd.fretVkToSemitone[vk] = semi;
                    FretDef fd; fd.vk = vk; fd.keyName = keyName.get<std::string>();
                    fd.semitone = semi; fd.pos = 1.0 - std::pow(2.0, -semi / 12.0);
                    sd.fretList.push_back(fd);
                    fretVkToString[vk] = idx;
                }
                ++fretNo;
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "[GuitarInput] bad 'fret_rows': " << e.what() << "\n";
    }

    // Highest string on top, whatever order the config's keys were read in.
    std::stable_sort(strings.begin(), strings.end(), [](const StringDef& a, const StringDef& b) { return a.openFreq > b.openFreq; });
    rebuildKeyMaps();
    std::cout << "[GuitarInput] " << strings.size() << " string(s) configured\n";
    if (loadLayout()) std::cout << "[GuitarInput] your saved key layout loaded\n";
}

// freq is computed by the caller WHILE holding m_stateMutex, so these emitters
// never touch `strings` — they run after the lock is released (the eventCallback
// re-enters the engine, which we must not do under our own lock).
// The list runs top to bottom, highest first; the engine counts from the lowest string.
int GuitarFretboardInputHandler::engineString(int idx) const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    return (int)strings.size() - 1 - idx;
}

void GuitarFretboardInputHandler::emitPluck(int idx, bool down, float freq, float openHz) {
    if (!eventCallback) return;
    guitar::PlayEvent ev;
    ev.kind   = guitar::PlayEvent::Kind::Pluck;
    ev.string = engineString(idx);
    ev.isDown = down;
    ev.value  = down ? freq : 0.0f;
    ev.openHz = openHz;
    ev.pickSpot = m_pickSpot;
    ev.pinch    = down && m_pinchHeld.load();
    ev.harmonic = m_pinchHarmonic;
    eventCallback("gtr", down, std::nullopt, std::any(ev));
}

void GuitarFretboardInputHandler::emitRetune(int idx, float freq) {
    if (!eventCallback) return;
    guitar::PlayEvent ev;
    ev.kind   = guitar::PlayEvent::Kind::Retune;
    ev.string = engineString(idx);
    ev.isDown = true;   // routes through noteOn path; engine reads kind=Retune
    ev.value  = freq;
    eventCallback("gtr", true, std::nullopt, std::any(ev));
}

// ─── FIXED: PHYSICALLY CORRECT FRETTING LOGIC ──────────────────────────────
void GuitarFretboardInputHandler::handleKeyEvent(int vk, bool isDown) {
    // Live mode: the fixed guitar layout takes every key it knows (unless a key is being bound).
    if (m_live.load() && m_bindStr.load() < 0 && m_bindFretStr.load() < 0 && m_livePlay.key(vk, isDown)) return;
    // ── pending rebind (right-clicked a string nut or a fret in the panel)? ──
    // Capture THIS key for the armed target instead of playing it.
    if (isDown && (m_bindStr.load() >= 0 || m_bindFretStr.load() >= 0)) {
        int bs = m_bindStr.load(), bfs = m_bindFretStr.load(), bfi = m_bindFretIdx.load();
        m_bindStr.store(-1); m_bindFretStr.store(-1); m_bindFretIdx.store(-1);
        if (vk == VK_ESCAPE) return;            // changed your mind
        if (bs >= 0) assignKey(bs, -1, vk); else assignKey(bfs, bfi, vk);
        return;                                 // consumed for binding — don't play
    }

    // The pinch key is a modifier: it only colours the next pluck.
    if (vk == m_pinchVk) { m_pinchHeld.store(isDown); return; }

    // Resolve + mutate state under the lock (the panel can add/remove strings and
    // frets concurrently, so the vk→string maps must be read while locked). We
    // only record WHAT to emit; the actual eventCallback runs after unlocking.
    int   pluckIdx  = -1; bool pluckDown = false; float pluckFreq  = 0.0f; float pluckOpen = 0.0f;
    int   retuneIdx = -1;                          float retuneFreq = 0.0f;
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        auto eit = engageVkToString.find(vk);
        if (eit != engageVkToString.end()) {
            int idx = eit->second;
            strings[(size_t)idx].engaged = isDown;
            pluckIdx  = idx;
            pluckDown = isDown;
            pluckFreq = isDown ? (float)currentFreq(strings[(size_t)idx]) : 0.0f;
            pluckOpen = (float)strings[(size_t)idx].openFreq;
        } else {
            auto fit = fretVkToString.find(vk);
            if (fit != fretVkToString.end()) {
                int idx = fit->second;
                StringDef& sd = strings[(size_t)idx];
                if (isDown) {
                    // ─── HAMMER-ON / FRET PRESS: retune only if the top fret moved
                    sd.heldFretVks.insert(vk);
                    int oldHighest = sd.highestFretVk;
                    updateHighestFret(sd);
                    if (sd.highestFretVk != oldHighest) {
                        retuneIdx = idx; retuneFreq = (float)currentFreq(sd);
                    }
                } else {
                    // ─── PULL-OFF / FRET RELEASE: pitch always changes
                    sd.heldFretVks.erase(vk);
                    updateHighestFret(sd);
                    retuneIdx = idx; retuneFreq = (float)currentFreq(sd);
                }
            }
        }
    }
    if (pluckIdx  >= 0) emitPluck(pluckIdx, pluckDown, pluckFreq, pluckOpen);
    if (retuneIdx >= 0) emitRetune(retuneIdx, retuneFreq);
}

std::vector<GuitarFretboardInputHandler::PanelString>
GuitarFretboardInputHandler::snapshot() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    std::vector<PanelString> out;
    for (int i = 0; i < (int)strings.size(); ++i) {
        const StringDef& sd = strings[(size_t)i];
        PanelString ps;
        ps.idx        = i;
        ps.openNote   = sd.openNote;
        ps.engageKey  = sd.engageKey;
        ps.engageVk   = sd.engageVk;
        ps.engaged    = sd.engaged;
        ps.activeFreq = currentFreq(sd);
        ps.activeSemitone = (sd.openFreq > 0.0) ? 12.0 * std::log2(ps.activeFreq / sd.openFreq) : 0.0;
        ps.L = sd.L; ps.diamMM = sd.diamMM; ps.density = sd.density; ps.tension = sd.tension;
        ps.openFreq = sd.openFreq;
        ps.noteFull = freqToNoteName(sd.openFreq);
        for (const auto& fd : sd.fretList) {
            PanelFret pf;
            pf.key      = fd.keyName;
            pf.vk       = fd.vk;
            pf.semitone = fd.semitone;
            pf.pos      = fd.pos;
            pf.held     = sd.heldFretVks.count(fd.vk) > 0 || sd.mouseFret == (int)ps.frets.size();
            pf.note     = nearestNoteName(sd.openFreq * std::pow(2.0, fd.semitone / 12.0));
            ps.frets.push_back(std::move(pf));
        }
        out.push_back(std::move(ps));
    }
    return out;
}

// ── Live physical-model editing (from the panel) ────────────────────────────
void GuitarFretboardInputHandler::addString() {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    StringDef sd;
    sd.L = 0.648; sd.diamMM = 0.90; sd.density = 7850.0;
    auto key = nextFreeEngage();
    sd.engageKey = key.first; sd.engageVk = key.second;
    anchorTension(sd, 110.0);   // default open pitch A2; the knobs retune from here
    // Ready to play: frets at once. They get keys when you map them; the mouse works now.
    for (int n = 1; n <= 12; ++n) {
        FretDef fd; fd.semitone = n; fd.pos = 1.0 - std::pow(2.0, -n / 12.0); fd.keyName = "--";
        sd.fretList.push_back(fd);
    }
    strings.push_back(std::move(sd));
    rebuildKeyMaps();
}

void GuitarFretboardInputHandler::removeString(int idx) {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    if (idx < 0 || idx >= (int)strings.size()) return;
    strings.erase(strings.begin() + idx);
    rebuildKeyMaps();               // indices shifted → rebuild vk→string maps
}

void GuitarFretboardInputHandler::setStringPhysical(int idx, double L, double diamMM,
                                                    double density, double T) {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    if (idx < 0 || idx >= (int)strings.size()) return;
    StringDef& s = strings[(size_t)idx];
    s.L = L; s.diamMM = diamMM; s.density = density; s.tension = T;
    s.openFreq = stringFreq(L, diamMM, density, T);
    s.openNote = nearestNoteName(s.openFreq);
    // frets are position-defined (semitone offsets are length ratios), so they
    // need no recompute — their absolute pitch tracks openFreq automatically.
}

void GuitarFretboardInputHandler::addFret(int idx, double pos) {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    if (idx < 0 || idx >= (int)strings.size()) return;
    pos = std::clamp(pos, 0.005, 0.97);
    double semi = -12.0 * std::log2(1.0 - pos);   // Δ = 12·log2(1/(1−pos))
    auto key = nextFreeFret();
    StringDef& s = strings[(size_t)idx];
    FretDef fd; fd.vk = key.second; fd.keyName = key.first; fd.semitone = semi; fd.pos = pos;
    if (fd.vk >= 0) s.fretVkToSemitone[fd.vk] = semi;
    s.fretList.push_back(fd);
    std::sort(s.fretList.begin(), s.fretList.end(),
              [](const FretDef& a, const FretDef& b){ return a.pos < b.pos; });
    rebuildKeyMaps();
}

void GuitarFretboardInputHandler::removeFret(int idx, int fi) {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    if (idx < 0 || idx >= (int)strings.size()) return;
    StringDef& s = strings[(size_t)idx];
    if (fi < 0 || fi >= (int)s.fretList.size()) return;
    int vk = s.fretList[(size_t)fi].vk;
    if (vk >= 0) { s.fretVkToSemitone.erase(vk); s.heldFretVks.erase(vk); }
    s.fretList.erase(s.fretList.begin() + fi);
    updateHighestFret(s);
    rebuildKeyMaps();
}

void GuitarFretboardInputHandler::beginBindString(int idx) {
    m_bindStr.store(idx); m_bindFretStr.store(-1); m_bindFretIdx.store(-1);
}
void GuitarFretboardInputHandler::beginBindFret(int strIdx, int fretIdx) {
    m_bindFretStr.store(strIdx); m_bindFretIdx.store(fretIdx); m_bindStr.store(-1);
}

void GuitarFretboardInputHandler::setCumulative(bool on) {
    m_cumulative.store(on);
    if (eventCallback) {
        guitar::PlayEvent ev;
        ev.kind   = guitar::PlayEvent::Kind::SetCumulative;
        ev.string = 0;
        ev.isDown = true;
        ev.value  = on ? 1.0f : 0.0f;
        eventCallback("gtr", true, std::nullopt, std::any(ev));
    }
}

// ── hook proc ────────────────────────────────────────────────────────────────
LRESULT CALLBACK GuitarKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION) return CallNextHookEx(nullptr, nCode, wParam, lParam);
    auto* self = g_activeGuitarHandler;
    if (!self || self->blocked.load()) return CallNextHookEx(nullptr, nCode, wParam, lParam);

    auto* p = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
    DWORD vk = p->vkCode;
    bool down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);

    if (down) {
        if (self->m_pressedKeys.count(vk)) return CallNextHookEx(nullptr, nCode, wParam, lParam);
        self->m_pressedKeys.insert(vk);
    } else {
        if (!self->m_pressedKeys.erase(vk)) return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }
    self->handleKeyEvent((int)vk, down);
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

// ── IInputHandler ─────────────────────────────────────────────────────────────
GuitarFretboardInputHandler::GuitarFretboardInputHandler() = default;
GuitarFretboardInputHandler::~GuitarFretboardInputHandler() = default;  // GuitarFretPanel complete here

bool GuitarFretboardInputHandler::init(const std::map<std::string, std::string>& params) {
    m_initParams = params;
    { auto it = params.find("mode"); m_live.store(it == params.end() || it->second != "custom"); }
    m_livePlay.setEmit([this](const guitar::PlayEvent& ev, bool down) {
        if (eventCallback) eventCallback("gtr", down, std::nullopt, std::any(ev));
    });
    buildLayout(params);
    // Panel is now created/destroyed by IVisualizable.
    return true;
}


// ─── IVisualizable ──────────────────────────────────────────────────────────
bool GuitarFretboardInputHandler::createScreen() {
    if (m_panel) return false;   // already open
    m_panel = std::make_unique<GuitarFretPanel>(this);
    int rows = std::max(1, (int)strings.size());
    int h = 70 + std::min(rows + 1, 4) * 190 + 24;
    m_panel->start("LEPP - Guitar Physical Model", 960, h);
    return true;
}

void GuitarFretboardInputHandler::destroyScreen() {
    if (m_panel) {
        m_panel->stop();
        m_panel.reset();
    }
}

void GuitarFretboardInputHandler::start() {
    if (running.load()) return;
    running.store(true);
    g_activeGuitarHandler = this;
    m_hook = SetWindowsHookEx(WH_KEYBOARD_LL, GuitarKeyboardProc, nullptr, 0);
    if (!m_hook) std::cerr << "[GuitarInput] FAILED to install keyboard hook\n";
    else         std::cout << "[GuitarInput] keyboard hook installed\n";
}

void GuitarFretboardInputHandler::stop() {
    if (!running.load()) return;
    if (m_hook) { UnhookWindowsHookEx(m_hook); m_hook = nullptr; }
    g_activeGuitarHandler = nullptr;
    running.store(false);
}

void GuitarFretboardInputHandler::setNoteOnCallback(std::function<void(int, bool, int)> cb) {
    noteCallback = std::move(cb);   // stored for interface compliance; guitar dispatch uses events
}

void GuitarFretboardInputHandler::setEventCallback(
    std::function<void(const std::string&, bool, std::optional<double>, const std::any&)> cb) {
    eventCallback = std::move(cb);
}

void GuitarFretboardInputHandler::setBlocked(bool b) { blocked.store(b); }
void GuitarFretboardInputHandler::shutdown() { if (m_panel) m_panel.reset(); stop(); }

std::any GuitarFretboardInputHandler::passInfo() const {
    std::map<std::string, std::string> info;
    info["mode"] = "GuitarFretboardInput";
    info["strings"] = std::to_string(strings.size());
    return info;
}

// ─── Raylib screen: lepp_fxui.exe "fret" ─────────────────────────────────────
void GuitarFretboardInputHandler::panelPress(int str, int fret, bool down) {
    float openHz = 0.0f, hz = 0.0f;
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        if (str < 0 || str >= (int)strings.size()) return;
        StringDef& s = strings[(size_t)str];
        // The mouse holds a fret under a key code no real key has.
        const int mouseVk = 0x10000 + str;
        s.heldFretVks.erase(mouseVk);
        s.fretVkToSemitone.erase(mouseVk);
        s.mouseFret = down ? fret : -1;
        if (down && fret >= 0 && fret < (int)s.fretList.size()) {
            s.fretVkToSemitone[mouseVk] = s.fretList[(size_t)fret].semitone;
            s.heldFretVks.insert(mouseVk);
        }
        updateHighestFret(s);
        s.engaged = down;
        openHz = (float)s.openFreq;
        hz = (float)currentFreq(s);
    }
    emitPluck(str, down, down ? hz : 0.0f, openHz);
}

void GuitarFretboardInputHandler::assignKey(int str, int fret, int vk) {
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        if (str < 0 || str >= (int)strings.size()) return;
        // A key has one job: take it from whoever had it.
        if (vk >= 0)
            for (auto& st : strings) {
                if (st.engageVk == vk) { st.engageVk = -1; st.engageKey = "--"; }
                for (auto& f : st.fretList)
                    if (f.vk == vk) { st.fretVkToSemitone.erase(vk); st.heldFretVks.erase(vk); f.vk = -1; f.keyName = "--"; }
            }
        StringDef& s = strings[(size_t)str];
        if (fret < 0) {
            s.engageVk = vk; s.engageKey = vk >= 0 ? vkToKeyName(vk) : "--";
        } else if (fret < (int)s.fretList.size()) {
            FretDef& f = s.fretList[(size_t)fret];
            if (f.vk >= 0) { s.fretVkToSemitone.erase(f.vk); s.heldFretVks.erase(f.vk); }
            f.vk = vk; f.keyName = vk >= 0 ? vkToKeyName(vk) : "--";
            if (vk >= 0) s.fretVkToSemitone[vk] = f.semitone;
        }
        updateHighestFret(s);
        rebuildKeyMaps();
    }
    saveLayout();
}

static const char* kLayoutFile = "lepp_guitar_layout.json";

void GuitarFretboardInputHandler::saveLayout() {
    json out = json::array();
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        for (const StringDef& s : strings) {
            json j{ {"vk", s.engageVk}, {"key", s.engageKey}, {"L", s.L}, {"d", s.diamMM}, {"rho", s.density}, {"T", s.tension} };
            json frets = json::array();
            for (const FretDef& f : s.fretList) frets.push_back(json{ {"vk", f.vk}, {"key", f.keyName}, {"semi", f.semitone}, {"pos", f.pos} });
            j["frets"] = frets;
            out.push_back(j);
        }
    }
    std::ofstream f(kLayoutFile, std::ios::trunc);
    f << out.dump(1);
}

bool GuitarFretboardInputHandler::loadLayout() {
    std::ifstream f(kLayoutFile);
    if (!f.is_open()) return false;
    try {
        json in; f >> in;
        if (!in.is_array() || in.empty()) return false;
        std::vector<StringDef> loaded;
        for (const auto& j : in) {
            StringDef s;
            s.engageVk = j.at("vk"); s.engageKey = j.at("key").get<std::string>();
            s.L = j.at("L"); s.diamMM = j.at("d"); s.density = j.at("rho"); s.tension = j.at("T");
            s.openFreq = stringFreq(s.L, s.diamMM, s.density, s.tension);
            s.openNote = nearestNoteName(s.openFreq);
            for (const auto& jf : j.at("frets")) {
                FretDef d; d.vk = jf.at("vk"); d.keyName = jf.at("key").get<std::string>();
                d.semitone = jf.at("semi"); d.pos = jf.at("pos");
                if (d.vk >= 0) s.fretVkToSemitone[d.vk] = d.semitone;
                s.fretList.push_back(d);
            }
            loaded.push_back(std::move(s));
        }
        strings = std::move(loaded);
        rebuildKeyMaps();
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[GuitarInput] ignoring " << kLayoutFile << ": " << e.what() << "\n";
        return false;
    }
}

void GuitarFretboardInputHandler::resetLayout() {
    std::remove(kLayoutFile);
    std::lock_guard<std::mutex> lk(m_stateMutex);
    buildLayout(m_initParams);
}

void GuitarFretboardInputHandler::tuneString(int str, double hz) {
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        if (str < 0 || str >= (int)strings.size() || hz < 10.0) return;
        anchorTension(strings[(size_t)str], hz);
    }
    m_layoutDirty.store(true);
}

void GuitarFretboardInputHandler::fillFrets(int str, int frets) {
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        if (str < 0 || str >= (int)strings.size()) return;
        StringDef& s = strings[(size_t)str];
        for (int n = 1; n <= frets; ++n) {
            bool have = false;
            for (const FretDef& f : s.fretList) have = have || std::fabs(f.semitone - n) < 0.05;
            if (have) continue;
            FretDef fd; fd.semitone = n; fd.pos = 1.0 - std::pow(2.0, -n / 12.0); fd.keyName = "--";
            s.fretList.push_back(fd);
        }
        std::sort(s.fretList.begin(), s.fretList.end(), [](const FretDef& a, const FretDef& b) { return a.pos < b.pos; });
    }
    saveLayout();
}

void GuitarFretboardInputHandler::applyTuningPreset(int preset) {
    static const std::vector<std::vector<const char*>> kTunings = {   // top string first
        { "E4", "B3", "G3", "D3", "A2", "E2" },        // standard
        { "E4", "B3", "G3", "D3", "A2", "D2" },        // drop D
        { "D4", "A3", "G3", "D3", "A2", "D2" },        // DADGAD
        { "D4", "B3", "G3", "D3", "G2", "D2" },        // open G
        { "E4", "B3", "G3", "D3", "A2", "E2", "B1" },  // 7-string
        { "G2", "D2", "A1", "E1" },                    // bass
    };
    if (preset < 0 || preset >= (int)kTunings.size()) return;
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        strings.clear();
        rebuildKeyMaps();
        size_t nextKey = 0;
        const int rowKeys[3] = { 10, 9, 7 };           // QWERTY rows: one each for the top strings
        const auto& names = kTunings[(size_t)preset];
        for (int i = 0; i < (int)names.size(); ++i) {
            StringDef s;
            const double hz = noteNameToFreq(names[(size_t)i]);
            s.L = 0.648;
            s.diamMM = std::clamp(0.25 + 0.75 * std::log2(330.0 / hz) / 3.0, 0.23, 2.0);   // thinner up high
            anchorTension(s, hz);
            auto pick = nextFreeEngage();
            s.engageKey = pick.first; s.engageVk = pick.second;
            for (int n = 1; n <= 22; ++n) {
                FretDef fd; fd.semitone = n; fd.pos = 1.0 - std::pow(2.0, -n / 12.0); fd.keyName = "--";
                if (i < 3 && n <= rowKeys[i] && nextKey < kFretPool.size()) {
                    fd.vk = kFretPool[nextKey].second; fd.keyName = kFretPool[nextKey].first; ++nextKey;
                    s.fretVkToSemitone[fd.vk] = fd.semitone;
                }
                s.fretList.push_back(fd);
            }
            strings.push_back(std::move(s));
            rebuildKeyMaps();
        }
    }
    saveLayout();
}

bool GuitarFretboardInputHandler::createRaylibScreen() {
    return fxpanel::open(m_ui, this, "fret", "LEPP Guitar Fretboard", {},
        [this](fxui::Shared& s) {
            auto rows = snapshot();
            s.stringCount = std::min<int>((int)rows.size(), fxui::kMaxStrings);
            for (int i = 0; i < s.stringCount; ++i) {
                const PanelString& p = rows[(size_t)i];
                fxui::LiveString& l = s.strings[i];
                l.hz = (float)p.activeFreq; l.openHz = (float)p.openFreq; l.engaged = p.engaged; l.active = p.engaged;
                l.length = (float)p.L; l.diameter = (float)p.diamMM; l.density = (float)p.density; l.tension = (float)p.tension;
                fxpanel::copyText(l.openNote, sizeof(l.openNote), p.openNote);
                fxpanel::copyText(l.key, sizeof(l.key), p.engageKey);
                l.keyVk = p.engageVk;
                l.fretCount = std::min<int>((int)p.frets.size(), fxui::kMaxFrets);
                for (int f = 0; f < l.fretCount; ++f) {
                    fxui::LiveFret& lf = l.frets[f];
                    lf.pos = (float)p.frets[(size_t)f].pos; lf.semitone = (float)p.frets[(size_t)f].semitone; lf.held = p.frets[(size_t)f].held;
                    fxpanel::copyText(lf.key, sizeof(lf.key), p.frets[(size_t)f].key);
                    fxpanel::copyText(lf.note, sizeof(lf.note), p.frets[(size_t)f].note);
                    lf.vk = p.frets[(size_t)f].vk;
                }
            }
            s.bindString = bindStr(); s.bindFretString = bindFretStr(); s.bindFret = bindFretIdx();
            s.cumulative = cumulative(); s.pinch = m_pinchHeld.load();
            {   // the live keyboard
                const GuitarLivePlay::State L = m_livePlay.state();
                fxui::FretLive& f = s.fretLive;
                f.live = m_live.load(); f.position = L.position; f.focus = L.focus; f.chord = L.chord; f.chordRoot = L.chordRoot;
                f.pickup = L.pickup; f.pianoOct = L.pianoOct; f.bar = L.bar; f.letRing = L.letRing; f.slide = L.slide; f.push = L.push;
                f.accent = L.accent; f.pinch = L.pinch; f.sustain = L.sustain; f.palm = L.palm; f.wobble = L.wobble; f.vib = L.vib;
                f.pickMm = L.pickMm; f.bend = L.bend;
                for (int i = 0; i < 6; ++i) { f.stringFret[i] = L.stringFret[i]; f.stringOn[i] = L.stringOn[i]; f.trig[i] = L.trig[i]; }
                fxpanel::copyText(f.last, sizeof(f.last), L.last);
                for (int vk = 0; vk < 256; ++vk) s.capDown[vk] = L.keysDown.count(vk) ? 1 : 0;
            }
            if (m_layoutDirty.exchange(false)) saveLayout();
        },
        [this](const fxui::Cmd& c) {
            switch (c.kind) {
                case fxui::FretPress:        panelPress(c.a, c.b, c.f > 0.5f); break;
                case fxui::FretAddString:    addString(); saveLayout(); break;
                case fxui::FretRemoveString: removeString(c.a); saveLayout(); break;
                case fxui::FretAddFret:      addFret(c.a, c.f); saveLayout(); break;
                case fxui::FretRemoveFret:   removeFret(c.a, c.b); saveLayout(); break;
                case fxui::FretAssignKey:    assignKey(c.a, c.b, (int)c.f); break;
                case fxui::FretResetLayout:  resetLayout(); break;
                case fxui::FretTune:         tuneString(c.a, c.f); break;
                case fxui::FretTuningPreset: applyTuningPreset(c.a); break;
                case fxui::FretFill:         fillFrets(c.a, c.b); break;
                case fxui::FretCancelBind:   m_bindStr.store(-1); m_bindFretStr.store(-1); m_bindFretIdx.store(-1); break;
                case fxui::FretBindString:   beginBindString(c.a); break;
                case fxui::FretBindFret:     beginBindFret(c.a, c.b); break;
                case fxui::FretCumulative:   setCumulative(c.f > 0.5f); break;
                case fxui::FretPinch:        m_pinchHeld.store(c.f > 0.5f); break;
                case fxui::FretLiveMode:     m_live.store(c.a != 0); break;
                case fxui::FretSetPhysical: {
                    auto rows = snapshot();
                    if (c.a < 0 || c.a >= (int)rows.size()) break;
                    const PanelString& p = rows[(size_t)c.a];
                    setStringPhysical(c.a, c.b == 0 ? c.f : p.L, c.b == 1 ? c.f : p.diamMM,
                                      c.b == 2 ? c.f : p.density, c.b == 3 ? c.f : p.tension);
                    m_layoutDirty.store(true);
                    break;
                }
                default: break;
            }
        });
}
