// ── Set to 1 to enable per-note console diagnostics.  Set to 0 for release. ──
#define EMA_DEBUG_ENABLED 1

#include "EMA.h"
#include "ENGINES_PARAMS.h"
#include "Win32Panel.h"
#include <cmath>
#include <algorithm>
#include <numeric>
#include <iostream>
#include <fstream>
#include <stdexcept>
#include <functional>
#include <future>
#include <chrono>
#include <iomanip>
#include <cstring>
#include <cstdint>
#include <commdlg.h>
#include <nlohmann/json.hpp>
#pragma comment(lib, "comdlg32.lib")

using json = nlohmann::json;

// Reduce a sample's mantissa to emulate the panel's numerical depth (Precision).
// F64/F32 pass through (buffers are already float32); F16 keeps 10 mantissa bits,
// F8 keeps 3 (a deliberate lo-fi crunch). Applied at PLAYBACK so it's instant.
static inline float ema_quantize(float x, int prec) {
    int keep;
    switch (prec) {
        case (int)EMAEngine::Precision::F16: keep = 10; break;
        case (int)EMAEngine::Precision::F8:  keep = 3;  break;
        default: return x;   // F64 / F32
    }
    uint32_t b; std::memcpy(&b, &x, sizeof(b));
    b &= ~((1u << (23 - keep)) - 1u);
    std::memcpy(&x, &b, sizeof(b));
    return x;
}

using std::min;
using std::max;

// ── Per-file Info window: memory / notes / tracks breakdown for one .ema. Holds
//    a self-contained snapshot so it needs no lock while drawing. ───────────────
class EmaInfoPanel : public Win32Panel {
public:
    explicit EmaInfoPanel(EMAEngine::EMAFileDetail d) : m_d(std::move(d)) {}
protected:
    void onPaint(HDC dc, int W, int H) override {
        auto MB = [](size_t b){ char t[32]; sprintf_s(t, "%.2f MB", (double)b/1048576.0); return std::string(t); };
        auto KB = [](size_t b){ char t[32]; sprintf_s(t, "%.1f KB", (double)b/1024.0);    return std::string(t); };

        fillRect(dc, 8, 8, W-8, 34, RGB(14, 20, 40));
        frameRect(dc, 8, 8, W-8, 34, RGB(0, 120, 190));
        text(dc, 16, 12, ("EMA INFO  —  " + m_d.name), RGB(120, 220, 255), 15, FW_BOLD);

        int x = 16, y = 46; char l[256];
        sprintf_s(l, "v%d      %d notes trained      %.0f - %.0f Hz", m_d.version, m_d.numNotes, m_d.minFreq, m_d.maxFreq);
        text(dc, x, y, l, RGB(200, 220, 245), 14, FW_BOLD); y += 22;

        size_t avg = m_d.numNotes ? m_d.ramBytes / (size_t)m_d.numNotes : 0;
        sprintf_s(l, "total RAM: %s      on disk: %s      avg / note: %s",
                  MB(m_d.ramBytes).c_str(), MB(m_d.diskBytes).c_str(), KB(avg).c_str());
        text(dc, x, y, l, RGB(150, 235, 200), 13, FW_BOLD); y += 20;

        sprintf_s(l, "total tracks: %llu       techniques:  %s   %s   %s",
                  (unsigned long long)m_d.totalTracks,
                  m_d.hasExpr ? "ADSR+mut" : "(no expr)",
                  m_d.hasAT ? "A_T" : "(no A_T)",
                  m_d.hasResidual ? "residual" : "(no residual)");
        text(dc, x, y, l, RGB(150, 175, 215), 12); y += 18;
        text(dc, x, y, "loss: recorded per training run in the .log file (not stored in the .ema binary)",
             RGB(120, 140, 175), 11); y += 18;

        frameRect(dc, x, y, W-16, y+2, RGB(50, 70, 110)); y += 8;
        text(dc, x, y, "per note   —   note / RAM / tracks", RGB(120, 150, 190), 11, FW_BOLD); y += 16;

        const int colW = 176, rowH = 15, gy0 = y;
        const int rowsPerCol = std::max(1, (H - gy0 - 12) / rowH);
        for (int i = 0; i < (int)m_d.notes.size(); ++i) {
            int col = i / rowsPerCol, row = i % rowsPerCol;
            int cx = x + col * colW, cy = gy0 + row * rowH;
            if (cx + colW > W - 8) break;                     // clip columns to the window
            const auto& nd = m_d.notes[i];
            char nb[96]; sprintf_s(nb, "%-4s  %7.1f KB  %3dt",
                                   nd.note.c_str(), (double)nd.ramBytes/1024.0, nd.tracks);
            text(dc, cx, cy, nb, RGB(180, 200, 225), 11);
        }
    }
private:
    EMAEngine::EMAFileDetail m_d;
};

// ── The EMA engine's DJMode-style live panel: instrument list, all interpolation
//    levers (live), interp mode, and load/clear .ema at runtime. ───────────────
class EmaPanel : public Win32Panel {
public:
    explicit EmaPanel(EMAEngine* eng) : m_eng(eng) {}
protected:
    void onPaint(HDC dc, int W, int H) override {
        using Comp = EMAEngine::Comp;
        const bool down = m_lDown.load();
        const bool clicked = down && !m_prev;        // rising edge
        const int mx = m_mx.load(), my = m_my.load();
        auto inRect = [&](int x, int y, int w, int h){ return mx>=x && mx<=x+w && my>=y && my<=y+h; };
        m_tip.clear();   // deferred tooltip, re-armed below if hovering a locked control

        // ── Title bar ──────────────────────────────────────────────────────────
        fillRect(dc, 8, 8, W - 8, 40, RGB(10, 16, 38));
        frameRect(dc, 8, 8, W - 8, 40, RGB(0, 90, 170));
        text(dc, 18, 15, "E M A   —   instruments, techniques & interpolation levers",
             RGB(0, 220, 255), 16, FW_BOLD);

        auto stats = m_eng->getStats();
        int x = 16, y = 54;

        // ── Cache-build progress bar (top, only while building) ─────────────────
        auto prog = m_eng->getCacheProgress();
        if (prog.building && prog.total > 0) {
            int pw = W - 32;
            float frac = std::clamp((float)prog.done / (float)prog.total, 0.f, 1.f);
            fillRect(dc, x, y, x + pw, y + 22, RGB(18, 22, 40));
            fillRect(dc, x + 2, y + 2, x + 2 + (int)((pw - 4) * frac), y + 20, RGB(0, 150, 90));
            frameRect(dc, x, y, x + pw, y + 22, RGB(0, 170, 120));
            char pb[96]; sprintf_s(pb, "Building cache…  %d / %d  (%d%%)",
                                   prog.done, prog.total, (int)(frac * 100));
            text(dc, x + 10, y + 4, pb, RGB(180, 255, 220), 13, FW_BOLD);
            y += 30;
        }

        // ── Load / Clear buttons ────────────────────────────────────────────────
        {
            int bw = 150, bh = 26;
            fillRect(dc, x, y, x + bw, y + bh, RGB(10, 55, 24));
            frameRect(dc, x, y, x + bw, y + bh, RGB(0, 160, 70));
            text(dc, x + 14, y + 6, "Load .ema…", RGB(150, 245, 175), 13, FW_BOLD);
            if (clicked && inRect(x, y, bw, bh)) browseAndLoad();
            int x2 = x + bw + 10;
            fillRect(dc, x2, y, x2 + bw, y + bh, RGB(55, 18, 18));
            frameRect(dc, x2, y, x2 + bw, y + bh, RGB(170, 55, 55));
            text(dc, x2 + 14, y + 6, "Clear all", RGB(245, 165, 165), 13, FW_BOLD);
            if (clicked && inRect(x2, y, bw, bh)) m_eng->clearEmaRuntime();

            // interp mode toggle on the right
            bool imag = (m_eng->getInterpMode() == "imagination");
            int x3 = x2 + bw + 10, tw = W - 16 - x3;
            if (tw > 120) {
                fillRect(dc, x3, y, x3 + tw, y + bh, RGB(16, 26, 48));
                frameRect(dc, x3, y, x3 + tw, y + bh, RGB(0, 100, 170));
                std::string ml = std::string("interp: ") + (imag ? "imagination" : "blend");
                text(dc, x3 + 12, y + 6, ml, RGB(150, 210, 240), 13);
                if (clicked && inRect(x3, y, tw, bh)) m_eng->setInterpMode(imag ? "blend" : "imagination");
            }
            y += bh + 10;
        }

        // ── Memory overhead across all loaded .ema files ────────────────────────
        {
            size_t ram = 0; for (const auto& s : stats) ram += s.ramBytes;
            char mb[128];
            sprintf_s(mb, "Loaded: %d file(s)      Memory overhead: %.1f MB in RAM",
                      (int)stats.size(), ram / 1048576.0);
            text(dc, x, y, mb, RGB(150, 205, 240), 12, FW_BOLD);
            y += 22;
        }

        // ── Settings row: numerical precision + A_T mode ────────────────────────
        {
            text(dc, x, y + 5, "Precision:", RGB(150, 170, 210), 12, FW_BOLD);
            const char* pl[4] = { "F64", "F32", "F16", "F8" };
            int px = x + 78;
            for (int p = 0; p < 4; ++p) {
                const bool sel = ((int)m_eng->getPrecision() == p);
                const int bw = 42;
                fillRect(dc, px, y, px + bw, y + 22, sel ? RGB(0, 110, 160) : RGB(20, 26, 44));
                frameRect(dc, px, y, px + bw, y + 22, RGB(0, 90, 150));
                text(dc, px + 8, y + 4, pl[p], sel ? RGB(220, 245, 255) : RGB(140, 160, 190), 12, sel ? FW_BOLD : FW_NORMAL);
                if (clicked && inRect(px, y, bw, 22)) m_eng->setPrecision((EMAEngine::Precision)p);
                px += bw + 4;
            }
            text(dc, px + 18, y + 5, "(F16/F8 = lo-fi character)", RGB(110, 130, 160), 11);

            // ── Residual ON/OFF (global). Locked (faded, unclickable) when the
            //    loaded .ema files don't ALL carry a residual. ──
            {
                bool locked = m_eng->residualLocked();
                bool ur     = m_eng->getUseResidual() && !locked;
                int rbw = 170, rbx = W - 16 - rbw;
                COLORREF fillc = locked ? RGB(34, 34, 40) : (ur ? RGB(10, 70, 40) : RGB(60, 28, 28));
                COLORREF frmc  = locked ? RGB(70, 70, 82) : (ur ? RGB(0, 180, 90) : RGB(185, 70, 70));
                COLORREF txtc  = locked ? RGB(110, 110, 122) : (ur ? RGB(170, 255, 200) : RGB(245, 180, 180));
                fillRect(dc, rbx, y, rbx + rbw, y + 22, fillc);
                frameRect(dc, rbx, y, rbx + rbw, y + 22, frmc);
                std::string rl = std::string("Residual: ") + (locked ? "OFF (locked)" : (ur ? "ON" : "OFF"));
                text(dc, rbx + 8, y + 4, rl, txtc, 12, FW_BOLD);
                if (!locked) {
                    if (clicked && inRect(rbx, y, rbw, 22)) m_eng->setUseResidual(!ur);
                } else if (inRect(rbx, y, rbw, 22)) {          // hover → explain (drawn last)
                    m_tip  = "Can't: the loaded .ema files don't all have a residual.";
                    m_tipX = std::min(rbx, W - 360);
                    m_tipY = y + 26;
                }
            }
            y += 30;
        }

        // ── Mini keyboard: 88 keys, active notes lit by status ──────────────────
        {
            const int kbH = 42, kw = (W - 32) / 88;
            std::map<int,int> act;
            for (auto& a : m_eng->getActiveNotes()) act[a.midi] = a.status;
            for (int midi = 21; midi <= 108; ++midi) {
                const int i  = midi - 21;
                const int kx = x + i * kw;
                const int pc = midi % 12;
                const bool black = (pc==1||pc==3||pc==6||pc==8||pc==10);
                COLORREF col; int kh = black ? kbH*6/10 : kbH;
                auto it2 = act.find(midi);
                if (it2 != act.end()) {
                    switch ((EMAEngine::NoteStatus)it2->second) {
                        case EMAEngine::NoteStatus::Cloning:       col = RGB(60,235,95);  break; // green
                        case EMAEngine::NoteStatus::Interpolating: col = RGB(80,180,255); break; // light blue
                        case EMAEngine::NoteStatus::Extrapolating: col = RGB(255,80,80);  break; // red
                        default:                                   col = RGB(210,210,210);
                    }
                } else col = black ? RGB(28,32,42) : RGB(66,74,90);
                fillRect(dc, kx + 1, y, kx + kw - 1, y + kh, col);
            }
            frameRect(dc, x, y, x + 88 * kw, y + kbH, RGB(60, 70, 100));
            text(dc, x + 88*kw - 250, y + kbH + 2,
                 "green=clone   blue=interp   red=extrap", RGB(120,140,170), 11);
            y += kbH + 18;
        }

        if (stats.empty()) {
            text(dc, x, y + 10, "No instrument loaded. Click  \"Load .ema…\"  to begin.",
                 RGB(150, 130, 90), 15, FW_BOLD);
            m_prev = down;
            return;
        }

        // ── Per-file sections: metadata + 8×(dist,strict) knobs ─────────────────
        static const Comp order[8] = { Comp::A, Comp::D, Comp::S, Comp::R,
                                       Comp::Mut, Comp::AT, Comp::Matrix, Comp::Tracks };
        const int NF = (int)stats.size();
        const int colW = (W - 40) / 8;                 // 8 component columns
        const int r    = std::min(16, colW/2 - 10);    // knob radius (kept small: two rows/col)
        // vertical anchors inside a per-file section (relative to its top y)
        const int TITLE_Y = 50;    // component column caption
        const int DIST_KY = 80;    // dist knob centre
        const int STR_KY  = 142;   // strict knob centre
        const int SEC_H   = 184;   // total section height (fits knob + label + value, no overlap)

        for (int fi = 0; fi < NF; ++fi) {
            const auto& s = stats[fi];
            fillRect(dc, x, y, W - 16, y + SEC_H, RGB(12, 16, 30));
            frameRect(dc, x, y, W - 16, y + SEC_H, RGB(40, 60, 110));

            // metadata line 1: name (per-note clone/interp/extrap now shown live on
            // the mini keyboard above — polyphonic, unlike a single label).
            char hdr[240];
            sprintf_s(hdr, "%-24.24s  v%d  %d notes  %.0f-%.0f Hz  %.1f MB",
                      s.name.c_str(), s.version, s.numNotes, s.minFreq, s.maxFreq, s.ramBytes / 1048576.0);
            text(dc, x + 10, y + 8, hdr, RGB(190, 220, 245), 14, FW_BOLD);
            // Info button → opens the per-file stats window
            {
                int ibx = W - 92, iby = y + 6, iw = 68, ih = 20;
                bool ihot = inRect(ibx, iby, iw, ih);
                fillRect(dc, ibx, iby, ibx + iw, iby + ih, ihot ? RGB(20, 62, 92) : RGB(16, 34, 58));
                frameRect(dc, ibx, iby, ibx + iw, iby + ih, RGB(0, 120, 190));
                text(dc, ibx + 14, iby + 3, "Info", RGB(155, 212, 245), 13, FW_BOLD);
                if (clicked && ihot) {
                    m_info = std::make_unique<EmaInfoPanel>(m_eng->getFileDetail(fi));
                    m_info->start("EMA Info", 800, 560);
                }
            }

            // metadata line 2: techniques present
            char tech[160];
            sprintf_s(tech, "techniques:   %s   %s   %s   tracks   matrix%s",
                      s.hasExpr ? "ADSR+mut" : "(no expr)",
                      s.hasAT ? "A_T" : "(no A_T)",
                      s.hasResidual ? "residual" : "(no residual)",
                      s.hasAT ? " (A_T overrides)" : "");
            text(dc, x + 10, y + 28, tech, RGB(130, 160, 200), 12);

            // row captions on the far left
            text(dc, x + 2, y + DIST_KY - 4, "dist",   RGB(90,140,190), 10, FW_BOLD);
            text(dc, x + 2, y + STR_KY  - 4, "strict", RGB(190,140,80), 10, FW_BOLD);

            for (int ci = 0; ci < 8; ++ci) {
                Comp c = order[ci];
                int cx = x + 24 + ci * colW + colW/2 - 4;   // centre of this column
                bool en = true;
                if (c == Comp::AT)     en = s.hasAT;
                else if (c == Comp::Matrix) en = !s.hasAT;   // matrix unused when A_T present
                else if (c != Comp::Tracks) en = s.hasExpr;  // A/D/S/R/Mut need expressions
                // component caption, centred over the column
                std::string cap = EMAEngine::compName(c);
                text(dc, cx - (int)cap.size()*3, y + TITLE_Y, cap,
                     en ? RGB(160,195,230) : RGB(80,86,100), 11, FW_BOLD);
                // dist knob (top) — no per-knob text label (row caption on the left)
                float vd = m_eng->getFileLever(fi, c, false);
                if (knob(dc, cx, y + DIST_KY, r, "", vd, 0.f, 1.f, fi*100 + ci*2 + 0, en, RGB(0,200,255)))
                    m_eng->setFileLever(fi, c, false, vd);
                float vs = m_eng->getFileLever(fi, c, true);
                if (knob(dc, cx, y + STR_KY, r, "", vs, 0.f, 1.f, fi*100 + ci*2 + 1, en, RGB(255,170,60)))
                    m_eng->setFileLever(fi, c, true, vs);
            }
            y += SEC_H + 10;
        }

        // ── Cross-file FileBias section (only with 2+ files) ────────────────────
        if (NF > 1) {
            const int secH = 110;
            fillRect(dc, x, y, W - 16, y + secH, RGB(16, 12, 30));
            frameRect(dc, x, y, W - 16, y + secH, RGB(110, 60, 120));
            text(dc, x + 10, y + 8, "FILE BIAS  —  which instrument leads each component "
                 "(0 = first  .. 0.5 = equal ..  1 = last)", RGB(220, 180, 240), 13, FW_BOLD);
            for (int ci = 0; ci < 8; ++ci) {
                Comp c = order[ci];
                int cx = x + 24 + ci * colW + colW/2 - 4;
                std::string cap = EMAEngine::compName(c);
                text(dc, cx - (int)cap.size()*3, y + 34, cap, RGB(200,160,220), 11, FW_BOLD);
                float v = m_eng->getFileBias(c);
                if (knob(dc, cx, y + 74, r, "", v, 0.f, 1.f, 9000 + ci, true, RGB(210,120,240)))
                    m_eng->setFileBias(c, v);
            }
            y += secH + 10;
        }

        // deferred tooltip (drawn last so it sits on top of everything)
        if (!m_tip.empty()) {
            int tw = 12 + (int)m_tip.size() * 6, tx = m_tipX, ty = m_tipY;
            fillRect(dc, tx, ty, tx + tw, ty + 20, RGB(55, 22, 22));
            frameRect(dc, tx, ty, tx + tw, ty + 20, RGB(190, 90, 90));
            text(dc, tx + 6, ty + 3, m_tip, RGB(245, 205, 205), 11, FW_BOLD);
        }
        m_prev = down;
    }
private:
    void browseAndLoad() {
        char file[MAX_PATH] = {0};
        OPENFILENAMEA ofn{}; ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = "EMA instrument (*.ema)\0*.ema\0All files\0*.*\0";
        ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameA(&ofn)) {
            // A .ema can be 100+ MB — parse it on a DETACHED thread so the panel
            // never freezes during the disk read. addEmaRuntime loads into a local
            // buffer first and only takes a brief lock to publish, so this is safe.
            std::string path = file;
            std::thread([eng = m_eng, path]{
                if (!eng->addEmaRuntime(path)) {
                    std::string err = eng->getLastLoadError();
                    MessageBoxA(nullptr, err.empty() ? "Failed to load .ema." : err.c_str(),
                                "EMA — cannot load", MB_OK | MB_ICONERROR);
                }
            }).detach();
        }
    }
    EMAEngine* m_eng;
    bool       m_prev = false;
    std::unique_ptr<EmaInfoPanel> m_info;    // per-file Info window (one at a time)
    std::string m_tip; int m_tipX = 0, m_tipY = 0;   // deferred tooltip (drawn last)
};

// ═════════════════════════════════════════════════════════════════════════════
//  SCALAR EXPRESSION EVALUATOR
//  Evaluates expressions of the form f(t, f) -> double.
//  Variables: t, f, A, D, S, R
//  Functions: exp log sin cos sqrt abs
//  Operators: + - * / ** (power)
//  Conditional: expr if cond else expr
//  Comparisons: == != < > <= >=
// ═════════════════════════════════════════════════════════════════════════════

// ── Token ─────────────────────────────────────────────────────────────────────
enum class ST {
    NUM, ID,
    PLUS, MINUS, STAR, SLASH, POWER,
    LPAREN, RPAREN,
    EQ, NEQ, LT, GT, LE, GE,
    IF, ELSE,
    END
};
struct STok { ST t; double num = 0; std::string id; };

static std::vector<STok> stokenize(const std::string& src) {
    std::vector<STok> toks;
    size_t i = 0;
    while (i < src.size()) {
        char c = src[i];
        if (isspace(c)) { ++i; continue; }

        if (isdigit(c) || c == '.') {
            size_t j = i;
            while (j < src.size() && (isdigit(src[j]) || src[j] == '.')) ++j;
            if (j < src.size() && (src[j] == 'e' || src[j] == 'E')) {
                ++j;
                if (j < src.size() && (src[j] == '+' || src[j] == '-')) ++j;
                while (j < src.size() && isdigit(src[j])) ++j;
            }
            toks.push_back({ST::NUM, std::stod(src.substr(i, j-i))});
            i = j; continue;
        }
        if (isalpha(c) || c == '_') {
            size_t j = i;
            while (j < src.size() && (isalnum(src[j]) || src[j] == '_')) ++j;
            std::string id = src.substr(i, j-i);
            if (id == "if")   toks.push_back({ST::IF});
            else if (id == "else") toks.push_back({ST::ELSE});
            else toks.push_back({ST::ID, 0.0, id});
            i = j; continue;
        }
        switch (c) {
            case '+': toks.push_back({ST::PLUS});   ++i; break;
            case '-': toks.push_back({ST::MINUS});  ++i; break;
            case '/': toks.push_back({ST::SLASH});  ++i; break;
            case '(': case '{': toks.push_back({ST::LPAREN}); ++i; break;
            case ')': case '}': toks.push_back({ST::RPAREN}); ++i; break;
            case '*':
                if (i+1 < src.size() && src[i+1] == '*') { toks.push_back({ST::POWER}); i += 2; }
                else                                       { toks.push_back({ST::STAR});  ++i; }
                break;
            case '^': toks.push_back({ST::POWER}); ++i; break;
            case '=':
                if (i+1 < src.size() && src[i+1] == '=') { toks.push_back({ST::EQ}); i += 2; }
                else ++i;
                break;
            case '!':
                if (i+1 < src.size() && src[i+1] == '=') { toks.push_back({ST::NEQ}); i += 2; }
                else ++i;
                break;
            case '<':
                if (i+1 < src.size() && src[i+1] == '=') { toks.push_back({ST::LE}); i += 2; }
                else { toks.push_back({ST::LT}); ++i; }
                break;
            case '>':
                if (i+1 < src.size() && src[i+1] == '=') { toks.push_back({ST::GE}); i += 2; }
                else { toks.push_back({ST::GT}); ++i; }
                break;
            default: ++i; break;
        }
    }
    toks.push_back({ST::END});
    return toks;
}

// ── AST nodes ─────────────────────────────────────────────────────────────────
struct EMAScalarCtx { double t, f, A, D, S, R; int k; };

struct EMAScalarNode {
    virtual ~EMAScalarNode() = default;
    virtual double eval(const EMAScalarCtx& ctx) const = 0;
};

struct SNum : EMAScalarNode {
    double v;
    explicit SNum(double x) : v(x) {}
    double eval(const EMAScalarCtx&) const override { return v; }
};

struct SVar : EMAScalarNode {
    std::string n;
    explicit SVar(std::string s) : n(std::move(s)) {}
    double eval(const EMAScalarCtx& ctx) const override {
        if (n == "t") return ctx.t;
        if (n == "f") return ctx.f;
        if (n == "A") return ctx.A;
        if (n == "D") return ctx.D;
        if (n == "S") return ctx.S;
        if (n == "R") return ctx.R;
        if (n == "k") return (double)ctx.k;   // sinusoidal track index (0-based, by peak amp)
        if (n == "pi" || n == "PI") return M_PI;
        if (n == "e")  return std::exp(1.0);
        throw std::runtime_error("[EMA expr] unknown variable: " + n);
    }
};

struct SBin : EMAScalarNode {
    char op;
    std::unique_ptr<EMAScalarNode> L, R;
    SBin(char o, std::unique_ptr<EMAScalarNode> l, std::unique_ptr<EMAScalarNode> r)
        : op(o), L(std::move(l)), R(std::move(r)) {}
    double eval(const EMAScalarCtx& ctx) const override {
        double lv = L->eval(ctx), rv = R->eval(ctx);
        switch (op) {
            case '+': return lv + rv;
            case '-': return lv - rv;
            case '*': return lv * rv;
            case '/': return (rv != 0.0) ? lv / rv : 0.0;
            case '^': return std::pow(lv, rv);
            default: return 0.0;
        }
    }
};

struct SUnary : EMAScalarNode {
    std::unique_ptr<EMAScalarNode> child;
    explicit SUnary(std::unique_ptr<EMAScalarNode> c) : child(std::move(c)) {}
    double eval(const EMAScalarCtx& ctx) const override { return -child->eval(ctx); }
};

struct SFunc : EMAScalarNode {
    std::string fn;
    std::unique_ptr<EMAScalarNode> arg;
    SFunc(std::string f, std::unique_ptr<EMAScalarNode> a) : fn(std::move(f)), arg(std::move(a)) {}
    double eval(const EMAScalarCtx& ctx) const override {
        double v = arg->eval(ctx);
        if (fn == "exp")  return std::exp(v);
        if (fn == "log")  return std::log(max(v, 1e-300));
        if (fn == "sin")  return std::sin(v);
        if (fn == "cos")  return std::cos(v);
        if (fn == "sqrt") return std::sqrt(max(v, 0.0));
        if (fn == "abs")  return std::fabs(v);
        if (fn == "tan")  return std::tan(v);
        throw std::runtime_error("[EMA expr] unknown function: " + fn);
    }
};

struct SCmp : EMAScalarNode {
    std::string op;
    std::unique_ptr<EMAScalarNode> L, R;
    SCmp(std::string o, std::unique_ptr<EMAScalarNode> l, std::unique_ptr<EMAScalarNode> r)
        : op(std::move(o)), L(std::move(l)), R(std::move(r)) {}
    double eval(const EMAScalarCtx& ctx) const override {
        double lv = L->eval(ctx), rv = R->eval(ctx);
        if (op == "==") return lv == rv ? 1.0 : 0.0;
        if (op == "!=") return lv != rv ? 1.0 : 0.0;
        if (op == "<")  return lv <  rv ? 1.0 : 0.0;
        if (op == ">")  return lv >  rv ? 1.0 : 0.0;
        if (op == "<=") return lv <= rv ? 1.0 : 0.0;
        if (op == ">=") return lv >= rv ? 1.0 : 0.0;
        return 0.0;
    }
};

// expr_true if cond else expr_false
struct SIf : EMAScalarNode {
    std::unique_ptr<EMAScalarNode> cond, tval, fval;
    SIf(std::unique_ptr<EMAScalarNode> c,
        std::unique_ptr<EMAScalarNode> t,
        std::unique_ptr<EMAScalarNode> f)
        : cond(std::move(c)), tval(std::move(t)), fval(std::move(f)) {}
    double eval(const EMAScalarCtx& ctx) const override {
        return cond->eval(ctx) != 0.0 ? tval->eval(ctx) : fval->eval(ctx);
    }
};

// ── Parser ────────────────────────────────────────────────────────────────────
class SParser {
    std::vector<STok> toks;
    size_t pos = 0;
    const STok& cur() const { return toks[pos]; }
    STok consume() { return toks[pos++]; }
    bool peek(ST t) const { return toks[pos].t == t; }
    STok expect(ST t) {
        if (toks[pos].t != t) throw std::runtime_error("[EMA expr] unexpected token");
        return toks[pos++];
    }
public:
    explicit SParser(const std::string& s) : toks(stokenize(s)) {}
    std::unique_ptr<EMAScalarNode> parse() {
        auto node = conditional();
        return node;
    }
private:
    // conditional: comparison ('if' conditional 'else' conditional)?
    std::unique_ptr<EMAScalarNode> conditional() {
        auto node = comparison();
        if (peek(ST::IF)) {
            consume();                        // eat 'if'
            auto cond = conditional();
            expect(ST::ELSE);
            auto fval = conditional();
            return std::make_unique<SIf>(std::move(cond), std::move(node), std::move(fval));
        }
        return node;
    }
    // comparison: additive (cmp_op additive)?
    std::unique_ptr<EMAScalarNode> comparison() {
        auto node = additive();
        std::string op;
        if      (peek(ST::EQ))  op = "==";
        else if (peek(ST::NEQ)) op = "!=";
        else if (peek(ST::LE))  op = "<=";
        else if (peek(ST::GE))  op = ">=";
        else if (peek(ST::LT))  op = "<";
        else if (peek(ST::GT))  op = ">";
        if (!op.empty()) {
            consume();
            auto rhs = additive();
            return std::make_unique<SCmp>(op, std::move(node), std::move(rhs));
        }
        return node;
    }
    // additive: multiplicative (('+' | '-') multiplicative)*
    std::unique_ptr<EMAScalarNode> additive() {
        auto node = multiplicative();
        while (peek(ST::PLUS) || peek(ST::MINUS)) {
            char op = (consume().t == ST::PLUS) ? '+' : '-';
            auto rhs = multiplicative();
            node = std::make_unique<SBin>(op, std::move(node), std::move(rhs));
        }
        return node;
    }
    // multiplicative: power (('*' | '/') power)*
    std::unique_ptr<EMAScalarNode> multiplicative() {
        auto node = power();
        while (peek(ST::STAR) || peek(ST::SLASH)) {
            char op = (consume().t == ST::STAR) ? '*' : '/';
            auto rhs = power();
            node = std::make_unique<SBin>(op, std::move(node), std::move(rhs));
        }
        return node;
    }
    // power: unary ('**' unary)*  (right-associative)
    std::unique_ptr<EMAScalarNode> power() {
        auto node = unary();
        if (peek(ST::POWER)) {
            consume();
            auto rhs = power();   // right-recursive → right-associative
            node = std::make_unique<SBin>('^', std::move(node), std::move(rhs));
        }
        return node;
    }
    // unary: ('-' | '+') unary | primary
    std::unique_ptr<EMAScalarNode> unary() {
        if (peek(ST::MINUS)) { consume(); return std::make_unique<SUnary>(unary()); }
        if (peek(ST::PLUS))  { consume(); return unary(); }
        return primary();
    }
    // primary: NUM | func '(' conditional ')' | ID | '(' conditional ')'
    std::unique_ptr<EMAScalarNode> primary() {
        if (peek(ST::NUM)) {
            double v = consume().num;
            return std::make_unique<SNum>(v);
        }
        if (peek(ST::LPAREN)) {
            consume();
            auto node = conditional();
            expect(ST::RPAREN);
            return node;
        }
        if (peek(ST::ID)) {
            std::string id = consume().id;
            if (peek(ST::LPAREN)) {
                consume();
                auto arg = conditional();
                expect(ST::RPAREN);
                return std::make_unique<SFunc>(id, std::move(arg));
            }
            return std::make_unique<SVar>(id);
        }
        throw std::runtime_error("[EMA expr] unexpected token in primary");
    }
};

static std::unique_ptr<EMAScalarNode> compileScalar(const std::string& s) {
    if (s.empty()) return nullptr;
    try {
        SParser p(s);
        return p.parse();
    } catch (const std::exception& e) {
        std::cerr << "[EMA] scalar expr compile error (" << s << "): " << e.what() << "\n";
        return nullptr;
    }
}

// ═════════════════════════════════════════════════════════════════════════════
//  MATRIX MUTATION EVALUATOR
//  Evaluates expressions of the form g(t, f, A0) -> MatCx.
//  Scalar values are broadcast to K×K constant matrices.
//  A0 is the starting coupling matrix for the note.
//  Element-wise arithmetic on matrices.
// ═════════════════════════════════════════════════════════════════════════════

using MatCx = EMAEngine::MatCx;
using VecCx = EMAEngine::VecCx;
using Cx    = EMAEngine::Cx;

static MatCx matScalar(int K, Cx val) {
    return MatCx(K, VecCx(K, val));
}
static MatCx matAdd(const MatCx& a, const MatCx& b) {
    int K = (int)a.size();
    MatCx r(K, VecCx(K));
    for (int i = 0; i < K; ++i) for (int j = 0; j < K; ++j) r[i][j] = a[i][j] + b[i][j];
    return r;
}
static MatCx matSub(const MatCx& a, const MatCx& b) {
    int K = (int)a.size();
    MatCx r(K, VecCx(K));
    for (int i = 0; i < K; ++i) for (int j = 0; j < K; ++j) r[i][j] = a[i][j] - b[i][j];
    return r;
}
static MatCx matMul(const MatCx& a, const MatCx& b) {
    int K = (int)a.size();
    MatCx r(K, VecCx(K));
    for (int i = 0; i < K; ++i) for (int j = 0; j < K; ++j) r[i][j] = a[i][j] * b[i][j];
    return r;
}
static MatCx matDiv(const MatCx& a, const MatCx& b) {
    int K = (int)a.size();
    MatCx r(K, VecCx(K));
    for (int i = 0; i < K; ++i) for (int j = 0; j < K; ++j)
        r[i][j] = (b[i][j] != Cx(0)) ? a[i][j] / b[i][j] : Cx(0);
    return r;
}
static MatCx matPow(const MatCx& a, const MatCx& b) {
    int K = (int)a.size();
    MatCx r(K, VecCx(K));
    for (int i = 0; i < K; ++i) for (int j = 0; j < K; ++j) r[i][j] = std::pow(a[i][j], b[i][j]);
    return r;
}
static MatCx matNeg(const MatCx& a) {
    int K = (int)a.size();
    MatCx r(K, VecCx(K));
    for (int i = 0; i < K; ++i) for (int j = 0; j < K; ++j) r[i][j] = -a[i][j];
    return r;
}
static MatCx matFunc(const MatCx& a, std::function<Cx(Cx)> fn) {
    int K = (int)a.size();
    MatCx r(K, VecCx(K));
    for (int i = 0; i < K; ++i) for (int j = 0; j < K; ++j) r[i][j] = fn(a[i][j]);
    return r;
}

struct EMAMatCtx { double t, f; const MatCx* A0; };

struct EMAMatNode {
    virtual ~EMAMatNode() = default;
    virtual MatCx eval(const EMAMatCtx& ctx) const = 0;
};

struct MNum : EMAMatNode {
    Cx val;
    explicit MNum(Cx v) : val(v) {}
    MatCx eval(const EMAMatCtx& ctx) const override {
        return matScalar((int)ctx.A0->size(), val);
    }
};
struct MVar : EMAMatNode {
    std::string n;
    explicit MVar(std::string s) : n(std::move(s)) {}
    MatCx eval(const EMAMatCtx& ctx) const override {
        int K = (int)ctx.A0->size();
        if (n == "A0") return *ctx.A0;
        if (n == "t")  return matScalar(K, Cx(ctx.t, 0.0));
        if (n == "f")  return matScalar(K, Cx(ctx.f, 0.0));
        if (n == "pi" || n == "PI") return matScalar(K, Cx(M_PI, 0.0));
        throw std::runtime_error("[EMA mut] unknown variable: " + n);
    }
};
struct MBin : EMAMatNode {
    char op;
    std::unique_ptr<EMAMatNode> L, R;
    MBin(char o, std::unique_ptr<EMAMatNode> l, std::unique_ptr<EMAMatNode> r)
        : op(o), L(std::move(l)), R(std::move(r)) {}
    MatCx eval(const EMAMatCtx& ctx) const override {
        auto lv = L->eval(ctx), rv = R->eval(ctx);
        switch (op) {
            case '+': return matAdd(lv, rv);
            case '-': return matSub(lv, rv);
            case '*': return matMul(lv, rv);
            case '/': return matDiv(lv, rv);
            case '^': return matPow(lv, rv);
            default: return lv;
        }
    }
};
struct MUnary : EMAMatNode {
    std::unique_ptr<EMAMatNode> child;
    explicit MUnary(std::unique_ptr<EMAMatNode> c) : child(std::move(c)) {}
    MatCx eval(const EMAMatCtx& ctx) const override { return matNeg(child->eval(ctx)); }
};
struct MFunc : EMAMatNode {
    std::string fn;
    std::unique_ptr<EMAMatNode> arg;
    MFunc(std::string f, std::unique_ptr<EMAMatNode> a) : fn(std::move(f)), arg(std::move(a)) {}
    MatCx eval(const EMAMatCtx& ctx) const override {
        auto v = arg->eval(ctx);
        if (fn == "exp")  return matFunc(v, [](Cx x){ return std::exp(x); });
        if (fn == "log")  return matFunc(v, [](Cx x){ return std::log(x); });
        if (fn == "sin")  return matFunc(v, [](Cx x){ return std::sin(x); });
        if (fn == "cos")  return matFunc(v, [](Cx x){ return std::cos(x); });
        if (fn == "sqrt") return matFunc(v, [](Cx x){ return std::sqrt(x); });
        if (fn == "abs")  return matFunc(v, [](Cx x){ return Cx(std::abs(x), 0.0); });
        throw std::runtime_error("[EMA mut] unknown function: " + fn);
    }
};
struct MIf : EMAMatNode {
    std::unique_ptr<EMAScalarNode> cond;
    std::unique_ptr<EMAMatNode> tval, fval;
    MIf(std::unique_ptr<EMAScalarNode> c,
        std::unique_ptr<EMAMatNode> t,
        std::unique_ptr<EMAMatNode> f)
        : cond(std::move(c)), tval(std::move(t)), fval(std::move(f)) {}
    MatCx eval(const EMAMatCtx& ctx) const override {
        EMAScalarCtx sctx{ctx.t, ctx.f, 0, 0, 0, 0};
        return cond->eval(sctx) != 0.0 ? tval->eval(ctx) : fval->eval(ctx);
    }
};

// ── Matrix mutation parser (reuses same token stream as scalar) ────────────────
class MParser {
    std::vector<STok> toks;
    size_t pos = 0;
    const STok& cur() const { return toks[pos]; }
    STok consume() { return toks[pos++]; }
    bool peek(ST t) const { return toks[pos].t == t; }
    STok expect(ST t) {
        if (toks[pos].t != t) throw std::runtime_error("[EMA mut] unexpected token");
        return toks[pos++];
    }
    // Use the scalar parser for conditions
    SParser sparserForCond(const std::string& dummy) { return SParser(dummy); }
public:
    explicit MParser(const std::string& s) : toks(stokenize(s)) {}
    std::unique_ptr<EMAMatNode> parse() { return mconditional(); }
private:
    // mconditional: mcomparison ('if' scalar_cond 'else' mconditional)?
    std::unique_ptr<EMAMatNode> mconditional() {
        auto node = madditive();
        if (peek(ST::IF)) {
            consume();
            // condition is a scalar expression — collect tokens until 'else'
            // We re-parse the condition from the same token stream by extracting tokens
            // up to 'else'. For simplicity, parse a scalar expr from remaining tokens.
            // Build a string of tokens until ELSE for the condition
            std::string condStr;
            int depth = 0;
            while (pos < toks.size()) {
                const auto& tk = toks[pos];
                if (tk.t == ST::END) break;
                if (tk.t == ST::ELSE && depth == 0) break;
                if (tk.t == ST::LPAREN) ++depth;
                if (tk.t == ST::RPAREN) --depth;
                // reconstruct token as string
                if (tk.t == ST::NUM)  condStr += std::to_string(tk.num);
                else if (tk.t == ST::ID) condStr += tk.id;
                else if (tk.t == ST::PLUS) condStr += "+";
                else if (tk.t == ST::MINUS) condStr += "-";
                else if (tk.t == ST::STAR) condStr += "*";
                else if (tk.t == ST::SLASH) condStr += "/";
                else if (tk.t == ST::POWER) condStr += "**";
                else if (tk.t == ST::LPAREN) condStr += "(";
                else if (tk.t == ST::RPAREN) condStr += ")";
                else if (tk.t == ST::EQ) condStr += "==";
                else if (tk.t == ST::NEQ) condStr += "!=";
                else if (tk.t == ST::LT) condStr += "<";
                else if (tk.t == ST::GT) condStr += ">";
                else if (tk.t == ST::LE) condStr += "<=";
                else if (tk.t == ST::GE) condStr += ">=";
                else if (tk.t == ST::IF) condStr += " if ";
                ++pos;
            }
            expect(ST::ELSE);
            auto cond = compileScalar(condStr);
            if (!cond) cond = std::make_unique<SNum>(0.0);
            auto fval = mconditional();
            return std::make_unique<MIf>(std::move(cond), std::move(node), std::move(fval));
        }
        return node;
    }
    std::unique_ptr<EMAMatNode> madditive() {
        auto node = mmultiplicative();
        while (peek(ST::PLUS) || peek(ST::MINUS)) {
            char op = (consume().t == ST::PLUS) ? '+' : '-';
            auto rhs = mmultiplicative();
            node = std::make_unique<MBin>(op, std::move(node), std::move(rhs));
        }
        return node;
    }
    std::unique_ptr<EMAMatNode> mmultiplicative() {
        auto node = mpower();
        while (peek(ST::STAR) || peek(ST::SLASH)) {
            char op = (consume().t == ST::STAR) ? '*' : '/';
            auto rhs = mpower();
            node = std::make_unique<MBin>(op, std::move(node), std::move(rhs));
        }
        return node;
    }
    std::unique_ptr<EMAMatNode> mpower() {
        auto node = munary();
        if (peek(ST::POWER)) {
            consume();
            auto rhs = mpower();
            node = std::make_unique<MBin>('^', std::move(node), std::move(rhs));
        }
        return node;
    }
    std::unique_ptr<EMAMatNode> munary() {
        if (peek(ST::MINUS)) { consume(); return std::make_unique<MUnary>(munary()); }
        if (peek(ST::PLUS))  { consume(); return munary(); }
        return mprimary();
    }
    std::unique_ptr<EMAMatNode> mprimary() {
        if (peek(ST::NUM)) {
            double v = consume().num;
            return std::make_unique<MNum>(Cx(v, 0.0));
        }
        if (peek(ST::LPAREN)) {
            consume();
            auto node = mconditional();
            expect(ST::RPAREN);
            return node;
        }
        if (peek(ST::ID)) {
            std::string id = consume().id;
            if (peek(ST::LPAREN)) {
                consume();
                auto arg = mconditional();
                expect(ST::RPAREN);
                return std::make_unique<MFunc>(id, std::move(arg));
            }
            return std::make_unique<MVar>(id);
        }
        throw std::runtime_error("[EMA mut] unexpected token in primary");
    }
};

static std::unique_ptr<EMAMatNode> compileMutation(const std::string& s) {
    if (s.empty()) return nullptr;
    try {
        MParser p(s);
        return p.parse();
    } catch (const std::exception& e) {
        std::cerr << "[EMA] mutation expr compile error (" << s << "): " << e.what() << "\n";
        return nullptr;
    }
}

// ═════════════════════════════════════════════════════════════════════════════
//  EMAEngine helpers
// ═════════════════════════════════════════════════════════════════════════════

EMAEngine::EMAEngine() {
    fileBias.fill(0.5f);
    m_levers.fill(0.5f);
    m_levers[(int)Lever::MainDistRel] = 1.0f;
}
EMAEngine::~EMAEngine() { shutdown(); }

const char* EMAEngine::compName(Comp c) {
    switch (c) {
        case Comp::A:       return "A (attack)";
        case Comp::D:       return "D (decay)";
        case Comp::S:       return "S (sustain)";
        case Comp::R:       return "R (release)";
        case Comp::Mut:     return "Mut";
        case Comp::AT:      return "A_T";
        case Comp::Matrix:  return "Matrix";
        case Comp::Tracks:  return "Tracks";
        default:            return "?";
    }
}

void EMAEngine::requestRecache() {
    std::lock_guard<std::mutex> lk(m_recacheMx);
    m_recacheGen.fetch_add(1, std::memory_order_release);
    m_recacheCv.notify_one();
}
void EMAEngine::invalidateCache() { requestRecache(); }





void EMAEngine::setInterpMode(const std::string& mode) {
    interpMode = mode;
    invalidateCache();
}

void EMAEngine::setUseResidual(bool on) {
    useResidual.store(on);
    m_needFullRecache.store(true);   // residual is baked into clones too → rebuild everything
    invalidateCache();               // next render re-synthesises with/without it
}

// Rebuild the light-mutex aux state (lever array size + freq snapshot) from
// emaFiles. Callers hold emaFilesMutex (or run single-threaded in init). Preserves
// existing lever values; appended files get defaults; clear drops everything.
void EMAEngine::syncAux() {
    { std::lock_guard<std::mutex> lk(m_levMx);
      m_lev.resize(emaFiles.size()); }        // grow => default {1.0,0.5}; shrink on clear
    std::lock_guard<std::mutex> lk(m_statusMx);
    m_snap.clear(); m_snap.reserve(emaFiles.size());
    for (auto& ef : emaFiles) {
        FileFreqs ff;
        ff.f.reserve(ef.notes.size());
        for (auto& n : ef.notes) ff.f.push_back(n.freq);
        if (!ff.f.empty()) { ff.lo = ff.f.front(); ff.hi = ff.f.back(); }
        m_snap.push_back(std::move(ff));
    }
    m_fileStatus.assign(emaFiles.size(), (int)NoteStatus::Empty);
}

bool EMAEngine::addEmaRuntime(const std::string& path) {
    EMAFile ef;
    if (!loadEMAFile(path, ef)) {
        std::lock_guard<std::mutex> elk(m_loadErrMx);
        m_lastLoadError = "Could not read the .ema file (missing, bad magic, or corrupt).";
        return false;
    }
    {
        std::unique_lock<std::shared_mutex> lk(emaFilesMutex);
        if (!emaFiles.empty()) {
            std::string why;
            if (!emaCompatible(emaFiles[0], ef, why)) {   // must match the loaded set
                lk.unlock();
                std::lock_guard<std::mutex> elk(m_loadErrMx);
                m_lastLoadError =
                    "This .ema does not match the loaded instrument(s):\n\n    " + why +
                    "\n\nAll loaded .ema files must share the same model structure\n"
                    "(matrix size, A_T, ADSR+mut expressions, sample rate, version).";
                return false;
            }
        }
        emaFiles.push_back(std::move(ef));
        syncAux();
        updateResidualLock();        // mixed-residual set → force residual off + lock
    }
    m_needFullRecache.store(true);   // instrument set changed → rebuild everything
    invalidateCache();               // next press re-synthesises with the new set
    return true;
}

void EMAEngine::clearEmaRuntime() {
    {
        std::unique_lock<std::shared_mutex> lk(emaFilesMutex);
        emaFiles.clear();
        syncAux();
        updateResidualLock();   // nothing loaded → unlock the residual toggle
    }
    m_needFullRecache.store(true);
    invalidateCache();
}

std::vector<EMAEngine::EMAStats> EMAEngine::getStats() const {
    std::shared_lock<std::shared_mutex> lk(emaFilesMutex);
    std::vector<int> status;
    { std::lock_guard<std::mutex> slk(m_statusMx); status = m_fileStatus; }
    std::vector<EMAStats> out;
    for (size_t i = 0; i < emaFiles.size(); ++i) {
        const EMAFile& ef = emaFiles[i];
        EMAStats s;
        size_t slash = ef.path.find_last_of("/\\");
        s.name        = (slash == std::string::npos) ? ef.path : ef.path.substr(slash + 1);
        s.version     = ef.version;
        s.numNotes    = (int)ef.notes.size();
        s.sizeBytes   = ef.fileBytes;
        for (const auto& n : ef.notes) s.ramBytes += noteRamBytes(n);
        s.hasExpr     = ef.has_expression;
        s.hasAT       = ef.has_AT_any;
        s.hasResidual = ef.has_residual;
        for (const auto& n : ef.notes) s.freqs.push_back((float)n.freq);
        if (!s.freqs.empty()) { s.minFreq = s.freqs.front(); s.maxFreq = s.freqs.back(); }
        s.status = (i < status.size()) ? (NoteStatus)status[i] : NoteStatus::Empty;
        out.push_back(std::move(s));
    }
    return out;
}

// ── Multi-file rules: RAM accounting, compatibility, residual lock, detail ────
static std::string emaFreqNote(double hz) {
    if (hz <= 0) return "-";
    int midi = (int)std::lround(69.0 + 12.0 * std::log2(hz / 440.0));
    static const char* nn[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    return std::string(nn[((midi % 12) + 12) % 12]) + std::to_string(midi / 12 - 1);
}

size_t EMAEngine::noteRamBytes(const EMANote& n) {
    size_t b = 0;
    for (const auto& tr : n.tracks)
        b += (tr.amp.size() + tr.freq.size() + tr.phase.size()) * sizeof(float);
    b += n.residual.size() * sizeof(float);
    b += (n.matrix.lambda_real.size() + n.matrix.lambda_imag.size()) * sizeof(float);
    for (const auto& row : n.matrix.A_real) b += row.size() * sizeof(float);
    for (const auto& row : n.matrix.A_imag) b += row.size() * sizeof(float);
    for (const auto& row : n.A0) b += row.size() * sizeof(Cx);
    for (const auto& pb : n.A_basis) for (const auto& row : pb) b += row.size() * sizeof(Cx);
    b += n.expr.mut_c.size() * sizeof(Cx);
    for (int x = 0; x < 4; ++x) for (const auto& row : n.expr.adsr[x]) b += row.size() * sizeof(Cx);
    return b;
}

size_t EMAEngine::getTotalRamBytes() const {
    std::shared_lock<std::shared_mutex> lk(emaFilesMutex);
    size_t b = 0;
    for (const auto& ef : emaFiles) for (const auto& n : ef.notes) b += noteRamBytes(n);
    return b;
}

std::string EMAEngine::getLastLoadError() const {
    std::lock_guard<std::mutex> lk(m_loadErrMx);
    return m_lastLoadError;
}

// Two files can be BLENDED only if their model structure matches. Residual is the
// one allowed exception (handled by updateResidualLock, not here).
bool EMAEngine::emaCompatible(const EMAFile& a, const EMAFile& b, std::string& why) {
    auto fail = [&](const std::string& m){ why = m; return false; };
    if (a.matrix_K    != b.matrix_K)    return fail("matrix K differs ("     + std::to_string(b.matrix_K)     + " vs " + std::to_string(a.matrix_K)     + ")");
    if (a.basisP      != b.basisP)      return fail("A_T basis P differs ("   + std::to_string(b.basisP)       + " vs " + std::to_string(a.basisP)       + ")");
    if (a.sample_rate != b.sample_rate) return fail("sample rate differs ("   + std::to_string(b.sample_rate)  + " vs " + std::to_string(a.sample_rate)  + ")");
    if (a.stft_hop != b.stft_hop || a.stft_win != b.stft_win)
                                        return fail("STFT frame differs (hop/win)");
    if (a.has_expression != b.has_expression)
        return fail(std::string("expressions (ADSR+mut) ") + (b.has_expression ? "present" : "absent")
                    + ", existing is " + (a.has_expression ? "present" : "absent"));
    if (a.has_AT_any != b.has_AT_any)
        return fail(std::string("A_T ") + (b.has_AT_any ? "present" : "absent")
                    + ", existing is " + (a.has_AT_any ? "present" : "absent"));
    if (a.version != b.version)
        return fail("version differs (v" + std::to_string(b.version) + " vs v" + std::to_string(a.version)
                    + ") — log_gain / format mismatch");
    return true;
}

// Residual is usable only when EVERY loaded file has one. Otherwise force it OFF
// and lock the toggle. Call with emaFilesMutex held (or single-threaded).
void EMAEngine::updateResidualLock() {
    if (emaFiles.empty()) { m_residualLocked.store(false); return; }
    bool allHave = true;
    for (const auto& ef : emaFiles) allHave = allHave && ef.has_residual;
    m_residualLocked.store(!allHave);
    if (!allHave) useResidual.store(false);   // can't run residual on a mixed set
}

EMAEngine::EMAFileDetail EMAEngine::getFileDetail(int idx) const {
    std::shared_lock<std::shared_mutex> lk(emaFilesMutex);
    EMAFileDetail d;
    if (idx < 0 || idx >= (int)emaFiles.size()) return d;
    const EMAFile& ef = emaFiles[(size_t)idx];
    size_t slash = ef.path.find_last_of("/\\");
    d.name        = (slash == std::string::npos) ? ef.path : ef.path.substr(slash + 1);
    d.version     = ef.version;
    d.numNotes    = (int)ef.notes.size();
    d.diskBytes   = ef.fileBytes;
    d.hasExpr     = ef.has_expression;
    d.hasAT       = ef.has_AT_any;
    d.hasResidual = ef.has_residual;
    for (const auto& n : ef.notes) {
        NoteDetail nd;
        nd.freq     = n.freq;
        nd.note     = emaFreqNote(n.freq);
        nd.ramBytes = noteRamBytes(n);
        nd.tracks   = (int)n.tracks.size();
        d.ramBytes    += nd.ramBytes;
        d.totalTracks += (size_t)nd.tracks;
        d.notes.push_back(std::move(nd));
    }
    if (!ef.notes.empty()) { d.minFreq = ef.notes.front().freq; d.maxFreq = ef.notes.back().freq; }
    return d;
}

double EMAEngine::midiToFreq(int midi) {
    return 440.0 * std::pow(2.0, (midi - 69) / 12.0);
}

int EMAEngine::noteNameToMidi(const std::string& name) const {
    std::string clean = name;
    if (clean.rfind("note_", 0) == 0) clean = clean.substr(5);
    if (clean.empty()) return 60;
    char p = (char)std::toupper((unsigned char)clean[0]);
    int pc = 0;
    switch (p) {
        case 'C': pc =  0; break; case 'D': pc =  2; break;
        case 'E': pc =  4; break; case 'F': pc =  5; break;
        case 'G': pc =  7; break; case 'A': pc =  9; break;
        case 'B': pc = 11; break; default: return 60;
    }
    size_t idx = 1;
    if (clean.size() > idx && clean[idx] == '#') { ++pc; ++idx; }
    else if (clean.size() > idx && clean[idx] == 'b') { --pc; ++idx; }
    int oct = 4;
    try { if (idx < clean.size()) oct = std::stoi(clean.substr(idx)); } catch (...) {}
    return (oct + 1) * 12 + pc;
}

// ── Matrix exponential: scaling-and-squaring + Taylor series (30 terms) ──────
//  Accurate for any matrix norm (scales down, Taylor, then squares back up).
EMAEngine::MatCx EMAEngine::expm(const MatCx& A) const {
    const int n = (int)A.size();
    if (n == 0) return {};

    // 1-norm
    double norm1 = 0.0;
    for (int j = 0; j < n; ++j) {
        double col = 0.0;
        for (int i = 0; i < n; ++i) col += std::abs(A[i][j]);
        norm1 = max(norm1, col);
    }

    // Scale down: find s so that ||A / 2^s||_1 <= 1
    int s = 0;
    double scaled_norm = norm1;
    while (scaled_norm > 1.0) { scaled_norm /= 2.0; ++s; }

    double sc = std::pow(0.5, s);
    MatCx As(n, VecCx(n));
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
            As[i][j] = A[i][j] * sc;

    // Taylor series: exp(As) for ||As||_1 <= 1  (30 terms is sufficient)
    MatCx result(n, VecCx(n, Cx(0))), term(n, VecCx(n, Cx(0)));
    for (int i = 0; i < n; ++i) result[i][i] = term[i][i] = Cx(1.0);

    for (int k = 1; k <= 30; ++k) {
        MatCx next(n, VecCx(n, Cx(0)));
        for (int i = 0; i < n; ++i)
            for (int l = 0; l < n; ++l)
                if (std::abs(term[i][l]) > 1e-30)
                    for (int j = 0; j < n; ++j)
                        next[i][j] += term[i][l] * As[l][j];
        const double inv_k = 1.0 / k;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                term[i][j]   = next[i][j] * inv_k;
                result[i][j] += term[i][j];
            }
    }

    // Square back: result^(2^s)
    for (int sq = 0; sq < s; ++sq) {
        MatCx r2(n, VecCx(n, Cx(0)));
        for (int i = 0; i < n; ++i)
            for (int l = 0; l < n; ++l)
                if (std::abs(result[i][l]) > 1e-30)
                    for (int j = 0; j < n; ++j)
                        r2[i][j] += result[i][l] * result[l][j];
        result = std::move(r2);
    }
    return result;
}

EMAEngine::MatCx EMAEngine::buildA(const EMAMatrix& m) const {
    int K = m.K;
    MatCx A(K, VecCx(K));
    for (int i = 0; i < K; ++i)
        for (int j = 0; j < K; ++j)
            A[i][j] = Cx(m.A_real[i][j], m.A_imag[i][j]);
    return A;
}

EMAEngine::MatCx EMAEngine::blendMatricesTo(
        const std::vector<std::pair<const EMAMatrix*, double>>& wm, int Kout) const {
    MatCx result(Kout, VecCx(Kout, Cx(0)));
    if (Kout == 0) return result;
    for (auto& [m, w] : wm) {
        int Ks = m->K;
        if (Ks == 0 || w == 0.0) continue;
        // Scale factor: if target is larger, spread the existing entries;
        // if smaller, average them.
        float scale = (float)Kout / (float)Ks;
        int Klim = min(Ks, Kout);
        for (int i = 0; i < Klim; ++i)
            for (int j = 0; j < Klim; ++j)
                result[i][j] += Cx(w * m->A_real[i][j] * scale,
                                   w * m->A_imag[i][j] * scale);
    }
    return result;
}

// Weighted-blend the v3 time-varying matrix block (A0 + P×A_basis) of several
// notes into Kout×Kout, same pad/scale convention as blendMatricesTo. `wn`
// weights should already be renormalised among notes that actually have A_T.
void EMAEngine::blendATTo(const std::vector<std::pair<const EMANote*, double>>& wn,
                          int Kout, int P, MatCx& A0out, std::vector<MatCx>& basisOut) const {
    A0out.assign(Kout, VecCx(Kout, Cx(0)));
    basisOut.assign(P, MatCx(Kout, VecCx(Kout, Cx(0))));
    for (auto& [n, w] : wn) {
        if (!n->has_AT || w == 0.0) continue;
        int Ks = n->K_AT;
        if (Ks == 0) continue;
        float scale = (float)Kout / (float)Ks;
        int Klim = min(Ks, Kout);
        for (int i = 0; i < Klim; ++i)
            for (int j = 0; j < Klim; ++j)
                A0out[i][j] += w * scale * n->A0[i][j];
        int Pn = min(P, (int)n->A_basis.size());
        for (int p = 0; p < Pn; ++p)
            for (int i = 0; i < Klim; ++i)
                for (int j = 0; j < Klim; ++j)
                    basisOut[p][i][j] += w * scale * n->A_basis[p][i][j];
    }
}

std::vector<double> EMAEngine::computeWeights(
        double f_tgt, const std::vector<double>& freqs,
        float distRel, float strict) const {
    int N = (int)freqs.size();
    if (N == 0) return {};
    if (N == 1) return {1.0};

    double log_tgt = std::log(f_tgt);
    std::vector<double> dist(N);
    for (int i = 0; i < N; ++i) dist[i] = std::abs(log_tgt - std::log(freqs[i]));

    // Exact match: give it all weight
    for (int i = 0; i < N; ++i)
        if (dist[i] < 1e-9) { std::vector<double> w(N,0); w[i]=1.0; return w; }

    double direction = (distRel - 0.5) * 2.0;   // +1=prefer close, -1=prefer far
    double sharpness = strict * 10.0;           //  0=equal, 10=winner-takes-all

    std::vector<double> scores(N);
    for (int i = 0; i < N; ++i) scores[i] = -direction * dist[i] * sharpness;

    double maxS = *max_element(scores.begin(), scores.end());
    std::vector<double> w(N);
    double sum = 0;
    for (int i = 0; i < N; ++i) { w[i] = std::exp(scores[i]-maxS); sum += w[i]; }
    for (double& wi : w) wi /= sum;
    return w;
}

// ── Simplex mix from a [0,1] lever: 0->first, 0.5->equal, 1->last ────────────
std::vector<double> EMAEngine::simplexMix(int N, float lever) {
    std::vector<double> w(N, 0.0);
    if (N <= 0) return w;
    if (N == 1) { w[0] = 1.0; return w; }
    const double invN = 1.0 / N;
    if (lever <= 0.5f) {
        double t = 2.0 * (double)lever;            // 0..1
        for (int i = 0; i < N; ++i) w[i] = t * invN;
        w[0] += (1.0 - t);                         // extra mass on FIRST
    } else {
        double t = 2.0 * ((double)lever - 0.5);    // 0..1
        for (int i = 0; i < N; ++i) w[i] = (1.0 - t) * invN;
        w[N-1] += t;                               // extra mass on LAST
    }
    return w;
}

// ═════════════════════════════════════════════════════════════════════════════
//  EXPRESSION BASIS  (must match EMATunerV2.py BASIS_ATOMS / Phi / Wphase)
// ═════════════════════════════════════════════════════════════════════════════
int EMAEngine::basisSize() {
    // 18 complex powers + 4 exp + 4 sin + 4 cos + 1 log = 31
    return 6*3 + 4 + 4 + 4 + 1;
}

void EMAEngine::buildExprBasis(int nf,
                               std::vector<VecCx>& Phi,
                               std::array<std::vector<double>, 4>& Wphase) const {
    static const double powRe[6] = {-3.0, -1.5, -0.5, 0.5, 1.5, 3.0};
    static const double powIm[3] = { 0.0,  2.0,  4.0};
    static const double expR [4] = { 2.0,  5.0, 12.0, 30.0};
    static const double sinF [4] = { 1.0,  2.0,  4.0,  8.0};
    static const double cosF [4] = { 1.0,  2.0,  4.0,  8.0};

    if (nf < 1) nf = 1;
    std::vector<double> t(nf), Lt(nf);
    for (int i = 0; i < nf; ++i) {
        t[i]  = (nf > 1) ? (double)i / (double)(nf - 1) : 0.0;
        double ts = min(1.0, max(1e-2, t[i]));   // t_safe
        Lt[i] = std::log(ts);
    }

    const int P = basisSize();
    Phi.assign(P, VecCx(nf));
    int row = 0;
    auto pushRow = [&](const VecCx& r){ Phi[row++] = r; };

    // complex powers t^n = exp( clamp(re*Lt,-6,6) + i*im*Lt )
    for (int a = 0; a < 6; ++a)
        for (int b = 0; b < 3; ++b) {
            VecCx r(nf);
            for (int i = 0; i < nf; ++i) {
                double re = min(6.0, max(-6.0, powRe[a] * Lt[i]));
                double im = powIm[b] * Lt[i];
                r[i] = std::exp(Cx(re, im));
            }
            pushRow(r);
        }
    // exp(-r t)
    for (int a = 0; a < 4; ++a) { VecCx r(nf);
        for (int i = 0; i < nf; ++i) r[i] = Cx(std::exp(-expR[a]*t[i]), 0.0); pushRow(r); }
    // sin(2pi f t)
    for (int a = 0; a < 4; ++a) { VecCx r(nf);
        for (int i = 0; i < nf; ++i) r[i] = Cx(std::sin(2*M_PI*sinF[a]*t[i]), 0.0); pushRow(r); }
    // cos(2pi f t)
    for (int a = 0; a < 4; ++a) { VecCx r(nf);
        for (int i = 0; i < nf; ++i) r[i] = Cx(std::cos(2*M_PI*cosF[a]*t[i]), 0.0); pushRow(r); }
    // ln(t)
    { VecCx r(nf); for (int i = 0; i < nf; ++i) r[i] = Cx(Lt[i], 0.0); pushRow(r); }

    // normalise each atom to unit max-magnitude (matches Python)
    for (int p = 0; p < P; ++p) {
        double mx = 1e-6;
        for (int i = 0; i < nf; ++i) mx = max(mx, std::abs(Phi[p][i]));
        for (int i = 0; i < nf; ++i) Phi[p][i] /= mx;
    }

    // phase windows (real)
    for (int x = 0; x < 4; ++x) Wphase[x].assign(nf, 0.0);
    for (int i = 0; i < nf; ++i) {
        double tt = t[i];
        Wphase[0][i] = std::exp(-6.0 * tt);
        Wphase[1][i] = std::exp(-std::pow((tt - 0.25) / 0.15, 2.0));
        Wphase[2][i] = std::exp(-std::pow((tt - 0.60) / 0.25, 2.0));
        Wphase[3][i] = std::exp(-std::pow((tt - 1.00) / 0.15, 2.0));
    }
}


// ── Estimate duration (samples) for an extrapolated pitch via log-linear fit ──
int EMAEngine::estimateDuration(double f_tgt) const {
    std::vector<double> X, Y;
    for (auto& ef : emaFiles)
        for (auto& n : ef.notes)
            if (n.n_samples > 0) { X.push_back(std::log(n.freq)); Y.push_back((double)n.n_samples); }
    if (X.empty()) return SAMPLE_RATE;          // 1s fallback
    if (X.size() == 1) return (int)Y[0];

    double mx=0,my=0; for (size_t i=0;i<X.size();++i){ mx+=X[i]; my+=Y[i]; }
    mx/=X.size(); my/=X.size();
    double num=0,den=0;
    for (size_t i=0;i<X.size();++i){ num+=(X[i]-mx)*(Y[i]-my); den+=(X[i]-mx)*(X[i]-mx); }
    double slope = (den>1e-12)? num/den : 0.0;
    double pred  = my + slope*(std::log(f_tgt)-mx);
    // clamp to the observed range ±50% so wild extrapolation can't explode length
    double lo=*min_element(Y.begin(),Y.end()), hi=*max_element(Y.begin(),Y.end());
    pred = min(hi*1.5, max(lo*0.5, pred));
    return max(SAMPLE_RATE/10, (int)std::llround(pred));
}

std::vector<float> EMAEngine::resampleLinear(const std::vector<float>& in, int outLen) {
    std::vector<float> out(max(0, outLen), 0.f);
    int n = (int)in.size();
    if (n == 0 || outLen <= 0) return out;
    if (n == outLen) { std::copy(in.begin(), in.end(), out.begin()); return out; }
    double step = (double)(n - 1) / (double)max(1, outLen - 1);
    for (int i = 0; i < outLen; ++i) {
        double src = i * step;
        int i0 = (int)src; int i1 = min(i0 + 1, n - 1);
        float fr = (float)(src - i0);
        out[i] = in[i0] + (in[i1] - in[i0]) * fr;
    }
    return out;
}

float EMAEngine::evalScalar(const EMAScalarNode* node, double t, double f, int k) const {
    if (!node) return 0.0f;
    EMAScalarCtx ctx{t, f, dfltA, dfltD, dfltS, dfltR, k};
    return (float)node->eval(ctx);
}

EMAEngine::MatCx EMAEngine::evalMutation(double t, double f, const MatCx& A0) const {
    if (!compiledMut) return A0;
    EMAMatCtx ctx{t, f, &A0};
    return compiledMut->eval(ctx);
}

float EMAEngine::adsrEnv(float envTime, float relTime, bool released,
                          float relAmp, float A, float D, float S, float R) {
    if (!released) {
        if (A > 0 && envTime < A) return envTime / A;
        float td = envTime - A;
        if (D > 0 && td < D) return 1.0f - (1.0f - S) * (td / D);
        return S;
    } else {
        if (R <= 0 || relTime >= R) return 0.0f;
        return relAmp * (1.0f - relTime / R);
    }
}

// ═════════════════════════════════════════════════════════════════════════════
//  EMA FILE LOADER
// ═════════════════════════════════════════════════════════════════════════════

bool EMAEngine::loadEMAFile(const std::string& path, EMAFile& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { std::cerr << "[EMA] Cannot open: " << path << "\n"; return false; }

    auto readU32 = [&]{ uint32_t v; f.read((char*)&v, 4); return v; };
    auto readF32 = [&]{ float    v; f.read((char*)&v, 4); return v; };
    auto readF64 = [&]{ double   v; f.read((char*)&v, 8); return v; };
    auto readBool= [&]{ uint8_t  v; f.read((char*)&v, 1); return (bool)v; };

    char magic[5] = {};
    f.read(magic, 4);
    if (std::string(magic, 4) != "EMAv") {
        std::cerr << "[EMA] Bad magic: " << path << "\n"; return false;
    }

    out.version       = (int)readU32();
    out.sample_rate   = (int)readU32();
    out.stft_hop      = (int)readU32();
    out.stft_win      = (int)readU32();
    out.matrix_K      = (int)readU32();
    out.has_residual  = readBool();
    // v2 adds: global expression flag + basis size P
    if (out.version >= 2) {
        out.has_expression = readBool();
        if (out.version >= 3) (void)readBool();   // v3 global USE_A_T flag (consume to stay aligned)
        out.basisP         = (int)readU32();
    } else {
        out.has_expression = false;
        out.basisP         = 0;
    }
    out.path          = path;
    uint32_t num_notes = readU32();
    out.notes.resize(num_notes);

    const int P = out.basisP;
    auto readCxVec = [&](int n) {                  // n complex64 (re,im interleaved)
        std::vector<Cx> v(n);
        std::vector<float> tmp(2 * n);
        if (n > 0) f.read((char*)tmp.data(), 2 * n * 4);
        for (int i = 0; i < n; ++i) v[i] = Cx(tmp[2*i], tmp[2*i+1]);
        return v;
    };

    for (auto& note : out.notes) {
        note.freq      = readF64();
        note.duration  = readF64();
        note.peak      = readF32();
        note.log_gain  = (out.version >= 4) ? readF32() : 0.0f;   // v4: model scale
        note.n_samples = (int)readU32();

        uint32_t nt = readU32();
        note.tracks.resize(nt);
        for (auto& tr : note.tracks) {
            tr.start_frame = (int)readU32();
            tr.end_frame   = (int)readU32();
            uint32_t nf    = readU32();
            tr.amp  .resize(nf); f.read((char*)tr.amp  .data(), nf*4);
            tr.freq .resize(nf); f.read((char*)tr.freq .data(), nf*4);
            tr.phase.resize(nf); f.read((char*)tr.phase.data(), nf*4);
        }

        int K = out.matrix_K;
        note.matrix.K = K;
        note.matrix.lambda_real.resize(K); f.read((char*)note.matrix.lambda_real.data(), K*4);
        note.matrix.lambda_imag.resize(K); f.read((char*)note.matrix.lambda_imag.data(), K*4);
        note.matrix.A_real.assign(K, std::vector<float>(K));
        note.matrix.A_imag.assign(K, std::vector<float>(K));
        for (int r = 0; r < K; ++r) f.read((char*)note.matrix.A_real[r].data(), K*4);
        for (int r = 0; r < K; ++r) f.read((char*)note.matrix.A_imag[r].data(), K*4);

        // FM block (current exporter always writes a rate count; data only if >0).
        uint32_t fmRates = readU32();
        if (fmRates > 0) f.seekg((std::streamoff)K * fmRates * 2 * 4, std::ios::cur);  // skip fm_amp+fm_phase

        uint32_t nr = readU32();
        if (nr > 0) { note.residual.resize(nr); f.read((char*)note.residual.data(), nr*4); }

        // ── v2 per-note expression block ───────────────────────────────────
        if (out.version >= 2) {
            bool hasE = readBool();
            note.has_expr = hasE;
            if (hasE) {
                uint32_t Ke = readU32();                     // adsr_c track count
                note.expr.K = (int)Ke;
                note.expr.mut_c = readCxVec(P);              // 2*P floats
                for (int x = 0; x < 4; ++x) {
                    note.expr.adsr[x].assign(Ke, std::vector<Cx>(P));
                    for (uint32_t k = 0; k < Ke; ++k)
                        note.expr.adsr[x][k] = readCxVec(P); // 2*P floats each
                }
                // A_T block (v3): time-varying matrix A(t)=A0+Σ_p A_basis[p]·Φ[p](t).
                // The Python A_T model synthesised with THIS and measured the residual
                // against it, so we LOAD it and use it at playback (renderNoteDry).
                if (out.version >= 3) {
                    bool hasAT = readBool();
                    if (hasAT) {
                        uint32_t Kat = readU32();
                        note.has_AT = true;
                        note.K_AT   = (int)Kat;
                        // A0_real (Kat×Kat f32, row-major), then A0_imag (Kat×Kat f32)
                        std::vector<float> a0r((size_t)Kat*Kat), a0i((size_t)Kat*Kat);
                        if (Kat > 0) {
                            f.read((char*)a0r.data(), (std::streamsize)Kat*Kat*4);
                            f.read((char*)a0i.data(), (std::streamsize)Kat*Kat*4);
                        }
                        note.A0.assign(Kat, std::vector<Cx>(Kat));
                        for (uint32_t i = 0; i < Kat; ++i)
                            for (uint32_t j = 0; j < Kat; ++j)
                                note.A0[i][j] = Cx(a0r[i*Kat+j], a0i[i*Kat+j]);
                        // A_basis: P × Kat × Kat complex64 (re,im interleaved), p-major
                        note.A_basis.assign(P, std::vector<std::vector<Cx>>(
                                               Kat, std::vector<Cx>(Kat)));
                        std::vector<float> ab((size_t)2*Kat*Kat);
                        for (int p = 0; p < P; ++p) {
                            if (Kat > 0) f.read((char*)ab.data(), (std::streamsize)2*Kat*Kat*4);
                            for (uint32_t i = 0; i < Kat; ++i)
                                for (uint32_t j = 0; j < Kat; ++j) {
                                    size_t b = (size_t)(i*Kat+j)*2;
                                    note.A_basis[p][i][j] = Cx(ab[b], ab[b+1]);
                                }
                        }
                    }
                }
            }
        }
    }

    std::sort(out.notes.begin(), out.notes.end(),
              [](const EMANote& a, const EMANote& b){ return a.freq < b.freq; });

    for (const auto& n : out.notes) if (n.has_AT) { out.has_AT_any = true; break; }

    // record on-disk size for the stats window
    std::ifstream sz(path, std::ios::binary | std::ios::ate);
    out.fileBytes = sz ? (size_t)sz.tellg() : 0;

    std::cout << "[EMA] Loaded " << num_notes << " notes from " << path
              << "  (v" << out.version
              << (out.has_expression ? ", expressions" : "") << ")\n";
    return true;
}

// ═════════════════════════════════════════════════════════════════════════════
//  FAST FLAT-ARRAY MATRIX EXPONENTIAL
//
//  Uses pre-allocated workspace vectors so zero heap allocation occurs
//  inside the Taylor loop.  All inputs/outputs are K*K flat row-major arrays.
// ═════════════════════════════════════════════════════════════════════════════

static void matmul_flat(const EMAEngine::Cx* __restrict A,
                        const EMAEngine::Cx* __restrict B,
                              EMAEngine::Cx* __restrict C, int n) {
    std::fill(C, C + n*n, EMAEngine::Cx(0));
    for (int i = 0; i < n; ++i)
        for (int l = 0; l < n; ++l) {
            EMAEngine::Cx a = A[i*n+l];
            if (a.real() == 0.0 && a.imag() == 0.0) continue;
            for (int j = 0; j < n; ++j)
                C[i*n+j] += a * B[l*n+j];
        }
}

// ws_term, ws_next, ws_As must each be pre-allocated with at least n*n elements.
// result must be pre-allocated with at least n*n elements.
static void expm_fast(const EMAEngine::Cx* Ain,
                      EMAEngine::Cx* result,
                      EMAEngine::Cx* ws_term,
                      EMAEngine::Cx* ws_next,
                      EMAEngine::Cx* ws_As, int n) {
    // 1-norm for scaling
    double norm1 = 0.0;
    for (int j = 0; j < n; ++j) {
        double col = 0.0;
        for (int i = 0; i < n; ++i) col += std::abs(Ain[i*n+j]);
        norm1 = max(norm1, col);
    }
    int s = 0;
    for (double sn = norm1; sn > 1.0; sn *= 0.5) ++s;
    double sc = std::pow(0.5, s);

    for (int i = 0; i < n*n; ++i) ws_As[i] = Ain[i] * sc;

    std::fill(result,  result  + n*n, EMAEngine::Cx(0));
    std::fill(ws_term, ws_term + n*n, EMAEngine::Cx(0));
    for (int i = 0; i < n; ++i) result[i*n+i] = ws_term[i*n+i] = 1.0;

    for (int k = 1; k <= 20; ++k) {
        matmul_flat(ws_term, ws_As, ws_next, n);
        const double inv_k = 1.0 / k;
        for (int i = 0; i < n*n; ++i) {
            ws_term[i] = ws_next[i] * inv_k;
            result[i] += ws_term[i];
        }
    }
    for (int sq = 0; sq < s; ++sq) {
        matmul_flat(result, result, ws_next, n);
        std::copy(ws_next, ws_next + n*n, result);
    }
}

// ═════════════════════════════════════════════════════════════════════════════
//  CORE SYNTHESIS — TRUE TRACK-COUPLED MATRIX DERIVATIVE  (optimised)
//
//  Key optimisation over the naive version:
//   • Flat row-major arrays instead of vector-of-vectors → cache-friendly,
//     no per-row heap allocation.
//   • Frequency → exp(A·s) cache: each unique float32 frequency value in the
//     note produces exactly ONE matrix-exp call. Piano partials are nearly
//     constant in frequency, so the ~K×n_frames naive calls collapse to a few
//     hundred unique computations per note.
//   • Pre-allocated workspace passed into expm_fast: zero heap allocation
//     inside the Taylor/squaring loop.
// ═════════════════════════════════════════════════════════════════════════════

std::vector<float> EMAEngine::renderNoteDry(
        const EMANote& note, const MatCx& A, const EMAExpr* expr,
        double freq_scale, double f_mut) const {
    if (f_mut < 0.0) f_mut = note.freq;

    const int T    = note.n_samples;
    const int hop  = emaFiles[0].stft_hop;
    const float SR = (float)emaFiles[0].sample_rate;

    // ── Select top-K tracks by peak amplitude ─────────────────────────────────
    const int K = (int)A.size();
    std::vector<const EMATrack*> sorted_tracks;
    sorted_tracks.reserve(note.tracks.size());
    for (const auto& tr : note.tracks) sorted_tracks.push_back(&tr);
    std::sort(sorted_tracks.begin(), sorted_tracks.end(),
              [](const EMATrack* a, const EMATrack* b){
                  return *max_element(a->amp.begin(), a->amp.end()) >
                         *max_element(b->amp.begin(), b->amp.end()); });
    const int Ka = min(K, (int)sorted_tracks.size());
    sorted_tracks.resize(Ka);
    if (Ka == 0) return std::vector<float>(T, 0.f);

    // ── Build global frame grid ────────────────────────────────────────────────
    int n_frames = 0;
    for (auto* tr : sorted_tracks)
        n_frames = max(n_frames, tr->start_frame + (int)tr->amp.size() - 1 + 1);
    ++n_frames;

    // Flat row-major buffers: index = k*n_frames + f
    std::vector<float> amp_buf (Ka * n_frames, 0.f);
    std::vector<float> freq_buf(Ka * n_frames, 1.f);

    for (int k = 0; k < Ka; ++k) {
        const EMATrack* tr = sorted_tracks[k];
        int sf = tr->start_frame, nf = (int)tr->amp.size();
        float mean_f = 0.f;
        for (float v : tr->freq) mean_f += v;
        mean_f = max(1.f, mean_f / (float)nf);

        for (int f = 0; f < n_frames; ++f) freq_buf[k*n_frames+f] = mean_f;
        for (int fl = 0; fl < nf; ++fl) {
            int f = sf + fl;
            if (f < n_frames) {
                amp_buf [k*n_frames+f] = tr->amp[fl];
                freq_buf[k*n_frames+f] = max(tr->freq[fl], 1.f);
            }
        }
    }

    // ── Coupled amplitude computation ─────────────────────────────────────────
    // Flat A matrix (Km×Km) — built once, reused for every cache miss.
    const int Km = Ka;   // effective matrix size ≤ K
    std::vector<Cx> A_flat(Km*Km);
    for (int i = 0; i < Km; ++i)
        for (int j = 0; j < Km; ++j)
            A_flat[i*Km+j] = A[i][j];

    // Pre-allocated workspace for expm_fast — NO per-call heap allocation.
    std::vector<Cx> ws_B(Km*Km), ws_M(Km*Km),
                    ws_term(Km*Km), ws_next(Km*Km), ws_As(Km*Km);

    // Flat coupled-amplitude array: ca[k*n_frames + f]
    std::vector<Cx> ca(Ka * n_frames, Cx(0));

    // ── Trained expression (v2): mut(t) scales the matrix exponent, env_k(t)
    //    shapes the post-matrix complex amplitude.  Identity when absent. ──────
    const bool exprOn = (expr && expr->valid());
    const bool atOn   = (note.has_AT && useAT && !note.A0.empty());
    std::vector<Cx>  mutv(n_frames, Cx(1.0, 0.0));         // mut(t)  per frame
    std::vector<Cx>  env(Ka * n_frames, Cx(1.0, 0.0));     // env_k(t) per (k,f)
    // The 31-atom basis Φ is shared by the expression env AND the time-varying A(t).
    std::vector<VecCx> Phi;
    std::array<std::vector<double>, 4> Wphase;
    if (exprOn || atOn) buildExprBasis(n_frames, Phi, Wphase);
    if (exprOn) {
        const int P = (int)Phi.size();
        // mut(t) = 1 + Σ_p mut_c[p]·Phi[p][f]
        int pm = min((int)expr->mut_c.size(), P);
        for (int f = 0; f < n_frames; ++f) {
            Cx acc(0);
            for (int p = 0; p < pm; ++p) acc += expr->mut_c[p] * Phi[p][f];
            mutv[f] = Cx(1.0, 0.0) + acc;
        }
        // env_k(t) = exp( clampRe( Σ_x (Σ_p adsr[x][k][p]·Phi[p][f]) · Wphase[x][f] ) , im )
        int Ke = min(Ka, expr->K);
        for (int k = 0; k < Ke; ++k)
            for (int f = 0; f < n_frames; ++f) {
                Cx logenv(0);
                for (int x = 0; x < 4; ++x) {
                    Cx g(0);
                    int pp = min((int)expr->adsr[x][k].size(), P);
                    for (int p = 0; p < pp; ++p) g += expr->adsr[x][k][p] * Phi[p][f];
                    logenv += g * Wphase[x][f];
                }
                double re = std::clamp(logenv.real(), -4.0, 4.0);
                env[k*n_frames+f] = std::exp(Cx(re, logenv.imag()));
            }
    }

    // exp(A·z) cache keyed on the quantised complex exponent-scalar z = mut(t)·s.
    auto packKey = [](double zr, double zi) -> uint64_t {
        int32_t a = (int32_t)std::llround(zr * 1000.0);
        int32_t b = (int32_t)std::llround(zi * 1000.0);
        return ((uint64_t)(uint32_t)a << 32) | (uint32_t)b;
    };

    if (atOn) {
        // ── A_T PATH: time-varying matrix A_time[f] = A0 + Σ_p A_basis[p]·Φ[p][f].
        //   Python evaluates this EVERY frame. We do too now (STRIDE=1) for exact
        //   1-1 reproduction — a coarser stride made A(t) an approximation, and since
        //   residual = target − exact_model, any approximation leaks a ghost onto the
        //   clone. Correctness first; the background parallel fill + AVX absorb the cost.
        //
        //   FUTURE (m_atEigen, opt-in — see setAtEigen): the bottleneck is one expm per
        //   (frame,track). With an eigendecomposition A_time[f] = V·Λ·V⁻¹ we could do
        //   ONE decomposition per frame, then per track just
        //        b = V⁻¹·amp[:,f];   ca[i] = Σ_m V[i,m]·exp(λ_m·z_i)·b[m]
        //   i.e. K scalar exps + O(K²) instead of a full expm — ~K× faster. Deliberately
        //   NOT wired to a hand-rolled solver here: (1) a general complex eigensolver
        //   shipped untested can diverge/crash, and (2) this path drops the element-wise
        //   clamp(Re(A·z),±4) the Taylor path applies, so it is NOT bit-identical (it
        //   changes the model, not just rounding). Correct way: add the Eigen library
        //   (header-only, vcpkg) and use Eigen::ComplexEigenSolver, then A/B by ear.
        //   Until then the toggle is a no-op and this exact Taylor path always runs.
        const int Kat = note.K_AT;
        const int Pat = min((int)Phi.size(), (int)note.A_basis.size());
        const int STRIDE = 1;   // exact A(t) per frame → 1-1 with Python
        std::vector<Cx> block(Km * Km);
        std::unordered_map<uint64_t, std::vector<Cx>> cache;
        cache.reserve(256);
        int blockAt = -1;
        for (int f = 0; f < n_frames; ++f) {
            const int bs = (f / STRIDE) * STRIDE;
            if (bs != blockAt) {                    // entered a new A(t) block
                blockAt = bs;
                cache.clear();
                for (int p = 0; p < Km; ++p)
                    for (int q = 0; q < Km; ++q) {
                        Cx a = (p < Kat && q < Kat) ? note.A0[p][q] : Cx(0.0, 0.0);
                        if (p < Kat && q < Kat)
                            for (int b = 0; b < Pat; ++b) a += note.A_basis[b][p][q] * Phi[b][bs];
                        block[p*Km+q] = a;
                    }
            }
            for (int i = 0; i < Ka; ++i) {
                double omega = max(2.0*M_PI*(double)freq_buf[i*n_frames+f], 1.0);
                Cx z = mutv[f] * Cx(std::log(omega), M_PI/2.0);
                uint64_t qk = packKey(z.real(), z.imag());
                auto it = cache.find(qk);
                const Cx* M;
                if (it == cache.end()) {
                    for (int idx = 0; idx < Km*Km; ++idx) {
                        Cx b = block[idx] * z;
                        ws_B[idx] = Cx(std::clamp(b.real(), -4.0, 4.0), b.imag());
                    }
                    expm_fast(ws_B.data(), ws_M.data(),
                              ws_term.data(), ws_next.data(), ws_As.data(), Km);
                    M = cache.emplace(qk, ws_M).first->second.data();
                } else {
                    M = it->second.data();
                }
                Cx cval(0);
                for (int j = 0; j < Km; ++j)
                    cval += M[i*Km+j] * (double)amp_buf[j*n_frames+f];
                ca[i*n_frames+f] = cval * env[i*n_frames+f];
            }
        }

    } else if (!compiledMut || exprOn) {
        // ── FAST PATH: cache exp(A·z), z = mut(t)·s, keyed on quantised z ──────
        //  z = mut(t)·(ln ω + iπ/2).  When there is no expression mut(t)=1 and z
        //  depends only on ω (imag const) → the cache collapses exactly as before.
        //  With an expression, mut(t) varies per frame so z varies per (k,f); the
        //  quantised (re,im) key still collapses the many duplicates efficiently.
        std::vector<uint64_t> qkey(Ka * n_frames);
        std::vector<Cx>       zval(Ka * n_frames);
        for (int k = 0; k < Ka; ++k)
            for (int f = 0; f < n_frames; ++f) {
                double omega = max(2.0 * M_PI * (double)freq_buf[k*n_frames+f], 1.0);
                Cx s_if(std::log(omega), M_PI / 2.0);
                Cx z = mutv[f] * s_if;
                zval[k*n_frames+f] = z;
                qkey[k*n_frames+f] = packKey(z.real(), z.imag());
            }

        std::unordered_map<uint64_t, std::vector<Cx>> freq_cache;
        freq_cache.reserve(512);

        for (int kf = 0; kf < Ka * n_frames; ++kf) {
            uint64_t qk = qkey[kf];
            if (freq_cache.count(qk)) continue;
            Cx z = zval[kf];
            for (int idx = 0; idx < Km*Km; ++idx) {
                Cx b = A_flat[idx] * z;
                ws_B[idx] = Cx(std::clamp(b.real(), -4.0, 4.0), b.imag());
            }
            expm_fast(ws_B.data(), ws_M.data(),
                      ws_term.data(), ws_next.data(), ws_As.data(), Km);
            freq_cache.emplace(qk, ws_M);
        }

        for (int f = 0; f < n_frames; ++f) {
            for (int i = 0; i < Ka; ++i) {
                const Cx* M = freq_cache[qkey[i*n_frames+f]].data();
                Cx cval(0);
                for (int j = 0; j < Km; ++j)
                    cval += M[i*Km+j] * (double)amp_buf[j*n_frames+f];
                ca[i*n_frames+f] = cval * env[i*n_frames+f];
            }
        }

    } else {
        // ── SLOW PATH (mutation): per-frame matrix, pre-allocated workspace ─────
        for (int f = 0; f < n_frames; ++f) {
            double t_f = (note.n_samples > 0)
                       ? std::clamp((double)(f*hop)/(double)note.n_samples, 0.0, 1.0)
                       : 0.0;
            MatCx A_f = evalMutation(t_f, f_mut, A);
            int Kf = min(Ka, (int)A_f.size());

            for (int i = 0; i < Ka; ++i) {
                double omega = max(2.0*M_PI*(double)freq_buf[i*n_frames+f], 1.0);
                Cx s_if(std::log(omega), M_PI/2.0);

                for (int p = 0; p < Kf; ++p)
                    for (int q = 0; q < Kf; ++q) {
                        Cx b = A_f[p][q] * s_if;
                        ws_B[p*Kf+q] = Cx(std::clamp(b.real(),-4.0,4.0), b.imag());
                    }
                expm_fast(ws_B.data(), ws_M.data(),
                          ws_term.data(), ws_next.data(), ws_As.data(), Kf);

                Cx cval(0);
                for (int j = 0; j < Kf; ++j)
                    cval += ws_M[i*Kf+j] * (double)amp_buf[j*n_frames+f];
                ca[i*n_frames+f] = cval * env[i*n_frames+f];
            }
        }
    }

    // ── Synthesize ────────────────────────────────────────────────────────────
    std::vector<float> out(T, 0.f);
    const float FADE = (float)(hop * 2);

    // 1-1 WITH PYTHON: Python's forward() is exactly  Σ ca_interp · fade · sinusoid
    // — the amplitude envelope is ALREADY in the track amplitudes and the trained
    // expression env (both baked into `ca`). It applies NO extra ADSR. So by default
    // we apply none either; multiplying by a synth-loop ADSR here would double-
    // envelope and (because residual = target − model) leave a re-enveloped GHOST of
    // the signal on top of the clone → the "other-room / electronic" artifact.
    // Only shape if the user *explicitly* provided a/d/s/r expressions.
    const bool shapeADSR = (compiledA || compiledD || compiledS || compiledR);

    for (int k = 0; k < Ka; ++k) {
        const EMATrack* tr = sorted_tracks[k];
        int sf = tr->start_frame, nf = (int)tr->amp.size();
        if (nf < 2) continue;

        float Ak = 0.f, Dk = 0.f, Sk = 1.f;
        if (shapeADSR) {
            Ak = compiledA ? evalScalar(compiledA.get(), 0.0, f_mut, k) : dfltA;
            Dk = compiledD ? evalScalar(compiledD.get(), 0.0, f_mut, k) : dfltD;
            Sk = compiledS ? evalScalar(compiledS.get(), 0.0, f_mut, k) : dfltS;
            Ak = max(0.f, Ak); Dk = max(0.f, Dk); Sk = std::clamp(Sk, 0.f, 1.f);
        }

        const int t_birth = sf * hop;
        const int t_death = (sf + nf - 1) * hop;
        float phase = tr->phase[0];

        for (int fl = 0; fl < nf - 1; ++fl) {
            const int fg    = sf + fl;
            const int seg_s = fg * hop;
            int       seg_e = (fg + 1) * hop;
            if (seg_s >= T) break;
            seg_e = min(seg_e, T);

            const float ca_r0 = (float)ca[k*n_frames+fg].real();
            const float ca_i0 = (float)ca[k*n_frames+fg].imag();
            const float ca_r1 = (fg+1 < n_frames) ? (float)ca[k*n_frames+fg+1].real() : 0.f;
            const float ca_i1 = (fg+1 < n_frames) ? (float)ca[k*n_frames+fg+1].imag() : 0.f;

            const float df = tr->freq[fl+1] - tr->freq[fl];
            const float f0 = tr->freq[fl];

            for (int h = 0, gs = seg_s; gs < seg_e; ++h, ++gs) {
                const float alpha  = (float)h * (1.f / (float)hop);
                const float amp_r  = ca_r0 + (ca_r1 - ca_r0) * alpha;
                const float amp_i  = ca_i0 + (ca_i1 - ca_i0) * alpha;
                const float freq_h = (f0 + df * alpha) * (float)freq_scale;

                const float dist_b = (float)(gs - t_birth);
                const float dist_d = (float)(t_death - gs);
                const float fade   = std::clamp(dist_b / FADE, 0.f, 1.f)
                                   * std::clamp(dist_d / FADE, 0.f, 1.f);

                const float env_k = shapeADSR
                    ? adsrEnv((float)gs / SR, 0.f, false, 0.f, Ak, Dk, Sk, 1.f)
                    : 1.0f;   // faithful: no extra envelope (matches Python)
                phase += 2.f * (float)M_PI * freq_h / SR;
                out[gs] += fade * env_k * (amp_r * std::cosf(phase)
                                         - amp_i * std::sinf(phase));
            }
        }
    }

    // Residual is added separately by the caller (so the three lever-pairs can
    // weight tracks / expressions / residual independently).
    for (float& s : out) s *= note.peak;
    return out;
}

// ── Add a note's residual (optionally pitch-shifted), scaled by `weight` ──────
void EMAEngine::addResidual(std::vector<float>& out, const EMANote& note,
                            double freq_scale, float weight) const {
    if (!useResidual || note.residual.empty() || weight == 0.f) return;
    const int T  = (int)out.size();
    const float pk = note.peak * weight;
    const bool isClone = std::fabs(freq_scale - 1.0) < 1e-9;

    if (isClone) {
        const int rl = min((int)note.residual.size(), T);
        for (int i = 0; i < rl; ++i) out[i] += note.residual[i] * pk;
    } else if (useResidualInterpolation) {
        // Resample residual by freq_scale so its harmonics match the target pitch.
        const int rsz = (int)note.residual.size();
        for (int i = 0; i < T; ++i) {
            double src = (double)i / freq_scale;
            const int i0 = (int)src;
            if (i0 >= rsz) break;
            const int i1 = min(i0 + 1, rsz - 1);
            const float frac = (float)(src - i0);
            out[i] += (note.residual[i0]
                      + (note.residual[i1] - note.residual[i0]) * frac) * pk;
        }
    }
}

// ── wav_others: the partials Python did NOT matrix-couple (rank > matrix_K).
//    Python synthesises them as PLAIN real sinusoids (amp·fade·sin, phase
//    integrated from phase[0]) and adds them AFTER the gain — so here: peak·weight,
//    no log_gain. Exact port of synthesize_from_tracks() for tracks[Ktop:]. ───────
void EMAEngine::addOthers(std::vector<float>& out, const EMANote& note,
                          double freq_scale, float weight) const {
    if (weight == 0.f) return;
    const int nTracks = (int)note.tracks.size();
    const int Ktop = min(note.matrix.K, nTracks);   // Python's top_K = matrix_K
    if (nTracks <= Ktop) return;                     // every partial is already top-K

    // Same ranking Python uses: by peak amplitude, descending.
    std::vector<const EMATrack*> tk;
    tk.reserve(nTracks);
    for (auto& tr : note.tracks) tk.push_back(&tr);
    std::sort(tk.begin(), tk.end(), [](const EMATrack* a, const EMATrack* b){
        return *max_element(a->amp.begin(), a->amp.end()) >
               *max_element(b->amp.begin(), b->amp.end()); });

    const int   T    = (int)out.size();
    const float SR   = (float)emaFiles[0].sample_rate;
    const int   hop  = emaFiles[0].stft_hop;
    const float FADE = (float)(hop * 2);
    const float pk   = note.peak * weight;

    for (int idx = Ktop; idx < nTracks; ++idx) {
        const EMATrack* tr = tk[idx];
        const int nf = (int)tr->amp.size();
        if (nf < 2) continue;
        const int sf = tr->start_frame;
        const int t_birth = sf * hop;
        const int t_death = (sf + nf - 1) * hop;
        float phase = tr->phase[0];
        for (int fl = 0; fl < nf - 1; ++fl) {
            const int seg_s = (sf + fl) * hop;
            int       seg_e = (sf + fl + 1) * hop;
            if (seg_s >= T) break;
            seg_e = min(seg_e, T);
            const float a0 = tr->amp[fl], a1 = tr->amp[fl + 1];
            const float f0 = tr->freq[fl], df = tr->freq[fl + 1] - tr->freq[fl];
            for (int h = 0, gs = seg_s; gs < seg_e; ++h, ++gs) {
                const float alpha  = (float)h * (1.f / (float)hop);
                const float amp    = a0 + (a1 - a0) * alpha;
                const float freq_h = (f0 + df * alpha) * (float)freq_scale;
                const float dist_b = (float)(gs - t_birth);
                const float dist_d = (float)(t_death - gs);
                const float fade   = std::clamp(dist_b / FADE, 0.f, 1.f)
                                   * std::clamp(dist_d / FADE, 0.f, 1.f);
                phase += 2.f * (float)M_PI * freq_h / SR;
                out[gs] += pk * fade * amp * std::sinf(phase);
            }
        }
    }
}

// ═════════════════════════════════════════════════════════════════════════════
//  renderBlended: assemble ONE synthetic note whose every component (matrix, A_T,
//  mut, a, d, s, r, tracks) is a weighted blend across ALL candidate notes — each
//  component using ITS OWN weight vector — then render that synthetic note a SINGLE
//  time. One expensive render per target pitch instead of one-per-neighbour, which
//  is what keeps polyphony affordable. Residual (the leftover of the same track
//  decomposition) rides the Tracks weight and is added per-candidate afterwards.
// ═════════════════════════════════════════════════════════════════════════════

std::vector<float> EMAEngine::renderBlended(
        const std::vector<Cand>& cands, double f_tgt,
        const std::array<std::vector<double>, kNumComp>& W) const {
    const int NC = (int)cands.size();
    if (NC == 0) return {};
    const int hop = emaFiles[0].stft_hop;

    // Tracks-dominant candidate defines the target geometry (length / frame grid).
    int dom = 0; double best = -1.0;
    for (int c = 0; c < NC; ++c)
        if (W[(int)Comp::Tracks][c] > best) { best = W[(int)Comp::Tracks][c]; dom = c; }
    const EMANote& domN = *cands[dom].note;

    // Matrix size to blend into (also the synthetic track count).
    int Kout = domN.matrix.K;
    for (int c = 0; c < NC; ++c)
        if (cands[c].note->has_AT) Kout = max(Kout, cands[c].note->K_AT);
    if (Kout <= 0) {
        // No matrix at all → every partial is "others" (plain sinusoids). Render
        // those + residual (never silence — this was the "cloned note is silent" bug,
        // where the early return skipped both).
        std::vector<float> body(domN.n_samples, 0.f);
        for (int c = 0; c < NC; ++c) {
            double wc = W[(int)Comp::Tracks][c];
            if (wc <= 1e-4) continue;
            const double fscale = f_tgt / cands[c].note->freq;
            addOthers  (body, *cands[c].note, fscale, (float)wc);
            addResidual(body, *cands[c].note, fscale, (float)wc);
        }
        return body;
    }

    // Frame grid of the dominant note.
    int domFrames = 1;
    for (auto& tr : domN.tracks)
        domFrames = max(domFrames, tr.start_frame + (int)tr.amp.size());

    // ── Synthetic note skeleton ───────────────────────────────────────────────
    EMANote syn;
    syn.freq      = f_tgt;
    syn.peak      = 1.0f;
    syn.n_samples = domN.n_samples;

    // ---- Matrix (Matrix weights) --------------------------------------------
    std::vector<std::pair<const EMAMatrix*, double>> wm;
    wm.reserve(NC);
    for (int c = 0; c < NC; ++c) {
        double w = W[(int)Comp::Matrix][c];
        if (w != 0.0) wm.push_back({&cands[c].note->matrix, w});
    }
    MatCx A = blendMatricesTo(wm, Kout);

    // ---- A_T (AT weights) — only if at least one candidate carries it --------
    bool anyAT = false;
    for (int c = 0; c < NC; ++c)
        if (cands[c].note->has_AT && W[(int)Comp::AT][c] != 0.0) { anyAT = true; break; }
    if (anyAT && useAT) {
        const int P = basisSize();
        std::vector<std::pair<const EMANote*, double>> wn;
        double wsum = 0.0;
        for (int c = 0; c < NC; ++c)
            if (cands[c].note->has_AT) { double w = W[(int)Comp::AT][c]; wn.push_back({cands[c].note, w}); wsum += w; }
        if (wsum > 1e-12) for (auto& pr : wn) pr.second /= wsum;   // renorm among AT-capable
        MatCx A0; std::vector<MatCx> basis;
        blendATTo(wn, Kout, P, A0, basis);
        syn.has_AT  = true;
        syn.K_AT    = Kout;
        syn.A0      = A0;
        syn.A_basis = basis;
    }

    // ---- Expression: mut (Mut), a/d/s/r (A/D/S/R weights) ---------------------
    const int P = basisSize();
    EMAExpr ex;
    int Kexpr = 0;
    for (int c = 0; c < NC; ++c)
        if (cands[c].note->has_expr) Kexpr = max(Kexpr, cands[c].note->expr.K);
    if (Kexpr > 0 && useExpressions) {
        ex.K = Kexpr;
        ex.mut_c.assign(P, Cx(0));
        for (int x = 0; x < 4; ++x) ex.adsr[x].assign(Kexpr, std::vector<Cx>(P, Cx(0)));
        // per-adsr component -> weight index
        const int adsrComp[4] = { (int)Comp::A, (int)Comp::D, (int)Comp::S, (int)Comp::R };
        // renormalise the expression weights among expr-capable candidates (per comp)
        double sMut = 0.0, sAdsr[4] = {0,0,0,0};
        for (int c = 0; c < NC; ++c) if (cands[c].note->has_expr) {
            sMut += W[(int)Comp::Mut][c];
            for (int x = 0; x < 4; ++x) sAdsr[x] += W[adsrComp[x]][c];
        }
        for (int c = 0; c < NC; ++c) {
            const EMANote* n = cands[c].note;
            if (!n->has_expr || !n->expr.valid()) continue;
            const EMAExpr& e = n->expr;
            double wMut = (sMut > 1e-12) ? W[(int)Comp::Mut][c] / sMut : 0.0;
            int pm = min((int)e.mut_c.size(), P);
            for (int p = 0; p < pm; ++p) ex.mut_c[p] += wMut * e.mut_c[p];
            int ks = min(Kexpr, e.K);
            for (int x = 0; x < 4; ++x) {
                double wx = (sAdsr[x] > 1e-12) ? W[adsrComp[x]][c] / sAdsr[x] : 0.0;
                for (int k = 0; k < ks; ++k) {
                    int pp = min((int)e.adsr[x][k].size(), P);
                    for (int p = 0; p < pp; ++p) ex.adsr[x][k][p] += wx * e.adsr[x][k][p];
                }
            }
        }
        syn.has_expr = true;
    }

    // ---- Tracks (Tracks weights): harmonic-index-aligned blend, pitch-shifted -
    // Each candidate's tracks are sorted low->high freq (harmonic order); track k
    // of the synthetic note = Σ_c wTracks[c]·(candidate c's k-th partial, its full
    // per-frame amp/freq resampled onto the dominant note's frame grid and scaled
    // to f_tgt). One coherent skeleton, one render.
    syn.tracks.assign(Kout, EMATrack{});
    for (int k = 0; k < Kout; ++k) {
        syn.tracks[k].start_frame = 0;
        syn.tracks[k].end_frame   = domFrames - 1;
        syn.tracks[k].amp .assign(domFrames, 0.f);
        syn.tracks[k].freq.assign(domFrames, 0.f);   // accumulate from 0, clamp ≥1 after
        syn.tracks[k].phase.assign(domFrames, 0.f);
    }
    double wTrkSum = 0.0;
    for (int c = 0; c < NC; ++c) if (W[(int)Comp::Tracks][c] > 1e-4) wTrkSum += W[(int)Comp::Tracks][c];
    if (wTrkSum < 1e-12) wTrkSum = 1.0;
    for (int c = 0; c < NC; ++c) {
        double wc = W[(int)Comp::Tracks][c];
        if (wc <= 1e-4) continue;
        wc /= wTrkSum;
        const EMANote* n = cands[c].note;
        const double fscale = f_tgt / n->freq;
        // Fold PEAK · exp(log_gain) into the model amplitude. peak matches the
        // residual's scale (addResidual uses note.peak); exp(log_gain) is Python's
        // per-note model gain (part of the coupled amplitude). The synthetic note
        // keeps peak=1. Residual/others get peak WITHOUT log_gain (Python adds those
        // after the gain), so only the matrix-coupled model carries it here.
        const float pk = n->peak * std::exp(n->log_gain);
        // Sort by peak AMPLITUDE descending — EXACTLY Python's top_K selection (and
        // what addOthers uses to split off wav_others). The first Kout are the
        // matrix-coupled model; the rest are handled by addOthers. (Sorting by
        // frequency here would feed the matrix the wrong partials on a clone.)
        std::vector<const EMATrack*> tk;
        tk.reserve(n->tracks.size());
        for (auto& tr : n->tracks) tk.push_back(&tr);
        std::sort(tk.begin(), tk.end(), [](const EMATrack* a, const EMATrack* b){
            return *max_element(a->amp.begin(), a->amp.end()) >
                   *max_element(b->amp.begin(), b->amp.end()); });
        int ownFrames = 1;
        for (auto* tr : tk) ownFrames = max(ownFrames, tr->start_frame + (int)tr->amp.size());
        int kmax = min(Kout, (int)tk.size());
        std::vector<float> fa(ownFrames), ff(ownFrames);
        for (int k = 0; k < kmax; ++k) {
            const EMATrack* tr = tk[k];
            // build full per-frame amp/freq for this partial
            std::fill(fa.begin(), fa.end(), 0.f);
            float mean_f = 1.f; { float s=0; for(float v:tr->freq) s+=v; if(!tr->freq.empty()) mean_f=max(1.f,s/(float)tr->freq.size()); }
            std::fill(ff.begin(), ff.end(), mean_f);
            for (int fl = 0; fl < (int)tr->amp.size(); ++fl) {
                int f = tr->start_frame + fl;
                if (f < ownFrames) { fa[f] = tr->amp[fl]; ff[f] = max(tr->freq[fl], 1.f); }
            }
            std::vector<float> ra = resampleLinear(fa, domFrames);
            std::vector<float> rf = resampleLinear(ff, domFrames);
            for (int f = 0; f < domFrames; ++f) {
                syn.tracks[k].amp [f] += (float)wc * ra[f] * pk;   // peak-scaled model
                syn.tracks[k].freq[f] += (float)(wc * rf[f] * fscale);
            }
            if (!tr->phase.empty() && c == dom)   // seed phase from the dominant note
                syn.tracks[k].phase[0] = tr->phase[0];
        }
    }
    for (int k = 0; k < Kout; ++k)
        for (int f = 0; f < domFrames; ++f)
            if (syn.tracks[k].freq[f] < 1.f) syn.tracks[k].freq[f] = 1.f;

    // ── ONE render, tracks already at target pitch → freq_scale = 1 ───────────
    std::vector<float> body = renderNoteDry(syn, A, syn.has_expr ? &ex : nullptr, 1.0, f_tgt);

    // ── wav_others + Residual: both ride the Tracks weight, pitch-shifted per
    //    candidate. Python's full model = topK(matrix) + wav_others + residual, so
    //    C++ must add BOTH to reproduce the target. ─────────────────────────────
    for (int c = 0; c < NC; ++c) {
        double wc = W[(int)Comp::Tracks][c];
        if (wc <= 1e-4) continue;
        const double fscale = f_tgt / cands[c].note->freq;
        addOthers  (body, *cands[c].note, fscale, (float)wc);
        addResidual(body, *cands[c].note, fscale, (float)wc);
    }
    return body;
}

// ═════════════════════════════════════════════════════════════════════════════
//  synthesizeBuffer: gather every note across every file, build the 8 per-component
//  weight vectors (per-file distance softmax × cross-file FileBias) and render the
//  single blended note. Also refreshes each file's clone/interp/extrap status.
// ═════════════════════════════════════════════════════════════════════════════

std::vector<float> EMAEngine::synthesizeBuffer(double f_tgt) {
    std::shared_lock<std::shared_mutex> emaLk(emaFilesMutex);
    const int NF = (int)emaFiles.size();
    if (NF == 0) return {};

    // Flatten candidates.
    std::vector<Cand> cands;
    for (int fi = 0; fi < NF; ++fi)
        for (auto& n : emaFiles[fi].notes) cands.push_back({&n, fi});
    if (cands.empty()) return {};

    // Snapshot the per-file levers ONCE (light lock) — never hold m_levMx during
    // the heavy synth, and never make a knob drag wait on the synth.
    std::vector<std::array<CompLever, kNumComp>> levs;
    { std::lock_guard<std::mutex> lk(m_levMx); levs = m_lev; }

    // Cross-file bias simplex per component.
    std::array<std::vector<double>, kNumComp> fb;
    for (int cc = 0; cc < kNumComp; ++cc) fb[cc] = simplexMix(NF, fileBias[cc]);

    // Per-component weight over ALL candidates = fileBias[file] × within-file softmax.
    std::array<std::vector<double>, kNumComp> W;
    for (int cc = 0; cc < kNumComp; ++cc) W[cc].assign(cands.size(), 0.0);

    int base = 0;
    for (int fi = 0; fi < NF; ++fi) {
        const EMAFile& ef = emaFiles[fi];
        const int nN = (int)ef.notes.size();
        if (nN == 0) continue;
        std::vector<double> freqs; freqs.reserve(nN);
        for (auto& n : ef.notes) freqs.push_back(n.freq);
        std::array<CompLever, kNumComp> fl{};      // defaults if out of range (shouldn't happen)
        if (fi < (int)levs.size()) fl = levs[fi];
        for (int cc = 0; cc < kNumComp; ++cc) {
            const double bias = fb[cc][fi];
            if (bias <= 1e-12) continue;   // n>1 opt: this file doesn't lead this
                                           // component → weights stay 0, skip the softmax
            const CompLever& lv = fl[cc];
            std::vector<double> wf = computeWeights(f_tgt, freqs, lv.distRel, lv.strict);
            for (int k = 0; k < nN; ++k) W[cc][base + k] = bias * wf[k];
        }
        base += nN;
    }

    return renderBlended(cands, f_tgt, W);
}

// ── clone / interpolate / extrapolate status per file for the last queried note ─
//    Uses ONLY the light freq snapshot (m_statusMx) — never the heavy emaFilesMutex,
//    because this runs on the audio/noteOn thread and must never stall.
void EMAEngine::updateFileStatusFor(double f_tgt) {
    const double logf = std::log(f_tgt);
    std::lock_guard<std::mutex> lk(m_statusMx);
    m_fileStatus.assign(m_snap.size(), (int)NoteStatus::Empty);
    for (size_t i = 0; i < m_snap.size(); ++i) {
        const FileFreqs& ff = m_snap[i];
        if (ff.f.empty()) { m_fileStatus[i] = (int)NoteStatus::Empty; continue; }
        bool clone = false;
        for (double fr : ff.f)
            if (std::abs(std::log(fr) - logf) < 1e-6) { clone = true; break; }
        if (clone)                         m_fileStatus[i] = (int)NoteStatus::Cloning;
        else if (f_tgt >= ff.lo && f_tgt <= ff.hi) m_fileStatus[i] = (int)NoteStatus::Interpolating;
        else                               m_fileStatus[i] = (int)NoteStatus::Extrapolating;
    }
}

EMAEngine::CacheProgress EMAEngine::getCacheProgress() const {
    CacheProgress p;
    p.done     = m_cacheDone.load();
    p.total    = m_cacheTotal.load();
    p.building = m_cacheBuilding.load();
    return p;
}




// ═════════════════════════════════════════════════════════════════════════════
//  BACKGROUND RECACHE WORKER
//  Runs for the engine's lifetime. On each generation bump (lever / interp / load
//  / clear, or the initial fill), it re-synthesises every MIDI note — the
//  currently-active notes FIRST so the live sound updates quickly — and OVERWRITES
//  the cache entries in place. It checks the generation between notes and restarts
//  immediately if params changed again (so dragging a slider just keeps it busy
//  with the latest values instead of thrashing). noteOn never waits on this.
// ═════════════════════════════════════════════════════════════════════════════

void EMAEngine::recacheWorkerLoop() {
    const int lo = 21, hi = 108;
    // Leave 2 cores for the OS / UI / audio so a rebuild NEVER freezes the machine.
    const int nCores = std::max(1, (int)std::thread::hardware_concurrency() - 2);
    while (m_workerRun.load()) {
        {
            std::unique_lock<std::mutex> lk(m_recacheMx);
            m_recacheCv.wait(lk, [&]{
                return !m_workerRun.load() ||
                       m_recacheGen.load(std::memory_order_acquire) != m_lastDoneGen;
            });
        }
        if (!m_workerRun.load()) break;

        // ── Coalesce (debounce) ───────────────────────────────────────────────
        // A knob DRAG fires ~60 changes/sec. Rather than restart a full pass on each,
        // wait for the generation to stop moving for a short window, then do ONE pass
        // with the latest values. Keeps live-lever tweaks from thrashing the cache.
        unsigned long long gen = m_recacheGen.load(std::memory_order_acquire);
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(45));
            unsigned long long g2 = m_recacheGen.load(std::memory_order_acquire);
            if (!m_workerRun.load()) break;
            if (g2 == gen) break;         // settled
            gen = g2;                     // still dragging → keep waiting
        }
        if (!m_workerRun.load()) break;

        // Build synthesis order: currently-active notes FIRST (so a held note updates
        // to the new levers first — you hear the change immediately), then the range.
        std::vector<int> order;
        {
            std::lock_guard<std::mutex> lk(m_activeMx);
            order.assign(m_activeMidis.begin(), m_activeMidis.end());
        }
        std::set<int> seen(order.begin(), order.end());
        for (int m = lo; m <= hi; ++m)
            if (!seen.count(m)) order.push_back(m);

        m_cacheTotal.store((int)order.size(), std::memory_order_relaxed);
        m_cacheDone.store(0, std::memory_order_relaxed);
        m_cacheBuilding.store(true, std::memory_order_relaxed);

        // ── TWO-TIER CACHE ────────────────────────────────────────────────────
        // A clone note's output does NOT depend on the per-file interpolation
        // levers (computeWeights returns weight 1 on an exact match regardless of
        // DistRel/Strict). So with ONE instrument, a lever tweak only needs the
        // interpolated/extrapolated notes recomputed — clones stay as cached.
        // FileBias / load / clear set m_needFullRecache → full pass (multi-file
        // blends can move even clones, which is why 2+ files always recompute all).
        const bool full = m_needFullRecache.load();
        std::set<int> skip;
        if (!full) {
            std::lock_guard<std::mutex> lk(m_statusMx);
            if (m_snap.size() == 1) {                     // single instrument
                for (int m = lo; m <= hi; ++m) {
                    const double lf = std::log(midiToFreq(m));
                    for (double fr : m_snap[0].f)
                        if (std::abs(std::log(fr) - lf) < 1e-6) { skip.insert(m); break; }
                }
            }
        }

        // ── Parallel fill across the reserved cores, at BELOW_NORMAL priority ──
        // Each thread lowers its own priority (so the audio/UI always win), then
        // pulls the next index off a shared cursor, synthesises, and writes it.
        // Bails immediately if params changed (gen) or we're shutting down.
        std::atomic<int>  cursor{0};
        std::atomic<bool> interrupted{false};
        auto fill = [&]{
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            for (;;) {
                int idx = cursor.fetch_add(1, std::memory_order_relaxed);
                if (idx >= (int)order.size()) break;
                if (!m_workerRun.load() ||
                    m_recacheGen.load(std::memory_order_acquire) != gen) {
                    interrupted.store(true, std::memory_order_relaxed);
                    break;
                }
                const int midi = order[idx];
                // Skip lever-independent clones that are already cached (the whole
                // point — a lever move on a fully-trained instrument recomputes 0).
                if (skip.count(midi)) {
                    bool cached;
                    { std::lock_guard<std::mutex> lk(cacheMutex);
                      auto it = bufferCache.find(midi);
                      cached = (it != bufferCache.end() && !it->second.empty()); }
                    if (cached) { m_cacheDone.fetch_add(1, std::memory_order_relaxed); continue; }
                }
                std::vector<float> buf = synthesizeBuffer(midiToFreq(midi));
                {
                    std::lock_guard<std::mutex> lk(cacheMutex);
                    bufferCache[midi] = std::move(buf);
                    bufferVer[midi]++;                // version bump → live voices crossfade in
                }
                m_cacheEpoch.fetch_add(1, std::memory_order_release);
                m_cacheDone.fetch_add(1, std::memory_order_relaxed);
            }
        };
        std::vector<std::thread> pool;
        pool.reserve(nCores);
        for (int t = 0; t < nCores; ++t) pool.emplace_back(fill);
        for (auto& th : pool) th.join();

        m_cacheBuilding.store(false, std::memory_order_relaxed);
        if (!interrupted.load()) {
            m_lastDoneGen = gen;
            if (full) m_needFullRecache.store(false);   // full pass done → subsequent lever tweaks skip clones
        }
        // if interrupted, loop re-evaluates immediately with the newer generation
    }
}

// ═════════════════════════════════════════════════════════════════════════════
//  IMusicEngine interface
// ═════════════════════════════════════════════════════════════════════════════

bool EMAEngine::init(const std::string&,
                     const std::map<std::string, std::string>& params) {
    auto get = [&](const std::string& key, const std::string& def) -> std::string {
        auto it = params.find(key);
        return (it != params.end()) ? it->second : def;
    };

    // ── Load .ema files ────────────────────────────────────────────────────────
    std::string ema_files_str = get("ema_files", "");
    if (!ema_files_str.empty()) {
        try {
            auto jf = json::parse(ema_files_str);
            for (const auto& p : jf) {
                EMAFile ef;
                if (loadEMAFile(p.get<std::string>(), ef)) emaFiles.push_back(std::move(ef));
            }
        } catch (...) {
            EMAFile ef;
            if (loadEMAFile(ema_files_str, ef)) emaFiles.push_back(std::move(ef));
        }
    }
    std::string ema_single = get("ema_file", "");
    if (!ema_single.empty() && emaFiles.empty()) {
        EMAFile ef;
        if (loadEMAFile(ema_single, ef)) emaFiles.push_back(std::move(ef));
    }
    if (emaFiles.empty()) {
        // NOT fatal: open the panel anyway so the user can Load a .ema at runtime.
        std::cerr << "[EMA] No .ema preloaded — opening panel; use Load .ema...\n";
    }

    // ── Interpolation levers ───────────────────────────────────────────────────
    interpMode    = get("interpolation_mode",           "blend");
    useResidual              = get("use_residual",                  "1") != "0";
    useResidualInterpolation = get("use_residual_to_interpolation", "0") != "0";
    useAT                    = get("use_a_t",                       "1") != "0";

    // ── ADSR defaults from "adsr" array ───────────────────────────────────────
    std::string adsr_str = get("adsr", "");
    if (!adsr_str.empty()) {
        try {
            auto ja = json::parse(adsr_str);
            if (ja.size() >= 1) dfltA = ja[0].get<float>();
            if (ja.size() >= 2) dfltD = ja[1].get<float>();
            if (ja.size() >= 3) dfltS = ja[2].get<float>();
            if (ja.size() >= 4) dfltR = ja[3].get<float>();
        } catch (...) {}
    } else {
        dfltA = std::stof(get("adsr_attack",  "0.02"));
        dfltD = std::stof(get("adsr_decay",   "0.10"));
        dfltS = std::stof(get("adsr_sustain", "0.70"));
        dfltR = std::stof(get("adsr_release", "0.30"));
    }

    // ── Per-parameter ADSR expression overrides ────────────────────────────────
    exprStrA = get("a", "");  compiledA = compileScalar(exprStrA);
    exprStrD = get("d", "");  compiledD = compileScalar(exprStrD);
    exprStrS = get("s", "");  compiledS = compileScalar(exprStrS);
    exprStrR = get("r", "");  compiledR = compileScalar(exprStrR);

    // ── Matrix mutation expression ─────────────────────────────────────────────
    matMutStr  = get("matrix_mutation", "");
    compiledMut = compileMutation(matMutStr);

    // ── Audio ──────────────────────────────────────────────────────────────────
    masterVolume = std::stof(get("master_volume",  "0.7"));
    softClipAmt  = std::stof(get("soft_clip",      "0.8"));
    lpfHz        = std::stof(get("lpf_cutoff_hz",  "20000.0"));

    std::cout << "[EMA] ready — " << emaFiles.size() << " file(s), mode=" << interpMode << "\n";

    // Embedded live panel (DJMode-style native window). Default ON for EMA — the
    // panel is how you load files, see metadata, and drive the levers. Opens even
    // when no file preloaded so the user always has the Load button.
    openUi = get("open_ui", "1") != "0";
    if (openUi) {
        m_panel = std::make_unique<EmaPanel>(this);
        m_panel->start("LEPP - EMA", 900, 700);
    }

    // Build the light aux state (lever array + freq snapshot) for the loaded files.
    syncAux();
    updateResidualLock();   // reflect the initial set's residual availability

    // Start the persistent background recache worker and trigger the first full
    // pass. From here on, EVERY param change (lever / interp / load / clear) just
    // wakes this worker — synthesis never happens on the audio/UI thread, so the
    // panel and note clicks never hang. (precompute="0" leaves the cache to fill
    // lazily via noteOn's miss-path instead.)
    m_workerRun.store(true);
    m_worker = std::thread(&EMAEngine::recacheWorkerLoop, this);
    if (get("precompute", "1") != "0") {
        requestRecache();   // first full pass in the background
        std::cout << "[EMA] Background recache worker started.\n";
    }
    return true;
}

std::string EMAEngine::midiToName(int midi) {
    static const char* names[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    return std::string(names[midi % 12]) + std::to_string(midi / 12 - 1);
}

void EMAEngine::setFileLever(int fileIdx, Comp c, bool strict, float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    {   // light lock only — a knob drag must NEVER wait on the synth
        std::lock_guard<std::mutex> lk(m_levMx);
        if (fileIdx < 0 || fileIdx >= (int)m_lev.size()) return;
        CompLever& lv = m_lev[fileIdx][(int)c];
        if (strict) lv.strict = value; else lv.distRel = value;
    }
    requestRecache();
}

float EMAEngine::getFileLever(int fileIdx, Comp c, bool strict) const {
    std::lock_guard<std::mutex> lk(m_levMx);
    if (fileIdx < 0 || fileIdx >= (int)m_lev.size()) return 0.f;
    const CompLever& lv = m_lev[fileIdx][(int)c];
    return strict ? lv.strict : lv.distRel;
}

void EMAEngine::setFileBias(Comp c, float value) {
    fileBias[(int)c] = std::clamp(value, 0.0f, 1.0f);
    m_needFullRecache.store(true);   // cross-file bias affects clones too → full pass
    requestRecache();
}

float EMAEngine::getFileBias(Comp c) const { return fileBias[(int)c]; }

// clone / interpolate / extrapolate of a single frequency, from the light snapshot.
int EMAEngine::noteStatusOf(double f_tgt) const {
    const double logf = std::log(f_tgt);
    std::lock_guard<std::mutex> lk(m_statusMx);
    if (m_snap.empty()) return (int)NoteStatus::Empty;
    double lo = 1e30, hi = -1e30;
    bool any = false, clone = false;
    for (const auto& ff : m_snap) {
        if (ff.f.empty()) continue;
        any = true;
        lo = std::min(lo, ff.lo); hi = std::max(hi, ff.hi);
        for (double fr : ff.f) if (std::abs(std::log(fr) - logf) < 1e-6) { clone = true; break; }
        if (clone) break;
    }
    if (!any)   return (int)NoteStatus::Empty;
    if (clone)  return (int)NoteStatus::Cloning;
    if (f_tgt >= lo && f_tgt <= hi) return (int)NoteStatus::Interpolating;
    return (int)NoteStatus::Extrapolating;
}

std::vector<EMAEngine::ActiveNote> EMAEngine::getActiveNotes() const {
    std::vector<int> midis;
    { std::lock_guard<std::mutex> lk(m_soundingMx); midis.assign(m_sounding.begin(), m_sounding.end()); }
    std::vector<ActiveNote> out;
    out.reserve(midis.size());
    for (int m : midis) out.push_back({ m, noteStatusOf(midiToFreq(m)) });
    return out;
}



bool EMAEngine::noteOn(const std::string& noteName, std::optional<double>) {
    if (noteName == "sustain" || noteName == "sostenuto" || noteName == "soft") return true;

    const int midi = noteNameToMidi(noteName);
    const double freq = midiToFreq(midi);

    // ── CACHE HIT → play instantly. CACHE MISS → NEVER synthesise here. ───────
    // noteOn runs on the audio/UI path; synthesis is heavy, so a miss must NOT
    // block. We hand the note to the background worker (priority) and return —
    // it plays on the next press once the worker has cached it. This is what
    // makes the engine impossible to hang and keeps polyphony = N cache hits.
    std::vector<float> buf;
    uint32_t ver = 0;
    {
        std::lock_guard<std::mutex> lk(cacheMutex);
        auto cit = bufferCache.find(midi);
        if (cit != bufferCache.end()) { buf = cit->second; ver = bufferVer[midi]; }
    }
    if (buf.empty()) {
        bool isNew;
        { std::lock_guard<std::mutex> lk(m_activeMx); isNew = m_activeMidis.insert(midi).second; }
        if (isNew) requestRecache();   // wake worker to synthesise this note first
        return true;                   // silent this press; ready shortly
    }
    // Cache hit: remember as active (recache priority + mini keyboard) & start voice.
    { std::lock_guard<std::mutex> lk(m_activeMx); m_activeMidis.insert(midi); }
    { std::lock_guard<std::mutex> lk(m_soundingMx); m_sounding.insert(midi); }

    Voice v;
    v.freq = freq;
    v.midi = midi;
    v.cacheVer = ver;
    v.R = compiledR ? evalScalar(compiledR.get(), 0.0, freq, 0) : dfltR;
    v.R = max(0.001f, v.R);
    v.buffer   = std::move(buf);
    v.totalSec = (float)v.buffer.size() / (float)SAMPLE_RATE;
    v.bufPos   = 0;
    v.envTime  = 0.0f;
    v.released = false;
    v.relTime  = 0.0f;

    activeVoices[noteName] = std::move(v);
    return true;
}


void EMAEngine::noteOff(const std::string& noteName) {
    auto it = activeVoices.find(noteName);
    if (it == activeVoices.end()) return;
    { std::lock_guard<std::mutex> lk(m_soundingMx); m_sounding.erase(it->second.midi); }
    Voice& v = it->second;
    // Re-evaluate R at the moment of release so expressions like r = R*(1-t) work.
    // t here is the normalised position in the note at which the key was released.
    double t_off = (v.totalSec > 0.0f)
                 ? std::clamp((double)v.envTime / (double)v.totalSec, 0.0, 1.0)
                 : 0.0;
    if (compiledR) v.R = max(0.001f, evalScalar(compiledR.get(), t_off, v.freq, 0));
    v.released = true;
    v.relTime  = 0.0f;
}

void EMAEngine::renderBuffer(float* output, size_t n, long long) {
    const float dt = 1.0f / (float)SAMPLE_RATE;
    const int   fadeIn = 128;                 // ~3 ms anti-click fade at voice start
    std::vector<float> mono(n, 0.0f);

    // ── Live lever change: if the worker re-cached any note since the last block,
    //    crossfade the sounding voices to their fresh buffers (DJ-style, no click).
    //    We only take the lock when the epoch actually advanced (rare), so the audio
    //    thread is otherwise lock-free here.
    const uint32_t ep = m_cacheEpoch.load(std::memory_order_acquire);
    if (ep != m_lastRenderEpoch) {
        m_lastRenderEpoch = ep;
        std::lock_guard<std::mutex> lk(cacheMutex);
        for (auto& kv : activeVoices) {
            Voice& v = kv.second;
            if (v.xfadePos >= 0) continue;                 // already crossfading
            auto vit = bufferVer.find(v.midi);
            if (vit == bufferVer.end() || vit->second == v.cacheVer) continue;
            auto bit = bufferCache.find(v.midi);
            if (bit == bufferCache.end() || bit->second.empty()) continue;
            v.xfadeTo  = bit->second;                       // copy fresh buffer
            v.xfadePos = 0;
            v.xfadeLen = 512;                               // ~11 ms crossfade
            v.cacheVer = vit->second;
        }
    }

    for (auto it = activeVoices.begin(); it != activeVoices.end(); ) {
        Voice& v = it->second;
        bool done = false;

        for (size_t i = 0; i < n && !done; ++i) {
            const size_t bp = v.bufPos;
            if (bp >= v.buffer.size()) { done = true; break; }

            float s = v.buffer[bp];
            // live crossfade to the freshly re-cached buffer (same time position)
            if (v.xfadePos >= 0) {
                float a = (float)v.xfadePos / (float)v.xfadeLen;
                float sNew = (bp < v.xfadeTo.size()) ? v.xfadeTo[bp] : 0.f;
                s = s * (1.f - a) + sNew * a;
                if (++v.xfadePos >= v.xfadeLen) {
                    v.buffer   = std::move(v.xfadeTo);
                    v.xfadeTo.clear();
                    v.xfadePos = -1;
                }
            }

            // A/D/S are baked into the buffer; here: anti-click fade-in + release fade.
            float env = (bp < (size_t)fadeIn) ? (float)bp / (float)fadeIn : 1.0f;
            if (v.released) {
                if (v.relTime >= v.R) { done = true; break; }
                env *= 1.0f - v.relTime / v.R;
            }

            mono[i] += s * env;
            ++v.bufPos;
            v.envTime += dt;
            if (v.released) v.relTime += dt;
        }

        if (done) it = activeVoices.erase(it);
        else      ++it;
    }

    // Master volume + soft clip + LPF, then optional precision quantisation.
    float lpfCoeff = (lpfHz >= 20000.f) ? 1.f
                   : 1.f - std::exp(-2.f * (float)M_PI * lpfHz / SAMPLE_RATE);
    static float lpfL = 0.f, lpfR = 0.f;
    const int prec = m_precision.load(std::memory_order_relaxed);

    for (size_t i = 0; i < n; ++i) {
        float x = mono[i] * masterVolume;
        x = x / (1.f + std::fabs(x) * softClipAmt);
        lpfL += lpfCoeff * (x - lpfL);
        lpfR += lpfCoeff * (x - lpfR);
        output[2*i]   = ema_quantize(std::clamp(lpfL, -1.f, 1.f), prec);
        output[2*i+1] = ema_quantize(std::clamp(lpfR, -1.f, 1.f), prec);
    }
}

void EMAEngine::shutdown() {
    if (m_panel) m_panel.reset();
    m_workerRun.store(false);
    m_recacheCv.notify_all();
    if (m_worker.joinable()) m_worker.join();
    activeVoices.clear();
    std::lock_guard<std::mutex> lk(cacheMutex);
    bufferCache.clear();
}
