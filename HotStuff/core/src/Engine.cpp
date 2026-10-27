#include "hotstuff/Engine.h"
#include "hotstuff/Phonemes.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
#include <xmmintrin.h>
#define HOTSTUFF_FTZ 1
#endif

namespace {
// Denormals (tiny decaying values in the tube and filters) cost ~100x per
// operation on x86. Flush them to zero for this block, then give the host
// its own float mode back.
struct DenormalGuard {
#ifdef HOTSTUFF_FTZ
    unsigned int saved = _mm_getcsr();
    DenormalGuard() { _mm_setcsr(saved | 0x8040u); }   // FTZ | DAZ
    ~DenormalGuard() { _mm_setcsr(saved); }
#endif
};
}

namespace hotstuff {

namespace {
constexpr float TWO_PI = 6.28318530718f;
constexpr float kFricBoost = 2.5f, kSibBoost = 6.0f;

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
    cfg.lengthCm = tractLengthCm(m_s);
    cfg.oralStartFraction = m_s.body.pharynxFraction;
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
    m_preState = m_hpState = m_hpPrev = m_hp2State = m_hp2Prev = m_aspLp = m_tiltLp = m_hfLp = 0;

    // Flutter re-times the input through a short delay; its centre is the most
    // it can swing either way (Klatt flutter at 1: +-0.34 ms).
    m_flCenter = (size_t)std::ceil(0.0004 * m_fs) + 2;
    {   // one-way travel source->lips (Mode B: full tract) + 62 taps at 2x = 31 samples
        const double travel = m_tract.config().lengthCm / m_tract.config().soundSpeed * m_fs;
        m_dryDelay.assign(std::max<size_t>(1, (size_t)std::lround(travel) + 31 + m_flCenter), 0.f); m_dryPos = 0;
    }
    m_flBuf.assign(2 * m_flCenter + 4, 0.f); m_flPos = 0; m_flT = 0; m_flD = -1.0; m_flDInc = 0; m_flLeft = 0; m_glotLp = 0;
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

// Natural timing (Settings::naturalTiming): consonants get their intrinsic
// durations (never longer than written; a run like "ssss" stretches with
// sqrt of its length), vowels share what is left in proportion to their
// written lengths. Trills keep their time (that is how long the R rolls).
void Engine::buildTimeWarp() {
    m_warpT1.clear();
    if (!m_lib || m_event < 0 || m_event >= (int)m_lib->events.size()) return;
    const Event& e = m_lib->events[m_event];
    const size_t n = e.segments.size();
    if (!m_s.naturalTiming || n < 2) { for (auto& s : e.segments) m_warpT1.push_back(s.t1); return; }
    const auto& tab = phonemeTable();
    const float total = e.segments.back().t1 - e.segments.front().t0;
    // A written "unit": the shortest segment's length (one letter).
    float unit = 1e9f; for (auto& s : e.segments) unit = std::min(unit, s.t1 - s.t0);
    unit = std::max(unit, 1.f);
    std::vector<float> d(n); float fixed = 0.f, vowelWritten = 0.f;
    for (size_t i = 0; i < n; ++i) {
        const float w = e.segments[i].t1 - e.segments[i].t0;
        float intrinsic = -1.f;
        switch (tab[e.segments[i].phoneme].kind) {
            case PKind::Stop:        intrinsic = 70.f;  break;
            case PKind::Fricative:   intrinsic = 110.f; break;
            case PKind::Nasal:       intrinsic = 75.f;  break;
            case PKind::Approximant: intrinsic = 60.f;  break;
            case PKind::Aspirate:    intrinsic = 60.f;  break;
            default: break;                                   // vowels, silence, trills: written time
        }
        if (intrinsic > 0.f) { d[i] = std::min(w, intrinsic * std::sqrt(std::max(1.f, w / unit))); fixed += d[i]; }
        else if (tab[e.segments[i].phoneme].kind == PKind::Vowel) { d[i] = -w; vowelWritten += w; }
        else { d[i] = w; fixed += w; }
    }
    const float vowelTime = std::max(0.f, total - fixed);
    float t = e.segments.front().t0;
    for (size_t i = 0; i < n; ++i) {
        const float len = d[i] < 0.f ? (vowelWritten > 0.f ? -d[i] / vowelWritten * vowelTime : 0.f) : d[i];
        t += len;
        m_warpT1.push_back(t);
    }
    if (vowelWritten <= 0.f) { m_warpT1.clear(); for (auto& s : e.segments) m_warpT1.push_back(s.t1); }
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
        const bool warp = (int)m_warpT1.size() == n;
        for (int i = 0; i < n; ++i) if (tMs < (warp ? m_warpT1[(size_t)i] : e.segments[i].t1)) { segIdx = i; break; }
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
    buildTimeWarp();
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

    // â”€â”€ Pick up UI changes (never block the audio thread) â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
    if (m_settingsDirty.load() && m_settingsMx.try_lock()) {
        Settings ns = m_pending;
        m_settingsDirty = false;
        m_settingsMx.unlock();
        bool reconf = std::fabs(tractLengthCm(ns) - tractLengthCm(m_s)) > 1e-3f
                   || std::fabs(ns.body.pharynxFraction - m_s.body.pharynxFraction) > 1e-4f;
        m_s = ns;
        if (reconf) {          // tract length changes the section count (rare, user action)
            TractConfig cfg = m_tract.config();
            cfg.lengthCm = tractLengthCm(m_s);
            cfg.oralStartFraction = m_s.body.pharynxFraction;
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

    // The body as simulated: its tract length includes the larynx height.
    Body bodyNow = m_s.body; bodyNow.lengthCm = tractLengthCm(m_s);
    const float envDb = dbOf(m_env);
    const bool playing = envDb > m_s.releaseDb;

    if (m_panic.exchange(false)) { m_state = PedalState::Idle; m_event = -1; m_wetTgt = 0; m_wetMix = 0; }

    // â”€â”€ Timed pedal (a show that runs itself) â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
    if (m_s.autoPedalSec > 0.f) {
        m_autoPedalMs += dtMs;
        if (m_autoPedalMs >= m_s.autoPedalSec * 1000.f) { m_autoPedalMs = 0; m_pedalCount.fetch_add(1); }
    } else m_autoPedalMs = 0;

    // â”€â”€ Pedal presses â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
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

    // â”€â”€ State machine + event clock â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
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

    // â”€â”€ Targets â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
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
    // Formant tuning: map the note (octaves from G3) to jaw, spread and rounding.
    if (const float ft = std::clamp(m_s.formantTune, 0.f, 1.f); ft > 0.f && m_f0Est > 0.f) {
        const float k = std::clamp(std::log2(m_f0Est / 196.f) / 1.5f, -1.f, 1.f);
        tgt[JAW]        += ft * 0.35f * k;
        tgt[LIP_SPREAD] += ft * 0.6f * std::max(k, 0.f);
        tgt[LIP_UPPER]  += ft * 0.5f * std::max(k, 0.f);
        tgt[LIP_ROUND]  += ft * 0.6f * std::max(-k, 0.f);
    }
    // Liveliness: smooth random drift (~1-4 Hz) on the big articulators, a few
    // percent of their range -- a held vowel breathes instead of freezing.
    if (const float lv = std::clamp(m_s.liveliness, 0.f, 1.f); lv > 0.f) {
        static constexpr int kArts[] = { JAW, TB_X, TB_Y, TIP_UP, LIP_ROUND, LIP_SPREAD };
        static constexpr float kAmt[] = { 0.04f, 0.07f, 0.07f, 0.05f, 0.05f, 0.05f };
        const float a = 1.f - std::exp(-dt * 6.2831853f * 2.5f);
        for (int i = 0; i < 6; ++i) {
            const int art = kArts[i];
            m_wander1[art] += a * (noise() * 2.2f - m_wander1[art]);
            m_wander2[art] += a * (m_wander1[art] - m_wander2[art]);
            tgt[art] += lv * kAmt[i] * m_wander2[art] * 3.f;
        }
    }

    const auto& tab = phonemeTable();
    const PhonemeDef* ph = (ev && seg >= 0) ? &tab[ev->segments[seg].phoneme] : nullptr;
    // Jet turbulence peaks near the Strouhal frequency 0.2 U/d; air through a
    // smaller opening A moves faster (U/A) past a smaller d (~sqrt A), so the
    // peak scales as A^-1.5: S (a narrow groove) is brightest, SH (wider) darker.
    if (ph && ph->kind == PKind::Fricative) {
        // At the lips or teeth (F, V, TH, DH) there is no cavity in front to
        // colour it: the noise radiates straight out, flat -- why they are weak
        // and bright. Behind the teeth the jet's own peak applies.
        const bool front = ph->place && (!std::strcmp(ph->place, "lips") || !std::strcmp(ph->place, "teeth"));
        // S at ~8 kHz, SH at ~2.8 kHz: the female peaks (Jongman et al. 2000).
        const float fc = front ? 12000.f
                               : std::clamp(8000.f * std::pow(0.05f / std::max(ph->constrictArea, 0.01f), 1.5f), 2500.f, 12000.f);
        // F/TH have no cavity in front to resonate: ~10 dB weaker than S.
        m_fricScale = front ? 0.45f : 1.f;
        m_sibCoef = 1.f - std::exp(-TWO_PI * fc / (float)m_fs);
    }

    // Segment change: releases of stops make a burst; voiceless ones aspirate.
    if (seg != m_seg) {
        m_prevSeg = m_seg;
        if (ev && m_prevSeg >= 0 && m_prevSeg < (int)ev->segments.size()) {
            const PhonemeDef& prev = tab[ev->segments[m_prevSeg].phoneme];
            if (prev.kind == PKind::Stop) {
                m_burstEnv = prev.burst;
                m_burstIdx = std::min(m_tract.sections() - 1,
                                      m_tract.indexAtCm(Geometry::nominalToPhys(Geometry::landmarkCm(prev.place), bodyNow)) + 1);
                if (prev.aspirationMs > 0) m_aspMsLeft = prev.aspirationMs;
            }
        }
        m_seg = seg;
    }

    // â”€â”€ Articulator dynamics â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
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
        m_actPlaceIdx = m_tract.indexAtCm(Geometry::nominalToPhys(Geometry::landmarkCm(ph->place), bodyNow));
        m_actArea = std::max(0.0015f, ph->constrictArea);
    }
    {
        const float w = TWO_PI * 22.f;
        float acc = w * w * (actTgt - m_act) - 2.f * w * m_actVel;
        m_actVel += acc * dt; m_act = std::clamp(m_act + m_actVel * dt, 0.f, 1.f);
    }

    // â”€â”€ Sources â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
    bool voiced = live ? true : (ev ? ev->voice : true);    // idle: the input passes through the relaxed mouth
    // Guitar-is-air: the guitar is the breath; voiceless consonants do not
    // switch it off -- the mouth shape (near-sealed lips, closures) does the work.
    // Throat on (Mode B) the input IS the folds: they stop for a voiceless
    // consonant (H, S, F, T, K, P) as a real voice does, leaving the air alone
    // -- with the buzz running through them every consonant drowned. A talk box
    // (Mode A) keeps the guitar going; there the mouth shape does the work.
    const bool talkBox = m_s.mode == Mode::A_Mouth;
    if (ph) voiced = voiced && ((m_s.guitarIsAir && talkBox) || ph->voiced) && ph->kind != PKind::Silence;
    if (m_aspMsLeft > 0) { voiced = false; m_aspMsLeft -= dtMs; }
    m_voiceTgt = voiced ? 1.f : 0.f;
    m_fricTgt = (ph && ph->kind == PKind::Fricative) ? ph->fric : 0.f;
    m_fricIdx = (ph && ph->place) ? std::min(m_tract.sections() - 1, m_actPlaceIdx + 1) : -1;
    float aspTgt = 0.f;
    if (ph && ph->kind == PKind::Aspirate) aspTgt = 0.9f;
    if (m_aspMsLeft > 0) aspTgt = 0.6f;
    m_aspAmp += (aspTgt - m_aspAmp) * 0.3f;

    // â”€â”€ Geometry -> areas -> tube â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
    // The body's limits apply to what is simulated and what is drawn.
    bool hit = false;
    m_pos = applyAnatomy(m_pos, m_s.body, &hit);
    // A new contact (tongue reaches a lip corner, lips meet it): one transient.
    if (hit && !m_hitPrev) { m_contactEnv = 1.f; m_contactIdx = m_tract.sections() - 1; }
    m_hitPrev = hit;
    m_tract.setKinetic(std::clamp(m_s.airflow, 0.f, 1.f), std::clamp(m_s.pressureDrive, 0.f, 1.f));
    m_geo.compute(m_pos, bodyNow, m_tract.sections(), (float)m_tract.dx(), m_shape);
    for (int i = 0; i < m_tract.sections(); ++i) m_areas[i] = m_shape.area[i];
    // Around the teeth: interdental gaps (~0.08 cm^2) always, plus the cheek
    // corridor that a spread mouth opens (up to ~0.35 cm^2).
    // Junction j sits between sections j-1 and j: going around the teeth
    // sections means from the junction after the last section behind them to
    // the junction before the first section in front of them.
    // Puffed cheeks: the oral cavity (from the back of the mouth to behind the
    // teeth) widens; the throat and the lips are unchanged.
    if (const float pf = m_puffSmooth; pf > 1e-4f && m_shape.teethFrom > 0) {
        const int i0 = m_tract.indexAtCm(Geometry::nominalToPhys(Geometry::oralStartNominal(), bodyNow));
        for (int i = std::max(0, i0); i <= m_shape.teethFrom; ++i) m_areas[i] *= 1.f + 1.5f * pf;
    }
    // Bellows: the oral volume V = sum(A dx) behind the teeth. Puffing then
    // thinning the cheeks changes it; the air it moves, U = -dV/dt, is pushed
    // through the mouth (and heard) -- the cheeks as a pump.
    if (m_shape.teethFrom > 0) {
        const int i0 = std::max(0, m_tract.indexAtCm(Geometry::nominalToPhys(Geometry::oralStartNominal(), bodyNow)));
        // Only the CHEEKS pump. The air they move is U = -dV/dt with the extra
        // volume dV = 1.5 * V0 * d(puff): V0 is the oral volume, smoothed (summing
        // sections directly jumped whenever the jaw moved the teeth's index).
        float V = 0.f;
        for (int i = i0; i <= m_shape.teethFrom; ++i) V += m_shape.area[i] * (float)m_tract.dx();
        m_oralVolSmooth += (1.f - std::exp(-dt / 0.2f)) * (V - m_oralVolSmooth);
        // Cheeks are tissue: the puff glides (~60 ms). Its setting arrives in
        // steps (one per audio block from a host or slider); differentiating the
        // steps directly gave a spike per block -- a 100 Hz buzz of fake air.
        m_puffSmooth += (1.f - std::exp(-dt / 0.06f)) * (std::clamp(m_s.cheekPuff, 0.f, 1.f) - m_puffSmooth);
        const float puff = m_puffSmooth;
        const float U = m_oralVolPrev < 0.f ? 0.f : -1.5f * m_oralVolSmooth * (puff - m_oralVolPrev) / dt;   // cm^3/s
        m_oralVolPrev = puff;
        // Only the fast part is sound: a slow puff becomes static pressure (not
        // modelled -- the tube is acoustic), and below ~20 Hz it is felt, not heard. High-pass at 20 Hz.
        m_bellowsLp += (1.f - std::exp(-dt * 6.2831853f * 20.f)) * (U - m_bellowsLp);
        m_tract.setVolumeSource((i0 + m_shape.teethFrom) / 2, std::clamp((U - m_bellowsLp) * 0.0005f, -0.2f, 0.2f));
    }
    m_tract.setWhistle(std::clamp(m_s.whistle, 0.f, 1.f));
    if (m_shape.teethFrom > 0 && m_shape.teethTo > m_shape.teethFrom)
        m_tract.setTeethBypass(m_shape.teethFrom + 1, m_shape.teethTo,
                               0.08f + 0.35f * std::clamp(m_pos[LIP_SPREAD], 0.f, 1.f), 2.5f);
    // Metal throat: narrowed epilarynx (first ~2 cm above the folds) and a
    // tightened pharynx. Only the shape -- the source part is in process().
    if (const float mt = std::clamp(m_s.metal, 0.f, 1.f); mt > 0.f) {
        const float dx = (float)m_tract.dx();
        for (int i = 0; i < m_tract.sections(); ++i) {
            const float s = (i + 0.5f) * dx;
            // The ring (a strong resonance near 3 kHz) needs CONTRAST: a narrow
            // epilarynx opening into a wide pharynx -- its area ratio below
            // ~1/6 makes the epilarynx resonate on its own (Sundberg's singer's
            // formant; Titze & Story). Narrowing both, as a first try did,
            // removed the contrast and the ring with it.
            if (s < 2.0f)      m_areas[i] *= 1.f - 0.85f * mt;     // epilarynx: ~0.8 -> ~0.12 cm^2
            else if (s < 6.0f) m_areas[i] *= 1.f + 0.60f * mt;     // pharynx opens
        }
    }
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

    // â”€â”€ Publish for the UI â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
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
    DenormalGuard ftz;
    const float smooth4ms = 1.f - std::exp(-1.f / (0.004f * (float)m_fs));
    const float wetStep = 1.f / (0.015f * (float)m_fs);
    const float burstDecay = std::exp(-1.f / (0.008f * (float)m_fs));
    const float hpA = std::exp(-TWO_PI * 900.f / (float)m_fs);       // frication high-pass
    const float hp2A = std::exp(-TWO_PI * 2000.f / (float)m_fs);
    const float aspA = std::exp(-TWO_PI * 3500.f / (float)m_fs);     // aspiration low-pass
    // Mode A is a talk box: a real mouth radiating into the air, so the lips
    // always radiate fully (its guitar character comes from the source).
    // Mode B: the character knob trades human radiation tilt for guitar tone.
    const float ch = m_s.mode == Mode::A_Mouth ? 1.f : std::clamp(m_s.character, 0.f, 1.f);
    m_tract.setRadiation(ch);
    // Removing the radiation tilt removes ~(1-c)*14 dB of gain; compensate.
    // The narrowed throat of the metal setting chokes ~11 dB at 0.85 (measured
    // on the reel): compensate so a scream is as loud as the clean voice.
    const float makeup = std::pow(10.f, (m_s.makeupDb + m_s.outputGainDb - 14.f * (1.f - ch)
                                         + 13.f * std::clamp(m_s.metal, 0.f, 1.f)) / 20.f);
    // Source tilt: a guitar falls ~6 dB/oct, a glottis ~12 dB/oct. brightness
    // < 0 blends toward a 700 Hz one-pole (glottal-like), > 0 pre-emphasises.
    const float pre = 0.95f * std::clamp(m_s.brightness, 0.f, 1.f);
    const float darken = std::clamp(-m_s.brightness, 0.f, 1.f);
    const float tiltA = std::exp(-TWO_PI * 700.f / (float)m_fs);
    // Folds (throat on only): flutter depth and glottal tilt.
    const bool throat = m_s.mode == Mode::B_FullTract;
    const float fl = throat ? std::clamp(m_s.folds, 0.f, 1.f) : 0.f;
    const float gt = fl;
    const float glotA = std::exp(-TWO_PI * 500.f / (float)m_fs);
    // Throat on, the consonants' air is all there is while the folds rest:
    // calibrated (hotstuff_dbg_cons, A4) to speech -- S/SH ~12 dB under the
    // vowel and brighter than it above 3 kHz, F/TH ~22 dB under (Stevens 1998,
    // Jongman et al. 2000). The talk box keeps its own balance.
    const float fricBoost = throat ? kFricBoost * m_fricScale : 1.f, sibBoost = throat ? kSibBoost * m_fricScale : 1.f;
    // Gain that keeps the note's own level: at f0 a 500 Hz pole is down
    // sqrt(1 + (f0/500)^2); from the note finder when known, else A4.
    const float f0g = m_f0Est > 0.f ? m_f0Est : 440.f;
    const float glotGain = std::sqrt(1.f + (f0g / 500.f) * (f0g / 500.f));
    // Frequency-dependent losses of the real tract (viscous/thermal, radiation)
    // grow with frequency; the lossless KL upper modes are tamed by a gentle
    // 1-pole at 7 kHz on the radiated sound.
    const float hfA = std::exp(-TWO_PI * 7000.f / (float)m_fs);
    const float ffA = 1.f - std::exp(-TWO_PI * 600.f / (float)m_fs);      // fundamental finder for the false folds
    const float contactDecay = std::exp(-1.f / (0.003f * (float)m_fs));
    const float ffSmooth = 1.f - std::exp(-1.f / (0.0006f * (float)m_fs)); // fold closing ramp (~0.6 ms)

    for (size_t i = 0; i < n; ++i) {
        if (m_ctl == 0) control();
        if (++m_ctl >= kControlEvery) m_ctl = 0;

        const float x = in[i];
        const float ax = std::fabs(x);
        // Note finder: period between rising zero crossings of the low-passed
        // input, smoothed; only while playing.
        if (m_s.formantTune > 0.f) {
            m_ptLp += ffA * (x - m_ptLp);
            ++m_ptSince;
            if (m_ptPrev <= 0.f && m_ptLp > 0.f) {
                const float f = (float)m_fs / (float)std::max(1, m_ptSince);
                if (f > 50.f && f < 1400.f && m_env > 0.003f) m_f0Est = m_f0Est <= 0.f ? f : m_f0Est + 0.08f * (f - m_f0Est);
                m_ptSince = 0;
            }
            m_ptPrev = m_ptLp;
        }
        m_env += (ax > m_env ? m_envAtk : m_envRel) * (ax - m_env);
        m_envSlow += 0.002f * (m_env - m_envSlow);

        m_voice += (m_voiceTgt - m_voice) * smooth4ms;
        m_fric += (m_fricTgt - m_fric) * smooth4ms;

        // Guitar = the throat's buzz. Pre-emphasis restores the upper
        // harmonics a pickup rolls off (formants need energy above 1 kHz).
        // Throat on: the input is the folds' buzz -- re-timed by flutter and
        // tilted like a glottal pulse (see Settings::folds). The delay runs in
        // both modes (constant latency); only Mode B swings it.
        float xs = x;
        {
            m_flBuf[m_flPos] = x;
            const size_t N = m_flBuf.size();
            // Klatt (1990): dF0/F0 = (FL/50)/100 * sum of three sines; with the
            // pitch set by a delay, F0 deviation = -dD/dt, so the delay is that
            // sum integrated (cosines over 2 pi f). Evaluated every 32 samples,
            // ramped linearly in between (the slowest sine is 4.7 Hz).
            if (m_flLeft == 0) {
                double dn = (double)m_flCenter;
                if (fl > 0.f) {
                    m_flT += 32.0 / m_fs;
                    if (m_flT > 1000.0) m_flT -= 1000.0;
                    const double t = m_flT, a = 0.015 / 3.0 * fl;
                    dn -= m_fs * a * (std::sin(TWO_PI * 4.7 * t) / (TWO_PI * 4.7) + std::sin(TWO_PI * 7.1 * t) / (TWO_PI * 7.1)
                                    + std::sin(TWO_PI * 12.7 * t) / (TWO_PI * 12.7));
                }
                if (m_flD < 0.0) m_flD = dn;
                m_flDInc = (dn - m_flD) / 32.0; m_flLeft = 32;
            }
            m_flD += m_flDInc; --m_flLeft;
            const double d = m_flD;
            // 4-point Hermite read d samples back.
            const double rp = (double)m_flPos - d + (double)N * 4;
            const size_t i1 = (size_t)rp % N; const float fr = (float)(rp - std::floor(rp));
            const float y0 = m_flBuf[(i1 + N - 1) % N], y1 = m_flBuf[i1], y2 = m_flBuf[(i1 + 1) % N], y3 = m_flBuf[(i1 + 2) % N];
            const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            xs = ((c3 * fr + c2) * fr + c1) * fr + y1;
            if (++m_flPos == N) m_flPos = 0;
            // Glottal tilt: an extra -6 dB/oct above ~500 Hz, level kept at the note.
            m_glotLp = glotA * m_glotLp + (1.f - glotA) * xs;
            xs += gt * (glotGain * m_glotLp - xs);
        }
        m_tiltLp = tiltA * m_tiltLp + (1.f - tiltA) * xs;
        const float shaped = xs + darken * (4.f * m_tiltLp - xs);       // 4x: keep the level comparable
        float src = (shaped - pre * m_preState) * m_voice;
        // Metal: the false folds close on every other cycle of the source
        // (period doubling -> the sub-octave growl), with random depth per
        // cycle (jitter -> roughness). The cycle is found from the source
        // itself, so no pitch tracker and no latency.
        if (const float mt = std::clamp(m_s.metal, 0.f, 1.f); mt > 0.f) {
            m_ffLp += ffA * (xs - m_ffLp);
            if (m_ffPrev <= 0.f && m_ffLp > 0.f) {
                m_ffToggle ^= 1;
                const float depth = mt * (0.55f + 0.25f * noise());
                m_ffTarget = m_ffToggle ? 1.f - std::clamp(depth, 0.f, 0.95f) : 1.f;
            }
            m_ffPrev = m_ffLp;
            m_ffGain += ffSmooth * (m_ffTarget - m_ffGain);
            src *= m_ffGain;
        }
        m_preState = shaped;

        // Noise sources -- their air comes from your playing (envelope).
        // "Air" made of the guitar itself, never noise: its waveform
        // differentiated (+6 dB/oct) and folded (x|x| creates its upper
        // harmonics), normalised by how hard you play. Consonant hiss, bursts
        // and rasp are then the guitar's own top harmonics -- pitched and
        // rhythmic with your note, as in a real talk box -- and silence in is
        // silence out.
        // Second difference (+12 dB/oct, like pressure -> particle acceleration)
        // of the folded signal: its energy sits where hiss lives, not at the note.
        const float fold = x * std::fabs(x) * 4.f + x;
        const float d2 = fold - 2.f * m_airPrev + m_airPrev2; m_airPrev2 = m_airPrev; m_airPrev = fold;
        const float wn = std::clamp(d2 * 12.f / (m_env + 0.002f), -3.f, 3.f) * 0.33f;
        const float hp1 = hpA * (m_hpState + wn - m_hpPrev);
        m_hpState = hp1; m_hpPrev = wn;
        // Turbulence sits above ~2 kHz (Stevens 1998: F/TH flat to 8 kHz, S
        // peaks 4-8 kHz). One pole left the note's low harmonics in it: a
        // muffled buzz instead of a hiss. A second stage at 2 kHz.
        const float hp = hp2A * (m_hp2State + hp1 - m_hp2Prev);
        m_hp2State = hp; m_hp2Prev = hp1;
        float fricS = 0.f; int idx = m_fricIdx;
        // Mode A (talk box) radiates every hiss at full strength: keep it softer.
        const float airAmt = std::clamp(m_s.consonants, 0.f, 1.f) + m_s.noiseGain;
        const float air = m_env * airAmt * (m_s.mode == Mode::A_Mouth ? 0.6f : 1.f);
        if (m_burstEnv > 0.02f) {
            fricS += hp * m_burstEnv * 2.5f * std::max(air, m_envSlow * airAmt);
            idx = m_burstIdx;
            m_burstEnv *= burstDecay;
        }
        fricS += hp * m_fric * air * 0.9f * fricBoost;
        // Sibilance: the guitar as the air through the constriction. Envelope
        // (how hard you play) plus the waveform itself (|x|: it pulses at the
        // note, like a voiced fricative), only while a fricative is active.
        // Jet turbulence is not white: it peaks near the Strouhal frequency
        // (~0.2 U/d, a few kHz) and falls above -- two poles at ~5 kHz on the
        // high-passed noise. The cavity in front of the constriction then
        // colours it (that is what makes S bright and rounded SH darker).
        m_sibLp1 += m_sibCoef * (hp - m_sibLp1);
        m_sibLp2 += m_sibCoef * (m_sibLp1 - m_sibLp2);
        if (m_fric > 0.01f && m_s.sibilance > 0.f)
            fricS += m_sibLp2 * m_fric * std::clamp(m_s.sibilance, 0.f, 1.f) * (0.6f * m_env + 0.4f * ax) * 3.0f * sibBoost;
        // Contact: ~3 ms of high-passed noise at the lips, as loud as you play.
        if (m_contactEnv > 0.01f) {
            fricS += hp * m_contactEnv * std::clamp(m_s.contact, 0.f, 1.f) * 1.5f * std::max(m_env, m_envSlow);
            idx = m_contactIdx;
            m_contactEnv *= contactDecay;
        }
        m_aspLp = aspA * m_aspLp + (1.f - aspA) * wn;
        float asp = m_aspLp * m_aspAmp * air * 1.2f;
        // Metal: turbulence at the narrowed throat, its air from your playing.
        if (m_s.metal > 0.f) asp += m_aspLp * m_env * 0.35f * std::clamp(m_s.metal, 0.f, 1.f);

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
