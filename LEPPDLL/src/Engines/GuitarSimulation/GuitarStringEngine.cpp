#include "GuitarStringEngine.h"
#include "GuitarProtocol.h"
#include "ENGINES_PARAMS.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iostream>

namespace {
constexpr double kOpenStd[6] = { 82.41, 110.0, 146.83, 196.0, 246.94, 329.63 };

double noteNameToFreq(const std::string& name) {
    std::string clean = name;
    if (clean.rfind("note_", 0) == 0) clean = clean.substr(5);
    if (clean.empty()) return 0.0;
    int pc = 0;
    switch ((char)std::toupper((unsigned char)clean[0])) {
        case 'C': pc = 0; break; case 'D': pc = 2; break; case 'E': pc = 4; break;
        case 'F': pc = 5; break; case 'G': pc = 7; break; case 'A': pc = 9; break;
        case 'B': pc = 11; break; default: return 0.0;
    }
    size_t idx = 1;
    if (clean.size() > idx && clean[idx] == '#') { ++pc; ++idx; }
    else if (clean.size() > idx && clean[idx] == 'b') { --pc; ++idx; }
    int oct = 4;
    try { if (idx < clean.size()) oct = std::stoi(clean.substr(idx)); } catch (...) {}
    return 440.0 * std::pow(2.0, ((oct + 1) * 12 + pc - 69) / 12.0);
}
float getf(const std::map<std::string, std::string>& p, const char* k, float d) {
    auto it = p.find(k);
    if (it == p.end()) return d;
    try { return std::stof(it->second); } catch (...) { return d; }
}
} // namespace

bool GuitarStringEngine::init(const std::map<std::string, std::string>& params) {
    m_sampleRate = (int)getf(params, "sample_rate", (float)SAMPLE_RATE);
    m_sampleRate = std::max(8000, m_sampleRate);
    const int strings = std::clamp((int)getf(params, "num_strings", 6.f), hfloyd::kStrings, hfloyd::kMaxStrings);
    for (int i = 0; i < 4; ++i) {
        m_knobs.gain[i] = getf(params, "gain", i % 2 ? 0.30f : 0.35f);
        m_knobs.amp[i]  = getf(params, "amp", i % 2 ? 0.75f : 0.70f);
    }
    m_knobs.volume    = getf(params, "volume", 0.8f);
    m_knobs.tone      = getf(params, "tone", 0.75f);
    m_knobs.susDrive  = getf(params, "sus_drive", 0.6f);
    m_knobs.susHarm   = getf(params, "sus_harmonic", 0.f);
    m_knobs.pianoGain = getf(params, "piano_gain", 0.3f);
    m_knobs.pianoAmp  = getf(params, "piano_amp", 0.7f);
    m_knobs.pickMm    = getf(params, "pick_mm", 85.f);
    m_knobs.cab       = getf(params, "cab", 1.f) >= 0.5f;
    m_knobs.pickup    = std::clamp((int)getf(params, "pickup", 0.f), 0, 3);
    for (int i = 0; i < 6; ++i) { m_knobs.range[i] = 1.07f; m_knobs.strength[i] = 1.f; }
    {
        std::lock_guard<std::mutex> lk(m_cmdMutex);
        m_pending.clear();
        m_pending.reserve(1024); m_work.reserve(1024);
        m_model.init(m_sampleRate, strings);
        m_mono.assign(4096, 0.f);
    }
    { std::lock_guard<std::mutex> lk(m_viewMutex); m_view = m_model.view(); }
    std::cout << "[GuitarStringEngine] headless Floyd, " << strings << " strings, sr=" << m_sampleRate << "\n";
    return true;
}

// ── Command queue ────────────────────────────────────────────────────────────
void GuitarStringEngine::push(const Cmd& c) {
    std::lock_guard<std::mutex> lk(m_cmdMutex);
    if (m_pending.size() > 8192) m_pending.erase(m_pending.begin(), m_pending.begin() + 4096);   // nobody is rendering
    m_pending.push_back(c);
}

void GuitarStringEngine::apply(const Cmd& c) {
    hfloyd::Model& m = m_model;
    switch (c.op) {
        case Cmd::Pluck:     m.pluck(c.s, c.a, c.b); break;
        case Cmd::Pinch:     m.pinch(c.s, c.a, c.b, c.i); break;
        case Cmd::Mute:      if (c.s < 0) { for (int k = 0; k < m.stringCount(); ++k) m.mute(k, c.a); } else m.mute(c.s, c.a); break;
        case Cmd::Release:   m.release(c.s, c.a > 0 ? c.a : 0.75f); break;
        case Cmd::Press:     m.press(c.s, c.i, c.a); break;
        case Cmd::PressFret: m.pressFret(c.s, c.i, c.a); break;
        case Cmd::Lift:      m.lift(c.s, c.i, c.a); break;
        case Cmd::LiftAll:   m.liftAll(c.s); break;
        case Cmd::Tap:       m.tap(c.s, c.i, c.a, c.b); break;
        case Cmd::TapFret:   m.tap(c.s, c.i, m.fingerSpot(c.s, c.a), c.b); break;
        case Cmd::Bend:      m.bend(c.s, c.a); break;
        case Cmd::BendSemis: m.bend(c.s, m.bendForSemitones(c.s, c.a)); break;
        case Cmd::Bar:       m.setBar(c.a, c.flag, c.b); break;
        case Cmd::Trigger:   m.setTrigger(c.s, c.a, c.b); break;
        case Cmd::BendTo:    m.bendTo(c.s, c.a, c.b); break;
        case Cmd::Vibrato:   m.vibrato(c.s, c.a, c.b); break;
        case Cmd::SlideTo:   m.slideTo(c.s, c.i, c.a, c.b); break;
        case Cmd::Wobble:    m.barWobble(c.a, c.b); break;
        case Cmd::TrigRange: m.setTriggerRange(c.s, c.a); break;
        case Cmd::TrigStrength: m.setTriggerStrength(c.s, c.a); break;
        case Cmd::Pickup:    m_knobs.pickup = std::clamp((int)c.a, 0, 3); break;
        case Cmd::PianoKey:  m.pianoKey(c.s, c.flag, c.a); break;
        case Cmd::OpenHz:    m.setOpenHz(c.s, c.a); break;
    }
}

// ── Public play API ──────────────────────────────────────────────────────────
void GuitarStringEngine::pluck(int s, float v, float pick) { push({ Cmd::Pluck, s, 0, v, pick }); }
void GuitarStringEngine::pinchPluck(int s, float v, float pick, int h) { push({ Cmd::Pinch, s, h, v, pick }); }
void GuitarStringEngine::mute(int s, float a) { push({ Cmd::Mute, s, 0, a }); }
void GuitarStringEngine::press(int s, int f, float mm) { push({ Cmd::Press, s, f, mm }); }
void GuitarStringEngine::pressFret(int s, int f, float fret) { push({ Cmd::PressFret, s, f, fret }); }
void GuitarStringEngine::lift(int s, int f, float snap) { push({ Cmd::Lift, s, f, snap }); }
void GuitarStringEngine::liftAll(int s) { push({ Cmd::LiftAll, s }); }
void GuitarStringEngine::tap(int s, int f, float mm, float v) { push({ Cmd::Tap, s, f, mm, v }); }
void GuitarStringEngine::bendMm(int s, float mm) { push({ Cmd::Bend, s, 0, mm }); }
void GuitarStringEngine::bendSemitones(int s, float st) { push({ Cmd::BendSemis, s, 0, st }); }
void GuitarStringEngine::setBar(float p, bool held, float sec) { Cmd c{ Cmd::Bar, 0, 0, p, sec }; c.flag = held; push(c); }
void GuitarStringEngine::barWobble(float d, float r) { push({ Cmd::Wobble, 0, 0, d, r }); }
void GuitarStringEngine::setTrigger(int s, float p, float sec) { push({ Cmd::Trigger, s, 0, p, sec }); }
void GuitarStringEngine::bendTo(int s, float st, float sec) { push({ Cmd::BendTo, s, 0, st, sec }); }
void GuitarStringEngine::vibrato(int s, float d, float r) { push({ Cmd::Vibrato, s, 0, d, r }); }
void GuitarStringEngine::slideTo(int s, int f, float mm, float sec) { push({ Cmd::SlideTo, s, f, mm, sec }); }
void GuitarStringEngine::setTriggerRange(int s, float mm) { if (s >= 0 && s < 6) m_knobs.range[s] = std::clamp(mm, 0.3f, 1.5f); }
void GuitarStringEngine::setTriggerStrength(int s, float n) { if (s >= 0 && s < 6) m_knobs.strength[s] = std::clamp(n, 0.6f, 4.f); }
void GuitarStringEngine::setPickup(int p) { m_knobs.pickup = std::clamp(p, 0, 3); }
void GuitarStringEngine::setSustain(bool on) { m_knobs.sustain = on; }
void GuitarStringEngine::pianoKey(int k, bool down, float v) { Cmd c{ Cmd::PianoKey, k, 0, v }; c.flag = down; push(c); }

hfloyd::View GuitarStringEngine::view() const { std::lock_guard<std::mutex> lk(m_viewMutex); return m_view; }

std::vector<GuitarFingerDown> GuitarStringEngine::closedFrets() const {
    const hfloyd::View v = view();
    std::vector<GuitarFingerDown> out;
    for (int s = 0; s < v.stringCount; ++s) {
        const hfloyd::StringView& sv = v.s[s];
        float front = -1.f;
        for (int k = 0; k < sv.fingerCount; ++k) front = std::max(front, sv.fingers[k]);
        for (int k = 0; k < sv.fingerCount; ++k) {
            GuitarFingerDown f;
            f.string = s; f.finger = k; f.mm = sv.fingers[k];
            f.fret = (float)hfloyd::fretAt(sv.fingers[k]);
            f.sounding = sv.fingers[k] == front;
            f.stoppingFret = sv.fretted && f.sounding ? sv.fret : 0;
            f.contact = f.sounding ? sv.contact : 0;
            out.push_back(f);
        }
    }
    return out;
}

std::vector<GuitarStringGraphicsState> GuitarStringEngine::graphicsStringStates() const {
    const hfloyd::View v = view();
    std::vector<GuitarStringGraphicsState> out;
    out.reserve((size_t)v.stringCount);
    for (int s = 0; s < v.stringCount; ++s)
        out.push_back(GuitarStringGraphicsState{ v.s[s].hz, v.s[s].fingerCount > 0, v.s[s].active != 0, v.s[s].openHz, v.s[s].level });
    return out;
}

// ── Events ───────────────────────────────────────────────────────────────────
// A pitch on a string becomes a finger on the neck: the fretboard input and the
// plain-note path speak in Hz, the guitar in places.
void GuitarStringEngine::playEvent(const guitar::PlayEvent& ev) {
    using K = guitar::PlayEvent::Kind;
    const int s = ev.string;
    const hfloyd::View v = view();
    auto openOf = [&](int str) { return str >= 0 && str < v.stringCount && v.s[str].openHz > 0 ? (double)v.s[str].openHz : (str >= 0 && str < 6 ? kOpenStd[str] : 110.0); };
    auto fingerAtHz = [&](double hz) {
        double open = openOf(s);
        if (ev.openHz > 0 && std::fabs(1200.0 * std::log2(ev.openHz / open)) > 1.0) {   // another tuning: turn the fine tuner
            push({ Cmd::OpenHz, s, 0, ev.openHz });
            open = ev.openHz;
        }
        const double fret = 12.0 * std::log2(std::max(1.0, hz) / open);
        if (fret < 0.03) push({ Cmd::Lift, s, 0, 0.f });
        else push({ Cmd::PressFret, s, 0, (float)std::min(fret, 23.9) });
    };
    const float pickMm = ev.pickSpot > 0 ? ev.pickSpot * (float)hfloyd::kScaleMm : 0.f;
    switch (ev.kind) {
        case K::Pluck:
            if (!ev.isDown) { push({ Cmd::Release, s }); break; }
            if (ev.value > 0) fingerAtHz(ev.value);
            { Cmd c{ ev.pinch ? Cmd::Pinch : Cmd::Pluck, s, ev.pinch ? ev.harmonic : 0, ev.velocity, pickMm }; c.delay = ev.ramp; push(c); }
            break;
        case K::Retune:   if (ev.value > 0) fingerAtHz(ev.value); break;
        case K::Bend:     if (ev.ramp > 0) bendTo(s, ev.value, ev.ramp); else push({ Cmd::BendSemis, s, 0, ev.value }); break;
        case K::BendMm:   push({ Cmd::Bend, s, 0, ev.value }); break;
        case K::Mute:     push({ Cmd::Mute, s, 0, ev.value }); break;
        case K::Press:
            if (ev.ramp > 0) slideTo(s, ev.finger, ev.pos >= 0 ? ev.pos : m_model.fingerSpot(s, ev.value), ev.ramp);
            else if (ev.pos >= 0) push({ Cmd::Press, s, ev.finger, ev.pos }); else push({ Cmd::PressFret, s, ev.finger, ev.value });
            break;
        case K::Lift:     push({ Cmd::Lift, s, ev.finger, ev.value }); break;
        case K::Tap:      if (ev.pos >= 0) push({ Cmd::Tap, s, ev.finger, ev.pos, ev.velocity }); else push({ Cmd::TapFret, s, ev.finger, ev.value, ev.velocity }); break;
        case K::Bar:      setBar(ev.value, ev.isDown, ev.ramp); break;
        case K::Trigger:  setTrigger(s, ev.value, ev.ramp); break;
        case K::Vibrato:  vibrato(s, ev.value, ev.rate); break;
        case K::BarWobble: barWobble(ev.value, ev.rate); break;
        case K::Sustain:  setSustain(ev.value != 0.f); break;
        case K::PianoOctave: m_knobs.pianoOct = std::clamp(ev.value, -2.f, 2.f); break;
        case K::PianoKey: pianoKey(s, ev.isDown, ev.velocity); break;
        case K::Pickup:   setPickup((int)std::lround(ev.value)); break;
        case K::SetCumulative: break;   // the model's pick always stops the old ringing first
    }
}

// ── Notes with a playing spec ────────────────────────────────────────────────
void GuitarStringEngine::playNote(const std::string& name, const guitar::NoteSpec& n) {
    using T = guitar::NoteSpec::Tech;
    if (n.update) {   // change a sounding note: bend / vibrato only
        int s = -1;
        { std::lock_guard<std::mutex> lk(m_noteMutex); auto it = m_notes.find(name); if (it != m_notes.end()) s = it->second.string; }
        if (s < 0) return;
        bendTo(s, n.bend, n.bendTime);
        vibrato(s, n.vibrato, n.vibRate);
        return;
    }
    const double hz = noteNameToFreq(name);
    const hfloyd::View v = view();
    auto open = [&](int s) { return s < v.stringCount && v.s[s].openHz > 0 ? (double)v.s[s].openHz : kOpenStd[std::clamp(s, 0, 5)]; };
    int s = n.string;
    if (s < 0) {   // the string a player would take: a fret within reach, free if possible, low on the neck
        std::lock_guard<std::mutex> lk(m_noteMutex);
        double best = 1e9;
        for (int k = 0; k < 6; ++k) {
            bool busy = false;
            for (auto& kv : m_notes) if (kv.second.string == k) busy = true;
            double score;
            if (n.fret >= 0 && hz > 0) score = std::fabs(12.0 * std::log2(hz / open(k)) - n.fret) * 10;
            else if (hz > 0) { const double f = 12.0 * std::log2(hz / open(k)); score = f < -0.05 ? 400 - f : f > 22 ? 30 + f : f; }
            else score = k;
            score += busy ? 100 : 0;
            if (score < best) { best = score; s = k; }
        }
    }
    if (s < 0 || s >= std::max(6, v.stringCount)) return;
    float fret = n.fret, mm = n.mm;
    if (mm < 0 && fret < 0 && hz > 0) fret = (float)std::max(0.0, 12.0 * std::log2(hz / open(s)));
    if (mm < 0) mm = fret <= 0.02f ? 0.f : -1.f;   // -1: by fret number
    auto putFinger = [&](float fr, float place) {
        if (place == 0.f || (place < 0 && fr <= 0.02f)) push({ Cmd::Lift, s, 0, 0.f });
        else if (place > 0) push({ Cmd::Press, s, 0, place });
        else push({ Cmd::PressFret, s, 0, std::min(fr, 23.9f) });
    };
    const bool sliding = n.slideFrom >= 0 && n.tech != T::None;
    if (sliding) putFinger(n.slideFrom, -1.f); else putFinger(fret, mm);
    push({ Cmd::BendTo, s, 0, n.preBend, 0.f });
    push({ Cmd::Vibrato, s, 0, 0.f, 5.5f });
    switch (n.tech) {
        case T::Pinch:  push({ Cmd::Pinch, s, n.harmonic, n.velocity, n.pickMm }); break;
        case T::Tap: case T::Hammer: {
            const float v2 = n.tech == T::Hammer ? n.velocity * 0.6f : n.velocity;
            if (mm > 0) push({ Cmd::Tap, s, 0, mm, v2 }); else push({ Cmd::TapFret, s, 0, std::max(0.5f, fret), v2 });
            break;
        }
        case T::None: break;
        default:        push({ Cmd::Pluck, s, 0, n.velocity, n.pickMm }); break;
    }
    if (sliding) {
        const float to = mm > 0 ? mm : m_model.fingerSpot(s, fret);
        push({ Cmd::SlideTo, s, 0, to, n.slideTime });
    }
    if (n.bend > 0 || n.preBend > 0) push({ Cmd::BendTo, s, 0, n.bend, n.bendTime });
    if (n.vibrato > 0) push({ Cmd::Vibrato, s, 0, n.vibrato, n.vibRate });
    std::lock_guard<std::mutex> lk(m_noteMutex);
    for (auto it = m_notes.begin(); it != m_notes.end();) it = it->second.string == s ? m_notes.erase(it) : std::next(it);   // the string can only sound one note
    m_notes[name] = NoteRec{ s, n };
}

void GuitarStringEngine::endNote(const std::string& name) {
    NoteRec r;
    {
        std::lock_guard<std::mutex> lk(m_noteMutex);
        auto it = m_notes.find(name);
        if (it == m_notes.end()) return;
        r = it->second; m_notes.erase(it);
    }
    using R = guitar::NoteSpec::Release;
    const int s = r.string;
    push({ Cmd::Vibrato, s, 0, 0.f, 5.5f });
    switch (r.spec.release) {
        case R::Ring: break;
        case R::Mute: push({ Cmd::Release, s, 0, 1.f }); break;
        case R::Lift: push({ Cmd::BendTo, s, 0, 0.f, 0.f }); push({ Cmd::Lift, s, 0, 0.35f }); break;
        case R::BendBack: push({ Cmd::BendTo, s, 0, 0.f, r.spec.bendTime }); push({ Cmd::Release, s, 0, 0.5f }); break;
        default: push({ Cmd::BendTo, s, 0, 0.f, 0.05f }); push({ Cmd::Release, s }); break;
    }
}

bool GuitarStringEngine::noteOn(const std::string& noteName, std::optional<double>) {
    guitar::NoteSpec n;
    const std::string name = guitar::parseNoteSpec(noteName, n);
    if (noteNameToFreq(name) <= 0.0 && n.string < 0) return false;
    playNote(name, n);
    return true;
}

void GuitarStringEngine::noteOff(const std::string& noteName) {
    guitar::NoteSpec n;
    endNote(guitar::parseNoteSpec(noteName, n));
}

bool GuitarStringEngine::noteOn(const std::string& noteName, std::optional<double> t, const std::any& extra) {
    if (auto* ev = std::any_cast<guitar::PlayEvent>(&extra)) { playEvent(*ev); return true; }
    if (auto* n = std::any_cast<guitar::NoteSpec>(&extra)) { guitar::NoteSpec dummy; playNote(guitar::parseNoteSpec(noteName, dummy), *n); return true; }
    return noteOn(noteName, t);
}

void GuitarStringEngine::noteOff(const std::string& noteName, const std::any& extra) {
    if (auto* ev = std::any_cast<guitar::PlayEvent>(&extra)) {
        guitar::PlayEvent e = *ev;
        e.isDown = false;
        if (e.kind == guitar::PlayEvent::Kind::Pluck || e.kind == guitar::PlayEvent::Kind::Bar || e.kind == guitar::PlayEvent::Kind::PianoKey) playEvent(e);
        return;
    }
    if (std::any_cast<guitar::NoteSpec>(&extra)) { guitar::NoteSpec n; endNote(guitar::parseNoteSpec(noteName, n)); return; }
    noteOff(noteName);
}

// ── Audio ────────────────────────────────────────────────────────────────────
void GuitarStringEngine::renderBuffer(float* output, size_t frameCount, long long) {
    // Never wait for a producer: if the queue is busy, its commands land next block.
    if (m_cmdMutex.try_lock()) { m_work.swap(m_pending); m_cmdMutex.unlock(); }
    for (const Cmd& c : m_work) { if (c.delay > 0) m_later.push_back(c); else apply(c); }
    m_work.clear();
    if (!m_later.empty()) {   // the ones that wait (strums): due this block?
        const float dt = (float)frameCount / (float)m_sampleRate;
        for (size_t k = 0; k < m_later.size();) {
            m_later[k].delay -= dt;
            if (m_later[k].delay <= dt * 0.5f) { apply(m_later[k]); m_later.erase(m_later.begin() + (long)k); } else ++k;
        }
    }

    hfloyd::Knobs& k = m_model.knobs;
    for (int i = 0; i < 4; ++i) { k.gain[i] = m_knobs.gain[i]; k.amp[i] = m_knobs.amp[i]; }
    k.volume = m_knobs.volume; k.tone = m_knobs.tone; k.susDrive = m_knobs.susDrive; k.susHarmonic = m_knobs.susHarm;
    k.sustain = m_knobs.sustain; k.cab = m_knobs.cab; k.pianoGain = m_knobs.pianoGain; k.pianoAmp = m_knobs.pianoAmp;
    k.pianoOct = (int)std::lround((float)m_knobs.pianoOct); k.pickMm = m_knobs.pickMm;
    m_model.setPickup(m_knobs.pickup);
    for (int i = 0; i < 6; ++i) { m_model.setTriggerRange(i, m_knobs.range[i]); m_model.setTriggerStrength(i, m_knobs.strength[i]); }

    size_t done = 0;
    while (done < frameCount) {
        const int n = (int)std::min(frameCount - done, m_mono.size());
        m_model.render(m_mono.data(), n);
        for (int i = 0; i < n; ++i) output[2 * (done + i)] = output[2 * (done + i) + 1] = m_mono[(size_t)i];
        done += (size_t)n;
    }
    if (m_viewMutex.try_lock()) { m_view = m_model.view(); m_viewMutex.unlock(); }
}

void GuitarStringEngine::shutdown() {
    std::lock_guard<std::mutex> lk(m_cmdMutex);
    m_pending.clear();
}

// ── Classic ImGui panel ──────────────────────────────────────────────────────
void GuitarStringPanel::onFrame(ImGuiIO&, int, int) {
    GuitarStringEngine* e = m_engine;
    ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - 180, 10));
    if (ImGui::Button("Channel Settings", ImVec2(160, 24))) e->toggleChannelUI();
    ImGui::TextColored(ImVec4(0.8f, 0.7f, 0.5f, 1.0f), "HEADLESS FLOYD GUITAR");
    ImGui::Separator();
    auto slider = [](const char* label, std::atomic<float>& a, float lo, float hi) { float v = a; if (ImGui::SliderFloat(label, &v, lo, hi, "%.2f")) a = v; };
    const char* pickups[] = { "Bridge H", "Single", "Sus", "Neck H" };
    int p = e->m_knobs.pickup;
    if (ImGui::Combo("Pickup", &p, pickups, 4)) e->m_knobs.pickup = p;
    slider("Gain", e->m_knobs.gain[p], 0.f, 1.f);
    slider("Amp", e->m_knobs.amp[p], 0.f, 1.f);
    slider("Sus drive", e->m_knobs.susDrive, 0.f, 1.f);
    slider("Sus harmonic", e->m_knobs.susHarm, 0.f, 1.f);
    bool sus = e->m_knobs.sustain; if (ImGui::Checkbox("Sustain", &sus)) e->m_knobs.sustain = sus;
    slider("Volume", e->m_knobs.volume, 0.f, 1.f);
    slider("Tone", e->m_knobs.tone, 0.f, 1.f);
    slider("Piano gain", e->m_knobs.pianoGain, 0.f, 1.f);
    slider("Piano amp", e->m_knobs.pianoAmp, 0.f, 1.f);
    const hfloyd::View v = e->view();
    ImGui::Separator();
    ImGui::Text("Bridge %+.2f deg   springs %.0f N", v.barDeg, v.springN);
    for (int s = v.stringCount - 1; s >= 0; --s)
        ImGui::Text("String %d  %7.2f Hz  %5.1f N  %s", s + 1, v.s[s].hz, v.s[s].tension, v.s[s].active ? "ringing" : "");
    ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "The raylib screen plays it in 3D.");
}

bool GuitarStringEngine::createScreen() {
    if (!m_panel) { m_panel = std::make_unique<GuitarStringPanel>(this); m_panel->start("Headless Floyd Guitar", 500, 600); }
    return true;
}
void GuitarStringEngine::destroyScreen() { if (m_panel) { m_panel->stop(); m_panel.reset(); } }
void GuitarStringEngine::drawCustomChannelUI() {
    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.6f, 1.0f), "Channel settings are not supported for GuitarStringEngine.");
}

// ── Raylib screen: lepp_fxui.exe "guitar" ───────────────────────────────────
bool GuitarStringEngine::createRaylibScreen() {
    using namespace fxpanel;
    KnobSet* K = &m_knobs;
    auto at = [](std::atomic<float>& a, const char* label, const char* group, float lo, float hi) {
        std::atomic<float>* p = &a;
        return knob(label, group, lo, hi, [p] { return p->load(); }, [p](float v) { p->store(v); });
    };
    std::vector<Row> rows = {
        knob("GAIN", "GUITAR", 0.f, 1.f, [K] { return K->gain[K->pickup].load(); }, [K](float v) { K->gain[K->pickup] = v; }),
        knob("AMP", "GUITAR", 0.f, 1.f, [K] { return K->amp[K->pickup].load(); }, [K](float v) { K->amp[K->pickup] = v; }),
        at(K->susDrive, "SUS DRIVE", "GUITAR", 0.f, 1.f),
        at(K->susHarm, "SUS HARM", "GUITAR", 0.f, 1.f),
        selector("PICKUP", "GUITAR", { "H", "S", "Sus", "H" }, [K] { return (float)K->pickup.load(); }, [K](float v) { K->pickup = (int)std::lround(v); }),
        toggle("SUSTAIN", "GUITAR", [K] { return K->sustain ? 1.f : 0.f; }, [K](float v) { K->sustain = v >= 0.5f; }),
        at(K->volume, "VOLUME", "OUTPUT", 0.f, 1.f),
        at(K->tone, "TONE", "OUTPUT", 0.f, 1.f),
        toggle("SPEAKER", "OUTPUT", [K] { return K->cab ? 1.f : 0.f; }, [K](float v) { K->cab = v >= 0.5f; }),
        at(K->pickMm, "PICK SPOT", "OUTPUT", 20.f, 160.f),
        at(K->pianoGain, "P GAIN", "PIANO", 0.f, 1.f),
        at(K->pianoAmp, "P AMP", "PIANO", 0.f, 1.f),
        at(K->pianoOct, "OCTAVE", "PIANO", -2.f, 2.f),
    };
    static const char* names[6] = { "E", "A", "D", "G", "B", "e" };
    for (int i = 0; i < 6; ++i) rows.push_back(at(K->range[i], (std::string("REACH ") + names[i]).c_str(), "TRIGGERS", 0.3f, 1.5f));
    for (int i = 0; i < 6; ++i) rows.push_back(at(K->strength[i], (std::string("FORCE ") + names[i]).c_str(), "TRIGGERS", 0.6f, 4.f));
    return open(m_ui, this, "guitar", "LEPP Headless Floyd", std::move(rows),
        [this](fxui::Shared& sh) {
            const hfloyd::View v = view();
            fxui::GtrLive& g = sh.gtr;
            g.barDeg = v.barDeg; g.barInput = v.barInput; g.springMm = v.springMm; g.springN = v.springN; g.pullN = v.stringPullN;
            g.pickup = m_knobs.pickup; g.sustainOn = m_knobs.sustain || m_knobs.pickup == 2; g.pianoKeys = (int32_t)v.pianoKeys; g.pianoOct = v.pianoOct;
            g.count = std::min(v.stringCount, 12);
            sh.stringCount = std::min(g.count, fxui::kMaxStrings);
            for (int i = 0; i < g.count; ++i) {
                const hfloyd::StringView& s = v.s[i];
                fxui::GtrString& o = g.s[i];
                o.hz = s.hz; o.openHz = s.openHz; o.tension = s.tension; o.breakPct = s.breakPct; o.level = s.level;
                o.stopMm = s.stopMm; o.buzz = s.buzz; o.bendMm = s.bendMm; o.trigger = s.trigger; o.saddleMm = s.saddleMm; o.mute = s.mute;
                o.range = i < 6 ? m_knobs.range[i].load() : 0.f; o.strength = i < 6 ? m_knobs.strength[i].load() : 0.f;
                o.contact = s.contact; o.fret = s.fret; o.fretted = s.fretted; o.active = s.active; o.fingerCount = s.fingerCount;
                for (int k = 0; k < 4; ++k) o.fingers[k] = s.fingers[k];
                if (i < fxui::kMaxStrings) {
                    fxui::LiveString& l = sh.strings[i];
                    l.hz = s.hz; l.openHz = s.openHz; l.level = s.level; l.active = s.active; l.engaged = s.fingerCount > 0;
                }
            }
        },
        [this](const fxui::Cmd& c) {
            switch (c.kind) {
                case fxui::GtrPluck:    { guitar::PlayEvent ev; ev.string = c.a; ev.value = c.f; ev.velocity = 0.8f; playEvent(ev); break; }   // by pitch (old screens, demos)
                case fxui::GtrRelease:  push({ Cmd::Release, c.a }); break;
                case fxui::GtrRetune:   { guitar::PlayEvent ev; ev.kind = guitar::PlayEvent::Kind::Retune; ev.string = c.a; ev.value = c.f; playEvent(ev); break; }
                case fxui::GtrPluckAt:  pluck(c.a, c.b / 1000.f, c.f); break;
                case fxui::GtrPinchAt:  pinchPluck(c.a, c.b / 1000.f, c.f); break;
                case fxui::GtrPress:    press(c.a, c.b, c.f); break;
                case fxui::GtrLift:     lift(c.a, c.b, c.f); break;
                case fxui::GtrLiftAll:  liftAll(c.a); break;
                case fxui::GtrTap:      tap(c.a, c.b, c.f, 0.85f); break;
                case fxui::GtrBend:     bendMm(c.a, c.f); break;
                case fxui::GtrMute:     mute(c.a, c.f); break;
                case fxui::GtrBar:      setBar(c.f, c.b != 0); break;
                case fxui::GtrTrigger:  setTrigger(c.a, c.f); break;
                case fxui::GtrPianoKey: pianoKey(c.a, c.b != 0, c.f); break;
                default: break;
            }
        });
}
