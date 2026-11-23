#include "DrumEngine.h"
#include "Win32Panel.h"
#include "ENGINES_PARAMS.h"
#include <cmath>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <fstream>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
using std::min;
using std::max;

// Colour a drum by its head/shell material (used by the panel animation).
static COLORREF materialColor(int m) {
    switch (std::clamp(m, 0, 9)) {
        case 0: return RGB(225, 235, 245); // mylar      – pale
        case 1: return RGB(215, 180, 130); // calfskin   – tan
        case 2: return RGB(210, 180,  60); // kevlar     – gold
        case 3: return RGB(190, 140,  90); // maple      – light brown
        case 4: return RGB(225, 205, 160); // birch      – cream
        case 5: return RGB(170, 185, 205); // steel      – silver-blue
        case 6: return RGB(210, 170,  70); // brass      – yellow
        case 7: return RGB(200, 205, 210); // aluminum   – light gray
        case 8: return RGB(120, 215, 225); // acrylic    – cyan
        case 9: return RGB(150, 175, 150); // fiberglass – green-gray
    }
    return RGB(200, 200, 200);
}

// Write the full analytical reference (real modal-synthesis math) and open it.
static void showDrumInfo() {
    char path[MAX_PATH]; GetTempPathA(MAX_PATH, path);
    std::string f = std::string(path) + "LEPP_Drums_Explained.txt";
    std::ofstream o(f);
    o <<
"LEPP DRUM ENGINE — ANALYTICAL REFERENCE (how the sound & the note are made)\n"
"==========================================================================\n\n"
"1. WHAT A DRUM IS (physically)\n"
"   A drum head is a circular MEMBRANE clamped at the rim. Unlike a string\n"
"   (whose partials are 1,2,3,4... = harmonic), a membrane vibrates in modes\n"
"   set by the zeros of Bessel functions, so its partials are INHARMONIC —\n"
"   that is why a drum sounds 'un-pitched' / metallic rather than melodic.\n"
"   The ideal-membrane mode frequencies are:\n"
"        f(m,n) = (alpha(m,n) / (2*pi*a)) * c\n"
"   where a = radius, c = transverse wave speed on the head = sqrt(T/sigma)\n"
"   (T = tension per length, sigma = area mass density), and alpha(m,n) are\n"
"   the Bessel zeros. The lowest, (0,1), has alpha01 = 2.405.\n\n"
"2. THE MODE RATIOS WE USE (relative to the fundamental f01)\n"
"   ratio[k] = 1.000, 1.593, 2.135, 2.295, 2.653, 2.917, 3.156, 3.500,\n"
"              3.598, 3.652   (the classic ideal-circular-membrane series)\n"
"   gain[k]  = 1.00, 0.55, 0.42, 0.38, 0.30, 0.26, 0.22, 0.20, 0.18, 0.15\n\n"
"3. THE FUNDAMENTAL NOTE f01 — driven by ALL of the geometry\n"
"   Since f01 ∝ c / a, we set    f01 = speed * shapeStretch * airLoad * 600 / radius\n"
"     • radius       : bigger head  -> lower  (f ∝ 1/radius)\n"
"     • material speed: relative wave speed c of the head material:\n"
"         mylar 1.00  calfskin 0.92  kevlar 1.15  maple 0.85  birch 0.90\n"
"         steel 1.50  brass 1.35  aluminum 1.45  acrylic 1.10  fiberglass 1.05\n"
"       (stiffer/tenser head = faster wave = HIGHER note)\n"
"     • shape        : shapeStretch = 1 + 0.50*shape. shape->1 tightens the head\n"
"       (more plate/gong-like), raising tension and therefore pitch by up to +50%.\n"
"     • height (depth): airLoad = 1 / sqrt(1 + 0.06*height). A deeper shell traps\n"
"       more air against the head; that added mass lowers the note like 1/sqrt(mass).\n"
"   The reported note = nearest musical note to f01 (see section 7).\n\n"
"4. SHAPE ALSO STRETCHES THE PARTIALS (inharmonicity)\n"
"   Each mode ratio is pushed sharp with shape:\n"
"        rr[k] = ratio[k] * (1 + 0.25*shape*(ratio[k]-1))\n"
"        freq[k] = f01 * rr[k]\n"
"   shape=0 -> pure membrane; shape=1 -> stretched, metallic/gong character.\n\n"
"5. DECAY (per mode) — material + depth + decay knob\n"
"        tau[k]  = matTau[material] * (0.5 + 0.07*height) / (1 + freq/1500) * decayMul\n"
"        dec[k]  = exp( -1 / (tau[k] * sampleRate) )\n"
"   High modes (large freq) die faster (the 1/(1+freq/1500) term) = the natural\n"
"   'ting -> mmm'. Deeper shells and metals ring longer (larger matTau, height).\n"
"   A shell 'air-cavity' body mode is added at bodyFreq = clamp(320/height,30,400)\n"
"   for the low 'boom' — deeper shell = lower, louder, longer body.\n\n"
"5b. THIN PLATE / CYMBAL / HI-HAT  (height -> 0)\n"
"   As the shell depth -> 0 the drum stops being a hollow membrane and becomes a\n"
"   flat 2-D metal plate. plateness = clamp(1 - height, 0, 1), so height 0 = a full\n"
"   cymbal. Three things change with plateness:\n"
"     • the air-cavity body mode is REMOVED (a plate has no cavity),\n"
"     • the modes stretch far more inharmonic and ring ~2 octaves higher\n"
"       (f01 *= 1 + 3*plateness), so it sits in the HIGH register,\n"
"     • a real plate's modes are so DENSE they blur into noise, so we add a\n"
"       decaying band of high-passed white noise = the 'chhhh / fsss' shimmer.\n"
"   Shimmer brightness follows the material; its length follows the decay knob\n"
"   (short = closed hi-hat, long = ride/crash).\n\n"
"6. SYNTHESIS — one complex resonator per mode (1 complex multiply / sample)\n"
"   Each mode is a decaying complex oscillator z[n] = w * z[n-1], with\n"
"        w = dec * ( cos(2*pi*freq/sr) + i*sin(2*pi*freq/sr) ).\n"
"   A strike injects a real impulse (velocity) into every resonator's real part;\n"
"   the output sample is sum_k gain[k] * Re(z_k[n]). A short band-limited noise\n"
"   burst (attackBP low-pass on white noise) adds the stick-contact 'click'.\n"
"   Finally x = mix*masterVol; x = x/(1+|x|*softClip) is a soft saturator.\n\n"
"7. MAPPING A FREQUENCY TO A NOTE (the label under each drum)\n"
"        midi  = round( 69 + 12*log2(f01/440) )\n"
"        note  = { C,C#,D,...,B }[midi mod 12] + octave,   octave = midi/12 - 1\n"
"   So the displayed note is literally the nearest equal-tempered note to the\n"
"   physical fundamental f01 computed in section 3 — change radius, material,\n"
"   shape or depth and the note moves accordingly.\n\n"
"8. THE PANEL ANIMATION\n"
"   Purely visual: a strike sets a per-drum vizEnv=1 that decays ~120 ms; the\n"
"   drawing scales/brightens with it. It reads geometry only (width=2*radius,\n"
"   shell height=depth, colour=material) and never touches the audio path.\n";
    o.close();
    ShellExecuteA(nullptr, "open", f.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ── helpers ───────────────────────────────────────────────────────────────────
static int noteToMidi(const std::string& raw) {
    std::string s = raw;
    if (s.rfind("note_", 0) == 0) s = s.substr(5);
    if (s.empty()) return 60;
    char p = (char)std::toupper((unsigned char)s[0]); int pc;
    switch (p) { case 'C':pc=0;break; case 'D':pc=2;break; case 'E':pc=4;break;
                 case 'F':pc=5;break; case 'G':pc=7;break; case 'A':pc=9;break;
                 case 'B':pc=11;break; default: return 60; }
    size_t i = 1;
    if (s.size()>i && s[i]=='#') { ++pc; ++i; } else if (s.size()>i && s[i]=='b') { --pc; ++i; }
    int oct = 4; try { if (i < s.size()) oct = std::stoi(s.substr(i)); } catch(...){}
    return (oct + 1) * 12 + pc;
}
static std::string midiToName(int midi) {
    static const char* n[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    return std::string(n[((midi%12)+12)%12]) + std::to_string(midi/12 - 1);
}

std::string DrumEngine::stripPrefix(const std::string& n) {
    return (n.rfind("note_",0)==0) ? n.substr(5) : n;
}
int DrumEngine::nextKeyMidi(int idx) { return 48 + idx; }   // C3 upward
const char* DrumEngine::materialName(int m) {
    static const char* n[10] = {"mylar","calfskin","kevlar","maple","birch",
                                "steel","brass","aluminum","acrylic","fiberglass"};
    return n[std::clamp(m,0,9)];
}
// nearest note name for a frequency (the drum's perceived "pitch")
static std::string freqToNote(float hz) {
    if (hz < 8.0f) return "-";
    int midi = (int)std::lround(69.0 + 12.0 * std::log2((double)hz / 440.0));
    static const char* nm[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    char b[24]; sprintf_s(b, "%s%d (%.0fHz)", nm[((midi%12)+12)%12], midi/12-1, hz);
    return b;
}
std::string DrumEngine::vkName(int vk) {
    if (vk < 0) return "(none)";
    if ((vk>='A'&&vk<='Z')||(vk>='0'&&vk<='9')) return std::string(1,(char)vk);
    switch (vk) { case VK_SPACE: return "Space"; case VK_RETURN: return "Enter";
        case VK_TAB: return "Tab"; case VK_OEM_COMMA: return ","; case VK_OEM_PERIOD: return ".";
        case VK_OEM_1: return ";"; case VK_OEM_2: return "/"; case VK_OEM_4: return "[";
        case VK_OEM_6: return "]"; case VK_LSHIFT: case VK_SHIFT: return "Shift"; }
    char b[16]; sprintf_s(b, "VK%d", vk); return b;
}

inline float DrumEngine::noise() {
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return (float)((int32_t)rng) / 2147483648.0f;
}

// ═════════════════════════════════════════════════════════════════════════════
//  Editable Win32 panel: add/remove drums, set geometry live, test-strike.
// ═════════════════════════════════════════════════════════════════════════════
class DrumPanel : public Win32Panel {
public:
    explicit DrumPanel(DrumEngine* e) : m_e(e) {}
protected:
    void onPaint(HDC dc, int W, int H) override {
        const bool down = m_lDown.load();
        const bool clicked = down && !m_prev;
        const int mx = m_mx.load(), my = m_my.load();
        auto inR = [&](int x,int y,int w,int h){ return mx>=x&&mx<=x+w&&my>=y&&my<=y+h; };

        fillRect(dc, 8, 8, W - 8, 34, RGB(20, 14, 40));
        frameRect(dc, 8, 8, W - 8, 34, RGB(150, 90, 200));
        text(dc, 16, 13, "DRUMS  —  modal membranes (radius / height / material / shape)",
             RGB(210, 170, 255), 15, FW_BOLD);

        // ? INFO (analytical math popup)
        int ibx = W - 86, iby = 11, ibw = 68, ibh = 20;
        bool ibHot = inR(ibx, iby, ibw, ibh);
        fillRect(dc, ibx, iby, ibx+ibw, iby+ibh, ibHot ? RGB(60, 40, 90) : RGB(40, 26, 64));
        frameRect(dc, ibx, iby, ibx+ibw, iby+ibh, RGB(170, 120, 220));
        text(dc, ibx+12, iby+3, "? INFO", RGB(222, 192, 255), 13, FW_BOLD);
        if (clicked && ibHot) showDrumInfo();


        // Channel Settings button
        int csx = ibx - 120, csy = iby, csw = 110, csh = ibh; // adjust position
        bool csHot = inR(csx, csy, csw, csh);
        fillRect(dc, csx, csy, csx + csw, csy + csh, csHot ? RGB(60, 60, 20) : RGB(40, 40, 24));
        frameRect(dc, csx, csy, csx + csw, csy + csh, RGB(180, 160, 60));
        text(dc, csx + 8, csy + 3, "Ch Settings", RGB(200, 200, 100), 11, FW_BOLD);
        if (clicked && csHot) {
            m_e->toggleChannelMessage(); // if you added the method
        }

        // + Add drum
        int ax = 16, ay = 44, aw = 120, ah = 24;
        fillRect(dc, ax, ay, ax+aw, ay+ah, RGB(20, 60, 30));
        frameRect(dc, ax, ay, ax+aw, ay+ah, RGB(0, 160, 70));
        text(dc, ax+12, ay+5, "+ Add Drum", RGB(160, 245, 180), 13, FW_BOLD);
        if (clicked && inR(ax, ay, aw, ah)) m_e->addDrum();

        if (m_e->isChannelMessageShown()) {
            text(dc, 16, ay + ah + 6, "Only 1 channel supported (no channel settings).",
                RGB(180, 200, 120), 13, FW_BOLD);
        }

        auto drums = m_e->snapshot();

        // ── KIT ANIMATION BAND (visual only; never touches audio) ────────────
        int bandY = ay + ah + 8, bandH = 132;
        fillRect(dc, 12, bandY, W-12, bandY+bandH, RGB(10, 8, 20));
        frameRect(dc, 12, bandY, W-12, bandY+bandH, RGB(70, 50, 110));
        text(dc, 20, bandY+4,
             "KIT   width = 2*radius,  shell = depth,  colour = material,  rings = shape;  flashes on hit",
             RGB(150, 130, 190), 11);
        {
            auto fillEllipse = [&](int x0,int y0,int x1,int y1,COLORREF c){
                HBRUSH b=CreateSolidBrush(c); HPEN p=CreatePen(PS_SOLID,1,c);
                HBRUSH ob=(HBRUSH)SelectObject(dc,b); HPEN op=(HPEN)SelectObject(dc,p);
                Ellipse(dc,x0,y0,x1,y1);
                SelectObject(dc,ob); SelectObject(dc,op); DeleteObject(b); DeleteObject(p);
            };
            auto ringEllipse = [&](int cx,int cyy,int rx,int ry,COLORREF c,int w){
                HPEN p=CreatePen(PS_SOLID,w,c); HPEN op=(HPEN)SelectObject(dc,p);
                HBRUSH ob=(HBRUSH)SelectObject(dc,GetStockObject(NULL_BRUSH));
                Ellipse(dc,cx-rx,cyy-ry,cx+rx,cyy+ry);
                SelectObject(dc,op); SelectObject(dc,ob); DeleteObject(p);
            };
            auto brighten = [](COLORREF c,float t){
                int r=GetRValue(c),g=GetGValue(c),b=GetBValue(c);
                r+=(int)((255-r)*t); g+=(int)((255-g)*t); b+=(int)((255-b)*t);
                return RGB(min(255,r),min(255,g),min(255,b));
            };
            auto darken = [](COLORREF c,float t){
                return RGB((int)(GetRValue(c)*t),(int)(GetGValue(c)*t),(int)(GetBValue(c)*t));
            };
            // Clip everything to the band so nothing (heads, ripples) floats out,
            // and size the slots to the drum count so the whole kit always fits.
            HRGN clip = CreateRectRgn(13, bandY + 17, W - 13, bandY + bandH - 1);
            SelectClipRgn(dc, clip);
            int nD    = (int)drums.size();
            int slotW = nD > 0 ? std::clamp((W - 60) / nD, 40, 118) : 104;
            int baseY = bandY + bandH - 26;
            for (int i = 0; i < nD; ++i) {
                auto& d = drums[i];
                int cx = 30 + slotW/2 + i*slotW;
                float v = std::clamp(d.vizEnv, 0.0f, 1.0f);
                COLORREF mc = materialColor((int)std::lround(d.material));
                int headR = std::clamp((int)(d.radius*3.4f), 9, std::min(46, slotW/2 - 5)); // width=2*radius, fits slot

                if (d.height < 0.75f) {
                    // ── thin metal PLATE / cymbal / hi-hat: a flat disc on a stand ──
                    int py  = baseY - 10 - (int)(v*4.0f);
                    int pRy = std::max(3, headR/5);
                    { HPEN p = CreatePen(PS_SOLID, 2, RGB(90,90,100)); HPEN op=(HPEN)SelectObject(dc,p);
                      MoveToEx(dc, cx, py, nullptr); LineTo(dc, cx, baseY+2);
                      SelectObject(dc, op); DeleteObject(p); }                        // stand
                    fillEllipse(cx-headR, py-pRy, cx+headR, py+pRy, brighten(mc, 0.12f + v*0.5f)); // disc
                    fillEllipse(cx-headR/4, py-pRy-2, cx+headR/4, py+1, brighten(mc, 0.35f));      // bell
                    if (v > 0.04f) {                                                  // shimmer ring
                        int rr = (int)(headR*(1.15f + (1.0f-v)*1.0f));
                        ringEllipse(cx, py, rr, std::max(2,rr/5), brighten(mc, v), 2);
                    }
                } else {
                    // ── hollow drum: a cylinder (head + shell + bottom rim) ──
                    int ry    = std::max(4, headR/3);                      // perspective squash
                    int shellH= std::clamp((int)(d.height*4.2f), 8, 60);   // depth
                    int topY  = baseY - shellH - (int)(v*5.0f);            // bounce up on hit
                    fillRect(dc, cx-headR, topY, cx+headR, baseY, darken(mc,0.45f));   // shell
                    fillEllipse(cx-headR, baseY-ry, cx+headR, baseY+ry, darken(mc,0.30f)); // bottom rim
                    fillEllipse(cx-headR, topY-ry, cx+headR, topY+ry, brighten(mc, v*0.6f)); // head
                    int nrings = 1 + (int)(d.shape*3.0f);                  // shape → metallic rings
                    for (int rk=1; rk<=nrings; ++rk) {
                        int rr = headR*(nrings-rk+1)/(nrings+1);
                        ringEllipse(cx, topY, rr, std::max(2,rr/3), darken(mc,0.6f), 1);
                    }
                    if (v > 0.04f) {                                       // hit ripple, expands as it fades
                        int rr = (int)(headR*(1.2f + (1.0f-v)*0.9f));
                        ringEllipse(cx, topY, rr, std::max(3,rr/3), brighten(mc, v), 2);
                    }
                }
                int pmidi = (d.fundHz > 8.0f)
                            ? (int)std::lround(69.0 + 12.0*std::log2((double)d.fundHz/440.0)) : -1;
                std::string pnote = (pmidi >= 0) ? midiToName(pmidi) : std::string("-");
                char lb[40]; sprintf_s(lb, "[%s] %s", DrumEngine::vkName(d.vk).c_str(), pnote.c_str());
                text(dc, cx-slotW/2+4, baseY+4, lb, RGB(180,170,210), 11, FW_BOLD);
            }
            SelectClipRgn(dc, nullptr);
            DeleteObject(clip);
        }

        int y = bandY + bandH + 10;
        const int r = 18, kx0 = 250, kgap = 92, rowH = 88;
        struct KN { const char* nm; int which; float lo, hi; };
        static const KN kns[5] = { {"radius",0,1,12}, {"height",1,0,12},   // height 0 = flat plate/cymbal
                                   {"material",2,0,(float)(DrumEngine::kNumMaterials-1)},
                                   {"shape",3,0,1}, {"decay",4,0.2f,3.0f} };
        for (int i = 0; i < (int)drums.size(); ++i) {
            auto& d = drums[i];
            fillRect(dc, 12, y, W-12, y+rowH-6, RGB(16, 14, 26));
            frameRect(dc, 12, y, W-12, y+rowH-6, RGB(70, 50, 110));
            // ── ONE note: the LIVE physical pitch from geometry. It updates as you
            //    turn the knobs (setGeometry -> rebuild -> fundHz). No separate
            //    "initial" note is shown anymore. ──
            text(dc, 22, y+8, freqToNote(d.fundHz).c_str(), RGB(150,235,190), 15, FW_BOLD);
            text(dc, 22, y+32, DrumEngine::materialName((int)std::lround(d.material)),
                 RGB(150,140,190), 12);
            // HIT | BIND | X
            int hx = 22, hy = y+60, hh = 22;
            fillRect(dc, hx, hy, hx+46, hy+hh, RGB(60, 30, 30));
            frameRect(dc, hx, hy, hx+46, hy+hh, RGB(200, 90, 90));
            text(dc, hx+11, hy+5, "HIT", RGB(255, 200, 200), 12, FW_BOLD);
            if (clicked && inR(hx, hy, 46, hh)) m_e->hit(i, 0.95f);
            int bx = hx + 52, bw = 118;
            bool listening = (m_e->bindTarget() == i);
            fillRect(dc, bx, hy, bx+bw, hy+hh, listening?RGB(70,60,20):RGB(24,30,54));
            frameRect(dc, bx, hy, bx+bw, hy+hh, RGB(0,120,180));
            char bb[48]; sprintf_s(bb, listening ? "press a key..." : "key: %s",
                                   DrumEngine::vkName(d.vk).c_str());
            text(dc, bx+8, hy+5, bb, listening?RGB(255,230,150):RGB(170,210,245), 12, FW_BOLD);
            if (clicked && inR(bx, hy, bw, hh)) m_e->beginBind(i);
            int rx = bx + bw + 6;
            fillRect(dc, rx, hy, rx+22, hy+hh, RGB(50, 20, 20));
            frameRect(dc, rx, hy, rx+22, hy+hh, RGB(160, 60, 60));
            text(dc, rx+7, hy+5, "X", RGB(240,160,160), 12, FW_BOLD);
            if (clicked && inR(rx, hy, 22, hh)) { m_e->removeDrum(i); m_prev = down; return; }

            // 5 geometry knobs
            float vals[5] = { d.radius, d.height, d.material, d.shape, d.decayMul };
            bool changed = false;
            for (int k = 0; k < 5; ++k) {
                int cx = kx0 + k*kgap + r, cy = y + rowH/2 - 6;
                float v = vals[kns[k].which];
                if (knob(dc, cx, cy, r, kns[k].nm, v, kns[k].lo, kns[k].hi, i*10+k, true, RGB(190,120,240))) {
                    vals[kns[k].which] = v; changed = true;
                }
            }
            if (changed) m_e->setGeometry(i, vals[0], vals[1], vals[2], vals[3], vals[4]);
            y += rowH;
        }
        if (drums.empty())
            text(dc, 22, y+6, "Click \"+ Add Drum\", set its geometry, press HIT (or play its key).",
                 RGB(150,130,90), 14, FW_BOLD);
        m_prev = down;
    }
private:
    DrumEngine* m_e;
    bool m_prev = false;
};

// ═════════════════════════════════════════════════════════════════════════════

DrumEngine::DrumEngine()  = default;
DrumEngine::~DrumEngine() = default;

// Build one drum's mode bank from its geometry. Membrane modes = Bessel-zero
// ratios (INHARMONIC); radius sets the fundamental, material sets speed/damp/
// brightness, height adds the air-cavity "boom" + sustain, shape stretches the
// partials toward metallic. O(#modes) — a dozen modes, rebuilt only on edits.
void DrumEngine::rebuild(Drum& d) {
    static const float ratio[10] = {1.000f,1.593f,2.135f,2.295f,2.653f,2.917f,3.156f,3.500f,3.598f,3.652f};
    static const float mgain[10] = {1.00f,0.55f,0.42f,0.38f,0.30f,0.26f,0.22f,0.20f,0.18f,0.15f};
    //                             mylar calf  kevlar maple birch steel brass alum  acryl fiber
    const float matSpeed[10]  = {1.00f,0.92f,1.15f,0.85f,0.90f,1.50f,1.35f,1.45f,1.10f,1.05f}; // pitch
    const float matTau[10]    = {0.35f,0.30f,0.28f,0.22f,0.20f,1.10f,0.90f,0.70f,0.60f,0.40f}; // decay(s)
    const float matBright[10] = {0.60f,0.45f,0.75f,0.50f,0.65f,1.00f,0.85f,0.95f,0.90f,0.70f}; // high-mode keep

    int   m      = std::clamp((int)std::lround(d.material), 0, kNumMaterials-1);
    float speed  = matSpeed[m], tauB = matTau[m], bright = matBright[m];
    float radius = std::clamp(d.radius, 1.0f, 12.0f);
    float height = std::clamp(d.height, 0.0f, 12.0f);   // 0 allowed = flat 2-D plate / cymbal

    // ── "Plateness": as the shell depth → 0 the drum stops being a hollow membrane
    //    and becomes a thin metal PLATE (cymbal / hi-hat). It has NO air cavity,
    //    much higher & denser inharmonic modes, and a broadband "chhhh / fsss"
    //    shimmer. plateness ramps in over height 0..1 (1 at height 0). ─────────────
    float plateness = std::clamp(1.0f - height, 0.0f, 1.0f);
    d.plateness = plateness;

    // ── Fundamental pitch from geometry + material + shape + depth ──────────────
    // Membrane (0,1) mode f01 ∝ c/radius, folded into 600/radius; material sets the
    // wave speed c, shape tightens tension (higher), a deeper shell loads air mass
    // (lower). A thin plate rings ~2 octaves HIGHER, so plateness boosts the pitch.
    float shapeStretch = 1.0f + d.shape * 0.50f;
    float airLoad      = 1.0f / std::sqrt(1.0f + height * 0.06f); // deeper shell → lower
    float plateBoost   = 1.0f + plateness * 3.0f;                 // thin metal → much higher
    float f01 = speed * shapeStretch * airLoad * plateBoost * 600.0f / radius;
    d.fundHz  = f01;                                              // reported as the drum's "pitch"

    float inhar  = 0.25f * d.shape + 0.60f * plateness;           // plates are very inharmonic
    float hiKeep = std::min(1.0f, bright + 0.40f * plateness);    // keep more high modes (shimmer)

    d.modes.clear();
    for (int k = 0; k < 10; ++k) {
        float rr   = ratio[k] * (1.0f + inhar * (ratio[k] - 1.0f));   // shape + plate stretch
        float freq = f01 * rr;
        if (freq > sr * 0.47f) continue;
        float g   = mgain[k] * std::pow(hiKeep, (float)k * 0.4f);
        float tau = tauB * (0.5f + height * 0.07f + plateness * 0.8f)
                    / (1.0f + freq / 2500.0f) * std::clamp(d.decayMul, 0.2f, 3.0f);
        float dec = std::exp(-1.0f / (std::max(0.02f, tau) * (float)sr));
        float w   = 2.0f * (float)AMPDSP_PI * freq / (float)sr;
        Mode md; md.wr = dec*std::cos(w); md.wi = dec*std::sin(w);
        md.gain = g * (1.0f - 0.5f * plateness);                  // noise carries the plate sound
        d.modes.push_back(md);
    }
    // Air-cavity "body" boom ONLY for a real hollow drum — a 2-D plate has none.
    if (height > 0.05f && plateness < 0.999f) {
        float bodyFreq = std::clamp(320.0f / std::max(0.5f, height), 30.0f, 400.0f);
        float bodyTau  = tauB * (0.8f + height * 0.12f) * std::clamp(d.decayMul,0.2f,3.0f);
        float bd = std::exp(-1.0f / (bodyTau * (float)sr));
        float bw = 2.0f * (float)AMPDSP_PI * bodyFreq / (float)sr;
        Mode body; body.wr = bd*std::cos(bw); body.wi = bd*std::sin(bw);
        body.gain = (0.4f + height*0.04f) * (1.0f - plateness);
        d.modes.push_back(body);
    }

    // ── Cymbal / hi-hat "chhhh / fsss": a thin metal surface's modes are so dense
    //    they perceptually blur into filtered noise. Synthesise as decaying,
    //    high-passed white noise. Silent for real hollow drums (plateness = 0). ──
    float noiseHP = std::clamp(3000.0f + 4500.0f*bright + f01*0.25f, 2500.0f, 10000.0f);
    d.noiseBP = Biquad::highpass(sr, noiseHP, 0.7);
    d.noiseBP.reset();
    d.noiseLevel = plateness * (0.55f + 0.35f * bright);
    float noiseTau = 0.05f + 0.70f * std::clamp(d.decayMul, 0.2f, 3.0f);   // hats short, crashes long
    d.noiseDec = std::exp(-1.0f / (std::max(0.02f, noiseTau) * (float)sr));

    d.attackBP = Biquad::lowpass(sr, std::clamp(3000.0f + f01, 2000.0f, 8000.0f), 0.7);
    d.attackBP.reset();
}

void DrumEngine::strike(Drum& d, float vel) {
    for (auto& mo : d.modes) mo.cr += vel;   // real impulse into every resonator
    d.attackEnv = vel * 0.6f;                // stick-click transient
    d.noiseEnv  = std::max(d.noiseEnv, vel); // trigger the cymbal / hi-hat shimmer
    d.vizEnv    = std::min(1.0f, d.vizEnv + vel);   // display-only flash (audio unaffected)
}

// ── Low-level keyboard hook: bound keys strike drums (works out of focus) ─────
static DrumEngine* g_drumEngine = nullptr;
LRESULT CALLBACK DrumKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_drumEngine) {
        auto* p = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
        bool down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        bool up   = (wParam == WM_KEYUP   || wParam == WM_SYSKEYUP);
        if (down || up) g_drumEngine->handleKey((int)p->vkCode, down);
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}
void DrumEngine::handleKey(int vk, bool down) {
    if (!down) { m_pressed.erase((DWORD)vk); return; }
    if (!m_pressed.insert((DWORD)vk).second) return;         // ignore OS auto-repeat
    int bind = m_bindTarget.load();
    std::lock_guard<std::mutex> lk(mx);
    if (bind >= 0) {                                         // capture-to-bind mode
        if (bind < (int)drums.size()) drums[(size_t)bind].vk = vk;
        m_bindTarget.store(-1);
        return;
    }
    for (auto& d : drums) if (d.vk == vk) strike(d, 0.95f);  // play any drum on this key
}
void DrumEngine::startHook() {
    g_drumEngine = this;
    m_hook = SetWindowsHookEx(WH_KEYBOARD_LL, DrumKeyboardProc, GetModuleHandle(nullptr), 0);
    if (!m_hook) std::cerr << "[DrumEngine] keyboard hook FAILED\n";
    else         std::cout << "[DrumEngine] key hook installed (bind keys in the panel)\n";
}
void DrumEngine::stopHook() {
    if (m_hook) { UnhookWindowsHookEx(m_hook); m_hook = nullptr; }
    g_drumEngine = nullptr;
}


bool DrumEngine::init(const std::map<std::string, std::string>& params) {
    auto get = [&](const std::string& k, const std::string& d) {
        auto it = params.find(k);
        return (it != params.end()) ? it->second : d;
    };
    sr = SAMPLE_RATE;
    masterVol = std::stof(get("master_volume", "0.7"));
    softClip = std::stof(get("soft_clip", "0.7"));

    int nDefault = std::clamp(std::stoi(get("num_drums", "3")), 0, 24);
    {
        std::lock_guard<std::mutex> lk(mx);
        const float defR[3] = {6.0f, 4.0f, 3.0f};
        const float defH[3] = {10.0f, 3.0f, 2.0f};
        const float defM[3] = {0, 0, 1};
        for (int i = 0; i < nDefault; ++i) {
            Drum d;
            d.key = midiToName(nextKeyMidi(i));
            d.radius = defR[i % 3];
            d.height = defH[i % 3];
            d.material = defM[i % 3];
            rebuild(d);
            drums.push_back(std::move(d));
        }
    }
    std::cout << "[DrumEngine] " << nDefault << " drum(s), modal synthesis, sr=" << sr << "\n";

    startHook();   // keyboard hook – stays here

    return true;
}


bool DrumEngine::createScreen() {
    if (!m_panel) {
        m_panel = std::make_unique<DrumPanel>(this);
        m_panel->start("LEPP - Drums", 940, 720);
    }
    return true;   // we have a custom screen
}

void DrumEngine::destroyScreen() {
    if (m_panel) {
        m_panel->stop();
        m_panel.reset();
    }
}


// ── panel API ───────────────────────────────────────────────────────────────
std::vector<DrumEngine::DrumInfo> DrumEngine::snapshot() const {
    std::lock_guard<std::mutex> lk(mx);
    std::vector<DrumInfo> out;
    for (auto& d : drums)
        out.push_back({ d.key, d.vk, d.radius, d.height, d.material, d.shape, d.decayMul, d.fundHz, d.vizEnv });
    return out;
}
void DrumEngine::beginBind(int idx) { m_bindTarget.store(idx); }
void DrumEngine::setGeometry(int idx, float radius, float height, float material, float shape, float decayMul) {
    std::lock_guard<std::mutex> lk(mx);
    if (idx < 0 || idx >= (int)drums.size()) return;
    Drum& d = drums[(size_t)idx];
    d.radius=radius; d.height=height; d.material=material; d.shape=shape; d.decayMul=decayMul;
    rebuild(d);
}
void DrumEngine::addDrum() {
    std::lock_guard<std::mutex> lk(mx);
    Drum d; d.key = midiToName(nextKeyMidi((int)drums.size()));
    rebuild(d); drums.push_back(std::move(d));
}
void DrumEngine::removeDrum(int idx) {
    std::lock_guard<std::mutex> lk(mx);
    if (idx >= 0 && idx < (int)drums.size()) drums.erase(drums.begin() + idx);
}
void DrumEngine::hit(int idx, float vel) {
    std::lock_guard<std::mutex> lk(mx);
    if (idx >= 0 && idx < (int)drums.size()) strike(drums[(size_t)idx], vel);
}

// ── play ──────────────────────────────────────────────────────────────────────
bool DrumEngine::noteOn(const std::string& noteName, std::optional<double>) {
    int midi = noteToMidi(noteName);
    std::lock_guard<std::mutex> lk(mx);
    for (auto& d : drums) if (noteToMidi(d.key) == midi) strike(d, 0.9f);
    return true;
}
void DrumEngine::noteOff(const std::string&) { /* drums ring out on their own */ }

void DrumEngine::renderBuffer(float* output, size_t frameCount, long long) {
    ampEnableFTZ();
    std::lock_guard<std::mutex> lk(mx);
    for (size_t i = 0; i < frameCount; ++i) {
        float mixv = 0.0f;
        for (auto& d : drums) {
            float s = 0.0f;
            for (auto& mo : d.modes) {                    // advance each complex resonator
                float nr = mo.cr*mo.wr - mo.ci*mo.wi;
                float ni = mo.cr*mo.wi + mo.ci*mo.wr;
                mo.cr = nr; mo.ci = ni;
                s += mo.gain * mo.cr;
            }
            if (d.attackEnv > 1e-4f) {                    // stick click transient
                s += d.attackEnv * d.attackBP.process(noise());
                d.attackEnv *= 0.995f;
            }
            if (d.noiseLevel > 0.0f && d.noiseEnv > 1e-4f) {  // cymbal/hi-hat "chhhh/fsss"
                s += d.noiseLevel * d.noiseEnv * d.noiseBP.process(noise());
                d.noiseEnv *= d.noiseDec;
            }
            mixv += s;
        }
        float x = mixv * masterVol;
        x = x / (1.0f + std::fabs(x) * softClip);         // soft saturation
        x = std::clamp(x, -1.0f, 1.0f);
        output[2*i] = x; output[2*i+1] = x;
    }
    // decay the display-only hit envelopes once per block (~120 ms visual fade)
    float vizDecay = std::exp(-(float)frameCount / (0.12f * (float)sr));
    for (auto& d : drums) d.vizEnv *= vizDecay;
}

void DrumEngine::shutdown() {
    stopHook();
    if (m_panel) m_panel.reset();
    std::lock_guard<std::mutex> lk(mx);
    drums.clear();
}


// ─── Raylib screen: lepp_fxui.exe "drums" ────────────────────────────────────
bool DrumEngine::createRaylibScreen() {
    using namespace fxpanel;
    std::vector<Row> rows = {
        knob("VOLUME", "OUTPUT", masterVol, 0.0f, 1.0f),
        knob("SOFT CLIP", "OUTPUT", softClip, 0.0f, 1.5f),
    };
    return open(m_ui, this, "drums", "LEPP Drums", std::move(rows),
        [this](fxui::Shared& s) {
            auto ds = snapshot();
            s.padCount = std::min<int>((int)ds.size(), fxui::kMaxPads);
            s.bindPad = bindTarget();
            for (int i = 0; i < s.padCount; ++i) {
                const DrumInfo& d = ds[(size_t)i];
                fxui::LivePad& p = s.pads[i];
                copyText(p.name, sizeof(p.name), d.key);
                copyText(p.key, sizeof(p.key), d.vk >= 0 ? vkName(d.vk) : std::string("--"));
                copyText(p.material, sizeof(p.material), materialName((int)d.material));
                p.radius = d.radius; p.height = d.height; p.materialF = d.material; p.shape = d.shape;
                p.decay = d.decayMul; p.hit = d.vizEnv; p.fund = d.fundHz;
            }
        },
        [this](const fxui::Cmd& c) {
            if (c.kind == fxui::DrumHit) hit(c.a);
            else if (c.kind == fxui::DrumBind) beginBind(c.a);
            else if (c.kind == fxui::DrumAdd) addDrum();
            else if (c.kind == fxui::DrumRemove) removeDrum(c.a);
            else if (c.kind == fxui::DrumGeometry) {
                auto ds = snapshot();
                if (c.a < 0 || c.a >= (int)ds.size()) return;
                const DrumInfo& d = ds[(size_t)c.a];
                setGeometry(c.a, c.b == 0 ? c.f : d.radius, c.b == 1 ? c.f : d.height, c.b == 2 ? c.f : d.material,
                            c.b == 3 ? c.f : d.shape, c.b == 4 ? c.f : d.decayMul);
            }
        });
}
