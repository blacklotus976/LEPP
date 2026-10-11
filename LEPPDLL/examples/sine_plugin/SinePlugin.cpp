// SinePlugin.cpp -- a complete third-party LEPP component DLL.
//
// Build it, then in LEPP Control pick "Browse DLL..." in the IMUSICENGINE or
// effect dropdown and point at lepp_example_sine.dll. Nothing in LEPP is
// rebuilt: the DLL describes itself through lepp_plugin.h's C exports and
// hands back ordinary IMusicEngine / ISoundEffect objects.
#include "lepp_plugin.h"
#include "IMusicEngine.h"
#include "ISoundEffect.h"
#include "IGame.h"
#include "IGraphicsInfo.h"
#include "imgui.h"

#include <array>
#include <atomic>
#include <cmath>
#include <string>
#include <algorithm>

namespace {

// "note_C#4" / "C#4" -> MIDI number, -1 if not a note name.
int noteNameToMidi(const std::string& raw) {
    std::string s = raw.rfind("note_", 0) == 0 ? raw.substr(5) : raw;
    if (s.empty()) return -1;
    static const int pc[] = {9, 11, 0, 2, 4, 5, 7};      // A B C D E F G
    char c = (char)std::toupper((unsigned char)s[0]);
    if (c < 'A' || c > 'G') return -1;
    int note = pc[c - 'A'];
    size_t i = 1;
    if (i < s.size() && s[i] == '#') { ++note; ++i; }
    else if (i < s.size() && s[i] == 'b') { --note; ++i; }
    if (i >= s.size()) return -1;
    try { return (std::stoi(s.substr(i)) + 1) * 12 + note; } catch (...) { return -1; }
}

std::string midiName(int midi) {
    static const char* n[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    return std::string(n[midi % 12]) + std::to_string(midi / 12 - 1);
}

// 16-voice sine synth with a short linear attack/release.
class SineEngine : public IMusicEngine {
public:
    bool init(const std::map<std::string, std::string>& params) override {
        if (auto it = params.find("sample_rate"); it != params.end()) {
            try { m_rate = std::stod(it->second); } catch (...) {}
        }
        return true;
    }
    bool noteOn(const std::string& name, std::optional<double>) override {
        int midi = noteNameToMidi(name);
        if (midi < 0) return false;                         // "not for me" -- rejected cleanly
        Voice& v = m_voices[m_next++ % m_voices.size()];
        v = Voice{};
        v.midi = midi;
        v.inc = 2.0 * 3.14159265358979 * 440.0 * std::pow(2.0, (midi - 69) / 12.0) / m_rate;
        v.target = 0.15;
        return true;
    }
    void noteOff(const std::string& name) override {
        int midi = noteNameToMidi(name);
        for (auto& v : m_voices) if (v.midi == midi) v.target = 0.0;
    }

    // Raw path (lepp_note_on / lepp_note_on_copy): this engine documents its
    // payload as SineRawNote. Any engine may define its own payload.
    struct SineRawNote { int midi; };
    bool isRawAware() const override { return true; }
    bool noteOnRaw(const void* p) override {
        if (!p) return false;
        const int midi = static_cast<const SineRawNote*>(p)->midi;
        if (midi < 0 || midi > 127) return false;
        return noteOn("note_" + midiName(midi), std::nullopt);
    }
    void noteOffRaw(const void* p) override {
        if (p) noteOff("note_" + midiName(static_cast<const SineRawNote*>(p)->midi));
    }
    void renderBuffer(float* out, size_t frames, long long) override {
        const double step = 1.0 / (0.005 * m_rate);         // 5 ms ramps
        for (size_t i = 0; i < frames; ++i) {
            double s = 0.0;
            for (auto& v : m_voices) {
                if (v.midi < 0) continue;
                v.amp += (v.target > v.amp) ? std::min(step, v.target - v.amp) : -std::min(step, v.amp - v.target);
                s += v.amp * std::sin(v.phase);
                v.phase += v.inc;
                if (v.phase > 6.283185307179586) v.phase -= 6.283185307179586;
                if (v.target == 0.0 && v.amp <= 0.0) v.midi = -1;
            }
            out[2 * i] = out[2 * i + 1] = (float)(s * m_volume);
        }
    }
    void shutdown() override {}

    int getChannelCount() const override { return 1; }
    std::string getChannelName(int) const override { return "Sine"; }
    void setChannelPreset(int, int) override {}
    int getChannelPreset(int) const override { return 0; }
    void setChannelVolume(int, float v) override { m_volume = v; }
    float getChannelVolume(int) const override { return m_volume; }
    void setChannelMute(int, bool m) override { m_volume = m ? 0.0f : 1.0f; }
    bool getChannelMute(int) const override { return m_volume == 0.0f; }

private:
    struct Voice { int midi = -1; double phase = 0, inc = 0, amp = 0, target = 0; };
    std::array<Voice, 16> m_voices{};
    size_t m_next = 0;
    double m_rate = 44100.0;
    float m_volume = 1.0f;
};

// Simple tremolo: an effect is just process() on the interleaved stereo block.
class TremoloEffect : public ISoundEffect {
public:
    bool init(const std::map<std::string, std::string>&, int sampleRate) override {
        m_inc = 2.0 * 3.14159265358979 * 5.0 / sampleRate;  // 5 Hz
        return true;
    }
    bool init(const std::map<std::string, std::string>& p) override { return init(p, 44100); }
    void process(float* buf, size_t frames) override {
        for (size_t i = 0; i < frames; ++i) {
            float g = (float)(0.75 + 0.25 * std::sin(m_phase));
            buf[2 * i] *= g; buf[2 * i + 1] *= g;
            m_phase += m_inc;
            if (m_phase > 6.283185307179586) m_phase -= 6.283185307179586;
        }
    }
    const char* name() const override { return "Example Tremolo"; }
private:
    double m_phase = 0, m_inc = 0;
};

// A game: rules + (optionally) a screen, playing through the full pipeline.
// This one has no screen -- every host frame it steps an arpeggio through the
// note sink the host wired up, exactly like a player pressing keys.
class ArpeggiatorGame : public IGame {
public:
    bool init(const std::map<std::string, std::string>&) override { return true; }
    void shutdown() override { stopNote(); }
    const char* name() const override { return "Example Arpeggiator"; }
    void setNoteSink(NoteSink sink) override { m_sink = std::move(sink); }
    void setActiveEngine(IMusicEngine* e) override { m_engine = e; }
    void setGraphicsInfo(IGraphicsInfo* g) override { m_graphics = g; }
    void tick() override {
        if (!m_sink || !m_engine) return;
        if (++m_frame % 6 != 1) return;                  // a new note every 6 frames
        stopNote();
        static const char* notes[] = {"note_C4", "note_E4", "note_G4", "note_C5"};
        m_current = notes[m_step++ % 4];
        m_shown.store(m_step, std::memory_order_relaxed);
        m_sink(m_current, true, 0.8f, 0);
    }

protected:
    // The simplest screen: draw into the default window the host provides
    // (runs on that window's own thread -- only read atomics here).
    void drawCustomUI() override {
        static const char* names[] = {"C4", "E4", "G4", "C5"};
        unsigned step = m_shown.load(std::memory_order_relaxed);
        ImGui::Text("Example Arpeggiator (from a component DLL)");
        ImGui::Separator();
        ImGui::Text("Playing through the pipeline: C4 - E4 - G4 - C5");
        for (unsigned i = 0; i < 4; ++i) {
            if (i) ImGui::SameLine();
            bool on = step && (step - 1) % 4 == i;
            ImGui::TextColored(on ? ImVec4(1.0f, 0.8f, 0.3f, 1.0f) : ImVec4(0.4f, 0.4f, 0.4f, 1.0f), "[%s]", names[i]);
        }
        ImGui::Text("Notes played: %u", step);
    }
public:
private:
    void stopNote() { if (m_sink && !m_current.empty()) m_sink(m_current, false, 0.0f, 0); m_current.clear(); }
    NoteSink m_sink;
    IMusicEngine* m_engine = nullptr;
    IGraphicsInfo* m_graphics = nullptr;
    std::string m_current;
    unsigned m_frame = 0, m_step = 0;
    std::atomic<unsigned> m_shown{0};
};

// A GraphicsInfo implementation: runs on its own thread, turns each tapped
// record into whatever a visualizer wants to read -- here, a block peak.
class PeakMeterInfo : public IGraphicsInfo {
protected:
    void onRecord(const TapRecord& r) override {
        if (r.n4 == 0) return;                           // note events carry no audio
        float peak = 0.0f;
        for (uint32_t i = 0; i < r.n4 && i < 128; ++i) peak = std::max(peak, std::fabs(r.buf[i]));
        publish({&peak, sizeof(peak)});
    }
};

} // namespace

LEPP_PLUGIN_EXPORTS(
    LEPP_MUSIC_ENGINE("Example Sine", SineEngine),
    LEPP_SOUND_EFFECT("Example Tremolo", TremoloEffect),
    LEPP_GAME("Example Arpeggiator", ArpeggiatorGame),
    LEPP_GRAPHICS_INFO("Example Peak Meter", PeakMeterInfo))
