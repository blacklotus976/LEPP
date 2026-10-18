#undef UNICODE
#undef _UNICODE
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>   // MAX_PATH / GetTempPathA / ShellExecuteA — no longer pulled in via Win32Panel.h

#include "AmpEffect.h"
#include "ImGuiPanel.h"
#include "ImGuiAmpWidgets.h"
#include "DiagLog.h"
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <chrono>
#include <string>
#include <set>
#include <vector>
#include <fstream>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
using std::min;
using std::max;

// ═════════════════════════════════════════════════════════════════════════════
//  AmpPanel — Dear ImGui live window (see ImGuiPanel.h / ImGuiAmpWidgets.h).
//  Photoreal-leaning faceplate: gradient tolex chassis, gold/cream control
//  panel, brushed-metal knobs with drag-to-turn + specular highlight, lever
//  switches instead of flat rects, an arc-style VU pair, a glowing pilot
//  light, and two small decorative speaker cones. All the actual parameter
//  read/write plumbing (uiParams(), m_uiMutex/m_uiDirty, iptr for the
//  int-backed selectors) is unchanged from the previous GDI panel — only the
//  rendering moved.
// ═════════════════════════════════════════════════════════════════════════════
class AmpPanel : public ImGuiPanel {
public:
    explicit AmpPanel(AmpEffect* amp) : m_amp(amp) {}
protected:
    // Sections group the knobs so the (many) controls are legible. Each entry is a
    // header + the uiParams names it owns (continuous → knob, discrete → cell),
    // plus which side of the faceplate it's drawn in (0 = front/left, matching the
    // classic head layout; 1 = advanced/right — still always visible, never hidden
    // behind a tab, just organised the way a real amp's panel is organised).
    struct Group { const char* title; std::vector<const char*> names; int col; };


    void onClose() override {
        if (m_amp) m_amp->onScreenClosed();   // tell the effect the panel closed
    }


    void onFrame(ImGuiIO& io, int W, int H) override {
        using namespace AmpUI;
        ImDrawList* dl = ImGui::GetWindowDrawList();

        // ── Chassis (wood/tolex gradient) + faceplate (gold/cream gradient) ───
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2((float)W, (float)H),
            col(52, 34, 20, 255), col(52, 34, 20, 255), col(20, 12, 8, 255), col(20, 12, 8, 255));
        ImVec2 faceMin(14, 14), faceMax((float)W - 14, (float)H - 14);
        dl->AddRectFilledMultiColor(faceMin, faceMax,
            col(236, 208, 152, 255), col(236, 208, 152, 255), col(196, 164, 100, 255), col(196, 164, 100, 255));
        dl->AddRect(faceMin, faceMax, col(120, 90, 44, 255), 6.0f, 0, 2.0f);

        // ── Header plate: brand, pilot light, INFO, VU meters ─────────────────
        dl->AddRectFilled(ImVec2(22, 20), ImVec2((float)W - 22, 60), col(22, 15, 9, 255), 6.0f);
        dl->AddRect(ImVec2(22, 20), ImVec2((float)W - 22, 60), col(150, 118, 60, 255), 6.0f, 0, 1.5f);
        std::string title = "LEPP  -  " + m_amp->voicingSummary();
        dl->AddText(nullptr, 19.0f, ImVec2(56, 30), col(255, 212, 130, 255), title.c_str());

        ImGui::SetCursorScreenPos(ImVec2(30.0f, 32.0f));
        PilotLight(true);   // lit whenever the panel/effect is live

        ImGui::SetCursorScreenPos(ImVec2((float)W - 470.0f, 24.0f));
        VuMeter("IN", ImClamp(m_amp->meterIn(), 0.0f, 1.0f), ImVec2(90, 34));
        ImGui::SameLine(0, 12);
        VuMeter("OUT", ImClamp(m_amp->meterOut(), 0.0f, 1.0f), ImVec2(90, 34));

        ImGui::SetCursorScreenPos(ImVec2((float)W - 110.0f, 30.0f));
        if (ImGui::Button("? INFO", ImVec2(80, 22))) showInfo();

        auto params = m_amp->uiParams();
        auto find = [&](const char* nm)->int {
            for (size_t i=0;i<params.size();++i) if (std::string(params[i].name)==nm) return (int)i;
            return -1; };

        // discrete selectors
        struct Sel { const char* name; int count; const char* const* labels; };
        static const char* modL[]  = {"Tremolo","Chorus","Flanger","Phaser","Vibrato"};
        static const char* revL[]  = {"Spring","Hall","Plate","Room"};
        static const char* tubeL[] = {"6L6","EL34","KT88","6V6"};
        static const char* bstL[]  = {"Clean","TubeScrn","BluesBrk","Distort"};
        static const char* fxL[]   = {"Pre-Cab","Post-Cab"};
        static const std::set<std::string> toggleNames = {
            "comp_bypass","mod_bypass","delay_bypass","reverb_bypass","bright_bypass","cab_on",
            "preamp_bypass","eq_bypass","geq_bypass","power_bypass","wah_bypass" };
        auto selInfo = [&](const std::string& n)->Sel {
            if (n=="mod_type")    return {"MOD",5,modL};
            if (n=="reverb_type") return {"REV",4,revL};
            if (n=="tube_type")   return {"TUBE",4,tubeL};
            if (n=="boost_type")  return {"OD",4,bstL};
            if (n=="fx_order")    return {"ORDER",2,fxL};
            return {nullptr,0,nullptr};
        };

        // Front panel (left) mirrors a real head's layout, matching the reference
        // photo's row order (gain/master/output, presence/reverb, EQ, tremolo) —
        // just with every knob that panel implies actually present. Advanced
        // panel (right) holds everything else — always visible, not tabbed away.
        static const std::vector<Group> groups = {
            {"PREAMP",         {"preamp_bypass","drive","bright_bypass","preamp_stages","preamp_bias","noise_gate","gate_release"}, 0},
            {"TONE STACK",     {"eq_bypass","bass","mid","treble","scoop","cut"}, 0},
            {"POWER AMP",      {"power_bypass","master","sag","neg_feedback","power_scale","presence","resonance","tube_type"}, 0},
            {"TREMOLO / MOD",  {"mod_bypass","mod_type","mod_rate","mod_depth","mod_feedback","mod_mix"}, 0},
            {"CABINET / OUTPUT",{"cab_on","mic_axis","width","low_cut","high_cut","fx_order","output_vol"}, 0},

            {"BOOST PEDAL",    {"boost_gain","boost_type","boost_drive"}, 1},
            {"GRAPHIC EQ (dB)",{"geq_bypass","geq80","geq240","geq750","geq2200","geq6600"}, 1},
            {"COMPRESSOR",     {"comp_bypass","comp_thresh","comp_ratio","comp_attack","comp_release","comp_mix"}, 1},
            {"WAH",            {"wah_bypass","wah_depth","wah_rate","wah_q"}, 1},
            {"DELAY",          {"delay_bypass","delay_time","delay_fb","delay_mix"}, 1},
            {"REVERB",         {"reverb_bypass","reverb_type","reverb_decay","reverb_predelay","reverb_mix"}, 1},
        };

        const float cellStep = 132.0f, cellH = 26.0f;
        const float colX[2]  = { 20.0f, (float)W / 2.0f + 6.0f };
        const float colW     = (float)W / 2.0f - 30.0f;
        float colY[2] = { 70.0f, 70.0f };

        for (auto& g : groups) {
            int gcol = g.col;
            float boxX = colX[gcol];
            float y = colY[gcol];

            // Knobs and cells share ONE column pitch (cellStep) so mixed rows (most
            // groups have both) line up — knobs are narrower than that pitch, which
            // just spaces them a little more generously, matching a real panel's
            // even knob spacing rather than cramming them edge-to-edge.
            bool hasKnob = false;
            for (const char* nm : g.names) { if (!toggleNames.count(nm) && !selInfo(nm).name) hasKnob = true; }
            float perRowW = colW - 20.0f;
            int itemsPerRow = std::max(1, (int)(perRowW / cellStep));
            int rows = (int)((g.names.size() + itemsPerRow - 1) / (size_t)itemsPerRow);
            float rowH = hasKnob ? 84.0f : (cellH + 8.0f);
            float boxH = 34.0f + rows * rowH;

            ImGui::SetCursorScreenPos(ImVec2(boxX, y));
            BeginSection(g.title, ImVec2(colW, boxH));

            float x = boxX + 12.0f, rowTop = y + 30.0f; int inRow = 0;
            for (const char* nm : g.names) {
                int idx = find(nm); if (idx < 0) continue;
                Sel s = selInfo(nm);
                ImGui::SetCursorScreenPos(ImVec2(x, rowTop));
                if (s.name) {   // selector cell (int-backed — see UIParam.iptr)
                    int v = params[idx].iptr ? *params[idx].iptr : 0;
                    if (SelectorCell(nm, s.name, &v, s.count, s.labels, ImVec2(cellStep - 8, cellH)) && params[idx].iptr) {
                        std::lock_guard<std::mutex> lk(m_amp->m_uiMutex);
                        *params[idx].iptr = v; m_amp->m_uiDirty.store(true);
                    }
                    x += cellStep; ++inRow;
                    if (inRow >= itemsPerRow) { inRow = 0; x = boxX + 12.0f; rowTop += rowH; }
                } else if (toggleNames.count(nm)) {   // ON/OFF toggle cell
                    std::string lbl = std::string(nm).substr(0, std::string(nm).find('_'));
                    if (ToggleCell(nm, lbl.c_str(), params[idx].ptr, ImVec2(cellStep - 8, cellH))) {
                        std::lock_guard<std::mutex> lk(m_amp->m_uiMutex);
                        m_amp->m_uiDirty.store(true);
                    }
                    x += cellStep; ++inRow;
                    if (inRow >= itemsPerRow) { inRow = 0; x = boxX + 12.0f; rowTop += rowH; }
                } else {   // continuous knob
                    float v = *params[idx].ptr;
                    if (Knob(nm, params[idx].name, &v, params[idx].lo, params[idx].hi)) {
                        std::lock_guard<std::mutex> lk(m_amp->m_uiMutex);
                        *params[idx].ptr = v; m_amp->m_uiDirty.store(true);
                    }
                    x += cellStep; ++inRow;
                    if (inRow >= itemsPerRow) { inRow = 0; x = boxX + 12.0f; rowTop += rowH; }
                }
            }
            EndSection();
            colY[gcol] = y + boxH + 10.0f;
        }

        float y = std::max(colY[0], colY[1]);

        // Tap tempo (big footswitch-style circular button)
        ImGui::SetCursorScreenPos(ImVec2(24.0f, y));
        if (ImGui::Button("TAP\nTEMPO", ImVec2(64, 44))) m_amp->tapTempo();

        ImGui::SetCursorScreenPos(ImVec2(100.0f, y + 12.0f));
        ImGui::TextColored(ImVec4(0.5f, 0.4f, 0.25f, 1.0f),
            "drag a knob vertically to turn it (Shift = fine)  |  click a cell to cycle it  |  ?INFO = the math");

        // ── Small decorative speaker cones, tucked in the bottom corners ─────
        float speakerD = 84.0f;
        ImGui::SetCursorScreenPos(ImVec2(faceMin.x + 6.0f, faceMax.y - speakerD - 6.0f));
        SpeakerCone(speakerD);
        ImGui::SetCursorScreenPos(ImVec2(faceMax.x - speakerD - 6.0f, faceMax.y - speakerD - 6.0f));
        SpeakerCone(speakerD);
    }

    // ── The analytical, math-level explanation (opens in the text editor) ─────
    void showInfo() {
        char path[MAX_PATH]; GetTempPathA(MAX_PATH, path);
        std::string f = std::string(path) + "LEPP_Amp_Explained.txt";
        std::ofstream o(f);
        o <<
"LEPP SUPERSET AMP - ANALYTICAL REFERENCE (the real DSP + math)\n"
"================================================================\n\n"
"SIGNAL FLOW\n"
"  in -> boost(pedal) -> compressor -> [2x-oversampled CORE: bright cap ->\n"
"  N preamp tube stages(+gate) -> tone stack -> 5-band GEQ -> cut -> OD ->\n"
"  master -> power section(class/tube/bias/SAG/scaling) -> NFB(presence/\n"
"  resonance)] -> [FX order] mod / delay / reverb / cabinet -> limiter -> out\n\n"
"BIQUAD (every EQ/filter). Transposed Direct-Form II, RBJ cookbook coeffs:\n"
"  y[n] = b0*x[n] + z1;  z1 = b1*x[n] - a1*y[n] + z2;  z2 = b2*x[n] - a2*y[n]\n"
"  Transfer fn H(z) = (b0 + b1 z^-1 + b2 z^-2)/(1 + a1 z^-1 + a2 z^-2).\n"
"  w0 = 2*pi*fc/fs, alpha = sin(w0)/(2Q). Peaking/shelf/LP/HP/BP all use these.\n\n"
"DRIVE / PREAMP TUBE STAGE (asymmetric tanh, per stage):\n"
"  y = ( tanh(d*x + b) - tanh(b) ) / ( tanh(d + b) - tanh(b) ),  d=1+0.6*drive.\n"
"  The bias b (preamp_bias) offsets the curve -> EVEN harmonics (tube warmth);\n"
"  a symmetric clipper (b=0) makes only ODD harmonics ('fuzz'). N stages cascade,\n"
"  each followed by an inter-stage high-pass (kills blocking-distortion mud).\n"
"  NOISE GATE: g += (|x|>=thr?0.3:0.01)*(target-g); output *= g.\n\n"
"OVERSAMPLING (2x): the CORE runs at 2*fs so clipping harmonics above Nyquist\n"
"  don't alias back as fizz. up = zero-stuff(x*2) through a 4th-order Butterworth\n"
"  LP; nonlinearity; down = same LP then decimate. Core biquads are built at 2*fs.\n\n"
"TONE STACK: lowShelf(bass) . peaking(mid @ mid_freq, swept) . highShelf(treble)\n"
"  . peaking(-scoop @ 650Hz)  [gains ~ (knob-5)*1.8 dB]. GEQ = 5 peaking biquads\n"
"  at 80/240/750/2200/6600 Hz, +-12 dB. cut = lowShelf(-2.4*cut dB @ 1.2k).\n\n"
"POWER AMP:\n"
"  drive = (master/5)/max(0.2,power_scale)   (low 'wattage' breaks up sooner).\n"
"  SAG (supply droop): e += (|y|>e?0.6:0.02)*(|y|-e); y *= 1 - sag*min(1,e).\n"
"  powerClip (smooth knee): for |v|>k=0.7, v = k + 0.3*tanh((|v|-k)/0.3), then /norm.\n"
"  tube_type scales drive (6L6=1.0, EL34=1.2, KT88=1.4, 6V6=0.8); class A bites\n"
"  a touch harder; cold bias adds a crossover edge ~ (0.5-bias)*exp(-8|v|).\n"
"  NFB: presence = highShelf, resonance = lowShelf, both scaled by (1-neg_fb).\n\n"
"WAH: a 0-dB BANDPASS (b0=alpha,b1=0,b2=-alpha) whose centre sweeps between\n"
"  wah_min..wah_max by an LFO (lfo mode) or the input envelope (auto). Output =\n"
"  0.15*dry + 0.9*band. (A 0-dB bandpass isolates a moving band; the old +10 dB\n"
"  high-Q PEAK could self-resonate into an added 'note' - fixed.)\n\n"
"COMPRESSOR (feed-forward, soft): env follows |L|+|R| with independent attack &\n"
"  release coeffs c = 1-exp(-1/(t_ms*0.001*fs)); if env>thr, gain = (env/thr)^\n"
"  (-1/ratio); out = dry*(1-mix) + dry*gain*mix.\n\n"
"MODULATION:\n"
"  Tremolo: g = 1 - depth*(0.5-0.5 sin(wt)); amplitude mod.\n"
"  Chorus/Flanger/Vibrato: fractional modulated delay d = base + depth*LFO;\n"
"    flanger adds feedback; vibrato outputs 100% wet.\n"
"  Phaser: 6 cascaded 1st-order ALLPASS a(z)=(-c+z^-1)/(1-c z^-1) with c swept\n"
"    by the LFO + feedback -> moving notches (a real phaser, not a flanger).\n\n"
"DELAY: y[n] = x[n-D] ; feedback path low-passed (natural darkening repeats).\n"
"  Tap tempo sets D from the average of your last two taps.\n\n"
"REVERB (Freeverb): input g -> 8 parallel lowpass-COMBS (y=buf; store=y*d2+\n"
"  store*d1; buf=x+store*fb) summed -> 4 series ALLPASS diffusers. reverb_decay\n"
"  -> comb feedback (room size); type sets damping/size (Spring/Hall/Plate/Room);\n"
"  predelay is a short pre-tank delay. Denormal flush keeps tails CPU-cheap.\n\n"
"CABINET: highpass(low_cut) . peaking(speaker resonance) . lowpass(high_cut,\n"
"  tilted by mic_axis) per channel; small room early reflection; then stereo\n"
"  width M/S spread: L=mid+width*(L-mid). (Analytic model; IR convolution TBD.)\n\n"
"OUTPUT LIMITER (0-latency): env = max(peak, env*0.9995); if env>0.95 ceiling,\n"
"  g = 0.95/env -> a musical squeeze instead of hard digital clipping.\n\n"
"NOTE: gains (drive/master/boost/output/sag) are one-pole SMOOTHED to avoid\n"
"  zipper noise; the whole chain is 0-latency (only sub-ms oversampler group\n"
"  delay) and denormal-guarded (flush-to-zero).\n";
        o.close();
        ShellExecuteA(nullptr, "open", f.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

private:
    AmpEffect* m_amp;
};

// ═════════════════════════════════════════════════════════════════════════════

AmpEffect::AmpEffect() = default;    // defined here where AmpPanel is complete
AmpEffect::~AmpEffect() = default;

std::vector<AmpEffect::UIParam> AmpEffect::uiParams() {
    return {
        {"drive",       &inputGain,    0.1f, 10.0f},
        {"bass",        &bass,         0.0f, 10.0f},
        {"mid",         &mid,          0.0f, 10.0f},
        {"treble",      &treble,       0.0f, 10.0f},
        {"scoop",       &scoop,        0.0f, 10.0f},
        {"master",      &master,       0.0f, 10.0f},
        {"presence",    &presence,     0.0f, 10.0f},
        {"resonance",   &resonance,    0.0f, 10.0f},
        {"sag",         &sagAmount,    0.0f, 1.0f},
        {"neg_feedback",&negFeedback,  0.0f, 1.0f},
        {"power_scale", &powerScale,   0.05f,1.0f},
        {"mic_axis",    &micAxis,      0.0f, 1.0f},
        {"width",       &width,        0.0f, 1.0f},
        {"wah_depth",   &wahDepth,     0.0f, 1.0f},
        {"wah_rate",    &wahRate,      0.1f, 8.0f},
        {"wah_q",       &wahQ,         0.5f, 12.0f},
        {"output_vol",  &outputVolume, 0.0f, 1.5f},
        {"cut",         &cut,          0.0f, 10.0f},
        {"geq80",       &geq80,        -12.0f, 12.0f},
        {"geq240",      &geq240,       -12.0f, 12.0f},
        {"geq750",      &geq750,       -12.0f, 12.0f},
        {"geq2200",     &geq2200,      -12.0f, 12.0f},
        {"geq6600",     &geq6600,      -12.0f, 12.0f},
        {"comp_thresh", &compThreshold, 0.0f, 1.0f},
        {"comp_ratio",  &compRatio,     1.0f, 10.0f},
        {"comp_attack", &compAttack,    1.0f, 50.0f},
        {"comp_release",&compRelease,  10.0f, 400.0f},
        {"comp_mix",    &compMix,       0.0f, 1.0f},
        {"boost_gain",  &boostGain,     1.0f, 10.0f},
        {"boost_drive", &boostDrive,    0.0f, 10.0f},
        {"mod_rate",    &modRate,       0.1f, 10.0f},
        {"mod_depth",   &modDepth,      0.0f, 1.0f},
        {"mod_feedback",&modFeedback,   0.0f, 0.9f},
        {"mod_mix",     &modMix,        0.0f, 1.0f},
        {"delay_time",  &delayTime,    10.0f, 2000.0f},
        {"delay_fb",    &delayFeedback, 0.0f, 0.9f},
        {"delay_mix",   &delayMix,      0.0f, 1.0f},
        {"reverb_decay",&reverbDecay,   0.5f, 5.0f},
        {"reverb_predelay",&reverbPreDelay, 0.0f, 100.0f},
        {"reverb_mix",  &reverbMix,     0.0f, 1.0f},
        // "professional" knobs that existed in the DSP but weren't live-tweakable:
        {"noise_gate",  &gateThreshold, 0.0f, 1.0f},
        {"gate_release",&gateReleaseMs, 10.0f, 500.0f},
        {"preamp_stages",&preampStages, 1.0f, 5.0f},
        {"preamp_bias", &preampBias,    0.0f, 0.5f},
        {"low_cut",     &lowCut,       20.0f, 400.0f},
        {"high_cut",    &highCut,   1500.0f, 12000.0f},
        // discrete int-backed selectors (rendered as cells by the panel). iptr is
        // set so the panel reads/writes the real int directly instead of
        // reinterpreting its bytes through a float* (that used to corrupt the
        // int on the very first click — see the UIParam comment in AmpEffect.h).
        {"mod_type",    nullptr, 0.0f, 4.0f, &modType},
        {"reverb_type", nullptr, 0.0f, 3.0f, &reverbType},
        {"tube_type",   nullptr, 0.0f, 3.0f, &tubeType},
        {"boost_type",  nullptr, 0.0f, 3.0f, &boostType},
        {"fx_order",    nullptr, 0.0f, 1.0f, &fxOrder},
        {"comp_bypass", &compBypass,   0.0f, 1.0f},
        {"mod_bypass",  &modBypass,    0.0f, 1.0f},
        {"delay_bypass",&delayBypass,  0.0f, 1.0f},
        {"reverb_bypass",&reverbBypass,0.0f, 1.0f},
        {"bright_bypass",&brightBypass,0.0f, 1.0f},
        {"cab_on",      &cabOn,        0.0f, 1.0f},
        {"preamp_bypass",&preampBypass,0.0f, 1.0f},
        {"eq_bypass",   &eqBypass,     0.0f, 1.0f},
        {"geq_bypass",  &geqBypass,    0.0f, 1.0f},
        {"power_bypass",&powerBypass,  0.0f, 1.0f},
        {"wah_bypass",  &wahBypass,    0.0f, 1.0f},
    };
}

std::map<std::string, std::string> AmpEffect::currentSettings() const {
    // The panel's knob names, translated to the init() keys where they differ.
    static const std::map<std::string, std::string> rename = {
        { "neg_feedback", "negative_feedback" }, { "output_vol", "output_volume" }, { "cab_on", "cabinet_on" } };
    std::map<std::string, std::string> out;
    char b[64];
    for (const auto& p : const_cast<AmpEffect*>(this)->uiParams()) {
        if (p.iptr) sprintf_s(b, "%d", *p.iptr);
        else if (p.ptr) sprintf_s(b, "%.9g", *p.ptr);
        else continue;
        auto it = rename.find(p.name);
        out[it != rename.end() ? it->second : p.name] = b;
    }
    out["amp_model"] = model;          out["tone_model"] = toneModel;
    out["power_class"] = powerClass;   out["cabinet_type"] = cabType;
    out["wah_mode"] = wahMode;
    sprintf_s(b, "%.9g", midFreqHz);  out["mid_freq_hz"] = b;
    sprintf_s(b, "%.9g", bias);       out["power_bias"] = b;
    sprintf_s(b, "%.9g", roomAmount); out["room"] = b;
    sprintf_s(b, "%.9g", wahMin);     out["wah_min_hz"] = b;
    sprintf_s(b, "%.9g", wahMax);     out["wah_max_hz"] = b;
    sprintf_s(b, "%d", (int)preampStages); out["preamp_stages"] = b;
    return out;
}

std::string AmpEffect::voicingSummary() const {
    return model + " | " + powerClass + " | cab:" + (cabOn > 0.5f ? cabType : std::string("off"))
         + (osFactor > 1 ? " | " + std::to_string(osFactor) + "x-OS" : "");
}

// ── config ────────────────────────────────────────────────────────────────────
bool AmpEffect::init(const std::map<std::string, std::string>& p, int sampleRate) {
    // 1. Extract sample rate: prefer an explicit override in params, else use
    //    the host-provided sampleRate (matches ISoundEffect's contract).
    auto srIt = p.find("sample_rate");
    sr = (srIt != p.end()) ? std::stod(srIt->second) : (double)sampleRate;
    
    auto get = [&](const std::string& k, const std::string& d) {
        auto it = p.find(k); return (it != p.end()) ? it->second : d;
    };

    // Works at any rate. The per-sample time constants below were tuned at
    // 44.1 kHz: rs rescales them so attack/release/smoothing TIMES stay the
    // same at 48k, 96k, 192k... (at 44.1k every value is exactly the original).
    // Oversampling exists to push distortion aliasing above hearing; at
    // >= 88.2 kHz the base rate already does that, so the default is 2x only
    // below it ("oversample" in params still forces 1 or 2).
    const double rs = 44100.0 / std::max(8000.0, sr);
    // Core rate ~384 kHz: 8x below 88.2k, 4x up to 96k, 2x above. A hi-gain
    // cascade is nearly a square wave (harmonics fall only 6 dB/octave), so
    // each doubling buys ~6 dB less aliasing; measured in
    // tests/recording_tests.cpp, 8x costs ~12% of one core. "oversample" in
    // params forces 1/2/4/8/16.
    const int osDefault = (sr < 88200.0) ? 8 : (sr < 176400.0 ? 4 : 2);
    osFactor = std::stoi(get("oversample", std::to_string(osDefault)));
    osFactor = (osFactor >= 16) ? 16 : (osFactor >= 8) ? 8 : (osFactor >= 4) ? 4 : (osFactor >= 2 ? 2 : 1);
    coreFs   = sr * osFactor;
    envScale = (float)(rs / osFactor);
    // Minimum-phase stages by default: ~0.1 ms instead of ~1.6 ms at 8x, same
    // image rejection (tests/recording_tests.cpp). A guitarist hears this
    // delay on every note; "os_phase=linear" restores the linear-phase FIR.
    os.init(osFactor, 100.0, get("os_phase", "min") != "linear");
    auto perRate = [&](float perSampleAt44k) {   // keep a per-sample decay's TIME constant
        return rs == 1.0 ? perSampleAt44k : (float)std::pow((double)perSampleAt44k, rs);
    };
    m_meterDecay = perRate(0.999f);
    m_limDecay   = perRate(0.9995f);
    m_smoothCoef = rs == 1.0 ? 0.004f : (float)(1.0 - std::pow(1.0 - 0.004, rs));
    m_wahBlockRs = rs;

    model         = get("amp_model", "crunch");
    inputGain     = std::stof(get("drive", "1.0"));
    preampStages  = (float)std::clamp(std::stoi(get("preamp_stages", "0")), 0, 5);
    preampBias    = std::stof(get("preamp_bias", "-1"));
    gateThreshold = std::clamp(std::stof(get("noise_gate", "0.0")), 0.0f, 1.0f);
    gateReleaseMs = std::clamp(std::stof(get("gate_release", "150.0")), 10.0f, 500.0f);

    bass      = std::stof(get("bass",   "5.0"));
    mid       = std::stof(get("mid",    "5.0"));
    treble    = std::stof(get("treble", "5.0"));
    midFreqHz = std::stof(get("mid_freq_hz", "650.0"));
    scoop     = std::stof(get("scoop", "0.0"));
    toneModel = get("tone_model", "american");

    master      = std::stof(get("master", "5.0"));
    powerClass  = get("power_class", "AB");
    bias        = std::clamp(std::stof(get("power_bias", "0.5")), 0.0f, 1.0f);
    sagAmount   = std::clamp(std::stof(get("sag", "0.25")), 0.0f, 1.0f);
    negFeedback = std::clamp(std::stof(get("negative_feedback", "0.5")), 0.0f, 1.0f);
    powerScale  = std::clamp(std::stof(get("power_scale", "1.0")), 0.05f, 1.0f);

    presence  = std::stof(get("presence", "5.0"));
    resonance = std::stof(get("resonance", "5.0"));

    cabOn     = (get("cabinet_on", "1") != "0") ? 1.0f : 0.0f;
    cabType   = get("cabinet_type", "4x12");
    micAxis   = std::clamp(std::stof(get("mic_axis", "0.5")), 0.0f, 1.0f);
    lowCut    = std::stof(get("low_cut",  "80.0"));
    highCut   = std::stof(get("high_cut", "5200.0"));
    roomAmount= std::clamp(std::stof(get("room", "0.0")), 0.0f, 1.0f);
    width     = std::clamp(std::stof(get("width", "0.25")), 0.0f, 1.0f);

    outputVolume = std::stof(get("output_volume", "0.7"));

    wahMode  = get("wah_mode", "lfo");
    wahRate  = std::stof(get("wah_rate",   "2.0"));
    wahDepth = std::clamp(std::stof(get("wah_depth", "0.0")), 0.0f, 1.0f);
    wahQ     = std::stof(get("wah_q",      "4.0"));
    wahMin   = std::stof(get("wah_min_hz", "400.0"));
    wahMax   = std::stof(get("wah_max_hz", "1800.0"));

    compThreshold = std::clamp(std::stof(get("comp_thresh", "0.5")), 0.0f, 1.0f);
    compRatio     = std::clamp(std::stof(get("comp_ratio", "3.0")), 1.0f, 10.0f);
    compAttack    = std::clamp(std::stof(get("comp_attack", "5.0")), 1.0f, 50.0f);
    compRelease   = std::clamp(std::stof(get("comp_release", "80.0")), 10.0f, 400.0f);
    compMix       = std::clamp(std::stof(get("comp_mix", "0.5")), 0.0f, 1.0f);

    boostGain  = std::clamp(std::stof(get("boost_gain", "1.0")), 1.0f, 10.0f);
    boostType  = std::clamp(std::stoi(get("boost_type", "0")), 0, 3);
    boostDrive = std::clamp(std::stof(get("boost_drive", "5.0")), 0.0f, 10.0f);

    modType     = std::clamp(std::stoi(get("mod_type", "0")), 0, 4);
    modRate     = std::clamp(std::stof(get("mod_rate", "2.0")), 0.1f, 10.0f);
    modDepth    = std::clamp(std::stof(get("mod_depth", "0.5")), 0.0f, 1.0f);
    modFeedback = std::clamp(std::stof(get("mod_feedback", "0.0")), 0.0f, 0.9f);
    modMix      = std::clamp(std::stof(get("mod_mix", "0.5")), 0.0f, 1.0f);

    delayTime     = std::clamp(std::stof(get("delay_time", "500.0")), 10.0f, 2000.0f);
    delayFeedback = std::clamp(std::stof(get("delay_fb", "0.3")), 0.0f, 0.9f);
    delayMix      = std::clamp(std::stof(get("delay_mix", "0.3")), 0.0f, 1.0f);

    reverbType    = std::clamp(std::stoi(get("reverb_type", "0")), 0, 3);
    reverbDecay   = std::clamp(std::stof(get("reverb_decay", "2.0")), 0.5f, 5.0f);
    reverbPreDelay= std::clamp(std::stof(get("reverb_predelay", "20.0")), 0.0f, 100.0f);
    reverbMix     = std::clamp(std::stof(get("reverb_mix", "0.3")), 0.0f, 1.0f);

    brightBypass = std::clamp(std::stof(get("bright_bypass", "1.0")), 0.0f, 1.0f);
    cut          = std::clamp(std::stof(get("cut", "5.0")), 0.0f, 10.0f);
    geq80  = std::clamp(std::stof(get("geq80",  "0.0")), -12.0f, 12.0f);
    geq240 = std::clamp(std::stof(get("geq240", "0.0")), -12.0f, 12.0f);
    geq750 = std::clamp(std::stof(get("geq750", "0.0")), -12.0f, 12.0f);
    geq2200= std::clamp(std::stof(get("geq2200","0.0")), -12.0f, 12.0f);
    geq6600= std::clamp(std::stof(get("geq6600","0.0")), -12.0f, 12.0f);
    tubeType = std::clamp(std::stoi(get("tube_type", "0")), 0, 3);
    fxOrder  = std::clamp(std::stoi(get("fx_order", "0")), 0, 1);

    compBypass   = std::clamp(std::stof(get("comp_bypass", "1.0")), 0.0f, 1.0f);
    modBypass    = std::clamp(std::stof(get("mod_bypass", "1.0")), 0.0f, 1.0f);
    delayBypass  = std::clamp(std::stof(get("delay_bypass", "1.0")), 0.0f, 1.0f);
    reverbBypass = std::clamp(std::stof(get("reverb_bypass", "1.0")), 0.0f, 1.0f);
    preampBypass = std::clamp(std::stof(get("preamp_bypass", "1.0")), 0.0f, 1.0f);
    eqBypass     = std::clamp(std::stof(get("eq_bypass", "1.0")), 0.0f, 1.0f);
    geqBypass    = std::clamp(std::stof(get("geq_bypass", "1.0")), 0.0f, 1.0f);
    powerBypass  = std::clamp(std::stof(get("power_bypass", "1.0")), 0.0f, 1.0f);
    wahBypass    = std::clamp(std::stof(get("wah_bypass", "1.0")), 0.0f, 1.0f);

    // ── Fixed-size buffers (allocated ONCE — never on the audio thread) ───────
    delayBufL.assign((size_t)(sr * 2.0), 0.0f);
    delayBufR.assign((size_t)(sr * 2.0), 0.0f);
    modDelayL.assign((size_t)(sr * 0.05), 0.0f);
    modDelayR.assign((size_t)(sr * 0.05), 0.0f);
    preL.assign((size_t)(sr * 0.2) + 4, 0.0f);
    preR.assign((size_t)(sr * 0.2) + 4, 0.0f);
    // Cabinet room early-reflection lines: sized from sr with headroom, instead
    // of the old fixed 2048-sample array that overflowed past ~46 kHz.
    roomL.assign((size_t)(sr * 0.05) + 64, 0.0f);
    roomR.assign((size_t)(sr * 0.05) + 64, 0.0f);

    // Freeverb comb/allpass tunings (base @44.1k), scaled to sr; R adds the spread.
    static const int cTune[8]  = {1116,1188,1277,1356,1422,1491,1557,1617};
    static const int aTune[4]  = {556,441,341,225};
    const int spread = 23;
    const double scl = sr / 44100.0;
    for (int i = 0; i < 8; ++i) {
        combSizesL[i] = (int)(cTune[i] * scl);
        combSizesR[i] = (int)((cTune[i] + spread) * scl);
    }
    combBankL.setSizes(combSizesL);
    combBankR.setSizes(combSizesR);
    for (int i = 0; i < 4; ++i) {
        apL[i].setSize((int)(aTune[i] * scl));           apL[i].feedback = 0.5f;
        apR[i].setSize((int)((aTune[i] + spread) * scl)); apR[i].feedback = 0.5f;
    }

    // Smoothers seeded to current values.
    sDrive.init(inputGain, m_smoothCoef); sMaster.init(master, m_smoothCoef); sBoost.init(boostGain, m_smoothCoef);
    sOutVol.init(outputVolume, m_smoothCoef); sSag.init(sagAmount, m_smoothCoef);

    applyModel();
    rebuildFilters();

    {
        char sb[256];
        sprintf_s(sb, "=== amp init: model='%s' sr=%.1f drive=%.2f master=%.2f preampStages=%.1f gateThr=%.2f osFactor=%d ===",
                  model.c_str(), sr, inputGain, master, preampStages, gateThreshold, osFactor);
        diagLog("SESSION", sb);
    }

    return true;
}

bool AmpEffect::createScreen() {
    if (m_panel && m_panel->isAlive()) return false;   // already open
    if (m_panel) m_panel.reset();   // stale (natively closed) — safe here, we're not on its own thread
    m_panel = std::make_unique<AmpPanel>(this);
    m_panel->start("LEPP - Amp", 1500, 1040);
    return true;
}

void AmpEffect::destroyScreen() {
    if (m_panel) {
        m_panel->stop();
        m_panel.reset();
    }
}

void AmpEffect::onScreenClosed() {
    // Called from AmpPanel::onClose(), which runs ON THE PANEL'S OWN
    // background thread — must not touch m_panel here (that's a self-
    // destruct/self-join hazard; see ImGuiPanel::onClose's comment). Just
    // update the base class's tracked visibility; m_panel's stale pointer
    // gets cleaned up later, from the main thread, in createScreen() above.
    IVisualizable::onScreenClosed();
}

void AmpEffect::applyModel() {
    int   stages = (int)preampStages;
    float asym   = preampBias;
    if (model == "clean")        { if (!stages) stages = 1; if (asym < 0) asym = 0.04f; }
    else if (model == "crunch")  { if (!stages) stages = 2; if (asym < 0) asym = 0.12f; }
    else if (model == "lead")    { if (!stages) stages = 3; if (asym < 0) asym = 0.20f; }
    else if (model == "hi_gain") { if (!stages) stages = 4; if (asym < 0) asym = 0.28f; }
    else if (model == "bass")    { if (!stages) stages = 2; if (asym < 0) asym = 0.08f; }
    else if (model == "acoustic"){ if (!stages) stages = 1; if (asym < 0) asym = 0.02f; }
    else                         { if (!stages) stages = 2; if (asym < 0) asym = 0.12f; }
    preampStages = (float)std::clamp(stages, 1, 5);
    preampBias   = (asym < 0) ? 0.12f : asym;
    stageMakeup  = std::pow(1.18f, preampStages);
    stageMakeup  = 1.0f / max(1.0f, stageMakeup * 0.6f) + 0.7f;
}

void AmpEffect::rebuildFilters() {
    const double f = coreFs;   // the nonlinear core runs oversampled
    // 35Hz: was 18Hz, which barely does anything (nearly DC-only) and was never
    // actually applied in process() anyway — see the dcBlock.process() call
    // added there. 35Hz sits safely below even drop-C's ~65Hz fundamental while
    // still cutting mains-hum-range rumble and handling/cable noise before it
    // ever reaches the gate or the drive stage.
    dcBlock   = Biquad::highpass(sr, 35.0, 0.707);
    brightCap = Biquad::highShelf(f, 2000.0, 3.0 + inputGain * 1.5, 0.8);

    double hp = (model == "bass") ? 30.0 : 110.0;
    for (auto& q : interStageHP) q = Biquad::highpass(f, hp, 0.707);

    double bassHz = 110, midHz = midFreqHz, trebHz = 2600;
    if (toneModel == "british") { bassHz = 130; trebHz = 3000; }
    else if (toneModel == "modern") { bassHz = 100; trebHz = 3500; }
    bassFilt   = Biquad::lowShelf (f, bassHz, (bass   - 5.0f) * 1.8, 0.9);
    midFilt    = Biquad::peaking  (f, midHz,  (mid    - 5.0f) * 1.8, 0.7);
    trebleFilt = Biquad::highShelf(f, trebHz, (treble - 5.0f) * 1.8, 0.9);
    scoopFilt  = Biquad::peaking  (f, 650.0,  -(scoop) * 1.4, 0.9);

    float nfb = 0.5f + (1.0f - negFeedback);
    presenceFilt  = Biquad::highShelf(f, 3500.0, (presence  - 5.0f) * 1.2 * nfb, 0.8);
    resonanceFilt = Biquad::lowShelf (f,  100.0, (resonance - 5.0f) * 1.2 * nfb, 0.8);

    cutFilt = Biquad::lowShelf(f, 1200.0, -2.4f * cut, 0.8);

    static const float geqFreqs[5] = { 80.0f, 240.0f, 750.0f, 2200.0f, 6600.0f };
    float geqGains[5] = { geq80, geq240, geq750, geq2200, geq6600 };
    for (int i = 0; i < 5; ++i) geqFilters[i] = Biquad::peaking(f, geqFreqs[i], geqGains[i], 1.0);

    // Cabinet lives at base rate (after downsampling).
    double resHz=110, resDb=4.5, resQ=1.2, lp=(double)highCut, hpc=(double)lowCut;
    if (cabType == "1x12")      { resHz=150; resDb=3.0; lp=min(lp,4800.0); }
    else if (cabType == "2x12") { resHz=130; resDb=3.5; lp=min(lp,5000.0); }
    else if (cabType == "4x12") { resHz=110; resDb=4.5; lp=min(lp,5400.0); }
    else if (cabType == "open_back") { resHz=140; resDb=2.5; lp=min(lp,6000.0); hpc=max(hpc,70.0);}
    else if (cabType == "bass_8x10") { resHz=60;  resDb=5.0; lp=min(lp,3500.0); hpc=min(hpc,40.0);}
    double axisDb = (micAxis - 0.5) * 6.0;
    cabResL = Biquad::peaking(sr, resHz, resDb, resQ);
    cabResR = Biquad::peaking(sr, resHz, resDb, resQ);
    cabLowL = Biquad::lowpass(sr, std::clamp(lp + axisDb*100.0, 1500.0, 12000.0), 0.707);
    cabLowR = Biquad::lowpass(sr, std::clamp(lp + axisDb*100.0, 1500.0, 12000.0), 0.707);
    cabHighL= Biquad::highpass(sr, hpc, 0.707);
    cabHighR= Biquad::highpass(sr, hpc, 0.707);
    roomDelayL = std::clamp((int)(0.011 * sr), 1, (int)roomL.size() - 1);
    roomDelayR = std::clamp((int)(0.013 * sr), 1, (int)roomR.size() - 1);

    // Delay feedback tone (base rate).
    delayToneL = Biquad::lowpass(sr, 4000.0, 0.707);
    delayToneR = Biquad::lowpass(sr, 4000.0, 0.707);

    buildReverb();   // updates comb/allpass gains only (no allocation)
    // NOTE: we deliberately do NOT reset() here — a knob tweak must not wipe the
    // reverb/delay tails or click the filters. New biquad coefficients settle on
    // the existing state (standard for live tweaks). reset() is init/engine-swap only.
}

void AmpEffect::buildReverb() {
    // reverbDecay (0.5..5) → room size (feedback). Type sets damping/character.
    float roomsize = std::clamp(0.62f + (reverbDecay - 2.0f) * 0.075f, 0.30f, 0.96f);
    float damp;
    switch (reverbType) {
        case 0: damp = 0.20f; roomsize *= 0.92f; break;  // spring: brighter, tighter
        case 1: damp = 0.55f; roomsize  = std::min(0.965f, roomsize*1.03f); break; // hall: dark, long
        case 2: damp = 0.15f; break;                     // plate: bright, dense
        default:damp = 0.35f; roomsize *= 0.95f; break;  // room
    }
    float fb = roomsize * 0.28f + 0.7f;
    combBankL.setParams(fb, damp);
    combBankR.setParams(fb, damp);

    // Bands at exactly 0 dB are the identity: skip them (bit-identical, saves
    // up to ~30% of the amp at default settings). A band that turns back on
    // starts from a cleared state.
    auto setOn = [&](int bit, bool on, Biquad& q) {
        const bool was = (m_eqOn >> bit) & 1u;
        if (on && !was) q.reset();
        m_eqOn = on ? (m_eqOn | (1u << bit)) : (m_eqOn & ~(1u << bit));
    };
    setOn(0, bass != 5.0f, bassFilt);  setOn(1, mid != 5.0f, midFilt);
    setOn(2, scoop != 0.0f, scoopFilt); setOn(3, treble != 5.0f, trebleFilt);
    setOn(4, cut != 0.0f, cutFilt);
    const float geqNow[5] = { geq80, geq240, geq750, geq2200, geq6600 };
    for (int i = 0; i < 5; ++i) setOn(5 + i, geqNow[i] != 0.0f, geqFilters[(size_t)i]);
}

void AmpEffect::reset() {
    dcBlock.reset(); brightCap.reset();
    for (auto& q : interStageHP) q.reset();
    bassFilt.reset(); midFilt.reset(); scoopFilt.reset(); trebleFilt.reset();
    presenceFilt.reset(); resonanceFilt.reset();
    cabResL.reset(); cabLowL.reset(); cabHighL.reset();
    cabResR.reset(); cabLowR.reset(); cabHighR.reset();
    cutFilt.reset(); for (auto& q : geqFilters) q.reset();
    wahFilt.reset(); wahPhase = 0.f; wahEnv = 0.f;
    std::fill(roomL.begin(), roomL.end(), 0.f); std::fill(roomR.begin(), roomR.end(), 0.f);
    roomPosL = roomPosR = 0;
    sagEnv = 0.f; gateEnv = 0.f; compEnv = 0.f; modPhase = 0.f;
    os.reset();
    for (auto& a : m_stageAdaa) a.reset();
    m_boostAdaa.reset(); m_boostClip.reset();
    delayToneL.reset(); delayToneR.reset();
    delayPosL = delayPosR = 0; modDelayPos = 0; delaySmS = -1.0f; prePosL = prePosR = 0;
    std::fill(delayBufL.begin(), delayBufL.end(), 0.0f);
    std::fill(delayBufR.begin(), delayBufR.end(), 0.0f);
    std::fill(modDelayL.begin(), modDelayL.end(), 0.0f);
    std::fill(modDelayR.begin(), modDelayR.end(), 0.0f);
    std::fill(preL.begin(), preL.end(), 0.0f);
    std::fill(preR.begin(), preR.end(), 0.0f);
    combBankL.reset(); combBankR.reset();
    for (auto& a : apL) a.reset();   for (auto& a : apR) a.reset();
    for (auto& a : phaserL) a.reset(); for (auto& a : phaserR) a.reset();
    phaserZL = phaserZR = 0.f;
}

// ── Nonlinear core (runs at coreFs, wrapped in 2× oversampling) ───────────────
float AmpEffect::preamp(float x) {
    // Full bypass — raw signal, no drive/waveshaping/gate. Diagnostic tool as
    // much as a feature: toggle this off to check whether noise/hiss is being
    // generated (or amplified) by the preamp stage specifically.
    if (preampBypass < 0.5f) return x;

    // ── Noise gate: soft-knee downward expander, PRE-distortion ────────────────
    // Real noise-gate pedals sit in FRONT of the amp, not after it — because
    // once quiet hiss/hum has been run through cascaded tanh waveshaping
    // stages, it's already been turned into distorted noise; gating after the
    // fact just chops the tail off an already-ugly sound. Gating here means
    // the nonlinear stages never see signal below the noise floor at all.
    // Soft-knee (a fixed ratio, not a hard mute) plus a -60dB floor (not full
    // silence) avoids the unnatural "vacuum" cutoff / chatter of a binary
    // gate — the same reason real gate plugins (ISP Decimator, stock DAW
    // gates) use an envelope + ratio + floor instead of an instant on/off.
    float gated = x;
    if (gateThreshold > 0.0f) {
        constexpr float kGateRatio = 10.0f;    // 10:1 expansion below threshold
        constexpr float kFloorDb   = -60.0f;   // never fully mutes — stays "amp-like"
        float lvl = std::fabs(x);
        // 0.3ms time constant -> ~1ms to fully settle (3 time-constants). The
        // earlier 3ms constant meant ~9ms to fully open, audible as a soft/
        // delayed attack on every note — a gate's attack has to be fast enough
        // to disappear perceptually, unlike a compressor's.
        // atk/rel are per-block constants (computed in process()).
        float coef = (lvl > gateEnv) ? m_gateAtk : m_gateRel;
        gateEnv += coef * (lvl - gateEnv);

        // Below threshold: gain = 10^((Ldb - Tdb) * (ratio-1) / 20) = (env/thr)^9 --
        // the same law in the linear domain: 4 multiplies instead of log10/log10/pow.
        static_assert(kGateRatio == 10.0f, "the power-of-9 below assumes a 10:1 ratio");
        const float env = std::max(gateEnv, 1e-6f), thr = std::max(gateThreshold, 1e-6f);
        float g = 1.0f;
        if (env < thr) {
            const float r = env / thr, r2 = r * r, r4 = r2 * r2;
            g = std::max(r4 * r4 * r, 0.001f);   // kFloorDb = -60 dB
        }
        (void)kFloorDb;
        gated = x * g;
    }

    const float drive = sDrive.value();
    float y = gated * drive;
    if (brightBypass > 0.5f) y = brightCap.process(y);
    const int stages = (int)preampStages;
    if (stages > 0) {
        // Every stage shares drive and bias: compute their constant parts once
        // per sample, not once per stage (tanh(bias) is a per-block constant).
        const float d = std::max(0.001f, 1.0f + drive * 0.6f);
        if (d != m_normD) { m_normD = d; m_norm = AmpShape::fastTanh(d + preampBias) - m_tanhBias; }   // cached per drive value
        const float norm = m_norm;
        for (int s = 0; s < stages; ++s) {
            // softClipK with the tanh replaced by its ADAA form (same curve, far fewer aliases).
            const float t = m_stageAdaa[(size_t)s](y * d + preampBias) - m_tanhBias;
            y = ((std::fabs(norm) > 1e-6f) ? t / norm : t) * stageMakeup;
            y = interStageHP[(size_t)s].process(y);
        }
    }
    return y;
}

float AmpEffect::applyBoost(float x) {
    if (boostType == 0) return x;
    float drive = 1.0f + boostDrive * 0.5f;
    float gain  = 1.0f + boostDrive * 0.2f;
    float y = x * gain;
    switch (boostType) {
        case 1: case 2: {                                         // Tube Screamer / Blues Breaker
            // AmpShape::softClip with its x-dependent tanh in ADAA form.
            const float asym = (boostType == 2) ? 0.15f : 0.0f;
            const float d = std::max(0.001f, drive), tA = std::tanh(asym);
            const float norm = std::tanh(d + asym) - tA;
            const float t = m_boostAdaa(y * d + asym) - tA;
            y = (std::fabs(norm) > 1e-6f) ? t / norm : t;
            break;
        }
        case 3: y = m_boostClip(y, drive); break;               // Distortion: hard clip, ADAA
        default: break;
    }
    return y;
}

float AmpEffect::powerAndStack(float x) {
    float y = x;
    const uint32_t on = m_eqOn;   // bands at 0 dB are skipped (identity)
    if (eqBypass > 0.5f) {
        if (on & 1u)  y = bassFilt.process(y);
        if (on & 2u)  y = midFilt.process(y);
        if (on & 4u)  y = scoopFilt.process(y);
        if (on & 8u)  y = trebleFilt.process(y);
        if (on & 16u) y = cutFilt.process(y);
    }
    if (geqBypass > 0.5f) {
        for (int i = 0; i < 5; ++i) if (on & (32u << i)) y = geqFilters[(size_t)i].process(y);
    }
    if (boostType > 0) y = applyBoost(y);

    float clipped;
    if (powerBypass > 0.5f) {
        float drive = (sMaster.value() / 5.0f) / max(0.2f, powerScale);
        y *= drive;

        float a = std::fabs(y);
        float sagRate = (a > sagEnv ? 0.6f : 0.02f) * envScale;
        sagEnv += sagRate * (a - sagEnv);
        y *= (1.0f - sSag.value() * min(1.0f, sagEnv));

        float tubeFactor = 1.0f;
        switch (tubeType) { case 1: tubeFactor=1.2f; break; case 2: tubeFactor=1.4f; break;
                            case 3: tubeFactor=0.8f; break; default: tubeFactor=1.0f; }
        float pdrive = (m_classA ? 1.2f : 1.0f) * tubeFactor;
        clipped = AmpShape::powerClip(y, pdrive);
        if (bias < 0.5f) {
            float edge = (0.5f - bias) * 0.15f;
            clipped += edge * (clipped > 0 ? 1.f : -1.f) * std::exp(-std::fabs(clipped) * 8.f);
        }
    } else {
        clipped = y;   // power section bypassed — no drive gain/sag/clipping
    }
    clipped = presenceFilt.process(clipped);
    clipped = resonanceFilt.process(clipped);
    return clipped;
}

// ── Effects (base rate) ────────────────────────────────────────────────────────
void AmpEffect::processCompressor(float* buf, size_t n) {
    if (compBypass < 0.5f || compMix < 0.001f || compRatio < 1.01f) return;
    float atk = 1.0f - std::exp(-1.0f / (compAttack  * 0.001f * (float)sr));
    float rel = 1.0f - std::exp(-1.0f / (compRelease * 0.001f * (float)sr));
    for (size_t i = 0; i < n; ++i) {
        float s = 0.5f * (std::fabs(buf[2*i]) + std::fabs(buf[2*i+1]));
        float coef = (s > compEnv) ? atk : rel;      // independent attack / release
        compEnv += coef * (s - compEnv);
        float gain = 1.0f;
        if (compEnv > compThreshold && compThreshold > 1e-6f)
            gain = std::pow(compEnv / compThreshold, -1.0f / compRatio);
        buf[2*i]   = buf[2*i]  *(gain*compMix + (1.0f-compMix));
        buf[2*i+1] = buf[2*i+1]*(gain*compMix + (1.0f-compMix));
    }
}

void AmpEffect::processModulation(float* buf, size_t n) {
    if (modBypass < 0.5f) return;
    const float rateRad = 2.0f * (float)AMPDSP_PI * modRate / (float)sr;

    if (modType == 0) {                       // ── Tremolo (uses depth, not mix) ──
        if (modDepth < 0.001f) return;
        for (size_t i = 0; i < n; ++i) {
            modPhase += rateRad; if (modPhase > 2*(float)AMPDSP_PI) modPhase -= 2*(float)AMPDSP_PI;
            float g = 1.0f - modDepth * (0.5f - 0.5f * std::sin(modPhase));
            buf[2*i] *= g; buf[2*i+1] *= g;
        }
        return;
    }
    if (modMix < 0.001f) return;              // delay/phaser types are mix-based

    if (modType == 3) {                        // ── Real phaser (allpass cascade) ──
        for (size_t i = 0; i < n; ++i) {
            modPhase += rateRad; if (modPhase > 2*(float)AMPDSP_PI) modPhase -= 2*(float)AMPDSP_PI;
            float lfo = 0.5f + 0.5f * std::sin(modPhase);
            float c   = 0.30f + 0.60f * lfo;   // sweep the allpass coefficient
            float xL = buf[2*i]   + phaserZL * modFeedback;
            float xR = buf[2*i+1] + phaserZR * modFeedback;
            for (auto& a : phaserL) { a.setCoef(c); xL = a.process(xL); }
            for (auto& a : phaserR) { a.setCoef(c); xR = a.process(xR); }
            phaserZL = xL; phaserZR = xR;
            buf[2*i]   = buf[2*i]  *(1.0f-modMix) + xL*modMix;
            buf[2*i+1] = buf[2*i+1]*(1.0f-modMix) + xR*modMix;
        }
        return;
    }

    // Chorus(1) / Flanger(2) / Vibrato(4) — modulated delay
    // Fractional, interpolated delay: an integer delay that the LFO moves
    // jumps one whole sample at a time, which is heard as grainy, stepped pitch.
    const float maxD   = (float)modDelayL.size() - 2.0f;
    const float baseD  = (modType == 1) ? (float)(sr * 0.020) : (float)(sr * 0.005);
    const float depthS = modDepth * 0.010f * (float)sr;
    for (size_t i = 0; i < n; ++i) {
        modPhase += rateRad; if (modPhase > 2*(float)AMPDSP_PI) modPhase -= 2*(float)AMPDSP_PI;
        float lfo = 0.5f + 0.5f * std::sin(modPhase);
        const float d = std::clamp(baseD + depthS * lfo, 1.0f, maxD);
        float dL = readFrac(modDelayL, modDelayPos, d), dR = readFrac(modDelayR, modDelayPos, d);
        float fb = (modType == 2) ? modFeedback : 0.0f;     // feedback only on flanger
        modDelayL[(size_t)modDelayPos] = ampFlush(buf[2*i]   + fb * dL);
        modDelayR[(size_t)modDelayPos] = ampFlush(buf[2*i+1] + fb * dR);
        modDelayPos = (modDelayPos + 1) % (int)modDelayL.size();
        if (modType == 4) { buf[2*i] = dL; buf[2*i+1] = dR; }   // vibrato = wet only
        else { buf[2*i]   = buf[2*i]  *(1.0f-modMix) + dL*modMix;
               buf[2*i+1] = buf[2*i+1]*(1.0f-modMix) + dR*modMix; }
    }
}

void AmpEffect::processDelay(float* buf, size_t n) {
    if (delayBypass < 0.5f || delayMix < 0.001f) return;
    // The read head glides to a new delay time (~50 ms, tape-style) instead of
    // jumping there: a jump is a discontinuity, i.e. a click on every knob
    // move or tap-tempo.
    const float target = std::clamp(delayTime * 0.001f * (float)sr, 1.0f, (float)delayBufL.size() - 2.0f);
    if (delaySmS < 0.0f) delaySmS = target;
    const float glide = 1.0f - std::exp(-1.0f / (0.050f * (float)sr));
    for (size_t i = 0; i < n; ++i) {
        delaySmS += glide * (target - delaySmS);
        float dL = readFrac(delayBufL, delayPosL, delaySmS), dR = readFrac(delayBufR, delayPosR, delaySmS);
        delayBufL[(size_t)delayPosL] = ampFlush(buf[2*i]   + delayToneL.process(dL) * delayFeedback);
        delayBufR[(size_t)delayPosR] = ampFlush(buf[2*i+1] + delayToneR.process(dR) * delayFeedback);
        delayPosL = (delayPosL + 1) % (int)delayBufL.size();
        delayPosR = (delayPosR + 1) % (int)delayBufR.size();
        buf[2*i]   = buf[2*i]  *(1.0f-delayMix) + dL*delayMix;
        buf[2*i+1] = buf[2*i+1]*(1.0f-delayMix) + dR*delayMix;
    }
}

void AmpEffect::processReverb(float* buf, size_t n) {
    if (reverbBypass < 0.5f || reverbMix < 0.001f) return;
    const int preN = std::clamp((int)(reverbPreDelay * 0.001f * sr), 1, (int)preL.size() - 1);
    const int pSz  = (int)preL.size();
    for (size_t i = 0; i < n; ++i) {
        float inL = buf[2*i], inR = buf[2*i+1];
        // predelay
        preL[(size_t)prePosL] = inL; preR[(size_t)prePosR] = inR;
        float pdL = preL[(size_t)((prePosL - preN + pSz) % pSz)];
        float pdR = preR[(size_t)((prePosR - preN + pSz) % pSz)];
        prePosL = (prePosL + 1) % pSz; prePosR = (prePosR + 1) % pSz;

        float input = (pdL + pdR) * rvGain;      // Freeverb: mono tank input
        float wL = 0.f, wR = 0.f;
        wL = combBankL.process(input); wR = combBankR.process(input);   // 8 combs per side, AVX2
        for (int a = 0; a < 4; ++a) { wL = apL[a].process(wL);       wR = apR[a].process(wR); }

        buf[2*i]   = inL * (1.0f - reverbMix) + wL * reverbMix;
        buf[2*i+1] = inR * (1.0f - reverbMix) + wR * reverbMix;
    }
}

void AmpEffect::applyCabinet(float* buf, size_t n) {
    if (cabOn < 0.5f) return;
    for (size_t i = 0; i < n; ++i) {
        float L = buf[2*i], R = buf[2*i+1];
        L = cabHighL.process(L); L = cabResL.process(L); L = cabLowL.process(L);
        R = cabHighR.process(R); R = cabResR.process(R); R = cabLowR.process(R);
        if (roomAmount > 0.0f) {
            float dL = roomL[(size_t)((roomPosL - roomDelayL + (int)roomL.size()) % (int)roomL.size())];
            float dR = roomR[(size_t)((roomPosR - roomDelayR + (int)roomR.size()) % (int)roomR.size())];
            roomL[(size_t)roomPosL] = L; roomR[(size_t)roomPosR] = R;
            roomPosL = (roomPosL + 1) % (int)roomL.size();
            roomPosR = (roomPosR + 1) % (int)roomR.size();
            L += roomAmount * 0.4f * dL; R += roomAmount * 0.4f * dR;
        }
        float mid = 0.5f * (L + R);
        buf[2*i]   = mid + width * (L - mid);
        buf[2*i+1] = mid + width * (R - mid);
    }
}

void AmpEffect::tapTempo() {
    double now = std::chrono::duration<double>(
                     std::chrono::steady_clock::now().time_since_epoch()).count();
    if (lastTapTime > 0.0) {
        float interval = (float)(now - lastTapTime);
        tapTimes.push_back(interval);
        if (tapTimes.size() > 2) tapTimes.erase(tapTimes.begin());
        if (tapTimes.size() == 2) {
            float avg = (tapTimes[0] + tapTimes[1]) * 0.5f;
            delayTime = std::clamp(avg * 1000.0f, 10.0f, 2000.0f);
        }
    }
    lastTapTime = now;
}

// ── Main ────────────────────────────────────────────────────────────────────────
void AmpEffect::process(float* buffer, size_t frameCount) {
    ampEnableFTZ();                               // no denormal CPU spikes on tails

    // Rebuild filter coeffs after a UI change — but NEVER block the audio thread.
    // try_lock: if the UI thread happens to hold the lock this block, keep the
    // dirty flag and rebuild on the next block. A one-block (~sub-ms) deferral is
    // inaudible; a priority-inversion stall on the render thread is not.
    if (m_uiDirty.load(std::memory_order_acquire)) {
        std::unique_lock<std::mutex> lk(m_uiMutex, std::try_to_lock);
        if (lk.owns_lock()) {
            m_uiDirty.store(false, std::memory_order_relaxed);
            rebuildFilters();
        }
    }

    // Per-block constants of the per-sample core (were recomputed every sample).
    { const float tb = AmpShape::fastTanh(preampBias); if (tb != m_tanhBias) { m_tanhBias = tb; m_normD = -1.0f; } }
    m_classA   = (powerClass == "A");
    m_gateAtk  = 1.0f - std::exp(-1.0f / (0.3f * 0.001f * (float)coreFs));
    m_gateRel  = 1.0f - std::exp(-1.0f / (gateReleaseMs * 0.001f * (float)coreFs));

    // Wah: the swept band moves every kWahStep samples, not once per host
    // block. At a 2048-frame block (43 ms) the per-block sweep was audible as
    // discrete steps; 32 samples (< 1 ms) is smooth.
    wahActive = (wahBypass > 0.5f) && (wahDepth > 0.001f);
    constexpr size_t kWahStep = 32;
    auto updateWah = [&](size_t start, size_t len) {
        float pos;
        if (wahMode == "auto") {
            float pk = 0.f;
            for (size_t i = start; i < start + len; ++i)
                pk = max(pk, std::fabs(0.5f * (buffer[2*i] + buffer[2*i+1])));
            // Same release law as before, rescaled from "per 256-frame block" to this step.
            const double blocks = (double)len * m_wahBlockRs / 256.0;
            const float k = (float)(1.0 - std::pow(0.6, blocks));
            wahEnv += k * (pk - wahEnv);
            pos = std::clamp(wahEnv * 4.0f, 0.f, 1.f) * wahDepth;
        } else {
            wahPhase += 2.0f * (float)AMPDSP_PI * wahRate * (float)len / (float)sr;
            if (wahPhase > 2.0f * (float)AMPDSP_PI) wahPhase -= 2.0f * (float)AMPDSP_PI;
            pos = (0.5f + 0.5f * std::sin(wahPhase)) * wahDepth;
        }
        float center = std::clamp(wahMin + (wahMax - wahMin) * pos, 80.0f, (float)sr * 0.45f);
        // Q clamped so even at the top it stays a musical band, not a screaming tone.
        Biquad t = Biquad::bandpass(sr, center, std::min(wahQ, 6.0f));  // 0dB bandpass —
        wahFilt.b0=t.b0; wahFilt.b1=t.b1; wahFilt.b2=t.b2;    // copy COEFFS only, keep z1/z2
        wahFilt.a1=t.a1; wahFilt.a2=t.a2;                     // so the swept wah doesn't click
    };

    // Compressor first (input pedal).
    processCompressor(buffer, frameCount);

    // ── Amp core: boost pre-gain → mono → wah → 2× oversampled nonlinear core ──
    for (size_t i = 0; i < frameCount; ++i) {
        if (wahActive && i % kWahStep == 0) updateWah(i, std::min(kWahStep, frameCount - i));
        float b = sBoost.next(boostGain);
        float L = buffer[2*i] * b, R = buffer[2*i+1] * b;
        float mono = 0.5f * (L + R);
        mono = dcBlock.process(mono);   // kill DC/rumble/hum before anything else touches it
        meterInPeak = (std::fabs(mono) > meterInPeak) ? std::fabs(mono) : meterInPeak * m_meterDecay;
        if (wahActive) { float w = wahFilt.process(mono); mono = mono*0.15f + w*0.9f; }  // wah = mostly band

        sDrive.next(inputGain); sMaster.next(master); sSag.next(sagAmount);  // smooth core gains

        const float y = os.process(mono, [this](float u) { return ampCore(u); });
        buffer[2*i] = y; buffer[2*i+1] = y;
    }

    // FX placement.
    if (fxOrder == 0) { processModulation(buffer,frameCount); processDelay(buffer,frameCount);
                        processReverb(buffer,frameCount);     applyCabinet(buffer,frameCount); }
    else              { applyCabinet(buffer,frameCount);      processModulation(buffer,frameCount);
                        processDelay(buffer,frameCount);       processReverb(buffer,frameCount); }

    // Output volume (smoothed) → 0-latency soft peak limiter → safety clamp. The
    // limiter (fast attack, slow release, 0.95 ceiling) turns nasty digital hard-
    // clipping into a musical squeeze when you push master/drive.
    for (size_t i = 0; i < frameCount; ++i) {
        float v = sOutVol.next(outputVolume);
        float L = buffer[2*i] * v, R = buffer[2*i+1] * v;
        float peak = max(std::fabs(L), std::fabs(R));
        limEnv = (peak > limEnv) ? peak : (limEnv * m_limDecay + peak * (1.0f - m_limDecay));
        float g = (limEnv > 0.95f) ? 0.95f / limEnv : 1.0f;
        buffer[2*i]   = std::clamp(L * g, -1.0f, 1.0f);
        buffer[2*i+1] = std::clamp(R * g, -1.0f, 1.0f);
        meterOutPeak = (peak > meterOutPeak) ? peak : meterOutPeak * m_meterDecay;
    }

}
