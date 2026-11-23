#undef UNICODE
#undef _UNICODE
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>   // MAX_PATH / GetTempPathA / ShellExecuteA — no longer pulled in via Win32Panel.h

#include "AmpEffect.h"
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
        {"width",       &width,        0.0f, 1.0f},
        {"mic_pos",     &micPos,       0.0f, 1.0f},
        {"mic_dist",    &micDist,      1.0f, 100.0f},
        {"mic_angle",   &micAngle,     0.0f, 70.0f},
        {"mic2_dist",   &mic2Dist,     1.0f, 100.0f},
        {"mic2_angle",  &mic2Angle,    0.0f, 70.0f},
        {"mic2_level",  &mic2Level,    0.0f, 1.5f},
        {"room",        &roomAmount,   0.0f, 1.0f},
        {"wah_depth",   &wahDepth,     0.0f, 1.0f},
        {"wah_rate",    &wahRate,      0.1f, 8.0f},
        {"output_vol",  &outputVolume, 0.0f, 1.5f},
        {"cut",         &cut,          0.0f, 10.0f},
        {"comp_thresh", &compThreshold, 0.0f, 1.0f},
        {"comp_ratio",  &compRatio,     1.0f, 10.0f},
        {"comp_attack", &compAttack,    1.0f, 50.0f},
        {"comp_release",&compRelease,  10.0f, 400.0f},
        {"comp_mix",    &compMix,       0.0f, 1.0f},
        {"comp_knee",   &compKnee,      0.0f, 12.0f},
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
        {"tight",       &tightKnob,     0.0f, 10.0f},
        {"tone_stack",  &toneStackMode, 0.0f, 1.0f},
        {"tube_model",  &tubeModel,     0.0f, 1.0f},
        {"gate_release",&gateReleaseMs, 10.0f, 500.0f},
        {"gate_hold",   &gateHoldMs,    0.0f, 200.0f},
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
        {"boost_type",  nullptr, 0.0f, 4.0f, &boostType},
        {"fuzz_type",   nullptr, 0.0f, 2.0f, &fuzzType},
        {"fx_order",    nullptr, 0.0f, 1.0f, &fxOrder},
        {"cab_enclosure", nullptr, 0.0f, 4.0f, &cabEnc},
        {"cab_speaker", nullptr, 0.0f, 6.0f, &cabSpeaker},
        {"mic_type",    nullptr, 0.0f, 3.0f, &micType},
        {"mic2_mode",   nullptr, 0.0f, 2.0f, &mic2Mode},
        {"mic2_type",   nullptr, 0.0f, 3.0f, &mic2Type},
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
        {"oct_down2",   &octDown2,     0.0f, 1.0f},
        {"boost_asym",  &boostAsym,    0.0f, 1.0f},
        {"fuzz_asym",   &fuzzAsym,     0.0f, 1.0f},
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
        {"comp_auto", &compAuto, 0.0f, 1.0f},
        {"wah_auto", &wahAuto, 0.0f, 1.0f},
        {"wah_high", &wahMax, 800.0f, 2200.0f},
        {"fuzz_bass", &fuzzBass, 40.0f, 400.0f},
        {"fuzz_clip", &fuzzClip, 1.0f, 8.0f},
        {"oct_track", &octTrackHz, 120.0f, 600.0f},
        {"oct_tone", &octToneHz, 300.0f, 3000.0f},
        {"delay_tone", &delayToneHz, 1000.0f, 10000.0f},
        {"delay_taps", &delayTaps, 1.0f, 4.0f},
        {"mod_stages", &modStages, 2.0f, 12.0f},
        {"mod_spread", &modSpread, 0.0f, 1.0f},
        {"mod_voices", &modVoices, 1.0f, 4.0f},
        {"mod_shape",  &modShape,  0.0f, 1.0f},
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
        {"sinh_type", &m_sinh.type, 0.0f, 2.0f},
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
        {"fshift_bypass", &m_fshift.on, 0.0f, 1.0f},
        {"fshift_shift", &m_fshift.shift, -1.0f, 1.0f},
        {"fshift_feedback", &m_fshift.feedback, 0.0f, 0.9f},
        {"fshift_mode", &m_fshift.mode, 0.0f, 2.0f},
        {"fshift_mix", &m_fshift.mix, 0.0f, 1.0f},
        {"fshift_level", &m_fshift.level, 0.0f, 2.0f},
        {"tzf_bypass", &m_tzf.on, 0.0f, 1.0f},
        {"tzf_rate", &m_tzf.rate, 0.05f, 10.0f},
        {"tzf_depth", &m_tzf.depth, 0.1f, 4.0f},
        {"tzf_manual", &m_tzf.manual, -4.0f, 4.0f},
        {"tzf_feedback", &m_tzf.feedback, -0.95f, 0.95f},
        {"tzf_width", &m_tzf.width, 0.0f, 1.0f},
        {"tzf_shape", &m_tzf.shape, 0.0f, 1.0f},
        {"tzf_polarity", &m_tzf.polarity, 0.0f, 1.0f},
        {"tzf_blend", &m_tzf.blend, 0.0f, 1.0f},
        {"tzf_level", &m_tzf.level, 0.0f, 2.0f},
        {"ladder_bypass", &m_ladder.on, 0.0f, 1.0f},
        {"ladder_cutoff", &m_ladder.cutoff, 0.0f, 10.0f},
        {"ladder_resonance", &m_ladder.resonance, 0.0f, 1.0f},
        {"ladder_drive", &m_ladder.drive, 0.0f, 10.0f},
        {"ladder_mode", &m_ladder.mode, 0.0f, 3.0f},
        {"ladder_mix", &m_ladder.mix, 0.0f, 1.0f},
        {"ladder_level", &m_ladder.level, 0.0f, 2.0f},
        {"box_bypass", &m_box.on, 0.0f, 1.0f},
        {"box_w", &m_box.w, 3.0f, 40.0f},
        {"box_d", &m_box.d, 3.0f, 40.0f},
        {"box_h", &m_box.h, 2.5f, 15.0f},
        {"box_absorb", &m_box.absorb, 0.0f, 1.0f},
        {"box_mix", &m_box.mix, 0.0f, 1.0f},
        {"box_level", &m_box.level, 0.0f, 2.0f},
        {"apan_bypass", &m_apan.on, 0.0f, 1.0f},
        {"apan_rate", &m_apan.rate, 0.05f, 10.0f},
        {"apan_depth", &m_apan.depth, 0.0f, 1.0f},
        {"apan_shape", &m_apan.shape, 0.0f, 2.0f},
        {"apan_level", &m_apan.level, 0.0f, 2.0f},
        {"loop_bypass", &m_loop.on, 0.0f, 1.0f},
        {"loop_mode", &m_loop.mode, 0.0f, 3.0f},
        {"loop_fb", &m_loop.feedback, 0.0f, 1.0f},
        {"loop_level", &m_loop.level, 0.0f, 2.0f},
        {"bbd_bypass", &m_bbd.on, 0.0f, 1.0f},
        {"bbd_chip", &m_bbd.chip, 0.0f, 2.0f},
        {"bbd_time", &m_bbd.time, 5.0f, 410.0f},
        {"bbd_fb", &m_bbd.feedback, 0.0f, 0.95f},
        {"bbd_mix", &m_bbd.mix, 0.0f, 1.0f},
        {"bbd_tone", &m_bbd.tone, 1000.0f, 10000.0f},
        {"bbd_mod", &m_bbd.mod, 0.0f, 1.0f},
        {"bbd_level", &m_bbd.level, 0.0f, 2.0f},
        {"opto_bypass", &m_opto.on, 0.0f, 1.0f},
        {"opto_peak", &m_opto.peak, 0.0f, 10.0f},
        {"opto_gain", &m_opto.gain, 0.0f, 10.0f},
        {"opto_mode", &m_opto.mode, 0.0f, 1.0f},
        {"opto_mix", &m_opto.mix, 0.0f, 1.0f},
        {"ph90_bypass", &m_ph90.on, 0.0f, 1.0f},
        {"ph90_speed", &m_ph90.speed, 0.05f, 10.0f},
        {"ph90_depth", &m_ph90.depth, 0.0f, 1.0f},
        {"ph90_mix", &m_ph90.mix, 0.0f, 1.0f},
        {"chorus_bypass", &m_chorus.on, 0.0f, 1.0f},
        {"chorus_rate", &m_chorus.rate, 0.05f, 10.0f},
        {"chorus_depth", &m_chorus.depth, 0.0f, 1.0f},
        {"chorus_delay", &m_chorus.delay, 5.0f, 30.0f},
        {"chorus_voices", &m_chorus.voices, 1.0f, 4.0f},
        {"chorus_width", &m_chorus.width, 0.0f, 1.0f},
        {"chorus_shape", &m_chorus.shape, 0.0f, 1.0f},
        {"chorus_mode", &m_chorus.mode, 0.0f, 1.0f},
        {"chorus_tone", &m_chorus.tone, 2000.0f, 16000.0f},
        {"chorus_mix", &m_chorus.mix, 0.0f, 1.0f},
        {"chorus_angle", &m_chorus.angle, 0.0f, 1.0f},
        {"chorus_dist", &m_chorus.dist, 0.0f, 1.0f},
        {"chorus_level", &m_chorus.level, 0.0f, 2.0f},
        {"dist_bypass", &m_dist.on, 0.0f, 1.0f},
        {"dist_gain", &m_dist.gain, 0.0f, 10.0f},
        {"dist_tight", &m_dist.tight, 60.0f, 1500.0f},
        {"dist_mid", &m_dist.mid, -12.0f, 12.0f},
        {"dist_midf", &m_dist.midf, 300.0f, 2000.0f},
        {"dist_hicut", &m_dist.hicut, 2000.0f, 12000.0f},
        {"dist_diode", &m_dist.diode, 0.0f, 1.0f},
        {"dist_level", &m_dist.level, 0.0f, 2.0f},
        {"fold_bypass", &m_fold.on, 0.0f, 1.0f},
        {"fold_amount", &m_fold.amount, 1.0f, 16.0f},
        {"fold_sym", &m_fold.sym, -1.0f, 1.0f},
        {"fold_stages", &m_fold.stages, 1.0f, 4.0f},
        {"fold_shape", &m_fold.shape, 0.0f, 1.0f},
        {"fold_mix", &m_fold.mix, 0.0f, 1.0f},
        {"fold_level", &m_fold.level, 0.0f, 2.0f},
        {"cheb_bypass", &m_cheb.on, 0.0f, 1.0f},
        {"cheb_h2", &m_cheb.h2, 0.0f, 1.0f},
        {"cheb_h3", &m_cheb.h3, 0.0f, 1.0f},
        {"cheb_h4", &m_cheb.h4, 0.0f, 1.0f},
        {"cheb_h5", &m_cheb.h5, 0.0f, 1.0f},
        {"cheb_level", &m_cheb.level, 0.0f, 2.0f},
        {"fnx_bypass", &m_fnx.on, 0.0f, 1.0f},
        {"fnx_formula", &m_fnx.formula, 0.0f, 4.0f},
        {"fnx_a", &m_fnx.a, 0.0f, 4.0f},
        {"fnx_b", &m_fnx.b, 0.0f, 8.0f},
        {"fnx_drive", &m_fnx.drive, 0.2f, 8.0f},
        {"fnx_mix", &m_fnx.mix, 0.0f, 1.0f},
        {"zpl_bypass", &m_zpl.on, 0.0f, 1.0f},
        {"zpl_shape", &m_zpl.shape, 0.0f, 2.0f},
        {"zpl_p", &m_zpl.p, 0.5f, 3.0f},
        {"zpl_r", &m_zpl.r, 0.0f, 0.95f},
        {"zpl_drive", &m_zpl.drive, 0.2f, 3.0f},
        {"zpl_mix", &m_zpl.mix, 0.0f, 1.0f},
        {"lor_bypass", &m_lor.on, 0.0f, 1.0f},
        {"lor_target", &m_lor.target, 0.0f, 3.0f},
        {"lor_speed", &m_lor.speed, 0.05f, 5.0f},
        {"lor_chaos", &m_lor.chaos, 0.0f, 1.0f},
        {"lor_depth", &m_lor.depth, 0.0f, 1.0f},
        {"gli_bypass", &m_gli.on, 0.0f, 1.0f},
        {"gli_mode", &m_gli.mode, 0.0f, 2.0f},
        {"gli_size", &m_gli.sizeMs, 30.0f, 500.0f},
        {"gli_chance", &m_gli.chance, 0.0f, 1.0f},
        {"gli_mix", &m_gli.mix, 0.0f, 1.0f},
        {"grn_bypass", &m_grn.on, 0.0f, 1.0f},
        {"grn_size", &m_grn.sizeMs, 10.0f, 200.0f},
        {"grn_dens", &m_grn.dens, 1.0f, 60.0f},
        {"grn_spread", &m_grn.spread, 0.0f, 1.0f},
        {"grn_freeze", &m_grn.freeze, 0.0f, 1.0f},
        {"grn_mix", &m_grn.mix, 0.0f, 1.0f},
        {"spc_bypass", &m_spc.on, 0.0f, 1.0f},
        {"spc_freeze", &m_spc.freeze, 0.0f, 1.0f},
        {"spc_smear", &m_spc.smear, 0.0f, 1.0f},
        {"spc_blur", &m_spc.blur, 0.0f, 1.0f},
        {"spc_mix", &m_spc.mix, 0.0f, 1.0f},
        {"string_bypass", &m_str.on, 0.0f, 1.0f},
        {"string_mode", &m_str.mode, 0.0f, 2.0f},
        {"string_pitch", &m_str.pitch, 28.0f, 76.0f},
        {"string_decay", &m_str.decay, 0.2f, 8.0f},
        {"string_material", &m_str.material, 0.0f, 1.0f},
        {"string_mix", &m_str.mix, 0.0f, 1.0f},
        {"cor_bypass", &m_cor.on, 0.0f, 1.0f},
        {"cor_bits", &m_cor.bits, 4.0f, 16.0f},
        {"cor_chance", &m_cor.chance, 0.0f, 1.0f},
        {"cor_which", &m_cor.which, 0.0f, 1.0f},
        {"cor_mix", &m_cor.mix, 0.0f, 1.0f},
        {"htr_bypass", &m_htr.on, 0.0f, 1.0f},
        {"htr_rate", &m_htr.rate, 0.5f, 12.0f},
        {"htr_depth", &m_htr.depth, 0.0f, 1.0f},
        {"htr_xover", &m_htr.xover, 300.0f, 1500.0f},
        {"htr_shape", &m_htr.shape, 0.0f, 1.0f},
        {"swl_bypass", &m_swl.on, 0.0f, 1.0f},
        {"swl_sens", &m_swl.sens, 0.0f, 1.0f},
        {"swl_rise", &m_swl.riseMs, 50.0f, 2000.0f},
        {"swl_curve", &m_swl.curve, 0.0f, 1.0f},
        {"revdly_bypass", &m_rev.on, 0.0f, 1.0f},
        {"revdly_time", &m_rev.timeMs, 100.0f, 1000.0f},
        {"revdly_fb", &m_rev.fb, 0.0f, 0.8f},
        {"revdly_mix", &m_rev.mix, 0.0f, 1.0f},
        {"drop_bypass", &m_drop.on, 0.0f, 1.0f},
        {"drop_semi", &m_drop.semi, -12.0f, 12.0f},
        {"drop_mix", &m_drop.mix, 0.0f, 1.0f},
        {"drop_tight", &m_drop.tight, 0.0f, 1.0f},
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
    out["power_class"] = powerClass;
    { int ne; const cabmic::Enclosure* E = cabmic::enclosureTable(ne); static const char* key[] = { "1x12", "2x12", "4x12", "open_back", "bass_8x10" }; out["cabinet_type"] = key[std::clamp(cabEnc, 0, ne - 1)]; (void)E; }
    out["wah_mode"] = wahMode;
    {
        std::string order;
        for (const int s : m_chainUi) { if (!order.empty()) order += ","; order += slotKey(s); }
        out["chain_order"] = order;
    }
    sprintf_s(b, "%.9g", midFreqHz);  out["mid_freq_hz"] = b;
    sprintf_s(b, "%.9g", bias);       out["power_bias"] = b;
    sprintf_s(b, "%.9g", wahMin);     out["wah_min_hz"] = b;
    sprintf_s(b, "%.9g", wahMax);     out["wah_max_hz"] = b;
    sprintf_s(b, "%d", (int)preampStages); out["preamp_stages"] = b;
    out["frozen"] = m_frozen.load() ? "1" : "0";   // remembered with the settings
    return out;
}

std::string AmpEffect::voicingSummary() const {
    int ne; const cabmic::Enclosure* E = cabmic::enclosureTable(ne);
    return model + " | " + powerClass + " | cab:" + (cabOn > 0.5f ? std::string(E[std::clamp(cabEnc, 0, ne - 1)].name) : std::string("off"))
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
    gateHoldMs = std::clamp(std::stof(get("gate_hold", "40.0")), 0.0f, 200.0f);

    bass      = std::stof(get("bass",   "5.0"));
    mid       = std::stof(get("mid",    "5.0"));
    treble    = std::stof(get("treble", "5.0"));
    midFreqHz = std::stof(get("mid_freq_hz", "650.0"));
    scoop     = std::stof(get("scoop", "0.0"));
    toneModel = get("tone_model", "american");
    { const char* tkDef = model == "bass" ? "0.5" : model == "hi_gain" ? "5.5" : model == "lead" ? "4.5" : model == "crunch" ? "3.5" : model == "acoustic" ? "1.5" : "2.0";
      tightKnob = std::clamp(std::stof(get("tight", tkDef)), 0.0f, 10.0f); toneStackMode = get("tone_stack", "0") == "1" ? 1.0f : 0.0f; tubeModel = get("tube_model", "1") == "0" ? 0.0f : 1.0f; /* Soft clip is the tuned default; Triode (Koren 12AX7) is opt-in */ }

    master      = std::stof(get("master", "5.0"));
    powerClass  = get("power_class", "AB");
    bias        = std::clamp(std::stof(get("power_bias", "0.5")), 0.0f, 1.0f);
    sagAmount   = std::clamp(std::stof(get("sag", "0.25")), 0.0f, 1.0f);
    negFeedback = std::clamp(std::stof(get("negative_feedback", "0.5")), 0.0f, 1.0f);
    powerScale  = std::clamp(std::stof(get("power_scale", "1.0")), 0.05f, 1.0f);

    presence  = std::stof(get("presence", "5.0"));
    resonance = std::stof(get("resonance", "5.0"));

    cabOn     = (get("cabinet_on", "1") != "0") ? 1.0f : 0.0f;
    {   // the enclosure by its old name; the older "mic_axis" (1 = on-axis) is the new position (0 = the cap) turned round
        const std::string ct = get("cabinet_type", "4x12");
        static const char* key[] = { "1x12", "2x12", "4x12", "open_back", "bass_8x10" };
        for (int k = 0; k < 5; ++k) if (ct == key[k]) cabEnc = k;
        cabEnc = std::clamp(std::stoi(get("cab_enclosure", std::to_string(cabEnc))), 0, 4);
        cabSpeaker = std::clamp(std::stoi(get("cab_speaker", "0")), 0, 6);
        micType = std::clamp(std::stoi(get("mic_type", "0")), 0, 3);
        mic2Mode = std::clamp(std::stoi(get("mic2_mode", "0")), 0, 2); mic2Type = std::clamp(std::stoi(get("mic2_type", "2")), 0, 3);
        micPos = std::clamp(std::stof(get("mic_pos", std::to_string(1.0f - std::clamp(std::stof(get("mic_axis", "0.65")), 0.0f, 1.0f)))), 0.0f, 1.0f);
        micDist = std::clamp(std::stof(get("mic_dist", "5")), 1.0f, 100.0f); micAngle = std::clamp(std::stof(get("mic_angle", "0")), 0.0f, 70.0f);
        mic2Dist = std::clamp(std::stof(get("mic2_dist", "20")), 1.0f, 100.0f); mic2Angle = std::clamp(std::stof(get("mic2_angle", "25")), 0.0f, 70.0f);
        mic2Level = std::clamp(std::stof(get("mic2_level", "0.7")), 0.0f, 1.5f);
    }
    lowCut    = std::clamp(std::stof(get("low_cut",  "80.0")), 20.0f, 400.0f);    // 0 Hz = a pole ON the unit circle
    highCut   = std::clamp(std::stof(get("high_cut", "5200.0")), 1500.0f, 12000.0f);
    roomAmount= std::clamp(std::stof(get("room", "0.0")), 0.0f, 1.0f);
    width     = std::clamp(std::stof(get("width", "0.25")), 0.0f, 1.0f);

    outputVolume = std::clamp(std::stof(get("output_volume", "0.7")), 0.0f, 1.5f);

    wahMode  = get("wah_mode", "lfo");
    wahRate  = std::clamp(std::stof(get("wah_rate",   "2.0")), 0.1f, 8.0f);
    wahDepth = std::clamp(std::stof(get("wah_depth", "0.8")), 0.0f, 1.0f);
    wahQ     = std::clamp(std::stof(get("wah_q",      "4.0")), 0.5f, 12.0f);
    wahMin   = std::stof(get("wah_min_hz", "400.0"));
    wahMax   = std::stof(get("wah_max_hz", "1800.0"));
    wahMin   = std::clamp(wahMin, 80.0f, 8000.0f);
    wahMax   = std::clamp(wahMax, wahMin, 10000.0f);
    wahAuto  = wahMode == "auto" ? 1.0f : 0.0f;

    compThreshold = std::clamp(std::stof(get("comp_thresh", "0.2")), 0.0f, 1.0f);
    compRatio     = std::clamp(std::stof(get("comp_ratio", "4.0")), 1.0f, 10.0f);
    compAttack    = std::clamp(std::stof(get("comp_attack", "5.0")), 1.0f, 50.0f);
    compRelease   = std::clamp(std::stof(get("comp_release", "80.0")), 10.0f, 400.0f);
    compMix       = std::clamp(std::stof(get("comp_mix", "0.5")), 0.0f, 1.0f);

    boostGain  = std::clamp(std::stof(get("boost_gain", "1.0")), 1.0f, 10.0f);
    boostType  = std::clamp(std::stoi(get("boost_type", "0")), 0, 4);
    fuzzType   = std::clamp(std::stoi(get("fuzz_type", "0")), 0, 2);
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

    compBypass   = std::clamp(std::stof(get("comp_bypass", "0.0")), 0.0f, 1.0f);
    modBypass    = std::clamp(std::stof(get("mod_bypass", "0.0")), 0.0f, 1.0f);
    delayBypass  = std::clamp(std::stof(get("delay_bypass", "0.0")), 0.0f, 1.0f);
    reverbBypass = std::clamp(std::stof(get("reverb_bypass", "0.0")), 0.0f, 1.0f);
    preampBypass = std::clamp(std::stof(get("preamp_bypass", "1.0")), 0.0f, 1.0f);
    ampOn        = std::clamp(std::stof(get("amp_bypass", "1.0")), 0.0f, 1.0f);
    ampStageOn   = std::clamp(std::stof(get("ampstage_bypass", "1.0")), 0.0f, 1.0f);
    eqBypass     = std::clamp(std::stof(get("eq_bypass", "1.0")), 0.0f, 1.0f);
    powerBypass  = std::clamp(std::stof(get("power_bypass", "1.0")), 0.0f, 1.0f);
    wahBypass    = std::clamp(std::stof(get("wah_bypass", "0.0")), 0.0f, 1.0f);
    fuzzBypass   = std::clamp(std::stof(get("fuzz_bypass", "0")), 0.0f, 1.0f);
    fuzzSustain  = std::clamp(std::stof(get("fuzz_sustain", "6")), 0.0f, 10.0f);
    fuzzTone     = std::clamp(std::stof(get("fuzz_tone", "5")), 0.0f, 10.0f);
    fuzzLevel    = std::clamp(std::stof(get("fuzz_level", "0.25")), 0.0f, 1.5f);
    { const int pf = sr < 88200.0 ? 4 : (sr < 176400.0 ? 2 : 1);   // see AmpEffect.h
      m_fuzzOs.init(pf, 100.0, true); m_octOs.init(pf, 100.0, true); m_odOs.init(sr < 176400.0 ? 2 : 1, 100.0, true); m_tsOs.init(sr < 88200.0 ? 4 : (sr < 176400.0 ? 2 : 1), 100.0, true); m_octFac = pf; m_cirOs.init(sr < 176400.0 ? 2 : 1, 100.0, true); const double fo = sr * (double)m_cirOs.factor(); m_cirBoost.init(fo, pedals::CircuitFx::Treble); m_cirFuzz.init(fo, fuzzType == 1 ? pedals::CircuitFx::Muff : pedals::CircuitFx::Face); m_cirFuzzKind = fuzzType; m_cirBoost.setup(boostDrive / 10.0, 0.0); m_cirFuzz.setup(fuzzSustain / 10.0, fuzzTone / 10.0); }   // the overdrive: ADAA + 2x is as clean as 4x (measured)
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
        static const char* own[] = { "ngate_", "cboost_", "tuner_", "vol_", "whammy_", "harm_", "envf_", "vibe_", "rotary_", "ring_", "crush_", "tape_", "shim_", "acou_", "talk_", "sinh_", "dop_", "fold_", "cheb_", "fnx_", "zpl_", "lor_", "gli_", "grn_", "spc_", "string_", "cor_", "htr_", "swl_", "revdly_", "drop_", "dist_", "chorus_", "fshift_", "tzf_", "ladder_", "box_", "apan_", "loop_", "bbd_", "opto_", "ph90_",
            "comp_makeup", "comp_auto", "wah_auto", "wah_high", "fuzz_bass", "fuzz_clip", "oct_track", "oct_tone", "delay_tone", "reverb_tone", "comp_knee", "oct_down2", "boost_asym", "fuzz_asym", "delay_taps", "mod_stages", "mod_spread", "mod_voices", "mod_shape" };
        bool mine = false;
        for (const char* o : own) mine = mine || std::strncmp(q.name, o, std::strlen(o)) == 0;
        auto it = p.find(q.name);
        if (mine && q.ptr && it != p.end() && !it->second.empty()) { try { *q.ptr = std::clamp(std::stof(it->second), q.lo, q.hi); } catch (...) {} }
    }
    m_boost.init(sr); m_vol.init(sr);
    m_gate.init(sr); m_tuner.init(sr); m_whammy.init(sr); m_harm.init(sr); m_envf.init(sr); m_vibe.init(sr);
    m_rotary.init(sr); m_ring.init(sr); m_tape.init(sr); m_shim.init(sr); m_crush.init(sr); m_acou.init(sr); m_talk.init(sr); m_sinh.init(sr); m_dop.init(sr);
    m_fold.init(sr); m_cheb.init(sr); m_fnx.init(sr); m_zpl.init(sr); m_lor.init(sr); m_gli.init(sr); m_grn.init(sr); m_spc.init(sr); m_str.init(sr); m_cor.init(sr); m_htr.init(sr); m_swl.init(sr); m_rev.init(sr); m_drop.init(sr); m_dist.init(sr); m_chorus.init(sr); m_cry.init(sr);
    { static const double hall[8] = { 53, 61, 71, 83, 97, 109, 127, 139 }, room[8] = { 11, 13, 17, 19, 23, 29, 31, 37 }; m_fdnHall.init(sr, hall); m_fdnRoom.init(sr, room); }   /* Hall and Room: Jot & Chaigne FDNs */ m_fshift.init(sr); m_tzf.init(sr); m_ladder.init(sr); m_box.init(sr); m_apan.init(sr); m_loop.init(sr); m_bbd.init(sr); m_opto.init(sr); m_ph90.init(sr); m_spring.init(sr);
    m_dry.assign(4096 * 2, 0.0f);
    m_dryAll.assign(4096 * 2, 0.0f);
    m_ampFade = ampOn > 0.5f ? 1.0f : 0.0f;
    for (int s = 0; s < kSlots; ++s) m_fade[(size_t)s] = slotOn(s) ? 1.0f : 0.0f;   // what is on at load is on, no fade-in

    // ── Fixed-size buffers (allocated ONCE — never on the audio thread) ───────
    delayBufL.assign((size_t)(sr * 2.0), 0.0f);
    delayBufR.assign((size_t)(sr * 2.0), 0.0f);
    modDelayL.assign((size_t)(sr * 0.05), 0.0f);
    modDelayR.assign((size_t)(sr * 0.05), 0.0f);
    m_plate.init(sr);
    preL.assign((size_t)(sr * 0.2) + 4, 0.0f);
    preR.assign((size_t)(sr * 0.2) + 4, 0.0f);
    // Cabinet room early-reflection lines: sized from sr with headroom, instead
    // of the old fixed 2048-sample array that overflowed past ~46 kHz.
    m_cab.init(sr);          // 30 ms of ring per side (power of two): a few KB, the old room lines were 100 ms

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
    {"gate_release","GATE REL","PREAMP"}, {"gate_hold","GATE HOLD","PREAMP"}, {"tight","TIGHT","PREAMP"}, {"tube_model","TUBE","PREAMP"},
    {"eq_bypass","TONE","TONE STACK"}, {"tone_stack","STACK","TONE STACK"}, {"bass","BASS","TONE STACK"}, {"mid","MIDDLE","TONE STACK"},
    {"treble","TREBLE","TONE STACK"}, {"scoop","SCOOP","TONE STACK"}, {"cut","CUT","TONE STACK"},
    {"power_bypass","POWER","POWER AMP"}, {"master","MASTER","POWER AMP"}, {"sag","SAG","POWER AMP"},
    {"neg_feedback","NFB","POWER AMP"}, {"power_scale","WATTS","POWER AMP"}, {"presence","PRESENCE","POWER AMP"},
    {"resonance","RESONANCE","POWER AMP"}, {"tube_type","TUBES","POWER AMP"},
    {"boost_type","TYPE","PEDALS"}, {"boost_gain","BOOST","PEDALS"}, {"boost_drive","DRIVE","PEDALS"}, {"boost_asym","ASYM","PEDALS"},
    {"comp_bypass","COMP","PEDALS"}, {"comp_thresh","THRESH","PEDALS"}, {"comp_ratio","RATIO","PEDALS"},
    {"comp_attack","ATK","PEDALS"}, {"comp_release","REL","PEDALS"}, {"comp_mix","MIX","PEDALS"}, {"comp_makeup","MAKEUP","PEDALS"}, {"comp_auto","AUTO","PEDALS"}, {"comp_knee","KNEE dB","PEDALS"},
    {"wah_bypass","WAH","PEDALS"}, {"wah_depth","DEPTH","PEDALS"}, {"wah_rate","RATE","PEDALS"}, {"wah_auto","MODE","PEDALS"}, {"wah_high","TOP","PEDALS"},
    {"fuzz_bypass","FUZZ","PEDALS"}, {"fuzz_type","TYPE","PEDALS"}, {"fuzz_sustain","SUSTAIN","PEDALS"}, {"fuzz_tone","TONE","PEDALS"}, {"fuzz_level","LEVEL","PEDALS"}, {"fuzz_bass","BASS CUT","PEDALS"}, {"fuzz_clip","CLIP","PEDALS"}, {"fuzz_asym","ASYM","PEDALS"},
    {"oct_bypass","OCTAVE","PEDALS"}, {"oct_down","-1","PEDALS"}, {"oct_down2","-2","PEDALS"}, {"oct_up","+1","PEDALS"}, {"oct_dry","DRY","PEDALS"}, {"oct_track","TRACK","PEDALS"}, {"oct_tone","SUB TONE","PEDALS"},
    {"ngate_bypass","GATE","PEDALS"}, {"ngate_thresh","THRESH","PEDALS"}, {"ngate_release","REL","PEDALS"}, {"ngate_hyst","HYST dB","PEDALS"}, {"ngate_attack","ATTACK","PEDALS"}, {"cboost_bypass","BOOST","PEDALS"}, {"cboost_db","dB","PEDALS"}, {"tuner_bypass","TUNER","PEDALS"}, {"tuner_out","OUTPUT","PEDALS"}, {"tuner_cal","CAL","PEDALS"}, {"vol_bypass","VOLUME","PEDALS"}, {"vol_level","LEVEL","PEDALS"}, {"whammy_bypass","PITCH","PEDALS"}, {"whammy_shift","SHIFT","PEDALS"}, {"whammy_mix","MIX","PEDALS"}, {"whammy_window","WINDOW","PEDALS"}, {"harm_bypass","HARMONY","PEDALS"}, {"harm_interval","STEP","PEDALS"}, {"harm_mix","MIX","PEDALS"}, {"harm_window","WINDOW","PEDALS"}, {"harm_pan","PAN","PEDALS"}, {"envf_bypass","ENV FILTER","PEDALS"}, {"envf_sens","SENS","PEDALS"}, {"envf_range","RANGE","PEDALS"}, {"envf_q","PEAK","PEDALS"}, {"envf_decay","DECAY","PEDALS"}, {"envf_low","LOW Hz","PEDALS"}, {"vibe_bypass","VIBE","PEDALS"}, {"vibe_rate","RATE","PEDALS"}, {"vibe_depth","DEPTH","PEDALS"}, {"vibe_mix","MIX","PEDALS"}, {"vibe_shape","SHAPE","PEDALS"}, {"rotary_bypass","ROTARY","PEDALS"}, {"rotary_fast","SPEED","PEDALS"}, {"rotary_drive","DRIVE","PEDALS"}, {"rotary_mix","MIX","PEDALS"}, {"rotary_ramp","RAMP s","PEDALS"}, {"rotary_horn","HORN Hz","PEDALS"}, {"ring_bypass","RING MOD","PEDALS"}, {"ring_freq","FREQ","PEDALS"}, {"ring_mix","MIX","PEDALS"}, {"crush_bypass","CRUSHER","PEDALS"}, {"crush_bits","BITS","PEDALS"}, {"crush_down","DOWN","PEDALS"}, {"crush_mix","MIX","PEDALS"}, {"tape_bypass","TAPE ECHO","PEDALS"}, {"tape_time","TIME","PEDALS"}, {"tape_fb","RPT","PEDALS"}, {"tape_wow","WOW","PEDALS"}, {"tape_mix","MIX","PEDALS"}, {"tape_tone","TONE","PEDALS"}, {"tape_drive","SAT","PEDALS"}, {"shim_bypass","SHIMMER","PEDALS"}, {"shim_decay","DECAY","PEDALS"}, {"shim_amount","OCT UP","PEDALS"}, {"shim_mix","MIX","PEDALS"}, {"shim_tone","TONE","PEDALS"}, {"shim_shift","SHIFT","PEDALS"},
    {"acou_bypass","ACOUSTIC","PEDALS"}, {"acou_body","BODY","PEDALS"}, {"acou_top","TOP","PEDALS"}, {"acou_level","LEVEL","PEDALS"}, {"acou_scoop","SCOOP dB","PEDALS"}, {"acou_room","ROOM","PEDALS"}, {"talk_bypass","TALK BOX","PEDALS"}, {"talk_vowel","VOWEL","PEDALS"}, {"talk_talk","TALK","PEDALS"}, {"talk_mouth","MOUTH","PEDALS"}, {"talk_level","LEVEL","PEDALS"}, {"talk_speed","SPEED","PEDALS"},
    {"sinh_bypass","SINH(z)","PEDALS"}, {"sinh_mode","MODE","PEDALS"}, {"sinh_type","SERIES","PEDALS"}, {"sinh_drive","A","PEDALS"}, {"sinh_harm","HARM","PEDALS"}, {"sinh_tame","TAME","PEDALS"}, {"sinh_mix","MIX","PEDALS"}, {"sinh_level","LEVEL","PEDALS"},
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
    {"dist_bypass","DIST","PEDALS"}, {"dist_gain","GAIN","PEDALS"}, {"dist_tight","TIGHT","PEDALS"}, {"dist_mid","MID","PEDALS"}, {"dist_midf","MID Hz","PEDALS"}, {"dist_hicut","HI CUT","PEDALS"}, {"dist_diode","DIODE","PEDALS"}, {"dist_level","LEVEL","PEDALS"},
    {"fold_bypass","FOLD","PEDALS"}, {"fold_amount","FOLD","PEDALS"}, {"fold_sym","SYMM","PEDALS"}, {"fold_stages","STAGES","PEDALS"}, {"fold_shape","SHAPE","PEDALS"}, {"fold_mix","MIX","PEDALS"}, {"fold_level","LEVEL","PEDALS"},
    {"cheb_bypass","HARMONIC","PEDALS"}, {"cheb_h2","H2","PEDALS"}, {"cheb_h3","H3","PEDALS"}, {"cheb_h4","H4","PEDALS"}, {"cheb_h5","H5","PEDALS"}, {"cheb_level","LEVEL","PEDALS"},
    {"fnx_bypass","f(x)","PEDALS"}, {"fnx_formula","FORMULA","PEDALS"}, {"fnx_a","A","PEDALS"}, {"fnx_b","B","PEDALS"}, {"fnx_drive","DRIVE","PEDALS"}, {"fnx_mix","MIX","PEDALS"},
    {"zpl_bypass","Z-PLANE","PEDALS"}, {"zpl_shape","MAP","PEDALS"}, {"zpl_p","P","PEDALS"}, {"zpl_r","R","PEDALS"}, {"zpl_drive","A","PEDALS"}, {"zpl_mix","MIX","PEDALS"},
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
    {"delay_bypass","DELAY","EFFECTS"}, {"delay_time","TIME","EFFECTS"}, {"delay_fb","RPT","EFFECTS"}, {"delay_mix","MIX","EFFECTS"}, {"delay_tone","TONE","EFFECTS"}, {"delay_taps","TAPS","EFFECTS"},
    {"reverb_bypass","REVERB","EFFECTS"}, {"reverb_type","TYPE","EFFECTS"}, {"reverb_decay","DECAY","EFFECTS"},
    {"reverb_predelay","PRE","EFFECTS"}, {"reverb_mix","MIX","EFFECTS"}, {"reverb_tone","TONE","EFFECTS"},
    {"cab_on","CABINET","CABINET"}, {"cab_enclosure","ENCLOSURE","CABINET"}, {"cab_speaker","SPEAKER","CABINET"},
    {"mic_type","MIC","CABINET"}, {"mic_pos","POSITION","CABINET"}, {"mic_dist","DISTANCE cm","CABINET"},
    {"mic_angle","ANGLE","CABINET"}, {"room","ROOM","CABINET"}, {"width","WIDTH","CABINET"},
    {"mic2_mode","MIC 2","CABINET"}, {"mic2_type","TYPE 2","CABINET"}, {"mic2_level","LEVEL 2","CABINET"},
    {"mic2_dist","DIST 2 cm","CABINET"}, {"mic2_angle","ANGLE 2","CABINET"}, {"low_cut","LOW CUT","CABINET"},
    {"high_cut","HIGH CUT","CABINET"}, {"fx_order","FX ORDER","CABINET"},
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
            if (n == "mod_type")         FxUiHost::setParam(row, p.name, label, group, 0, 4, uiValueOf(p), fxui::Kind::Selector, {"Tremolo","Chorus","Flanger","Phaser","Vibrato"});
            else if (n == "reverb_type") FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"Spring","Hall","Plate","Room"});
            else if (n == "tube_type")   FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"6L6","EL34","KT88","6V6"});
            else if (n == "boost_type")  FxUiHost::setParam(row, p.name, label, group, 0, 4, uiValueOf(p), fxui::Kind::Selector, {"Off","Mid-hump","Blues","Distort","Treble"});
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
            else if (n == "chorus_mode") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Hi-Fi","BBD"});
            else if (n == "dist_diode") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Silicon","Germanium"});
            else if (n == "fold_shape") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Sine","Triangle"});
            else if (n == "fnx_formula") FxUiHost::setParam(row, p.name, label, group, 0, 4, uiValueOf(p), fxui::Kind::Selector, {"e^u","cos(cos u)","u e^-u2","tanh cos","atan"});
            else if (n == "zpl_shape") FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"z^p","sin z","Moebius"});
            else if (n == "lor_target") FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"Filter","Pitch","Volume","Pan"});
            else if (n == "gli_mode") FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"Stutter","Reverse","Tape stop"});
            else if (n == "grn_freeze") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Live","Freeze"});
            else if (n == "spc_freeze") FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Live","Freeze"});
            else if (n == "string_mode") FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"String","Bar","Bell"});
            else if (n == "tube_model")  FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Triode","Soft clip"});
            else if (n == "tone_stack")  FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Interacting","Shelves"});
            else if (n == "fx_order")    FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Selector, {"Pre-Cab","Post-Cab"});
            else if (n == "cab_enclosure") FxUiHost::setParam(row, p.name, label, group, 0, 4, uiValueOf(p), fxui::Kind::Selector, {"1x12","2x12","4x12","Open back","8x10 bass"});
            else if (n == "cab_speaker") FxUiHost::setParam(row, p.name, label, group, 0, 6, uiValueOf(p), fxui::Kind::Selector, {"Own","Vintage 25","Modern 60","British 75","Alnico blue","Jazz 12","Bass 10"});
            else if (n == "mic_type" || n == "mic2_type") FxUiHost::setParam(row, p.name, label, group, 0, 3, uiValueOf(p), fxui::Kind::Selector, {"Dynamic","Dyn large","Ribbon","Condenser"});
            else if (n == "mic2_mode")   FxUiHost::setParam(row, p.name, label, group, 0, 2, uiValueOf(p), fxui::Kind::Selector, {"Off","Blend","Stereo"});
            else if (n.find("_bypass") != std::string::npos || n == "cab_on")
                                         FxUiHost::setParam(row, p.name, label, group, 0, 1, uiValueOf(p), fxui::Kind::Toggle);
            else                         FxUiHost::setParam(row, p.name, label, group, p.lo, p.hi, uiValueOf(p));
            { const auto dit = kDefaults.find(p.name); row.def = dit != kDefaults.end() ? dit->second : row.value; }
        }
        s.paramCount = k;
    };
    cb.tick = [this](fxui::Shared& s) {
        const int n = std::min<int>(s.paramCount, (int)m_uiTable.size());
        for (int i = 0; i < n; ++i) s.params[i].value = uiValueOf(m_uiTable[(size_t)i]);
        s.meterIn = meterInPeak; s.meterOut = meterOutPeak; s.sampleRate = (float)sr;
        if (++m_cpuTick >= 8) {   // the UI ticks every 16 ms: one history point every 8 ticks
            m_cpuTick = 0; const double busy = m_cpuBusy.load(std::memory_order_relaxed), wall = m_cpuWall.load(std::memory_order_relaxed);
            const double dw = wall - m_cpuWall0, db = busy - m_cpuBusy0; m_cpuBusy0 = busy; m_cpuWall0 = wall;
            const float avg = dw > 1e-6 ? (float)(db / dw) : 0.0f, pk = m_cpuPeak.exchange(0.0f, std::memory_order_relaxed);
            for (int i = 0; i + 1 < fxui::kCpuPoints; ++i) { s.cpuAvg[i] = s.cpuAvg[i + 1]; s.cpuPeak[i] = s.cpuPeak[i + 1]; }
            s.cpuAvg[fxui::kCpuPoints - 1] = avg; s.cpuPeak[fxui::kCpuPoints - 1] = std::max(pk, avg); s.cpuNow = avg;
        }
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
      keep(octTrack, Biquad::lowpass(sr * m_octFac, octTrackHz, 0.9));     // the octave runs at its oversampled rate
      keep(octSmooth, Biquad::lowpass(sr * m_octFac, octToneHz, 0.707));
      keep(octUpHp, Biquad::highpass(sr * m_octFac, 90.0, 0.707));
      keep(octSmooth2, Biquad::lowpass(sr * m_octFac, std::min(octToneHz * 0.6, 600.0), 0.707)); }
    // Bright cap = treble bleed across the gain pot: strongest at LOW gain and
    // fading out as gain rises (the pot's resistance stops shunting it). It
    // used to grow with gain (3 + 1.5*drive dB -> +18 dB of 2 kHz shelf at full
    // gain, right before the clipping stages): that was the fizz.
    brightCap.setCoefs(Biquad::highShelf(f, 2000.0, 6.0 * (1.0 - std::clamp((inputGain - 0.1) / 9.9, 0.0, 1.0)), 0.8));

    // The coupling capacitors between gain stages. Only the FIRST sits at the TIGHT frequency (a metal player's tight low end: the Tube-Screamer-in-front trick);
    // the rest follow it at 90 % (never under 35 Hz, 25 Hz for the bass voicing). They used to be 110 Hz EACH: a 4th-order high-pass over four stages that took the
    // low E (82 Hz) down by 30 dB (no body). At 35 Hz each the stages hold their saturation for 100 ms after the note stops (no tightness): 90 % of TIGHT is both.
    {
        const double tight = 30.0 * std::pow(10.0, std::clamp((double)tightKnob, 0.0, 10.0) / 10.0), rest = (model == "bass") ? 25.0 : 35.0;
        const double later = std::max(rest, 0.9 * tight);   // the later stages follow the first at 90 % (measured: the chug stops dead 20 dB down in 100 ms instead of ringing on at full level)
        for (size_t k = 0; k < interStageHP.size(); ++k) interStageHP[k].setCoefs(Biquad::highpass(f, k == 0 ? tight : later, 0.707));
    }

    double bassHz = 110, midHz = midFreqHz, trebHz = 2600;
    if (toneModel == "british") { bassHz = 130; trebHz = 3000; }
    else if (toneModel == "modern") { bassHz = 100; trebHz = 3500; }
    m_fmvOn = toneStackMode < 0.5f;
    if (m_fmvOn) {   // the interacting network: the amp the TONE MODEL names, the three pots, one filter
        const int mi = toneModel == "british" ? 4 : toneModel == "modern" ? 2 : toneModel == "twin" ? 1 : toneModel == "vox" ? 3 : toneModel == "princeton" ? 5 : 0;
        if (m_fmv.model != mi || m_fmv.gainFix == 1.0 || std::fabs(m_fmv.nb[0]) < 1e-30) m_fmv.setModel(mi, f);
        m_fmv.design(f, std::clamp(bass / 10.0, 0.0, 1.0), std::clamp(mid / 10.0, 0.0, 1.0), std::clamp(treble / 10.0, 0.0, 1.0));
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

void AmpEffect::buildCab() {
    cabmic::CabMic::Params p;
    p.enclosure = cabEnc; p.speaker = cabSpeaker; p.micType = micType; p.micPos = micPos; p.micDistCm = micDist; p.micAngle = micAngle;
    p.mic2Mode = mic2Mode; p.mic2Type = mic2Type; p.mic2DistCm = mic2Dist; p.mic2Angle = mic2Angle; p.mic2Level = mic2Level;
    p.room = roomAmount; p.width = width; p.lowCut = lowCut; p.highCut = highCut;
    m_cab.design(p);
}

void AmpEffect::buildReverb() {
    // reverbDecay (0.5..5) → room size (feedback). Type sets damping/character.
    // The DECAY knob is the reverberation time in seconds: every comb gets the gain that makes it fall 60 dB in that time (Schroeder).
    // (It used to go through Freeverb's room-size formula, which made 0.5 s .. 5 s come out as 1.4 s .. 2.5 s.)
    float rt = reverbDecay, damp;
    switch (reverbType) {
        case 0: damp = 0.20f; rt *= 0.85f; break;  // spring: brighter, tighter
        case 1: damp = 0.55f; rt *= 1.10f; break;  // hall: dark, long
        case 2: damp = 0.15f; break;               // plate: bright, dense
        default:damp = 0.35f; rt *= 0.90f; break;  // room
    }
    damp = std::clamp(damp * (1.5f - reverbTone), 0.0f, 0.95f);   // TONE: 0.5 is the type's own
    damp = (float)std::pow((double)damp, 44100.0 / sr);   // the same tone at any sample rate
    m_plate.set(reverbDecay, reverbTone);   // the plate type: its decay in seconds, its tone
    // The FDN types: DECAY is T60 at DC exactly; TONE moves the ratio alpha = T60(Nyquist)/T60(DC) around the type's own (Hall 0.30, Room 0.50), by a factor 4 each way
    { const float tf = std::exp2(2.0f * (reverbTone - 0.5f)); m_fdnHall.set(reverbDecay, 0.30f * tf); m_fdnRoom.set(reverbDecay, 0.50f * tf); }
    combBankL.setRt60(rt, (float)sr, damp);
    combBankR.setRt60(rt, (float)sr, damp);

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

void AmpEffect::reset() {
    dcBlock.reset(); brightCap.reset();
    for (auto& q : interStageHP) q.reset();
    bassFilt.reset(); midFilt.reset(); scoopFilt.reset(); trebleFilt.reset();
    presenceFilt.reset(); resonanceFilt.reset();
    m_cab.reset(); buildCab();
    cutFilt.reset(); m_fmv.reset(); gateGain = 1.0f; gateOpen = true; gateHold = 0;
    wahFilt.reset(); m_cry.reset(); wahPhase = 0.f; wahEnv = 0.f;
    sagEnv = 0.f; gateEnv = 0.f; compEnv = 0.f; compGr = 0.f; modPhase = 0.f;
    os.reset();
    for (auto& a : m_stageAdaa) a.resetAt(preampBias);
    { const auto& tc = TriodeCurve::shared(); for (auto& a : m_tubeAdaa) a.resetAt(tc, preampBias); }   // at rest each stage sees its bias: starting from 0 made a click (echoed by delay/reverb)
    m_boostAdaa.reset(); m_boostClip.reset();
    delayToneL.reset(); delayToneR.reset();
    delayPosL = delayPosR = 0; modDelayPos = 0; delaySmS = -1.0f; prePosL = prePosR = 0;
    std::fill(delayBufL.begin(), delayBufL.end(), 0.0f);
    std::fill(delayBufR.begin(), delayBufR.end(), 0.0f);
    std::fill(modDelayL.begin(), modDelayL.end(), 0.0f);
    std::fill(modDelayR.begin(), modDelayR.end(), 0.0f);
    std::fill(preL.begin(), preL.end(), 0.0f);
    std::fill(preR.begin(), preR.end(), 0.0f);
    combBankL.reset(); combBankR.reset(); m_plate.reset(); m_fdnHall.reset(); m_fdnRoom.reset(); m_spring.reset();
    for (auto& a : apL) a.reset();   for (auto& a : apR) a.reset();
    for (auto& a : phaserL) a.reset(); for (auto& a : phaserR) a.reset();
    phaserZL = phaserZR = 0.f;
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
    const float thr = std::pow(10.0f, (-78.0f + 58.0f * gateThreshold) * 0.05f);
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
    if (preampBypass < 0.5f) { const float q = x * kCleanGain; return q / std::sqrt(1.0f + (q * q) * (1.0f / 2.25f)); }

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
        if (tubeModel < 0.5f) {   // the triode stage
            const TriodeCurve& tc = TriodeCurve::shared();
            if (d != m_tubeD) { m_tubeD = d; m_tubeBias = (float)tc.at(preampBias); m_tubeNorm = (float)tc.at((double)d + preampBias) - m_tubeBias; }
            const float inv = std::fabs(m_tubeNorm) > 1e-6f ? 1.0f / m_tubeNorm : 1.0f;
            for (int s = 0; s < stages; ++s) { const double q = m_tubeAdaa[(size_t)s](tc, (double)(y * d + preampBias)); y = interStageHP[(size_t)s].process(((float)q - m_tubeBias) * inv * stageMakeup); }
            return y;
        }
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
    if (preampBypass < 0.5f) {   // PREAMP off: a CLEAN preamp, not the bare guitar (that was 21 dB quieter and thin: the amp was "lost")
        for (int i = 0; i < n; ++i) { const float q = v[i] * kCleanGain; v[i] = powerAndStack(q / std::sqrt(1.0f + (q * q) * (1.0f / 2.25f))); }
        return;
    }
    const float drive = sDrive.value();
    float y[16];
    for (int i = 0; i < n; ++i) { const float q = v[i] * drive; y[i] = brightBypass > 0.5f ? brightCap.process(q) : q; }
    const int stages = (int)preampStages;
    if (stages > 0) {
        const float d = std::max(0.001f, 1.0f + drive * 0.6f);
        const bool tube = tubeModel < 0.5f; const TriodeCurve& tc = TriodeCurve::shared();
        if (tube) { if (d != m_tubeD) { m_tubeD = d; m_tubeBias = (float)tc.at(preampBias); m_tubeNorm = (float)tc.at((double)d + preampBias) - m_tubeBias; } }
        else if (d != m_normD) { m_normD = d; m_norm = AmpShape::fastTanh(d + preampBias) - m_tanhBias; }
        const float norm = tube ? m_tubeNorm : m_norm, inv = std::fabs(norm) > 1e-6f ? 1.0f / norm : 1.0f;
        for (int s = 0; s < stages && tube; ++s) {   // the triode stage: its curve, antiderivative-antialiased
            TubeAdaa& st = m_tubeAdaa[(size_t)s]; Biquad& hp = interStageHP[(size_t)s];
            for (int i = 0; i < n; ++i) { const double q = st(tc, (double)(y[i] * d + preampBias)); y[i] = hp.process(((float)q - m_tubeBias) * inv * stageMakeup); }
        }
        for (int s = 0; s < stages && !tube; ++s) {
            aa::AdaaTanh& st = m_stageAdaa[(size_t)s];
            Biquad& hp = interStageHP[(size_t)s];
            if (m_adaa) {
                float uf[16], qf[16];
                for (int i = 0; i < n; ++i) uf[i] = y[i] * d + preampBias;
                aa::adaaTanhBatch(st, uf, qf, n);   // four per AVX step, one vector division (the same values as before, bit for bit)
                for (int i = 0; i < n; ++i) y[i] = hp.process((qf[i] - m_tanhBias) * inv * stageMakeup);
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
            const float asym = ((boostType == 2) ? 0.15f : 0.0f) + 0.6f * boostAsym;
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
        case 3: { const float bias = boostAsym * drive; y = (m_boostClip(y + bias, drive) - bias) / gain; break; }   // Distortion: hard clip, ADAA; unity below the clip; ASYM shifts the clip window
        default: break;
    }
    return y;
}

float AmpEffect::powerAndStack(float x) {
    float y = x;
    const uint32_t on = m_eqOn;   // bands at 0 dB are skipped (identity)
    if (eqBypass > 0.5f && (m_fmvOn || (on & 31u))) {    // the tone stack stays in double from band to band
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
    if (m_presOn && m_resOn) clipped = (float)resonanceFilt.processD(presenceFilt.processD(clipped));
    else if (m_presOn) clipped = presenceFilt.process(clipped);   // at 5 it is 0 dB: skipped
    else if (m_resOn)  clipped = resonanceFilt.process(clipped);
    return clipped;
}

// ── Effects (base rate) ────────────────────────────────────────────────────────
// Fast log2 / exp2. log2: the exponent is read from the float's bits, the mantissa m in [1,2) by the atanh series
// log2 m = (2 / ln 2) (t + t^3/3 + t^5/5 + t^7/7), t = (m - 1) / (m + 1) <= 1/3: error under 2e-5. exp2: the Taylor series of 2^f on [0,1)
// to degree 6 (error under 1e-5), and the integer part added to the exponent bits.
static inline float fastLog2(float x) {
    union { float f; uint32_t i; } v{ x };
    const float e = (float)((int)((v.i >> 23) & 255) - 127); v.i = (v.i & 0x007FFFFFu) | 0x3F800000u;
    const float t = (v.f - 1.0f) / (v.f + 1.0f), t2 = t * t;
    return e + 2.8853901f * t * (1.0f + t2 * (0.33333333f + t2 * (0.2f + t2 * 0.14285714f)));
}
static inline float fastExp2(float x) {
    x = std::max(x, -126.0f); const float fi = std::floor(x), f = x - fi;
    const float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * (0.00961813f + f * (0.00133336f + f * 0.00015404f)))));
    union { float f; uint32_t i; } v{ p }; v.i += (uint32_t)((int)fi) << 23; return v.f;
}
// COMPRESSOR: the feed-forward, log-domain design of Giannoulis, Massberg & Reiss (JAES 2012). The level is measured in dB; the static curve is
//   y = x                                  for 2 (x - T) < -W
//   y = x + (1/R - 1) (x - T + W/2)^2 / 2W   for 2 |x - T| <= W       (the soft knee: a parabola, continuous in value and slope)
//   y = T + (x - T) / R                    for 2 (x - T) > W
// and the gain it asks for, y - x, is smoothed in dB by a "branching" one-pole: the attack constant when more gain reduction is wanted, the
// release constant when less (the paper's "log-domain, decoupled" detector). MAKEUP in dB after; MIX blends with the dry sound (parallel).
void AmpEffect::processCompressor(float* buf, size_t n) {
    if ((compBypass < 0.5f && !m_force) || compMix < 0.001f || compRatio < 1.01f) return;
    const float aa = std::exp(-1.0f / (std::max(0.1f, compAttack)  * 0.001f * (float)sr));
    const float ar = std::exp(-1.0f / (std::max(0.1f, compRelease) * 0.001f * (float)sr));
    const float slope = 1.0f / compRatio - 1.0f;
    const float T = 20.0f * std::log10(std::max(compThreshold, 1e-6f)), W = std::max(0.0f, compKnee);
    const float mkDb = compMakeup + (compAuto > 0.5f ? -T * (1.0f - 1.0f / compRatio) : 0.0f);   // AUTO: M = -T (1 - 1/R), Giannoulis et al. 2012 sec. II-C
    const float mk = std::pow(10.0f, mkDb / 20.0f);   // MAKEUP: the level the squeeze took, back
    const float k20 = 6.0205999f;                            // 20 log10(x) = 6.0206 log2(x)
    for (size_t i = 0; i < n; ++i) {
        const float s = std::max(std::fabs(buf[2*i]), std::fabs(buf[2*i+1]));   // a linked peak detector takes the louder side (Giannoulis et al. 2012)
        const float x = k20 * fastLog2(std::max(s, 1e-6f));   // dB
        const float d = x - T;
        float gc = 0.0f;                                       // wanted gain change, dB
        if (2.0f * d > W) gc = slope * d;
        else if (W > 0.0f && 2.0f * std::fabs(d) <= W) { const float u = d + 0.5f * W; gc = slope * u * u / (2.0f * W); }
        compGr = (gc < compGr) ? aa * compGr + (1.0f - aa) * gc : ar * compGr + (1.0f - ar) * gc;
        if (compGr > -1e-5f && gc == 0.0f) compGr = 0.0f;
        const float gain = compGr == 0.0f ? 1.0f : fastExp2(compGr * 0.16609640f);   // 10^(g/20) = 2^(g log2(10)/20)
        const float g = (gain * compMix + (1.0f - compMix)) * mk;
        buf[2*i]   = buf[2*i]   * g;
        buf[2*i+1] = buf[2*i+1] * g;
    }
}

// The LFO as a series: sin(p) plus s times the first odd harmonics of a square wave (sin3p/3 + sin5p/5 + sin7p/7), divided by
// its own peak so the sweep always spans -1..1. sin(kp) = sin(p) U_{k-1}(cos p): no extra sin() calls. s = 0 is the plain sine.
float AmpEffect::shapedLfo(float p) const { return shapedLfoSC(std::sin(p), modShape < 0.001f ? 0.0f : std::cos(p)); }
float AmpEffect::shapedLfoSC(float s, float c) const {
    if (modShape < 0.001f) return s;
    const float y = c * c;
    const float s3 = s * (4.0f * y - 1.0f), s5 = s * (16.0f * y * y - 12.0f * y + 1.0f), s7 = s * (64.0f * y * y * y - 80.0f * y * y + 24.0f * y - 1.0f);
    return (s + modShape * (s3 * (1.0f / 3.0f) + s5 * 0.2f + s7 * (1.0f / 7.0f))) * m_lfoPeak;
}

void AmpEffect::processModulation(float* buf, size_t n) {
    if (modBypass < 0.5f && !m_force) return;
    const float rateRad = 2.0f * (float)AMPDSP_PI * modRate / (float)sr;
    if (m_lfoKey != modShape) {   // the shaped LFO's peak, found once per knob move
        m_lfoKey = modShape; m_lfoPeak = 1.0f;
        if (modShape > 0.001f) { float pk = 0; for (int k = 0; k < 256; ++k) { m_lfoPeak = 1.0f; pk = std::max(pk, std::fabs(shapedLfo(6.2831853f * (float)k / 256.0f))); } m_lfoPeak = pk > 1e-6f ? 1.0f / pk : 1.0f; }
    }

    if (modType == 0) {                       // ── Tremolo (uses depth, not mix) ──
        if (m_tremKey != modDepth + 7.0f * modShape) {   // its average power over one cycle (a 128-point mean), so the level stays put at any depth or shape
            m_tremKey = modDepth + 7.0f * modShape; double acc = 0;
            for (int k = 0; k < 128; ++k) { const float g = 1.0f - modDepth * (0.5f - 0.5f * shapedLfo(6.2831853f * (float)k / 128.0f)); acc += (double)g * g; }
            m_tremNorm = (float)(1.0 / std::sqrt(acc / 128.0));
        }
        if (modDepth < 0.001f) return;
        for (size_t i = 0; i < n; ++i) {
            modPhase += rateRad; if (modPhase > 2*(float)AMPDSP_PI) modPhase -= 2*(float)AMPDSP_PI;
            float g = (1.0f - modDepth * (0.5f - 0.5f * shapedLfo(modPhase))) * m_tremNorm;
            buf[2*i] *= g; buf[2*i+1] *= g;
        }
        return;
    }
    if (modMix < 0.001f) return;              // delay/phaser types are mix-based
    m_mixDry = std::cos(modMix * 1.5707963f); m_mixWet = std::sin(modMix * 1.5707963f);

    if (modType == 3) {                        // ── Real phaser (allpass cascade, 2..12 stages, optionally fanned out in frequency) ──
        const int N = std::clamp((int)std::lround(modStages), 2, 12);
        for (size_t i = 0; i < n; ++i) {
            modPhase += rateRad; if (modPhase > 2*(float)AMPDSP_PI) modPhase -= 2*(float)AMPDSP_PI;
            if (m_phTick-- <= 0) {   // every 16 samples: the 44.1 kHz design's frequency, at this rate
                m_phTick = 15;
                const float lfo = 0.5f + 0.5f * shapedLfo(modPhase);
                // The sweep is EXPONENTIAL in frequency (equal octaves per step, as the ear hears it and as the original's resistance sweep gives), between the two ends the old
                // linear coefficient sweep (0.30 to 0.90 at 44.1 kHz) reached: 6.9 kHz and 0.74 kHz.
                static const float fHi = 44100.0f / (float)AMPDSP_PI * std::atan((1.0f - 0.30f) / (1.0f + 0.30f)), fLo = 44100.0f / (float)AMPDSP_PI * std::atan((1.0f - 0.90f) / (1.0f + 0.90f));
                const float f = fHi * std::exp2(std::log2(fLo / fHi) * lfo);
                auto coefAt = [&](float fk) { const float w = std::tan((float)AMPDSP_PI * std::min(fk, (float)sr * 0.45f) / (float)sr); return (1.0f - w) / (1.0f + w); };
                m_phC = coefAt(f);
                if (modSpread < 0.001f) { for (int k = 0; k < N; ++k) m_phCs[(size_t)k] = m_phC; }
                else for (int k = 0; k < N; ++k) {   // stage k sits 2^(spread * x) from the centre, x in -1..1 across the stages: the notches fan out
                    const float x = N > 1 ? 2.0f * (float)k / (float)(N - 1) - 1.0f : 0.0f;
                    m_phCs[(size_t)k] = coefAt(f * std::exp2(modSpread * x * 1.0f)); }
            }
            float xL = buf[2*i]   + phaserZL * modFeedback;
            float xR = buf[2*i+1] + phaserZR * modFeedback;
            for (int k = 0; k < N; ++k) { phaserL[(size_t)k].setCoef(m_phCs[(size_t)k]); xL = phaserL[(size_t)k].process(xL);
                                          phaserR[(size_t)k].setCoef(m_phCs[(size_t)k]); xR = phaserR[(size_t)k].process(xR); }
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
    const int V = (modType == 1 || modType == 2) ? std::clamp((int)std::lround(modVoices), 1, 4) : 1;   // chorus / flanger: V voices, each its own phase
    const float vNorm = V > 1 ? 1.0f / std::sqrt((float)V) : 1.0f;                                    // V incoherent voices: the power stays put
    // The voices' angles are constants of the block: one sine and cosine of the shared phase per sample, then each voice's (and side's) value by angle addition
    float vsa[4], vca[4], vsr[4], vcr[4];
    for (int v = 0; v < V; ++v) { const float a = 6.2831853f * (float)v / (float)V, b = a + 3.1415927f / (float)V; vsa[v] = std::sin(a); vca[v] = std::cos(a); vsr[v] = std::sin(b); vcr[v] = std::cos(b); }
    for (size_t i = 0; i < n; ++i) {
        modPhase += rateRad; if (modPhase > 2*(float)AMPDSP_PI) modPhase -= 2*(float)AMPDSP_PI;
        float dL = 0.0f, dR = 0.0f, dL0 = 0.0f, dR0 = 0.0f;
        const float sb = std::sin(modPhase), cb = (V > 1 || modShape >= 0.001f) ? std::cos(modPhase) : 0.0f;   // one voice with a plain sine needs no cosine
        for (int v = 0; v < V; ++v) {
            // voice v: phase 2 pi v / V (same rate: a different rate would jump when the shared phase wraps); the right side is half a step further round: a wider picture
            const float lfoL = 0.5f + 0.5f * shapedLfoSC(sb * vca[v] + cb * vsa[v], cb * vca[v] - sb * vsa[v]);
            const float lfoR = V > 1 ? 0.5f + 0.5f * shapedLfoSC(sb * vcr[v] + cb * vsr[v], cb * vcr[v] - sb * vsr[v]) : lfoL;
            const float xL = readFrac(modDelayL, modDelayPos, std::clamp(baseD + depthS * lfoL, 1.0f, maxD));
            const float xR = readFrac(modDelayR, modDelayPos, std::clamp(baseD + depthS * lfoR, 1.0f, maxD));
            dL += xL; dR += xR; if (v == 0) { dL0 = xL; dR0 = xR; }
        }
        dL *= vNorm; dR *= vNorm;
        const float fb = (modType == 2) ? modFeedback : 0.0f;     // feedback only on flanger, from the first voice
        modDelayL[(size_t)modDelayPos] = ampFlush(buf[2*i]   + fb * dL0);
        modDelayR[(size_t)modDelayPos] = ampFlush(buf[2*i+1] + fb * dR0);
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
    const int T = std::clamp((int)std::lround(delayTaps), 1, 4);
    float tapW[3]; for (int k = 1; k < T; ++k) tapW[k - 1] = std::pow(0.6f, (float)(T - k));
    for (size_t i = 0; i < n; ++i) {
        delaySmS += glide * (target - delaySmS);
        float dL = readFrac(delayBufL, delayPosL, delaySmS), dR = readFrac(delayBufR, delayPosR, delaySmS);
        delayBufL[(size_t)delayPosL] = ampFlush(buf[2*i]   + delayToneL.process(dL) * delayFeedback);   // the repeats feed back from the LAST tap only
        delayBufR[(size_t)delayPosR] = ampFlush(buf[2*i+1] + delayToneR.process(dR) * delayFeedback);
        for (int k = 1; k < T; ++k) {   // earlier taps at k/T of the time, each 0.6 down on the next: the rhythm of a multi-head echo
            const float dk = delaySmS * (float)k / (float)T, wk = tapW[k - 1];
            dL += wk * readFrac(delayBufL, delayPosL, std::max(dk, 1.0f)); dR += wk * readFrac(delayBufR, delayPosR, std::max(dk, 1.0f)); }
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
    if (reverbType == 0) m_spring.set(reverbDecay, reverbTone);
    for (size_t i = 0; i < n; ++i) {
        float inL = buf[2*i], inR = buf[2*i+1];
        // predelay
        preL[(size_t)prePosL] = inL; preR[(size_t)prePosR] = inR;
        float pdL = preL[(size_t)((prePosL - preN + pSz) % pSz)];
        float pdR = preR[(size_t)((prePosR - preN + pSz) % pSz)];
        prePosL = (prePosL + 1) % pSz; prePosR = (prePosR + 1) % pSz;

        if (reverbType == 2) {   // PLATE: Dattorro's figure-of-eight tank
            float pL, pR; m_plate.process(0.5f * (pdL + pdR), pL, pR);
            buf[2*i] = inL + 2.0f * pL * reverbMix; buf[2*i+1] = inR + 2.0f * pR * reverbMix; continue;
        }
        if (reverbType == 1 || reverbType == 3) {   // HALL and ROOM: the feedback delay networks
            float fL, fR; (reverbType == 1 ? m_fdnHall : m_fdnRoom).process(0.5f * (pdL + pdR), fL, fR);
            buf[2*i] = inL + fL * reverbMix; buf[2*i+1] = inR + fR * reverbMix; continue;
        }
        if (reverbType == 0) {   // SPRING: two dispersive waveguides (Abel et al. 2006, Valimaki, Parker & Abel 2010)
            float sL, sR; m_spring.process(0.5f * (pdL + pdR), sL, sR);
            buf[2*i] = inL + sL * reverbMix; buf[2*i+1] = inR + sR * reverbMix; continue;
        }
        float input = (pdL + pdR) * rvGain;      // Freeverb: mono tank input (kept for old presets: no type reaches it now)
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
    m_cab.process(buf, n);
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
        // the named voicings travel with the preset too (they were stored, but loading ignored them): only names this build knows
        auto pick = [&](const char* key, std::string& dst, std::initializer_list<const char*> ok) {
            const auto f = s.find(key); if (f == s.end()) return;
            for (const char* o : ok) if (f->second == o) { dst = f->second; return; }
        };
        pick("amp_model", model, { "clean", "crunch", "lead", "hi_gain", "bass", "acoustic" });
        pick("tone_model", toneModel, { "american", "british", "modern", "twin", "vox", "princeton" });
        pick("power_class", powerClass, { "A", "AB" });
        { const auto f = s.find("cabinet_type"); static const char* key[] = { "1x12", "2x12", "4x12", "open_back", "bass_8x10" };
          if (f != s.end() && s.find("cab_enclosure") == s.end()) for (int k = 0; k < 5; ++k) if (f->second == key[k]) cabEnc = k; }
        { const auto f = s.find("mic_axis"); if (f != s.end() && s.find("mic_pos") == s.end()) { try { micPos = 1.0f - std::clamp(std::stof(f->second), 0.0f, 1.0f); } catch (...) {} } }   // an old preset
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
    static const char* k[kSlots] = { "comp", "wah", "od", "fuzz", "oct", "amp", "mod", "delay", "reverb", "ngate", "cboost", "tuner", "vol", "whammy", "harm", "envf", "vibe", "rotary", "ring", "crush", "tape", "shim", "acou", "talk", "sinh", "dop", "fold", "cheb", "fnx", "zpl", "lor", "gli", "grn", "spc", "string", "cor", "htr", "swl", "revdly", "drop", "dist", "chorus", "fshift", "tzf", "ladder", "box", "apan", "loop", "bbd", "opto", "ph90" };
    return s >= 0 && s < kSlots ? k[s] : "?";
}
const std::array<int, AmpEffect::kSlots>& AmpEffect::defaultChain() {
    static const std::array<int, kSlots> d = { STuner, SGate, SAcou, SComp, SOpto, SWah, SEnvf, SLadder, SOct, SWhammy, SSinh, SOd, SBoost, SDist, SFuzz, SFold, SCheb, SFnx, SZpl, SAmp, STalk, SVibe, SPhase, SMod, SChorus, SApan, STzf, SRotary, SRing, SFshift, SCrush, SHarm, SDop, SHtr, SLor, SCor, SDrop, SGli, SSwl, STape, SDelay, SBbd, SRev, SStr, SGrn, SSpc, SReverb, SBox, SShim, SLoop, SVol };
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
        case SFold: return m_fold.on > 0.5f;
        case SCheb: return m_cheb.on > 0.5f;
        case SFnx: return m_fnx.on > 0.5f;
        case SZpl: return m_zpl.on > 0.5f;
        case SLor: return m_lor.on > 0.5f;
        case SGli: return m_gli.on > 0.5f;
        case SGrn: return m_grn.on > 0.5f;
        case SSpc: return m_spc.on > 0.5f;
        case SStr: return m_str.on > 0.5f;
        case SCor: return m_cor.on > 0.5f;
        case SHtr: return m_htr.on > 0.5f;
        case SSwl: return m_swl.on > 0.5f;
        case SRev: return m_rev.on > 0.5f;
        case SDrop: return m_drop.on > 0.5f;
        case SDist: return m_dist.on > 0.5f;
        case SChorus: return m_chorus.on > 0.5f;
        case SLadder: return m_ladder.on > 0.5f;
        case SBox: return m_box.on > 0.5f;
        case SApan: return m_apan.on > 0.5f;
        case SLoop: return m_loop.on > 0.5f;
        case SBbd: return m_bbd.on > 0.5f;
        case SOpto: return m_opto.on > 0.5f;
        case SPhase: return m_ph90.on > 0.5f;
        case STzf: return m_tzf.on > 0.5f;
        case SFshift: return m_fshift.on > 0.5f;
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
        case SFold: m_fold.force = on; break;
        case SDist: m_dist.force = on; break;
        case SChorus: m_chorus.force = on; break;
        case SLadder: m_ladder.force = on; break;
        case SBox: m_box.force = on; break;
        case SApan: m_apan.force = on; break;
        case SLoop: m_loop.force = on; break;
        case SBbd: m_bbd.force = on; break;
        case SOpto: m_opto.force = on; break;
        case SPhase: m_ph90.force = on; break;
        case STzf: m_tzf.force = on; break;
        case SFshift: m_fshift.force = on; break;
        case SCheb: m_cheb.force = on; break;
        case SFnx: m_fnx.force = on; break;
        case SZpl: m_zpl.force = on; break;
        case SLor: m_lor.force = on; break;
        case SGli: m_gli.force = on; break;
        case SGrn: m_grn.force = on; break;
        case SSpc: m_spc.force = on; break;
        case SStr: m_str.force = on; break;
        case SCor: m_cor.force = on; break;
        case SHtr: m_htr.force = on; break;
        case SSwl: m_swl.force = on; break;
        case SRev: m_rev.force = on; break;
        case SDrop: m_drop.force = on; break;
        default: m_force = on; break;               // the built-in ones share one flag: one runs at a time
    }
}
// A pedal coming back on starts from silence, not from what it held when it went off
// (a delay would otherwise replay its old echoes). Clearing only: no allocation.
void AmpEffect::resetSlot(int s) {
    switch (s) {
        case SComp:   compEnv = 0.0f; compGr = 0.0f; break;
        case SWah:    wahFilt.reset(); m_cry.reset(); wahEnv = 0.0f; break;
        case SOd:     m_boostAdaa.reset(); m_boostClip.reset(); m_odOs.reset(); m_tsOs.reset(); m_ts.reset(); m_cirBoost.reset(); break;
        case SFuzz:   fuzzHp.reset(); fuzzLo.reset(); fuzzHi.reset(); m_fuzzAdaa1.reset(); m_fuzzAdaa2.reset(); m_fuzzOs.reset(); m_cirOs.reset(); m_cirFuzz.reset(); m_fuzzDc.reset(); break;
        case SOct:    octTrack.reset(); octSmooth.reset(); octSmooth2.reset(); octUpHp.reset(); octEnv = 0.0f; octSign = 0; octFlip2 = false; m_odDc.reset(); m_fuzzDc.reset(); break;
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
        case SFold: m_fold.reset(); break;
        case SDist: m_dist.reset(); break;
        case SChorus: m_chorus.reset(); break;
        case SLadder: m_ladder.reset(); break;
        case SBox: m_box.reset(); break;
        case SApan: m_apan.reset(); break;
        case SLoop: m_loop.reset(); break;
        case SBbd: m_bbd.reset(); break;
        case SOpto: m_opto.reset(); break;
        case SPhase: m_ph90.reset(); break;
        case STzf: m_tzf.reset(); break;
        case SFshift: m_fshift.reset(); break;
        case SCheb: m_cheb.reset(); break;
        case SFnx: m_fnx.reset(); break;
        case SZpl: m_zpl.reset(); break;
        case SLor: m_lor.reset(); break;
        case SGli: m_gli.reset(); break;
        case SGrn: m_grn.reset(); break;
        case SSpc: m_spc.reset(); break;
        case SStr: m_str.reset(); break;
        case SCor: m_cor.reset(); break;
        case SHtr: m_htr.reset(); break;
        case SSwl: m_swl.reset(); break;
        case SRev: m_rev.reset(); break;
        case SDrop: m_drop.reset(); break;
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
        case SFold: m_fold.process(buf, n); break;
        case SDist: m_dist.process(buf, n); break;
        case SChorus: m_chorus.process(buf, n); break;
        case SLadder: m_ladder.process(buf, n); break;
        case SBox: m_box.process(buf, n); break;
        case SApan: m_apan.process(buf, n); break;
        case SLoop: m_loop.process(buf, n); break;
        case SBbd: m_bbd.process(buf, n); break;
        case SOpto: m_opto.process(buf, n); break;
        case SPhase: m_ph90.process(buf, n); break;
        case STzf: m_tzf.process(buf, n); break;
        case SFshift: m_fshift.process(buf, n); break;
        case SCheb: m_cheb.process(buf, n); break;
        case SFnx: m_fnx.process(buf, n); break;
        case SZpl: m_zpl.process(buf, n); break;
        case SLor: m_lor.process(buf, n); break;
        case SGli: m_gli.process(buf, n); break;
        case SGrn: m_grn.process(buf, n); break;
        case SSpc: m_spc.process(buf, n); break;
        case SStr: m_str.process(buf, n); break;
        case SCor: m_cor.process(buf, n); break;
        case SHtr: m_htr.process(buf, n); break;
        case SSwl: m_swl.process(buf, n); break;
        case SRev: m_rev.process(buf, n); break;
        case SDrop: m_drop.process(buf, n); break;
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
    // The pedal's travel: the circuit's response peak runs from 413 Hz (heel) to 2.2 kHz (toe); WAH min / TOP choose the part of that travel the sweep uses (Hz of the peak)
    const float peak = std::clamp(wahMin + (wahMax - wahMin) * pos, 413.0f, 2160.0f);
    m_cry.setAlpha(pedals::CryBaby::alphaOf((double)peak));   // the potentiometer position: a rank-2 update of the circuit's inverse (the sweep never clicks: the states carry over)
}
// A guitar pedal is mono: wah, OD, fuzz and octave take the two sides summed.
void AmpEffect::processWah(float* buf, size_t n) {
    wahActive = (wahBypass > 0.5f || m_force) && (wahDepth > 0.001f);
    if (!wahActive) return;
    constexpr size_t kWahStep = 32;   // the band moves every 32 samples, not once per block
    for (size_t i = 0; i < n; ++i) {
        if (i % kWahStep == 0) updateWah(buf, i, std::min(kWahStep, n - i));
        const float mono = 0.5f * (buf[2*i] + buf[2*i+1]);
        const float y = m_cry.process(mono);   // the Cry Baby circuit (Holters & Zoelzer 2011); like the pedal, it has no dry path
        buf[2*i] = y; buf[2*i+1] = y;
    }
}
// The overdrive's curve on the oversampled samples of one guitar sample, the ADAA logCosh values four at a time.
void AmpEffect::applyBoostBlock(float* v, int n) {
    if (boostType == 1) { for (int i = 0; i < n; ++i) v[i] = m_ts.tick(v[i]); return; }   // the Tube Screamer: its circuit (TsCore), not a curve
    if (boostType == 4) { for (int i = 0; i < n; ++i) v[i] = m_cirBoost.tick(v[i]); return; }   // the treble booster: its circuit (OC44, nodal DK)
    const float drive = 1.0f + boostDrive * 0.5f, gain = 1.0f + boostDrive * 0.2f;
    if (boostType == 3) { const float bias = boostAsym * drive; for (int i = 0; i < n; ++i) v[i] = (m_boostClip(v[i] * gain + bias, drive) - bias) / gain; return; }   // distortion: hard clip, ADAA; unity below the clip; ASYM shifts the clip window
    const float asym = ((boostType == 2) ? 0.15f : 0.0f) + 0.6f * boostAsym;   // the tanh stage's bias: the Blues Breaker's own 0.15, plus the ASYM knob
    const float d = std::max(0.001f, drive), tA = std::tanh(asym), norm = std::tanh(d + asym) - tA;
    const float quietGain = gain * d * (1.0f - tA * tA) / std::max(1e-6f, std::fabs(norm));   // what a quiet signal is multiplied by, taken back out
    float u[16], t[16];
    for (int i = 0; i < n; ++i) u[i] = v[i] * gain * d + asym;
    aa::adaaTanhBatch(m_boostAdaa, u, t, n);
    for (int i = 0; i < n; ++i) { const float q = t[i] - tA; v[i] = (std::fabs(norm) > 1e-6f ? q / norm : q) / quietGain; }
}
void AmpEffect::processOd(float* buf, size_t n) {
    if (boostType == 0 && !m_force) return;   // off is off: its BOOST knob too
    aa::OversamplerN& os = boostType == 1 ? m_tsOs : m_odOs;
    const int fac = os.factor();
    if (boostType == 1) { if (m_tsFac != fac) { m_ts.init(sr * (double)fac); m_tsFac = fac; } m_ts.setup(boostDrive / 10.0, boostAsym); }
    if (boostType == 4) m_cirBoost.setup(boostDrive / 10.0, 0.0);
    const float dcR = 1.0f - 2.0f * 3.14159265f * 15.0f / (float)sr;
    for (size_t i = 0; i < n; ++i) {
        const float b = sBoost.next(boostGain);           // BOOST: the pedal's output level
        float y = 0.5f * (buf[2*i] + buf[2*i+1]);
        if (boostType > 0) { float hs[16]; os.upBlock(y, hs); applyBoostBlock(hs, fac); y = os.downBlock(hs); }
        if (boostAsym > 0.0f) y = m_odDc.process(y, dcR);   // the off-centre clipping leaves a DC offset; a 15 Hz one-pole takes it out
        y *= b;
        buf[2*i] = y; buf[2*i+1] = y;
    }
}
void AmpEffect::processFuzz(float* buf, size_t n) {
    if (fuzzBypass < 0.5f && !m_force) return;
    if (fuzzType > 0) {   // the circuits: Big Muff (1) and Fuzz Face (2), each its schematic on the nodal DK solver (CircuitFx)
        if (m_cirFuzzKind != fuzzType) { m_cirFuzz.init(sr * (double)m_cirOs.factor(), fuzzType == 1 ? pedals::CircuitFx::Muff : pedals::CircuitFx::Face); m_cirFuzzKind = fuzzType; }
        m_cirFuzz.setup(fuzzSustain / 10.0, fuzzTone / 10.0);
        const int fac = m_cirOs.factor(); const float dcR = 1.0f - 2.0f * 3.14159265f * 15.0f / (float)sr;
        for (size_t i = 0; i < n; ++i) {
            float hs[16]; m_cirOs.upBlock(0.5f * (buf[2*i] + buf[2*i+1]), hs);
            for (int j = 0; j < fac; ++j) hs[j] = m_cirFuzz.tick(hs[j]);
            float y = m_fuzzDc.process(m_cirOs.downBlock(hs), dcR) * fuzzLevel * 4.0f;   // LEVEL is the volume pot: 0.25 (the default) is unity
            buf[2*i] = y; buf[2*i+1] = y;
        }
        return;
    }
    const float g = 1.0f + fuzzSustain * fuzzSustain * 1.2f;     // up to ~120x, as a Muff
    const float t = fuzzTone / 10.0f;
    const int fac = m_fuzzOs.factor(); const float k2 = fuzzClip;
    const float b1 = 0.8f * fuzzAsym, dcR = 1.0f - 2.0f * 3.14159265f * 15.0f / (float)sr;
    for (size_t i = 0; i < n; ++i) {
        const float x = fuzzHp.process(0.5f * (buf[2*i] + buf[2*i+1]));
        // both tanh stages on the oversampled samples, each antiderivative-antialiased: their harmonics stay where they belong
        float hs[16], a[16], c[16];
        m_fuzzOs.upBlock(x, hs);
        for (int j = 0; j < fac; ++j) hs[j] *= g;
        if (b1 != 0.0f) { for (int j = 0; j < fac; ++j) hs[j] += b1; }   // ASYM: the first stage sits off-centre; the second (odd) one keeps it: it flips where the first does, which is no longer at zero, so the duty cycle is not 50 %
        aa::adaaTanhBatch(m_fuzzAdaa1, hs, a, fac);
        for (int j = 0; j < fac; ++j) a[j] *= k2;
        aa::adaaTanhBatch(m_fuzzAdaa2, a, c, fac);
        for (int j = 0; j < fac; ++j) c[j] *= 0.8f;
        float y = m_fuzzOs.downBlock(c);
        if (b1 != 0.0f) y = m_fuzzDc.process(y, dcR);   // asymmetric clipping moves the average: out with it
        const float lo = fuzzLo.process(y), hi = fuzzHi.process(y);
        y = (lo * (1.0f - t) + hi * t * 1.6f) * fuzzLevel;        // the tone knob tilts, with the classic mid dip
        buf[2*i] = y; buf[2*i+1] = y;
    }
}
void AmpEffect::processOctave(float* buf, size_t n) {
    if (octBypass < 0.5f && !m_force) return;
    const float envK = 1.0f - std::exp(-1.0f / (0.010f * (float)sr * (float)m_octFac));
    for (size_t i = 0; i < n; ++i) {
        const float x = 0.5f * (buf[2*i] + buf[2*i+1]);
        const float y = m_octOs.process(x, [&](float u) {
            octEnv += envK * (std::fabs(u) - octEnv);
            // -1: a flip-flop that changes side on every second crossing halves the pitch
            const float tr = octTrack.process(u);
            const int sign = tr > 0.002f ? 1 : tr < -0.002f ? -1 : octSign;   // hysteresis: noise does not toggle it
            if (sign > 0 && octSign <= 0) { octFlip = !octFlip; if (octFlip) octFlip2 = !octFlip2; }   // -1: every 2nd crossing; -2: every 2nd change of that
            octSign = sign;
            const float down = octSmooth.process((octFlip ? 1.0f : -1.0f) * octEnv * 1.6f);
            const float down2 = octSmooth2.process((octFlip2 ? 1.0f : -1.0f) * octEnv * 1.8f);
            // +1: full-wave rectifying doubles the pitch; its DC goes
            const float up = octUpHp.process(std::fabs(u)) * 1.5f;
            return u * octDry + down * octDown + down2 * octDown2 + up * octUp; });
        buf[2*i] = y; buf[2*i+1] = y;
    }
}
void AmpEffect::runAmp(float* buffer, size_t frameCount) {
    for (size_t i = 0; i < frameCount; ++i) {
        float mono = 0.5f * (buffer[2*i] + buffer[2*i+1]);
        mono = dcBlock.process(mono);   // kill DC/rumble/hum before anything else touches it
        meterInPeak = (std::fabs(mono) > meterInPeak) ? std::fabs(mono) : meterInPeak * m_meterDecay;
        mono = gateBase(mono);   // the gate sits in front of the amp: it works with the preamp off too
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
    const auto t0 = std::chrono::steady_clock::now();
    processTimed(buffer, frameCount);
    const double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), wall = (double)frameCount / sr;
    m_cpuBusy.store(m_cpuBusy.load(std::memory_order_relaxed) + dt, std::memory_order_relaxed);
    m_cpuWall.store(m_cpuWall.load(std::memory_order_relaxed) + wall, std::memory_order_relaxed);
    const float frac = wall > 0.0 ? (float)(dt / wall) : 0.0f; float pk = m_cpuPeak.load(std::memory_order_relaxed);
    while (frac > pk && !m_cpuPeak.compare_exchange_weak(pk, frac, std::memory_order_relaxed)) {}
}
void AmpEffect::processTimed(float* buffer, size_t frameCount) {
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
