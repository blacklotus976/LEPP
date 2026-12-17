#undef UNICODE
#undef _UNICODE
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>   // MAX_PATH / GetTempPathA / ShellExecuteA — no longer pulled in via Win32Panel.h

#include "AmpEffect.h"
#include "../CabinetEffect.h"
#include <shobjidl.h>
#include <thread>
#include <cstdlib>
#include <initializer_list>
#include "FxPresets.h"
#include <nlohmann/json.hpp>
#include <shlobj.h>
#include <filesystem>
#include "DiagLog.h"
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <chrono>
#include <string>
#include <set>
#include <vector>
#include <fstream>
#include <cstring>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
using std::min;
using std::max;
static void fillAmpDefaults(std::map<std::string, std::string>& s, const std::string& curModel);   // (by loadPreset)

// ── The pedal DLLs ───────────────────────────────────────────────────────────
// Every pedal comes from a DLL with the LeppPedal.h interface: lepp_pedals.dll (and any lepp_pedals*.dll) in the folder of
// this module. Loaded once per process and never unloaded (the pedals' strings and tables stay valid for the amp's life).
namespace {
struct PedalLib { const LeppPedalInfo* info; const LeppPedalFuncs* fn; };
const std::vector<PedalLib>& pedalLibrary() {
    static const std::vector<PedalLib> lib = [] {
        std::vector<PedalLib> out;
        HMODULE self = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&pedalLibrary, &self);
        char path[MAX_PATH] = {}; GetModuleFileNameA(self, path, MAX_PATH);
        const std::filesystem::path dir = std::filesystem::path(path).parent_path();
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
            const std::string fn = e.path().filename().string();
            if (fn.rfind("lepp_pedals", 0) != 0 || e.path().extension() != ".dll") continue;
            HMODULE h = LoadLibraryA(e.path().string().c_str());
            if (!h) { diagLog("AMP", ("pedal DLL did not load: " + fn).c_str()); continue; }
            const auto cnt = (LeppPedalCountFn)GetProcAddress(h, "lepp_pedal_count");
            const auto inf = (LeppPedalInfoFn)GetProcAddress(h, "lepp_pedal_info");
            const auto fns = (LeppPedalFuncsFn)GetProcAddress(h, "lepp_pedal_funcs");
            if (!cnt || !inf || !fns) { diagLog("AMP", ("not a LEPP pedal DLL: " + fn).c_str()); continue; }
            for (int32_t i = 0; i < cnt(); ++i) {
                const LeppPedalInfo* in = inf(i); const LeppPedalFuncs* f = fns(i);
                if (in && f && (in->apiVersion == 1 || in->apiVersion == 2) && in->controlCount > 0 && in->footswitch >= 0 && in->footswitch < in->controlCount) out.push_back({ in, f });
            }
        }
        return out;
    }();
    return lib;
}
} // namespace

int AmpEffect::PedalSlot::find(const char* key) const {
    if (!info) return -1;
    for (int c = 0; c < n; ++c) if (std::strcmp(info->controls[c].key, key) == 0) return c;
    return -1;
}
void AmpEffect::loadPedals() {
    for (const PedalLib& l : pedalLibrary())
        for (int s = 0; s < kSlots; ++s) {
            if (s == SAmp || std::strcmp(slotKey(s), l.info->key) != 0 || m_ped[(size_t)s].info) continue;
            PedalSlot& ps = m_ped[(size_t)s];
            ps.info = l.info; ps.fn = l.fn; ps.n = l.info->controlCount;
            ps.val.reset(new float[(size_t)ps.n]); ps.sent.reset(new float[(size_t)ps.n]);
            for (int c = 0; c < ps.n; ++c) ps.val[(size_t)c] = ps.sent[(size_t)c] = l.info->controls[c].def;
            // the rate it prefers: a constant of the pedal (asked once, controls = NULL), so the default is always the right quality and a
            // knob never rebuilds it mid-note. HQ uses it as it is, ECO half of it; the rate unit can override it per pedal.
            int32_t k = LEPP_RATE_ANY; float v = 0.0f; if (ps.fn->rateNeed) ps.fn->rateNeed(nullptr, &k, &v); ps.needKind = k; ps.needVal = v;
        }
    for (int s = 0; s < kSlots; ++s) if (s != SAmp && !m_ped[(size_t)s].info) diagLog("AMP", (std::string("no pedal DLL has ") + slotKey(s) + ": that slot passes the sound through").c_str());
}
void AmpEffect::pushControls(PedalSlot& p) {
    if (p.resend) { p.resend = false; for (int c = 0; c < p.n; ++c) { p.fn->setControl(p.inst, c, p.val[(size_t)c]); p.sent[(size_t)c] = p.val[(size_t)c]; } return; }
    for (int c = 0; c < p.n; ++c) {
        const float v = p.val[(size_t)c];
        if (v != p.sent[(size_t)c]) { p.fn->setControl(p.inst, c, v); p.sent[(size_t)c] = v; }
    }
}
float AmpEffect::pedalVal(int s, const char* key, float dflt) const {
    const PedalSlot& ps = m_ped[(size_t)s]; const int c = ps.find(key);
    return c >= 0 ? ps.val[(size_t)c] : dflt;
}
float* AmpEffect::pedalPtr(int s, const char* key) {
    PedalSlot& ps = m_ped[(size_t)s]; const int c = ps.find(key);
    return c >= 0 ? &ps.val[(size_t)c] : nullptr;
}
// (2026-12-15) pedal keys whose fresh value changes the sound (LEVEL Matched, ...): a whole preset saved before them (it has "drive" and no such key)
// gets their legacy value 0, so it plays as it was made. Every new one goes here, in fillAmpDefaults and in amp_basics_check.py's LEGACY.
static const char* const kLegacyLevelKeys[] = { "boost_lvl", "wah_lvl", "fuzz_lvl", "delay_tlaw", "dist_cap", "bells_strike", "zpl_dyn", "reverb_tlaw", "crush_hold", "talk_edge", "stack_morph", "stack_to", "pre_tube", "xfmr_hyst", "boost_tstage", "fuzz_bpre", "boost_kdiode" };
bool AmpEffect::isCoreSlot(int s) { return s == SComp || s == SWah || s == SOd || s == SFuzz || s == SOct || s == SMod || s == SDelay || s == SReverb; }
float AmpEffect::tunerHz() const { const PedalSlot& ps = m_ped[STuner]; return ps.inst ? ps.fn->readout(ps.inst, 0) : 0.0f; }

AmpEffect::AmpEffect() { loadPedals(); }
AmpEffect::~AmpEffect() {
    m_ui.close();
    for (PedalSlot& ps : m_ped) {
        if (!ps.fn) continue;
        if (ps.inst) ps.fn->destroy(ps.inst); ps.inst = nullptr; delete ps.conv; ps.conv = nullptr;
        if (LeppPedal* q = ps.nextInst.exchange(nullptr)) ps.fn->destroy(q); delete ps.nextConv.exchange(nullptr);
        if (LeppPedal* q = ps.oldInst.exchange(nullptr)) ps.fn->destroy(q); delete ps.oldConv.exchange(nullptr);
    }
}

std::vector<AmpEffect::UIParam> AmpEffect::uiParams() {
    std::vector<UIParam> v = {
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
        {"width",       &width,        0.0f, 1.0f},
        {"mic_pos",     &micPos,       0.0f, 1.0f},
        {"mic_dist",    &micDist,      1.0f, 100.0f},
        {"mic_angle",   &micAngle,     0.0f, 70.0f},
        {"mic2_dist",   &mic2Dist,     1.0f, 100.0f},
        {"mic2_angle",  &mic2Angle,    0.0f, 70.0f},
        {"mic2_level",  &mic2Level,    0.0f, 1.5f},
        {"room",        &roomAmount,   0.0f, 1.0f},
        {"room_ref",    &roomRef,      0.0f, 3.0f},
        {"voice_v2",    &voiceV2,      0.0f, 1.0f},
        {"output_vol",  &outputVolume, 0.0f, 3.0f},
        {"cut",         &cut,          0.0f, 10.0f},
        // "professional" knobs that existed in the DSP but weren't live-tweakable:
        {"noise_gate",  &gateThreshold, 0.0f, 1.0f},
        {"tight",       &tightKnob,     0.0f, 10.0f},
        {"tone_stack",  &toneStackMode, 0.0f, 1.0f},
        {"tube_model",  &tubeModel,     0.0f, 1.0f},
        {"pre_tube",    &preTube,       0.0f, 3.0f},   // (2026-12-15) PRE TUBE: the Triode's type (12AX7 / 12AT7 / 12AU7 / ECC88)
        {"gate_release",&gateReleaseMs, 10.0f, 500.0f},
        {"gate_hold",   &gateHoldMs,    0.0f, 200.0f},
        {"preamp_stages",&preampStages, 1.0f, 5.0f},
        {"preamp_bias", &preampBias,    0.0f, 0.5f},
        {"low_cut",     &lowCut,       20.0f, 400.0f},
        {"high_cut",    &highCut,   1500.0f, 12000.0f},
        // the physical power amp and the preamp's memory (research: LEPP/reports/Amp and cabinet modelling papers.md)
        {"power_model", &powerModel,   0.0f, 1.0f},
        {"aa_mode",     &aaMode,       0.0f, 1.0f},   // ANTI-ALIAS: 0 HQ (first-order ADAA, full oversampling), 1 FAST (second-order ADAA, half the oversampling)
        {"power_bias",  &bias,         0.0f, 1.0f},
        {"bplus_time",  &bplusMs,      2.0f, 100.0f},
        {"bias_x",      &biasX,        0.0f, 1.0f},
        {"ripple",      &ripple,       0.0f, 1.0f},
        {"sec_noise", &m_sec[0], 0.0f, 1.0f}, {"sec_feel", &m_sec[1], 0.0f, 1.0f}, {"sec_supply", &m_sec[2], 0.0f, 1.0f}, {"sec_output", &m_sec[3], 0.0f, 1.0f},
        {"sec_voicing", &m_sec[4], 0.0f, 1.0f}, {"sec_stages", &m_sec[5], 0.0f, 1.0f}, {"sec_guitar", &m_sec[6], 0.0f, 1.0f}, {"sec_stack", &m_sec[7], 0.0f, 1.0f}, {"sec_cabplus", &m_sec[8], 0.0f, 1.0f},
        {"hum",         &hum,          0.0f, 1.0f},
        {"hiss",        &hiss,         0.0f, 1.0f},
        {"hiss_color",  &hissColor,    0.0f, 1.0f},
        {"buzz",        &buzz,         0.0f, 1.0f},
        {"noise_floor", &noiseFloor,   0.0f, 1.0f},
        {"pi_balance",  &piBalance,    0.0f, 1.0f},
        {"xfmr_drive",  &xfmrDrive,    0.0f, 1.0f},
        {"xfmr_hyst",   &xfmrHyst,     0.0f, 1.0f},   // (2026-12-15) XFMR HYST: the core's hysteresis (0: none)
        {"xfmr_low",    &xfmrLowHz,   10.0f, 100.0f},
        {"xfmr_high",   &xfmrHighHz, 5000.0f, 40000.0f},
        {"xfmr_q",      &xfmrQ,        0.3f, 3.0f},
        {"pi_hz",       &piHz,      4000.0f, 40000.0f},
        {"pres_hz",     &presHz,     500.0f, 10000.0f},
        {"pres_post",   &presPost,     0.0f, 15.0f},
        {"res_post",    &resPost,      0.0f, 15.0f},
        {"spk_load",    &spkLoad,      0.0f, 1.0f},
        {"spk_imp",     &spkImpScale,  0.25f, 2.0f},
        {"bloom",       &bloom,        0.0f, 1.0f},
        {"cf_comp",     &cfComp,       0.0f, 1.0f},
        {"input_trim",  &inputTrim,  -12.0f, 12.0f},
        {"pick",        &pick,        -1.0f, 1.0f},
        {"clarity",     &clarity,      0.0f, 1.0f},
        {"stage_voice", &stageVoice,   0.0f, 1.0f},   // the voiced preamp (AmpEffect.h): fitted presets only, no panel knobs
        {"gain_pos",    &gainPos,      0.0f, 5.0f},
        {"in_gain",     &inGain,       0.05f, 100.0f},
        {"stage_gain",  &stageGain,    0.5f, 200.0f},
        {"stage_invert",&stageInvert,  0.0f, 1.0f},
        {"last_bias",   &lastBias,    -1.5f, 1.0f},
        {"miller_hz",   &millerHz,  1000.0f, 20000.0f},
        {"last_miller_hz", &lastMillerHz, 0.0f, 40000.0f},   // 0: as miller_hz
        {"gain_split", &gainSplit, 0.0f, 1.0f},
        {"cable_pf", &cablePf, 0.0f, 2000.0f}, {"pickup_h", &pickupH, 0.5f, 10.0f}, {"load_k", &loadK, 20.0f, 1000.0f},
        {"stack_c1", &stackScale[0], 0.25f, 4.0f}, {"stack_c2", &stackScale[1], 0.25f, 4.0f}, {"stack_c3", &stackScale[2], 0.25f, 4.0f}, {"stack_r4", &stackScale[3], 0.25f, 4.0f},
        {"pot_bright_hz", &potBrightHz, 0.0f, 20000.0f}, {"pot_lp_hz", &potLpHz, 0.0f, 40000.0f},   // the GAIN pot's own tone (0 = off)   // the GAIN pot's cut partly before the first stage (0 = as before)
        {"clean_headroom", &cleanHead, 1.0f, 40.0f},   // PREAMP off: its soft limit (1.5 = as before)
        {"stack_pos",   &stackPos,     0.0f, 4.0f},          // the voiced preamp's stages after the tone stack (0: none, the old order)
        {"post_gain",   &postGain,     0.0f, 200.0f},        // the tone stack into the stage after it (0: STAGE GAIN)
        {"cath_hz",     &cathHz,      20.0f, 3000.0f},
        {"cath_db",     &cathDb,     -24.0f, 0.0f},
        {"bleed_hz",    &bleedHz,    100.0f, 10000.0f},
        {"bleed_db",    &bleedDb,    -18.0f, 24.0f},
        {"rectifier",   nullptr, 0.0f, 1.0f, &rectifier},
        {"mains",       nullptr, 0.0f, 1.0f, &mains},
        {"triode",      &triode,       0.0f, 1.0f},
        {"small_tri",   &smallTri,     0.0f, 1.0f},
        {"pwr_se",      &pwrSe,        0.0f, 1.0f},   // (2026-12-16) SINGLE END: push-pull -> single-ended, smooth 0..1   // (2026-12-16) SMALL TRIODE: power tubes -> a small dual triode (12AU7/12BH7), smooth 0..1
        {"variac",      &variac,       0.5f, 1.3f},
        {"damping",     &damping,      0.25f, 4.0f},
        {"pwr_hard",    &pwrHard,      0.25f, 4.0f},
        {"bass_taper",  &bassTaper,    0.0f, 1.0f},
        {"treb_taper",  &trebTaper,    0.0f, 1.0f},
        {"stage_hp",    &stageHp,      0.0f, 80.0f},   // (2026-12-16) STAGE LOW CUT: the later preamp stages' coupling-cap floor in Hz (0 = the amp model's own: 25 bass, 35 the rest)   // (2026-12-16) TREBLE pot linear (0, as every preset) .. audio taper (1)
        {"mic1_flip",   &mic1Flip,     0.0f, 1.0f},
        {"mic2_flip",   &mic2Flip,     0.0f, 1.0f},
        {"mic_align",   &micAlign,     0.0f, 1.0f},
        {"mic2_delay",  &mic2DelayMs,  0.0f, 3.0f},
        {"mic1_pan",    &pan1,        -1.0f, 1.0f},
        {"mic2_pan",    &pan2,        -1.0f, 1.0f},
        {"spk_comp",    &spkComp,      0.0f, 1.0f},
        {"low_shift",   &lowShift,    -1.0f, 1.0f},
        {"high_shift",  &highShift,   -1.0f, 1.0f},
        {"air",         &airAmt,       0.0f, 1.0f},
        {"room_size",   &roomSize,     0.0f, 1.0f},
        {"spk_drive",   &spkDrive,     0.0f, 1.0f},
        {"thump",       &thump,        0.0f, 1.0f},
        {"box_res",     &boxRes,       0.0f, 1.0f},
        {"load_fc",     &loadFc,       0.5f, 2.0f},
        {"load_q",      &loadQ,       -1.0f, 1.0f},   // (2026-12-16) LOAD Q: the sharpness of the speaker's impedance peak, Q = 1.3 x 4^v (0: 1.3, as before; -1..+1 = 0.33..5.2)
        {"panel",       &panel,        0.0f, 1.0f},
        {"ir_blend",    &irBlend,      0.0f, 1.0f},
        {"ir_mix",      &irMix,        0.0f, 1.0f},
        {"cab_mode",    nullptr, 0.0f, 2.0f, &cabMode},
        // discrete int-backed selectors (rendered as cells by the panel). iptr is
        // set so the panel reads/writes the real int directly instead of
        // reinterpreting its bytes through a float* (that used to corrupt the
        // int on the very first click — see the UIParam comment in AmpEffect.h).
        {"amp_family",  nullptr, 0.0f, 5.0f, &ampModelIdx},
        {"stack_model", nullptr, 0.0f, 9.0f, &toneModelIdx},
        {"stack_morph", &stackMorph, 0.0f, 1.0f}, {"stack_to", &stackTo, 0.0f, 9.0f},   // (2026-12-15) STACK MORPH toward the circuit STACK TO
        {"tube_type",   nullptr, 0.0f, 4.0f, &tubeType},
        {"power_mode",  nullptr, 0.0f, 2.0f, &powerMode},
        {"fx_order",    nullptr, 0.0f, 1.0f, &fxOrder},
        {"cab_enclosure", nullptr, 0.0f, 7.0f, &cabEnc},
        {"cab_speaker", nullptr, 0.0f, 12.0f, &cabSpeaker},
        {"mic_type",    nullptr, 0.0f, 3.0f, &micType},
        {"mic2_mode",   nullptr, 0.0f, 2.0f, &mic2Mode},
        {"mic2_type",   nullptr, 0.0f, 3.0f, &mic2Type},
        {"bright_bypass",&brightBypass,0.0f, 1.0f},
        {"cab_on",      &cabOn,        0.0f, 1.0f},
        {"preamp_bypass",&preampBypass,0.0f, 1.0f},
        {"amp_bypass",  &ampOn,        0.0f, 1.0f},
        {"ampstage_bypass",&ampStageOn,0.0f, 1.0f},
        {"eq_bypass",   &eqBypass,     0.0f, 1.0f},
        {"power_bypass",&powerBypass,  0.0f, 1.0f},
    };
    // every pedal's controls, by the keys the pedal gives (the same keys as always: presets and settings are unchanged)
    for (int sl = 0; sl < kSlots; ++sl) {
        const PedalSlot& ps = m_ped[(size_t)sl];
        if (!ps.info) continue;
        for (int c = 0; c < ps.n; ++c) v.push_back({ ps.info->controls[c].key, &ps.val[(size_t)c], ps.info->controls[c].lo, ps.info->controls[c].hi });
    }
    return v;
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
        { const auto st = m_secStash.find(p.name); if (st != m_secStash.end()) sprintf_s(b, "%.9g", st->second); }   // a lever OFF: the player's value is what is kept
        auto it = rename.find(p.name);
        out[it != rename.end() ? it->second : p.name] = b;
    }
    out["amp_model"] = model;          out["tone_model"] = toneModel;
    out["power_class"] = powerClass;
    out["ir_a"] = irPathA; out["ir_b"] = irPathB;   // the cabinet IR slots (paths)
    { int ne; const cabmic::Enclosure* E = cabmic::enclosureTable(ne); static const char* key[] = { "1x12", "2x12", "4x12", "open_back", "bass_8x10", "4x12_big", "1x12_open", "4x10_open" }; out["cabinet_type"] = key[std::clamp(cabEnc, 0, ne - 1)]; (void)E; }
    {
        std::string order;
        for (const int s : m_chainUi) { if (!order.empty()) order += ","; order += slotKey(s); }
        out["chain_order"] = order;
    }
    sprintf_s(b, "%.9g", midFreqHz);  out["mid_freq_hz"] = b;
    sprintf_s(b, "%.9g", bias);       out["power_bias"] = b;
    sprintf_s(b, "%d", (int)preampStages); out["preamp_stages"] = b;
    out["frozen"] = m_frozen.load() ? "1" : "0";   // remembered with the settings
    out["quality"] = m_quality.load() == 1 ? "eco" : "hq";
    out["sr_route"] = srRouteString();              // the rate unit's choices (empty: every pedal at its default)
    out["cab_rate"] = std::to_string(m_cabUserHz);  // the cabinet's own rate (0 = the host's)
    out["super_amp"] = m_superActive >= 0 ? m_superName : std::string();   // the SUPER amp / cabinet on (by name: the lists can change)
    {   std::string k; char vb[32]; for (const SuperKnob& q : m_superKnobs) { sprintf_s(vb, "%.4g", q.val); if (!k.empty()) k += ","; k += q.name + ":" + vb; } out["super_knobs"] = k; }
    out["super_cab"] = m_cabSuperActive >= 0 ? m_cabSuperName : std::string();
    out["board_off"] = boardString();               // the pedals taken off the pedalboard
    out["pedal_colors"] = colorString();            // the player's own colours
    {   // a section lever OFF: every knob it greys is saved with the PLAYER's value (some keys are written twice above, from their fields)
        static const std::map<std::string, std::string> ren = { { "neg_feedback", "negative_feedback" }, { "output_vol", "output_volume" }, { "cab_on", "cabinet_on" } };
        char sb[64]; for (const auto& kv : m_secStash) { const auto r = ren.find(kv.first); sprintf_s(sb, "%.9g", kv.second); out[r != ren.end() ? r->second : kv.first] = sb; } }
    return out;
}

std::string AmpEffect::voicingSummary() const {
    int ne; const cabmic::Enclosure* E = cabmic::enclosureTable(ne);
    return model + " | " + powerClass + " | cab:" + (cabOn > 0.5f ? std::string(E[std::clamp(cabEnc, 0, ne - 1)].name) : std::string("off"))
         + (osFactor > 1 ? " | " + std::to_string(osFactor) + "x-OS" : "");
}

// ── config ────────────────────────────────────────────────────────────────────
bool AmpEffect::init(const std::map<std::string, std::string>& p, int sampleRate) {
    tightUse = -1.0f; m_trimNow = -1.0f;   // a new start: TIGHT and INPUT snap, they do not glide from before
    // 1. Extract sample rate: prefer an explicit override in params, else use
    //    the host-provided sampleRate (matches ISoundEffect's contract).
    auto srIt = p.find("sample_rate");
    sr = (srIt != p.end()) ? std::stod(srIt->second) : (double)sampleRate;
    
    { auto fz = p.find("frozen"); m_frozen.store(fz != p.end() && fz->second == "1"); }
    { auto rt = p.find("sr_route"); srRouteParse(rt != p.end() ? rt->second : std::string()); }
    { auto cr = p.find("cab_rate"); m_cabUserHz = 0; if (cr != p.end()) { try { m_cabUserHz = std::stoi(cr->second); } catch (...) {} } }
    { auto bo = p.find("board_off"); boardParse(bo != p.end() ? bo->second : std::string()); }
    { auto pc = p.find("pedal_colors"); if (pc != p.end() && !pc->second.empty()) { colorParse(pc->second); saveColors(); } else loadColors(); }   // the remembered colours, unless the project has its own
    auto get = [&](const std::string& k, const std::string& d) {
        // An empty saved value means "unset": it must not blank the amp model / cab.
        auto it = p.find(k); return (it != p.end() && !it->second.empty()) ? it->second : d;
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
    // A gentle voicing (clean, acoustic: one tube stage) is as clean at 4x as at 8x (measured: -46.5 dB vs -47.0 dB of
    // aliasing, tests/pedal_audit.cpp ampalias): 30 % less work. The distorted voicings keep 8x.
    const std::string vm = get("amp_model", "crunch");
    const bool gentle = vm == "clean" || vm == "acoustic";
    const int osDefault = (sr < 88200.0) ? (gentle ? 4 : 8) : (sr < 176400.0 ? 4 : 2);
    osFactor = std::stoi(get("oversample", std::to_string(osDefault)));
    osFactor = (osFactor >= 16) ? 16 : (osFactor >= 8) ? 8 : (osFactor >= 4) ? 4 : (osFactor >= 2 ? 2 : 1);
    coreFs   = sr * osFactor;
    envScale = (float)(rs / osFactor);
    // Minimum-phase stages by default: ~0.1 ms instead of ~1.6 ms at 8x, same
    // image rejection (tests/recording_tests.cpp). A guitarist hears this
    // delay on every note; "os_phase=linear" restores the linear-phase FIR.
    m_osMin = get("os_phase", "min") != "linear";
    os.init(osFactor, 100.0, m_osMin);
    m_osHQ = osFactor; m_osHQDefault = osFactor; ampOsFromUser(); m_quality.store(get("quality", "hq") == "eco" ? 1 : 0);   // ECO: switched to at the first block (processOn)
    m_adaa = get("stage_adaa", "1") != "0";
    aaMode = get("aa_mode", "0") == "1" ? 1.0f : 0.0f;
    { m_aaOrder = aaMode > 0.5f ? 2 : 1; for (auto& a : m_tubeAdaa) a.order = m_aaOrder; for (auto& a : m_softAdaa2) a.order = 2; }
    if (m_aaOrder == 2 && osFactor > 1) { osFactor = std::max(1, m_osHQ / 2); coreFs = sr * osFactor; envScale = (float)(rs / osFactor); os.init(osFactor, 100.0, m_osMin); }   // FAST starts at its own rate (no start-up dip)
    m_blockCore = get("core_block", "1") != "0";
    auto perRate = [&](float perSampleAt44k) {   // keep a per-sample decay's TIME constant
        return rs == 1.0 ? perSampleAt44k : (float)std::pow((double)perSampleAt44k, rs);
    };
    m_meterDecay = perRate(0.999f);
    m_limDecay   = perRate(0.9995f);
    m_smoothCoef = rs == 1.0 ? 0.004f : (float)(1.0 - std::pow(1.0 - 0.004, rs));

    model         = get("amp_model", "crunch");
    inputGain     = std::stof(get("drive", "1.0"));
    preampStages  = (float)std::clamp(std::stoi(get("preamp_stages", "0")), 0, 5);
    preampBias    = std::stof(get("preamp_bias", "-1"));
    gateThreshold = std::clamp(std::stof(get("noise_gate", "0.0")), 0.0f, 1.0f);
    gateReleaseMs = std::clamp(std::stof(get("gate_release", "150.0")), 10.0f, 500.0f);
    gateHoldMs = std::clamp(std::stof(get("gate_hold", "40.0")), 0.0f, 200.0f);

    bass      = std::stof(get("bass",   "5.0"));
    mid       = std::stof(get("mid",    "5.0"));
    treble    = std::stof(get("treble", "5.0"));
    midFreqHz = std::stof(get("mid_freq_hz", "650.0"));
    scoop     = std::stof(get("scoop", "0.0"));
    toneModel = get("tone_model", "american");
    { static const char* const am[6] = { "clean", "crunch", "lead", "hi_gain", "bass", "acoustic" }; static const char* const tm[10] = { "american", "british", "modern", "twin", "vox", "princeton", "deluxe", "hk20", "jet50", "mark" };
      for (int i = 0; i < 6; ++i) if (model == am[i]) ampModelIdx = i; for (int i = 0; i < 10; ++i) if (toneModel == tm[i]) toneModelIdx = i;
      // the panel's selectors, when given, win (as applySettings does): the names follow them
      try { const std::string af = get("amp_family", ""); if (!af.empty()) { ampModelIdx = std::clamp((int)std::lround(std::stof(af)), 0, 5); model = am[ampModelIdx]; } } catch (...) {}
      try { const std::string sm = get("stack_model", ""); if (!sm.empty()) { toneModelIdx = std::clamp((int)std::lround(std::stof(sm)), 0, 9); toneModel = tm[toneModelIdx]; } } catch (...) {} }
    // TIGHT's natural value per amp is the real circuits' low cut between the gain stages (small cathode bypass and coupling caps):
    // high gain ~270 Hz (9.5), lead ~190 Hz (8), crunch ~120 Hz (6). Lower, every stage boosts the palm mute's low fundamental and fills the
    // gaps between chugs (measured: 4 dB of articulation at 5.5 against 18 dB at 9.5 and 20 dB from a real 5150 III; tests/tools/chug_test.py)
    { const char* tkDef = model == "bass" ? "0.5" : model == "hi_gain" ? "9.5" : model == "lead" ? "8.0" : model == "crunch" ? "6.0" : model == "acoustic" ? "1.5" : "2.0";
      tightKnob = std::clamp(std::stof(get("tight", tkDef)), 0.0f, 10.0f); toneStackMode = get("tone_stack", "0") == "1" ? 1.0f : 0.0f; tubeModel = get("tube_model", "1") == "0" ? 0.0f : 1.0f; /* Soft clip is the tuned default; Triode (Koren 12AX7) is opt-in */ }

    master      = std::stof(get("master", "5.0"));
    powerClass  = get("power_class", "AB");
    try { powerMode = std::clamp(std::stoi(get("power_mode", powerClass == "A" ? "2" : "0")), 0, 2); } catch (...) { powerMode = powerClass == "A" ? 2 : 0; }
    bias        = std::clamp(std::stof(get("power_bias", "0.5")), 0.0f, 1.0f);
    sagAmount   = std::clamp(std::stof(get("sag", "0.25")), 0.0f, 1.0f);
    negFeedback = std::clamp(std::stof(get("negative_feedback", "0.5")), 0.0f, 1.0f);
    powerScale  = std::clamp(std::stof(get("power_scale", "1.0")), 0.05f, 1.0f);

    // the physical power amp: on unless a preset asks for the classic one
    powerModel = get("power_model", "1") == "0" ? 0.0f : 1.0f;
    bplusMs    = std::clamp(std::stof(get("bplus_time", model == "hi_gain" ? "10" : model == "clean" ? "25" : "15")), 2.0f, 100.0f);
    rectifier  = std::clamp(std::stoi(get("rectifier", "0")), 0, 1);
    biasX      = std::clamp(std::stof(get("bias_x", std::stof(get("voice_v2", p.size() > 3 && p.count("drive") ? "0" : "1")) >= 0.5f ? "0.54" : "0.15")), 0.0f, 1.0f);   // (v2: 0.54 on its ratio law = the old 0.15)
    ripple     = std::clamp(std::stof(get("ripple", "0")), 0.0f, 1.0f);
    hum        = std::clamp(std::stof(get("hum", "0")), 0.0f, 1.0f);
    hiss       = std::clamp(std::stof(get("hiss", "0")), 0.0f, 1.0f);
    hissColor  = std::clamp(std::stof(get("hiss_color", "0.25")), 0.0f, 1.0f);   // pink: a real tube
    buzz       = std::clamp(std::stof(get("buzz", "0")), 0.0f, 1.0f);
    noiseFloor = std::clamp(std::stof(get("noise_floor", "0")), 0.0f, 1.0f);
    mains      = std::clamp(std::stoi(get("mains", "0")), 0, 1);
    piBalance  = std::clamp(std::stof(get("pi_balance", "0.2")), 0.0f, 1.0f);
    xfmrDrive  = std::clamp(std::stof(get("xfmr_drive", "0.12")), 0.0f, 1.0f);
    xfmrHyst   = std::clamp(std::stof(get("xfmr_hyst", "0")), 0.0f, 1.0f);   // (2026-12-15)
    xfmrLowHz  = std::clamp(std::stof(get("xfmr_low", "28")), 10.0f, 100.0f);
    xfmrHighHz = std::clamp(std::stof(get("xfmr_high", "16000")), 5000.0f, 40000.0f);
    xfmrQ      = std::clamp(std::stof(get("xfmr_q", "0.6")), 0.3f, 3.0f);
    piHz       = std::clamp(std::stof(get("pi_hz", "16000")), 4000.0f, 40000.0f);
    presHz     = std::clamp(std::stof(get("pres_hz", "3200")), 500.0f, 10000.0f);
    presPost   = std::clamp(std::stof(get("pres_post", "8")), 0.0f, 15.0f);   // (2026-12-11) a fresh amp: PRESENCE +-8 dB (0: +-0.4 dB, the knob seemed dead); saved presets keep 0 (fillAmpDefaults)
    resPost    = std::clamp(std::stof(get("res_post", "8")), 0.0f, 15.0f);   // (2026-12-11) RESONANCE +-8 dB likewise
    spkLoad    = std::clamp(std::stof(get("spk_load", "1")), 0.0f, 1.0f);   // SPKR LOAD: continuous (it was read as on/off)
    spkImpScale= std::clamp(std::stof(get("spk_imp", "1")), 0.25f, 2.0f);
    bloom      = std::clamp(std::stof(get("bloom", "0.8")), 0.0f, 1.0f);   // BLOCKING: grid conduction charging the coupling caps (~1.5 ms through the plate resistor): 0.8 is the physical amount
    cfComp     = std::clamp(std::stof(get("cf_comp", model == "hi_gain" || model == "lead" ? "0.4" : "0.15")), 0.0f, 1.0f);
    inputTrim  = std::clamp(std::stof(get("input_trim", "0")), -12.0f, 12.0f);
    pick       = std::clamp(std::stof(get("pick", "0")), -1.0f, 1.0f);
    clarity    = std::clamp(std::stof(get("clarity", "0")), 0.0f, 1.0f);
    stageVoice = get("stage_voice", "0") == "1" ? 1.0f : 0.0f;   // the voiced preamp (AmpEffect.h)
    gainPos    = (float)std::clamp((int)std::lround(std::stof(get("gain_pos", "1"))), 0, 5);
    inGain     = std::clamp(std::stof(get("in_gain", "2")), 0.05f, 100.0f);
    stageGain  = std::clamp(std::stof(get("stage_gain", "8")), 0.5f, 200.0f);
    stageInvert= get("stage_invert", "1") == "0" ? 0.0f : 1.0f;
    lastBias   = std::clamp(std::stof(get("last_bias", "0")), -1.5f, 1.0f);
    millerHz   = std::clamp(std::stof(get("miller_hz", "14000")), 1000.0f, 20000.0f);
    lastMillerHz = std::clamp(std::stof(get("last_miller_hz", "0")), 0.0f, 40000.0f);
    cleanHead = std::clamp(std::stof(get("clean_headroom", "1.5")), 1.0f, 40.0f);
    triBp = std::clamp(std::stof(get("tri_bplus", "250")), 120.0f, 400.0f);
    triRp = std::clamp(std::stof(get("tri_rp", "100")), 33.0f, 330.0f);
    triRk = std::clamp(std::stof(get("tri_rk", "1.5")), 0.47f, 10.0f);
    preTube = (float)std::clamp((int)std::lround(std::stof(get("pre_tube", "0"))), 0, 3);   // (2026-12-15) 0: the 12AX7 every preset was made with
    m_tc = &TriodeCurve::forPoint(triBp, triRp, triRk, (int)preTube);
    gainSplit = std::clamp(std::stof(get("gain_split", "0")), 0.0f, 1.0f);
    cablePf = std::clamp(std::stof(get("cable_pf", "0")), 0.0f, 2000.0f); pickupH = std::clamp(std::stof(get("pickup_h", "2.5")), 0.5f, 10.0f); loadK = std::clamp(std::stof(get("load_k", "200")), 20.0f, 1000.0f);
    { const char* k[4] = { "stack_c1", "stack_c2", "stack_c3", "stack_r4" }; for (int i = 0; i < 4; ++i) stackScale[i] = std::clamp(std::stof(get(k[i], "1")), 0.25f, 4.0f); }
    stackMorph = std::clamp(std::stof(get("stack_morph", "0")), 0.0f, 1.0f); stackTo = std::clamp(std::stof(get("stack_to", "0")), 0.0f, 9.0f);   // (2026-12-15)
    potBrightHz = std::clamp(std::stof(get("pot_bright_hz", "0")), 0.0f, 20000.0f); potLpHz = std::clamp(std::stof(get("pot_lp_hz", "0")), 0.0f, 40000.0f); m_ptPot = -1.0f;
    stackPos   = (float)std::clamp((int)std::lround(std::stof(get("stack_pos", "0"))), 0, 4);
    postGain   = std::clamp(std::stof(get("post_gain", "0")), 0.0f, 200.0f);
    cathHz     = std::clamp(std::stof(get("cath_hz", "250")), 20.0f, 3000.0f);
    cathDb     = std::clamp(std::stof(get("cath_db", "0")), -24.0f, 0.0f);
    bleedHz    = std::clamp(std::stof(get("bleed_hz", "1500")), 100.0f, 10000.0f);
    bleedDb    = std::clamp(std::stof(get("bleed_db", "0")), -18.0f, 24.0f);

    presence  = std::stof(get("presence", "5.0"));
    resonance = std::stof(get("resonance", "5.0"));

    cabOn     = (get("cabinet_on", "1") != "0") ? 1.0f : 0.0f;
    {   // the enclosure by its old name; the older "mic_axis" (1 = on-axis) is the new position (0 = the cap) turned round
        const std::string ct = get("cabinet_type", "4x12");
        static const char* key[] = { "1x12", "2x12", "4x12", "open_back", "bass_8x10", "4x12_big", "1x12_open", "4x10_open" };
        for (int k = 0; k < 8; ++k) if (ct == key[k]) cabEnc = k;
        cabEnc = std::clamp(std::stoi(get("cab_enclosure", std::to_string(cabEnc))), 0, 7);
        cabSpeaker = std::clamp(std::stoi(get("cab_speaker", "0")), 0, 12);
        micType = std::clamp(std::stoi(get("mic_type", "0")), 0, 3);
        mic2Mode = std::clamp(std::stoi(get("mic2_mode", "0")), 0, 2); mic2Type = std::clamp(std::stoi(get("mic2_type", "2")), 0, 3);
        micPos = std::clamp(std::stof(get("mic_pos", std::to_string(1.0f - std::clamp(std::stof(get("mic_axis", "0.65")), 0.0f, 1.0f)))), 0.0f, 1.0f);
        micDist = std::clamp(std::stof(get("mic_dist", "5")), 1.0f, 100.0f); micAngle = std::clamp(std::stof(get("mic_angle", "0")), 0.0f, 70.0f);
        mic2Dist = std::clamp(std::stof(get("mic2_dist", "20")), 1.0f, 100.0f); mic2Angle = std::clamp(std::stof(get("mic2_angle", "25")), 0.0f, 70.0f);
        mic2Level = std::clamp(std::stof(get("mic2_level", "0.7")), 0.0f, 1.5f);
    }
    mic1Flip = get("mic1_flip", "0") == "1" ? 1.0f : 0.0f; mic2Flip = get("mic2_flip", "0") == "1" ? 1.0f : 0.0f; micAlign = get("mic_align", "0") == "1" ? 1.0f : 0.0f;
    mic2DelayMs = std::clamp(std::stof(get("mic2_delay", "0")), 0.0f, 3.0f);
    pan1 = std::clamp(std::stof(get("mic1_pan", "-1")), -1.0f, 1.0f); pan2 = std::clamp(std::stof(get("mic2_pan", "1")), -1.0f, 1.0f);
    spkComp = std::clamp(std::stof(get("spk_comp", "0.3")), 0.0f, 1.0f);
    lowShift = std::clamp(std::stof(get("low_shift", "0")), -1.0f, 1.0f); highShift = std::clamp(std::stof(get("high_shift", "0")), -1.0f, 1.0f);
    airAmt = std::clamp(std::stof(get("air", "0")), 0.0f, 1.0f); roomSize = std::clamp(std::stof(get("room_size", "0.5")), 0.0f, 1.0f);
    spkDrive = std::clamp(std::stof(get("spk_drive", "0")), 0.0f, 1.0f); thump = std::clamp(std::stof(get("thump", "0")), 0.0f, 1.0f); boxRes = std::clamp(std::stof(get("box_res", "0")), 0.0f, 1.0f); panel = std::clamp(std::stof(get("panel", "0")), 0.0f, 1.0f);
    loadFc = std::clamp(std::stof(get("load_fc", "1")), 0.5f, 2.0f);
    loadQ = std::clamp(std::stof(get("load_q", "0")), -1.0f, 1.0f);   // (2026-12-16) 0 = the fixed Q 1.3 every preset was made with; bipolar since 12-16 noon (was 0..8 with a jump at its first step); the 550 fits miss 141 Hz by -1.2 dB   // LOAD Fc: x cabRes()'s estimate (1: as before)
    loadFittedVoicings();
    cabMode = std::clamp(std::stoi(get("cab_mode", "0")), 0, 2);
    irBlend = std::clamp(std::stof(get("ir_blend", "0")), 0.0f, 1.0f); irMix = std::clamp(std::stof(get("ir_mix", "0.5")), 0.0f, 1.0f);
    irPathA = get("ir_a", ""); irPathB = get("ir_b", "");
    lowCut    = std::clamp(std::stof(get("low_cut",  "80.0")), 20.0f, 400.0f);    // 0 Hz = a pole ON the unit circle
    highCut   = std::clamp(std::stof(get("high_cut", "5200.0")), 1500.0f, 12000.0f);
    roomAmount= std::clamp(std::stof(get("room", "0.0")), 0.0f, 1.0f);
    roomRef   = std::clamp(std::stof(get("room_ref", p.size() > 3 && p.count("room") ? "0" : "0.75")), 0.0f, 3.0f);
    voiceV2   = std::stof(get("voice_v2", p.size() > 3 && p.count("drive") ? "0" : "1")) >= 0.5f ? 1.0f : 0.0f;   // a whole preset from before V2: as it was made   // a preset naming ROOM but not this: as it was made
    width     = std::clamp(std::stof(get("width", "0.25")), 0.0f, 1.0f);

    outputVolume = std::clamp(std::stof(get("output_volume", "1.0")), 0.0f, 3.0f);   // 1.0 by default (the amp now leaves its loop 6 dB of headroom); up to 3 to make it up

    brightBypass = std::clamp(std::stof(get("bright_bypass", "1.0")), 0.0f, 1.0f);
    cut          = std::clamp(std::stof(get("cut", "5.0")), 0.0f, 10.0f);
    tubeType = std::clamp(std::stoi(get("tube_type", "0")), 0, 4);
    // the switches are continuous underneath (a whole number = the switch exactly): TUBE between two types blends their laws,
    // POWER MODE 0..1 fixed -> cathode bias, 1..2 class AB -> class A, RECTIFIER silicon -> tube
    tubeTypeF = std::clamp(std::stof(get("tube_type", "0")), 0.0f, 4.0f);
    { float pm = 0.0f; try { pm = std::stof(get("power_mode", powerMode == 2 ? "2" : powerMode == 1 ? "1" : "0")); } catch (...) { pm = (float)powerMode; } powerModeF = std::clamp(pm, 0.0f, 2.0f); }
    rectifierF = std::clamp(std::stof(get("rectifier", "0")), 0.0f, 1.0f);
    triode = std::clamp(std::stof(get("triode", "0")), 0.0f, 1.0f);
    smallTri = std::clamp(std::stof(get("small_tri", "0")), 0.0f, 1.0f);
    pwrSe = std::clamp(std::stof(get("pwr_se", "0")), 0.0f, 1.0f);   // (2026-12-16) 0 = push-pull, every saved preset as made   // (2026-12-16) 0 = every saved preset as made
    variac = std::clamp(std::stof(get("variac", "1")), 0.5f, 1.3f);
    damping = std::clamp(std::stof(get("damping", "1")), 0.25f, 4.0f);
    pwrHard = std::clamp(std::stof(get("pwr_hard", "1")), 0.25f, 4.0f);
    bassTaper = std::clamp(std::stof(get("bass_taper", "1")), 0.0f, 1.0f);
    stageHp = std::clamp(std::stof(get("stage_hp", "0")), 0.0f, 80.0f);   // (2026-12-16) 0 = as every preset (the model's floor)
    trebTaper = std::clamp(std::stof(get("treb_taper", "0")), 0.0f, 1.0f);   // (2026-12-16) 0 everywhere until the owner picks a fresh-amp default: the ToneTwist fits at noon wanted the audio-taper treble   // (2026-12-11) a fresh amp: the real audio-taper pot (linear did all its work below 5); saved presets keep 0
    fxOrder  = std::clamp(std::stoi(get("fx_order", "0")), 0, 1);

    preampBypass = std::clamp(std::stof(get("preamp_bypass", "1.0")), 0.0f, 1.0f);
    ampOn        = std::clamp(std::stof(get("amp_bypass", "1.0")), 0.0f, 1.0f);
    ampStageOn   = std::clamp(std::stof(get("ampstage_bypass", "1.0")), 0.0f, 1.0f);
    eqBypass     = std::clamp(std::stof(get("eq_bypass", "1.0")), 0.0f, 1.0f);
    powerBypass  = std::clamp(std::stof(get("power_bypass", "1.0")), 0.0f, 1.0f);
    {   // "comp,wah,od,amp,delay,..." -- a name it does not know, or one missing, keeps the default
        const std::string s = get("chain_order", "");
        std::array<int, kSlots> order{}; int n = 0; bool seen[kSlots] = {};
        size_t a = 0;
        while (a < s.size() && n < kSlots) {
            const size_t b = s.find(',', a);
            const std::string k = s.substr(a, b == std::string::npos ? std::string::npos : b - a);
            for (int q = 0; q < kSlots; ++q) if (k == slotKey(q) && !seen[q]) { seen[q] = true; order[(size_t)n++] = q; }
            if (b == std::string::npos) break;
            a = b + 1;
        }
        if (n > 0 && seen[SAmp]) {
            for (const int q : defaultChain()) {
                if (seen[q]) continue;
                // before the amp by default: just before it; after it: at the end
                const auto def = defaultChain();
                const bool pre = std::find(def.begin(), def.end(), q) < std::find(def.begin(), def.end(), (int)SAmp);
                int at = n;
                if (pre) for (int k = 0; k < n; ++k) if (order[(size_t)k] == SAmp) { at = k; break; }
                for (int k = n; k > at; --k) order[(size_t)k] = order[(size_t)k - 1];
                order[(size_t)at] = q; seen[q] = true; ++n;
            }
            order = glueRpm(order); m_chain = order; m_chainUi = order;
        }
    }

    {   // the pedals: each knob by its own key; the eight that lived in the amp go back to their default when a key is missing (as before)
        auto legacy = [&](const char* oldKey) -> const std::string* { auto it = p.find(oldKey); return it != p.end() && !it->second.empty() ? &it->second : nullptr; };
        for (int sl = 0; sl < kSlots; ++sl) {
            PedalSlot& ps = m_ped[(size_t)sl];
            if (!ps.info) continue;
            for (int c = 0; c < ps.n; ++c) {
                const LeppControl& k = ps.info->controls[c];
                auto it = p.find(k.key);
                if (it != p.end() && !it->second.empty()) { try { ps.val[(size_t)c] = std::clamp(std::stof(it->second), k.lo, k.hi); } catch (...) {} }
                else if (isCoreSlot(sl)) ps.val[(size_t)c] = k.def;
            }
        }
        // (2026-12-15) a whole preset from before LEVEL (OD, WAH) was made with Vintage levels: kept
        if (p.size() > 3 && p.count("drive")) { for (const char* k : kLegacyLevelKeys) if (!p.count(k)) for (int sl = 0; sl < kSlots; ++sl) if (float* f = pedalPtr(sl, k)) *f = 0.0f; }
        // old settings files: the wah's mode and top as their old names
        if (p.find("wah_auto") == p.end()) if (const std::string* m = legacy("wah_mode")) if (float* f = pedalPtr(SWah, "wah_auto")) *f = *m == "auto" ? 1.0f : 0.0f;
        if (p.find("wah_high") == p.end()) if (const std::string* m = legacy("wah_max_hz")) if (float* f = pedalPtr(SWah, "wah_high")) { try { *f = std::clamp(std::stof(*m), 800.0f, 2200.0f); } catch (...) {} }
        // a fresh instance of every pedal at this rate, its knobs handed over at its first block
        m_live = false;
        for (PedalSlot& ps : m_ped) {
            if (!ps.fn) continue;
            collectRetired();
            if (LeppPedal* q = ps.nextInst.exchange(nullptr)) { ps.fn->destroy(q); delete ps.nextConv.exchange(nullptr); }
            if (ps.inst) ps.fn->destroy(ps.inst);
            delete ps.conv; ps.conv = nullptr; ps.up = ps.down = ps.tUp = ps.tDown = 1;
            ps.inst = nullptr; ps.killReq.store(false); ps.offSince = 0.0;   // made below only if it is on the board and switched on
            for (int c = 0; c < ps.n; ++c) ps.sent[(size_t)c] = ps.val[(size_t)c];
        }
        retuneAll(true);   // each pedal at the rate it needs (or the player chose): a new instance there, and its converters
        m_work.assign((size_t)(1024 * 16 * 2), 0.0f); m_low.assign((size_t)(1024 * 2 + 64), 0.0f);
        m_work2.assign(m_work.size(), 0.0f); m_low2.assign(m_low.size(), 0.0f); m_swapBuf.assign((size_t)(1024 * 2), 0.0f); m_runDry.assign((size_t)(1024 * 2), 0.0f);
        m_keyHost.assign((size_t)(1024 * 2), 0.0f); m_keyHi.assign(m_work.size(), 0.0f);
    }
    m_dry.assign(4096 * 2, 0.0f);
    m_dryAll.assign(4096 * 2, 0.0f);
    m_ampFade = ampOn > 0.5f ? 1.0f : 0.0f; m_cabMix = m_ampFade;
    for (int s = 0; s < kSlots; ++s) m_fade[(size_t)s] = slotOn(s) ? 1.0f : 0.0f;   // what is on at load is on, no fade-in

    // ── Fixed-size buffers (allocated ONCE — never on the audio thread) ───────
    // Cabinet room early-reflection lines: sized from sr with headroom, instead
    // of the old fixed 2048-sample array that overflowed past ~46 kHz.
    {   // the two IR slots: their convolvers, and the scratch they work in (a block is at most 1024 frames: see processOn)
        for (int w = 0; w < 2; ++w) { auto& c = w ? m_irB : m_irA; if (!c) c = std::make_unique<CabinetEffect>();
            const std::string& pth = w ? irPathB : irPathA; c->init({ { "ir_path", pth.empty() ? "none" : pth }, { "mix", "1" } }, (int)sr);
            (w ? m_irHasB : m_irHasA) = !pth.empty() && std::filesystem::exists(std::filesystem::u8path(pth)); }
        m_irBufA.assign(4096, 0.0f); m_irBufB.assign(4096, 0.0f); m_irBufM.assign(4096, 0.0f); m_irDly.assign(4096, 0.0f); m_irDlyW = 0;
        if (m_irHasA && m_irHasB) m_irShift.store(std::clamp(m_irA->onset() - m_irB->onset(), -2000, 2000));   // loaded with the settings: lined up too
    }
    m_cab.init(sr);          // 30 ms of ring per side (power of two): a few KB, the old room lines were 100 ms
    for (int k = 0; k < 2; ++k) { m_cabHi[k].init(sr * (k ? 4 : 2)); if (!m_cabConv[k]) m_cabConv[k] = std::make_unique<ratec::RateConv>(k ? 4 : 2, 1); }
    m_cabWork.assign(4096 * 4, 0.0f); m_cabUp = 1; m_cabUpWant.store(cabUpFor(m_cabUserHz));

    // Smoothers seeded to current values.
    sDrive.init(inputGain, m_smoothCoef); sMaster.init(master, m_smoothCoef);
    sOutVol.init(outputVolume, m_smoothCoef); sSag.init(sagAmount, m_smoothCoef);

    applyModel();
    rebuildFilters();
    for (auto& st : m_stageAdaa) st.resetAt(preampBias);   // the tube stages start at rest (their bias), not at 0: no start-up click
    { const auto& tt = TriodeCurve::tanhCurve(); for (auto& a : m_softAdaa2) a.resetAt(tt, preampBias); }

    {
        char sb[256];
        sprintf_s(sb, "=== amp init: model='%s' sr=%.1f drive=%.2f master=%.2f preampStages=%.1f gateThr=%.2f osFactor=%d ===",
                  model.c_str(), sr, inputGain, master, preampStages, gateThreshold, osFactor);
        diagLog("SESSION", sb);
    }
    {   // the section levers (NOISE OFF unless the settings say otherwise), then the fields follow them
        for (int k = 0; k < kSecs; ++k) { const auto f = p.find(secKey(k)); if (f != p.end()) { try { m_sec[k] = std::stof(f->second) >= 0.5f ? 1.0f : 0.0f; } catch (...) {} } }
        m_secStash.clear(); applySecLevers();
    }
    {   // (20) a project / preset with a SUPER amp or cabinet on: put back on, then the stored values over it (all inside its ranges)
        std::map<std::string, std::string> sup;
        for (const char* k : { "super_amp", "super_cab" }) { const auto f = p.find(k); if (f != p.end() && !f->second.empty()) sup[k] = f->second; }
        if (!sup.empty()) {
            std::map<std::string, std::string> all(p.begin(), p.end()); all.erase("sample_rate"); all.erase("frozen");
            applySettings(all);
        }
    }

    return true;
}

// ── Screen: lepp_fxui.exe "amp" (raylib, its own process -- see FxUiShared.h)
// The table is uiParams() in order; each row gets the faceplate section it is
// drawn in, a short label, and (selectors) its option names.
namespace {
struct AmpUiMeta { const char* name; const char* label; const char* group; };
const AmpUiMeta kAmpMeta[] = {
    // the SECTION LEVERS (first in their groups: the switch, then its knobs)
    {"sec_feel","FEEL","PREAMP+"}, {"sec_noise","NOISE","PREAMP+"}, {"sec_supply","SUPPLY","SUPPLY"}, {"sec_output","OUTPUT","OUTPUT"}, {"sec_voicing","VOICING","VOICING"},
    {"sec_stages","STAGES","STAGES"}, {"sec_guitar","GUITAR","GUITAR"}, {"sec_stack","PARTS","STACK PARTS"}, {"sec_cabplus","CAB+","CAB+"},
    // VOICING (the head's third page): the design values the fits set, every one in the player's hands
    {"stage_voice","VOICED","VOICING"}, {"gain_pos","GAIN POS","VOICING"}, {"in_gain","IN GAIN","VOICING"}, {"stage_gain","STAGE GAIN","VOICING"},
    {"stage_invert","INVERT","VOICING"}, {"gain_split","GAIN SPLIT","VOICING"}, {"clean_headroom","HEADROOM","VOICING"}, {"post_gain","POST GAIN","VOICING"}, {"stack_pos","STACK POS","VOICING"},
    {"last_bias","LAST BIAS","STAGES"}, {"miller_hz","MILLER Hz","STAGES"}, {"last_miller_hz","LAST MILLER","STAGES"}, {"cath_hz","CATH Hz","STAGES"}, {"cath_db","CATH dB","STAGES"},
    {"bleed_hz","BLEED Hz","STAGES"}, {"bleed_db","BLEED dB","STAGES"}, {"pot_bright_hz","POT BRIGHT","STAGES"}, {"pot_lp_hz","POT LP","STAGES"},
    {"cable_pf","CABLE pF","GUITAR"}, {"pickup_h","PICKUP H","GUITAR"}, {"load_k","LOAD kOhm","GUITAR"},
    {"stack_c1","TREBLE CAP","STACK PARTS"}, {"stack_c2","BASS CAP","STACK PARTS"}, {"stack_c3","MID CAP","STACK PARTS"}, {"stack_r4","SLOPE R","STACK PARTS"},
    {"amp_bypass","AMP ON","PREAMP"}, {"ampstage_bypass","AMP STAGE","PREAMP"},
    {"amp_family","AMP MODEL","PREAMP"}, {"preamp_bypass","PREAMP","PREAMP"}, {"drive","GAIN","PREAMP"}, {"bright_bypass","BRIGHT","PREAMP"},
    {"preamp_stages","STAGES","PREAMP"}, {"preamp_bias","BIAS","PREAMP"}, {"noise_gate","GATE","PREAMP"},
    {"gate_release","GATE REL","PREAMP"}, {"gate_hold","GATE HOLD","PREAMP"}, {"tight","TIGHT","PREAMP"}, {"tube_model","TUBE","PREAMP"}, {"pre_tube","PRE TUBE","PREAMP"},
    {"eq_bypass","TONE","TONE STACK"}, {"tone_stack","STACK","TONE STACK"}, {"stack_model","CIRCUIT","TONE STACK"}, {"stack_morph","MORPH","TONE STACK"}, {"stack_to","MORPH TO","TONE STACK"}, {"bass","BASS","TONE STACK"}, {"mid","MIDDLE","TONE STACK"},
    {"treble","TREBLE","TONE STACK"}, {"scoop","SCOOP","TONE STACK"}, {"cut","CUT","TONE STACK"},
    {"power_bypass","POWER","POWER AMP"}, {"master","MASTER","POWER AMP"}, {"sag","SAG","POWER AMP"},
    {"neg_feedback","NFB","POWER AMP"}, {"power_scale","WATTS","POWER AMP"}, {"presence","PRESENCE","POWER AMP"},
    {"resonance","RESONANCE","POWER AMP"}, {"tube_type","TUBES","POWER AMP"}, {"aa_mode","ANTI-ALIAS","POWER AMP"},
    {"boost_type","TYPE","PEDALS"}, {"boost_gain","BOOST","PEDALS"}, {"boost_drive","DRIVE","PEDALS"}, {"boost_asym","ASYM","PEDALS"}, {"boost_lvl","LEVEL","PEDALS"}, {"boost_tstage","TONE STAGE","PEDALS"}, {"boost_tone","TONE","PEDALS"},
    {"comp_bypass","COMP","PEDALS"}, {"comp_thresh","THRESH","PEDALS"}, {"comp_ratio","RATIO","PEDALS"},
    {"comp_attack","ATK","PEDALS"}, {"comp_release","REL","PEDALS"}, {"comp_mix","MIX","PEDALS"}, {"comp_makeup","MAKEUP","PEDALS"}, {"comp_auto","AUTO","PEDALS"}, {"comp_knee","KNEE dB","PEDALS"},
    {"wah_bypass","WAH","PEDALS"}, {"wah_depth","DEPTH","PEDALS"}, {"wah_rate","RATE","PEDALS"}, {"wah_auto","MODE","PEDALS"}, {"wah_high","TOP","PEDALS"}, {"wah_lvl","LEVEL","PEDALS"},
    {"fuzz_bypass","FUZZ","PEDALS"}, {"fuzz_type","TYPE","PEDALS"}, {"fuzz_sustain","SUSTAIN","PEDALS"}, {"fuzz_tone","TONE","PEDALS"}, {"fuzz_level","LEVEL","PEDALS"}, {"fuzz_bass","BASS CUT","PEDALS"}, {"fuzz_clip","CLIP","PEDALS"}, {"fuzz_asym","ASYM","PEDALS"}, {"fuzz_lvl","LEVEL","PEDALS"}, {"fuzz_bpre","BASS CUT ON","PEDALS"}, {"boost_kdiode","KLON DIODES","PEDALS"},
    {"oct_bypass","OCTAVE","PEDALS"}, {"oct_down","-1","PEDALS"}, {"oct_down2","-2","PEDALS"}, {"oct_up","+1","PEDALS"}, {"oct_dry","DRY","PEDALS"}, {"oct_track","TRACK","PEDALS"}, {"oct_tone","SUB TONE","PEDALS"},
    {"ngate_bypass","GATE","PEDALS"}, {"ngate_thresh","THRESH","PEDALS"}, {"ngate_release","REL","PEDALS"}, {"ngate_hyst","HYST dB","PEDALS"}, {"ngate_attack","ATTACK","PEDALS"}, {"cboost_bypass","BOOST","PEDALS"}, {"cboost_db","dB","PEDALS"}, {"tuner_bypass","TUNER","PEDALS"}, {"tuner_out","OUTPUT","PEDALS"}, {"tuner_cal","CAL","PEDALS"}, {"vol_bypass","VOLUME","PEDALS"}, {"vol_level","LEVEL","PEDALS"}, {"whammy_bypass","PITCH","PEDALS"}, {"whammy_shift","SHIFT","PEDALS"}, {"whammy_mix","MIX","PEDALS"}, {"whammy_window","WINDOW","PEDALS"}, {"harm_bypass","HARMONY","PEDALS"}, {"harm_interval","STEP","PEDALS"}, {"harm_mix","MIX","PEDALS"}, {"harm_window","WINDOW","PEDALS"}, {"harm_pan","PAN","PEDALS"}, {"envf_bypass","ENV FILTER","PEDALS"}, {"envf_sens","SENS","PEDALS"}, {"envf_range","RANGE","PEDALS"}, {"envf_q","PEAK","PEDALS"}, {"envf_decay","DECAY","PEDALS"}, {"envf_low","LOW Hz","PEDALS"}, {"vibe_bypass","VIBE","PEDALS"}, {"vibe_rate","RATE","PEDALS"}, {"vibe_depth","DEPTH","PEDALS"}, {"vibe_mix","MIX","PEDALS"}, {"vibe_shape","SHAPE","PEDALS"}, {"rotary_bypass","ROTARY","PEDALS"}, {"rotary_fast","SPEED","PEDALS"}, {"rotary_drive","DRIVE","PEDALS"}, {"rotary_mix","MIX","PEDALS"}, {"rotary_ramp","RAMP s","PEDALS"}, {"rotary_horn","HORN Hz","PEDALS"}, {"ring_bypass","RING MOD","PEDALS"}, {"ring_freq","FREQ","PEDALS"}, {"ring_mix","MIX","PEDALS"}, {"crush_bypass","CRUSHER","PEDALS"}, {"crush_bits","BITS","PEDALS"}, {"crush_down","DOWN","PEDALS"}, {"crush_mix","MIX","PEDALS"}, {"crush_hold","HOLD","PEDALS"}, {"tape_bypass","TAPE ECHO","PEDALS"}, {"tape_time","TIME","PEDALS"}, {"tape_fb","RPT","PEDALS"}, {"tape_wow","WOW","PEDALS"}, {"tape_mix","MIX","PEDALS"}, {"tape_tone","TONE","PEDALS"}, {"tape_drive","SAT","PEDALS"}, {"shim_bypass","SHIMMER","PEDALS"}, {"shim_decay","DECAY","PEDALS"}, {"shim_amount","OCT UP","PEDALS"}, {"shim_mix","MIX","PEDALS"}, {"shim_tone","TONE","PEDALS"}, {"shim_shift","SHIFT","PEDALS"},
    {"acou_bypass","ACOUSTIC","PEDALS"}, {"acou_body","BODY","PEDALS"}, {"acou_top","TOP","PEDALS"}, {"acou_level","LEVEL","PEDALS"}, {"acou_scoop","SCOOP dB","PEDALS"}, {"acou_room","ROOM","PEDALS"}, {"talk_bypass","TALK BOX","PEDALS"}, {"talk_vowel","VOWEL","PEDALS"}, {"talk_talk","TALK","PEDALS"}, {"talk_mouth","MOUTH","PEDALS"}, {"talk_level","LEVEL","PEDALS"}, {"talk_edge","EDGE","PEDALS"}, {"talk_speed","SPEED","PEDALS"},
    {"sinh_bypass","SINH-Z","PEDALS"}, {"sinh_mode","MODE","PEDALS"}, {"sinh_type","SERIES","PEDALS"}, {"sinh_drive","A","PEDALS"}, {"sinh_harm","HARM","PEDALS"}, {"sinh_tame","TAME","PEDALS"}, {"sinh_mix","MIX","PEDALS"}, {"sinh_level","LEVEL","PEDALS"},
    {"dop_bypass","DOPPLER","PEDALS"}, {"dop_mode","MODE","PEDALS"}, {"dop_len","LEN","PEDALS"}, {"dop_far","FAR","PEDALS"}, {"dop_speed","SPEED","PEDALS"}, {"dop_near","NEAR","PEDALS"}, {"dop_mix","MIX","PEDALS"},
    {"fshift_bypass","FREQ SHIFT","PEDALS"}, {"fshift_shift","SHIFT","PEDALS"}, {"fshift_feedback","FEEDBACK","PEDALS"}, {"fshift_mode","MODE","PEDALS"}, {"fshift_mix","MIX","PEDALS"}, {"fshift_level","LEVEL","PEDALS"}, 
    {"tzf_bypass","T-ZERO FLANGE","PEDALS"}, {"tzf_rate","RATE","PEDALS"}, {"tzf_depth","DEPTH","PEDALS"}, {"tzf_manual","MANUAL","PEDALS"}, {"tzf_feedback","FEEDBACK","PEDALS"}, {"tzf_width","WIDTH","PEDALS"}, {"tzf_shape","SHAPE","PEDALS"}, {"tzf_polarity","POLARITY","PEDALS"}, {"tzf_blend","BLEND","PEDALS"}, {"tzf_level","LEVEL","PEDALS"}, 
    {"apan_bypass","AUTO-PAN","PEDALS"}, {"apan_rate","RATE","PEDALS"}, {"apan_depth","DEPTH","PEDALS"}, {"apan_shape","SHAPE","PEDALS"}, {"apan_level","LEVEL","PEDALS"},
    {"loop_bypass","LOOPER","PEDALS"}, {"loop_mode","MODE","PEDALS"}, {"loop_fb","FEEDBACK","PEDALS"}, {"loop_level","LEVEL","PEDALS"},
    {"bbd_bypass","BBD DELAY","PEDALS"}, {"bbd_chip","CHIP","PEDALS"}, {"bbd_time","TIME ms","PEDALS"}, {"bbd_fb","REPEATS","PEDALS"}, {"bbd_mix","MIX","PEDALS"}, {"bbd_tone","TONE","PEDALS"}, {"bbd_mod","MOD","PEDALS"}, {"bbd_level","LEVEL","PEDALS"},
    {"opto_bypass","OPTO COMP","PEDALS"}, {"opto_peak","PEAK RED.","PEDALS"}, {"opto_gain","GAIN","PEDALS"}, {"opto_mode","MODE","PEDALS"}, {"opto_mix","MIX","PEDALS"},
    {"ph90_bypass","PHASE","PEDALS"}, {"ph90_speed","SPEED","PEDALS"}, {"ph90_depth","DEPTH","PEDALS"}, {"ph90_mix","MIX","PEDALS"},
    {"box_bypass","ROOM","PEDALS"}, {"box_w","WIDTH m","PEDALS"}, {"box_d","DEPTH m","PEDALS"}, {"box_h","HEIGHT m","PEDALS"}, {"box_absorb","ABSORB","PEDALS"}, {"box_mix","MIX","PEDALS"}, {"box_level","LEVEL","PEDALS"}, {"ladder_bypass","LADDER","PEDALS"}, {"ladder_cutoff","CUTOFF","PEDALS"}, {"ladder_resonance","RESONANCE","PEDALS"}, {"ladder_drive","DRIVE","PEDALS"}, {"ladder_mode","MODE","PEDALS"}, {"ladder_mix","MIX","PEDALS"}, {"ladder_level","LEVEL","PEDALS"}, 
    {"chorus_bypass","CHORUS","PEDALS"}, {"chorus_rate","RATE","PEDALS"}, {"chorus_depth","DEPTH","PEDALS"}, {"chorus_delay","DELAY","PEDALS"}, {"chorus_voices","VOICES","PEDALS"}, {"chorus_width","WIDTH","PEDALS"}, {"chorus_shape","SHAPE","PEDALS"}, {"chorus_mode","MODE","PEDALS"}, {"chorus_tone","TONE","PEDALS"}, {"chorus_mix","MIX","PEDALS"}, {"chorus_angle","ANGLE","PEDALS"}, {"chorus_dist","DIST","PEDALS"}, {"chorus_level","LEVEL","PEDALS"},
    {"dist_bypass","DIST","PEDALS"}, {"dist_gain","GAIN","PEDALS"}, {"dist_tight","TIGHT","PEDALS"}, {"dist_mid","MID","PEDALS"}, {"dist_midf","MID Hz","PEDALS"}, {"dist_hicut","HI CUT","PEDALS"}, {"dist_diode","DIODE","PEDALS"}, {"dist_level","LEVEL","PEDALS"}, {"dist_cap","OUT CAP","PEDALS"},
    {"fold_bypass","FOLD","PEDALS"}, {"fold_amount","FOLD","PEDALS"}, {"fold_sym","SYMM","PEDALS"}, {"fold_stages","STAGES","PEDALS"}, {"fold_shape","SHAPE","PEDALS"}, {"fold_mix","MIX","PEDALS"}, {"fold_level","LEVEL","PEDALS"},
    {"cheb_bypass","HARMONIC","PEDALS"}, {"cheb_h2","H2","PEDALS"}, {"cheb_h3","H3","PEDALS"}, {"cheb_h4","H4","PEDALS"}, {"cheb_h5","H5","PEDALS"}, {"cheb_level","LEVEL","PEDALS"},
    {"zpl_bypass","Z-PLANE","PEDALS"}, {"zpl_shape","MAP","PEDALS"}, {"zpl_p","P","PEDALS"}, {"zpl_r","R","PEDALS"}, {"zpl_drive","A","PEDALS"}, {"zpl_mix","MIX","PEDALS"}, {"zpl_dyn","DYN","PEDALS"},
    {"lor_bypass","LORENZ","PEDALS"}, {"lor_target","TARGET","PEDALS"}, {"lor_speed","SPEED","PEDALS"}, {"lor_chaos","CHAOS","PEDALS"}, {"lor_depth","DEPTH","PEDALS"},
    {"gli_bypass","GLITCH","PEDALS"}, {"gli_mode","MODE","PEDALS"}, {"gli_size","SIZE","PEDALS"}, {"gli_chance","CHANCE","PEDALS"}, {"gli_mix","MIX","PEDALS"},
    {"grn_bypass","GRAIN","PEDALS"}, {"grn_size","SIZE","PEDALS"}, {"grn_dens","DENS","PEDALS"}, {"grn_spread","SPREAD","PEDALS"}, {"grn_freeze","FREEZE","PEDALS"}, {"grn_mix","MIX","PEDALS"},
    {"spc_bypass","SPECTRA","PEDALS"}, {"spc_freeze","FREEZE","PEDALS"}, {"spc_smear","SMEAR","PEDALS"}, {"spc_blur","BLUR","PEDALS"}, {"spc_mix","MIX","PEDALS"},
    {"string_bypass","STRING","PEDALS"}, {"string_mode","MODE","PEDALS"}, {"string_pitch","PITCH","PEDALS"}, {"string_decay","DECAY","PEDALS"}, {"string_material","MATRL","PEDALS"}, {"string_mix","MIX","PEDALS"},
    {"cor_bypass","CORRUPT","PEDALS"}, {"cor_bits","BITS","PEDALS"}, {"cor_chance","CHANCE","PEDALS"}, {"cor_which","WHICH","PEDALS"}, {"cor_mix","MIX","PEDALS"},
    {"htr_bypass","HARM-TREM","PEDALS"}, {"htr_rate","RATE","PEDALS"}, {"htr_depth","DEPTH","PEDALS"}, {"htr_xover","XOVER","PEDALS"}, {"htr_shape","SHAPE","PEDALS"},
    {"swl_bypass","SWELL","PEDALS"}, {"swl_sens","SENS","PEDALS"}, {"swl_rise","RISE","PEDALS"}, {"swl_curve","CURVE","PEDALS"},
    {"revdly_bypass","REVERSE","PEDALS"}, {"revdly_time","TIME","PEDALS"}, {"revdly_fb","RPT","PEDALS"}, {"revdly_mix","MIX","PEDALS"},
    {"drop_bypass","DROP","PEDALS"}, {"drop_semi","SEMI","PEDALS"}, {"drop_mix","MIX","PEDALS"}, {"drop_tight","TIGHT","PEDALS"},
    {"mod_bypass","MOD","EFFECTS"}, {"mod_type","TYPE","EFFECTS"}, {"mod_rate","RATE","EFFECTS"},
    {"mod_depth","DEPTH","EFFECTS"}, {"mod_feedback","FDBK","EFFECTS"}, {"mod_mix","MIX","EFFECTS"}, {"mod_stages","STAGES","EFFECTS"}, {"mod_spread","SPRD","EFFECTS"}, {"mod_voices","VOICE","EFFECTS"}, {"mod_shape","SHAPE","EFFECTS"},
    {"delay_bypass","DELAY","EFFECTS"}, {"delay_time","TIME","EFFECTS"}, {"delay_fb","RPT","EFFECTS"}, {"delay_mix","MIX","EFFECTS"}, {"delay_tone","TONE","EFFECTS"}, {"delay_taps","TAPS","EFFECTS"}, {"delay_tlaw","TONE ON","EFFECTS"},
    {"reverb_bypass","REVERB","EFFECTS"}, {"reverb_type","TYPE","EFFECTS"}, {"reverb_decay","DECAY","EFFECTS"},
    {"reverb_predelay","PRE","EFFECTS"}, {"reverb_mix","MIX","EFFECTS"}, {"reverb_tone","TONE","EFFECTS"}, {"reverb_tlaw","TONE LAW","EFFECTS"},
    // the advanced pages (the head's ADVANCED switch; the cabinet's MICS / IR switch)
    {"input_trim","INPUT dB","PREAMP+"}, {"bloom","BLOCKING","PREAMP+"}, {"cf_comp","CF COMP","PREAMP+"}, {"pick","PICK","PREAMP+"}, {"clarity","CLARITY","PREAMP+"}, {"hum","HUM","PREAMP+"}, {"mains","MAINS","PREAMP+"}, {"hiss","HISS","PREAMP+"}, {"hiss_color","HISS COLOUR","PREAMP+"},
    {"power_model","PHYSICAL","SUPPLY"}, {"power_bias","PWR BIAS","SUPPLY"}, {"bplus_time","B+ TIME","SUPPLY"}, {"rectifier","RECTIFIER","SUPPLY"}, {"power_mode","POWER MODE","SUPPLY"}, {"bias_x","BIAS X","SUPPLY"}, {"ripple","RIPPLE","SUPPLY"}, {"buzz","BUZZ","SUPPLY"}, {"variac","VARIAC","SUPPLY"}, {"triode","TRIODE","SUPPLY"}, {"small_tri","SMALL TRIODE","SUPPLY"}, {"pwr_se","SINGLE END","SUPPLY"}, {"damping","DAMPING","OUTPUT"}, {"bass_taper","BASS TAPER","TONE STACK"}, {"treb_taper","TREB TAPER","TONE STACK"}, {"stage_hp","STAGE LOW CUT","PREAMP"}, {"pwr_hard","PWR HARD","OUTPUT"},
    {"pi_balance","PI MISMATCH","OUTPUT"}, {"xfmr_drive","XFMR DRIVE","OUTPUT"}, {"xfmr_hyst","XFMR HYST","OUTPUT"}, {"xfmr_low","XFMR LOW","OUTPUT"}, {"xfmr_high","XFMR HIGH","OUTPUT"}, {"xfmr_q","XFMR Q","OUTPUT"}, {"pi_hz","PI Hz","OUTPUT"}, {"pres_hz","PRES Hz","OUTPUT"}, {"pres_post","PRES POST","OUTPUT"}, {"res_post","DEPTH POST","OUTPUT"}, {"spk_load","SPKR LOAD","OUTPUT"}, {"spk_imp","SPKR IMP","OUTPUT"}, {"noise_floor","FLOOR","OUTPUT"},
    {"cab_mode","CAB MODE","CAB+"}, {"ir_blend","IR A/B","CAB+"}, {"ir_mix","IR MIX","CAB+"}, {"mic1_flip","MIC1 POL","CAB+"}, {"mic2_flip","MIC2 POL","CAB+"}, {"mic_align","AUTO ALIGN","CAB+"},
    {"mic2_delay","MIC2 DELAY","CAB+"}, {"mic1_pan","MIC1 PAN","CAB+"}, {"mic2_pan","MIC2 PAN","CAB+"}, {"spk_comp","SPKR COMP","CAB+"}, {"low_shift","LOW SHIFT","CAB+"}, {"high_shift","HIGH SHIFT","CAB+"},
    {"air","AIR","CAB+"}, {"room_size","ROOM SIZE","CAB+"}, {"spk_drive","SPKR DRIVE","CAB+"}, {"thump","THUMP","CAB+"}, {"box_res","BOX","CAB+"}, {"load_fc","LOAD Fc","CAB+"}, {"load_q","LOAD Q","CAB+"}, {"panel","PANEL","CAB+"},
    {"cab_on","CABINET","CABINET"}, {"cab_enclosure","ENCLOSURE","CABINET"}, {"cab_speaker","SPEAKER","CABINET"},
    {"mic_type","MIC","CABINET"}, {"mic_pos","POSITION","CABINET"}, {"mic_dist","DISTANCE cm","CABINET"},
    {"mic_angle","ANGLE","CABINET"}, {"room","ROOM","CABINET"}, {"room_ref","ROOM MIC m","CAB+"}, {"voice_v2","V2 VOICE","SUPPLY"}, {"width","WIDTH","CABINET"},
    {"mic2_mode","MIC 2","CABINET"}, {"mic2_type","TYPE 2","CABINET"}, {"mic2_level","LEVEL 2","CABINET"},
    {"mic2_dist","DIST 2 cm","CABINET"}, {"mic2_angle","ANGLE 2","CABINET"}, {"low_cut","LOW CUT","CABINET"},
    {"high_cut","HIGH CUT","CABINET"}, {"fx_order","FX ORDER","CABINET"},
    {"output_vol","VOLUME","CABINET"},
};
const AmpUiMeta* ampMeta(const char* n) {
    for (const auto& m : kAmpMeta) if (std::strcmp(m.name, n) == 0) return &m;
    return nullptr;
}

}  // namespace (the levers are members: outside it)
// ── SECTION LEVERS ──
int AmpEffect::secOfKey(const std::string& k) {
    static const char* const noise[] = { "hum", "mains", "hiss", "hiss_color", "buzz", "noise_floor" };
    for (const char* n : noise) if (k == n) return 0;
    if (k.rfind("sec_", 0) == 0) return -1;
    const AmpUiMeta* m = ampMeta(k.c_str()); if (!m) return -1;
    const std::string g = m->group;
    return g == "PREAMP+" ? 1 : g == "SUPPLY" ? 2 : g == "OUTPUT" ? 3 : g == "VOICING" ? 4 : g == "STAGES" ? 5 : g == "GUITAR" ? 6 : g == "STACK PARTS" ? 7 : g == "CAB+" ? 8 : -1;
}
const char* AmpEffect::secKey(int s) { static const char* const k[kSecs] = { "sec_noise", "sec_feel", "sec_supply", "sec_output", "sec_voicing", "sec_stages", "sec_guitar", "sec_stack", "sec_cabplus" }; return s >= 0 && s < kSecs ? k[s] : ""; }
static const std::map<std::string, float>& plainAmp() {   // the plain amp's value of every knob (a fresh amp's), made once
    static const std::map<std::string, float> m = [] { std::map<std::string, float> d; AmpEffect fresh; fresh.init(std::map<std::string, std::string>{ { "sec_noise", "1" }, { "voice_v2", "0" }, { "tube_model", "1" }, { "bias_x", "0.3" }, { "xfmr_drive", "0.3" }, { "bass_taper", "0" }, { "treb_taper", "0" }, { "pres_post", "0" }, { "res_post", "0" } }, 48000);   // (2026-12-11) the plain amp as it was: a lever OFF sounds as before
        for (const auto& q : fresh.uiParams()) d[q.name] = q.iptr ? (float)*q.iptr : (q.ptr ? *q.ptr : 0.0f); return d; }();
    return m;
}
void AmpEffect::unstashAll() {   // every stashed knob back in its field (before settings are applied over them)
    if (m_secStash.empty()) return;
    for (const auto& q : uiParams()) { const auto it = m_secStash.find(q.name); if (it == m_secStash.end()) continue; if (q.iptr) *q.iptr = (int)std::lround(it->second); else if (q.ptr) *q.ptr = it->second; }
    m_secStash.clear();
}
void AmpEffect::applySecLevers() {
    bool any = false; for (int s = 0; s < kSecs; ++s) any |= m_sec[s] < 0.5f;
    if (!any && m_secStash.empty()) return;
    for (const auto& q : uiParams()) {
        const int s = secOfKey(q.name); if (s < 0) continue;
        const bool off = m_sec[s] < 0.5f; const auto it = m_secStash.find(q.name);
        if (off && it == m_secStash.end()) {   // OFF: keep the player's value, put in the plain one (silence for NOISE)
            m_secStash[q.name] = q.iptr ? (float)*q.iptr : (q.ptr ? *q.ptr : 0.0f);
            float v = 0.0f; if (s != 0) { const auto& pa = plainAmp(); const auto d = pa.find(q.name); v = d != pa.end() ? d->second : 0.0f; }
            if (q.iptr) *q.iptr = (int)std::lround(v); else if (q.ptr) *q.ptr = v;
        } else if (!off && it != m_secStash.end()) {   // ON again: the player's value back
            if (q.iptr) *q.iptr = (int)std::lround(it->second); else if (q.ptr) *q.ptr = it->second;
            m_secStash.erase(it);
        }
    }
    m_uiDirty.store(true, std::memory_order_release);
}
namespace {

float uiValueOf(const AmpEffect::UIParam& p) { return p.iptr ? (float)*p.iptr : (p.ptr ? *p.ptr : 0.f); }
} // namespace

bool AmpEffect::createRaylibScreen() {
    if (m_ui.isOpen()) return true;
    m_uiTable = uiParams();
    // the drums' written song (drumN_sK: 256 numbers) and what RPM sends them are data, not knobs: in presets, off the screen
    // (the screen holds fxui::kMaxParams rows; with them on it the pedals after DRUMS fell off the board)
    m_uiTable.erase(std::remove_if(m_uiTable.begin(), m_uiTable.end(), [](const UIParam& p) {
        const char* k = p.name; const size_t L = std::strlen(k);
        if (std::strncmp(k, "drums_ext_", 10) == 0 || std::strcmp(k, "rain_ext_mult") == 0) return true;
        if (std::strncmp(k, "drum", 4) != 0 || L < 7) return false;
        const char* u = std::strstr(k, "_s"); return u && u[2] >= '0' && u[2] <= '9'; }), m_uiTable.end());
    // The screen builds its sections and pedals from the table's order, so use
    // kAmpMeta's: each pedal's on/off first, then that pedal's knobs.
    auto metaIndex = [](const UIParam& p) {
        const AmpUiMeta* m = ampMeta(p.name);
        return m ? m - kAmpMeta : (std::ptrdiff_t)std::size(kAmpMeta);
    };
    std::stable_sort(m_uiTable.begin(), m_uiTable.end(), [&](const UIParam& a, const UIParam& b) { return metaIndex(a) < metaIndex(b); });
    FxUiHost::Callbacks cb;
    // what a fresh amp starts every knob at: the guide's "starts at" (a throw-away amp built once, never opened or played)
    static const std::map<std::string, float> kDefaults = [] {
        std::map<std::string, float> m; AmpEffect fresh; fresh.init(std::map<std::string, std::string>{}, 48000);
        for (const auto& q : fresh.uiParams()) m[q.name] = q.iptr ? (float)*q.iptr : (q.ptr ? *q.ptr : 0.0f);
        return m; }();
    cb.describe = [this](fxui::Shared& s) {
        sprintf_s(s.title, "Lepp-Amp  %s", voicingSummary().c_str());
        int k = 0;
        for (const auto& p : m_uiTable) {
            if (k >= fxui::kMaxParams) break;
            const AmpUiMeta* m = ampMeta(p.name);
            const char* label = m ? m->label : p.name;
            const char* group = m ? m->group : "MORE";
            const std::string n = p.name;
            fxui::Param& row = s.params[k++];
            int pedS = -1, pedC = -1;
            for (int sl = 0; sl < kSlots && pedS < 0; ++sl) { const int c = m_ped[(size_t)sl].find(p.name); if (c >= 0) { pedS = sl; pedC = c; } }
            if (pedS >= 0) {   // a pedal: its label, kind and positions are its own (LeppControl)
                const LeppControl& lc = m_ped[(size_t)pedS].info->controls[pedC];
                if (lc.kind == LEPP_SELECTOR) {
                    FxUiHost::setParam(row, p.name, lc.label, "PEDALS", lc.lo, lc.hi, uiValueOf(p), fxui::Kind::Selector, {});
                    row.optionCount = (uint8_t)std::min<int>(lc.optionCount, fxui::kMaxOptions);
                    for (int o = 0; o < row.optionCount; ++o) strncpy_s(row.options[o], lc.options[o], _TRUNCATE);
                } else FxUiHost::setParam(row, p.name, lc.label, "PEDALS", lc.lo, lc.hi, uiValueOf(p), lc.kind == LEPP_SWITCH ? fxui::Kind::Toggle : fxui::Kind::Knob);
                row.def = lc.def;
                {   // (2026-12-15) a pedal's time, rate and frequency knobs turn by ratios on the screen (LOG taper): a 0.1-50 ms ATTACK spent
                    // nearly all its travel above 10 ms. Only the pointer changes: the values (and presets) are the same.
                    static const char* const kLogWords[] = { "attack", "release", "rate", "time", "freq", "_hz", "decay", "speed", "_ms", "cutoff", "hold" };
                    const std::string nm = p.name; bool w = false; for (const char* q : kLogWords) if (nm.find(q) != std::string::npos) { w = true; break; }
                    if (w && lc.kind == LEPP_KNOB && lc.lo > 0.0f && lc.hi >= 20.0f * lc.lo) row.taper = 1; }
                continue;
            }
            if (n == "mod_type")         FxUiHost::setParam(row, p.name, label, group, 0, 4, uiValueOf(p), fxui::Kind::Selector, {"Tremolo","Chorus","Flanger","Phaser","Vibrato"});
            else if (n == "reverb_type") FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"Spring","Hall","Plate","Room"});
            else if (n == "amp_family")  FxUiHost::setParam(row, p.name, label, group, 0, 5, uiValueOf(p), fxui::Kind::Selector, {"Clean","Crunch","Lead","Hi-Gain","Bass","Acoustic"});
            else if (n == "stack_model") FxUiHost::setParam(row, p.name, label, group, 0, 9, uiValueOf(p), fxui::Kind::Selector, {"Bassman","JCM800","Rectifier","Twin","AC30","Princeton","Deluxe","HK Tube 20","Jet 50","Mark"});
            else if (n == "stack_to")    FxUiHost::setParam(row, p.name, label, group, 0, 9, uiValueOf(p), fxui::Kind::Selector, {"Bassman","JCM800","Rectifier","Twin","AC30","Princeton","Deluxe","HK Tube 20","Jet 50","Mark"});
            else if (n == "tube_type")   FxUiHost::setParam(row, p.name, label, group, 0, 4, uiValueOf(p), fxui::Kind::Selector, {"6L6","EL34","KT88","6V6","EL84"});
            else if (n == "power_mode")  FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"AB Fixed","AB Cathode","A Cathode"});
            else if (n == "boost_type")  FxUiHost::setParam(row, p.name, label, group, 0, 6, uiValueOf(p), fxui::Kind::Selector, {"Off","Mid-hump","Blues","Distort","Treble","Klon","RAT"});
            else if (n == "fuzz_type")   FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"Classic","Sustain","Germanium"});
            else if (n == "tuner_out")   FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Thru","Mute"});
            else if (n == "apan_shape")  FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"Sine","Triangle","Square"});
            else if (n == "loop_mode")   FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"Stop","Rec","Play","Dub"});
            else if (n == "bbd_chip")    FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"1024","2048","4096"});
            else if (n == "opto_mode")   FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Compress","Limit"});
            else if (n == "comp_auto")   FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Off","On"});
            else if (n == "wah_auto")    FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"LFO","Pick"});
            else if (n == "rotary_fast") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Slow","Fast"});
            else if (n == "sinh_mode")   FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"x","z"});
            else if (n == "sinh_type")   FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"odd sinh","even cosh","all e^z"});
            else if (n == "dop_mode")    FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"Capture by","Follow by","Capture hold","Follow hold"});
            else if (n == "fshift_mode") FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"Up","Down","Both"});
            else if (n == "tzf_shape") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Sine","Triangle"});
            else if (n == "tzf_polarity") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"In-phase","Inverted"});
            else if (n == "ladder_mode") FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"LP 24","LP 12","BP","HP 24"});
            else if (n == "chorus_shape") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Sine","Triangle"});
            else if (n == "chorus_mode") FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"Hi-Fi","BBD lite","Vintage"});
            else if (n == "dist_diode") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Silicon","Germanium"});
            else if (n == "fold_shape") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Sine","Triangle"});
            else if (n == "zpl_shape") FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"z^p","sin z","Moebius"});
            else if (n == "lor_target") FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"Filter","Pitch","Volume","Pan"});
            else if (n == "gli_mode") FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"Stutter","Reverse","Tape stop"});
            else if (n == "grn_freeze") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Live","Freeze"});
            else if (n == "spc_freeze") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Live","Freeze"});
            else if (n == "string_mode") FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"String","Bar","Bell"});
            else if (n == "tube_model")  FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Triode","Soft clip"});
            else if (n == "pre_tube")    FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"12AX7","12AT7","12AU7","ECC88"});
            else if (n == "tone_stack")  FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Interacting","Shelves"});
            else if (n == "fx_order")    FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Pre-Cab","Post-Cab"});
            else if (n == "cab_enclosure") FxUiHost::setParam(row, p.name, label, group, 0, 7, uiValueOf(p), fxui::Kind::Selector, {"1x12","2x12","4x12","Open back","8x10 bass","4x12 Big","1x12 Open","4x10 Open"});
            else if (n == "cab_speaker") FxUiHost::setParam(row, p.name, label, group, 0, 12, uiValueOf(p), fxui::Kind::Selector, {"Own","Vintage 25","Modern 60","British 75","Alnico blue","Jazz 12","Bass 10","Fierce 30","Scooped 75","US Alnico","F30 4x12 fit","V25 4x12 fit","Open 2x12 fit"});
            else if (n == "mic_type" || n == "mic2_type") FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"Dynamic","Dyn large","Ribbon","Condenser"});
            else if (n == "mic2_mode")   FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"Off","Blend","Stereo"});
            else if (n == "mains")       FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"60 Hz","50 Hz"});
            else if (n == "rectifier")   FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Silicon","Tube"});
            else if (n == "cab_mode")    FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"Model","IR","Both"});
            else if (n == "aa_mode")     FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"HQ","Fast"});
            else if (n == "power_model") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Classic","Physical"});
            else if (n == "spk_load" || n == "mic1_flip" || n == "mic2_flip" || n == "mic_align")
                                         FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Toggle);
            else if (n.find("_bypass") != std::string::npos || n == "cab_on" || n.rfind("sec_", 0) == 0)   // (and the SECTION LEVERS)
                                         FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Toggle);
            else                         FxUiHost::setParam(row, p.name, label, group, p.lo, p.hi, uiValueOf(p));
            { const auto dit = kDefaults.find(p.name); row.def = dit != kDefaults.end() ? dit->second : row.value; }
            {   // (2026-12-15) the knobs that turn by ratios (frequencies, times, distances, gains, watts): a LOG taper on the screen, so no long
                // stretch of the travel does nothing (HIGH CUT spent its top 40 % above 8 kHz, where the cabinet has already cut everything).
                // The values (and every preset) are unchanged: only where the knob points for them.
                static const char* const kLog[] = { "low_cut", "high_cut", "mic_dist", "mic2_dist", "gate_release", "bplus_time", "power_scale", "xfmr_low",
                    "xfmr_high", "pi_hz", "pres_hz", "miller_hz", "cath_hz", "bleed_hz", "load_k", "in_gain", "stage_gain", "pickup_h" };
                for (const char* k : kLog) if (n == k && p.lo > 0.0f) { row.taper = 1; break; } }
        }
        s.paramCount = k;
    };
    cb.tick = [this](fxui::Shared& s) {
        maintain();   // pedals switched on get made, ones off for a while freed, TYPE knobs that change a need followed (between blocks)
        const int n = std::min<int>(s.paramCount, (int)m_uiTable.size());
        for (int i = 0; i < n; ++i) s.params[i].value = uiValueOf(m_uiTable[(size_t)i]);
        s.meterIn = meterInPeak; s.meterOut = meterOutPeak; s.sampleRate = (float)sr;
        if (++m_cpuTick >= 8) {   // the UI ticks every 16 ms: one history point every 8 ticks
            m_cpuTick = 0; const double busy = m_cpuBusy.load(std::memory_order_relaxed), wall = m_cpuWall.load(std::memory_order_relaxed);
            const double dw = wall - m_cpuWall0, db = busy - m_cpuBusy0; m_cpuBusy0 = busy; m_cpuWall0 = wall;
            const float avg = dw > 1e-6 ? (float)(db / dw) : 0.0f, pk = m_cpuPeak.exchange(0.0f, std::memory_order_relaxed);
            for (int q = 0; q < kSlots; ++q) { const double b = m_slotBusy[(size_t)q].load(std::memory_order_relaxed); m_slotCpu[(size_t)q] = dw > 1e-6 ? (float)((b - m_slotBusy0[(size_t)q]) / dw) : 0.0f; m_slotBusy0[(size_t)q] = b; }
            { const double b = m_cabBusy.load(std::memory_order_relaxed); m_cabCpu = dw > 1e-6 ? (float)((b - m_cabBusy0) / dw) : 0.0f; m_cabBusy0 = b; }
            { const double b = m_convBusy.load(std::memory_order_relaxed); m_convCpu = dw > 1e-6 ? (float)((b - m_convBusy0) / dw) : 0.0f; m_convBusy0 = b; }
            for (int i = 0; i + 1 < fxui::kCpuPoints; ++i) { s.cpuAvg[i] = s.cpuAvg[i + 1]; s.cpuPeak[i] = s.cpuPeak[i + 1]; }
            s.cpuAvg[fxui::kCpuPoints - 1] = avg; s.cpuPeak[fxui::kCpuPoints - 1] = std::max(pk, avg); s.cpuNow = avg;
        }
        s.frozen = m_frozen.load() ? 1 : 0;
        s.srHost = (int32_t)std::lround(sr); s.srBlock = m_lastBlock.load(std::memory_order_relaxed);
        if (m_testState.load(std::memory_order_acquire) == 3) { analyseTest(); m_testState.store(0, std::memory_order_release); }   // here, not on the audio thread
        s.srTestState = m_testState.load(std::memory_order_relaxed); s.srTestLag = m_testLag; s.srTestMs = m_testMs; s.srTestRuns = m_testRuns;
        {
            const PedalSlot& tp = m_ped[STuner];
            const float hz = tunerHz(), a4 = 440.0f * std::pow(2.0f, pedalVal(STuner, "tuner_cal", 0.0f) / 1200.0f);
            s.tuneHave = hz > 20.0f && pedalVal(STuner, "tuner_bypass", 0.0f) > 0.5f;
            if (s.tuneHave) {
                const float m = 69.0f + 12.0f * std::log2(hz / a4);
                const int k = (int)std::lround(m);
                static const char* nn[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
                sprintf_s(s.tuneNote, "%s%d", nn[((k % 12) + 12) % 12], k / 12 - 1);
                s.tuneHz = hz; s.tuneCents = (m - k) * 100.0f;
                s.tuneHeld = tp.inst && tp.fn->readout(tp.inst, 1) > 0.5f ? 1 : 0;
            }
        }
        {   // DRUMS: the step playing and each drum's hit, for the screen's playhead and its pixel drums
            const PedalSlot& dp = m_ped[SDrums];
            const bool live = dp.inst != nullptr;
            s.drumStep = live ? (int32_t)dp.fn->readout(dp.inst, 0) : -1;
            for (int k = 0; k < 8; ++k) s.drumHit[k] = live ? dp.fn->readout(dp.inst, k + 1) : 0.0f;
            s.drumClickHit = live ? dp.fn->readout(dp.inst, 9) : 0.0f;
        }
        {   // (20) the SUPER locks per param, the cabinet's rate
            static const std::map<std::string, std::string> ren = { { "neg_feedback", "negative_feedback" }, { "output_vol", "output_volume" }, { "cab_on", "cabinet_on" } };
            const int np = std::min((int)m_uiTable.size(), (int)fxui::kMaxParams);
            for (int i = 0; i < np; ++i) {
                const std::string nm = m_uiTable[(size_t)i].name; const auto rn = ren.find(nm); const std::string k = rn != ren.end() ? rn->second : nm;
                uint8_t kind = 0; float lo = 0, hi = 0;
                if (m_superActive >= 0) { if (m_superDriven.count(k)) kind = 2; else { const auto r = m_superRange.find(k); if (r != m_superRange.end()) { kind = 1; lo = r->second.first; hi = r->second.second; } } }
                if (m_cabSuperActive >= 0) { if (m_cabLocked.count(k)) kind = 2; else { const auto r = m_cabRange.find(k); if (r != m_cabRange.end()) { kind = 1; lo = r->second.first; hi = r->second.second; } } }
                s.lockKind[i] = kind; s.lockLo[i] = lo; s.lockHi[i] = hi;
            }
            s.rpmNow = m_rpmNow; s.rpmShow = m_rpmShow; s.loopState = m_loopState; s.loopLen = m_loopLen; s.loopPos = m_loopPos; s.rpmFoot = m_rpmFoot;
            s.cabSuperActive = m_cabSuperActive; s.srCabUser = m_cabUserHz; s.srCabNow = (int32_t)std::lround(sr * m_cabUp);
        }
        {   // SUPER: which is on, and the real amp's knobs
            s.superActive = m_superActive; s.superKnobCount = (int32_t)std::min<size_t>(m_superKnobs.size(), 8);
            for (int k = 0; k < s.superKnobCount; ++k) { strncpy_s(s.superKnobName[k], sizeof(s.superKnobName[k]), m_superKnobs[(size_t)k].name.c_str(), _TRUNCATE); s.superKnobVal[k] = m_superKnobs[(size_t)k].val; }
        }
        {   // presets: the name being typed (UI -> host), the list and what happened (host -> UI)
            char nm[48]; std::memcpy(nm, s.ampPresetName, sizeof nm); nm[47] = 0; m_presetNameFromUi = nm;
            if (m_presetsDirty) {
                m_presetsDirty = false;
                const auto names = presetNames();
                // (22) only the WINDOW the UI asked for goes over (names only: a preset's settings are read when it is applied)
                const auto window = [&](const std::vector<std::string>& v, int& off, char (*out)[64]) {
                    off = std::clamp(off, 0, std::max(0, (int)v.size() - fxui::kPage));
                    for (int k = 0; k < fxui::kPage && off + k < (int)v.size(); ++k) strncpy_s(out[k], 64, v[(size_t)(off + k)].c_str(), _TRUNCATE);
                    return (int32_t)v.size(); };
                s.ampPresetCount = window(names, m_pageOff[4], s.presetList); s.presetOffset = m_pageOff[4];
                strncpy_s(s.presetStatus, sizeof(s.presetStatus), m_presetStatus.c_str(), _TRUNCATE);
                strncpy_s(s.presetDir, sizeof(s.presetDir), presetDir().c_str(), _TRUNCATE);
                {   // the DELETED tab (where the SUPER list was): the bin, newest first; superFitted = the days left
                    const auto bn = binList(); s.superCount = (int32_t)std::min<size_t>(bn.size(), 16); s.superActive = -1; s.superKnobCount = 0;
                    static const std::map<std::string, std::string> tag = { { "all", "ALL" }, { "amp", "AMP" }, { "cabinet", "CAB" }, { "pedals", "PED" }, { "rates", "SR" }, { "drums", "KIT" } };
                    for (int k = 0; k < s.superCount; ++k) {
                        const auto t = tag.find(bn[(size_t)k].sub); const std::string nm = (t != tag.end() ? t->second : bn[(size_t)k].sub) + "  " + bn[(size_t)k].name;
                        strncpy_s(s.superList[k], sizeof(s.superList[k]), nm.c_str(), _TRUNCATE); s.superFitted[k] = bn[(size_t)k].daysLeft;
                    } }
                {   const auto cn = cabSuperNames(); s.cabSuperCount = (int32_t)std::min<size_t>(cn.size(), 16);
                    for (int k = 0; k < s.cabSuperCount; ++k) strncpy_s(s.cabSuperList[k], sizeof(s.cabSuperList[k]), cn[(size_t)k].c_str(), _TRUNCATE); }
                for (int part = 0; part < 6; ++part) {   // TONE PRESETS: each part's own list (5: the DRUMS pedal's kits)
                    if (part == 4) continue;
                    const auto pn = partNames(part);
                    s.partCount[part] = window(pn, m_pageOff[part], s.partList[part]); s.partOffset[part] = m_pageOff[part];
                }
                s.presetSeq = s.presetSeq + 1;
            }
        }
        const auto order = chainOrder();
        s.chainCount = kSlots;
        for (int k = 0; k < kSlots; ++k) {
            const int sl = order[(size_t)k];
            strncpy_s(s.chainKey[k], sizeof(s.chainKey[k]), slotKey(sl), _TRUNCATE);
            s.srOn[k] = slotOn(sl) ? 1 : 0; s.srOwn[k] = slotOwnRate(sl); s.srUser[k] = m_srUser[(size_t)sl];
            s.boardOn[k] = (sl == SAmp ? ampOn > 0.5f : m_board[(size_t)sl]) ? 1 : 0;   // (the AMP tile leaves the board while the amp is powered off) s.pedalColor[k] = m_color[(size_t)sl];   // the rate unit, in chain order
            s.cpuSlot[k] = m_slotCpu[(size_t)sl];
            s.srNeedKind[k] = sl == SAmp ? LEPP_RATE_AT_LEAST : m_ped[(size_t)sl].needKind; s.srNeedHz[k] = sl == SAmp ? (float)(sr * osFactor) : m_ped[(size_t)sl].needVal;
        }
        { float parts = m_cabCpu + m_convCpu; for (const float v : m_slotCpu) parts += v;
          s.cpuCab = m_cabCpu; s.cpuConv = m_convCpu; s.cpuOther = std::max(0.0f, s.cpuNow - parts); s.srConvNow = m_convNow.load(std::memory_order_relaxed);
          for (int w = 0; w < 2; ++w) { const std::string& pth = w ? irPathB : irPathA; const std::string fn = pth.substr(pth.find_last_of("/\\") == std::string::npos ? 0 : pth.find_last_of("/\\") + 1); strncpy_s(s.irName[w], fn.c_str(), _TRUNCATE); }
          s.quality = m_quality.load(); s.pedalsMade = 0; s.pedalsTotal = 0; for (const PedalSlot& p2 : m_ped) if (p2.info) { ++s.pedalsTotal; if (p2.inst) ++s.pedalsMade; } }
    };
    cb.onCommand = [this](const fxui::Cmd& c) {
        if (c.kind == fxui::AmpMove) { if (!m_frozen.load()) moveSlot(c.a, c.b); return; }
        if (c.kind == fxui::AmpSrTest) {   // one latency measurement: a buffer of 0.75 s, then the audio thread takes over
            startLatencyTest();
            return;
        }
        if (c.kind == fxui::AmpBoard || c.kind == fxui::AmpColor) {   // a = chain position; board: b = 1 on the board, 0 off; colour: b = 0xRRGGBB, 0 = default
            const auto order = chainOrder(); if (c.a < 0 || c.a >= kSlots) return;
            const int sl = order[(size_t)c.a];
            if (c.kind == fxui::AmpBoard) { if (m_frozen.load()) return;
                if (sl == SRpm && c.b != 0 && !m_board[(size_t)SDrums] && !m_board[(size_t)SEngine] && !m_board[(size_t)SRain]) {   // RPM alone does nothing
                    m_presetStatus = "RPM needs DRUMS, ENGINE or TRANEN REGEN on the board first."; m_presetsDirty = true; return; }
                if (sl != SAmp) m_board[(size_t)sl] = c.b != 0;
                if (sl != SRpm && !m_board[(size_t)SDrums] && !m_board[(size_t)SEngine] && !m_board[(size_t)SRain]) m_board[(size_t)SRpm] = false;   // its last partner left: RPM goes too
                setChainOrder(chainOrder()); }
            else { m_color[(size_t)sl] = c.b ? (0xFF000000u | ((uint32_t)c.b & 0xFFFFFF)) : 0u; saveColors(); }   // remembered at once
            return;
        }
        if (c.kind == fxui::AmpIrPick) { pickCabIR(c.a ? 1 : 0); return; }
        if (c.kind == fxui::AmpIrClear) { loadCabIR(c.a ? 1 : 0, ""); m_uiDirty = true; return; }
        if (c.kind == fxui::AmpQuality) { m_quality.store(c.b ? 1 : 0); retuneAll(false); m_presetStatus = c.b ? "ECO: every pedal at half the rate it needs, the amp at half its oversampling." : "HQ: every pedal at the rate it needs."; m_presetsDirty = true; return; }
        if (c.kind == fxui::AmpSrSet || c.kind == fxui::AmpSrReset) {   // the rate unit: a = chain position, b = Hz (0 = default)
            if (m_frozen.load()) { m_presetStatus = "Frozen: unfreeze first to change rates."; m_presetsDirty = true; return; }
            if (c.kind == fxui::AmpSrReset) m_srUser.fill(0);
            else { const auto order = chainOrder(); if (c.a >= 0 && c.a < kSlots) m_srUser[(size_t)order[(size_t)c.a]] = (c.b >= 8000 && c.b <= 768000) ? c.b : 0; }
            ampOsFromUser();   // the amp row sets the core's oversampling (applied between blocks, with its 5 ms dip)
            retuneAll(false);   // the pedals whose rate changed get a new instance at it, taken over between blocks
            return;
        }
        if (c.kind == fxui::AmpSrCab) {   // the cabinet's own rate (0 = the host's): 2x / 4x of it, switched between blocks
            if (m_frozen.load()) { m_presetStatus = "Frozen: unfreeze first to change rates."; m_presetsDirty = true; return; }
            m_cabUserHz = std::max(0, c.b); m_cabUpWant.store(cabUpFor(m_cabUserHz)); return;
        }
        if (c.kind == fxui::AmpListPage) {   // (22) the UI scrolled: send the names from b
            if (c.a >= 0 && c.a < 6 && m_pageOff[c.a] != c.b) { m_pageOff[c.a] = std::max(0, c.b); m_presetsDirty = true; } return;
        }
        if (c.kind == fxui::AmpSuperLoad && c.b == 2) {   // the DELETED tab: bring preset a back
            std::string msg; restoreBinned(c.a, msg); m_presetStatus = msg; m_presetsDirty = true; return;
        }
        if (c.kind == fxui::AmpSuperLoad) {
            std::string msg;
            if (m_frozen.load()) msg = "Frozen: unfreeze first to change the amp.";
            else if (c.b == 1) {   // the cabinet's SUPER
                if (c.a < 0) { m_cabSuperActive = -1; m_cabRange.clear(); m_cabLocked.clear(); msg = "Cabinet unlocked: every knob is free, the sound is kept."; }
                else { try { loadCabSuper(c.a, msg); } catch (const std::exception& e) { msg = std::string("SUPER cabinet could not load: ") + e.what(); } }
            }
            else if (c.a < 0) { m_superActive = -1; m_superKnobs.clear(); m_superRange.clear(); m_superDriven.clear(); msg = "Amp unlocked: every knob is free, the sound is kept."; }
            else { try { loadSuper(c.a, msg); } catch (const std::exception& e) { msg = std::string("SUPER could not load: ") + e.what(); diagLog("AMP", msg.c_str()); } }
            m_presetStatus = msg; m_presetsDirty = true; return;
        }
        if (c.kind == fxui::AmpSuperKnob) {
            if (m_superActive >= 0 && c.a >= 0 && c.a < (int)m_superKnobs.size() && !m_frozen.load()) { m_superKnobs[(size_t)c.a].val = std::clamp(c.f, 0.0f, 10.0f); superApply(); }
            return;
        }
        const auto names = presetNames();
        std::string msg;
        const bool frozen = m_frozen.load();
        if (c.kind == fxui::AmpFreeze) { m_frozen.store(c.b != 0); msg = c.b ? "Frozen: the knobs and the pedal order are locked." : "Unfrozen."; }
        else if (c.kind == fxui::AmpPresetStore) { auto s = currentSettings(); (void)s; storePreset(m_presetNameFromUi, msg); }
        else if (c.kind == fxui::AmpPresetExport) fxpresets::exportFile("amp", currentSettings(), msg);
        else if (frozen && (c.kind == fxui::AmpPresetLoad || c.kind == fxui::AmpPresetImport)) msg = "Frozen: unfreeze first to load other settings.";
        else if (c.kind == fxui::AmpPresetImport) { std::map<std::string, std::string> s; if (fxpresets::importFile("amp", s, msg)) { fillAmpDefaults(s, model); applySettings(s); } }
        else if (c.kind == fxui::AmpPresetLoad && c.a >= 0 && c.a < (int)names.size()) loadPreset(names[(size_t)c.a], msg);
        else if (c.kind == fxui::AmpPresetDelete && c.a >= 0 && c.a < (int)names.size()) deletePreset(names[(size_t)c.a], msg);
        else if (c.kind == fxui::AmpPartStore || c.kind == fxui::AmpPartLoad || c.kind == fxui::AmpPartDelete) {   // TONE PRESETS
            const int part = c.a;
            if (part == 4) {   // the whole rig: the same files as the presets panel
                if (c.kind == fxui::AmpPartStore) storePreset(m_presetNameFromUi, msg);
                else if (c.b < 0 || c.b >= (int)names.size()) msg = "Nothing selected.";
                else if (c.kind == fxui::AmpPartDelete) deletePreset(names[(size_t)c.b], msg);
                else if (frozen) msg = "Frozen: unfreeze first to load other settings.";
                else loadPreset(names[(size_t)c.b], msg);
            } else if ((part >= 0 && part < 4) || part == 5) {
                const auto pn = partNames(part);
                if (c.kind == fxui::AmpPartStore) { int only = -1; if (part == 2 && c.b > 0 && c.b <= kSlots) only = chainOrder()[(size_t)(c.b - 1)]; storePart(part, m_presetNameFromUi, msg, only); }
                else if (c.b < 0 || c.b >= (int)pn.size()) msg = "Nothing selected.";
                else if (c.kind == fxui::AmpPartDelete) deletePart(part, pn[(size_t)c.b], msg);
                else if (frozen) msg = "Frozen: unfreeze first to load other settings.";
                else loadPart(part, pn[(size_t)c.b], msg);
            }
        }
        m_presetStatus = msg;
        m_presetsDirty = true;
    };
    cb.onChange = [this](int idx, float v) { uiChange(idx, v); };
    cb.onTap = [this] { tapTempo(); };
    cb.onClosed = [this] { IVisualizable::onScreenClosed(); };
    cb.onSwitch = [this] { requestGraphicsSwitch(); };
    return m_ui.open("amp", std::move(cb));
}

// A knob / switch moved on the screen (FxUiHost's service thread). Public, so tests drive exactly this path (no window).
void AmpEffect::uiChange(int idx, float v) {
        if (idx < 0 || idx >= (int)m_uiTable.size()) return;
    const UIParam& p = m_uiTable[(size_t)idx];
    // (2026-12-11) a change that is refused says WHY on the screen (it used to snap back in silence: "changing things does nothing")
    const auto refuse = [this, &p](const std::string& why) { const std::string m = std::string(p.name) + ": " + why; if (m != m_presetStatus) { m_presetStatus = m; m_presetsDirty = true; } };
    if (m_frozen.load() && !freezeExempt(p.name)) { refuse("FREEZE is on. Unfreeze to change it."); return; }   // FREEZE: the screen snaps back to the frozen value
    {   static const std::map<std::string, std::string> ren = { { "neg_feedback", "negative_feedback" }, { "output_vol", "output_volume" }, { "cab_on", "cabinet_on" } };
        const float asked = v;
        const auto rn = ren.find(p.name); if (!superClamp(rn != ren.end() ? rn->second : std::string(p.name), v)) { refuse("locked by the SUPER preset (UNLOCK in TONE PRESETS frees it)."); return; }   // a SUPER: locked, or held in its range
        if (v != asked) refuse("held in the SUPER preset's range."); }
    std::lock_guard<std::mutex> lk(m_uiMutex);
    {   const int sec = secOfKey(p.name);
        if (sec >= 0 && m_sec[sec] < 0.5f) { m_secStash[p.name] = std::clamp(v, p.lo, p.hi); refuse(std::string("its section lever ") + secKey(sec) + " is OFF. Kept; heard when the lever is ON."); return; }   // a greyed knob: remembered for when its lever is ON again
        if (std::strncmp(p.name, "sec_", 4) == 0 && p.ptr) { *p.ptr = v >= 0.5f ? 1.0f : 0.0f; applySecLevers(); return; } }
    if (p.ptr == &preampStages) {   // (2026-12-11) STAGES is a switch between circuits: the amp dips for 5 ms, the stages change at the bottom, it comes back
        const float w = std::round(std::clamp(v, p.lo, p.hi)); if (w != preampStages) m_stagesWant.store(w, std::memory_order_release);
        return; }                    // (a sudden change of the number of gain stages mid-note was a click 16 dB over the music)
    if (p.iptr) *p.iptr = (int)std::lround(std::clamp(v, p.lo, p.hi));
    else if (p.ptr) *p.ptr = std::clamp(v, p.lo, p.hi);
    m_uiDirty.store(true, std::memory_order_release);
    
}

void AmpEffect::destroyRaylibScreen() { m_ui.close(); }

// Under FREEZE these still move: the pedals' on/off and the tuner (tuning is not a sound setting).
bool AmpEffect::freezeExempt(const char* name) {
    const std::string n = name ? name : "";
    return n.rfind("tuner", 0) == 0 || (n.size() > 7 && n.compare(n.size() - 7, 7, "_bypass") == 0);
}

// Classic: plain sliders in the default ImGui window.
void AmpEffect::drawCustomUI() {
    maintain();   // the classic panel is a UI thread too: pedals switched on get made here as well
    ImGui::TextUnformatted(voicingSummary().c_str());
    ImGui::Separator();
    // presets
    if (ImGui::CollapsingHeader("Presets (stored on this computer)", ImGuiTreeNodeFlags_DefaultOpen)) {
        static char name[48] = "";
        ImGui::SetNextItemWidth(220); ImGui::InputText("##pname", name, sizeof name);
        ImGui::SameLine();
        std::string msg;
        if (ImGui::Button("Store current settings")) { storePreset(name, msg); m_presetStatus = msg; }
        const auto names = presetNames();
        for (size_t k = 0; k < names.size(); ++k) {
            ImGui::PushID((int)k);
            ImGui::TextUnformatted(names[k].c_str()); ImGui::SameLine(260);
            if (ImGui::SmallButton("Load")) { loadPreset(names[k], msg); m_presetStatus = msg; }
            ImGui::SameLine();
            if (ImGui::SmallButton("Delete")) { deletePreset(names[k], msg); m_presetStatus = msg; }
            ImGui::PopID();
        }
        if (!m_presetStatus.empty()) ImGui::TextDisabled("%s", m_presetStatus.c_str());
        ImGui::TextDisabled("%s", presetDir().c_str());
    }
    // the signal chain: what feeds what, and moving a pedal
    if (ImGui::CollapsingHeader("Signal chain (in to out)")) {
        const auto order = chainOrder();
        for (int k = 0; k < kSlots; ++k) {
            ImGui::PushID(1000 + k);
            ImGui::Text("%2d  %s", k + 1, slotKey(order[(size_t)k]));
            ImGui::SameLine(160);
            if (k > 0 && ImGui::SmallButton("up")) moveSlot(k, k - 1);
            ImGui::SameLine(200);
            if (k + 1 < kSlots && ImGui::SmallButton("down")) moveSlot(k, k + 1);
            ImGui::PopID();
        }
    }
    // the knobs, a section per part of the rig; ids are the parameter names, so equal labels never collide
    const char* groups[] = { "PREAMP", "TONE STACK", "POWER AMP", "PEDALS", "EFFECTS", "CABINET", "MORE" };
    for (const char* grp : groups) {
        if (!ImGui::CollapsingHeader(grp)) continue;
        std::string pedal;
        for (const UIParam& p : uiParams()) {
            const AmpUiMeta* m = ampMeta(p.name);
            if (std::strcmp(m ? m->group : "MORE", grp) != 0) continue;
            const std::string n = p.name;
            const std::string prefix = n.substr(0, n.find('_'));
            if ((std::strcmp(grp, "PEDALS") == 0 || std::strcmp(grp, "EFFECTS") == 0) && prefix != pedal) { pedal = prefix; ImGui::SeparatorText(prefix.c_str()); }
            ImGui::PushID(p.name);
            float v = uiValueOf(p);
            bool moved;
            if (p.iptr || n.find("_bypass") != std::string::npos || n == "cab_on") {
                if (p.hi - p.lo <= 1.0f && !p.iptr) { bool on = v > 0.5f; moved = ImGui::Checkbox(m ? m->label : p.name, &on); v = on ? 1.0f : 0.0f; }
                else { int iv = (int)std::lround(v); moved = ImGui::SliderInt(m ? m->label : p.name, &iv, (int)p.lo, (int)p.hi); v = (float)iv; }
            } else moved = ImGui::SliderFloat(m ? m->label : p.name, &v, p.lo, p.hi);
            ImGui::PopID();
            if (!moved) continue;
            std::lock_guard<std::mutex> lk(m_uiMutex);
            if (p.iptr) *p.iptr = (int)std::lround(v); else if (p.ptr) *p.ptr = v;
            m_uiDirty.store(true, std::memory_order_release);
        }
    }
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
    { const int pt = std::clamp((int)std::lround(preTube), 0, 3); if (m_tc && m_tc->type != pt) m_tc = &TriodeCurve::forPoint(triBp, triRp, triRk, pt); }   // PRE TUBE turned live (built once per type)
    {   // AMP MODEL / STACK MODEL turned on the panel: the strings follow the selectors
        static const char* const am[6] = { "clean", "crunch", "lead", "hi_gain", "bass", "acoustic" }; static const char* const tm[10] = { "american", "british", "modern", "twin", "vox", "princeton", "deluxe", "hk20", "jet50", "mark" };
        model = am[std::clamp(ampModelIdx, 0, 5)]; toneModel = tm[std::clamp(toneModelIdx, 0, 9)];
    }
    m_ptPot = -1.0f;   // the GAIN pot's tone: its coefficients again at the (new) core rate
    const double f = coreFs;   // the nonlinear core runs oversampled
    // The STAGES knob is live: its make-up gain must follow it (it used to be
    // set once in applyModel(), so turning stages up from the screen stacked
    // gain with the 1-stage make-up).
    preampStages = std::clamp(std::round(preampStages), 1.0f, 5.0f);
    stageMakeup  = 1.0f / max(1.0f, std::pow(1.18f, preampStages) * 0.6f) + 0.7f;
    // 35Hz: was 18Hz, which barely does anything (nearly DC-only) and was never
    // actually applied in process() anyway — see the dcBlock.process() call
    // added there. 35Hz sits safely below even drop-C's ~65Hz fundamental while
    // still cutting mains-hum-range rumble and handling/cable noise before it
    // ever reaches the gate or the drive stage.
    dcBlock.setCoefs(Biquad::highpass(sr, 35.0, 0.707));
    // Bright cap = treble bleed across the gain pot: strongest at LOW gain and
    // fading out as gain rises (the pot's resistance stops shunting it). It
    // used to grow with gain (3 + 1.5*drive dB -> +18 dB of 2 kHz shelf at full
    // gain, right before the clipping stages): that was the fizz.
    brightCap.setCoefs(Biquad::highShelf(f, 2000.0, 6.0 * (1.0 - std::clamp((inputGain - 0.1) / 9.9, 0.0, 1.0)), 0.8));

    // The coupling capacitors between gain stages. Only the FIRST sits at the TIGHT frequency (a metal player's tight low end: the Tube-Screamer-in-front trick);
    // the rest follow it at 90 % (never under 35 Hz, 25 Hz for the bass voicing). They used to be 110 Hz EACH: a 4th-order high-pass over four stages that took the
    // low E (82 Hz) down by 30 dB (no body). At 35 Hz each the stages hold their saturation for 100 ms after the note stops (no tightness): 90 % of TIGHT is both.
    {
        const double tight = 30.0 * std::pow(10.0, std::clamp((double)(tightUse < 0.0f ? tightKnob : tightUse), 0.0, 10.0) / 10.0), rest = stageHp > 0.0f ? (double)std::max(10.0f, stageHp) : (model == "bass") ? 25.0 : 35.0;   // (2026-12-16) STAGE LOW CUT: the floor itself (two fits took the BASS model for its 25 Hz)
        const double later = std::max(rest, 0.9 * tight);   // the later stages follow the first at 90 % (measured: the chug stops dead 20 dB down in 100 ms instead of ringing on at full level)
        for (size_t k = 0; k < interStageHP.size(); ++k) interStageHP[k].setCoefs(Biquad::highpass(f, k == 0 ? tight : later, 0.707));
    }

    double bassHz = 110, midHz = midFreqHz, trebHz = 2600;
    if (toneModel == "british") { bassHz = 130; trebHz = 3000; }
    else if (toneModel == "modern") { bassHz = 100; trebHz = 3500; }
    m_fmvOn = toneStackMode < 0.5f;
    if (m_fmvOn) {   // the interacting network: the amp the TONE MODEL names, the three pots, one filter
        const int mi = toneModel == "british" ? 4 : toneModel == "modern" ? 2 : toneModel == "twin" ? 1 : toneModel == "vox" ? 3 : toneModel == "princeton" ? 5 : toneModel == "deluxe" ? 6
                     : toneModel == "hk20" ? 7 : toneModel == "jet50" ? 8 : toneModel == "mark" ? 9 : 0;
        static const int uiToFmv[10] = { 0, 4, 2, 1, 3, 5, 6, 7, 8, 9 };   // STACK TO counts in the selector's order (as CIRCUIT does)
        const int mi2 = uiToFmv[std::clamp((int)std::lround(stackTo), 0, 9)]; const double mo = std::clamp((double)stackMorph, 0.0, 1.0);
        bool sc = m_fmv.model2 != mi2 || m_fmv.morph != mo; m_fmv.model2 = mi2; m_fmv.morph = mo; for (int i = 0; i < 4; ++i) sc |= m_fmv.scale[i] != (double)stackScale[i];
        if (sc) for (int i = 0; i < 4; ++i) m_fmv.scale[i] = stackScale[i];
        if (sc || m_fmv.model != mi || m_fmv.gainFix == 1.0 || std::fabs(m_fmv.nb[0]) < 1e-30) { if (m_fmv.morph > 0.0) m_fmv.setModelMorphed(mi, f); else m_fmv.setModel(mi, f); }
        // The Vox Top Boost's bass and treble are 1 M audio-taper (log) pots: the first half of the turn is ~10 % of the track (A taper).
        // Linear, the BASS knob did almost nothing over most of its turn (the AC30 range fit, 2026-11-28).
        const auto audioTaper = [](double u) { u = std::clamp(u, 0.0, 1.0); return (std::pow(10.0, 2.0 * u) - 1.0) / 99.0; };
        const bool vox = mi == 3;
        const double l = std::clamp(bass / 10.0, 0.0, 1.0), t = std::clamp(treble / 10.0, 0.0, 1.0);
        // BASS TAPER (0..1): the other stacks' BASS pot from linear (0: as every preset was fitted) to the audio taper real Fender and Marshall
        // bass pots have (1: the knob's work spread over its whole turn; linear did it all in the first quarter). Between: the two blended.
        const double lb = vox || bassTaper >= 1.0f ? audioTaper(l) : bassTaper <= 0.0f ? l : l + (double)bassTaper * (audioTaper(l) - l);
        // TREB TAPER (0..1, 2026-12-16): the same for the TREBLE pot (real Fender / Marshall / Mesa treble pots are audio taper; at 0 exactly t, as before)
        const double tt = vox || trebTaper >= 1.0f ? audioTaper(t) : trebTaper <= 0.0f ? t : t + (double)trebTaper * (audioTaper(t) - t);
        m_fmv.design(f, lb, mi == 6 ? 1.0 : std::clamp(mid / 10.0, 0.0, 1.0), tt);   // the Deluxe: no MIDDLE pot (fixed, full)
    }
    bassFilt.setCoefs(Biquad::lowShelf (f, bassHz, (bass   - 5.0f) * 1.8, 0.9));
    midFilt.setCoefs(Biquad::peaking  (f, midHz,  (mid    - 5.0f) * 1.8, 0.7));
    trebleFilt.setCoefs(Biquad::highShelf(f, trebHz, (treble - 5.0f) * 1.8, 0.9));
    scoopFilt.setCoefs(Biquad::peaking  (f, 650.0,  -(scoop) * 1.4, 0.9));

    float nfb = 0.5f + (1.0f - negFeedback);
    presenceFilt.setCoefs(Biquad::highShelf(f, 3500.0, (presence  - 5.0f) * 1.2 * nfb, 0.8));
    resonanceFilt.setCoefs(Biquad::lowShelf (f,  100.0, (resonance - 5.0f) * 1.2 * nfb, 0.8));

    cutFilt.setCoefs(Biquad::lowShelf(f, 1200.0, -2.4f * cut, 0.8));


    buildCab();   // the cabinet and the microphones (CabMic.h), at the base rate (after downsampling)

    {   // the physical power amp: its knobs, and the load the chosen cabinet's speaker puts on it
        m_paStep = std::getenv("LEPP_PA_STEP") ? std::max(1, std::atoi(std::getenv("LEPP_PA_STEP"))) : 1;   // the power amp runs at the full core rate: capped at 192 kHz its distortion folded back (tones 42 dB under the note, measured)
        m_classA = (powerMode == 2);   // POWER MODE A: set here too (the per-block copy came after this build: class A never reached the power amp)
        power::Params pp; pp.fs = f / m_paStep; pp.tube = tubeTypeF; pp.bias = bias; pp.classA = std::clamp(powerModeF - 1.0f, 0.0f, 1.0f); pp.cathode = std::clamp(powerModeF, 0.0f, 1.0f); pp.triode = triode; pp.smallTri = smallTri; pp.se = pwrSe; pp.variac = variac; pp.sag = sagAmount; pp.v2 = voiceV2; pp.bplusMs = bplusMs;
        pp.rectifier = rectifierF; pp.biasX = biasX; pp.ripple = ripple; pp.mainsHz = mains ? 50.0f : 60.0f; pp.piBalance = piBalance; pp.xfmrDrive = xfmrDrive; pp.xfmrHyst = xfmrHyst;
        pp.xfmrLowHz = xfmrLowHz; pp.xfmrHighHz = xfmrHighHz; pp.nfb = negFeedback; pp.presence = presence; pp.depth = resonance;
        pp.xfmrQ = xfmrQ == 0.6f ? 0.6 : (double)xfmrQ;   // the default exactly as before (0.6f is not 0.6): older presets stay bit-identical
        pp.piHz = (double)piHz; pp.presHz = (double)presHz;
        pp.spkFs = cabRes() * loadFc;
        if (loadQ != 0.0f) pp.spkQ = 1.3f * std::pow(4.0f, loadQ);   // LOAD Q (2026-12-16): Q = 1.3 x 4^v, continuous through 0; at exactly 0 the Params default (1.3) stays, untouched
        {   // SPKR LOAD 0..1: how much of the speaker's impedance curve loads the stage (1 = all of it, as before; 0 = a resistor: off; between, smooth)
            const float ld = std::clamp(spkLoad, 0.0f, 1.0f); pp.load = ld > 0.0f;
            pp.spkPeak = ld >= 1.0f ? 1.0f + 4.5f * spkImpScale : 1.0f + 4.5f * spkImpScale * ld; pp.spkTop = ld >= 1.0f ? 1.0f + 2.2f * spkImpScale : 1.0f + 2.2f * spkImpScale * ld; }
        {   // the stage's own output impedance: the small pentodes (6V6, EL84) lower; a fractional type blends; TRIODE wiring far lower (a triode's low plate resistance)
            const auto zoOf = [](int t) { return (t == 3 || t == 4) ? 4.0f : 6.0f; }; const int ti = std::min((int)tubeTypeF, 3); const float tf = tubeTypeF - (float)ti;
            float zo = tf <= 0.0f ? zoOf(ti) : zoOf(ti) + tf * (zoOf(ti + 1) - zoOf(ti));
            if (triode > 0.0f) zo += triode * (1.5f - zo);
            if (smallTri > 0.0f) zo += smallTri * (2.5f - zo);   // SMALL TRIODE: a triode pair through a small transformer (damping factor ~2)
            pp.zo = damping == 1.0f ? zo : zo / damping; }   // DAMPING: x the stage's damping factor (its output impedance / damping)
        pp.hardScale = pwrHard;
        m_pa.design(pp);
        // PRES POST / DEPTH POST: base-rate shelves after the power amp (physical model only); a shelf that turns on starts from a cleared state
        const bool phys = powerModel > 0.5f, pp1 = phys && presPost > 0.0f && presence != 5.0f, rp1 = phys && resPost > 0.0f && resonance != 5.0f;
        if (pp1) m_presPost.setCoefs(Biquad::highShelf(sr, std::min((double)presHz, 0.45 * sr), (presence - 5.0f) / 5.0f * presPost, 0.8));
        if (rp1) m_resPost.setCoefs(Biquad::lowShelf(sr, std::max(40.0, (double)pp.spkFs), (resonance - 5.0f) / 5.0f * resPost, 0.8));
        if (pp1 && !m_ppOn) m_presPost.reset(); if (rp1 && !m_rpOn) m_resPost.reset();
        m_ppOn = pp1; m_rpOn = rp1;
    }
    // the preamp: grid conduction (BLOOM) charges each coupling cap in ~1 ms; it drains through the grid leak at the coupling
    // high-pass's own corner (the same RC). The Miller low-pass (~100 pF behind a 68k stopper and the plate before it: ~14 kHz).
    m_gridKc = bloom * (float)(1.0 - std::exp(-1.0 / (f * 0.0012)));
    {
        const double tight = 30.0 * std::pow(10.0, std::clamp((double)(tightUse < 0.0f ? tightKnob : tightUse), 0.0, 10.0) / 10.0), rest = (model == "bass") ? 25.0 : 35.0, later = std::max(rest, 0.9 * tight);
        // the charge a grid conduction leaves on a coupling cap drains through the GRID LEAK: tau = R_leak x C_coupling (1 M x 22 nF ~ 22 ms).
        // That is its own time, not TIGHT's corner (TIGHT is the stages' low cut: the cathode bypass). Tied to TIGHT, at 270 Hz it drained in
        // 0.6 ms: no bias shift survived a hit, the clipped tail of a palm mute filled the gap to the next one (the "chug" was gone).
        (void)later; for (size_t k = 0; k < m_gridKd.size(); ++k) m_gridKd[k] = (float)(1.0 - std::exp(-1.0 / (0.022 * f)));
    }
    m_millerA = (float)(1.0 - std::exp(-2.0 * 3.14159265358979 * std::min(14000.0, 0.45 * f) / f));
    if (stageVoice > 0.5f) {   // the voiced preamp: its own plate low-pass, the two shelves at each grid, each stage's curve at rest
        m_millerA = (float)(1.0 - std::exp(-2.0 * 3.14159265358979 * std::min((double)millerHz, 0.45 * f) / f));
        // a first-order shelf by the bilinear transform, warped so its centre lands where it is asked: H(s) = k (s + wz) / (s + wp)
        const auto shelf = [&](double fc, double db, bool high) {
            const double G = std::pow(10.0, db / 20.0), sg = std::sqrt(G), wc = 2.0 * 3.14159265358979 * std::min(fc, 0.45 * f);
            const double c = wc / std::tan(wc / (2.0 * f));
            const double wz = high ? wc / sg : wc * sg, wp = high ? wc * sg : wc / sg, k = high ? G : 1.0;   // high: 1 below, G above; low: G below, 1 above
            Sec1 q; q.b0 = (float)(k * (c + wz) / (c + wp)); q.b1 = (float)(k * (wz - c) / (c + wp)); q.a1 = (float)((wp - c) / (c + wp)); return q; };
        const bool cOn = cathDb < -0.01f, bOn = std::fabs(bleedDb) > 0.01f;
        if (cOn && !m_vCathOn) m_vZc.fill(0.0f);
        if (bOn && !m_vBleedOn) m_vZb.fill(0.0f);
        m_vCathOn = cOn; m_vBleedOn = bOn; m_vCath = shelf(cathHz, cathDb, false); m_vBleed = shelf(bleedHz, bleedDb, true);
        const TriodeCurve& tc = tcurve();
        for (int s = 0; s < 5; ++s) m_vTb[(size_t)s] = tubeModel < 0.5f ? (float)tc.at(stageBias(s)) : AmpShape::fastTanh(stageBias(s));
    } else { m_vCathOn = m_vBleedOn = false; }
    m_millerAs.fill(m_millerA);
    if (lastMillerHz > 0.0f) {   // LAST MILLER: the plate low-pass of a stage that drives no triode grid (the cathode follower, or after the
        // tone stack the master and the phase inverter, whose own corner is PI Hz); at or above 0.45 x the core rate: none
        const int l = std::clamp((int)preampStages - 1, 0, 4), post = stackAfter();
        const float a = (double)lastMillerHz >= 0.45 * f ? 1.0f : (float)(1.0 - std::exp(-2.0 * 3.14159265358979 * (double)lastMillerHz / f));
        m_millerAs[(size_t)l] = a; if (post > 0) m_millerAs[(size_t)(l - post)] = a;   // the stage in front of the cathode follower and the stack
    }
    m_clarPre.setCoefs(Biquad::peaking(sr, 420.0, -7.0 * clarity, 0.8));
    m_clarPost.setCoefs(Biquad::peaking(sr, 420.0, 4.5 * clarity, 0.8));
    { const double mh = mains ? 50.0 : 60.0, tp = 2.0 * 3.14159265358979;
      m_humW = (float)(tp * mh / sr); m_buzzW = (float)(2.0 * mh / sr);   // HUM at the mains, BUZZ at twice it (full-wave rectified)
      // HUM and HISS are levels at the first grid, in dB along the knob: -170 dB (0+) .. -130 dB (1). At GAIN 8 (guitar ~ -11 dBFS rms) HISS 0.5 is ~ -54 dBFS, 1 ~ -34; at GAIN 2 near silent
      // (the gain stages amplify them like a real amp's first tube); a flat 0..1 scale put them past the preamp's clipping by 0.3.
      m_humG = hum > 0.0f ? (float)std::pow(10.0, (-170.0 + 40.0 * hum) / 20.0) * 1.414f : 0.0f; m_hissG = hiss > 0.0f ? (float)std::pow(10.0, (-170.0 + 40.0 * hiss) / 20.0) : 0.0f;
      m_brA = (float)std::exp(-tp * 40.0 / sr); m_flA = (float)(1.0 - std::exp(-tp * 7000.0 / sr)); }
    m_trimG = std::pow(10.0f, inputTrim / 20.0f); if (m_trimNow < 0.0f) m_trimNow = m_trimG;
    { const double a = 1.0 - std::exp(-1.0 / (0.0015 * sr)), b = 1.0 - std::exp(-1.0 / (0.045 * sr)); m_pickAF = (float)a; m_pickAS = (float)b; }

    buildFlags();
    // NOTE: we deliberately do NOT reset() here — a knob tweak must not wipe the
    // reverb/delay tails or click the filters. New biquad coefficients settle on
    // the existing state (standard for live tweaks). reset() is init/engine-swap only.
}

// The fitted speaker voicings: speakers/spk1.txt .. spk6.txt beside the amp's module (written by `amp_bench fitspeaker`). Read once.
void AmpEffect::loadFittedVoicings() {
    static bool done = false; if (done) return; done = true;
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&AmpEffect::loadFittedVoicings, &self);
    char path[MAX_PATH] = {}; GetModuleFileNameA(self, path, MAX_PATH);
    const std::filesystem::path dir = std::filesystem::path(path).parent_path() / "speakers";
    int ns = 0; cabmic::speakerTable(ns);
    for (int i = 0; i < ns; ++i) {
        std::ifstream f(dir / ("spk" + std::to_string(i + 1) + ".txt")); if (!f) continue;
        const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        cabmic::FittedVoicing v; if (cabmic::parseVoicing(text, v)) { cabmic::fittedTable()[i] = v; diagLog("AMP", ("fitted speaker voicing loaded: spk" + std::to_string(i + 1)).c_str()); }
    }
    // the microphones: mics/mic1.txt (dynamic) .. mic4.txt (condenser)
    const std::filesystem::path mdir = std::filesystem::path(path).parent_path() / "mics";
    for (int i = 0; i < 4; ++i) {
        std::ifstream f(mdir / ("mic" + std::to_string(i + 1) + ".txt")); if (!f) continue;
        const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        cabmic::FittedMic m; if (cabmic::parseMic(text, m)) { cabmic::fittedMicTable()[i] = m; diagLog("AMP", ("fitted microphone loaded: mic" + std::to_string(i + 1)).c_str()); }
    }
}

float AmpEffect::cabRes() const {   // the speaker's resonance in its box: a closed box raises it ~10 %, an open back lowers it a little
    int ne, ns; const cabmic::Enclosure* E = cabmic::enclosureTable(ne); const cabmic::SpeakerSpec* S = cabmic::speakerTable(ns);
    const cabmic::Enclosure& enc = E[std::clamp(cabEnc, 0, ne - 1)];
    const cabmic::SpeakerSpec& spk = S[std::clamp(cabSpeaker > 0 ? cabSpeaker - 1 : enc.speaker, 0, ns - 1)];
    const int si = std::clamp(cabSpeaker > 0 ? cabSpeaker - 1 : enc.speaker, 0, ns - 1);
    const cabmic::FittedVoicing& fv = cabmic::fittedTable()[si];   // the fitted voicing, when there is one: the amp and the cabinet always agree
    // the IMPEDANCE peak is the cone's electrical resonance (the datasheet's Fs), not the acoustic shape the fit found (a measured
    // response's low end includes the test baffle): the fitted file names it as "zfs"; without that, the table's estimate
    return (float)((fv.valid && fv.zfs > 0.0 ? fv.zfs : spk.fs) * (enc.open ? 0.95 : 1.1));
}

void AmpEffect::buildCab() {
    cabmic::CabMic::Params p;
    p.enclosure = cabEnc; p.speaker = cabSpeaker; p.micType = micType; p.micPos = micPos; p.micDistCm = micDist; p.micAngle = micAngle;
    p.mic2Mode = mic2Mode; p.mic2Type = mic2Type; p.mic2DistCm = mic2Dist; p.mic2Angle = mic2Angle; p.mic2Level = mic2Level;
    p.room = roomAmount; p.roomRef = roomRef; p.width = width; p.lowCut = lowCut; p.highCut = highCut;
    p.mic1Flip = mic1Flip > 0.5f; p.mic2Flip = mic2Flip > 0.5f; p.align = micAlign > 0.5f ? 1 : 0; p.mic2DelayMs = mic2DelayMs;
    p.pan1 = pan1; p.pan2 = pan2; p.spkComp = spkComp; p.lowShift = lowShift; p.highShift = highShift; p.air = airAmt; p.roomSize = roomSize;
    p.spkDrive = spkDrive; p.thump = thump; p.boxRes = boxRes; p.panel = panel;
    m_cab.design(p);
    if (m_cabUp > 1) m_cabHi[m_cabUp == 4 ? 1 : 0].design(p);   // the one running at 2x / 4x (the other is designed when it is switched to)
}
// the cabinet's rate: the player's Hz -> the smallest power-of-two multiple of the host rate at or above it (1, 2, 4)
int AmpEffect::cabUpFor(int hz) const {
    if (hz <= 0 || hz <= sr * 1.001) return 1;
    return hz <= sr * 2.001 ? 2 : 4;
}
void AmpEffect::cabModel(float* buf, size_t n) {
    const int want = m_cabUpWant.load(std::memory_order_acquire);
    if (want != m_cabUp) {   // switched: the new path starts clean (its converters and its rings), designed for the knobs as they are
        m_cabUp = want; if (want > 1) { const int k = want == 4 ? 1 : 0; m_cabHi[k].reset(); m_cabConv[k]->reset(); } buildCab();
    }
    if (m_cabUp == 1 || n * 2 * (size_t)m_cabUp > m_cabWork.size()) { m_cab.process(buf, n); return; }
    const int k = m_cabUp == 4 ? 1 : 0;
    m_cabConv[k]->upBlock(buf, n, m_cabWork.data()); m_cabHi[k].process(m_cabWork.data(), n * (size_t)m_cabUp); m_cabConv[k]->downBlock(m_cabWork.data(), n, buf);
}

void AmpEffect::buildFlags() {
    // Bands at exactly 0 dB are the identity: skip them (bit-identical, saves
    // up to ~30% of the amp at default settings). A band that turns back on
    // starts from a cleared state.
    auto setOn = [&](int bit, bool on, Biquad& q) {
        const bool was = (m_eqOn >> bit) & 1u;
        if (on && !was) q.reset();
        m_eqOn = on ? (m_eqOn | (1u << bit)) : (m_eqOn & ~(1u << bit));
    };
    setOn(0, !m_fmvOn && bass != 5.0f, bassFilt);  setOn(1, !m_fmvOn && mid != 5.0f, midFilt);
    setOn(2, scoop != 0.0f, scoopFilt); setOn(3, !m_fmvOn && treble != 5.0f, trebleFilt);
    setOn(4, cut != 0.0f, cutFilt);
    { const bool p = presence != 5.0f, r = resonance != 5.0f;
      if (p && !m_presOn) presenceFilt.reset(); if (r && !m_resOn) resonanceFilt.reset();
      m_presOn = p; m_resOn = r; }
}

// every tube stage at rest on its bias: starting anywhere else made a thump (a preset that moved the BIAS: up to -2 dBFS, echoed by delay/reverb)
void AmpEffect::restTubes() {
    for (auto& a : m_stageAdaa) a.resetAt(preampBias);
    { const auto& tt = TriodeCurve::tanhCurve(); for (auto& a : m_softAdaa2) a.resetAt(tt, preampBias); }
    { const auto& tc = tcurve(); for (auto& a : m_tubeAdaa) a.resetAt(tc, preampBias); }
    if (stageVoice > 0.5f) {   // the voiced preamp: the last stage rests at its own bias
        const int l = std::clamp((int)preampStages - 1, 0, 4);
        m_stageAdaa[(size_t)l].resetAt(stageBias(l)); m_softAdaa2[(size_t)l].resetAt(TriodeCurve::tanhCurve(), stageBias(l)); m_tubeAdaa[(size_t)l].resetAt(tcurve(), stageBias(l)); }
    m_tubeD = -1.0f;   // the resting level is computed again
}
void AmpEffect::reset() {
    m_ptPot = -1.0f; m_ptZb = 0.0f; m_ptZl = 0.0f;
    dcBlock.reset(); brightCap.reset();
    for (auto& q : interStageHP) q.reset();
    bassFilt.reset(); midFilt.reset(); scoopFilt.reset(); trebleFilt.reset();
    presenceFilt.reset(); resonanceFilt.reset();
    m_cab.reset(); buildCab();
    cutFilt.reset(); m_fmv.reset(); gateGain = 1.0f; gateOpen = true; gateHold = 0;
    sagEnv = 0.f; gateEnv = 0.f;
    os.reset();
    m_pa.reset(); m_paAcc = m_paHold = 0.0f; m_paCnt = 0; m_gridV.fill(0.0f); m_millerZ.fill(0.0f); m_clarPre.reset(); m_clarPost.reset(); m_pickF = m_pickS = 0.0f;
    m_vZc.fill(0.0f); m_vZb.fill(0.0f); m_presPost.reset(); m_resPost.reset();
    m_rng = 0x9E3779B9u; m_pk[0] = m_pk[1] = m_pk[2] = 0.0f; m_brown = m_wPrev = m_pinkPrev = m_buzzPh = m_flLp = 0.0f; m_humPh = 0.0f;
    restTubes(); m_restPending = true;   // (and again before the first block: the amp model may still move the BIAS)
    for (PedalSlot& ps : m_ped) if (ps.inst) ps.fn->reset(ps.inst);
}

// ── Nonlinear core (runs at coreFs, wrapped in 2× oversampling) ───────────────
// The amp's input gate, at the base rate: it is a volume envelope, so running it
// eight times per sample inside the oversampler bought nothing.
// THE NOISE GATE. The knob is a threshold in dB: -78 dB + 58 dB x knob (0 = off; 0.2 = -66 dB, a quiet interface's hiss; 0.5 = -49 dB; 1 = -20 dB). The old
// knob was a LINEAR amplitude, so the first 5 % of its travel went from nothing to cutting a note's sustain at -26 dB. The detector is a peak follower that
// rises at once and falls over 10 ms; the gate is a state machine with hysteresis (it opens above the threshold and closes only below half of it, 6 dB lower)
// and a 40 ms hold, so a note decaying through the threshold does not chatter; the gain then glides open in 0.5 ms and closed over GATE REL, to -70 dB.
float AmpEffect::gateBase(float x) {
    if (gateThreshold <= 0.0f) { gateGain = 1.0f; return x; }
    // (2026-12-14) v2: -90 .. -36 dB (the top of the old range, -20 dB, chopped the notes themselves: the knob's last third was 'off' then 'cuts playing')
    const float thr = voiceV2 > 0.5f ? std::pow(10.0f, (-90.0f + 54.0f * gateThreshold) * 0.05f) : std::pow(10.0f, (-78.0f + 58.0f * gateThreshold) * 0.05f);
    const float lvl = std::fabs(x);
    gateEnv = lvl > gateEnv ? lvl : gateEnv + m_gateDec * (lvl - gateEnv);
    if (gateEnv > thr) { gateOpen = true; gateHold = m_gateHoldN; }
    else if (gateEnv < 0.5f * thr) { if (gateHold > 0) --gateHold; else gateOpen = false; }
    else if (gateHold > 0) --gateHold;
    // the gain moves straight in dB (a constant multiplier per sample): open at 120 dB per millisecond, closed at 60 dB per GATE REL, down to -120 dB (silence:
    // with 80 dB of gain behind it a -70 dB floor still let the hiss through at -38 dBFS)
    gateGain = gateOpen ? std::min(1.0f, gateGain * m_gateOpenMul) : std::max(1e-6f, gateGain * m_gateRel);
    return x * gateGain;
}

static constexpr float kCleanGain = 4.5f;   // +13 dB: what a clean one-stage preamp at its low drive gives (measured on the crunch voicing at drive 1)
float AmpEffect::preamp(float x) {
    // Full bypass — raw signal, no drive/waveshaping/gate. Diagnostic tool as
    // much as a feature: toggle this off to check whether noise/hiss is being
    // generated (or amplified) by the preamp stage specifically.
    if (preampBypass < 0.5f) { const float q = x * kCleanGain; return q / std::sqrt(1.0f + (q * q) * (1.0f / (cleanHead * cleanHead))); }

    // The noise gate runs before this, at the base rate (gateBase): a hard gate with hysteresis, hold and release, down to -120 dB.
    const float gated = x;   // the gate ran already, at the base rate (gateBase)

    const float drive = sDrive.value();
    if (stageVoice > 0.5f) {   // the voiced preamp (with STACK POS, its last stages after the tone stack: powerAndStack then skips the stack)
        float v = gated; const int post = stackAfter();
        if (post == 0) { voicedStages(&v, 1, drive * 0.1f); return cathodeFollower(v); }
        const int st = std::clamp((int)preampStages, 1, 5);
        voicedStages(&v, 1, drive * 0.1f, 0, st - post); v = toneStack(cathodeFollower(v)); voicedStages(&v, 1, drive * 0.1f, st - post, st);
        return v;
    }
    float y = gated * drive;
    if (brightBypass > 0.0f) y = brightMix(y);
    const int stages = (int)preampStages;
    if (stages > 0) {
        // Every stage shares drive and bias: compute their constant parts once
        // per sample, not once per stage (tanh(bias) is a per-block constant).
        const float d = std::max(0.001f, 1.0f + drive * 0.6f);
        if (tubeModel < 0.5f) {   // the triode stage
            const TriodeCurve& tc = tcurve();
            if (d != m_tubeD || preampBias != m_tubeBiasKey) { m_tubeD = d; m_tubeBiasKey = preampBias; m_tubeBias = (float)tc.at(preampBias); m_tubeNorm = (float)tc.at((double)d + preampBias) - m_tubeBias; }
            const float inv = std::fabs(m_tubeNorm) > 1e-6f ? 1.0f / m_tubeNorm : 1.0f;
            for (int s = 0; s < stages; ++s) { const double q = m_tubeAdaa[(size_t)s](tc, (double)gridIn(s, y * d + preampBias)); y = interStageHP[(size_t)s].process(miller(s, ((float)q - m_tubeBias) * inv * stageMakeup)); }
            return cathodeFollower(y);
        }
        if (d != m_normD) { m_normD = d; m_norm = AmpShape::fastTanh(d + preampBias) - m_tanhBias; }   // cached per drive value
        const float norm = m_norm;
        for (int s = 0; s < stages; ++s) {
            // softClipK with the tanh replaced by its ADAA form (same curve, far fewer aliases).
            const float u = gridIn(s, y * d + preampBias);
            const float t = (!m_adaa ? AmpShape::fastTanh(u) : m_aaOrder == 2 ? (float)m_softAdaa2[(size_t)s](TriodeCurve::tanhCurve(), (double)u) : m_stageAdaa[(size_t)s](u)) - m_tanhBias;
            y = miller(s, ((std::fabs(norm) > 1e-6f) ? t / norm : t) * stageMakeup);
            y = interStageHP[(size_t)s].process(y);
        }
    }
    return cathodeFollower(y);
}

// The core over all the high-rate samples of one base sample: each preamp stage
// takes all of them before the next stage does, so the stage's logCosh runs as
// one AVX batch. Every filter and every ADAA state still sees its samples in the
// same order as the per-sample version, so the sound is the same.
void AmpEffect::coreBlock(float* v, int n) {
    if (preampBypass < 0.5f) {   // PREAMP off: a CLEAN preamp, not the bare guitar (that was 21 dB quieter and thin: the amp was "lost")
        for (int i = 0; i < n; ++i) { const float q = v[i] * kCleanGain; v[i] = powerAndStack(q / std::sqrt(1.0f + (q * q) * (1.0f / (cleanHead * cleanHead)))); }
        return;
    }
    const float drive = sDrive.value();
    float y[16];
    if (variac != 1.0f) { const float vi = 1.0f / variac; for (int i = 0; i < n; ++i) v[i] *= vi; }   // VARIAC: the preamp's rails follow the mains: its headroom is x variac (the signal / headroom ratio up as it drops)
    const int stages = (int)preampStages, post = stackAfter();   // post: the voiced stages after the tone stack (STACK POS)
    if (stageVoice > 0.5f) {   // the voiced preamp
        std::copy(v, v + n, y);
        if (post == 0) voicedStages(y, n, drive * 0.1f);
        else {
            const int st = std::clamp(stages, 1, 5);
            voicedStages(y, n, drive * 0.1f, 0, st - post);
            for (int i = 0; i < n; ++i) y[i] = toneStack(cathodeFollower(y[i]));
            voicedStages(y, n, drive * 0.1f, st - post, st);
        }
    }
    else for (int i = 0; i < n; ++i) { const float q = v[i] * drive; y[i] = brightBypass > 0.0f ? brightMix(q) : q; }
    if (stages > 0 && stageVoice <= 0.5f) {
        const float d = std::max(0.001f, 1.0f + drive * 0.6f);
        const bool tube = tubeModel < 0.5f; const TriodeCurve& tc = tcurve();
        if (tube) { if (d != m_tubeD || preampBias != m_tubeBiasKey) { m_tubeD = d; m_tubeBiasKey = preampBias; m_tubeBias = (float)tc.at(preampBias); m_tubeNorm = (float)tc.at((double)d + preampBias) - m_tubeBias; } }
        else if (d != m_normD) { m_normD = d; m_norm = AmpShape::fastTanh(d + preampBias) - m_tanhBias; }
        const float norm = tube ? m_tubeNorm : m_norm, inv = std::fabs(norm) > 1e-6f ? 1.0f / norm : 1.0f;
        for (int s = 0; s < stages && tube; ++s) {   // the triode stage: its curve, antiderivative-antialiased
            TubeAdaa& st = m_tubeAdaa[(size_t)s]; Biquad& hp = interStageHP[(size_t)s];
            for (int i = 0; i < n; ++i) { const double q = st(tc, (double)gridIn(s, y[i] * d + preampBias)); y[i] = hp.process(miller(s, ((float)q - m_tubeBias) * inv * stageMakeup)); }
        }
        for (int s = 0; s < stages && !tube; ++s) {
            aa::AdaaTanh& st = m_stageAdaa[(size_t)s];
            Biquad& hp = interStageHP[(size_t)s];
            if (m_adaa) {
                float uf[16], qf[16];
                for (int i = 0; i < n; ++i) uf[i] = gridIn(s, y[i] * d + preampBias);
                if (m_aaOrder == 2) { TubeAdaa& s2 = m_softAdaa2[(size_t)s]; const TriodeCurve& tt = TriodeCurve::tanhCurve(); for (int i = 0; i < n; ++i) qf[i] = (float)s2(tt, (double)uf[i]); }
                else aa::adaaTanhBatch(st, uf, qf, n);   // four per AVX step, one vector division (the same values as before, bit for bit)
                for (int i = 0; i < n; ++i) y[i] = hp.process(miller(s, (qf[i] - m_tanhBias) * inv * stageMakeup));
            } else {
                for (int i = 0; i < n; ++i) y[i] = hp.process(miller(s, (AmpShape::fastTanh(gridIn(s, y[i] * d + preampBias)) - m_tanhBias) * inv * stageMakeup));
            }
        }
    }
    if (variac != 1.0f) for (int i = 0; i < n; ++i) y[i] *= variac;   // (and its swing with them: the level back, the clipping earlier)
    if (powerBypass > 0.5f && powerModel > 0.5f && m_paStep == 1) {   // the physical power amp a block at a time (its filters outside the loop as passes)
        const float drive = (sMaster.value() / 5.0f) / max(voiceV2 > 0.5f ? 0.05f : 0.2f, powerScale) * 2.2f;
        if (post > 0) for (int i = 0; i < n; ++i) v[i] = y[i] * drive;   // the stack ran inside the preamp; its last stage drives the master
        else for (int i = 0; i < n; ++i) v[i] = toneStack(cathodeFollower(y[i])) * drive;
        m_pa.processBlock(v, n);
        for (int i = 0; i < n; ++i) v[i] *= 0.9f / 2.2f;
        return;
    }
    if (post > 0) for (int i = 0; i < n; ++i) v[i] = powerAndStack(y[i]);   // (powerAndStack skips the stack the preamp ran)
    else for (int i = 0; i < n; ++i) v[i] = powerAndStack(cathodeFollower(y[i]));
}

// THE VOICED PREAMP (AmpEffect.h): the guitar times IN GAIN into the first grid; the GAIN pot (with the bright cap across it) after stage
// GAIN POS; at each grid the cathode and bleed shelves, then the stage's curve (ADAA, as the classic stages), its output less its value at
// rest, times the gain into the next grid (turned over when the stages invert), through the plate low-pass and the coupling cap. The
// last stage hands its swing on at the classic make-up level. Every filter and ADAA state sees its samples in order, so a block of n is
// the same as n single samples.
void AmpEffect::voicedStages(float* y, int n, float pot, int s0, int s1) {
    const int stages = std::clamp((int)preampStages, 1, 5), gp = (int)gainPos, post = stackAfter(), sp = stages - post;   // sp: the first stage after the stack
    s1 = std::min(s1, stages);
    const bool tube = tubeModel < 0.5f, bright = brightBypass > 0.0f, shelves = m_vCathOn || m_vBleedOn;
    const TriodeCurve& tc = tcurve();
    const float inv = stageInvert > 0.5f ? -1.0f : 1.0f;
    if (gainSplit > 0.0f) {   // GAIN SPLIT: pot^split before the first grid, pot^(1-split) at GAIN POS (0: skipped, the old path)
        if (pot != m_gsPot || gainSplit != m_gsSplit) { m_gsPot = pot; m_gsSplit = gainSplit; const float p = std::max(pot, 1e-6f); m_gsPre = std::pow(p, gainSplit); m_gsPost = std::pow(p, 1.0f - gainSplit); }
        const float pre = m_gsPre; pot = m_gsPost;
        if (s0 == 0) for (int i = 0; i < n; ++i) y[i] *= pre;
    }
    if (s0 == 0) for (int i = 0; i < n; ++i) y[i] *= inGain;
    for (int s = s0; s < s1; ++s) {
        if (post > 0 && s == sp) { const float pg = postGain > 0.0f ? postGain : stageGain; for (int i = 0; i < n; ++i) y[i] *= pg; }   // the stack into this grid
        if (s == gp) { if (potBrightHz > 0.0f || potLpHz > 0.0f) potTone(y, n, pot, bright); else for (int i = 0; i < n; ++i) { const float q = y[i] * pot; y[i] = bright ? brightMix(q) : q; } }
        if (shelves) {   // the two shelves over the block, each with its coefficients and state in registers (the same sums, in the same order, as vShelf)
            if (m_vCathOn)  { const float b0 = m_vCath.b0, b1 = m_vCath.b1, a1 = m_vCath.a1; float z = m_vZc[(size_t)s];
                              for (int i = 0; i < n; ++i) { const float x = y[i], o = b0 * x + z; z = b1 * x - a1 * o; y[i] = o; } m_vZc[(size_t)s] = z; }
            if (m_vBleedOn) { const float b0 = m_vBleed.b0, b1 = m_vBleed.b1, a1 = m_vBleed.a1; float z = m_vZb[(size_t)s];
                              for (int i = 0; i < n; ++i) { const float x = y[i], o = b0 * x + z; z = b1 * x - a1 * o; y[i] = o; } m_vZb[(size_t)s] = z; }
        }
        const float b = stageBias(s), tb = m_vTb[(size_t)s], g = (s == stages - 1 || (post > 0 && s == sp - 1) ? stageMakeup : stageGain) * inv;   // into the follower: make-up level
        Biquad& hp = interStageHP[(size_t)s];
        if (tube) { TubeAdaa& st = m_tubeAdaa[(size_t)s]; for (int i = 0; i < n; ++i) { const double q = st(tc, (double)gridIn(s, y[i] + b)); y[i] = hp.process(miller(s, ((float)q - tb) * g)); } }
        else if (m_adaa) {
            float uf[16], qf[16];
            for (int i = 0; i < n; ++i) uf[i] = gridIn(s, y[i] + b);
            if (m_aaOrder == 2) { TubeAdaa& s2 = m_softAdaa2[(size_t)s]; const TriodeCurve& tt = TriodeCurve::tanhCurve(); for (int i = 0; i < n; ++i) qf[i] = (float)s2(tt, (double)uf[i]); }
            else aa::adaaTanhBatch(m_stageAdaa[(size_t)s], uf, qf, n);
            for (int i = 0; i < n; ++i) y[i] = hp.process(miller(s, (qf[i] - tb) * g));
        } else for (int i = 0; i < n; ++i) y[i] = hp.process(miller(s, (AmpShape::fastTanh(gridIn(s, y[i] + b)) - tb) * g));
    }
    if (gp >= stages && s1 == stages) { if (potBrightHz > 0.0f || potLpHz > 0.0f) potTone(y, n, pot, bright); else for (int i = 0; i < n; ++i) { const float q = y[i] * pot; y[i] = bright ? brightMix(q) : q; } }   // the pot after the last stage
}

// THE GAIN POT'S OWN TONE (AmpEffect.h): y = a x + (1 - a) highpass(x) (the bright cap across the pot's upper part), then the wiper's low-pass.
// One-pole filters; their coefficients are worked out only when the pot moves.
void AmpEffect::potTone(float* y, int n, float pot, bool bright) {
    const float a = std::clamp(pot, 0.0f, 1.0f);
    if (a != m_ptPot) {
        m_ptPot = a; const double fs = coreFs, ny = 0.45 * fs;
        const double fb = potBrightHz > 0.0f ? std::min(ny, (double)potBrightHz / std::max(1e-3, 1.0 - (double)a)) : 0.0;
        m_ptAb = fb > 0.0 ? (float)(1.0 - std::exp(-2.0 * 3.14159265358979 * fb / fs)) : 0.0f;
        const double r = 4.0 * (double)a * (1.0 - (double)a), fl = potLpHz > 0.0f && r > 1e-4 ? (double)potLpHz / r : 1e12;
        m_ptAl = fl >= ny ? 1.0f : (float)(1.0 - std::exp(-2.0 * 3.14159265358979 * fl / fs));
    }
    const float ab = m_ptAb, al = m_ptAl, b = potBrightHz > 0.0f ? 1.0f - a : 0.0f; float zb = m_ptZb, zl = m_ptZl;
    for (int i = 0; i < n; ++i) {
        const float x = y[i]; zb += ab * (x - zb);
        float q = a * x + b * (x - zb);
        if (bright) q = brightMix(q);
        zl += al * (q - zl); y[i] = zl;
    }
    m_ptZb = zb; m_ptZl = zl;
}

float AmpEffect::toneStack(float x) {
    float y = x;
    const uint32_t on = m_eqOn;
    if (eqBypass > 0.5f && (m_fmvOn || (on & 31u))) {
        double d = x;
        if (m_fmvOn) d = m_fmv.process(d);
        if (on & 1u)  d = bassFilt.processD(d);
        if (on & 2u)  d = midFilt.processD(d);
        if (on & 4u)  d = scoopFilt.processD(d);
        if (on & 8u)  d = trebleFilt.processD(d);
        if (on & 16u) d = cutFilt.processD(d);
        y = (float)d;
    }
    return y;
}

float AmpEffect::powerAndStack(float x) {
    float y = x;
    const uint32_t on = m_eqOn;   // bands at 0 dB are skipped (identity)
    const bool stackDone = preampBypass > 0.5f && stackAfter() > 0;   // STACK POS: the voiced preamp ran the stack between its stages
    if (eqBypass > 0.5f && !stackDone && (m_fmvOn || (on & 31u))) {    // the tone stack stays in double from band to band
        double d = x;
        if (m_fmvOn) d = m_fmv.process(d);
        if (on & 1u)  d = bassFilt.processD(d);
        if (on & 2u)  d = midFilt.processD(d);
        if (on & 4u)  d = scoopFilt.processD(d);
        if (on & 8u)  d = trebleFilt.processD(d);
        if (on & 16u) d = cutFilt.processD(d);
        y = (float)d;
    }
    float clipped;
    if (powerBypass > 0.5f && powerModel > 0.5f) {   // the physical power amp: its own NFB, presence, depth and speaker load
        // it runs at a step of the core rate (m_paStep samples: 192 kHz at most): the mean of each group in, its output held across the next
        // group (2 or 4 samples at 384-768 kHz: the averaging and the hold only touch what lies far above hearing)
        m_paAcc += y;
        if (++m_paCnt >= m_paStep) { const float drive = (sMaster.value() / 5.0f) / max(voiceV2 > 0.5f ? 0.05f : 0.2f, powerScale); m_paHold = m_pa.process(m_paAcc / (float)m_paStep * drive * 2.2f) * (0.9f / 2.2f); /* driven 2.2x harder, the level put back: MASTER ~5 is the edge of power breakup on a crunch voicing */ m_paAcc = 0.0f; m_paCnt = 0; }
        return m_paHold;
    }
    if (powerBypass > 0.5f) {
        float drive = (sMaster.value() / 5.0f) / max(voiceV2 > 0.5f ? 0.05f : 0.2f, powerScale);
        y *= drive;

        // SAG (2026-12-07, physics): the supply's filter capacitor is drained by the power tubes' AVERAGE current and refilled through the
        // rectifier: the B+ falls over B+ TIME (x2: the cap's own RC; default 15 ms -> 30 ms) and recovers ~6x slower. Full sag (1) is a
        // tube rectifier's ~20 % drop at full power (-1.9 dB of headroom). Before, the reduction followed the signal within a sample
        // (attack 0.6 per sample): a static squash, no droop in time (measured: 0 dB of droop on a held note).
        float a = std::fabs(y);
        {   const float tDown = std::max(0.004f, 0.002f * bplusMs), tUp = 6.0f * tDown, fsC = (float)coreFs;
            const float k = 1.0f - std::exp(-1.0f / ((a > sagEnv ? tDown : tUp) * fsC));
            sagEnv += k * (a - sagEnv); }
        m_sagG = 1.0f - ((voiceV2 > 0.5f ? 0.6f : 0.25f) * sSag.value() + 0.1f * std::clamp(rectifierF, 0.0f, 1.0f)) * min(1.0f, sagEnv);   // (+ a tube rectifier's own sag)   // the B+ now: it lowers the CEILING (applied after the clipper, below), not the drive

        static const float kTf[5] = { 1.0f, 1.2f, 1.4f, 0.8f, 0.75f };   // the classic clip's drive per tube; a fractional type blends
        const int ti = std::min((int)tubeTypeF, 3); const float tfr = tubeTypeF - (float)ti;
        float tubeFactor = tfr <= 0.0f ? kTf[ti] : kTf[ti] + tfr * (kTf[ti + 1] - kTf[ti]);
        if (smallTri > 0.0f) tubeFactor += smallTri * (1.5f - tubeFactor);   // SMALL TRIODE: a 1 W triode pair breaks up early
        float pdrive = (1.0f + 0.2f * std::clamp(powerModeF - 1.0f, 0.0f, 1.0f)) * tubeFactor;
        clipped = AmpShape::powerClip(y, pdrive);
        if (pwrSe > 0.0f) {   // SINGLE END (classic path): one tube clips one side first; the bias offset taken back out, so no DC
            const float off = 0.35f * pwrSe; clipped += pwrSe * ((AmpShape::powerClip(y + off, pdrive) - AmpShape::powerClip(off, pdrive)) - clipped); }
        if (bias < 0.5f) {
            // Cold bias = crossover distortion: the tubes hand over badly near zero,
            // so QUIET parts of the wave come out SMALLER (a soft dead zone).
            // It used to ADD +-edge with a step at every zero crossing: silence
            // came out as a DC offset and a faint hum as a square-wave BUZZ
            // (measured: silent input -> -64 dBFS out). Now continuous, exactly 0
            // at 0, and it only ever reduces a small signal.
            const float depth = std::min(0.9f, (0.5f - bias) * 2.0f);
            clipped *= 1.0f - depth * std::exp(-std::fabs(clipped) * 50.0f);
        }
    } else {
        clipped = y;   // power section bypassed — no drive gain/sag/clipping
    }
    if (powerBypass > 0.5f) clipped *= m_sagG;   // SAG: a sagging supply lowers how far the power tubes can swing
    if (m_presOn && m_resOn) clipped = (float)resonanceFilt.processD(presenceFilt.processD(clipped));
    else if (m_presOn) clipped = presenceFilt.process(clipped);   // at 5 it is 0 dB: skipped
    else if (m_resOn)  clipped = resonanceFilt.process(clipped);
    return clipped;
}

void AmpEffect::applyCabinet(float* buf, size_t n) {
    if (cabOn < 0.5f) return;
    const bool hasA = m_irHasA.load(std::memory_order_acquire), hasB = m_irHasB.load(std::memory_order_acquire), haveIR = hasA || hasB;
    if (cabMode == 0 || !haveIR || n * 2 > m_irBufA.size()) { cabModel(buf, n); return; }
    // the impulse responses: A and B on copies of the amp's output, crossfaded by IR BLEND (an IR that is not loaded passes nothing)
    const size_t m = n * 2;
    std::copy(buf, buf + m, m_irBufA.data()); std::copy(buf, buf + m, m_irBufB.data());
    const bool a = hasA, b = hasB;
    if (a) m_irA->process(m_irBufA.data(), n);
    if (b) m_irB->process(m_irBufB.data(), n);
    if (a && b && m_irDly.size() >= 4096) {   // TIME-ALIGNED: the earlier IR waits for the later one, so the blend never comb-filters (two mics that start apart)
        const int sh = m_irShift.load(); float* d = sh > 0 ? m_irBufB.data() : m_irBufA.data(); const int k = std::abs(sh);
        if (k > 0) for (size_t i = 0; i < n; ++i) for (int c = 0; c < 2; ++c) {
            const int w = (m_irDlyW + (int)i) & 2047, r = (w - k) & 2047;
            m_irDly[(size_t)(2 * w + c)] = d[2 * i + c]; d[2 * i + c] = m_irDly[(size_t)(2 * r + c)];
        }
        m_irDlyW = (m_irDlyW + (int)n) & 2047;
    }
    const float wb = a && b ? irBlend : (b ? 1.0f : 0.0f), wa = 1.0f - wb;
    if (cabMode == 2) { std::copy(buf, buf + m, m_irBufM.data()); cabModel(m_irBufM.data(), n); }
    const float wm = cabMode == 2 ? 1.0f - irMix : 0.0f, wi = cabMode == 2 ? irMix : 1.0f;
    for (size_t i = 0; i < m; ++i) buf[i] = wi * (wa * m_irBufA[i] + wb * m_irBufB[i]) + (cabMode == 2 ? wm * m_irBufM[i] : 0.0f);
}

bool AmpEffect::loadCabIR(int which, const std::string& path) {
    std::unique_ptr<CabinetEffect>& c = which ? m_irB : m_irA;
    std::string& keep = which ? irPathB : irPathA;
    std::atomic<bool>& has = which ? m_irHasB : m_irHasA;
    if (path.empty()) { has = false; keep.clear(); return true; }
    if (!c) return false;
    if (!c->loadIR(path)) return false;
    keep = path; has = true;
    if (m_irA && m_irB) m_irShift.store(std::clamp(m_irA->onset() - m_irB->onset(), -2000, 2000));   // line the two up: delay the one that arrives first
    return true;
}
void AmpEffect::pickCabIR(int which) {
    std::thread([this, which] {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        IFileOpenDialog* dlg = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) {
            COMDLG_FILTERSPEC types[] = { { L"Impulse response (*.wav)", L"*.wav" }, { L"All files", L"*.*" } };
            dlg->SetFileTypes(2, types); dlg->SetTitle(which ? L"Cabinet IR B (.wav)" : L"Cabinet IR A (.wav)");
            if (SUCCEEDED(dlg->Show(nullptr))) {
                IShellItem* item = nullptr;
                if (SUCCEEDED(dlg->GetResult(&item))) {
                    PWSTR w = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &w))) {
                        const int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
                        std::string path((size_t)std::max(0, len - 1), '\0'); WideCharToMultiByte(CP_UTF8, 0, w, -1, path.data(), len, nullptr, nullptr);
                        CoTaskMemFree(w);
                        { std::lock_guard<std::mutex> lk(m_uiMutex); loadCabIR(which, path); if (cabMode == 0) cabMode = 1; }
                        m_uiDirty = true;
                    }
                    item->Release();
                }
            }
            dlg->Release();
        }
        if (SUCCEEDED(hr)) CoUninitialize();
    }).detach();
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
            if (float* t = pedalPtr(SDelay, "delay_time")) *t = std::clamp(avg * 1000.0f, 10.0f, 2000.0f);   // the delay pedal's TIME
        }
    }
    lastTapTime = now;
}

// ── Presets ──────────────────────────────────────────────────────────────────
std::string AmpEffect::presetDir() {
    char appdata[MAX_PATH] = {};
    SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, appdata);
    const std::filesystem::path d = std::filesystem::path(appdata) / "LEPP" / "amp_presets";
    std::error_code ec; std::filesystem::create_directories(d, ec);
    // The shipped presets (the repo's user_settings/amp_presets and data/presets, or an install's presets folder) are copied in once
    // per run: only what is MISSING, so nothing the player saved or changed is ever overwritten, and a deleted one stays in "deleted".
    static bool seeded = false;
    if (!seeded) {
        seeded = true;
        HMODULE self = nullptr; char path[MAX_PATH] = {};
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&AmpEffect::presetDir, &self);
        GetModuleFileNameA(self, path, MAX_PATH);
        std::vector<std::filesystem::path> srcs;
        for (std::filesystem::path up = std::filesystem::path(path).parent_path(); !up.empty(); up = up.parent_path()) {
            for (const char* sub : { "presets", "user_settings/amp_presets", "data/presets" })
                if (std::filesystem::is_directory(up / sub, ec)) srcs.push_back(up / sub);
            if (!srcs.empty() || up == up.parent_path()) break;
        }
        std::error_code e2;
        const bool gone = std::filesystem::is_directory(d / "deleted", e2);
        for (const auto& src : srcs)
            for (auto it = std::filesystem::recursive_directory_iterator(src, e2); !e2 && it != std::filesystem::recursive_directory_iterator(); it.increment(e2)) {
                if (!it->is_regular_file(e2)) continue;
                const std::string ext = it->path().extension().string();
                if (ext != ".ini" && ext != ".json") continue;
                const std::filesystem::path rel = std::filesystem::relative(it->path(), src, e2), to = d / rel;
                std::filesystem::path stem = to; stem.replace_extension();
                std::filesystem::path asIni = stem; asIni += ".ini";   // a .json preset already turned into .ini counts as there
                std::filesystem::path bin = d / "deleted" / rel.filename();
                std::filesystem::path bak = to; bak += ".bak";   // an old .json already turned into .ini (and kept as .json.bak) counts as there
                if (std::filesystem::exists(to, e2) || (ext == ".json" && (std::filesystem::exists(asIni, e2) || std::filesystem::exists(bak, e2)))) continue;
                if (gone && std::filesystem::exists(bin, e2)) continue;
                std::filesystem::create_directories(to.parent_path(), e2);
                std::filesystem::copy_file(it->path(), to, e2);
            }
    }
    return d.string();
}
namespace {
std::string safeName(std::string n) {
    for (char& c : n) if (std::strchr("\\/:*?\"<>|", c)) c = '_';
    while (!n.empty() && (n.back() == ' ' || n.back() == '.')) n.pop_back();
    return n.substr(0, 60);
}
// (20) PRESET FILES are .ini: a [preset] section (what it is: part, its pedals) and a [settings] section, one key=value a line, every
// key the rig has. A .json preset from before is read too, and turned into an .ini the first time its folder is listed (the .json is
// kept as .json.bak).
bool readPresetFile(const std::filesystem::path& stem, std::map<std::string, std::string>& out, std::string* pedals = nullptr) {
    std::filesystem::path ini = stem; ini += ".ini";
    if (std::ifstream f{ ini }) {
        std::string line, sec;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == ';' || line[0] == '#') continue;
            if (line[0] == '[') { sec = line.substr(1, line.find(']') - 1); continue; }
            const size_t e = line.find('='); if (e == std::string::npos) continue;
            const std::string k = line.substr(0, e), v = line.substr(e + 1);
            if (sec == "preset") { if (k == "pedals" && pedals) *pedals = v; }
            else out[k] = v;
        }
        return true;
    }
    std::filesystem::path js = stem; js += ".json";
    std::ifstream f{ js }; if (!f) return false;
    try { nlohmann::json j; f >> j;
          for (auto& el : j.items()) if (el.value().is_string()) { if (el.key() == "pedals") { if (pedals) *pedals = el.value().get<std::string>(); } else out[el.key()] = el.value().get<std::string>(); } }
    catch (...) { return false; }
    return true;
}
bool writePresetFile(const std::filesystem::path& stem, const char* part, const std::string& pedals, const std::map<std::string, std::string>& kv) {
    std::filesystem::path ini = stem; ini += ".ini";
    std::ofstream f{ ini }; if (!f) return false;
    f << "; LEPP amp preset: every setting of what it holds (edit with care: key=value)\n[preset]\npart=" << part << "\n";
    if (!pedals.empty()) f << "pedals=" << pedals << "\n";
    f << "\n[settings]\n";
    for (const auto& e : kv) { std::string v = e.second; for (char& c : v) if (c == '\n' || c == '\r') c = ' '; f << e.first << "=" << v << "\n"; }
    return (bool)f;
}
std::vector<std::string> listPresets(const std::filesystem::path& dir, const char* part) {   // the .ini presets (old .json ones converted first)
    std::error_code ec; std::vector<std::string> v;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (e.path().extension() != ".json") continue;
        std::filesystem::path stem = e.path(); stem.replace_extension(); std::filesystem::path ini = stem; ini += ".ini";
        if (std::filesystem::exists(ini)) continue;
        std::map<std::string, std::string> kv; std::string ped;
        if (readPresetFile(stem, kv, &ped) && writePresetFile(stem, part, ped, kv)) { std::filesystem::path bak = e.path(); bak += ".bak"; std::filesystem::rename(e.path(), bak, ec); }
    }
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) if (e.path().extension() == ".ini") v.push_back(e.path().stem().string());
    std::sort(v.begin(), v.end(), [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
    return v;
}
// DELETED presets are not erased: the .ini moves to amp_presets/deleted/<its folder>/ (the root's: "all"), stamped with the time it was
// deleted, and stays there 30 days (TONE PRESETS > DELETED brings it back). Older ones are erased when the bin is listed.
std::filesystem::path binDir() { return std::filesystem::path(AmpEffect::presetDir()) / "deleted"; }
bool removePreset(const std::filesystem::path& stem) {
    std::error_code ec; std::filesystem::path a = stem, b = stem; a += ".ini"; b += ".json";
    const std::filesystem::path root = AmpEffect::presetDir();
    std::string sub = std::filesystem::relative(stem.parent_path(), root, ec).string(); if (sub.empty() || sub == ".") sub = "all";
    const std::filesystem::path dir = binDir() / sub; std::filesystem::create_directories(dir, ec);
    bool moved = false;
    if (std::filesystem::exists(a)) {
        std::filesystem::path to = dir / (stem.filename().string() + ".ini");
        for (int k = 2; std::filesystem::exists(to); ++k) to = dir / (stem.filename().string() + " (" + std::to_string(k) + ").ini");
        std::filesystem::rename(a, to, ec);
        if (!ec) { std::filesystem::last_write_time(to, std::filesystem::file_time_type::clock::now(), ec); moved = true; }
    }
    const bool y = std::filesystem::remove(b, ec); return moved || y;
}
}
std::vector<AmpEffect::Binned> AmpEffect::binList() {   // newest first; older than 30 days: erased now
    std::vector<Binned> v; std::error_code ec; const auto now = std::filesystem::file_time_type::clock::now();
    for (const auto& d : std::filesystem::directory_iterator(binDir(), ec)) {
        if (!d.is_directory()) continue;
        for (const auto& e : std::filesystem::directory_iterator(d.path(), ec)) {
            if (e.path().extension() != ".ini") continue;
            const auto t = std::filesystem::last_write_time(e.path(), ec);
            const double days = std::chrono::duration<double>(now - t).count() / 86400.0;
            if (days > 30.0) { std::filesystem::remove(e.path(), ec); continue; }
            v.push_back({ d.path().filename().string(), e.path().stem().string(), (int)std::ceil(30.0 - days), t });
        }
    }
    std::sort(v.begin(), v.end(), [](const Binned& a, const Binned& b) { return a.when > b.when; });
    return v;
}
bool AmpEffect::restoreBinned(int index, std::string& msg) {
    const auto v = binList();
    if (index < 0 || index >= (int)v.size()) { msg = "Nothing selected."; return false; }
    const Binned& b = v[(size_t)index]; std::error_code ec;
    const std::filesystem::path dir = b.sub == "all" ? std::filesystem::path(presetDir()) : std::filesystem::path(presetDir()) / b.sub;
    std::filesystem::create_directories(dir, ec);
    std::filesystem::path to = dir / (b.name + ".ini");
    for (int k = 2; std::filesystem::exists(to); ++k) to = dir / (b.name + " (restored " + std::to_string(k) + ").ini");
    std::filesystem::rename(binDir() / b.sub / (b.name + ".ini"), to, ec);
    if (ec) { msg = "Could not bring back \"" + b.name + "\"."; return false; }
    msg = "Brought back \"" + to.stem().string() + "\".";
    return true;
}
std::vector<std::string> AmpEffect::presetNames() const { return listPresets(presetDir(), "all"); }
bool AmpEffect::storePreset(const std::string& raw, std::string& msg) {
    const std::string name = safeName(raw);
    if (name.empty()) { msg = "Give the preset a name first."; return false; }
    std::map<std::string, std::string> kv = currentSettings(); kv.erase("frozen");
    if (!writePresetFile(std::filesystem::path(presetDir()) / name, "all", std::string(), kv)) { msg = "Could not write the preset file."; return false; }
    msg = "Stored \"" + name + "\": everything (" + std::to_string(kv.size()) + " settings).";
    return true;
}
// The keys that change what the amp IS (the voiced preamp, the parts of the power amp the SUPER fits set): a preset that does not name
// them was made, and fitted, with their defaults. Loading it puts those back, instead of keeping what the last SUPER preset left there
// (a classic preset played through a voiced preamp is another amp). The preamp bias's default is its voicing's (applyModel).
static void fillAmpDefaults(std::map<std::string, std::string>& s, const std::string& curModel) {
    static const std::pair<const char*, const char*> d[] = { { "stage_voice", "0" }, { "gain_pos", "1" }, { "in_gain", "2" }, { "stage_gain", "8" }, { "stage_invert", "1" },
        { "last_bias", "0" }, { "miller_hz", "14000" }, { "cath_hz", "250" }, { "cath_db", "0" }, { "bleed_hz", "1500" }, { "bleed_db", "0" },
        { "spk_imp", "1" }, { "xfmr_low", "28" }, { "pi_balance", "0.2" }, { "power_bias", "0.5" },
        { "last_miller_hz", "0" }, { "clean_headroom", "1.5" }, { "tri_bplus", "250" }, { "tri_rp", "100" }, { "tri_rk", "1.5" }, { "gain_split", "0" }, { "pot_bright_hz", "0" }, { "pot_lp_hz", "0" }, { "xfmr_high", "16000" }, { "xfmr_q", "0.6" }, { "pi_hz", "16000" }, { "pres_hz", "3200" },
        { "stack_pos", "0" }, { "post_gain", "0" }, { "pres_post", "0" }, { "res_post", "0" }, { "voice_v2", "0" }, { "boost_lvl", "0" }, { "wah_lvl", "0" }, { "fuzz_lvl", "0" }, { "delay_tlaw", "0" }, { "dist_cap", "0" }, { "bells_strike", "0" }, { "zpl_dyn", "0" }, { "reverb_tlaw", "0" }, { "crush_hold", "0" }, { "talk_edge", "0" }, { "stack_morph", "0" }, { "stack_to", "0" }, { "pre_tube", "0" }, { "xfmr_hyst", "0" }, { "boost_tstage", "0" }, { "fuzz_bpre", "0" }, { "boost_kdiode", "0" },
        { "tube_model", "1" }, { "bias_x", "0.3" }, { "xfmr_drive", "0.3" }, { "bass_taper", "0" }, { "treb_taper", "0" }, { "load_q", "0" }, { "small_tri", "0" }, { "pwr_se", "0" }, { "stage_hp", "0" } };   // (2026-12-11) a saved preset that does not name these keeps what it was made with (the old defaults)
    for (const auto& kv : d) if (!s.count(kv.first)) s[kv.first] = kv.second;
    if (!s.count("preamp_bias")) {
        const auto m = s.find("amp_model"); const std::string mo = m != s.end() ? m->second : curModel;
        s["preamp_bias"] = mo == "clean" ? "0.04" : mo == "lead" ? "0.2" : mo == "hi_gain" ? "0.28" : mo == "bass" ? "0.08" : mo == "acoustic" ? "0.02" : "0.12";
    }
}

bool AmpEffect::loadPreset(const std::string& name, std::string& msg) {
    std::map<std::string, std::string> s;
    if (!readPresetFile(std::filesystem::path(presetDir()) / name, s)) { msg = "\"" + name + "\" is not there any more."; return false; }
    s.erase("frozen");
    fillAmpDefaults(s, model);
    applySettings(s);
    msg = "Loaded \"" + name + "\".";
    return true;
}
bool AmpEffect::deletePreset(const std::string& name, std::string& msg) {
    std::error_code ec;
    (void)ec; if (!removePreset(std::filesystem::path(presetDir()) / name)) { msg = "Could not delete \"" + name + "\"."; return false; }
    msg = "Deleted \"" + name + "\".";
    return true;
}
// ── TONE PRESETS: presets of one part ────────────────────────────────────────
static const char* const kPartDir[6] = { "amp", "cabinet", "pedals", "rates", "", "drums" };
int AmpEffect::partOfKey(const std::string& k) const {
    if (k.rfind("drum", 0) == 0) return 5;   // the DRUMS pedal's kit is a part of its own (its FREEZE)
    if (k == "sr_route" || k == "quality" || k == "cab_rate") return 3;
    if (k == "super_amp" || k == "super_knobs") return 0;
    if (k == "super_cab") return 1;
    if (k == "chain_order" || k == "board_off" || k == "pedal_colors") return 2;
    if (k == "ir_a" || k == "ir_b" || k == "cabinet_type" || k == "cabinet_on" || k == "output_volume") return 1;
    for (int sl = 0; sl < kSlots; ++sl) if (m_ped[(size_t)sl].info && m_ped[(size_t)sl].find(k.c_str()) >= 0) return 2;
    if (const AmpUiMeta* m = ampMeta(k.c_str())) {
        const std::string gr = m->group;
        if (gr == "CABINET" || gr == "CAB+") return 1;
        if (gr == "PEDALS" || gr == "EFFECTS") return 2;
    }
    return 0;   // the head: preamp, tone stack, power amp, supply, output stage, the voicings
}
int AmpEffect::pedalOfKey(const std::string& k) const {
    for (int sl = 0; sl < kSlots; ++sl) if (sl != SAmp && m_ped[(size_t)sl].info && m_ped[(size_t)sl].find(k.c_str()) >= 0) return sl;
    return -1;
}
std::string AmpEffect::partDir(int part) const {
    const std::filesystem::path d = std::filesystem::path(presetDir()) / kPartDir[part == 5 ? 5 : std::clamp(part, 0, 3)];
    std::error_code ec; std::filesystem::create_directories(d, ec);
    return d.string();
}
static const char* const kPartIni[6] = { "amp", "cabinet", "pedals", "rates", "all", "drums" };
std::vector<std::string> AmpEffect::partNames(int part) const { return listPresets(partDir(part), kPartIni[std::clamp(part, 0, 5)]); }
bool AmpEffect::storePart(int part, const std::string& raw, std::string& msg, int onlySlot) {
    std::string name = safeName(raw);
    if (name.empty()) { msg = "Give it a name first."; return false; }
    std::map<std::string, std::string> j; std::string list;
    if (part == 2) {   // PEDALS: ONE pedal (onlySlot: the player chose it), or (an old caller) its pedals on the board and switched on
        if (onlySlot >= 0) {
            if (onlySlot == SAmp || !m_ped[(size_t)onlySlot].info) { msg = "That is not a pedal."; return false; }
            list = slotKey(onlySlot);
            std::string pre = list; for (char& c : pre) c = (char)std::toupper((unsigned char)c);
            if (_strnicmp(name.c_str(), (pre + " - ").c_str(), pre.size() + 3) != 0) name = safeName(pre + " - " + name);   // the list shows whose it is
        } else {
            bool any = false; for (int sl = 0; sl < kSlots; ++sl) any = any || wanted(sl);
            for (const int sl : m_chainUi) if (sl != SAmp && m_ped[(size_t)sl].info && m_board[(size_t)sl] && (!any || wanted(sl))) { if (!list.empty()) list += ","; list += slotKey(sl); }
        }
        if (list.empty()) { msg = "No pedal on the board to store."; return false; }
        for (const auto& kv : currentSettings()) { const int sl = pedalOfKey(kv.first); if (sl >= 0 && ("," + list + ",").find("," + std::string(slotKey(sl)) + ",") != std::string::npos) j[kv.first] = kv.second; }
    }
    else for (const auto& kv : currentSettings()) if (kv.first != "frozen" && partOfKey(kv.first) == part) j[kv.first] = kv.second;
    if (!writePresetFile(std::filesystem::path(partDir(part)) / name, kPartIni[std::clamp(part, 0, 5)], list, j)) { msg = "Could not write the preset file."; return false; }
    static const char* const nm[6] = { "AMP", "CABINET", "PEDALS", "RATES", "RIG", "DRUM KIT" };
    msg = std::string("Stored ") + nm[part] + " \"" + name + "\".";
    return true;
}
bool AmpEffect::loadPart(int part, const std::string& name, std::string& msg) {
    std::map<std::string, std::string> s, all;
    std::string pedals;
    if (!readPresetFile(std::filesystem::path(partDir(part)) / name, all, &pedals)) { msg = "\"" + name + "\" is not there any more."; return false; }
    for (const auto& e : all) if (partOfKey(e.first) == part || (part == 2 && pedalOfKey(e.first) >= 0)) s[e.first] = e.second;
    if (part == 2) {   // PEDALS: its own pedals onto the board (added if missing) with its settings; every other pedal, the order and the board stay
        std::array<bool, kSlots> mine{};
        if (!pedals.empty()) { size_t a = 0; while (a <= pedals.size()) { const size_t b = pedals.find(',', a); const std::string k = pedals.substr(a, b == std::string::npos ? std::string::npos : b - a);
                                   for (int sl = 0; sl < kSlots; ++sl) if (sl != SAmp && k == slotKey(sl)) mine[(size_t)sl] = true; if (b == std::string::npos) break; a = b + 1; } }
        else {   // a preset from before: the whole board was stored. Its pedals are the ones it had on the board and switched on
            std::string off; { const auto bo = s.find("board_off"); if (bo != s.end()) off = "," + bo->second + ","; }
            for (int sl = 0; sl < kSlots; ++sl) { const PedalSlot& ps = m_ped[(size_t)sl]; if (sl == SAmp || !ps.info) continue;
                const auto fs = s.find(ps.info->controls[ps.info->footswitch].key);
                if (fs != s.end() && off.find("," + std::string(slotKey(sl)) + ",") == std::string::npos) { try { mine[(size_t)sl] = std::stof(fs->second) > 0.5f; } catch (...) {} } }
        }
        for (auto it = s.begin(); it != s.end();) { const int sl = pedalOfKey(it->first); if (sl < 0 || !mine[(size_t)sl]) it = s.erase(it); else ++it; }   // chain_order, board_off, colours, other pedals: out
        int added = 0; for (int sl = 0; sl < kSlots; ++sl) if (mine[(size_t)sl] && !m_board[(size_t)sl]) { m_board[(size_t)sl] = true; ++added; }
        if (!s.empty()) applySettings(s);
        int n = 0; for (bool b : mine) n += b;
        msg = "Applied \"" + name + "\": " + std::to_string(n) + (n == 1 ? " pedal" : " pedals") + (added ? " (" + std::to_string(added) + " added to the board)" : std::string()) + ", the rest left as it was.";
        return true;
    }
    if (part == 0) fillAmpDefaults(s, model);   // an amp head preset: what it does not name is at its default (not the last SUPER's)
    if (part == 1 && !s.count("load_fc")) s["load_fc"] = "1";   // (load_q below: the same for LOAD Q)
    if (part == 1 && !s.count("load_q")) s["load_q"] = "0";   // a cabinet preset from before LOAD Fc: the load it was made with, not the last one's
    // only what differs from now: every other part, and what already matches, is left alone
    const auto now = currentSettings(); int changed = 0;
    for (auto it = s.begin(); it != s.end();) { const auto n = now.find(it->first); if (n != now.end() && n->second == it->second) it = s.erase(it); else { ++changed; ++it; } }
    if (!s.empty()) applySettings(s);
    msg = "Applied \"" + name + "\": " + std::to_string(changed) + (changed == 1 ? " change." : " changes.");
    return true;
}
std::vector<std::string> AmpEffect::superNames() const {
    std::vector<std::string> v; std::error_code ec; if (true) return v;   // SUPER presets deprecated (docs/deprecated/SUPER_presets.md): none are listed or loaded
    for (const auto& e : std::filesystem::directory_iterator(std::filesystem::path(presetDir()) / "super", ec))
        if (e.path().extension() == ".json") v.push_back(e.path().stem().string());
    std::sort(v.begin(), v.end(), [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
    return v;
}
bool AmpEffect::loadSuper(int index, std::string& msg) {
    const auto names = superNames();
    if (index < 0 || index >= (int)names.size()) { msg = "Nothing selected."; return false; }
    const std::filesystem::path path = std::filesystem::path(presetDir()) / "super" / (names[(size_t)index] + ".json");
    std::ifstream f(path);
    nlohmann::json j;
    if (!f) { msg = "Could not open " + path.string(); return false; }
    try { f >> j; if (!j.is_object()) throw std::runtime_error("not an object"); } catch (...) { msg = "\"" + names[(size_t)index] + "\" could not be read."; return false; }
    // the build: the amp's base preset, its fitted build values and what is held fixed (all locked while it is on)
    std::map<std::string, std::string> s;
    const auto put = [&](const nlohmann::json& o) { if (!o.is_object()) return; for (auto& el : o.items()) s[el.key()] = el.value().is_string() ? el.value().get<std::string>() : el.value().dump(); };
    put(j.value("base", nlohmann::json::object())); put(j.value("build", nlohmann::json::object())); put(j.value("fixed", nlohmann::json::object()));
    s.erase("cabinet_on");   // the cabinet is its own part: a super amp leaves it as it is
    for (int k = 1; k < kSecs - 1; ++k) if (!s.count(secKey(k))) s[secKey(k)] = "1";   // (levers) the amp as fitted: every section ON unless the SUPER says otherwise (NOISE and CAB+ are not the amp's)
    fillAmpDefaults(s, model);   // a classic SUPER after a voiced one: the voiced keys go back to their defaults
    std::vector<SuperKnob> knobs;
    const nlohmann::json start = j.value("start", nlohmann::json::object());
    const nlohmann::json knobsJ = j.value("knobs", nlohmann::json::object());   // a named copy: iterating a temporary's items() read freed memory
    for (auto& el : knobsJ.items()) {   // "VOLUME>drive": { drives, scale, at0, at10, taper }
        const std::string real = el.key().substr(0, el.key().find('>'));
        auto it = std::find_if(knobs.begin(), knobs.end(), [&](const SuperKnob& k) { return k.name == real; });
        if (it == knobs.end()) { knobs.push_back({ real, {}, start.contains(real) ? start[real].get<float>() : 5.0f }); it = knobs.end() - 1; }
        const auto& m = el.value();
        it->maps.push_back({ m.value("drives", std::string()), m.value("scale", std::string()) == "log", m.value("at0", 0.0), m.value("at10", 0.0), m.value("taper", 1.0) });
        if (m.contains("low") && m["low"].is_array()) for (const auto& d : m["low"]) if (d.is_number()) it->maps.back().low.push_back(d.get<double>());
    }
    if (j.contains("panel") && j["panel"].is_array()) {   // the real amp's own order, left to right on its panel
        std::vector<std::string> order; for (const auto& n : j["panel"]) if (n.is_string()) order.push_back(n.get<std::string>());
        const auto rank = [&](const std::string& n) { const auto it = std::find(order.begin(), order.end(), n); return (int)(it - order.begin()); };
        std::stable_sort(knobs.begin(), knobs.end(), [&](const SuperKnob& a, const SuperKnob& b) { return rank(a.name) < rank(b.name); });
    }
    applySettings(s);
    m_superKnobs = knobs; m_superActive = index; m_superName = names[(size_t)index]; m_superFitted = j.value("status", std::string()) == "FITTED";
    // (20) the locks: what a real knob drives is locked; every other build key with a range (fit_box's box) stays inside it; a build key
    // without one is held where the SUPER put it (lo = hi)
    m_superRange.clear(); m_superDriven.clear();
    for (const SuperKnob& k : m_superKnobs) for (const SuperMap& m : k.maps) m_superDriven.insert(m.ours);
    const nlohmann::json rj = j.value("ranges", nlohmann::json::object());
    const nlohmann::json bj = j.value("build", nlohmann::json::object());
    for (auto& el : bj.items()) {
        if (m_superDriven.count(el.key())) continue;
        float lo, hi;
        try { lo = hi = el.value().is_string() ? std::stof(el.value().get<std::string>()) : el.value().get<float>(); } catch (...) { continue; }
        if (rj.contains(el.key()) && rj[el.key()].is_array() && rj[el.key()].size() == 2) { lo = rj[el.key()][0].get<float>(); hi = rj[el.key()][1].get<float>(); if (lo > hi) std::swap(lo, hi); }
        m_superRange[el.key()] = { lo, hi };
    }
    superApply();
    msg = "SUPER: inspired by " + m_superName + (m_superFitted ? " (fitted)" : " (estimated)") + ". Knobs held in its ranges.";
    return true;
}
void AmpEffect::superApply() {
    std::map<std::string, std::string> s; char b[32];
    for (const SuperKnob& k : m_superKnobs)
        for (const SuperMap& m : k.maps) {
            const double u = std::pow(std::clamp((double)k.val, 0.0, 10.0) / 10.0, m.taper);
            double v = m.log ? std::exp(std::log(std::max(1e-3, m.at0)) + (std::log(std::max(1e-3, m.at10)) - std::log(std::max(1e-3, m.at0))) * u) : m.at0 + (m.at10 - m.at0) * u;
            if (!m.low.empty()) {   // the low-end correction: whole-number points 0..n-1, falling to nothing at n; the curve above n is untouched
                const double g = std::clamp((double)k.val, 0.0, 10.0), n = (double)m.low.size();
                if (g < n) { const size_t i = (size_t)g; const double f = g - (double)i, d0 = m.low[i], d1 = i + 1 < m.low.size() ? m.low[i + 1] : 0.0;
                             const double d = d0 + (d1 - d0) * f; v = m.log ? v * std::exp(d) : v + d; }
            }
            sprintf_s(b, "%.4f", v); s[m.ours] = b;
        }
    if (!s.empty()) applySettings(s);
}
std::vector<std::string> AmpEffect::cabSuperNames() const {
    std::vector<std::string> v; std::error_code ec; if (true) return v;   // cabinet SUPERs deprecated too
    for (const auto& e : std::filesystem::directory_iterator(std::filesystem::path(presetDir()) / "super" / "cab", ec))
        if (e.path().extension() == ".json") v.push_back(e.path().stem().string());
    std::sort(v.begin(), v.end(), [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
    return v;
}
bool AmpEffect::loadCabSuper(int index, std::string& msg) {   // fit_gd_cab's _super file: every cabinet value, its ranges, its selectors locked
    const auto names = cabSuperNames();
    if (index < 0 || index >= (int)names.size()) { msg = "Nothing selected."; return false; }
    std::ifstream f(std::filesystem::path(presetDir()) / "super" / "cab" / (names[(size_t)index] + ".json"));
    nlohmann::json j;
    try { f >> j; if (!j.is_object()) throw std::runtime_error("x"); } catch (...) { msg = "\"" + names[(size_t)index] + "\" could not be read."; return false; }
    std::map<std::string, std::string> s;
    for (auto& el : j.items()) if (el.value().is_string() && partOfKey(el.key()) == 1 && el.key() != "super_cab") s[el.key()] = el.value().get<std::string>();
    s["cabinet_on"] = "1"; s["cab_mode"] = "0";   // the model (a cabinet SUPER is the fitted model, not an IR) if (!s.count("sec_cabplus")) s["sec_cabplus"] = "1";
    m_cabRange.clear(); m_cabLocked.clear();
    if (j.contains("ranges") && j["ranges"].is_object())
        for (auto& el : j["ranges"].items()) if (el.value().is_array() && el.value().size() == 2 && el.key() != "output_volume" && el.key() != "width" && el.key() != "mic1_pan" && el.key() != "mic2_pan") {   // level and stereo: the player's (the fit took level out and is mono)
        float lo = el.value()[0].get<float>(), hi = el.value()[1].get<float>(); if (lo > hi) std::swap(lo, hi); m_cabRange[el.key()] = { lo, hi }; }
    if (j.contains("locked_selectors") && j["locked_selectors"].is_object()) for (auto& el : j["locked_selectors"].items()) m_cabLocked.insert(el.key());
    m_cabLocked.insert("cab_mode");
    m_cabSuperActive = index; m_cabSuperName = names[(size_t)index];
    applySettings(s);
    msg = "SUPER cabinet: inspired by " + m_cabSuperName + ". Knobs held in its ranges.";
    return true;
}
bool AmpEffect::superClamp(const std::string& key, float& v) const {
    if (m_superActive >= 0) {
        if (m_superDriven.count(key)) return false;
        const auto r = m_superRange.find(key); if (r != m_superRange.end()) v = std::clamp(v, r->second.first, r->second.second);
    }
    if (m_cabSuperActive >= 0) {
        if (m_cabLocked.count(key)) return false;
        const auto r = m_cabRange.find(key); if (r != m_cabRange.end()) v = std::clamp(v, r->second.first, r->second.second);
    }
    return true;
}
bool AmpEffect::deletePart(int part, const std::string& name, std::string& msg) {
    std::error_code ec;
    (void)ec; if (!removePreset(std::filesystem::path(partDir(part)) / name)) { msg = "Could not delete \"" + name + "\"."; return false; }
    msg = "Deleted \"" + name + "\".";
    return true;
}
// ── The rate unit ────────────────────────────────────────────────────────────
int AmpEffect::slotOwnRate(int s) const {
    if (s == SAmp) return (int)std::lround(sr * std::max(1, osFactor));
    if (s == SRain) return (int)std::lround(sr * aa::osFor(sr, 88200.0));   // the rain renders at its own internal rate (>= 88.2 kHz) and decimates itself
    const PedalSlot& ps = m_ped[(size_t)std::clamp(s, 0, kSlots - 1)];
    return (int)std::lround(sr * ps.tUp / ps.tDown);   // the rate it runs at (or is about to): the rate unit's choice
}
// The player's choice (sr_route) if there is one, else what the pedal needs -> a whole ratio of the host rate.
void AmpEffect::resolveRate(int s, int& up, int& down) const {
    up = down = 1;
    // The rain is a generator: it does not use the signal coming in, so converting the guitar around it would only colour the dry path.
    // It runs at the host rate here; inside it renders at >= 88.2 kHz and decimates its own sound (AmpRain.h). The player's choice is ignored.
    if (s == SRain) return;
    const PedalSlot& ps = m_ped[(size_t)s];
    int kind = ps.needKind; double v = ps.needVal;
    if (m_srUser[(size_t)s] > 0) { kind = LEPP_RATE_EXACT; v = m_srUser[(size_t)s]; }
    if (m_quality.load(std::memory_order_relaxed) == 1 && m_srUser[(size_t)s] == 0) {   // ECO: half of what it needs (the player's own choice stays)
        // an EXACT rate below the host's is the pedal's sound (a lo-fi rate), not a cost: ECO leaves it alone (it used to halve it,
        // then lift it to the host rate -- the lo-fi pedal lost its rate and cost more). Above the host: half, never below the host.
        if (kind == LEPP_RATE_EXACT) { if (v > sr) v = std::max((double)sr, v * 0.5); }
        else if (kind == LEPP_RATE_AT_LEAST) v *= 0.5; else if (kind == LEPP_RATE_MULTIPLE) v = std::max(1.0, std::floor(v * 0.5));
    }
    if (kind == LEPP_RATE_AT_LEAST) { while (up < 16 && sr * up < v * 0.999) up *= 2; }
    else if (kind == LEPP_RATE_MULTIPLE) up = std::clamp((int)std::lround(v), 1, 16);
    else if (kind == LEPP_RATE_EXACT) {
        if (v >= sr * 0.999) up = std::clamp((int)std::ceil(v / sr - 1e-6), 1, 16);   // the nearest whole multiple at or above
        else down = std::clamp((int)std::floor(sr / v + 1e-6), 1, 8);              // or the whole fraction that stays at or above it
    }
}
void AmpEffect::retune(int s, bool now) {
    PedalSlot& ps = m_ped[(size_t)s];
    if (!ps.fn || ps.nextInst.load(std::memory_order_acquire)) return;
    const bool make = !ps.inst;                 // not made yet (or freed): made only when it is wanted
    if (make && (!wanted(s) || ps.oldInst.load(std::memory_order_acquire))) return;
    int up = 1, down = 1; resolveRate(s, up, down);
    if (!make && up == ps.tUp && down == ps.tDown) return;
    LeppPedal* ni = ps.fn->create(sr * up / down, 4096 * 16);
    if (!ni) return;
    for (int c = 0; c < ps.n; ++c) ps.fn->setControl(ni, c, ps.val[(size_t)c]);
    ratec::RateConv* nc = (up > 1 || down > 1) ? new ratec::RateConv(up, down) : nullptr;
    ps.tUp = up; ps.tDown = down;
    if (now || !m_live) {   // not playing yet: straight in
        if (ps.inst) ps.fn->destroy(ps.inst); delete ps.conv;
        ps.inst = ni; ps.conv = nc; ps.up = up; ps.down = down; ps.resend = true; ps.ledLast = false;
        return;
    }
    ps.nextUp.store(up); ps.nextDown.store(down); ps.nextConv.store(nc, std::memory_order_release); ps.nextInst.store(ni, std::memory_order_release);
}
void AmpEffect::retuneAll(bool now) { for (int s = 0; s < kSlots; ++s) if (s != SAmp) retune(s, now); }
bool AmpEffect::wanted(int s) const {
    const PedalSlot& ps = m_ped[(size_t)s];
    return ps.info && s != SAmp && m_board[(size_t)s] && ps.val[(size_t)ps.info->footswitch] > 0.5f;
}
void AmpEffect::maintain() {
    collectRetired();
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    for (int s = 0; s < kSlots; ++s) {
        PedalSlot& ps = m_ped[(size_t)s];
        if (!ps.info || s == SAmp) continue;
        if (wanted(s)) { ps.offSince = 0.0; continue; }
        if (!ps.inst || ps.killReq.load()) continue;
        if (ps.offSince == 0.0) { ps.offSince = now; continue; }
        if (now - ps.offSince > 2.0 && !ps.fn->busy(ps.inst)) ps.killReq.store(true, std::memory_order_release);   // off for 2 s and nothing still sounding
    }
    retuneAll(false);   // the wanted ones made (at the rate they need), rate changes followed
    {   const auto o = chainOrder(), g = glueRpm(o); if (g != o) setChainOrder(g); }   // an RPM lever moved: its partners join it (or leave)
}
void AmpEffect::collectRetired() {
    for (PedalSlot& ps : m_ped) {
        if (LeppPedal* o = ps.oldInst.load(std::memory_order_acquire)) { delete ps.oldConv.exchange(nullptr); ps.fn->destroy(o); ps.oldInst.store(nullptr, std::memory_order_release); }
    }
}
std::string AmpEffect::srRouteString() const {
    std::string v;
    for (int s = 0; s < kSlots; ++s) if (m_srUser[(size_t)s] > 0) { if (!v.empty()) v += ","; v += std::string(slotKey(s)) + ":" + std::to_string(m_srUser[(size_t)s]); }
    return v;
}
void AmpEffect::srRouteParse(const std::string& v) {
    m_srUser.fill(0);
    size_t a = 0;
    while (a < v.size()) {
        const size_t b = v.find(',', a), c = v.find(':', a);
        const std::string item = v.substr(a, b == std::string::npos ? std::string::npos : b - a);
        const size_t colon = item.find(':');
        if (colon != std::string::npos) {
            const std::string key = item.substr(0, colon); int hz = 0;
            try { hz = std::stoi(item.substr(colon + 1)); } catch (...) {}
            for (int s = 0; s < kSlots; ++s) if (key == slotKey(s) && hz >= 8000 && hz <= 768000) m_srUser[(size_t)s] = hz;
        }
        (void)c;
        if (b == std::string::npos) break;
        a = b + 1;
    }
    ampOsFromUser();
}
void AmpEffect::ampOsFromUser() {   // the amp's row in the rate unit: the smallest power-of-two oversampling that reaches the chosen rate
    const int hz = m_srUser[(size_t)SAmp]; int f = m_osHQDefault;
    if (hz > 0 && sr > 0) { f = 1; while (f < 16 && sr * f < hz * 0.999) f *= 2; }
    m_osHQ = f;
}

// -- The pedalboard (which pedals are on it) and the player's colours --
std::string AmpEffect::boardString() const {
    std::string v;
    for (int s = 0; s < kSlots; ++s) if (s != SAmp && !m_board[(size_t)s]) { if (!v.empty()) v += ","; v += slotKey(s); }
    return v;
}
void AmpEffect::boardParse(const std::string& v) {
    m_board.fill(true);
    size_t a = 0;
    while (!v.empty() && a <= v.size()) {
        const size_t b = v.find(',', a); const std::string key = v.substr(a, b == std::string::npos ? std::string::npos : b - a);
        for (int s = 0; s < kSlots; ++s) if (s != SAmp && key == slotKey(s)) m_board[(size_t)s] = false;
        if (b == std::string::npos) break; a = b + 1;
    }
}
// (2026-12-04) the pedals' colours are remembered in %APPDATA%\LEPP\pedal_colors.ini (one line per pedal: key=RRGGBB): every colour
// change writes it, a fresh amp starts from it; a project or preset that carries its own colours uses those (and they become the remembered ones)
static std::filesystem::path colorIni() { return std::filesystem::path(AmpEffect::presetDir()).parent_path() / "pedal_colors.ini"; }
void AmpEffect::saveColors() const {
    std::ofstream f(colorIni()); if (!f) return;
    f << "; LEPP: the colour of each pedal (RRGGBB). Pedals not listed have their own colour.\n[colors]\n";
    for (int s = 0; s < kSlots; ++s) if (m_color[(size_t)s]) { char hx[16]; std::snprintf(hx, sizeof hx, "%06x", (unsigned)(m_color[(size_t)s] & 0xFFFFFF)); f << slotKey(s) << "=" << hx << "\n"; }
}
void AmpEffect::loadColors() {
    std::ifstream f(colorIni()); if (!f) return;
    std::string line, v;
    while (std::getline(f, line)) { if (!line.empty() && line.back() == '\r') line.pop_back(); if (line.empty() || line[0] == ';' || line[0] == '[') continue;
        const size_t e = line.find('='); if (e == std::string::npos) continue; if (!v.empty()) v += ","; v += line.substr(0, e) + ":" + line.substr(e + 1); }
    colorParse(v);
}
std::string AmpEffect::colorString() const {
    std::string v; char hx[16];
    for (int s = 0; s < kSlots; ++s) if (m_color[(size_t)s]) { std::snprintf(hx, sizeof hx, "%06x", (unsigned)(m_color[(size_t)s] & 0xFFFFFF)); if (!v.empty()) v += ","; v += std::string(slotKey(s)) + ":" + hx; }
    return v;
}
void AmpEffect::colorParse(const std::string& v) {
    m_color.fill(0);
    size_t a = 0;
    while (a < v.size()) {
        const size_t b = v.find(',', a); const std::string item = v.substr(a, b == std::string::npos ? std::string::npos : b - a);
        const size_t c = item.find(':');
        if (c != std::string::npos) { unsigned rgbv = 0; try { rgbv = (unsigned)std::stoul(item.substr(c + 1), nullptr, 16); } catch (...) {}
            for (int s = 0; s < kSlots; ++s) if (item.substr(0, c) == slotKey(s)) m_color[(size_t)s] = 0xFF000000u | (rgbv & 0xFFFFFF); }
        if (b == std::string::npos) break; a = b + 1;
    }
}
// The TEST's answer: the first strong peak of the cross-correlation between the burst and what came out (a delay pedal's
// echoes come later and are ignored; a chain that kills the sound reports "no signal").
void AmpEffect::analyseTest() {
    const int n = (int)m_testOut.size(), maxLag = std::max(1, n - kTestBurst);
    std::vector<float> x((size_t)kTestBurst); for (int i = 0; i < kTestBurst; ++i) x[(size_t)i] = testSignal(i);
    std::vector<double> c((size_t)maxLag, 0.0); double best = 0.0;
    for (int L = 0; L < maxLag; ++L) { double s = 0; const float* y = m_testOut.data() + L; for (int i = 0; i < kTestBurst; ++i) s += (double)x[(size_t)i] * y[i]; c[(size_t)L] = std::fabs(s); best = std::max(best, c[(size_t)L]); }
    double ex = 0; for (float v : x) ex += (double)v * v;
    m_testLag = -1;
    if (best > 0.02 * ex) for (int L = 0; L < maxLag; ++L) if (c[(size_t)L] >= 0.5 * best) { m_testLag = L; break; }
    m_testMs = m_testLag >= 0 ? (float)(1000.0 * m_testLag / sr) : -1.0f;
    ++m_testRuns;
}

void AmpEffect::applySettings(const std::map<std::string, std::string>& s) {
    if (s.size() > 3 && s.count("room") && !s.count("room_ref")) roomRef = 0.0f;
    if (s.size() > 3 && s.count("drive") && !s.count("voice_v2")) voiceV2 = 0.0f;   // (2026-12-14) a whole preset from before VOICE V2: as it was made   // (2026-12-11) a whole preset from before ROOM REF: its room as it was made (a single ROOM change keeps it)
    const float restKey[4] = { preampBias, stageVoice, tubeModel, preampStages };   // (what the tubes' rest depends on)
    unstashAll();   // the player's values back in their fields: the settings go over them, the levers are applied again at the end
    static const std::map<std::string, std::string> rename = { { "negative_feedback", "neg_feedback" }, { "output_volume", "output_vol" }, { "cabinet_on", "cab_on" } };
    { auto rt = s.find("sr_route"); if (rt != s.end()) srRouteParse(rt->second); }
    {   // (20) the SUPER amp / cabinet a preset was stored with (by name): put on first, the preset's own values then go over it
        const auto sa = s.find("super_amp");
        if (sa != s.end() && sa->second != (m_superActive >= 0 ? m_superName : std::string())) {
            if (sa->second.empty()) { m_superActive = -1; m_superKnobs.clear(); m_superRange.clear(); m_superDriven.clear(); }
            else { const auto nm = superNames(); const auto it = std::find(nm.begin(), nm.end(), sa->second); std::string msg; if (it != nm.end()) loadSuper((int)(it - nm.begin()), msg); }
        }
        const auto sc = s.find("super_cab");
        if (sc != s.end() && sc->second != (m_cabSuperActive >= 0 ? m_cabSuperName : std::string())) {
            if (sc->second.empty()) { m_cabSuperActive = -1; m_cabRange.clear(); m_cabLocked.clear(); }
            else { const auto nm = cabSuperNames(); const auto it = std::find(nm.begin(), nm.end(), sc->second); std::string msg; if (it != nm.end()) loadCabSuper((int)(it - nm.begin()), msg); }
        }
    }
    { auto cr = s.find("cab_rate"); if (cr != s.end()) { try { m_cabUserHz = std::stoi(cr->second); } catch (...) { m_cabUserHz = 0; } m_cabUpWant.store(cabUpFor(m_cabUserHz)); } }
    { auto bo = s.find("board_off"); if (bo != s.end()) boardParse(bo->second); }
    { auto pc = s.find("pedal_colors"); if (pc != s.end() && !pc->second.empty()) { colorParse(pc->second); saveColors(); } }
    { auto q = s.find("quality"); if (q != s.end()) m_quality.store(q->second == "eco" ? 1 : 0); }
    {
        std::lock_guard<std::mutex> lk(m_uiMutex);
        for (const auto& p : uiParams()) {
            auto it = s.find(p.name);
            if (it == s.end()) for (const auto& r : rename) if (r.second == p.name) { it = s.find(r.first); break; }
            if (it == s.end() || it->second.empty()) continue;
            try {
                const float v = std::clamp(std::stof(it->second), p.lo, p.hi);
                if (p.iptr) *p.iptr = (int)std::lround(v); else if (p.ptr) *p.ptr = v;
            } catch (...) {}
        }
        if (s.size() > 3 && s.count("drive")) for (const char* k : kLegacyLevelKeys) if (!s.count(k)) for (int sl = 0; sl < kSlots; ++sl) if (float* f = pedalPtr(sl, k)) *f = 0.0f;   // (2026-12-15) a whole preset from before LEVEL: Vintage, as it was made
        // the named voicings travel with the preset too (they were stored, but loading ignored them): only names this build knows
        auto pick = [&](const char* key, std::string& dst, std::initializer_list<const char*> ok) {
            const auto f = s.find(key); if (f == s.end()) return;
            for (const char* o : ok) if (f->second == o) { dst = f->second; return; }
        };
        pick("amp_model", model, { "clean", "crunch", "lead", "hi_gain", "bass", "acoustic" });
        pick("tone_model", toneModel, { "american", "british", "modern", "twin", "vox", "princeton", "deluxe", "hk20", "jet50", "mark" });
        pick("power_class", powerClass, { "A", "AB" });
        {   // the panel's AMP MODEL / CIRCUIT selectors follow the names (else the next rebuild put the OLD model back: a preset's amp_model was lost)
            static const char* const am[6] = { "clean", "crunch", "lead", "hi_gain", "bass", "acoustic" }; static const char* const tm[10] = { "american", "british", "modern", "twin", "vox", "princeton", "deluxe", "hk20", "jet50", "mark" };
            if (s.count("amp_model") && !s.count("amp_family")) for (int i = 0; i < 6; ++i) if (model == am[i]) ampModelIdx = i;
            if (s.count("tone_model") && !s.count("stack_model")) for (int i = 0; i < 10; ++i) if (toneModel == tm[i]) toneModelIdx = i;
        }
        { const auto f = s.find("cabinet_type"); static const char* key[] = { "1x12", "2x12", "4x12", "open_back", "bass_8x10", "4x12_big", "1x12_open", "4x10_open" };
          if (f != s.end() && s.find("cab_enclosure") == s.end()) for (int k = 0; k < 8; ++k) if (f->second == key[k]) cabEnc = k; }
        { const auto f = s.find("mic_axis"); if (f != s.end() && s.find("mic_pos") == s.end()) { try { micPos = 1.0f - std::clamp(std::stof(f->second), 0.0f, 1.0f); } catch (...) {} } }   // an old preset
        m_uiDirty.store(true, std::memory_order_release);
    }
    for (int w = 0; w < 2; ++w) {   // the cabinet IRs the preset names (loaded here, off the audio thread; a missing file leaves the slot empty)
        const auto f = s.find(w ? "ir_b" : "ir_a"); if (f == s.end()) continue;
        if (f->second != (w ? irPathB : irPathA)) { if (!loadCabIR(w, f->second)) loadCabIR(w, ""); }
    }
    // the pedal order, when the preset has a whole one
    auto it = s.find("chain_order");
    if (it != s.end()) {
        std::array<int, kSlots> order{}; int n = 0; bool seen[kSlots] = {};
        size_t a = 0; const std::string& str = it->second;
        while (a < str.size() && n < kSlots) {
            const size_t b = str.find(',', a);
            const std::string k = str.substr(a, b == std::string::npos ? std::string::npos : b - a);
            for (int q = 0; q < kSlots; ++q) if (k == slotKey(q) && !seen[q]) { seen[q] = true; order[(size_t)n++] = q; }
            if (b == std::string::npos) break;
            a = b + 1;
        }
        for (const int q : defaultChain()) if (!seen[q] && n < kSlots) { seen[q] = true; order[(size_t)n++] = q; }   // a pedal newer than the preset: at the end
        if (n == kSlots) setChainOrder(order);
    }
    {   // (20) the SUPER amp's own knobs as stored ("GAIN:6.5,BASS:4")
        const auto sk = s.find("super_knobs");
        if (sk != s.end() && m_superActive >= 0 && !sk->second.empty()) {
            size_t a = 0; const std::string& str = sk->second;
            while (a < str.size()) {
                const size_t b = str.find(',', a); const std::string e = str.substr(a, b == std::string::npos ? std::string::npos : b - a); const size_t c = e.rfind(':');
                if (c != std::string::npos) for (SuperKnob& q : m_superKnobs) if (q.name == e.substr(0, c)) { try { q.val = std::clamp(std::stof(e.substr(c + 1)), 0.0f, 10.0f); } catch (...) {} }
                if (b == std::string::npos) break; a = b + 1;
            }
            superApply();
        }
    }
    applySecLevers();
    if (restKey[0] != preampBias || restKey[1] != stageVoice || restKey[2] != tubeModel || restKey[3] != preampStages) m_restPending = true;   // a new BIAS / TUBE / voicing: the tubes re-rest before the next block (only then: a knob turned while playing never jumps)
    retuneAll(false);   // a preset can change rates and TYPE switches: the pedals follow
}

// ── The chain ──────────────────────────────────────────────────────────────────
const char* AmpEffect::slotKey(int s) {
    static const char* k[kSlots] = { "comp", "wah", "od", "fuzz", "oct", "amp", "mod", "delay", "reverb", "ngate", "cboost", "tuner", "vol", "whammy", "harm", "envf", "vibe", "rotary", "ring", "crush", "tape", "shim", "acou", "talk", "sinh", "dop", "fold", "cheb", "zpl", "lor", "gli", "grn", "spc", "string", "cor", "htr", "swl", "revdly", "drop", "dist", "chorus", "fshift", "tzf", "ladder", "box", "apan", "loop", "bbd", "opto", "ph90", "under", "bells", "sleigh", "crooner", "snow", "frost", "drums", "engine", "rpm", "rain" };
    return s >= 0 && s < kSlots ? k[s] : "?";
}
const std::array<int, AmpEffect::kSlots>& AmpEffect::defaultChain() {
    static const std::array<int, kSlots> d = { STuner, SGate, SAcou, SComp, SOpto, SWah, SEnvf, SLadder, SOct, SUnder, SWhammy, SDrop, SSinh, SOd, SBoost, SDist, SFuzz, SFold, SCheb, SZpl, SAmp, STalk, SVibe, SPhase, SMod, SChorus, SApan, STzf, SRotary, SRing, SFshift, SCrush, SHarm, SBells, SCrooner, SSnow, SDop, SHtr, SLor, SCor, SGli, SSwl, STape, SDelay, SBbd, SRev, SStr, SGrn, SSpc, SReverb, SBox, SShim, SFrost, SSleigh, SLoop, SVol, SEngine, SRain, SRpm, SDrums };
    return d;
}
std::array<int, AmpEffect::kSlots> AmpEffect::chainOrder() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(m_uiMutex));
    return m_chainUi;
}
// RPM and the pedals it is LINKED to (its DRUMS / ENGINE / RAIN levers) sit together, in the order RPM, ENGINE, RAIN, DRUMS, where the first
// of them was. They only add sound of their own, so moving them next to each other does not change what they do to the guitar.
bool AmpEffect::rpmLinked(int s) const {
    if (!m_board[(size_t)SRpm] || !m_board[(size_t)s]) return false;
    const char* k = s == SDrums ? "rpm_drums" : s == SEngine ? "rpm_engine" : s == SRain ? "rpm_rain" : nullptr;
    return k && pedalVal(SRpm, k, s == SDrums ? 1.0f : 0.0f) >= 0.5f;
}
std::array<int, AmpEffect::kSlots> AmpEffect::glueRpm(std::array<int, kSlots> o) const {
    std::vector<int> grp = { (int)SRpm }; for (const int t : { (int)SEngine, (int)SRain, (int)SDrums }) if (rpmLinked(t)) grp.push_back(t);
    if (grp.size() == 1) {   // linked to nothing: it waits just before DRUMS (as before)
        grp.push_back(SDrums);
    }
    int at = kSlots; for (int k = 0; k < kSlots; ++k) if (std::find(grp.begin(), grp.end(), o[(size_t)k]) != grp.end()) { at = k; break; }
    if (at == kSlots) return o;
    std::vector<int> rest; for (const int q : o) if (std::find(grp.begin(), grp.end(), q) == grp.end()) rest.push_back(q);
    std::array<int, kSlots> r{}; int n = 0;
    for (int k = 0; k < at && k < (int)rest.size(); ++k) r[(size_t)n++] = rest[(size_t)k];
    for (const int q : grp) r[(size_t)n++] = q;
    for (int k = at; k < (int)rest.size(); ++k) r[(size_t)n++] = rest[(size_t)k];
    return n == kSlots ? r : o;
}
void AmpEffect::setChainOrder(const std::array<int, kSlots>& orderIn) {
    const std::array<int, kSlots> order = glueRpm(orderIn);
    bool seen[kSlots] = {};
    for (const int s : order) { if (s < 0 || s >= kSlots || seen[s]) return; seen[s] = true; }   // must hold each slot once
    std::lock_guard<std::mutex> lk(m_uiMutex);
    m_chainUi = order;
    m_chainDirty.store(true, std::memory_order_release);
}
void AmpEffect::moveSlot(int from, int to) {
    auto order = chainOrder();
    if (from < 0 || from >= kSlots || to < 0 || to >= kSlots || from == to) return;
    const int s = order[(size_t)from];
    if (from < to) for (int k = from; k < to; ++k) order[(size_t)k] = order[(size_t)k + 1];
    else           for (int k = from; k > to; --k) order[(size_t)k] = order[(size_t)k - 1];
    order[(size_t)to] = s;
    setChainOrder(order);
}

bool AmpEffect::slotOn(int s) const {
    if (s != SAmp && s >= 0 && s < kSlots && !m_board[(size_t)s]) return false;   // not on the pedalboard: always off
    if (s == SAmp) return ampStageOn > 0.5f && ampOn > 0.5f;   // AMP ON off: the amp stage off (the chain goes on)
    if (s < 0 || s >= kSlots) return false;
    const PedalSlot& ps = m_ped[(size_t)s];
    if (!ps.inst) return false;
    return ps.val[(size_t)ps.info->footswitch] > 0.5f || ps.fn->busy(ps.inst);   // switched off, a pedal with sound still travelling keeps going (DOPPLER)
}
void AmpEffect::setForce(int s, bool on) {
    if (s < 0 || s >= kSlots) return;
    PedalSlot& ps = m_ped[(size_t)s];
    if (ps.inst) ps.fn->setRunning(ps.inst, on ? 1 : 0);
}
// A pedal coming back on starts from silence, not from what it held when it went off
// (a delay would otherwise replay its old echoes). Clearing only: no allocation.
void AmpEffect::resetSlot(int s) {
    if (s < 0 || s >= kSlots) return;
    PedalSlot& ps = m_ped[(size_t)s];
    if (ps.inst) ps.fn->reset(ps.inst);
}
void AmpEffect::runSlotSmooth(int s, float* buf, size_t n, double rate) {
    const float target = slotOn(s) ? 1.0f : 0.0f;
    float& g = m_fade[(size_t)s];
    if (g == target) { if (target > 0.5f) runSlot(s, buf, n); return; }   // steady: on, or skipped (costs nothing)
    if (g == 0.0f) resetSlot(s);
    const float step = 1.0f / (0.012f * (float)rate);   // 12 ms at the rate this pedal runs at
    for (size_t at = 0; at < n;) {
        const size_t len = std::min<size_t>(n - at, m_dry.size() / 2);
        float* b = buf + 2 * at;
        std::copy(b, b + 2 * len, m_dry.begin());
        m_keyOff = at; setForce(s, true); runSlot(s, b, len); setForce(s, false); m_keyOff = 0;
        for (size_t i = 0; i < len; ++i) {
            g = target > g ? std::min(target, g + step) : std::max(target, g - step);
            const float s = 0.5f - 0.5f * std::cos(3.14159265f * g);   // an S-curve: it starts and ends without a corner
            b[2 * i]     = m_dry[2 * i]     + (b[2 * i]     - m_dry[2 * i])     * s;
            b[2 * i + 1] = m_dry[2 * i + 1] + (b[2 * i + 1] - m_dry[2 * i + 1]) * s;
        }
        at += len;
    }
}

void AmpEffect::runSlot(int s, float* buf, size_t n) {
    if (s == SAmp) { runAmp(buf, n); return; }
    PedalSlot& ps = m_ped[(size_t)s];
    if (!ps.inst) return;
    pushControls(ps);
    if (m_keyBase && ps.info->apiVersion >= 2 && ps.fn->setKey) ps.fn->setKey(ps.inst, m_keyBase + 2 * m_keyOff, (int32_t)n);   // after the amp: the clean guitar to listen to
    ps.fn->process(ps.inst, buf, buf, (int32_t)n);
}
void AmpEffect::runAmp(float* buffer, size_t frameCount) {
    for (size_t i = 0; i < frameCount; ++i) {
        float mono = 0.5f * (buffer[2*i] + buffer[2*i+1]);
        mono = dcBlock.process(mono);   // kill DC/rumble/hum before anything else touches it
        meterInPeak = (std::fabs(mono) > meterInPeak) ? std::fabs(mono) : meterInPeak * m_meterDecay;
        mono = gateBase(mono);   // the gate sits in front of the amp: it works with the preamp off too
        if (m_trimNow != m_trimG) { m_trimNow += m_smoothCoef * (m_trimG - m_trimNow); if (std::fabs(m_trimNow - m_trimG) < 1e-6f) m_trimNow = m_trimG; }   // (2026-12-11) INPUT glides (a step of it was a click at high gain)
        if (m_trimNow != 1.0f) mono *= m_trimNow;                               // INPUT: the guitar's level into the amp
        if (clarity > 0.0f) mono = m_clarPre.process(mono);                     // CLARITY: low-mids out before the stages
        if (hum > 0.0f) { m_humPh += m_humW; if (m_humPh > 6.2831853f) m_humPh -= 6.2831853f;   // HUM: heater hum, 60 Hz and its 2nd and 3rd
            mono += m_humG * (std::sin(m_humPh) + 0.45f * std::sin(2.0f * m_humPh) + 0.25f * std::sin(3.0f * m_humPh)); }
        if (hiss > 0.0f) mono += m_hissG * hissSample();   // HISS: the first tube's noise, before the gain, the stack and the cab colour it
        const float pickIn = mono;
        sDrive.next(inputGain); sMaster.next(master); sSag.next(sagAmount);  // smooth core gains
        float y;
        if (m_blockCore) { float hs[16]; os.upBlock(mono, hs); coreBlock(hs, os.factor()); y = os.downBlock(hs); }
        else y = os.process(mono, [this](float u) { return ampCore(u); });   // the reference: one high-rate sample at a time
        if (m_ppOn) y = m_presPost.process(y);   // PRES POST / DEPTH POST (off: skipped)
        if (m_rpOn) y = m_resPost.process(y);
        if (clarity > 0.0f) y = m_clarPost.process(y);
        if (pick != 0.0f) {   // PICK: the attack after the distortion, by how much the guitar's level jumps (fast vs slow envelope of the input)
            const float a = std::fabs(pickIn); m_pickF += m_pickAF * (a - m_pickF); m_pickS += m_pickAS * (a - m_pickS);
            const float r = (m_pickF + 1e-6f) / (m_pickS + 1e-6f);
            y *= std::clamp(std::pow(r, 0.6f * pick), 0.5f, 2.5f);
        }
        if (m_dipDir != 0) { m_dipG = std::clamp(m_dipG + (float)m_dipDir / (0.005f * (float)sr), 0.0f, 1.0f); if (m_dipG >= 1.0f && m_dipDir > 0) m_dipDir = 0; }
        if (m_dipG < 1.0f) y *= 0.5f - 0.5f * std::cos(3.14159265f * m_dipG);
        if (buzz > 0.0f) {   // BUZZ: the filter cap's ripple (fast recharge, slow discharge) leaking to the output; more as the supply sags
            m_buzzPh += m_buzzW; if (m_buzzPh >= 1.0f) m_buzzPh -= 1.0f;
            const float r = m_buzzPh < 0.12f ? m_buzzPh / 0.12f : 1.0f - (m_buzzPh - 0.12f) / 0.88f;   // 0..1..0: the recharge spike, then the slow fall
            const float droop = powerModel > 0.5f ? std::max(0.0f, 1.0f - m_pa.supply()) : 0.0f;
            y += buzz * buzz * 2.0e-3f * (1.0f + 4.0f * droop) * (1.0f + 0.4f * rectifierF) * (r - 0.5f);
        }
        if (noiseFloor > 0.0f) { m_flLp += m_flA * (noiseW() - m_flLp); y += noiseFloor * noiseFloor * 1.0e-3f * m_flLp; }   // FLOOR: the power amp's own hiss, the same at any GAIN
        y *= 0.5f;   // headroom for the effects loop: the amp hands its loop -6 dB (peaks ~ -6 dBFS at high gain), so delays and reverbs added after it stay clear of the output limiter (no pumping)
        buffer[2*i] = y; buffer[2*i+1] = y;
    }
}

// ── Main ────────────────────────────────────────────────────────────────────────
// AMP ON: off, the input comes out exactly as it went in; the switch crossfades.
// The latency TEST: one shot. The incoming sound is replaced by a short random burst (then silence), the
// whole chain processes it as usual, its output is recorded and muted (the player hears nothing), and the
// service thread finds the delay afterwards (cross-correlation, never on the audio thread).
void AmpEffect::startLatencyTest() {
    if (m_testState.load() == 0) { m_testOut.assign((size_t)(sr * 0.75), 0.0f); m_testPos = 0; m_testState.store(2, std::memory_order_release); }
}
bool AmpEffect::latencyResult(int& lagSamples, float& ms) {
    if (m_testState.load(std::memory_order_acquire) == 3) { analyseTest(); m_testState.store(0, std::memory_order_release); }
    if (m_testState.load() != 0 || m_testRuns == 0) return false;
    lagSamples = m_testLag; ms = m_testMs; return true;
}
float AmpEffect::testSignal(int n) {
    if (n >= kTestBurst) return 0.0f;
    uint32_t x = 0x9E3779B9u ^ (uint32_t)n * 2654435761u; x ^= x >> 15; x *= 0x2C1B3C6Du; x ^= x >> 12; x *= 0x297A2D39u; x ^= x >> 15;
    return 0.12f * ((float)(x & 0xFFFFFF) / 8388608.0f - 1.0f);
}
void AmpEffect::process(float* buffer, size_t frameCount) {
    m_live = true;
    m_lastBlock.store((int)frameCount, std::memory_order_relaxed);   // the rate unit shows the size of the last block that came in
    const int ts = m_testState.load(std::memory_order_acquire);
    if (ts == 2) for (size_t i = 0; i < frameCount; ++i) { const float v = testSignal(m_testPos + (int)i); buffer[2 * i] = v; buffer[2 * i + 1] = v; }   // the sound in is paused
    const auto t0 = std::chrono::steady_clock::now();
    processTimed(buffer, frameCount);
    if (ts == 2) {
        for (size_t i = 0; i < frameCount; ++i) {
            if (m_testPos < (int)m_testOut.size()) m_testOut[(size_t)m_testPos] = 0.5f * (buffer[2 * i] + buffer[2 * i + 1]);
            ++m_testPos; buffer[2 * i] = buffer[2 * i + 1] = 0.0f;   // muted while it measures
        }
        if (m_testPos >= (int)m_testOut.size()) m_testState.store(3, std::memory_order_release);
    }
    const double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), wall = (double)frameCount / sr;
    m_cpuBusy.store(m_cpuBusy.load(std::memory_order_relaxed) + dt, std::memory_order_relaxed);
    m_cpuWall.store(m_cpuWall.load(std::memory_order_relaxed) + wall, std::memory_order_relaxed);
    const float frac = wall > 0.0 ? (float)(dt / wall) : 0.0f; float pk = m_cpuPeak.load(std::memory_order_relaxed);
    while (frac > pk && !m_cpuPeak.compare_exchange_weak(pk, frac, std::memory_order_relaxed)) {}
}
void AmpEffect::processTimed(float* buffer, size_t frameCount) {
    // (2026-12-04) AMP ON off switches the AMP off (its stage and the cabinet, each fading: slotOn(SAmp) and cab() below), not the rig:
    // every pedal before and after it keeps working, the generators (DRUMS, ENGINE, RAIN) too. A part switched off never stops the signal.
    processOn(buffer, frameCount); m_ampFade = 1.0f;
}
void AmpEffect::processOn(float* buffer, size_t frameCount) {
    if (m_restPending) { m_restPending = false; restTubes(); }   // a fresh amp or a new preset: the tubes start at rest on the bias they have now
    if (cablePf > 0.5f) {   // CABLE / PICKUP: the guitar's own RLC load at the input (see AmpEffect.h); coefficients only when a knob moves
        if (cbKey[0] != cablePf || cbKey[1] != pickupH || cbKey[2] != loadK || cbKey[3] != (float)sr) {
            cbKey[0] = cablePf; cbKey[1] = pickupH; cbKey[2] = loadK; cbKey[3] = (float)sr;
            const double L = pickupH, C = cablePf * 1e-12, R = loadK * 1e3, Rc = 2600.0 * L;   // the coil: ~2.6 k a henry
            const double a0 = R + Rc, a1 = L + Rc * R * C, a2 = L * R * C, k = 2.0 * sr;      // H(s) = R / (a0 + a1 s + a2 s^2), bilinear
            const double d0 = a0 + a1 * k + a2 * k * k, d1 = 2.0 * a0 - 2.0 * a2 * k * k, d2 = a0 - a1 * k + a2 * k * k;
            cbB[0] = R / d0; cbB[1] = 2.0 * R / d0; cbB[2] = R / d0; cbA[1] = d1 / d0; cbA[2] = d2 / d0;
        }
        for (size_t i = 0; i < frameCount; ++i) for (int c = 0; c < 2; ++c) {   // transposed direct form II, double
            const double x = buffer[2 * i + c], y = cbB[0] * x + cbZ[c][0];
            cbZ[c][0] = cbB[1] * x - cbA[1] * y + cbZ[c][1]; cbZ[c][1] = cbB[2] * x - cbA[2] * y; buffer[2 * i + c] = (float)y;
        }
    }
    ampEnableFTZ();                               // no denormal CPU spikes on tails
    if (frameCount > 1024) { for (size_t at = 0; at < frameCount; at += 1024) processOn(buffer + 2 * at, std::min<size_t>(1024, frameCount - at)); return; }

    // Nothing coming in and every tail long gone: the whole chain is idle, so an
    // amp on a quiet group costs nothing. 8 s covers the longest reverb or delay.
    {
        bool silent = true;
        for (size_t i = 0; i < frameCount * 2 && silent; ++i) silent = buffer[i] == 0.0f;
        {   // RPM: the revs (the RPM pedal's own clock, its last block) go to the pedals it is linked to; 1 (as without it) to the others
            const PedalSlot& rp = m_ped[(size_t)SRpm];
            const bool rOn = wanted(SRpm) && rp.inst && rp.fn && rp.fn->readout;
            m_rpmNow = rOn ? std::clamp(rp.fn->readout(rp.inst, 0), 0.25f, 4.0f) : 1.0f; m_rpmShow = rOn ? rp.fn->readout(rp.inst, 1) : 800.0f; m_rpmFoot = rOn ? rp.fn->readout(rp.inst, 3) : 1.0f;
            {   // the looper's state, for the screen (why it is silent)
                const PedalSlot& lp = m_ped[(size_t)SLoop]; const bool lOn = wanted(SLoop) && lp.inst && lp.fn && lp.fn->readout;
                m_loopState = lOn ? lp.fn->readout(lp.inst, 0) : 0.0f; m_loopLen = lOn ? lp.fn->readout(lp.inst, 1) : 0.0f; m_loopPos = lOn ? lp.fn->readout(lp.inst, 2) : 0.0f;
            }
            const auto send = [&](int sl, const char* key, float v) { PedalSlot& q = m_ped[(size_t)sl]; if (!q.info) return; const int c = q.find(key); if (c >= 0) q.val[(size_t)c] = v; };
            const bool dL = rOn && rpmLinked(SDrums), eL = rOn && rpmLinked(SEngine), wL = rOn && rpmLinked(SRain);
            send(SDrums, "drums_ext_mult", dL ? m_rpmNow : 1.0f); send(SDrums, "drums_ext_vol", dL ? pedalVal(SRpm, "rpm_volume", 1.0f) : 1.0f);
            send(SEngine, "engine_ext", eL ? 1.0f : 0.0f); send(SEngine, "engine_ext_mult", eL ? m_rpmNow : 1.0f);   // linked: the engine follows the throttle (with the drums), not the guitar
            send(SRain, "rain_ext_mult", wL ? m_rpmNow : 1.0f);
        }
        const bool selfPlaying = wanted(SDrums) || wanted(SLoop) || wanted(SRain) || (wanted(SEngine) && pedalVal(SEngine, "engine_ext", 0.0f) >= 0.5f);   // (the rain, and an engine the RPM pedal drives, too)   // the drums and the looper make sound with nothing coming in: never idle while on
        m_silentFrames = silent && !selfPlaying ? m_silentFrames + (long long)frameCount : 0;
        if (m_silentFrames > (long long)(8.0 * sr)) { meterInPeak = meterOutPeak = 0.0f; return; }
    }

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
    if (tightUse < 0.0f) { tightUse = tightKnob; m_trimNow = m_trimG; }   // a fresh amp or a preset: straight in (TIGHT and INPUT)
    else if (tightUse != tightKnob) {   // (2026-12-11) TIGHT turned while playing: the coupling filters between the gain stages glide there (~25 ms), as a pot
        // sweeps; one jump of their corner at high gain was amplified by every stage after it into a click 37 dB under the music
        const float k = 1.0f - std::exp(-(float)frameCount / (0.025f * (float)sr));
        tightUse += k * (tightKnob - tightUse); if (std::fabs(tightKnob - tightUse) < 0.01f) tightUse = tightKnob;
        rebuildFilters();
    }

    {   // ECO / HQ: the amp core at half its oversampling in ECO (between blocks; no allocation: the oversampler's stages are fixed arrays)
        // ANTI-ALIAS = FAST halves it again (its second-order ADAA keeps the preamp's aliases down at half the rate)
        const int wantOrder = aaMode > 0.5f ? 2 : 1;
        const int wantOs = std::max(1, m_osHQ >> ((m_quality.load(std::memory_order_relaxed) == 1 ? 1 : 0) + (wantOrder == 2 ? 1 : 0)));
        auto setOrder = [&] { if (m_aaOrder == wantOrder) return; m_aaOrder = wantOrder; const auto& tc = tcurve(); const auto& tt = TriodeCurve::tanhCurve();
            for (auto& a : m_tubeAdaa) { a.order = wantOrder; a.resetAt(tc, preampBias); } for (auto& a : m_softAdaa2) a.resetAt(tt, preampBias); for (auto& a : m_stageAdaa) a.resetAt(preampBias); };
        if (wantOs == osFactor && m_dipG >= 1.0f) setOrder();
        // HQ <-> ECO changes the amp's own oversampling: its filters start again, so the amp dips (5 ms out, the switch, 5 ms in)
        // instead of clicking
        {   const float sw = m_stagesWant.load(std::memory_order_acquire);   // STAGES from the screen: through the dip (see uiChange)
            if (sw >= 0.0f) {
                if (m_dipG <= 0.0f) { preampStages = sw; m_stagesWant.store(-1.0f, std::memory_order_relaxed); rebuildFilters(); m_dipDir = 1; }
                else m_dipDir = -1;
            } }
        if (wantOs != osFactor) {
            if (m_dipG <= 0.0f) { osFactor = wantOs; coreFs = sr * osFactor; envScale = (float)((44100.0 / std::max(8000.0, sr)) / osFactor); os.init(osFactor, 100.0, m_osMin); rebuildFilters(); setOrder(); m_dipDir = 1; }
            else m_dipDir = -1;
        }
    }
    // Per-block constants of the per-sample core (were recomputed every sample).
    { const float tb = AmpShape::fastTanh(preampBias); if (tb != m_tanhBias) { m_tanhBias = tb; m_normD = -1.0f; } }
    powerClass = powerMode == 2 ? "A" : "AB";   // POWER MODE is the switch; the old name follows it (presets, the title)
    m_classA   = (powerMode == 2);
    m_gateAtk  = 1.0f - std::exp(-1.0f / (0.5f * 0.001f * (float)sr));
    m_gateOpenMul = std::pow(10.0f, 120.0f * 0.05f / (0.001f * (float)sr));
    m_gateDec  = 1.0f - std::exp(-1.0f / (0.010f * (float)sr));
    m_gateHoldN = (int)(0.001 * (double)gateHoldMs * sr);
    m_gateRel  = std::pow(10.0f, -60.0f * 0.05f / (gateReleaseMs * 0.001f * (float)sr));   // per sample: -60 dB over GATE REL

    if (m_chainDirty.load(std::memory_order_acquire)) {   // a new pedal order, between blocks only
        std::unique_lock<std::mutex> lk(m_uiMutex, std::try_to_lock);
        if (lk.owns_lock()) { m_chain = m_chainUi; m_chainDirty.store(false, std::memory_order_relaxed); }
    }
    // Pedals before the amp, the amp, then its loop; the cabinet goes before or
    // after the loop's effects (FX ORDER), as on a real rig.
    // each part timed on its own (only what runs: a pedal that is off costs one check), for the screen's CPU panel
    const auto now = [] { return std::chrono::steady_clock::now(); };
    const auto add = [](std::atomic<double>& a, std::chrono::steady_clock::time_point t0, std::chrono::steady_clock::time_point t1) {
        a.store(a.load(std::memory_order_relaxed) + std::chrono::duration<double>(t1 - t0).count(), std::memory_order_relaxed); };
    // the cabinet fades out / in (12 ms) when AMP ON switches; its own CABINET switch acts as before
    const auto cab = [&] { const auto t0 = now();
        const float tgt = ampOn > 0.5f ? 1.0f : 0.0f;
        if (m_cabMix == tgt) { if (tgt > 0.5f) applyCabinet(buffer, frameCount); }
        else if (frameCount * 2 <= m_dryAll.size()) {
            std::copy(buffer, buffer + frameCount * 2, m_dryAll.begin()); applyCabinet(buffer, frameCount);
            const float step = 1.0f / (0.012f * (float)sr);
            for (size_t i = 0; i < frameCount; ++i) { m_cabMix = tgt > m_cabMix ? std::min(tgt, m_cabMix + step) : std::max(tgt, m_cabMix - step);
                const float gg = 0.5f - 0.5f * std::cos(3.14159265f * m_cabMix);
                for (int c = 0; c < 2; ++c) buffer[2 * i + c] = m_dryAll[2 * i + c] + (buffer[2 * i + c] - m_dryAll[2 * i + c]) * gg; }
        } else { m_cabMix = tgt; if (tgt > 0.5f) applyCabinet(buffer, frameCount); }
        add(m_cabBusy, t0, now()); };
    // A pedal's new rate (a new instance made on the UI side) is taken over here, between blocks.
    for (int si = 0; si < kSlots; ++si) {
        PedalSlot& ps = m_ped[(size_t)si];
        LeppPedal* ni = ps.nextInst.load(std::memory_order_acquire);
        if (!ni || ps.oldInst.load(std::memory_order_acquire)) continue;   // the last hand-back not yet freed: next block
        if (ps.inst && m_fade[(size_t)si] > 0.0f) continue;                // playing: the chain crossfades old -> new itself (below); a silent one is simply swapped
        ps.oldInst.store(ps.inst, std::memory_order_release); ps.oldConv.store(ps.conv, std::memory_order_release);
        ps.inst = ni; ps.conv = ps.nextConv.exchange(nullptr, std::memory_order_acq_rel);
        ps.up = ps.nextUp.load(); ps.down = ps.nextDown.load(); ps.resend = true; ps.ledLast = false;
        ps.nextInst.store(nullptr, std::memory_order_release);
    }
    for (int s = 0; s < kSlots; ++s) {   // a pedal off for a while: handed back (freed on the UI side) once its fade is over
        PedalSlot& ps = m_ped[(size_t)s];
        if (!ps.killReq.load(std::memory_order_acquire)) continue;
        if (ps.inst && m_fade[(size_t)s] == 0.0f && !wanted(s) && !ps.oldInst.load(std::memory_order_acquire)) {
            ps.oldConv.store(ps.conv, std::memory_order_release); ps.oldInst.store(ps.inst, std::memory_order_release);
            ps.inst = nullptr; ps.conv = nullptr; ps.up = ps.down = 1; ps.tUp = ps.tDown = 1; ps.ledLast = false;
        }
        ps.killReq.store(false, std::memory_order_release);
    }
    // The chain in RUNS: neighbouring pedals that are running at the same rate (other than the host's) share one pair of
    // converters: up (or down) once in front of the first, back once after the last. A pedal that is off is skipped and costs
    // nothing, so two pedals with only switched-off ones between them share too.
    const auto active = [&](int s) { return m_fade[(size_t)s] > 0.0f || slotOn(s); };
    int convNow = 0; m_keyBase = nullptr; m_keyOff = 0;   // before the amp a pedal listens to its own input
    const int nC = (int)m_chain.size();
    for (int ci = 0; ci < nC; ++ci) {
        const int s = m_chain[(size_t)ci];
        if (s == SAmp) {
            if (frameCount * 2 <= m_keyHost.size()) { std::copy(buffer, buffer + frameCount * 2, m_keyHost.begin()); m_keyBase = m_keyHost.data(); }   // from here on, the clean guitar is the key
            if (active(s)) { const auto t0 = now(); runSlotSmooth(s, buffer, frameCount, sr); add(m_slotBusy[(size_t)s], t0, now()); }
            else runSlotSmooth(s, buffer, frameCount, sr);
            if (fxOrder != 0) cab();   // Post-Cab: the loop's effects after the speaker
            continue;
        }
        PedalSlot& ps = m_ped[(size_t)s];
        // a run at its own rate that has just gone quiet keeps its converters going for a few ms more, while the output glides from
        // the converted sound back to the direct one (the converters' delay would otherwise jump out of the sound: a click)
        const bool runTail = !active(s) && ps.runMix > 0.0f && ps.conv && ps.ledLast && !(ps.up == 1 && ps.down == 1) && frameCount * 2 <= m_runDry.size();
        if (!active(s) && !runTail) { runSlotSmooth(s, buffer, frameCount, sr); ps.ledLast = false; ps.runMix = 0.0f; continue; }
        if (LeppPedal* ni = ps.nextInst.load(std::memory_order_acquire); ni && ps.inst && !ps.oldInst.load(std::memory_order_acquire) && frameCount * 2 <= m_swapBuf.size()) {
            // A playing pedal changing rate (HQ / ECO, the rate unit): its new instance runs beside the old one on the same sound for
            // 1.2 s (its filters, envelopes, level matchers and echoes settle), then the two crossfade over 30 ms. No dry gap, no click.
            ratec::RateConv* nc = ps.nextConv.load(std::memory_order_acquire); const int nu = ps.nextUp.load(), nd = ps.nextDown.load();
            const auto path = [&](LeppPedal* inst, ratec::RateConv* cv, int up, int down, float* io, std::vector<float>& work, std::vector<float>& low) {
                if ((up == 1 && down == 1) || !cv) { ps.fn->process(inst, io, io, (int32_t)frameCount); return; }
                if (up > 1) { cv->upBlock(io, frameCount, work.data()); ps.fn->process(inst, work.data(), work.data(), (int32_t)(frameCount * (size_t)up)); cv->downBlock(work.data(), frameCount, io); }
                else { const size_t k = cv->decimate(io, frameCount, low.data()); if (k) ps.fn->process(inst, low.data(), low.data(), (int32_t)k); cv->interpolate(low.data(), k, io, frameCount); }
            };
            if (ps.swapPos == 0 && nc) nc->reset();
            pushControls(ps);
            std::copy(buffer, buffer + frameCount * 2, m_swapBuf.begin());
            const auto t0 = now();
            path(ps.inst, ps.conv, ps.up, ps.down, buffer, m_work, m_low);
            path(ni, nc, nu, nd, m_swapBuf.data(), m_work2, m_low2);
            add(m_slotBusy[(size_t)s], t0, now());
            const int warmN = (int)(1.2 * sr), fadeN = (int)(0.03 * sr);   // 1.2 s: long enough for a delay's echoes to be in the new one too
            for (size_t i = 0; i < frameCount; ++i) {
                const int k = ps.swapPos + (int)i - warmN;
                const float x = k <= 0 ? 0.0f : k >= fadeN ? 1.0f : 0.5f - 0.5f * std::cos(3.14159265f * (float)k / (float)fadeN);
                buffer[2 * i] += x * (m_swapBuf[2 * i] - buffer[2 * i]); buffer[2 * i + 1] += x * (m_swapBuf[2 * i + 1] - buffer[2 * i + 1]);
            }
            ps.swapPos += (int)frameCount;
            if (ps.swapPos >= warmN + fadeN) {   // done: the new one takes over, the old one goes back to the UI side to be freed
                ps.oldInst.store(ps.inst, std::memory_order_release); ps.oldConv.store(ps.conv, std::memory_order_release);
                ps.inst = ni; ps.conv = ps.nextConv.exchange(nullptr, std::memory_order_acq_rel); ps.up = nu; ps.down = nd; ps.ledLast = true; ps.swapPos = 0;
                ps.nextInst.store(nullptr, std::memory_order_release);
                for (int c = 0; c < ps.n; ++c) ps.sent[(size_t)c] = ps.val[(size_t)c];
            }
            continue;
        }
        if ((ps.up == 1 && ps.down == 1) || !ps.conv) {   // at the host's rate
            const auto t0 = now(); runSlotSmooth(s, buffer, frameCount, sr); add(m_slotBusy[(size_t)s], t0, now()); ps.ledLast = false; continue;
        }
        // a run: this pedal and the next active ones at the same rate (never across the amp)
        int run[kSlots]; int rn = 0; run[rn++] = s; int last = ci;
        for (int cj = ci + 1; cj < nC; ++cj) {
            const int q = m_chain[(size_t)cj]; if (q == SAmp) break;
            if (!active(q)) { last = cj; continue; }
            const PedalSlot& pq = m_ped[(size_t)q];
            if (pq.up != ps.up || pq.down != ps.down) break;
            if (pq.nextInst.load(std::memory_order_acquire)) break;   // changing rate: it runs on its own (the swap path)
            run[rn++] = q; last = cj;
        }
        ratec::RateConv& cv = *ps.conv;
        if (!ps.ledLast) { cv.reset(); ps.runMix = 0.0f; }   // it did not lead this run last block: its converters start clean (and are faded in, below)
        ps.ledLast = true; convNow += 2;
        const bool mixing = ps.runMix < 1.0f || runTail;
        if (mixing) std::copy(buffer, buffer + frameCount * 2, m_runDry.begin());
        for (int r = 1; r < rn; ++r) m_ped[(size_t)run[r]].ledLast = false;
        const double rate = sr * ps.up / ps.down;
        auto tc = now();
        const float* keyHost = m_keyBase;
        if (keyHost && ps.up > 1 && frameCount * (size_t)ps.up * 2 <= m_keyHi.size()) {   // the key at this run's rate: each sample held
            for (size_t i = 0; i < frameCount; ++i) for (int u = 0; u < ps.up; ++u) { m_keyHi[2 * (i * ps.up + u)] = keyHost[2 * i]; m_keyHi[2 * (i * ps.up + u) + 1] = keyHost[2 * i + 1]; }
            m_keyBase = m_keyHi.data();
        } else if (keyHost && (ps.up != 1 || ps.down != 1)) m_keyBase = nullptr;   // a slower run: no key (it listens to its own input)
        if (ps.up > 1) {
            const size_t hn = frameCount * (size_t)ps.up;
            cv.upBlock(buffer, frameCount, m_work.data()); add(m_convBusy, tc, now());
            for (int r = 0; r < rn; ++r) { const auto t0 = now(); runSlotSmooth(run[r], m_work.data(), hn, rate); add(m_slotBusy[(size_t)run[r]], t0, now()); }
            tc = now(); cv.downBlock(m_work.data(), frameCount, buffer); add(m_convBusy, tc, now());
        } else {
            const size_t k = cv.decimate(buffer, frameCount, m_low.data()); add(m_convBusy, tc, now());
            for (int r = 0; r < rn; ++r) { const auto t0 = now(); if (k) runSlotSmooth(run[r], m_low.data(), k, rate); add(m_slotBusy[(size_t)run[r]], t0, now()); }
            tc = now(); cv.interpolate(m_low.data(), k, buffer, frameCount); add(m_convBusy, tc, now());
        }
        m_keyBase = keyHost;
        if (mixing) {   // the host-rate glide between the direct sound and the converted one: 4 ms, an S-curve
            const float step = 1.0f / (0.004f * (float)sr), target = runTail ? 0.0f : 1.0f;
            for (size_t i = 0; i < frameCount; ++i) {
                ps.runMix = target > ps.runMix ? std::min(target, ps.runMix + step) : std::max(target, ps.runMix - step);
                const float g = 0.5f - 0.5f * std::cos(3.14159265f * ps.runMix);
                buffer[2 * i] = m_runDry[2 * i] + g * (buffer[2 * i] - m_runDry[2 * i]); buffer[2 * i + 1] = m_runDry[2 * i + 1] + g * (buffer[2 * i + 1] - m_runDry[2 * i + 1]);
            }
            if (runTail && ps.runMix <= 0.0f) ps.ledLast = false;
        }
        ci = last;
    }
    m_keyBase = nullptr;
    m_convNow.store(convNow, std::memory_order_relaxed);
    if (fxOrder == 0) cab();       // Pre-Cab: everything goes into the speaker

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

// -- Noise sources (HISS, FLOOR). One xorshift generator; every source is silent when its knob is 0 (the amp stays clean). --
float AmpEffect::noiseW() {   // white, rms 1
    m_rng ^= m_rng << 13; m_rng ^= m_rng >> 17; m_rng ^= m_rng << 5;
    return ((float)(m_rng >> 8) * (1.0f / 8388608.0f) - 1.0f) * 1.7320508f;
}
float AmpEffect::hissSample() {   // HISS COLOUR, each at rms 1: 0 BROWN (-6 dB/oct, a dark rumble) .. 0.25 PINK (-3: a real tube, the default) .. 0.5 WHITE (flat)
                                   // .. 0.75 BLUE (+3: airy) .. 1 VIOLET (+6: fizzy). Blue is the change of pink, violet the change of white
    const float w = noiseW();
    m_pk[0] = 0.99765f * m_pk[0] + 0.0990460f * w; m_pk[1] = 0.96300f * m_pk[1] + 0.2965164f * w; m_pk[2] = 0.57000f * m_pk[2] + 1.0526913f * w;
    const float pink = (m_pk[0] + m_pk[1] + m_pk[2] + 0.1848f * w) * (1.0f / 2.97f);
    m_brown = m_brA * m_brown + w; const float brown = m_brown * std::sqrt(1.0f - m_brA * m_brA);
    const float violet = (w - m_wPrev) * 0.70710678f; m_wPrev = w;
    const float blue = (pink - m_pinkPrev) * 1.659f; m_pinkPrev = pink;   // (1.659: diff(pink) has rms 0.603)
    const float c = hissColor * 4.0f;
    if (c < 1.0f) return brown + c * (pink - brown);
    if (c < 2.0f) return pink + (c - 1.0f) * (w - pink);
    if (c < 3.0f) return w + (c - 2.0f) * (blue - w);
    return blue + (c - 3.0f) * (violet - blue);
}

int AmpEffect::uiIndexOf(const std::string& name) {   // (tests) without a screen, the table is the plain list of controls
    if (m_uiTable.empty()) m_uiTable = uiParams();
    for (size_t i = 0; i < m_uiTable.size(); ++i) if (name == m_uiTable[i].name) return (int)i;
    return -1;
}
