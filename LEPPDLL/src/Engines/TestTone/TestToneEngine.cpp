// TestToneEngine.cpp -- see TestToneEngine.h
#include "TestToneEngine.h"
#include "imgui.h"
#include <algorithm>
#include <cctype>
#include <cmath>

bool TestToneEngine::init(const std::map<std::string, std::string>& params) {
    if (auto it = params.find("sample_rate"); it != params.end()) {
        try { m_rate = std::max(8000, std::stoi(it->second)); } catch (...) {}
    }
    if (auto it = params.find("frequency"); it != params.end()) {
        try { m_freq.store(std::clamp(std::stof(it->second), 20.f, 20000.f)); } catch (...) {}
    }
    m_hz = m_freq.load();
    return true;
}

double TestToneEngine::noteToHz(const std::string& raw) {
    std::string n = raw;
    if (n.rfind("note_", 0) == 0) n = n.substr(5);
    if (n.empty()) return 0.0;
    static const int base[7] = {9, 11, 0, 2, 4, 5, 7};   // A B C D E F G
    const char L = (char)std::toupper((unsigned char)n[0]);
    if (L < 'A' || L > 'G') return 0.0;
    int semi = base[L - 'A'];
    size_t i = 1;
    while (i < n.size() && (n[i] == '#' || n[i] == 'b')) { semi += n[i] == '#' ? 1 : -1; ++i; }
    if (i >= n.size()) return 0.0;
    int oct = 0;
    try { oct = std::stoi(n.substr(i)); } catch (...) { return 0.0; }
    const int midi = (oct + 1) * 12 + semi;
    return 440.0 * std::pow(2.0, (midi - 69) / 12.0);
}

bool TestToneEngine::noteOn(const std::string& noteName, std::optional<double>) {
    const double hz = noteToHz(noteName);
    if (hz <= 0.0) return false;
    m_heldNote = noteName;
    m_noteHz.store((float)hz);
    return true;
}

void TestToneEngine::noteOff(const std::string& noteName) {
    if (noteName == m_heldNote) { m_heldNote.clear(); m_noteHz.store(0.f); }
}

void TestToneEngine::renderBuffer(float* out, size_t frames, long long) {
    const float held = m_noteHz.load();
    const bool on = m_play.load() || held > 0.f;
    const float target = on ? std::clamp(m_level.load(), 0.f, 1.f) : 0.f;
    const float tHz = held > 0.f ? held : m_freq.load();
    const int wave = m_wave.load();
    const float gk = 1.f - std::exp(-1.f / (0.005f * m_rate));   // 5 ms level ramp: no clicks
    const float fk = 1.f - std::exp(-1.f / (0.010f * m_rate));   // 10 ms glide on frequency changes
    auto blep = [](double t, double dt) {                      // polyBLEP: removes the step's aliasing
        if (t < dt) { t /= dt; return t + t - t * t - 1.0; }
        if (t > 1.0 - dt) { t = (t - 1.0) / dt; return t * t + t + t + 1.0; }
        return 0.0;
    };
    for (size_t i = 0; i < frames; ++i) {
        m_gain += (target - m_gain) * gk;
        m_hz += (tHz - m_hz) * fk;
        const double dt = std::min(0.49, (double)m_hz / m_rate);
        double s;
        if (wave == Sine) s = std::sin(2.0 * 3.14159265358979 * m_phase);
        else if (wave == Square) {
            s = m_phase < 0.5 ? 1.0 : -1.0;
            s += blep(m_phase, dt);
            s -= blep(std::fmod(m_phase + 0.5, 1.0), dt);
        } else {
            s = 2.0 * m_phase - 1.0;
            s -= blep(m_phase, dt);
        }
        m_phase += dt; if (m_phase >= 1.0) m_phase -= 1.0;
        const float v = (float)s * m_gain;
        out[2 * i] = v; out[2 * i + 1] = v;
    }
}

void TestToneEngine::drawCustomUI() {
    ImGui::TextUnformatted("TEST TONE -- a steady input for testing effects");
    ImGui::Separator();
    const bool playing = m_play.load();
    ImGui::PushStyleColor(ImGuiCol_Button, playing ? ImVec4(0.65f, 0.15f, 0.15f, 1.f) : ImVec4(0.15f, 0.5f, 0.2f, 1.f));
    if (ImGui::Button(playing ? "STOP" : "PLAY", ImVec2(160, 44))) m_play.store(!playing);
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::TextUnformatted(playing ? "playing" : "stopped (keys still play their own note)");

    float f = m_freq.load();
    ImGui::SetNextItemWidth(160);
    if (ImGui::InputFloat("Hz##typed", &f, 1.f, 10.f, "%.2f")) m_freq.store(std::clamp(f, 20.f, 20000.f));
    f = m_freq.load();
    ImGui::SetNextItemWidth(420);
    if (ImGui::SliderFloat("##freqslider", &f, 20.f, 4000.f, "%.1f Hz", ImGuiSliderFlags_Logarithmic)) m_freq.store(f);
    for (float p : {82.41f, 110.f, 220.f, 440.f, 880.f}) {
        char lbl[32]; std::snprintf(lbl, sizeof lbl, "%g Hz", p);
        if (ImGui::Button(lbl)) m_freq.store(p);
        ImGui::SameLine();
    }
    ImGui::NewLine();

    int w = m_wave.load();
    ImGui::TextUnformatted("Waveform");
    ImGui::RadioButton("Saw (all harmonics -- best for hearing a filter)", &w, Saw);
    ImGui::RadioButton("Square (odd harmonics)", &w, Square);
    ImGui::RadioButton("Sine (one harmonic)", &w, Sine);
    m_wave.store(w);

    float lv = m_level.load();
    ImGui::SetNextItemWidth(420);
    if (ImGui::SliderFloat("Level", &lv, 0.f, 1.f, "%.2f")) m_level.store(lv);
}


// ─── Raylib screen: lepp_fxui.exe "panel" ────────────────────────────────────
bool TestToneEngine::createRaylibScreen() {
    using namespace fxpanel;
    std::vector<Row> rows = {
        toggle("PLAY", "TONE", [this] { return m_play.load() ? 1.f : 0.f; }, [this](float v) { m_play.store(v > 0.5f); }),
        knob("FREQ Hz", "TONE", 20.f, 4000.f, [this] { return m_freq.load(); }, [this](float v) { m_freq.store(v); }),
        selector("WAVE", "TONE", { "Saw", "Square", "Sine" }, [this] { return (float)m_wave.load(); }, [this](float v) { m_wave.store((int)std::lround(v)); }),
        knob("LEVEL", "TONE", 0.f, 1.f, [this] { return m_level.load(); }, [this](float v) { m_level.store(v); }),
    };
    for (float p : { 82.41f, 110.f, 220.f, 440.f, 880.f }) {
        char lbl[16]; std::snprintf(lbl, sizeof lbl, "%g Hz", p);
        rows.push_back(button(lbl, "PITCH", [this, p] { m_freq.store(p); }));
    }
    return open(m_ui, this, "panel", "LEPP Test Tone", std::move(rows));
}
