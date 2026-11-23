#include "EqEffect.h"
#include "FxPresets.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>

namespace {
float getF(const std::map<std::string, std::string>& p, const std::string& k, float d) {
    auto it = p.find(k);
    if (it == p.end()) return d;
    try { return std::stof(it->second); } catch (...) { return d; }
}
std::string bandKey(int i) { return "band" + std::to_string(i); }

// |H(e^jw)| of one biquad, in dB.
double biquadDb(const Biquad& q, double w) {
    const std::complex<double> z1 = std::polar(1.0, -w), z2 = z1 * z1;
    const std::complex<double> num = q.b0 + q.b1 * z1 + q.b2 * z2;
    const std::complex<double> den = 1.0 + q.a1 * z1 + q.a2 * z2;
    return 20.0 * std::log10(std::max(1e-12, std::abs(num / den)));
}
} // namespace

bool EqEffect::init(const std::map<std::string, std::string>& p, int sampleRate) {
    m_sr = std::max(8000.0, (double)getF(p, "sample_rate", (float)sampleRate));
    { auto fz = p.find("frozen"); m_frozen.store(fz != p.end() && fz->second == "1"); }
    for (int i = 0; i < kBands; ++i) m_gainDb[i] = std::clamp(getF(p, bandKey(i), 0.f), -15.f, 15.f);
    m_q     = std::clamp(getF(p, "q", 1.41f), 0.3f, 6.f);
    m_hpHz  = std::clamp(getF(p, "low_cut_hz", 0.f), 0.f, 400.f);
    m_lpHz  = std::clamp(getF(p, "high_cut_hz", 0.f), 0.f, 20000.f);
    m_outDb = std::clamp(getF(p, "output_db", 0.f), -24.f, 12.f);
    m_on    = getF(p, "on", 1.f) >= 0.5f ? 1.f : 0.f;
    m_humSel  = std::clamp(std::round(getF(p, "hum_hz", 0.f) >= 59.f ? 2.f : getF(p, "hum_hz", 0.f) >= 49.f ? 1.f : getF(p, "hum_hz", 0.f)), 0.f, 2.f);   // 0/1/2 or 50/60
    m_humHarm = std::clamp(std::round(getF(p, "hum_harmonics", 6.f)), 1.f, (float)kMaxHum);
    m_meterDecay = (float)std::pow(0.999, 44100.0 / m_sr);
    m_dry.assign(16384 * 2, 0.f);
    m_onMix = m_on >= 0.5f ? 1.f : 0.f;
    rebuild();
    m_outSmooth.init(m_outGain, (float)(1.0 - std::pow(1.0 - 0.004, 44100.0 / m_sr)));
    reset();
    return true;
}

void EqEffect::rebuild() {
    const double nyq = m_sr * 0.5;
    for (int i = 0; i < kBands; ++i) {
        const bool on = m_gainDb[i] != 0.f && kFreqs[i] < nyq * 0.95;
        const bool was = (m_active >> i) & 1u;
        if (on) {
            const Biquad q = Biquad::peaking(m_sr, kFreqs[i], m_gainDb[i], m_q);
            // copy coefficients only: the running state survives a knob move (no click)
            for (Biquad* b : { &m_bandL[i], &m_bandR[i] }) {
                if (!was) b->reset();
                b->b0 = q.b0; b->b1 = q.b1; b->b2 = q.b2; b->a1 = q.a1; b->a2 = q.a2;
            }
            m_active |= (1u << i);
        } else {
            m_active &= ~(1u << i);
        }
    }
    auto setCoefs = [](Biquad& dst, const Biquad& src) {
        dst.b0 = src.b0; dst.b1 = src.b1; dst.b2 = src.b2; dst.a1 = src.a1; dst.a2 = src.a2;
    };
    // A cut that switches ON starts from a cleared state (its old state is
    // from whenever it was last on -- a click otherwise).
    if (m_hpHz > 0.f && !m_hpWasOn) for (int i = 0; i < 2; ++i) { m_hpL[i].reset(); m_hpR[i].reset(); }
    if (m_lpHz > 0.f && !m_lpWasOn) { m_lpL.reset(); m_lpR.reset(); }
    m_hpWasOn = m_hpHz > 0.f; m_lpWasOn = m_lpHz > 0.f;
    if (m_hpHz > 0.f) {
        // 4th-order Butterworth (24 dB/oct) = two biquads with Q 0.541 / 1.307
        const Biquad a = Biquad::highpass(m_sr, m_hpHz, 0.5412), b = Biquad::highpass(m_sr, m_hpHz, 1.3066);
        setCoefs(m_hpL[0], a); setCoefs(m_hpR[0], a); setCoefs(m_hpL[1], b); setCoefs(m_hpR[1], b);
    }
    if (m_lpHz > 0.f) {
        const Biquad a = Biquad::lowpass(m_sr, std::min<double>(m_lpHz, nyq * 0.95), 0.7071);
        setCoefs(m_lpL, a); setCoefs(m_lpR, a);
    }
    // HUM: a very narrow notch at the mains frequency and each multiple of it
    // (50, 100, 150 ... Hz). ~3 Hz wide each: removes the hum, leaves the notes.
    {
        const double f0 = m_humSel >= 1.5f ? 60.0 : m_humSel >= 0.5f ? 50.0 : 0.0;
        int n = 0;
        if (f0 > 0.0)
            for (int k = 1; k <= (int)m_humHarm && k <= kMaxHum && k * f0 < nyq * 0.9; ++k) {
                const double fc = k * f0, w0 = 2.0 * AMPDSP_PI * fc / m_sr, cw = std::cos(w0), sw = std::sin(w0);
                const double alpha = sw / (2.0 * (fc / 3.0));   // Q = f / bandwidth, bandwidth 3 Hz
                const double a0 = 1.0 + alpha;
                Biquad q; q.b0 = 1.0 / a0; q.b1 = -2.0 * cw / a0; q.b2 = 1.0 / a0; q.a1 = -2.0 * cw / a0; q.a2 = (1.0 - alpha) / a0;
                if (k > m_notchWasN) { m_notchL[k - 1].reset(); m_notchR[k - 1].reset(); }   // a notch switching on starts clean
                setCoefs(m_notchL[k - 1], q); setCoefs(m_notchR[k - 1], q);
                n = k;
            }
        m_notchN = n; m_notchWasN = n;
    }
    m_outGain = std::pow(10.f, m_outDb / 20.f);
}

void EqEffect::reset() {
    for (auto& b : m_bandL) b.reset();
    for (auto& b : m_bandR) b.reset();
    for (int i = 0; i < 2; ++i) { m_hpL[i].reset(); m_hpR[i].reset(); }
    m_lpL.reset(); m_lpR.reset();
}

void EqEffect::process(float* buf, size_t n) {
    if (m_dirty.load(std::memory_order_acquire)) {
        std::unique_lock<std::mutex> lk(m_uiMutex, std::try_to_lock);
        if (lk.owns_lock()) { m_dirty.store(false, std::memory_order_relaxed); rebuild(); }
    }
    float pin = 0.f, pout = 0.f;
    const float target = m_on >= 0.5f ? 1.f : 0.f;
    if (!m_inFade && m_onMix != target && m_dry.size() >= 2 * n) {   // switching: the EQ'd and the dry sound crossfade, S-shaped
        std::copy(buf, buf + 2 * n, m_dry.begin());
        const float keep = m_on; m_on = 1.f; m_inFade = true;
        process(buf, n);                                 // the EQ'd version (state keeps running)
        m_on = keep; m_inFade = false;
        const float step = 1.f / (0.012f * (float)m_sr);
        for (size_t i = 0; i < n; ++i) {
            m_onMix = target > m_onMix ? std::min(target, m_onMix + step) : std::max(target, m_onMix - step);
            const float s = 0.5f - 0.5f * std::cos(3.14159265f * m_onMix);
            buf[2 * i]     = m_dry[2 * i]     + (buf[2 * i]     - m_dry[2 * i])     * s;
            buf[2 * i + 1] = m_dry[2 * i + 1] + (buf[2 * i + 1] - m_dry[2 * i + 1]) * s;
        }
        return;
    }
    if (!m_inFade) m_onMix = target;
    if (m_on < 0.5f) {
        for (size_t i = 0; i < 2 * n; ++i) pin = std::max(pin, std::fabs(buf[i]));
        pout = pin;
    } else {
        const uint32_t act = m_active;
        const bool hp = m_hpHz > 0.f, lp = m_lpHz > 0.f;
        for (size_t i = 0; i < n; ++i) {
            float L = buf[2 * i], R = buf[2 * i + 1];
            pin = std::max(pin, std::max(std::fabs(L), std::fabs(R)));
            if (hp) { L = m_hpL[1].process(m_hpL[0].process(L)); R = m_hpR[1].process(m_hpR[0].process(R)); }
            for (int h = 0; h < m_notchN; ++h) { L = m_notchL[h].process(L); R = m_notchR[h].process(R); }
            for (int b = 0; b < kBands; ++b)
                if (act & (1u << b)) { L = m_bandL[b].process(L); R = m_bandR[b].process(R); }
            if (lp) { L = m_lpL.process(L); R = m_lpR.process(R); }
            const float g = m_outSmooth.next(m_outGain);
            L *= g; R *= g;
            buf[2 * i] = L; buf[2 * i + 1] = R;
            pout = std::max(pout, std::max(std::fabs(L), std::fabs(R)));
        }
    }
    const float decay = std::pow(m_meterDecay, (float)n);
    m_meterIn  = std::max(pin,  m_meterIn  * decay);
    m_meterOut = std::max(pout, m_meterOut * decay);
}

float EqEffect::responseDb(double hz) const {
    if (m_on < 0.5f) return 0.f;
    const double w = 2.0 * AMPDSP_PI * hz / m_sr;
    if (hz >= m_sr * 0.5) return 0.f;
    double db = 20.0 * std::log10(std::max(1e-6f, std::pow(10.f, m_outDb / 20.f)));
    for (int i = 0; i < kBands; ++i)
        if (m_gainDb[i] != 0.f && kFreqs[i] < m_sr * 0.475)
            db += biquadDb(Biquad::peaking(m_sr, kFreqs[i], m_gainDb[i], m_q), w);
    if (m_hpHz > 0.f) db += biquadDb(Biquad::highpass(m_sr, m_hpHz, 0.5412), w) + biquadDb(Biquad::highpass(m_sr, m_hpHz, 1.3066), w);
    if (m_lpHz > 0.f) db += biquadDb(Biquad::lowpass(m_sr, std::min<double>(m_lpHz, m_sr * 0.475), 0.7071), w);
    for (int h = 0; h < m_notchN; ++h) db += biquadDb(m_notchL[h], w);
    return (float)db;
}

std::map<std::string, std::string> EqEffect::currentSettings() const {
    std::map<std::string, std::string> out;
    char b[32];
    for (int i = 0; i < kBands; ++i) { sprintf_s(b, "%.6g", m_gainDb[i]); out[bandKey(i)] = b; }
    sprintf_s(b, "%.6g", m_q);     out["q"] = b;
    sprintf_s(b, "%.6g", m_hpHz);  out["low_cut_hz"] = b;
    sprintf_s(b, "%.6g", m_lpHz);  out["high_cut_hz"] = b;
    sprintf_s(b, "%.6g", m_outDb); out["output_db"] = b;
    out["on"] = m_on >= 0.5f ? "1" : "0";
    out["hum_hz"] = m_humSel >= 1.5f ? "60" : m_humSel >= 0.5f ? "50" : "0";
    sprintf_s(b, "%.0f", m_humHarm); out["hum_harmonics"] = b;
    out["frozen"] = m_frozen.load() ? "1" : "0";
    return out;
}

void EqEffect::applySettings(const std::map<std::string, std::string>& p) {
    std::lock_guard<std::mutex> lk(m_uiMutex);
    auto f = [&](const std::string& k, float lo, float hi, float& v) { auto it = p.find(k); if (it != p.end()) try { v = std::clamp(std::stof(it->second), lo, hi); } catch (...) {} };
    for (int i = 0; i < kBands; ++i) f(bandKey(i), -15.f, 15.f, m_gainDb[(size_t)i]);
    f("q", 0.3f, 6.f, m_q); f("low_cut_hz", 0.f, 400.f, m_hpHz); f("high_cut_hz", 0.f, 20000.f, m_lpHz); f("output_db", -24.f, 12.f, m_outDb); f("on", 0.f, 1.f, m_on);
    { auto it = p.find("hum_hz"); if (it != p.end()) try { const float v = std::stof(it->second); m_humSel = v >= 59.f ? 2.f : v >= 49.f ? 1.f : std::clamp(std::round(v), 0.f, 2.f); } catch (...) {} }
    f("hum_harmonics", 1.f, (float)kMaxHum, m_humHarm);
    m_dirty.store(true, std::memory_order_release);
}

// ── Screen (lepp_fxui.exe "eq") ─────────────────────────────────────────────
// Param table order: 0..9 bands, 10 q, 11 low cut, 12 high cut, 13 output, 14 on.
void EqEffect::drawCustomUI() {
    drawCustomUIInner();
    std::string msg;   // the presets clicked above, done with the lock released
    if (!m_eqPendingLoad.empty()) { std::map<std::string, std::string> s; if (fxpresets::load("eq", m_eqPendingLoad, s, msg)) applySettings(s); m_presetStatus = msg; }
    if (!m_eqPendingDelete.empty()) { fxpresets::remove("eq", m_eqPendingDelete, msg); m_presetStatus = msg; }
    m_eqPendingLoad.clear(); m_eqPendingDelete.clear();
}
void EqEffect::drawCustomUIInner() {
    static const char* names[kBands] = { "31 Hz", "62 Hz", "125 Hz", "250 Hz", "500 Hz", "1 kHz", "2 kHz", "4 kHz", "8 kHz", "16 kHz" };
    bool changed = false;
    std::lock_guard<std::mutex> lk(m_uiMutex);
    for (int i = 0; i < kBands; ++i) changed |= ImGui::SliderFloat(names[i], &m_gainDb[i], -15.f, 15.f, "%+.1f dB");
    changed |= ImGui::SliderFloat("Width Q", &m_q, 0.3f, 6.f);
    changed |= ImGui::SliderFloat("Low cut (0 = off)", &m_hpHz, 0.f, 400.f, "%.0f Hz");
    changed |= ImGui::SliderFloat("High cut (0 = off)", &m_lpHz, 0.f, 20000.f, "%.0f Hz");
    changed |= ImGui::SliderFloat("Output", &m_outDb, -24.f, 12.f, "%+.1f dB");
    { int hs = (int)m_humSel; const char* hn[] = { "Off", "50 Hz (Europe)", "60 Hz (Americas)" };
      if (ImGui::Combo("Hum remover", &hs, hn, 3)) { m_humSel = (float)hs; changed = true; } }
    changed |= ImGui::SliderFloat("Hum harmonics", &m_humHarm, 1.f, (float)kMaxHum, "%.0f");
    bool on = m_on >= 0.5f;
    if (ImGui::Checkbox("On", &on)) { m_on = on ? 1.f : 0.f; changed = true; }
    if (changed) m_dirty.store(true, std::memory_order_release);
    // presets (the lock is held: applySettings takes it itself, so act after it is released)
    ImGui::Separator();
    static char name[48] = "";
    ImGui::SetNextItemWidth(200); ImGui::InputText("##eqpname", name, sizeof name); ImGui::SameLine();
    std::string msg; std::string loadName, delName;
    if (ImGui::Button("Store current settings")) { fxpresets::store("eq", name, currentSettings(), msg); m_presetStatus = msg; }
    for (const auto& n : fxpresets::names("eq")) {
        ImGui::PushID(n.c_str());
        ImGui::TextUnformatted(n.c_str()); ImGui::SameLine(240);
        if (ImGui::SmallButton("Load")) loadName = n;
        ImGui::SameLine();
        if (ImGui::SmallButton("Delete")) delName = n;
        ImGui::PopID();
    }
    if (!m_presetStatus.empty()) ImGui::TextDisabled("%s", m_presetStatus.c_str());
    m_eqPendingLoad = loadName; m_eqPendingDelete = delName;
}

bool EqEffect::createRaylibScreen() {
    if (m_ui.isOpen()) return true;
    static const char* bandLabels[kBands] = { "31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k" };
    FxUiHost::Callbacks cb;
    cb.describe = [this](fxui::Shared& s) {
        sprintf_s(s.title, "Lepp-Eq");
        int k = 0;
        for (int i = 0; i < kBands; ++i)
            FxUiHost::setParam(s.params[k++], bandKey(i).c_str(), bandLabels[i], "BANDS", -15.f, 15.f, m_gainDb[i]);
        FxUiHost::setParam(s.params[k++], "q", "WIDTH Q", "SHAPE", 0.3f, 6.f, m_q);
        FxUiHost::setParam(s.params[k++], "low_cut_hz", "LOW CUT", "SHAPE", 0.f, 400.f, m_hpHz);
        FxUiHost::setParam(s.params[k++], "high_cut_hz", "HIGH CUT", "SHAPE", 0.f, 20000.f, m_lpHz);
        FxUiHost::setParam(s.params[k++], "output_db", "OUTPUT", "SHAPE", -24.f, 12.f, m_outDb);
        FxUiHost::setParam(s.params[k++], "on", "ON", "SHAPE", 0.f, 1.f, m_on, fxui::Kind::Toggle);
        FxUiHost::setParam(s.params[k++], "hum_hz", "MAINS", "HUM", 0.f, 2.f, m_humSel, fxui::Kind::Selector, { "Off", "50 Hz", "60 Hz" });
        FxUiHost::setParam(s.params[k++], "hum_harmonics", "HARMONICS", "HUM", 1.f, (float)kMaxHum, m_humHarm);
        s.paramCount = k;
    };
    cb.tick = [this](fxui::Shared& s) {
        for (int i = 0; i < kBands; ++i) s.params[i].value = m_gainDb[i];
        s.params[10].value = m_q; s.params[11].value = m_hpHz; s.params[12].value = m_lpHz;
        s.params[13].value = m_outDb; s.params[14].value = m_on;
        s.params[15].value = m_humSel; s.params[16].value = m_humHarm;
        s.meterIn = m_meterIn; s.meterOut = m_meterOut; s.sampleRate = (float)m_sr;
        for (int i = 0; i < fxui::kCurvePoints; ++i) s.curveDb[i] = responseDb(fxui::curveHz(i));
        s.curveSeq = s.curveSeq + 1;
        char nm[48]; std::memcpy(nm, s.ampPresetName, sizeof nm); nm[47] = 0; m_presetName = nm;
        if (m_presetsDirty) {   // the stored presets, and what happened, to the screen
            m_presetsDirty = false;
            const auto names = fxpresets::names("eq");
            s.ampPresetCount = (int32_t)std::min<size_t>(names.size(), 40);
            for (int k = 0; k < s.ampPresetCount; ++k) strncpy_s(s.presetList[k], sizeof(s.presetList[k]), names[(size_t)k].c_str(), _TRUNCATE);
            strncpy_s(s.presetStatus, sizeof(s.presetStatus), m_presetStatus.c_str(), _TRUNCATE);
            strncpy_s(s.presetDir, sizeof(s.presetDir), fxpresets::dir("eq").c_str(), _TRUNCATE);
        }
    };
    cb.onCommand = [this](const fxui::Cmd& c) {
        const auto names = fxpresets::names("eq");
        std::string msg;
        const bool frozen = m_frozen.load();
        auto preset = [this] { auto s = currentSettings(); s.erase("frozen"); return s; };
        if (c.kind == fxui::AmpFreeze) { m_frozen.store(c.b != 0); msg = c.b ? "Frozen: the knobs are locked." : "Unfrozen."; }
        else if (c.kind == fxui::AmpPresetStore) fxpresets::store("eq", m_presetName, preset(), msg);
        else if (c.kind == fxui::AmpPresetExport) fxpresets::exportFile("eq", preset(), msg);
        else if (frozen && (c.kind == fxui::AmpPresetLoad || c.kind == fxui::AmpPresetImport)) msg = "Frozen: unfreeze first to load other settings.";
        else if (c.kind == fxui::AmpPresetImport) { std::map<std::string, std::string> s; if (fxpresets::importFile("eq", s, msg)) applySettings(s); }
        else if (c.kind == fxui::AmpPresetLoad && c.a >= 0 && c.a < (int)names.size()) { std::map<std::string, std::string> s; if (fxpresets::load("eq", names[(size_t)c.a], s, msg)) applySettings(s); }
        else if (c.kind == fxui::AmpPresetDelete && c.a >= 0 && c.a < (int)names.size()) fxpresets::remove("eq", names[(size_t)c.a], msg);
        else return;
        m_presetStatus = msg; m_presetsDirty = true;
    };
    cb.onChange = [this](int idx, float v) {
        if (m_frozen.load() && idx != 14) return;   // FREEZE: only ON still switches
        std::lock_guard<std::mutex> lk(m_uiMutex);
        if (idx < kBands) m_gainDb[idx] = std::clamp(v, -15.f, 15.f);
        else if (idx == 10) m_q = std::clamp(v, 0.3f, 6.f);
        else if (idx == 11) m_hpHz = std::clamp(v, 0.f, 400.f) < 20.f ? 0.f : std::clamp(v, 0.f, 400.f);
        else if (idx == 12) m_lpHz = std::clamp(v, 0.f, 20000.f) < 2000.f || v >= 19999.f ? 0.f : v;
        else if (idx == 13) m_outDb = std::clamp(v, -24.f, 12.f);
        else if (idx == 14) m_on = v >= 0.5f ? 1.f : 0.f;
        else if (idx == 15) m_humSel = std::clamp(std::round(v), 0.f, 2.f);
        else if (idx == 16) m_humHarm = std::clamp(std::round(v), 1.f, (float)kMaxHum);
        m_dirty.store(true, std::memory_order_release);
    };
    cb.onClosed = [this] { onScreenClosed(); };
    cb.onSwitch = [this] { requestGraphicsSwitch(); };
    return m_ui.open("eq", std::move(cb));
}
