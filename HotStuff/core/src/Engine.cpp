#include "hotstuff/Engine.h"
#include "hotstuff/Phonemes.h"
#include <algorithm>
#include <cmath>

namespace hotstuff {

namespace {
constexpr float TWO_PI = 6.28318530718f;

// Natural frequencies of the articulators (critically damped 2nd order,
// Saltzman & Munhall 1989 task dynamics). Lips and tip are fast, jaw and
// tongue body slower -- that is what makes transitions sound human.
float omegaOf(int a) {
    switch (a) {
        case JAW: return TWO_PI * 9.f;
        case TB_X: case TB_Y: return TWO_PI * 12.f;
        case TIP_UP: case TIP_FWD: case TIP_OUT: case TIP_LAT: return TWO_PI * 22.f;
        case VELUM: return TWO_PI * 10.f;
        default: return TWO_PI * 18.f;   // lips
    }
}

Pose restPose() {
    Pose p{};
    if (auto* ah = findPhoneme("AH")) p = ah->pose;
    p[JAW] = 0.3f;
    return p;
}

float dbOf(float a) { return 20.f * std::log10(std::max(a, 1e-6f)); }
} // namespace

const char* stateName(PedalState s) {
    switch (s) {
        case PedalState::Idle: return "IDLE";
        case PedalState::Armed: return "ARMED - waiting for your note";
        case PedalState::Running: return "SPEAKING";
        case PedalState::Holding: return "HOLDING - waiting for you to play";
    }
    return "?";
}

Engine::Engine() {
    for (auto& a : m_live) a.store(0.f);
    Pose r = restPose();
    for (int a = 0; a < ART_COUNT; ++a) m_live[a].store(r[a]);
    m_pos = r;
    prepare(48000.0);
}

void Engine::prepare(double sampleRate) {
    m_fs = sampleRate;
    {
        std::lock_guard<std::mutex> lk(m_settingsMx);
        m_s = m_pending;
        m_settingsDirty = false;
    }
    TractConfig cfg;
    cfg.sampleRate = sampleRate;
    cfg.lengthCm = m_s.body.lengthCm;
    m_tract.configure(cfg);
    m_tract.setMode(m_s.mode);
    m_areas.assign(m_tract.sections(), 3.f);
    m_shape.area.reserve(64); m_shape.dist.reserve(64); m_shape.outerWall.reserve(128); m_shape.tongue.reserve(64);
    m_envAtk = 1.f - std::exp(-1.f / (0.0015f * (float)sampleRate));
    m_envRel = 1.f - std::exp(-1.f / (0.010f * (float)sampleRate));
    reset();
}

void Engine::reset() {
    m_tract.reset();
    m_state = PedalState::Idle;
    m_event = -1; m_t = 0; m_seg = m_prevSeg = -1;
    m_pos = restPose(); m_vel = Pose{};
    m_act = m_actVel = 0; m_actPlaceIdx = -1; m_actArea = 1;
    m_voice = m_voiceTgt = 0; m_fric = m_fricTgt = 0;
    m_burstEnv = m_aspEnv = m_aspMsLeft = m_aspAmp = 0;
    m_wetMix = m_wetTgt = 1;              // a pedal: when the effect is on, the sound always goes through the mouth
    m_env = m_envSlow = 0;
    m_preState = m_hpState = m_hpPrev = m_aspLp = m_tiltLp = m_hfLp = 0;

    {   // one-way travel source->lips (Mode B: full tract) + 62 taps at 2x = 31 samples
        const double travel = m_tract.config().lengthCm / m_tract.config().soundSpeed * m_fs;
        m_dryDelay.assign(std::max<size_t>(1, (size_t)std::lround(travel) + 31), 0.f); m_dryPos = 0;
    }
    m_rng = 0x1234567u;
    m_ctl = 0; m_autoPedalMs = 0;
    m_pedalSeen = m_pedalCount.load();
    control();
}

void Engine::setSettings(const Settings& s) {
    std::lock_guard<std::mutex> lk(m_settingsMx);
    m_pending = s;
    m_settingsDirty = true;
}
Settings Engine::settings() const {
    std::lock_guard<std::mutex> lk(m_settingsMx);
    return m_pending;
}

void Engine::setLibrary(std::shared_ptr<const EventLibrary> lib) {
    std::lock_guard<std::mutex> lk(m_libMx);
    m_libPending = std::move(lib);
    m_libDirty = true;
}
std::shared_ptr<const EventLibrary> Engine::library() const {
    std::lock_guard<std::mutex> lk(m_libMx);
    return m_libPending;
}

void Engine::selectEvent(int index) { m_selected.store(std::max(0, index)); }
void Engine::pedal() { m_pedalCount.fetch_add(1); }
void Engine::panic() { m_panic.store(true); }
void Engine::setLivePose(const Pose& p) { for (int a = 0; a < ART_COUNT; ++a) m_live[a].store(p[a]); }

EngineView Engine::view() const {
    std::lock_guard<std::mutex> lk(m_viewMx);
    return m_view;
}

float Engine::noise() {
    m_rng ^= m_rng << 13; m_rng ^= m_rng >> 17; m_rng ^= m_rng << 5;
    return (float)(int32_t)m_rng * (1.0f / 2147483648.0f);
}

float Engine::lfoValue(const Lfo& l, float tSec) const {
    float ph = l.hz * tSec; ph -= std::floor(ph);
    float v;
    switch (l.shape) {
        case LfoShape::Triangle: v = 1.f - 4.f * std::fabs(ph - 0.5f); break;
        case LfoShape::Square:   v = ph < 0.5f ? 1.f : -1.f; break;
        case LfoShape::Saw:      v = 2.f * ph - 1.f; break;
        default:                 v = std::sin(TWO_PI * ph); break;
    }
    return l.offset + l.depth * v;
}

void Engine::targetsAt(float tMs, Pose& tgt, uint32_t& mask, int& segIdx) {
    tgt = restPose();
    mask = 0;
    segIdx = -1;
    if (!m_lib || m_event < 0 || m_event >= (int)m_lib->events.size()) return;
    const Event& e = m_lib->events[m_event];
    const auto& tab = phonemeTable();
    if (!e.segments.empty()) {
        int n = (int)e.segments.size();
        segIdx = n - 1;
        for (int i = 0; i < n; ++i) if (tMs < e.segments[i].t1) { segIdx = i; break; }
        const PhonemeDef& ph = tab[e.segments[segIdx].phoneme];
        // Coarticulation: what this gesture does not control moves toward
        // the nearest vowel (next one first -- anticipation).
        const bool modeA = m_s.mode == Mode::A_Mouth;
        int vowel = -1;
        for (int i = segIdx; i < n && vowel < 0; ++i) if (tab[e.segments[i].phoneme].kind == PKind::Vowel) vowel = e.segments[i].phoneme;
        for (int i = segIdx; i >= 0 && vowel < 0; --i) if (tab[e.segments[i].phoneme].kind == PKind::Vowel) vowel = e.segments[i].phoneme;
        const Pose& own = poseFor(e.segments[segIdx].phoneme, modeA);
        for (int a = 0; a < ART_COUNT; ++a) {
            if (ph.mask & (1u << a)) tgt[a] = own[a];
            else if (vowel >= 0) tgt[a] = poseFor(vowel, modeA)[a];
        }
        mask = ph.mask;
    }
    if (e.hasBasePose)
        for (int a = 0; a < ART_COUNT; ++a) if (e.baseMask & (1u << a)) tgt[a] = e.basePose[a];
    // Keyframes: per articulator, interpolate between the keys that set it.
    for (int a = 0; a < ART_COUNT; ++a) {
        const Keyframe* before = nullptr; const Keyframe* after = nullptr;
        for (auto& k : e.keys) {
            if (!(k.mask & (1u << a))) continue;
            if (k.t <= tMs) before = &k;
            else if (!after) after = &k;
        }
        if (before && after) {
            float u = (tMs - before->t) / std::max(1e-3f, after->t - before->t);
            u = u * u * (3 - 2 * u);
            tgt[a] = before->pose[a] + (after->pose[a] - before->pose[a]) * u;
        } else if (before) tgt[a] = before->pose[a];
        else if (after) tgt[a] = after->pose[a];
    }
    for (auto& l : e.lfos) tgt[l.art] += lfoValue(l, tMs * 0.001f);
    for (int a = 0; a < ART_COUNT; ++a) tgt[a] = std::clamp(tgt[a], artMin(a), artMax(a));
}

void Engine::startEvent(int idx, bool /*fromSilence*/) {
    if (!m_lib || m_lib->events.empty()) { m_state = PedalState::Idle; return; }
    m_event = std::clamp(idx, 0, (int)m_lib->events.size() - 1);
    m_t = 0; m_silentMs = 0;
    m_state = PedalState::Running;
    m_wetTgt = 1.f;
    // Form the first sound AT the note: snap to the first target instead of
    // sliding in from rest (the 'F' must exist when the pick hits).
    Pose tgt; uint32_t mask; int seg;
    targetsAt(0.f, tgt, mask, seg);
    (void)tgt;                       // no snap: the mouth moves into the first shape (no click)
    m_seg = m_prevSeg = seg;
    m_act = 0; m_actVel = 0;
    if (seg >= 0) {
        const PhonemeDef& ph = phonemeTable()[m_lib->events[m_event].segments[seg].phoneme];
        if (ph.place && ph.constrictArea >= 0) m_act = 1.f;
    }
}

void Engine::endEvent() {
    bool hold = m_lib && m_event >= 0 && m_event < (int)m_lib->events.size() && m_lib->events[m_event].endHold;
    if (m_s.autoNext && m_lib && !m_lib->events.empty() && m_event >= 0)
        m_selected.store((m_event + 1) % (int)m_lib->events.size());
    m_state = PedalState::Idle;
    if (!hold) { m_event = -1; }          // back to the relaxed mouth, still shaping
    m_fricTgt = 0; m_voiceTgt = hold ? m_voiceTgt : 0.f;
}

void Engine::control() {
    const float dtMs = 1000.f * kControlEvery / (float)m_fs;
    const float dt = dtMs * 0.001f;

    // ── Pick up UI changes (never block the audio thread) ──────────────────
    if (m_settingsDirty.load() && m_settingsMx.try_lock()) {
        Settings ns = m_pending;
        m_settingsDirty = false;
        m_settingsMx.unlock();
        bool reconf = std::fabs(ns.body.lengthCm - m_s.body.lengthCm) > 1e-3f;
        m_s = ns;
        if (reconf) {          // tract length changes the section count (rare, user action)
            TractConfig cfg = m_tract.config();
            cfg.lengthCm = m_s.body.lengthCm;
            m_tract.configure(cfg);
            m_areas.assign(m_tract.sections(), 3.f);
        }
        m_tract.setMode(m_s.mode);
    }
    if (m_libDirty.load() && m_libMx.try_lock()) {
        m_lib = m_libPending;          // the UI still holds the previous one -> freed there
        m_libDirty = false;
        m_libMx.unlock();
        if (m_lib && m_event >= (int)m_lib->events.size()) { m_event = -1; m_state = PedalState::Idle; }
    }

    const float envDb = dbOf(m_env);
    const bool playing = envDb > m_s.releaseDb;

    if (m_panic.exchange(false)) { m_state = PedalState::Idle; m_event = -1; m_wetTgt = 0; m_wetMix = 0; }

    // ── Timed pedal (a show that runs itself) ─────────────────────────────
    if (m_s.autoPedalSec > 0.f) {
        m_autoPedalMs += dtMs;
        if (m_autoPedalMs >= m_s.autoPedalSec * 1000.f) { m_autoPedalMs = 0; m_pedalCount.fetch_add(1); }
    } else m_autoPedalMs = 0;

    // ── Pedal presses ─────────────────────────────────────────────────────
    const int presses = m_pedalCount.load();
    while (m_pedalSeen != presses) {
        ++m_pedalSeen;
        int sel = m_selected.load();
        switch (m_state) {
            case PedalState::Idle:
                // Already playing -> speak now. Silent -> wait for the note.
                if (envDb > m_s.triggerDb) startEvent(sel, false);
                else { m_state = PedalState::Armed; }
                break;
            case PedalState::Armed:
                m_state = PedalState::Idle;                 // second press cancels
                break;
            case PedalState::Running:
            case PedalState::Holding:
                if (m_s.retrigger == Retrigger::Stop) endEvent();
                else if (m_s.retrigger == Retrigger::Next && m_lib && !m_lib->events.empty())
                    { int nx = (m_event + 1) % (int)m_lib->events.size(); m_selected.store(nx); startEvent(nx, false); }
                else startEvent(m_event >= 0 ? m_event : sel, false);
                break;
        }
    }

    // ── State machine + event clock ───────────────────────────────────────
    const Event* ev = (m_lib && m_event >= 0 && m_event < (int)m_lib->events.size()) ? &m_lib->events[m_event] : nullptr;
    switch (m_state) {
        case PedalState::Armed:
            if (envDb > m_s.triggerDb) { startEvent(m_selected.load(), true); ev = m_event >= 0 ? &m_lib->events[m_event] : nullptr; }
            break;
        case PedalState::Running:
            if (ev && ev->clockWhilePlaying && !playing) { m_state = PedalState::Holding; m_silentMs = 0; }
            break;
        case PedalState::Holding:
            if (playing) m_state = PedalState::Running;
            else if ((m_silentMs += dtMs) > m_s.holdMs) { endEvent(); ev = nullptr; }
            break;
        default: break;
    }
    if (m_state == PedalState::Running && ev) {
        m_t += dtMs * m_s.speed;
        if (m_t >= ev->durationMs) {
            if (ev->loop) m_t = std::fmod(m_t, ev->durationMs);
            else { m_t = ev->durationMs - 1e-3f; endEvent(); if (!ev->endHold) ev = nullptr; }
        }
    }

    // ── Targets ───────────────────────────────────────────────────────────
    Pose tgt; uint32_t mask = 0; int seg = -1;
    const bool live = m_s.livePose;
    if (live) {
        for (int a = 0; a < ART_COUNT; ++a) tgt[a] = m_live[a].load();
        m_wetTgt = 1.f;
    } else if (ev) {
        targetsAt(m_t, tgt, mask, seg);
    } else {
        tgt = restPose();     // idle: a relaxed, slightly open mouth shapes the sound
    }

    const auto& tab = phonemeTable();
    const PhonemeDef* ph = (ev && seg >= 0) ? &tab[ev->segments[seg].phoneme] : nullptr;

    // Segment change: releases of stops make a burst; voiceless ones aspirate.
    if (seg != m_seg) {
        m_prevSeg = m_seg;
        if (ev && m_prevSeg >= 0 && m_prevSeg < (int)ev->segments.size()) {
            const PhonemeDef& prev = tab[ev->segments[m_prevSeg].phoneme];
            if (prev.kind == PKind::Stop) {
                m_burstEnv = prev.burst;
                m_burstIdx = std::min(m_tract.sections() - 1,
                                      m_tract.indexAtCm(Geometry::landmarkCm(prev.place) * m_s.body.lengthCm / Geometry::kNominalLength) + 1);
                if (prev.aspirationMs > 0) m_aspMsLeft = prev.aspirationMs;
            }
        }
        m_seg = seg;
    }

    // ── Articulator dynamics ──────────────────────────────────────────────
    for (int a = 0; a < ART_COUNT; ++a) {
        float w = omegaOf(a);
        float acc = w * w * (tgt[a] - m_pos[a]) - 2.f * w * m_vel[a];
        m_vel[a] += acc * dt;
        m_pos[a] += m_vel[a] * dt;
    }
    // Constriction tract variable (place + degree).
    float actTgt = 0.f;
    if (ph && ph->place && ph->constrictArea >= 0) {
        actTgt = 1.f;
        m_actPlaceIdx = m_tract.indexAtCm(Geometry::landmarkCm(ph->place) * m_s.body.lengthCm / Geometry::kNominalLength);
        m_actArea = std::max(0.0015f, ph->constrictArea);
    }
    {
        const float w = TWO_PI * 22.f;
        float acc = w * w * (actTgt - m_act) - 2.f * w * m_actVel;
        m_actVel += acc * dt; m_act = std::clamp(m_act + m_actVel * dt, 0.f, 1.f);
    }

    // ── Sources ───────────────────────────────────────────────────────────
    bool voiced = live ? true : (ev ? ev->voice : true);    // idle: the input passes through the relaxed mouth
    // Guitar-is-air: the guitar is the breath; voiceless consonants do not
    // switch it off -- the mouth shape (near-sealed lips, closures) does the work.
    if (ph) voiced = voiced && (m_s.guitarIsAir || ph->voiced) && ph->kind != PKind::Silence;
    if (m_aspMsLeft > 0) { voiced = false; m_aspMsLeft -= dtMs; }
    m_voiceTgt = voiced ? 1.f : 0.f;
    m_fricTgt = (ph && ph->kind == PKind::Fricative) ? ph->fric : 0.f;
    m_fricIdx = (ph && ph->place) ? std::min(m_tract.sections() - 1, m_actPlaceIdx + 1) : -1;
    float aspTgt = 0.f;
    if (ph && ph->kind == PKind::Aspirate) aspTgt = 0.9f;
    if (m_aspMsLeft > 0) aspTgt = 0.6f;
    m_aspAmp += (aspTgt - m_aspAmp) * 0.3f;

    // ── Geometry -> areas -> tube ─────────────────────────────────────────
    // The body's limits apply to what is simulated and what is drawn.
    m_pos = applyAnatomy(m_pos, m_s.body);
    m_geo.compute(m_pos, m_s.body, m_tract.sections(), m_shape);
    for (int i = 0; i < m_tract.sections(); ++i) m_areas[i] = m_shape.area[i];
    // Trill: the ridge constriction opens and closes ~27 times a second. Each
    // cycle: a short contact (~1/3, sealed) and a longer open phase; edges are
    // smoothed so the filter glides, it never clicks.
    if (ph && ph->kind == PKind::Trill) {
        m_trillPh += 27.f * dtMs * 0.001f;
        m_trillPh -= std::floor(m_trillPh);
        const float c = 0.5f + 0.5f * std::cos(6.2831853f * m_trillPh);      // 1 = contact
        const float seal = std::clamp((c - 0.45f) / 0.35f, 0.f, 1.f);
        m_actArea = std::exp((1.f - seal) * std::log(ph->constrictArea) + seal * std::log(0.0015f));
        m_pos[TIP_UP] = std::clamp(m_pos[TIP_UP] - 0.25f * (1.f - seal), -1.f, 1.2f);   // the picture: tip flutters
    } else m_trillPh = 0.f;
    if (m_act > 1e-3f && m_actPlaceIdx >= 0) {
        const float A = std::exp((1.f - m_act) * std::log(6.f) + m_act * std::log(m_actArea));
        const int half = std::max(1, (int)std::lround(0.5f / m_tract.dx()));
        for (int i = std::max(0, m_actPlaceIdx - half); i <= std::min(m_tract.sections() - 1, m_actPlaceIdx + half); ++i)
            m_areas[i] = std::min(m_areas[i], A);
    }
    // Tissue has mass: a cross-section can't change faster than a real lip or
    // tongue closure (~20 ms from open to sealed). Limiting the change per
    // control step in proportion (log-area) removes every click while a
    // trill (27 Hz) or a fast flick still passes.
    {
        const float maxStep = 0.42f * dtMs;                       // ln-units per ms: open->sealed in ~20 ms
        if (m_areasSmooth.size() != m_areas.size()) m_areasSmooth = m_areas;
        for (size_t i = 0; i < m_areas.size(); ++i) {
            float cur = std::log(std::max(m_areasSmooth[i], 1e-4f)), tgt = std::log(std::max(m_areas[i], 1e-4f));
            cur += std::clamp(tgt - cur, -maxStep, maxStep);
            m_areasSmooth[i] = std::exp(cur);
        }
        float vcur = std::log(std::max(m_velSmooth, 1e-4f)), vt = std::log(std::max(m_shape.velumArea, 1e-4f));
        vcur += std::clamp(vt - vcur, -maxStep, maxStep);
        m_velSmooth = std::exp(vcur);
    }
    m_tract.setTargets(m_areasSmooth.data(), m_velSmooth, kControlEvery * m_tract.config().oversample);

    // ── Publish for the UI ────────────────────────────────────────────────
    if (m_viewMx.try_lock()) {
        m_view.state = m_state;
        m_view.eventIndex = m_event;
        m_view.phoneme = ph ? int(ph - tab.data()) : -1;
        m_view.eventTimeMs = m_t;
        m_view.eventDurationMs = ev ? ev->durationMs : 0;
        m_view.inputDb = envDb;
        m_view.outputDb = dbOf(m_outPeak);
        m_view.voicing = m_voice;
        m_view.frication = m_fric;
        m_view.pose = m_pos;
        m_viewMx.unlock();
    }
    m_outPeak *= 0.9f;
}

void Engine::process(const float* in, float* out, size_t n) {
    const float smooth4ms = 1.f - std::exp(-1.f / (0.004f * (float)m_fs));
    const float wetStep = 1.f / (0.015f * (float)m_fs);
    const float burstDecay = std::exp(-1.f / (0.008f * (float)m_fs));
    const float hpA = std::exp(-TWO_PI * 900.f / (float)m_fs);       // frication high-pass
    const float aspA = std::exp(-TWO_PI * 3500.f / (float)m_fs);     // aspiration low-pass
    // Mode A is a talk box: a real mouth radiating into the air, so the lips
    // always radiate fully (its guitar character comes from the source).
    // Mode B: the character knob trades human radiation tilt for guitar tone.
    const float ch = m_s.mode == Mode::A_Mouth ? 1.f : std::clamp(m_s.character, 0.f, 1.f);
    m_tract.setRadiation(ch);
    // Removing the radiation tilt removes ~(1-c)*14 dB of gain; compensate.
    const float makeup = std::pow(10.f, (m_s.makeupDb + m_s.outputGainDb - 14.f * (1.f - ch)) / 20.f);
    // Source tilt: a guitar falls ~6 dB/oct, a glottis ~12 dB/oct. brightness
    // < 0 blends toward a 700 Hz one-pole (glottal-like), > 0 pre-emphasises.
    const float pre = 0.95f * std::clamp(m_s.brightness, 0.f, 1.f);
    const float darken = std::clamp(-m_s.brightness, 0.f, 1.f);
    const float tiltA = std::exp(-TWO_PI * 700.f / (float)m_fs);
    // Frequency-dependent losses of the real tract (viscous/thermal, radiation)
    // grow with frequency; the lossless KL upper modes are tamed by a gentle
    // 1-pole at 7 kHz on the radiated sound.
    const float hfA = std::exp(-TWO_PI * 7000.f / (float)m_fs);

    for (size_t i = 0; i < n; ++i) {
        if (m_ctl == 0) control();
        if (++m_ctl >= kControlEvery) m_ctl = 0;

        const float x = in[i];
        const float ax = std::fabs(x);
        m_env += (ax > m_env ? m_envAtk : m_envRel) * (ax - m_env);
        m_envSlow += 0.002f * (m_env - m_envSlow);

        m_voice += (m_voiceTgt - m_voice) * smooth4ms;
        m_fric += (m_fricTgt - m_fric) * smooth4ms;

        // Guitar = the throat's buzz. Pre-emphasis restores the upper
        // harmonics a pickup rolls off (formants need energy above 1 kHz).
        const float xs = x;                 // the sound enters the throat as it is
        m_tiltLp = tiltA * m_tiltLp + (1.f - tiltA) * xs;
        const float shaped = xs + darken * (4.f * m_tiltLp - xs);       // 4x: keep the level comparable
        const float src = (shaped - pre * m_preState) * m_voice;
        m_preState = shaped;

        // Noise sources -- their air comes from your playing (envelope).
        const float wn = noise();
        const float hp = hpA * (m_hpState + wn - m_hpPrev);
        m_hpState = hp; m_hpPrev = wn;
        float fricS = 0.f; int idx = m_fricIdx;
        // Mode A (talk box) radiates every hiss at full strength: keep it softer.
        const float air = m_env * m_s.noiseGain * (m_s.mode == Mode::A_Mouth ? 0.6f : 1.f);
        if (m_burstEnv > 0.02f) {
            fricS += hp * m_burstEnv * 2.5f * std::max(air, m_envSlow * m_s.noiseGain);
            idx = m_burstIdx;
            m_burstEnv *= burstDecay;
        }
        fricS += hp * m_fric * air * 0.9f;
        m_aspLp = aspA * m_aspLp + (1.f - aspA) * wn;
        const float asp = m_aspLp * m_aspAmp * air * 1.2f;

        float y = m_tract.processSample(src, fricS, asp, idx) * makeup;
        m_hfLp = hfA * m_hfLp + (1.f - hfA) * y;
        y = m_hfLp;

        if (m_wetMix < m_wetTgt) m_wetMix = std::min(m_wetTgt, m_wetMix + wetStep);
        else if (m_wetMix > m_wetTgt) m_wetMix = std::max(m_wetTgt, m_wetMix - wetStep);
        const float w = m_wetMix * m_s.wet; (void)w;
        // Dry guitar delayed by the mouth's own latency (travel time from the
        // source to the lips + the 2x resampling filters): blending without
        // this made a comb filter -- the metallic sound.
        float dry = x;
        if (!m_dryDelay.empty()) { dry = m_dryDelay[m_dryPos]; m_dryDelay[m_dryPos] = x; if (++m_dryPos == m_dryDelay.size()) m_dryPos = 0; }
        // Idle -> the clean guitar, untouched and undelayed. Speaking -> the
        // mouth, with the speak-amount blend using the aligned dry.
        const float sw = std::clamp(m_s.wet, 0.f, 1.f);
        float o = x * (1.f - m_wetMix) + (y * sw + dry * (1.f - sw)) * m_wetMix;
        o = std::fabs(o) < 0.8f ? o : std::tanh(o);   // safety limiter
        m_outPeak = std::max(m_outPeak, std::fabs(o));
        out[i] = o;
    }
}

} // namespace hotstuff
