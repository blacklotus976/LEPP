#undef UNICODE
#undef _UNICODE
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>   // MAX_PATH / GetTempPathA / ShellExecuteA — no longer pulled in via Win32Panel.h

#include "AmpEffect.h"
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

AmpEffect::AmpEffect() = default;
AmpEffect::~AmpEffect() { m_ui.close(); }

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
        {"amp_bypass",  &ampOn,        0.0f, 1.0f},
        {"ampstage_bypass",&ampStageOn,0.0f, 1.0f},
        {"eq_bypass",   &eqBypass,     0.0f, 1.0f},
        {"power_bypass",&powerBypass,  0.0f, 1.0f},
        {"wah_bypass",  &wahBypass,    0.0f, 1.0f},
        {"fuzz_bypass", &fuzzBypass,   0.0f, 1.0f},
        {"fuzz_sustain",&fuzzSustain,  0.0f, 10.0f},
        {"fuzz_tone",   &fuzzTone,     0.0f, 10.0f},
        {"fuzz_level",  &fuzzLevel,    0.0f, 1.5f},
        {"oct_bypass",  &octBypass,    0.0f, 1.0f},
        {"oct_down",    &octDown,      0.0f, 1.0f},
        {"oct_up",      &octUp,        0.0f, 1.0f},
        {"oct_dry",     &octDry,       0.0f, 1.0f},
        {"ngate_bypass", &m_gate.on, 0.0f, 1.0f},
        {"ngate_thresh", &m_gate.threshDb, -80.0f, -20.0f},
        {"ngate_release", &m_gate.releaseMs, 10.0f, 500.0f},
        {"cboost_bypass", &m_boost.on, 0.0f, 1.0f},
        {"cboost_db", &m_boost.db, 0.0f, 20.0f},
        {"tuner_bypass", &m_tuner.on, 0.0f, 1.0f},
        {"tuner_out", &m_tuner.out, 0.0f, 1.0f},
        {"vol_bypass", &m_vol.on, 0.0f, 1.0f},
        {"vol_level", &m_vol.level, 0.0f, 1.0f},
        {"whammy_bypass", &m_whammy.on, 0.0f, 1.0f},
        {"whammy_shift", &m_whammy.shift, -12.0f, 12.0f},
        {"whammy_mix", &m_whammy.mix, 0.0f, 1.0f},
        {"harm_bypass", &m_harm.on, 0.0f, 1.0f},
        {"harm_interval", &m_harm.interval, -12.0f, 12.0f},
        {"harm_mix", &m_harm.mix, 0.0f, 1.0f},
        {"envf_bypass", &m_envf.on, 0.0f, 1.0f},
        {"envf_sens", &m_envf.sens, 0.0f, 10.0f},
        {"envf_range", &m_envf.range, 0.0f, 10.0f},
        {"envf_q", &m_envf.q, 0.5f, 10.0f},
        {"vibe_bypass", &m_vibe.on, 0.0f, 1.0f},
        {"vibe_rate", &m_vibe.rate, 0.2f, 10.0f},
        {"vibe_depth", &m_vibe.depth, 0.0f, 1.0f},
        {"vibe_mix", &m_vibe.mix, 0.0f, 1.0f},
        {"rotary_bypass", &m_rotary.on, 0.0f, 1.0f},
        {"rotary_fast", &m_rotary.fast, 0.0f, 1.0f},
        {"rotary_drive", &m_rotary.drive, 0.0f, 1.0f},
        {"rotary_mix", &m_rotary.mix, 0.0f, 1.0f},
        {"ring_bypass", &m_ring.on, 0.0f, 1.0f},
        {"ring_freq", &m_ring.freq, 20.0f, 2000.0f},
        {"ring_mix", &m_ring.mix, 0.0f, 1.0f},
        {"crush_bypass", &m_crush.on, 0.0f, 1.0f},
        {"crush_bits", &m_crush.bits, 2.0f, 16.0f},
        {"crush_down", &m_crush.down, 1.0f, 32.0f},
        {"crush_mix", &m_crush.mix, 0.0f, 1.0f},
        {"tape_bypass", &m_tape.on, 0.0f, 1.0f},
        {"tape_time", &m_tape.time, 40.0f, 1500.0f},
        {"tape_fb", &m_tape.fb, 0.0f, 0.95f},
        {"tape_wow", &m_tape.wow, 0.0f, 1.0f},
        {"tape_mix", &m_tape.mix, 0.0f, 1.0f},
        {"shim_bypass", &m_shim.on, 0.0f, 1.0f},
        {"shim_decay", &m_shim.decay, 0.0f, 1.0f},
        {"shim_amount", &m_shim.amount, 0.0f, 1.0f},
        {"shim_mix", &m_shim.mix, 0.0f, 1.0f},
        {"comp_makeup", &compMakeup, 0.0f, 18.0f},
        {"wah_auto", &wahAuto, 0.0f, 1.0f},
        {"wah_high", &wahMax, 800.0f, 4000.0f},
        {"fuzz_bass", &fuzzBass, 40.0f, 400.0f},
        {"fuzz_clip", &fuzzClip, 1.0f, 8.0f},
        {"oct_track", &octTrackHz, 120.0f, 600.0f},
        {"oct_tone", &octToneHz, 300.0f, 3000.0f},
        {"delay_tone", &delayToneHz, 1000.0f, 10000.0f},
        {"reverb_tone", &reverbTone, 0.0f, 1.0f},
        {"ngate_hyst", &m_gate.hystDb, 0.0f, 12.0f},
        {"ngate_attack", &m_gate.attackMs, 0.1f, 20.0f},
        {"tuner_cal", &m_tuner.cal, -50.0f, 50.0f},
        {"whammy_window", &m_whammy.windowMs, 15.0f, 80.0f},
        {"harm_window", &m_harm.windowMs, 15.0f, 80.0f},
        {"harm_pan", &m_harm.pan, -1.0f, 1.0f},
        {"envf_decay", &m_envf.decayMs, 30.0f, 600.0f},
        {"envf_low", &m_envf.low, 80.0f, 800.0f},
        {"vibe_shape", &m_vibe.shape, 1.0f, 3.0f},
        {"rotary_ramp", &m_rotary.rampS, 0.2f, 5.0f},
        {"rotary_horn", &m_rotary.hornFast, 4.0f, 9.0f},
        {"tape_tone", &m_tape.tone, 1000.0f, 8000.0f},
        {"tape_drive", &m_tape.drive, 0.0f, 1.0f},
        {"shim_tone", &m_shim.tone, 1000.0f, 12000.0f},
        {"shim_shift", &m_shim.shift, -12.0f, 24.0f},
        {"acou_scoop", &m_acou.scoop, 0.0f, 12.0f},
        {"acou_room", &m_acou.room, 0.0f, 1.0f},
        {"talk_speed", &m_talk.speedMs, 5.0f, 200.0f},
        {"acou_bypass", &m_acou.on, 0.0f, 1.0f},
        {"acou_body", &m_acou.body, 0.0f, 1.0f},
        {"acou_top", &m_acou.top, 0.0f, 1.0f},
        {"acou_level", &m_acou.level, 0.0f, 2.0f},
        {"talk_bypass", &m_talk.on, 0.0f, 1.0f},
        {"talk_vowel", &m_talk.vowel, 0.0f, 1.0f},
        {"talk_talk", &m_talk.talk, 0.0f, 1.0f},
        {"talk_mouth", &m_talk.mouth, 0.0f, 1.0f},
        {"talk_level", &m_talk.level, 0.0f, 2.0f},
        {"sinh_bypass", &m_sinh.on, 0.0f, 1.0f},
        {"sinh_mode", &m_sinh.mode, 0.0f, 1.0f},
        {"sinh_drive", &m_sinh.drive, 0.1f, 6.0f},
        {"sinh_harm", &m_sinh.harm, 1.0f, 8.0f},
        {"sinh_tame", &m_sinh.tame, 0.0f, 1.0f},
        {"sinh_mix", &m_sinh.mix, 0.0f, 1.0f},
        {"sinh_level", &m_sinh.level, 0.0f, 2.0f},
        {"dop_bypass", &m_dop.on, 0.0f, 1.0f},
        {"dop_mode", &m_dop.mode, 0.0f, 3.0f},
        {"dop_len", &m_dop.lenMs, 50.0f, 2000.0f},
        {"dop_far", &m_dop.farM, 10.0f, 200.0f},
        {"dop_speed", &m_dop.speed, 2.0f, 60.0f},
        {"dop_near", &m_dop.nearM, 0.5f, 20.0f},
        {"dop_mix", &m_dop.mix, 0.0f, 1.0f},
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
    {
        std::string order;
        for (const int s : m_chainUi) { if (!order.empty()) order += ","; order += slotKey(s); }
        out["chain_order"] = order;
    }
    sprintf_s(b, "%.9g", midFreqHz);  out["mid_freq_hz"] = b;
    sprintf_s(b, "%.9g", bias);       out["power_bias"] = b;
    sprintf_s(b, "%.9g", roomAmount); out["room"] = b;
    sprintf_s(b, "%.9g", wahMin);     out["wah_min_hz"] = b;
    sprintf_s(b, "%.9g", wahMax);     out["wah_max_hz"] = b;
    sprintf_s(b, "%d", (int)preampStages); out["preamp_stages"] = b;
    out["frozen"] = m_frozen.load() ? "1" : "0";   // remembered with the settings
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
    
    { auto fz = p.find("frozen"); m_frozen.store(fz != p.end() && fz->second == "1"); }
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
    const int osDefault = (sr < 88200.0) ? 8 : (sr < 176400.0 ? 4 : 2);
    osFactor = std::stoi(get("oversample", std::to_string(osDefault)));
    osFactor = (osFactor >= 16) ? 16 : (osFactor >= 8) ? 8 : (osFactor >= 4) ? 4 : (osFactor >= 2 ? 2 : 1);
    coreFs   = sr * osFactor;
    envScale = (float)(rs / osFactor);
    // Minimum-phase stages by default: ~0.1 ms instead of ~1.6 ms at 8x, same
    // image rejection (tests/recording_tests.cpp). A guitarist hears this
    // delay on every note; "os_phase=linear" restores the linear-phase FIR.
    os.init(osFactor, 100.0, get("os_phase", "min") != "linear");
    m_adaa = get("stage_adaa", "1") != "0";
    m_blockCore = get("core_block", "1") != "0";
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
    lowCut    = std::clamp(std::stof(get("low_cut",  "80.0")), 20.0f, 400.0f);    // 0 Hz = a pole ON the unit circle
    highCut   = std::clamp(std::stof(get("high_cut", "5200.0")), 1500.0f, 12000.0f);
    roomAmount= std::clamp(std::stof(get("room", "0.0")), 0.0f, 1.0f);
    width     = std::clamp(std::stof(get("width", "0.25")), 0.0f, 1.0f);

    outputVolume = std::clamp(std::stof(get("output_volume", "0.7")), 0.0f, 1.5f);

    wahMode  = get("wah_mode", "lfo");
    wahRate  = std::clamp(std::stof(get("wah_rate",   "2.0")), 0.1f, 8.0f);
    wahDepth = std::clamp(std::stof(get("wah_depth", "0.0")), 0.0f, 1.0f);
    wahQ     = std::clamp(std::stof(get("wah_q",      "4.0")), 0.5f, 12.0f);
    wahMin   = std::stof(get("wah_min_hz", "400.0"));
    wahMax   = std::stof(get("wah_max_hz", "1800.0"));
    wahMin   = std::clamp(wahMin, 80.0f, 8000.0f);
    wahMax   = std::clamp(wahMax, wahMin, 10000.0f);
    wahAuto  = wahMode == "auto" ? 1.0f : 0.0f;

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
    tubeType = std::clamp(std::stoi(get("tube_type", "0")), 0, 3);
    fxOrder  = std::clamp(std::stoi(get("fx_order", "0")), 0, 1);

    compBypass   = std::clamp(std::stof(get("comp_bypass", "1.0")), 0.0f, 1.0f);
    modBypass    = std::clamp(std::stof(get("mod_bypass", "1.0")), 0.0f, 1.0f);
    delayBypass  = std::clamp(std::stof(get("delay_bypass", "1.0")), 0.0f, 1.0f);
    reverbBypass = std::clamp(std::stof(get("reverb_bypass", "1.0")), 0.0f, 1.0f);
    preampBypass = std::clamp(std::stof(get("preamp_bypass", "1.0")), 0.0f, 1.0f);
    ampOn        = std::clamp(std::stof(get("amp_bypass", "1.0")), 0.0f, 1.0f);
    ampStageOn   = std::clamp(std::stof(get("ampstage_bypass", "1.0")), 0.0f, 1.0f);
    eqBypass     = std::clamp(std::stof(get("eq_bypass", "1.0")), 0.0f, 1.0f);
    powerBypass  = std::clamp(std::stof(get("power_bypass", "1.0")), 0.0f, 1.0f);
    wahBypass    = std::clamp(std::stof(get("wah_bypass", "1.0")), 0.0f, 1.0f);
    fuzzBypass   = std::clamp(std::stof(get("fuzz_bypass", "0")), 0.0f, 1.0f);
    fuzzSustain  = std::clamp(std::stof(get("fuzz_sustain", "6")), 0.0f, 10.0f);
    fuzzTone     = std::clamp(std::stof(get("fuzz_tone", "5")), 0.0f, 10.0f);
    fuzzLevel    = std::clamp(std::stof(get("fuzz_level", "0.25")), 0.0f, 1.5f);
    m_fuzzOs.init(4, 100.0, true); m_octOs.init(4, 100.0, true);
    octBypass    = std::clamp(std::stof(get("oct_bypass", "0")), 0.0f, 1.0f);
    octDown      = std::clamp(std::stof(get("oct_down", "0.6")), 0.0f, 1.0f);
    octUp        = std::clamp(std::stof(get("oct_up", "0")), 0.0f, 1.0f);
    octDry       = std::clamp(std::stof(get("oct_dry", "0.7")), 0.0f, 1.0f);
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
            m_chain = order; m_chainUi = order;
        }
    }

    for (const auto& q : uiParams()) {   // the stompboxes in AmpPedals.h: every knob by its own name
        static const char* own[] = { "ngate_", "cboost_", "tuner_", "vol_", "whammy_", "harm_", "envf_", "vibe_", "rotary_", "ring_", "crush_", "tape_", "shim_", "acou_", "talk_", "sinh_", "dop_",
            "comp_makeup", "wah_auto", "wah_high", "fuzz_bass", "fuzz_clip", "oct_track", "oct_tone", "delay_tone", "reverb_tone" };
        bool mine = false;
        for (const char* o : own) mine = mine || std::strncmp(q.name, o, std::strlen(o)) == 0;
        auto it = p.find(q.name);
        if (mine && q.ptr && it != p.end() && !it->second.empty()) { try { *q.ptr = std::clamp(std::stof(it->second), q.lo, q.hi); } catch (...) {} }
    }
    m_gate.init(sr); m_tuner.init(sr); m_whammy.init(sr); m_harm.init(sr); m_envf.init(sr); m_vibe.init(sr);
    m_rotary.init(sr); m_ring.init(sr); m_tape.init(sr); m_shim.init(sr); m_crush.init(sr); m_acou.init(sr); m_talk.init(sr); m_sinh.init(sr); m_dop.init(sr);
    m_dry.assign(4096 * 2, 0.0f);
    m_dryAll.assign(4096 * 2, 0.0f);
    m_ampFade = ampOn > 0.5f ? 1.0f : 0.0f;
    for (int s = 0; s < kSlots; ++s) m_fade[(size_t)s] = slotOn(s) ? 1.0f : 0.0f;   // what is on at load is on, no fade-in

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
    for (auto& st : m_stageAdaa) st.resetAt(preampBias);   // the tube stages start at rest (their bias), not at 0: no start-up click

    {
        char sb[256];
        sprintf_s(sb, "=== amp init: model='%s' sr=%.1f drive=%.2f master=%.2f preampStages=%.1f gateThr=%.2f osFactor=%d ===",
                  model.c_str(), sr, inputGain, master, preampStages, gateThreshold, osFactor);
        diagLog("SESSION", sb);
    }

    return true;
}

// ── Screen: lepp_fxui.exe "amp" (raylib, its own process -- see FxUiShared.h)
// The table is uiParams() in order; each row gets the faceplate section it is
// drawn in, a short label, and (selectors) its option names.
namespace {
struct AmpUiMeta { const char* name; const char* label; const char* group; };
const AmpUiMeta kAmpMeta[] = {
    {"amp_bypass","AMP ON","PREAMP"}, {"ampstage_bypass","AMP STAGE","PREAMP"},
    {"preamp_bypass","PREAMP","PREAMP"}, {"drive","GAIN","PREAMP"}, {"bright_bypass","BRIGHT","PREAMP"},
    {"preamp_stages","STAGES","PREAMP"}, {"preamp_bias","BIAS","PREAMP"}, {"noise_gate","GATE","PREAMP"},
    {"gate_release","GATE REL","PREAMP"},
    {"eq_bypass","TONE","TONE STACK"}, {"bass","BASS","TONE STACK"}, {"mid","MIDDLE","TONE STACK"},
    {"treble","TREBLE","TONE STACK"}, {"scoop","SCOOP","TONE STACK"}, {"cut","CUT","TONE STACK"},
    {"power_bypass","POWER","POWER AMP"}, {"master","MASTER","POWER AMP"}, {"sag","SAG","POWER AMP"},
    {"neg_feedback","NFB","POWER AMP"}, {"power_scale","WATTS","POWER AMP"}, {"presence","PRESENCE","POWER AMP"},
    {"resonance","RESONANCE","POWER AMP"}, {"tube_type","TUBES","POWER AMP"},
    {"boost_type","TYPE","PEDALS"}, {"boost_gain","BOOST","PEDALS"}, {"boost_drive","DRIVE","PEDALS"},
    {"comp_bypass","COMP","PEDALS"}, {"comp_thresh","THRESH","PEDALS"}, {"comp_ratio","RATIO","PEDALS"},
    {"comp_attack","ATK","PEDALS"}, {"comp_release","REL","PEDALS"}, {"comp_mix","MIX","PEDALS"}, {"comp_makeup","MAKEUP","PEDALS"},
    {"wah_bypass","WAH","PEDALS"}, {"wah_depth","DEPTH","PEDALS"}, {"wah_rate","RATE","PEDALS"}, {"wah_q","Q","PEDALS"}, {"wah_auto","MODE","PEDALS"}, {"wah_high","TOP","PEDALS"},
    {"fuzz_bypass","FUZZ","PEDALS"}, {"fuzz_sustain","SUSTAIN","PEDALS"}, {"fuzz_tone","TONE","PEDALS"}, {"fuzz_level","LEVEL","PEDALS"}, {"fuzz_bass","BASS CUT","PEDALS"}, {"fuzz_clip","CLIP","PEDALS"},
    {"oct_bypass","OCTAVE","PEDALS"}, {"oct_down","-1","PEDALS"}, {"oct_up","+1","PEDALS"}, {"oct_dry","DRY","PEDALS"}, {"oct_track","TRACK","PEDALS"}, {"oct_tone","SUB TONE","PEDALS"},
    {"ngate_bypass","GATE","PEDALS"}, {"ngate_thresh","THRESH","PEDALS"}, {"ngate_release","REL","PEDALS"}, {"ngate_hyst","HYST dB","PEDALS"}, {"ngate_attack","ATTACK","PEDALS"}, {"cboost_bypass","BOOST","PEDALS"}, {"cboost_db","dB","PEDALS"}, {"tuner_bypass","TUNER","PEDALS"}, {"tuner_out","OUTPUT","PEDALS"}, {"tuner_cal","CAL","PEDALS"}, {"vol_bypass","VOLUME","PEDALS"}, {"vol_level","LEVEL","PEDALS"}, {"whammy_bypass","WHAMMY","PEDALS"}, {"whammy_shift","SHIFT","PEDALS"}, {"whammy_mix","MIX","PEDALS"}, {"whammy_window","WINDOW","PEDALS"}, {"harm_bypass","HARMONY","PEDALS"}, {"harm_interval","STEP","PEDALS"}, {"harm_mix","MIX","PEDALS"}, {"harm_window","WINDOW","PEDALS"}, {"harm_pan","PAN","PEDALS"}, {"envf_bypass","ENV FILTER","PEDALS"}, {"envf_sens","SENS","PEDALS"}, {"envf_range","RANGE","PEDALS"}, {"envf_q","PEAK","PEDALS"}, {"envf_decay","DECAY","PEDALS"}, {"envf_low","LOW Hz","PEDALS"}, {"vibe_bypass","VIBE","PEDALS"}, {"vibe_rate","RATE","PEDALS"}, {"vibe_depth","DEPTH","PEDALS"}, {"vibe_mix","MIX","PEDALS"}, {"vibe_shape","SHAPE","PEDALS"}, {"rotary_bypass","ROTARY","PEDALS"}, {"rotary_fast","SPEED","PEDALS"}, {"rotary_drive","DRIVE","PEDALS"}, {"rotary_mix","MIX","PEDALS"}, {"rotary_ramp","RAMP s","PEDALS"}, {"rotary_horn","HORN Hz","PEDALS"}, {"ring_bypass","RING MOD","PEDALS"}, {"ring_freq","FREQ","PEDALS"}, {"ring_mix","MIX","PEDALS"}, {"crush_bypass","CRUSHER","PEDALS"}, {"crush_bits","BITS","PEDALS"}, {"crush_down","DOWN","PEDALS"}, {"crush_mix","MIX","PEDALS"}, {"tape_bypass","TAPE ECHO","PEDALS"}, {"tape_time","TIME","PEDALS"}, {"tape_fb","RPT","PEDALS"}, {"tape_wow","WOW","PEDALS"}, {"tape_mix","MIX","PEDALS"}, {"tape_tone","TONE","PEDALS"}, {"tape_drive","SAT","PEDALS"}, {"shim_bypass","SHIMMER","PEDALS"}, {"shim_decay","DECAY","PEDALS"}, {"shim_amount","OCT UP","PEDALS"}, {"shim_mix","MIX","PEDALS"}, {"shim_tone","TONE","PEDALS"}, {"shim_shift","SHIFT","PEDALS"},
    {"acou_bypass","ACOUSTIC","PEDALS"}, {"acou_body","BODY","PEDALS"}, {"acou_top","TOP","PEDALS"}, {"acou_level","LEVEL","PEDALS"}, {"acou_scoop","SCOOP dB","PEDALS"}, {"acou_room","ROOM","PEDALS"}, {"talk_bypass","TALK BOX","PEDALS"}, {"talk_vowel","VOWEL","PEDALS"}, {"talk_talk","TALK","PEDALS"}, {"talk_mouth","MOUTH","PEDALS"}, {"talk_level","LEVEL","PEDALS"}, {"talk_speed","SPEED","PEDALS"},
    {"sinh_bypass","SINH(z)","PEDALS"}, {"sinh_mode","MODE","PEDALS"}, {"sinh_drive","A","PEDALS"}, {"sinh_harm","HARM","PEDALS"}, {"sinh_tame","TAME","PEDALS"}, {"sinh_mix","MIX","PEDALS"}, {"sinh_level","LEVEL","PEDALS"},
    {"dop_bypass","DOPPLER","PEDALS"}, {"dop_mode","MODE","PEDALS"}, {"dop_len","LEN","PEDALS"}, {"dop_far","FAR","PEDALS"}, {"dop_speed","SPEED","PEDALS"}, {"dop_near","NEAR","PEDALS"}, {"dop_mix","MIX","PEDALS"},
    {"mod_bypass","MOD","EFFECTS"}, {"mod_type","TYPE","EFFECTS"}, {"mod_rate","RATE","EFFECTS"},
    {"mod_depth","DEPTH","EFFECTS"}, {"mod_feedback","FDBK","EFFECTS"}, {"mod_mix","MIX","EFFECTS"},
    {"delay_bypass","DELAY","EFFECTS"}, {"delay_time","TIME","EFFECTS"}, {"delay_fb","RPT","EFFECTS"}, {"delay_mix","MIX","EFFECTS"}, {"delay_tone","TONE","EFFECTS"},
    {"reverb_bypass","REVERB","EFFECTS"}, {"reverb_type","TYPE","EFFECTS"}, {"reverb_decay","DECAY","EFFECTS"},
    {"reverb_predelay","PRE","EFFECTS"}, {"reverb_mix","MIX","EFFECTS"}, {"reverb_tone","TONE","EFFECTS"},
    {"cab_on","CABINET","CABINET"}, {"mic_axis","MIC AXIS","CABINET"}, {"width","WIDTH","CABINET"},
    {"low_cut","LOW CUT","CABINET"}, {"high_cut","HIGH CUT","CABINET"}, {"fx_order","FX ORDER","CABINET"},
    {"output_vol","VOLUME","CABINET"},
};
const AmpUiMeta* ampMeta(const char* n) {
    for (const auto& m : kAmpMeta) if (std::strcmp(m.name, n) == 0) return &m;
    return nullptr;
}
float uiValueOf(const AmpEffect::UIParam& p) { return p.iptr ? (float)*p.iptr : (p.ptr ? *p.ptr : 0.f); }
} // namespace

bool AmpEffect::createRaylibScreen() {
    if (m_ui.isOpen()) return true;
    m_uiTable = uiParams();
    // The screen builds its sections and pedals from the table's order, so use
    // kAmpMeta's: each pedal's on/off first, then that pedal's knobs.
    auto metaIndex = [](const UIParam& p) {
        const AmpUiMeta* m = ampMeta(p.name);
        return m ? m - kAmpMeta : (std::ptrdiff_t)std::size(kAmpMeta);
    };
    std::stable_sort(m_uiTable.begin(), m_uiTable.end(), [&](const UIParam& a, const UIParam& b) { return metaIndex(a) < metaIndex(b); });
    FxUiHost::Callbacks cb;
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
            if (n == "mod_type")         FxUiHost::setParam(row, p.name, label, group, 0, 4, uiValueOf(p), fxui::Kind::Selector, {"Tremolo","Chorus","Flanger","Phaser","Vibrato"});
            else if (n == "reverb_type") FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"Spring","Hall","Plate","Room"});
            else if (n == "tube_type")   FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"6L6","EL34","KT88","6V6"});
            else if (n == "boost_type")  FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"Off","Screamer","Blues","Distort"});
            else if (n == "tuner_out")   FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Thru","Mute"});
            else if (n == "wah_auto")    FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"LFO","Pick"});
            else if (n == "rotary_fast") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Slow","Fast"});
            else if (n == "sinh_mode")   FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"x","z"});
            else if (n == "dop_mode")    FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"Capture by","Follow by","Capture hold","Follow hold"});
            else if (n == "fx_order")    FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Pre-Cab","Post-Cab"});
            else if (n.find("_bypass") != std::string::npos || n == "cab_on")
                                         FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Toggle);
            else                         FxUiHost::setParam(row, p.name, label, group, p.lo, p.hi, uiValueOf(p));
        }
        s.paramCount = k;
    };
    cb.tick = [this](fxui::Shared& s) {
        const int n = std::min<int>(s.paramCount, (int)m_uiTable.size());
        for (int i = 0; i < n; ++i) s.params[i].value = uiValueOf(m_uiTable[(size_t)i]);
        s.meterIn = meterInPeak; s.meterOut = meterOutPeak; s.sampleRate = (float)sr;
        s.frozen = m_frozen.load() ? 1 : 0;
        {
            const float hz = m_tuner.hz.load();
            s.tuneHave = hz > 20.0f && m_tuner.on > 0.5f;
            if (s.tuneHave) {
                const float m = 69.0f + 12.0f * std::log2(hz / m_tuner.a4());
                const int k = (int)std::lround(m);
                static const char* nn[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
                sprintf_s(s.tuneNote, "%s%d", nn[((k % 12) + 12) % 12], k / 12 - 1);
                s.tuneHz = hz; s.tuneCents = (m - k) * 100.0f;
                s.tuneHeld = m_tuner.held.load() ? 1 : 0;
            }
        }
        {   // presets: the name being typed (UI -> host), the list and what happened (host -> UI)
            char nm[48]; std::memcpy(nm, s.ampPresetName, sizeof nm); nm[47] = 0; m_presetNameFromUi = nm;
            if (m_presetsDirty) {
                m_presetsDirty = false;
                const auto names = presetNames();
                s.ampPresetCount = (int32_t)std::min<size_t>(names.size(), 40);
                for (int k = 0; k < s.ampPresetCount; ++k) strncpy_s(s.presetList[k], sizeof(s.presetList[k]), names[(size_t)k].c_str(), _TRUNCATE);
                strncpy_s(s.presetStatus, sizeof(s.presetStatus), m_presetStatus.c_str(), _TRUNCATE);
                strncpy_s(s.presetDir, sizeof(s.presetDir), presetDir().c_str(), _TRUNCATE);
            }
        }
        const auto order = chainOrder();
        s.chainCount = kSlots;
        for (int k = 0; k < kSlots; ++k) strncpy_s(s.chainKey[k], sizeof(s.chainKey[k]), slotKey(order[(size_t)k]), _TRUNCATE);
    };
    cb.onCommand = [this](const fxui::Cmd& c) {
        if (c.kind == fxui::AmpMove) { if (!m_frozen.load()) moveSlot(c.a, c.b); return; }
        const auto names = presetNames();
        std::string msg;
        const bool frozen = m_frozen.load();
        if (c.kind == fxui::AmpFreeze) { m_frozen.store(c.b != 0); msg = c.b ? "Frozen: the knobs and the pedal order are locked." : "Unfrozen."; }
        else if (c.kind == fxui::AmpPresetStore) { auto s = currentSettings(); (void)s; storePreset(m_presetNameFromUi, msg); }
        else if (c.kind == fxui::AmpPresetExport) fxpresets::exportFile("amp", currentSettings(), msg);
        else if (frozen && (c.kind == fxui::AmpPresetLoad || c.kind == fxui::AmpPresetImport)) msg = "Frozen: unfreeze first to load other settings.";
        else if (c.kind == fxui::AmpPresetImport) { std::map<std::string, std::string> s; if (fxpresets::importFile("amp", s, msg)) applySettings(s); }
        else if (c.kind == fxui::AmpPresetLoad && c.a >= 0 && c.a < (int)names.size()) loadPreset(names[(size_t)c.a], msg);
        else if (c.kind == fxui::AmpPresetDelete && c.a >= 0 && c.a < (int)names.size()) deletePreset(names[(size_t)c.a], msg);
        m_presetStatus = msg;
        m_presetsDirty = true;
    };
    cb.onChange = [this](int idx, float v) {
        if (idx < 0 || idx >= (int)m_uiTable.size()) return;
        const UIParam& p = m_uiTable[(size_t)idx];
        if (m_frozen.load() && !freezeExempt(p.name)) return;   // FREEZE: the screen snaps back to the frozen value
        std::lock_guard<std::mutex> lk(m_uiMutex);
        if (p.iptr) *p.iptr = (int)std::lround(std::clamp(v, p.lo, p.hi));
        else if (p.ptr) *p.ptr = std::clamp(v, p.lo, p.hi);
        m_uiDirty.store(true, std::memory_order_release);
    };
    cb.onTap = [this] { tapTempo(); };
    cb.onClosed = [this] { IVisualizable::onScreenClosed(); };
    cb.onSwitch = [this] { requestGraphicsSwitch(); };
    return m_ui.open("amp", std::move(cb));
}

void AmpEffect::destroyRaylibScreen() { m_ui.close(); }

// Under FREEZE these still move: the pedals' on/off and the tuner (tuning is not a sound setting).
bool AmpEffect::freezeExempt(const char* name) {
    const std::string n = name ? name : "";
    return n.rfind("tuner", 0) == 0 || (n.size() > 7 && n.compare(n.size() - 7, 7, "_bypass") == 0);
}

// Classic: plain sliders in the default ImGui window.
void AmpEffect::drawCustomUI() {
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
    // The new pedals run at the base rate (state is kept: coefficients only).
    { auto keep = [](Biquad& q, const Biquad& n) { q.b0 = n.b0; q.b1 = n.b1; q.b2 = n.b2; q.a1 = n.a1; q.a2 = n.a2; };
      keep(fuzzHp, Biquad::highpass(sr, fuzzBass, 0.707));
      keep(fuzzLo, Biquad::lowpass(sr, 650.0, 0.707));
      keep(fuzzHi, Biquad::highpass(sr, 1100.0, 0.707));
      keep(octTrack, Biquad::lowpass(sr * 4, octTrackHz, 0.9));     // the octave runs at 4x
      keep(octSmooth, Biquad::lowpass(sr * 4, octToneHz, 0.707));
      keep(octUpHp, Biquad::highpass(sr * 4, 90.0, 0.707)); }
    // Bright cap = treble bleed across the gain pot: strongest at LOW gain and
    // fading out as gain rises (the pot's resistance stops shunting it). It
    // used to grow with gain (3 + 1.5*drive dB -> +18 dB of 2 kHz shelf at full
    // gain, right before the clipping stages): that was the fizz.
    brightCap.setCoefs(Biquad::highShelf(f, 2000.0, 6.0 * (1.0 - std::clamp((inputGain - 0.1) / 9.9, 0.0, 1.0)), 0.8));

    double hp = (model == "bass") ? 30.0 : 110.0;
    for (auto& q : interStageHP) q.setCoefs(Biquad::highpass(f, hp, 0.707));

    double bassHz = 110, midHz = midFreqHz, trebHz = 2600;
    if (toneModel == "british") { bassHz = 130; trebHz = 3000; }
    else if (toneModel == "modern") { bassHz = 100; trebHz = 3500; }
    bassFilt.setCoefs(Biquad::lowShelf (f, bassHz, (bass   - 5.0f) * 1.8, 0.9));
    midFilt.setCoefs(Biquad::peaking  (f, midHz,  (mid    - 5.0f) * 1.8, 0.7));
    trebleFilt.setCoefs(Biquad::highShelf(f, trebHz, (treble - 5.0f) * 1.8, 0.9));
    scoopFilt.setCoefs(Biquad::peaking  (f, 650.0,  -(scoop) * 1.4, 0.9));

    float nfb = 0.5f + (1.0f - negFeedback);
    presenceFilt.setCoefs(Biquad::highShelf(f, 3500.0, (presence  - 5.0f) * 1.2 * nfb, 0.8));
    resonanceFilt.setCoefs(Biquad::lowShelf (f,  100.0, (resonance - 5.0f) * 1.2 * nfb, 0.8));

    cutFilt.setCoefs(Biquad::lowShelf(f, 1200.0, -2.4f * cut, 0.8));


    // Cabinet lives at base rate (after downsampling).
    double resHz=110, resDb=4.5, resQ=1.2, lp=(double)highCut, hpc=(double)lowCut;
    if (cabType == "1x12")      { resHz=150; resDb=3.0; lp=min(lp,4800.0); }
    else if (cabType == "2x12") { resHz=130; resDb=3.5; lp=min(lp,5000.0); }
    else if (cabType == "4x12") { resHz=110; resDb=4.5; lp=min(lp,5400.0); }
    else if (cabType == "open_back") { resHz=140; resDb=2.5; lp=min(lp,6000.0); hpc=max(hpc,70.0);}
    else if (cabType == "bass_8x10") { resHz=60;  resDb=5.0; lp=min(lp,3500.0); hpc=min(hpc,40.0);}
    double axisDb = (micAxis - 0.5) * 6.0;
    cabResL.setCoefs(Biquad::peaking(sr, resHz, resDb, resQ));
    cabResR.setCoefs(Biquad::peaking(sr, resHz, resDb, resQ));
    // 4th-order Butterworth: a speaker cone falls off far steeper than 12 dB/oct;
    // the old single section let the preamp fizz straight through.
    const double cabLp = std::clamp(lp + axisDb*100.0, 1500.0, std::min(12000.0, sr * 0.45));
    cabLowL.setCoefs(Biquad::lowpass(sr, cabLp, 0.5412)); cabLow2L.setCoefs(Biquad::lowpass(sr, cabLp, 1.3066));
    cabLowR.setCoefs(Biquad::lowpass(sr, cabLp, 0.5412)); cabLow2R.setCoefs(Biquad::lowpass(sr, cabLp, 1.3066));
    cabHighL.setCoefs(Biquad::highpass(sr, hpc, 0.707));
    cabHighR.setCoefs(Biquad::highpass(sr, hpc, 0.707));
    roomDelayL = std::clamp((int)(0.011 * sr), 1, (int)roomL.size() - 1);
    roomDelayR = std::clamp((int)(0.013 * sr), 1, (int)roomR.size() - 1);

    // Delay feedback tone (base rate).
    {   // coefficients only: a knob move must not reset the repeats (that clicked)
        const Biquad q = Biquad::lowpass(sr, delayToneHz, 0.707);
        for (Biquad* d : { &delayToneL, &delayToneR }) { d->b0 = q.b0; d->b1 = q.b1; d->b2 = q.b2; d->a1 = q.a1; d->a2 = q.a2; }
    }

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
    damp = std::clamp(damp * (1.5f - reverbTone), 0.0f, 0.95f);   // TONE: 0.5 is the type's own
    damp = (float)std::pow((double)damp, 44100.0 / sr);   // the same tone at any sample rate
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
    { const bool p = presence != 5.0f, r = resonance != 5.0f;
      if (p && !m_presOn) presenceFilt.reset(); if (r && !m_resOn) resonanceFilt.reset();
      m_presOn = p; m_resOn = r; }
}

void AmpEffect::reset() {
    dcBlock.reset(); brightCap.reset();
    for (auto& q : interStageHP) q.reset();
    bassFilt.reset(); midFilt.reset(); scoopFilt.reset(); trebleFilt.reset();
    presenceFilt.reset(); resonanceFilt.reset();
    cabResL.reset(); cabLowL.reset(); cabHighL.reset();
    cabResR.reset(); cabLowR.reset(); cabHighR.reset();
    cutFilt.reset(); cabLow2L.reset(); cabLow2R.reset();
    wahFilt.reset(); wahPhase = 0.f; wahEnv = 0.f;
    std::fill(roomL.begin(), roomL.end(), 0.f); std::fill(roomR.begin(), roomR.end(), 0.f);
    roomPosL = roomPosR = 0;
    sagEnv = 0.f; gateEnv = 0.f; compEnv = 0.f; modPhase = 0.f;
    os.reset();
    for (auto& a : m_stageAdaa) a.resetAt(preampBias);   // at rest each stage sees its bias: starting from 0 made a click (echoed by delay/reverb)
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
// The amp's input gate, at the base rate: it is a volume envelope, so running it
// eight times per sample inside the oversampler bought nothing.
float AmpEffect::gateBase(float x) {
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

    return gated;
}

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
    const float gated = x;   // the gate ran already, at the base rate (gateBase)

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
            const float u = y * d + preampBias;
            const float t = (m_adaa ? m_stageAdaa[(size_t)s](u) : AmpShape::fastTanh(u)) - m_tanhBias;
            y = ((std::fabs(norm) > 1e-6f) ? t / norm : t) * stageMakeup;
            y = interStageHP[(size_t)s].process(y);
        }
    }
    return y;
}

// The core over all the high-rate samples of one base sample: each preamp stage
// takes all of them before the next stage does, so the stage's logCosh runs as
// one AVX batch. Every filter and every ADAA state still sees its samples in the
// same order as the per-sample version, so the sound is the same.
void AmpEffect::coreBlock(float* v, int n) {
    if (preampBypass < 0.5f) { for (int i = 0; i < n; ++i) v[i] = powerAndStack(v[i]); return; }
    const float drive = sDrive.value();
    float y[16];
    for (int i = 0; i < n; ++i) { const float q = v[i] * drive; y[i] = brightBypass > 0.5f ? brightCap.process(q) : q; }
    const int stages = (int)preampStages;
    if (stages > 0) {
        const float d = std::max(0.001f, 1.0f + drive * 0.6f);
        if (d != m_normD) { m_normD = d; m_norm = AmpShape::fastTanh(d + preampBias) - m_tanhBias; }
        const float norm = m_norm, inv = std::fabs(norm) > 1e-6f ? 1.0f / norm : 1.0f;
        double u[16], F[16];
        for (int s = 0; s < stages; ++s) {
            aa::AdaaTanh& st = m_stageAdaa[(size_t)s];
            Biquad& hp = interStageHP[(size_t)s];
            if (m_adaa) {
                for (int i = 0; i < n; ++i) u[i] = (double)(y[i] * d + preampBias);
                aa::logCoshBatch(u, F, n);
                for (int i = 0; i < n; ++i) {
                    const double dd = u[i] - st.x1;
                    const double q = std::fabs(dd) < 1e-5 ? std::tanh(0.5 * (u[i] + st.x1)) : (F[i] - st.F1) / dd;
                    st.x1 = u[i]; st.F1 = F[i];
                    y[i] = hp.process(((float)q - m_tanhBias) * inv * stageMakeup);
                }
            } else {
                for (int i = 0; i < n; ++i) y[i] = hp.process((AmpShape::fastTanh(y[i] * d + preampBias) - m_tanhBias) * inv * stageMakeup);
            }
        }
    }
    for (int i = 0; i < n; ++i) v[i] = powerAndStack(y[i]);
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
            // what a quiet signal is multiplied by: taken back out, so the pedal
            // shapes the sound without making it louder (its BOOST knob does that)
            const float quietGain = gain * d * (1.0f - tA * tA) / std::max(1e-6f, std::fabs(norm));
            y /= quietGain;
            break;
        }
        case 3: y = m_boostClip(y, drive) / gain; break;        // Distortion: hard clip, ADAA; unity below the clip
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
    if (m_presOn) clipped = presenceFilt.process(clipped);   // at 5 it is 0 dB: skipped
    if (m_resOn)  clipped = resonanceFilt.process(clipped);
    return clipped;
}

// ── Effects (base rate) ────────────────────────────────────────────────────────
void AmpEffect::processCompressor(float* buf, size_t n) {
    if ((compBypass < 0.5f && !m_force) || compMix < 0.001f || compRatio < 1.01f) return;
    float atk = 1.0f - std::exp(-1.0f / (compAttack  * 0.001f * (float)sr));
    float rel = 1.0f - std::exp(-1.0f / (compRelease * 0.001f * (float)sr));
    const float gainExp = 1.0f / compRatio - 1.0f;
    const float mk = std::pow(10.0f, compMakeup / 20.0f);   // MAKEUP: the level the squeeze took, back
    for (size_t i = 0; i < n; ++i) {
        float s = 0.5f * (std::fabs(buf[2*i]) + std::fabs(buf[2*i+1]));
        float coef = (s > compEnv) ? atk : rel;      // independent attack / release
        compEnv += coef * (s - compEnv);
        // Above threshold the OUTPUT level rises 1 dB per `ratio` dB of input:
        //   out = thr * (env/thr)^(1/ratio)  =>  gain = (env/thr)^(1/ratio - 1).
        // It used to be (env/thr)^(-1/ratio): at 10:1 that is -0.1 instead of
        // -0.9 -- barely any compression, and the knob ran backwards (higher
        // ratio = LESS gain reduction).
        float gain = 1.0f;
        if (compEnv > compThreshold && compThreshold > 1e-6f)
            gain = std::exp(gainExp * std::log(compEnv / compThreshold));
        const float g = (gain*compMix + (1.0f-compMix)) * mk;
        buf[2*i]   = buf[2*i]   * g;
        buf[2*i+1] = buf[2*i+1] * g;
    }
}

void AmpEffect::processModulation(float* buf, size_t n) {
    if (modBypass < 0.5f && !m_force) return;
    const float rateRad = 2.0f * (float)AMPDSP_PI * modRate / (float)sr;

    if (modType == 0) {                       // ── Tremolo (uses depth, not mix) ──
        { const float a = 1.0f - modDepth * 0.5f, b = modDepth * 0.5f; m_tremNorm = 1.0f / std::sqrt(a * a + b * b * 0.5f); }   // its average power: back to 1
        if (modDepth < 0.001f) return;
        for (size_t i = 0; i < n; ++i) {
            modPhase += rateRad; if (modPhase > 2*(float)AMPDSP_PI) modPhase -= 2*(float)AMPDSP_PI;
            float g = (1.0f - modDepth * (0.5f - 0.5f * std::sin(modPhase))) * m_tremNorm;
            buf[2*i] *= g; buf[2*i+1] *= g;
        }
        return;
    }
    if (modMix < 0.001f) return;              // delay/phaser types are mix-based
    m_mixDry = std::cos(modMix * 1.5707963f); m_mixWet = std::sin(modMix * 1.5707963f);

    if (modType == 3) {                        // ── Real phaser (allpass cascade) ──
        for (size_t i = 0; i < n; ++i) {
            modPhase += rateRad; if (modPhase > 2*(float)AMPDSP_PI) modPhase -= 2*(float)AMPDSP_PI;
            if (m_phTick-- <= 0) {   // every 16 samples: the 44.1 kHz design's frequency, at this rate
                m_phTick = 15;
                const float lfo = 0.5f + 0.5f * std::sin(modPhase);
                const float c44 = 0.30f + 0.60f * lfo;
                const float f = 44100.0f / (float)AMPDSP_PI * std::atan((1.0f - c44) / (1.0f + c44));
                const float w = std::tan((float)AMPDSP_PI * std::min(f, (float)sr * 0.45f) / (float)sr);
                m_phC = (1.0f - w) / (1.0f + w);
            }
            const float c = m_phC;
            float xL = buf[2*i]   + phaserZL * modFeedback;
            float xR = buf[2*i+1] + phaserZR * modFeedback;
            for (auto& a : phaserL) { a.setCoef(c); xL = a.process(xL); }
            for (auto& a : phaserR) { a.setCoef(c); xR = a.process(xR); }
            phaserZL = xL; phaserZR = xR;
            buf[2*i]   = buf[2*i]  *(1.0f-modMix) + xL*modMix;   // a phaser's wet follows the dry: a straight blend keeps the level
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
        else { buf[2*i]   = buf[2*i]   * m_mixDry + dL * m_mixWet;
               buf[2*i+1] = buf[2*i+1] * m_mixDry + dR * m_mixWet; }
    }
}

void AmpEffect::processDelay(float* buf, size_t n) {
    if ((delayBypass < 0.5f && !m_force) || delayMix < 0.001f) return;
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
        buf[2*i]   += dL * delayMix;   // the guitar stays as it is; the repeats are added
        buf[2*i+1] += dR * delayMix;
    }
}

void AmpEffect::processReverb(float* buf, size_t n) {
    if ((reverbBypass < 0.5f && !m_force) || reverbMix < 0.001f) return;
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

        // x3 = Freeverb's scalewet: the 0.015 tank input gain assumes it. Without
        // it the wet signal sat ~10 dB under the dry one at any mix setting.
        buf[2*i]   = inL + 3.0f * wL * reverbMix;   // the guitar stays as it is; the room is added
        buf[2*i+1] = inR + 3.0f * wR * reverbMix;
    }
}

void AmpEffect::applyCabinet(float* buf, size_t n) {
    if (cabOn < 0.5f) return;
    bool mono = roomAmount <= 0.0f;
    for (size_t i = 0; i < n && mono; ++i) mono = buf[2*i] == buf[2*i+1];
    if (mono) {   // both sides equal: one filter chain, the other side's memory kept the same
        for (size_t i = 0; i < n; ++i) {
            float L = cabHighL.process(buf[2*i]); L = cabResL.process(L); L = cabLow2L.process(cabLowL.process(L));
            buf[2*i] = buf[2*i+1] = L;
        }
        cabHighR = cabHighL; cabResR = cabResL; cabLowR = cabLowL; cabLow2R = cabLow2L;
        return;
    }
    for (size_t i = 0; i < n; ++i) {
        float L = buf[2*i], R = buf[2*i+1];
        L = cabHighL.process(L); L = cabResL.process(L); L = cabLow2L.process(cabLowL.process(L));
        R = cabHighR.process(R); R = cabResR.process(R); R = cabLow2R.process(cabLowR.process(R));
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

// ── Presets ──────────────────────────────────────────────────────────────────
std::string AmpEffect::presetDir() {
    char appdata[MAX_PATH] = {};
    SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, appdata);
    const std::filesystem::path d = std::filesystem::path(appdata) / "LEPP" / "amp_presets";
    std::error_code ec; std::filesystem::create_directories(d, ec);
    return d.string();
}
namespace {
std::string safeName(std::string n) {
    for (char& c : n) if (std::strchr("\\/:*?\"<>|", c)) c = '_';
    while (!n.empty() && (n.back() == ' ' || n.back() == '.')) n.pop_back();
    return n.substr(0, 46);
}
}
std::vector<std::string> AmpEffect::presetNames() const {
    std::vector<std::string> v;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(presetDir(), ec))
        if (e.path().extension() == ".json") v.push_back(e.path().stem().string());
    std::sort(v.begin(), v.end(), [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
    return v;
}
bool AmpEffect::storePreset(const std::string& raw, std::string& msg) {
    const std::string name = safeName(raw);
    if (name.empty()) { msg = "Give the preset a name first."; return false; }
    nlohmann::json j = nlohmann::json::object();
    for (const auto& kv : currentSettings()) if (kv.first != "frozen") j[kv.first] = kv.second;
    std::ofstream f(std::filesystem::path(presetDir()) / (name + ".json"));
    if (!f) { msg = "Could not write the preset file."; return false; }
    f << j.dump(2);
    msg = "Stored \"" + name + "\".";
    return true;
}
bool AmpEffect::loadPreset(const std::string& name, std::string& msg) {
    std::ifstream f(std::filesystem::path(presetDir()) / (name + ".json"));
    if (!f) { msg = "\"" + name + "\" is not there any more."; return false; }
    std::map<std::string, std::string> s;
    try { nlohmann::json j; f >> j; for (auto& el : j.items()) if (el.value().is_string()) s[el.key()] = el.value().get<std::string>(); }
    catch (...) { msg = "\"" + name + "\" could not be read."; return false; }
    applySettings(s);
    msg = "Loaded \"" + name + "\".";
    return true;
}
bool AmpEffect::deletePreset(const std::string& name, std::string& msg) {
    std::error_code ec;
    if (!std::filesystem::remove(std::filesystem::path(presetDir()) / (name + ".json"), ec)) { msg = "Could not delete \"" + name + "\"."; return false; }
    msg = "Deleted \"" + name + "\".";
    return true;
}
void AmpEffect::applySettings(const std::map<std::string, std::string>& s) {
    static const std::map<std::string, std::string> rename = { { "negative_feedback", "neg_feedback" }, { "output_volume", "output_vol" }, { "cabinet_on", "cab_on" } };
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
        m_uiDirty.store(true, std::memory_order_release);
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
}

// ── The chain ──────────────────────────────────────────────────────────────────
const char* AmpEffect::slotKey(int s) {
    static const char* k[kSlots] = { "comp", "wah", "od", "fuzz", "oct", "amp", "mod", "delay", "reverb", "ngate", "cboost", "tuner", "vol", "whammy", "harm", "envf", "vibe", "rotary", "ring", "crush", "tape", "shim", "acou", "talk", "sinh", "dop" };
    return s >= 0 && s < kSlots ? k[s] : "?";
}
const std::array<int, AmpEffect::kSlots>& AmpEffect::defaultChain() {
    static const std::array<int, kSlots> d = { STuner, SGate, SAcou, SComp, SWah, SEnvf, SOct, SWhammy, SSinh, SOd, SBoost, SFuzz, SAmp, STalk, SVibe, SMod, SRotary, SRing, SCrush, SHarm, SDop, STape, SDelay, SReverb, SShim, SVol };
    return d;
}
std::array<int, AmpEffect::kSlots> AmpEffect::chainOrder() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(m_uiMutex));
    return m_chainUi;
}
void AmpEffect::setChainOrder(const std::array<int, kSlots>& order) {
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
    switch (s) {
        case SAmp:    return ampStageOn > 0.5f;
        case SComp:   return compBypass > 0.5f;
        case SWah:    return wahBypass > 0.5f && wahDepth > 0.001f;
        case SOd:     return boostType > 0;
        case SFuzz:   return fuzzBypass > 0.5f;
        case SOct:    return octBypass > 0.5f;
        case SMod:    return modBypass > 0.5f;
        case SDelay:  return delayBypass > 0.5f;
        case SReverb: return reverbBypass > 0.5f;
        case SGate:   return m_gate.on > 0.5f;
        case SBoost:  return m_boost.on > 0.5f;
        case STuner:  return m_tuner.on > 0.5f;
        case SVol:    return m_vol.on > 0.5f;
        case SWhammy: return m_whammy.on > 0.5f;
        case SHarm:   return m_harm.on > 0.5f;
        case SEnvf:   return m_envf.on > 0.5f;
        case SVibe:   return m_vibe.on > 0.5f;
        case SRotary: return m_rotary.on > 0.5f;
        case SRing:   return m_ring.on > 0.5f;
        case SCrush:  return m_crush.on > 0.5f;
        case STape:   return m_tape.on > 0.5f;
        case SShim:   return m_shim.on > 0.5f;
        case SAcou:   return m_acou.on > 0.5f;
        case STalk:   return m_talk.on > 0.5f;
        case SSinh:   return m_sinh.on > 0.5f;
        case SDop:    return m_dop.on > 0.5f || m_dop.busy();   // switched off, it keeps going until the sound has left
        default:      return false;
    }
}
void AmpEffect::setForce(int s, bool on) {
    switch (s) {
        case SGate: m_gate.force = on; break;       case SBoost: m_boost.force = on; break;   case STuner: m_tuner.force = on; break;
        case SVol: m_vol.force = on; break;         case SWhammy: m_whammy.force = on; break; case SHarm: m_harm.force = on; break;
        case SEnvf: m_envf.force = on; break;       case SVibe: m_vibe.force = on; break;     case SRotary: m_rotary.force = on; break;
        case SRing: m_ring.force = on; break;       case SCrush: m_crush.force = on; break;   case STape: m_tape.force = on; break;
        case SShim: m_shim.force = on; break;       case SAcou: m_acou.force = on; break;     case STalk: m_talk.force = on; break;
        case SSinh: m_sinh.force = on; break;       case SDop: m_dop.force = on; break;
        default: m_force = on; break;               // the built-in ones share one flag: one runs at a time
    }
}
// A pedal coming back on starts from silence, not from what it held when it went off
// (a delay would otherwise replay its old echoes). Clearing only: no allocation.
void AmpEffect::resetSlot(int s) {
    switch (s) {
        case SComp:   compEnv = 0.0f; break;
        case SWah:    wahFilt.reset(); wahEnv = 0.0f; break;
        case SOd:     m_boostAdaa.reset(); m_boostClip.reset(); break;
        case SFuzz:   fuzzHp.reset(); fuzzLo.reset(); fuzzHi.reset(); break;
        case SOct:    octTrack.reset(); octSmooth.reset(); octUpHp.reset(); octEnv = 0.0f; octSign = 0; break;
        case SMod:    std::fill(modDelayL.begin(), modDelayL.end(), 0.0f); std::fill(modDelayR.begin(), modDelayR.end(), 0.0f);
                      for (auto& a : phaserL) a.reset(); for (auto& a : phaserR) a.reset(); phaserZL = phaserZR = 0.0f; break;
        case SDelay:  std::fill(delayBufL.begin(), delayBufL.end(), 0.0f); std::fill(delayBufR.begin(), delayBufR.end(), 0.0f);
                      delayToneL.reset(); delayToneR.reset(); delaySmS = -1.0f; break;
        case SReverb: combBankL.reset(); combBankR.reset(); for (auto& a : apL) a.reset(); for (auto& a : apR) a.reset();
                      std::fill(preL.begin(), preL.end(), 0.0f); std::fill(preR.begin(), preR.end(), 0.0f); break;
        case SGate: m_gate.reset(); break;     case SBoost: m_boost.reset(); break;   case STuner: m_tuner.reset(); break;
        case SVol: m_vol.reset(); break;       case SWhammy: m_whammy.reset(); break; case SHarm: m_harm.reset(); break;
        case SEnvf: m_envf.reset(); break;     case SVibe: m_vibe.reset(); break;     case SRotary: m_rotary.reset(); break;
        case SRing: m_ring.reset(); break;     case SCrush: m_crush.reset(); break;   case STape: m_tape.reset(); break;
        case SShim: m_shim.reset(); break;     case SAcou: m_acou.reset(); break;     case STalk: m_talk.reset(); break;
        case SSinh: m_sinh.reset(); break;     case SDop: m_dop.reset(); break;
        default: break;
    }
}
void AmpEffect::runSlotSmooth(int s, float* buf, size_t n) {
    const float target = slotOn(s) ? 1.0f : 0.0f;
    float& g = m_fade[(size_t)s];
    if (g == target) { if (target > 0.5f) runSlot(s, buf, n); return; }   // steady: on, or skipped (costs nothing)
    if (g == 0.0f) resetSlot(s);
    const float step = 1.0f / (0.012f * (float)sr);
    for (size_t at = 0; at < n;) {
        const size_t len = std::min<size_t>(n - at, m_dry.size() / 2);
        float* b = buf + 2 * at;
        std::copy(b, b + 2 * len, m_dry.begin());
        setForce(s, true); runSlot(s, b, len); setForce(s, false);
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
    switch (s) {
        case SAmp:    runAmp(buf, n); break;
        case SComp:   processCompressor(buf, n); break;
        case SWah:    processWah(buf, n); break;
        case SOd:     processOd(buf, n); break;
        case SFuzz:   processFuzz(buf, n); break;
        case SOct:    processOctave(buf, n); break;
        case SMod:    processModulation(buf, n); break;
        case SDelay:  processDelay(buf, n); break;
        case SReverb: processReverb(buf, n); break;
        case SGate:   m_gate.process(buf, n); break;
        case SBoost:  m_boost.process(buf, n); break;
        case STuner:  m_tuner.process(buf, n); break;
        case SVol:    m_vol.process(buf, n); break;
        case SWhammy: m_whammy.process(buf, n); break;
        case SHarm:   m_harm.process(buf, n); break;
        case SEnvf:   m_envf.process(buf, n); break;
        case SVibe:   m_vibe.process(buf, n); break;
        case SRotary: m_rotary.process(buf, n); break;
        case SRing:   m_ring.process(buf, n); break;
        case SCrush:  m_crush.process(buf, n); break;
        case STape:   m_tape.process(buf, n); break;
        case SShim:   m_shim.process(buf, n); break;
        case SAcou:   m_acou.process(buf, n); break;
        case STalk:   m_talk.process(buf, n); break;
        case SSinh:   m_sinh.process(buf, n); break;
        case SDop:    m_dop.process(buf, n); break;
        default: break;
    }
}

void AmpEffect::updateWah(const float* buffer, size_t start, size_t len) {
    float pos;
    if (wahAuto > 0.5f) {
        float pk = 0.f;
        for (size_t i = start; i < start + len; ++i)
            pk = max(pk, std::fabs(0.5f * (buffer[2*i] + buffer[2*i+1])));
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
    Biquad t = Biquad::bandpass(sr, center, std::min(wahQ, 6.0f));
    wahFilt.b0 = t.b0; wahFilt.b1 = t.b1; wahFilt.b2 = t.b2;   // coefficients only: the sweep never clicks
    wahFilt.a1 = t.a1; wahFilt.a2 = t.a2;
}
// A guitar pedal is mono: wah, OD, fuzz and octave take the two sides summed.
void AmpEffect::processWah(float* buf, size_t n) {
    wahActive = (wahBypass > 0.5f || m_force) && (wahDepth > 0.001f);
    if (!wahActive) return;
    constexpr size_t kWahStep = 32;   // the band moves every 32 samples, not once per block
    m_wahMakeup = 5.6f * std::sqrt(std::min(wahQ, 6.0f));   // measured: the dry level at the default Q   // measured: about the dry level at any Q
    for (size_t i = 0; i < n; ++i) {
        if (i % kWahStep == 0) updateWah(buf, i, std::min(kWahStep, n - i));
        const float mono = 0.5f * (buf[2*i] + buf[2*i+1]);
        const float y = mono * 0.15f + wahFilt.process(mono) * 0.9f * m_wahMakeup;
        buf[2*i] = y; buf[2*i+1] = y;
    }
}
void AmpEffect::processOd(float* buf, size_t n) {
    if (boostType == 0 && !m_force) return;   // off is off: its BOOST knob too
    for (size_t i = 0; i < n; ++i) {
        const float b = sBoost.next(boostGain);           // BOOST: the pedal's output level
        float y = 0.5f * (buf[2*i] + buf[2*i+1]);
        if (boostType > 0) y = applyBoost(y);
        y *= b;
        buf[2*i] = y; buf[2*i+1] = y;
    }
}
void AmpEffect::processFuzz(float* buf, size_t n) {
    if (fuzzBypass < 0.5f && !m_force) return;
    const float g = 1.0f + fuzzSustain * fuzzSustain * 1.2f;     // up to ~120x, as a Muff
    const float t = fuzzTone / 10.0f;
    for (size_t i = 0; i < n; ++i) {
        const float x = fuzzHp.process(0.5f * (buf[2*i] + buf[2*i+1]));
        float y = m_fuzzOs.process(x, [g, k2 = fuzzClip](float u) {   // both stages at 4x: their harmonics stay where they belong
            return AmpShape::fastTanh(AmpShape::fastTanh(u * g) * k2) * 0.8f; });
        const float lo = fuzzLo.process(y), hi = fuzzHi.process(y);
        y = (lo * (1.0f - t) + hi * t * 1.6f) * fuzzLevel;        // the tone knob tilts, with the classic mid dip
        buf[2*i] = y; buf[2*i+1] = y;
    }
}
void AmpEffect::processOctave(float* buf, size_t n) {
    if (octBypass < 0.5f && !m_force) return;
    const float envK = 1.0f - std::exp(-1.0f / (0.010f * (float)sr * 4.0f));
    for (size_t i = 0; i < n; ++i) {
        const float x = 0.5f * (buf[2*i] + buf[2*i+1]);
        const float y = m_octOs.process(x, [&](float u) {
            octEnv += envK * (std::fabs(u) - octEnv);
            // -1: a flip-flop that changes side on every second crossing halves the pitch
            const float tr = octTrack.process(u);
            const int sign = tr > 0.002f ? 1 : tr < -0.002f ? -1 : octSign;   // hysteresis: noise does not toggle it
            if (sign > 0 && octSign <= 0) octFlip = !octFlip;
            octSign = sign;
            const float down = octSmooth.process((octFlip ? 1.0f : -1.0f) * octEnv * 1.6f);
            // +1: full-wave rectifying doubles the pitch; its DC goes
            const float up = octUpHp.process(std::fabs(u)) * 1.5f;
            return u * octDry + down * octDown + up * octUp; });
        buf[2*i] = y; buf[2*i+1] = y;
    }
}
void AmpEffect::runAmp(float* buffer, size_t frameCount) {
    for (size_t i = 0; i < frameCount; ++i) {
        float mono = 0.5f * (buffer[2*i] + buffer[2*i+1]);
        mono = dcBlock.process(mono);   // kill DC/rumble/hum before anything else touches it
        meterInPeak = (std::fabs(mono) > meterInPeak) ? std::fabs(mono) : meterInPeak * m_meterDecay;
        if (preampBypass > 0.5f) mono = gateBase(mono);
        sDrive.next(inputGain); sMaster.next(master); sSag.next(sagAmount);  // smooth core gains
        float y;
        if (m_blockCore) { float hs[16]; os.upBlock(mono, hs); coreBlock(hs, os.factor()); y = os.downBlock(hs); }
        else y = os.process(mono, [this](float u) { return ampCore(u); });   // the reference: one high-rate sample at a time
        buffer[2*i] = y; buffer[2*i+1] = y;
    }
}

// ── Main ────────────────────────────────────────────────────────────────────────
// AMP ON: off, the input comes out exactly as it went in; the switch crossfades.
void AmpEffect::process(float* buffer, size_t frameCount) {
    const float target = ampOn > 0.5f ? 1.0f : 0.0f;
    if (m_ampFade == target) { if (target > 0.5f) processOn(buffer, frameCount); else meterInPeak = meterOutPeak = 0.0f; return; }
    if (m_ampFade == 0.0f) for (int s = 0; s < kSlots; ++s) resetSlot(s);   // back on: no echoes from before
    const float step = 1.0f / (0.012f * (float)sr);
    for (size_t at = 0; at < frameCount;) {
        const size_t len = std::min<size_t>(frameCount - at, m_dryAll.size() / 2);
        float* b = buffer + 2 * at;
        std::copy(b, b + 2 * len, m_dryAll.begin());
        processOn(b, len);
        for (size_t i = 0; i < len; ++i) {
            m_ampFade = target > m_ampFade ? std::min(target, m_ampFade + step) : std::max(target, m_ampFade - step);
            const float g = 0.5f - 0.5f * std::cos(3.14159265f * m_ampFade);
            b[2 * i]     = m_dryAll[2 * i]     + (b[2 * i]     - m_dryAll[2 * i])     * g;
            b[2 * i + 1] = m_dryAll[2 * i + 1] + (b[2 * i + 1] - m_dryAll[2 * i + 1]) * g;
        }
        at += len;
    }
}
void AmpEffect::processOn(float* buffer, size_t frameCount) {
    ampEnableFTZ();                               // no denormal CPU spikes on tails

    // Nothing coming in and every tail long gone: the whole chain is idle, so an
    // amp on a quiet group costs nothing. 8 s covers the longest reverb or delay.
    {
        bool silent = true;
        for (size_t i = 0; i < frameCount * 2 && silent; ++i) silent = buffer[i] == 0.0f;
        m_silentFrames = silent ? m_silentFrames + (long long)frameCount : 0;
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

    // Per-block constants of the per-sample core (were recomputed every sample).
    { const float tb = AmpShape::fastTanh(preampBias); if (tb != m_tanhBias) { m_tanhBias = tb; m_normD = -1.0f; } }
    m_classA   = (powerClass == "A");
    m_gateAtk  = 1.0f - std::exp(-1.0f / (0.3f * 0.001f * (float)sr));
    m_gateRel  = 1.0f - std::exp(-1.0f / (gateReleaseMs * 0.001f * (float)sr));

    if (m_chainDirty.load(std::memory_order_acquire)) {   // a new pedal order, between blocks only
        std::unique_lock<std::mutex> lk(m_uiMutex, std::try_to_lock);
        if (lk.owns_lock()) { m_chain = m_chainUi; m_chainDirty.store(false, std::memory_order_relaxed); }
    }
    // Pedals before the amp, the amp, then its loop; the cabinet goes before or
    // after the loop's effects (FX ORDER), as on a real rig.
    for (const int s : m_chain) {
        runSlotSmooth(s, buffer, frameCount);   // the amp stage is a slot too: off, the sound passes it untouched
        if (s != SAmp) continue;
        if (fxOrder != 0) applyCabinet(buffer, frameCount);   // Post-Cab: the loop's effects after the speaker
    }
    if (fxOrder == 0) applyCabinet(buffer, frameCount);       // Pre-Cab: everything goes into the speaker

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
