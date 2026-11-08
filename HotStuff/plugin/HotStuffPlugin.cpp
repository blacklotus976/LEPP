#include <memory>
// HotStuffPlugin.cpp -- HotStuff as a LEPP component DLL (lepp_plugin.h ABI).
//
// In LEPP Control: effect -> "Browse DLL..." -> hotstuff.dll. The effect is
// "HotStuff Mouth". Its screen shows the mouth; the pedal is a key (any USB
// footswitch / page-turner that sends a key works) or the on-screen button.
//
// Audio thread: process() -> hotstuff::Engine (no locks, no allocation).
// UI thread   : edits copies of the settings / event library and hands them
//               over through the engine's lock-free setters.
#include "lepp_plugin.h"
#include "ISoundEffect.h"
#include "ImGuiPanel.h"
#include "imgui.h"

#include "hotstuff/Engine.h"
#include "hotstuff/Phonemes.h"
#include "hotstuff/Script.h"
#include "MouthView.h"
#include "Mouth3D.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace hotstuff;

namespace {

std::string moduleDir() {
    HMODULE h = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&moduleDir), &h);
    char buf[MAX_PATH] = {};
    GetModuleFileNameA(h, buf, MAX_PATH);
    std::string p(buf);
    size_t s = p.find_last_of("\\/");
    return s == std::string::npos ? "." : p.substr(0, s);
}

struct KeyChoice { const char* name; int vk; };
const KeyChoice kKeys[] = {
    {"(none)", 0}, {"F1", VK_F1}, {"F2", VK_F2}, {"F3", VK_F3}, {"F4", VK_F4}, {"F5", VK_F5}, {"F6", VK_F6},
    {"F7", VK_F7}, {"F8", VK_F8}, {"F9", VK_F9}, {"F10", VK_F10}, {"F11", VK_F11}, {"F12", VK_F12},
    {"Page Down", VK_NEXT}, {"Page Up", VK_PRIOR}, {"Right arrow", VK_RIGHT}, {"Left arrow", VK_LEFT},
    {"Space", VK_SPACE}, {"Enter", VK_RETURN}, {"Pause", VK_PAUSE}, {"Scroll Lock", VK_SCROLL}, {"B", 'B'}};
int keyIndexByName(const std::string& n) {
    for (int i = 0; i < (int)(sizeof(kKeys) / sizeof(kKeys[0])); ++i) if (n == kKeys[i].name) return i;
    return -1;
}

const ImVec4 kPink(1.0f, 0.42f, 0.55f, 1.0f), kDim(0.6f, 0.58f, 0.66f, 1.0f), kGood(0.45f, 0.95f, 0.6f, 1.0f), kWarn(1.0f, 0.8f, 0.3f, 1.0f);

} // namespace

class HotStuffEffect;

class HotStuffPanel : public ImGuiPanel {
public:
    explicit HotStuffPanel(HotStuffEffect* e) : m_e(e) {}
protected:
    void onFrame(ImGuiIO& io, int w, int h) override;
    void onClose() override;
    int swapInterval() const override { return 0; }     // the mouth runs as fast as it can draw
private:
    HotStuffEffect* m_e;
};

class HotStuffEffect : public ISoundEffect {
public:
    HotStuffEffect() { m_mono.resize(8192); }
    ~HotStuffEffect() override { destroyScreen(); }

    bool init(const std::map<std::string, std::string>& params, int sampleRate) override {
        m_sampleRate = sampleRate > 0 ? sampleRate : 48000;
        auto get = [&](const char* k) -> std::string { auto it = params.find(k); return it == params.end() ? "" : it->second; };
        Settings s = m_engine.settings();
        if (get("mode") == "A") s.mode = Mode::A_Mouth;
        if (get("mode") == "B") s.mode = Mode::B_FullTract;
        if (!get("wet").empty()) try { s.wet = std::stof(get("wet")); } catch (...) {}
        if (!get("auto_pedal_s").empty()) try { s.autoPedalSec = std::stof(get("auto_pedal_s")); } catch (...) {}
        if (!get("larynx").empty()) try { s.larynx = std::clamp(std::stof(get("larynx")), -1.f, 1.f); } catch (...) {}
        if (!get("metal").empty())  try { s.metal  = std::clamp(std::stof(get("metal")), 0.f, 1.f); } catch (...) {}
        if (!get("cheek_puff").empty()) try { s.cheekPuff = std::clamp(std::stof(get("cheek_puff")), 0.f, 1.f); } catch (...) {}
        if (!get("whistle").empty()) try { s.whistle = std::clamp(std::stof(get("whistle")), 0.f, 1.f); } catch (...) {}
        if (!get("follow_note").empty()) try { s.formantTune = std::clamp(std::stof(get("follow_note")), 0.f, 1.f); } catch (...) {}
        if (!get("sibilance").empty()) try { s.sibilance = std::clamp(std::stof(get("sibilance")), 0.f, 1.f); } catch (...) {}
        if (!get("liveliness").empty()) try { s.liveliness = std::clamp(std::stof(get("liveliness")), 0.f, 1.f); } catch (...) {}
        if (!get("contact").empty()) try { s.contact = std::clamp(std::stof(get("contact")), 0.f, 1.f); } catch (...) {}
        if (!get("airflow").empty()) try { s.airflow = std::clamp(std::stof(get("airflow")), 0.f, 1.f); } catch (...) {}
        if (!get("pressure").empty()) try { s.pressureDrive = std::clamp(std::stof(get("pressure")), 0.f, 1.f); } catch (...) {}
        m_demo = get("demo_poses") == "1";              // showroom: cycle the mouth through its range
        if (m_demo) s.livePose = true;
        s.noiseGain = 0.f; s.guitarIsAir = true;   // the effect only shapes the input
        // Whose mouth: every profile in hotstuff_assets/voices (tools/voicefit.cpp makes them).
        scanVoices();
        std::string wanted = get("voice"); if (wanted.empty()) wanted = "mean_w";
        m_voiceIdx = -1;
        for (size_t i = 0; i < m_voices.size(); ++i) if (m_voices[i].first == wanted) m_voiceIdx = (int)i;
        if (m_voiceIdx < 0 && !m_voices.empty()) m_voiceIdx = 0;
        applyVoice(s);
        m_ui = s;
        m_engine.setSettings(s);
        m_engine.prepare(m_sampleRate);
        std::string key = get("pedal_key");
        int ki = keyIndexByName(key.empty() ? "F9" : key);
        m_keyIndex = ki < 0 ? 9 : ki;
        m_vk.store(kKeys[m_keyIndex].vk);
        std::string ev = get("events_file");
        if (ev.empty()) ev = moduleDir() + "\\hotstuff_events\\sing.hot";
        std::snprintf(m_path, sizeof m_path, "%s", ev.c_str());
        m_3d.setAssetPath(moduleDir() + "\\hotstuff_assets\\mouth.hsb");
        loadFile();
        return true;
    }
    bool init(const std::map<std::string, std::string>& params) override {
        int sr = 48000;
        if (auto it = params.find("sample_rate"); it != params.end()) try { sr = std::stoi(it->second); } catch (...) {}
        return init(params, sr);
    }

    void process(float* buf, size_t frames) override {
        if (m_demo) {
            m_demoSamples += frames;
            int step = (int)(m_demoSamples / (size_t)(m_sampleRate * 1.1));
            if (step != m_demoStep) {
                m_demoStep = step;
                static const char* seqA[] = {"AA", "IY", "UW", "F", "EH", "OW", "M", "*out", "*wiggle", "*updown", "*grin"};
                static const char* seqB[] = {"*gums", "AA", "*protrude", "*round+prot", "UW", "OW", "*wiggleL", "*wiggle", "*out", "*spread", "*grin"};
                const char* k = (std::getenv("HOTSTUFF_DEMO_B") ? seqB : seqA)[step % 11];
                Pose p = poseFor(phonemeIndex("AH"), false);
                if (k[0] != '*') p = poseFor(phonemeIndex(k), false);
                else if (!std::strcmp(k, "*out")) { p[TIP_OUT] = 1.f; p[JAW] = 0.45f; p[LIP_ROUND] = 0.f; p[LIP_PROTRUDE] = 0.f; }
                else if (!std::strcmp(k, "*rest")) { p = Pose{}; p[JAW] = 0.1f; }
                else if (!std::strcmp(k, "*round")) { p = Pose{}; p[JAW] = 0.1f; p[LIP_ROUND] = 1.f; }
                else if (!std::strcmp(k, "*protrude")) { p = Pose{}; p[JAW] = 0.1f; p[LIP_PROTRUDE] = 1.f; }
                else if (!std::strcmp(k, "*round+prot")) { p = Pose{}; p[JAW] = 0.25f; p[LIP_ROUND] = 1.f; p[LIP_PROTRUDE] = 1.f; }
                else if (!std::strcmp(k, "*wiggleL")) { p[TIP_OUT] = 0.8f; p[TIP_LAT] = -1.f; p[JAW] = 0.4f; p[LIP_ROUND] = 0.f; p[LIP_PROTRUDE] = 0.f; }
                else if (!std::strcmp(k, "*spread")) { p = Pose{}; p[JAW] = 0.15f; p[LIP_SPREAD] = 1.f; }
                else if (!std::strcmp(k, "*gums")) { p = Pose{}; p[JAW] = 0.35f; p[LIP_SPREAD] = 1.f; p[LIP_UPPER] = 1.f; p[LIP_LOWER] = -1.f; }
                else if (!std::strcmp(k, "*wiggle")) { p[TIP_OUT] = 0.8f; p[TIP_LAT] = 1.f; p[JAW] = 0.4f; p[LIP_ROUND] = 0.f; p[LIP_PROTRUDE] = 0.f; }
                else if (!std::strcmp(k, "*updown")) { p[TIP_OUT] = 0.8f; p[TIP_UP] = 1.f; }
                else { p[LIP_SPREAD] = 1.f; p[LIP_UPPER] = 0.8f; p[LIP_LOWER] = -0.6f; p[JAW] = 0.25f; }
                m_engine.setLivePose(p);
            }
        }
        // Pedal key (global: works while you look at anything else).
        if (int vk = m_vk.load()) {
            bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
            if (down && !m_keyDown) m_engine.pedal();
            m_keyDown = down;
        }
        size_t done = 0;
        while (done < frames) {
            size_t n = std::min(frames - done, m_mono.size());
            float* b = buf + 2 * done;
            for (size_t i = 0; i < n; ++i) m_mono[i] = 0.5f * (b[2 * i] + b[2 * i + 1]);
            m_engine.process(m_mono.data(), m_mono.data(), n);
            for (size_t i = 0; i < n; ++i) b[2 * i] = b[2 * i + 1] = m_mono[i];
            done += n;
        }
    }
    void reset() override { m_engine.reset(); }
    const char* name() const override { return "HotStuff Mouth"; }

    bool createScreen() override {
        if (m_panel && m_panel->isAlive()) return true;
        m_panel = std::make_unique<HotStuffPanel>(this);
        m_panel->start("HotStuff - the mouth", 1320, 860);
        return true;
    }
    void destroyScreen() override {
        if (m_panel) { m_panel->stop(); m_panel.reset(); }
    }
    void panelClosed() { onScreenClosed(); }

    void drawUI(int w, int h);

private:
    void pushLibrary() {
        auto lib = std::make_shared<const EventLibrary>(m_lib);
        m_retired.push_back(m_engine.library());          // freed here, on the UI thread
        m_engine.setLibrary(lib);
        m_retired.erase(std::remove_if(m_retired.begin(), m_retired.end(),
                                       [](const std::shared_ptr<const EventLibrary>& p) { return !p || p.use_count() <= 1; }),
                        m_retired.end());
    }
    void loadFile() {
        EventLibrary lib = loadLibrary(m_path);
        m_fileMsg = lib.errors.empty() ? ("loaded " + std::to_string(lib.events.size()) + " events")
                                       : (lib.errors[0] + (lib.errors.size() > 1 ? " (+" + std::to_string(lib.errors.size() - 1) + " more)" : ""));
        if (!lib.events.empty() || m_lib.events.empty()) { m_lib = std::move(lib); m_lib.errors.clear(); }
        if (m_lib.events.empty()) m_lib.events.push_back(makeSayEvent("footi", "fooooooti", 1800));
        pushLibrary();
        m_engine.selectEvent(0);
        m_edit = 0; loadEditor();
    }
    void saveFile() {
        std::ofstream f(m_path, std::ios::binary);
        if (!f) { m_fileMsg = std::string("cannot write ") + m_path; return; }
        f << "# HotStuff events (saved from the plugin)\n\n" << serializeLibrary(m_lib);
        m_fileMsg = "saved " + std::to_string(m_lib.events.size()) + " events";
    }
    void loadEditor() {
        if (m_edit < 0 || m_edit >= (int)m_lib.events.size()) return;
        const Event& e = m_lib.events[m_edit];
        std::snprintf(m_nameBuf, sizeof m_nameBuf, "%s", e.name.c_str());
        std::string src = e.sourceText;
        if (src.rfind("say ", 0) == 0) { m_useSay = true; src = src.substr(4); }
        else if (src.rfind("phonemes ", 0) == 0) { m_useSay = false; src = src.substr(9); }
        std::snprintf(m_textBuf, sizeof m_textBuf, "%s", src.c_str());
        m_durMs = e.durationMs;
        m_clockPlaying = e.clockWhilePlaying;
        m_loop = e.loop;
    }
    Event editorEvent(const Event* base) const {
        Event e = base ? *base : Event{};
        e.name = m_nameBuf;
        e.durationMs = m_durMs;
        e.clockWhilePlaying = m_clockPlaying;
        e.loop = m_loop;
        std::string t = m_textBuf;
        if (!t.empty()) {
            e.sourceText = (m_useSay ? "say " : "phonemes ") + t;
            layout(e, m_useSay ? spellToPhonemes(t) : parsePhonemeList(t));
        } else e.segments.clear();
        return e;
    }

    void uiPerform();
    void uiEvents();
    void uiVoice();
    void uiFreePlay();
    void uiSettings();
    void pushSettings() { m_engine.setSettings(m_ui); }
    std::vector<std::pair<std::string, std::shared_ptr<const VoiceProfile>>> m_voices;
    int m_voiceIdx = -1;
    void scanVoices() {
        m_voices.clear();
        const std::string dir = moduleDir() + "\\hotstuff_assets\\voices\\";
        WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA((dir + "*.voice").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            std::string name = fd.cFileName; name = name.substr(0, name.size() - 6);
            if (auto v = loadVoiceProfile(dir + fd.cFileName)) m_voices.push_back({name, v});
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    // Throat on with a voice: the physical throat, this person's anatomy and vowel shapes.
    // Throat off: the talk box and its own shapes.
    void applyVoice(Settings& s) {
        const bool on = s.mode == Mode::B_FullTract && m_voiceIdx >= 0 && m_voiceIdx < (int)m_voices.size();
        s.glottis = on;
        useVoice(s, on ? m_voices[(size_t)m_voiceIdx].second : nullptr);
        if (on) { s.character = 1.f; s.topHz = 12000.f; s.sing = 0.f; s.wet = 1.f; }
    }

    Engine m_engine;
    bool m_demo = false; size_t m_demoSamples = 0; int m_demoStep = -1;
    int m_sampleRate = 48000;
    std::vector<float> m_mono;
    std::atomic<int> m_vk{VK_F9};
    bool m_keyDown = false;
    int m_keyIndex = 9;

    // UI-thread state
    std::unique_ptr<HotStuffPanel> m_panel;
    Settings m_ui;
    EventLibrary m_lib;
    std::vector<std::shared_ptr<const EventLibrary>> m_retired;
    char m_path[512] = {};
    std::string m_fileMsg;
    int m_edit = 0;
    char m_nameBuf[64] = {};
    char m_textBuf[512] = {};
    bool m_useSay = true, m_clockPlaying = true, m_loop = false;
    float m_durMs = 1500;
    Pose m_live{};
    bool m_liveInit = false;
    Geometry m_geo;
    hotstuff_ui::Mouth3D m_3d;
    bool m_use3D = true;
    MouthShape m_shape;
    float m_time = 0;
};

void HotStuffPanel::onFrame(ImGuiIO&, int w, int h) { m_e->drawUI(w, h); }
void HotStuffPanel::onClose() { m_e->panelClosed(); }

// ─────────────────────────────────────────────────────────────────────────────
void HotStuffEffect::drawUI(int w, int h) {
    m_time += ImGui::GetIO().DeltaTime;
    const EngineView v = m_engine.view();
    m_geo.compute(v.pose, m_ui.body, 40, m_shape);

    const float leftW = std::max(420.f, w * 0.52f);
    ImGui::BeginChild("left", ImVec2(leftW, 0), false);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float avail = ImGui::GetContentRegionAvail().x;
        float frontH = std::max(200.f, ImGui::GetContentRegionAvail().y - 30.f);   // the mouth fills the panel
        unsigned tex = m_use3D ? m_3d.render((int)avail, (int)frontH, m_shape, v.pose, m_time) : 0;
        if (tex) {
            dl->AddImage((ImTextureID)(intptr_t)tex, p, ImVec2(p.x + avail, p.y + frontH), ImVec2(0, 1), ImVec2(1, 0));
        } else {
            hotstuff_ui::drawFrontMouth(dl, p, ImVec2(avail, frontH), m_shape, v.pose, m_time);
        }
        // Status over the picture.
        const auto& tab = phonemeTable();
        char status[160];
        std::snprintf(status, sizeof status, "%s   %s      %.0f fps  (shape %.0f/s)", stateName(v.state), v.phoneme >= 0 ? tab[v.phoneme].sym : "", m_3d.drawFps(), m_3d.motionHz());
        dl->AddRectFilled(p, ImVec2(p.x + avail, p.y + 26), IM_COL32(20, 10, 18, 150));
        dl->AddText(ImVec2(p.x + 8, p.y + 5), IM_COL32(255, 230, 240, 255), status);
        ImGui::InvisibleButton("##mouth", ImVec2(avail, frontH));
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            ImVec2 d = ImGui::GetIO().MouseDelta; m_3d.orbit(-d.x * 0.008f, d.y * 0.006f);
        }
        if (ImGui::IsItemHovered()) {
            if (ImGui::GetIO().MouseWheel != 0) m_3d.zoom(ImGui::GetIO().MouseWheel * 0.08f);
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) m_3d.resetView();
        }
        dl->AddText(ImVec2(p.x + avail - 250, p.y + frontH - 18), IM_COL32(255, 220, 230, 140), "drag: rotate   wheel: zoom   dbl-click: reset");
        // Meters only (the side view and area graph are gone: the mouth is the view).
        ImGui::TextColored(kDim, "in %5.1f dB", v.inputDb); ImGui::SameLine();
        ImGui::ProgressBar(std::clamp((v.inputDb + 70.f) / 70.f, 0.f, 1.f), ImVec2(avail * 0.35f, 8), ""); ImGui::SameLine();
        ImGui::TextColored(kDim, "out %5.1f dB", v.outputDb); ImGui::SameLine();
        ImGui::ProgressBar(std::clamp((v.outputDb + 70.f) / 70.f, 0.f, 1.f), ImVec2(-1, 8), "");
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("right", ImVec2(0, 0), false);
    if (ImGui::BeginTabBar("tabs")) {
        if (ImGui::BeginTabItem("Perform")) { uiPerform(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Events")) { uiEvents(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Voice")) { uiVoice(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Free play")) { uiFreePlay(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Settings")) { uiSettings(); ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
}

void HotStuffEffect::uiPerform() {
    const EngineView v = m_engine.view();
    const int sel = m_engine.selectedEvent();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.08f, 0.2f, 1.f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.9f, 0.15f, 0.3f, 1.f));
    if (ImGui::Button("START  (the mouth speaks the selected sound)", ImVec2(-1, 64))) m_engine.pedal();
    ImGui::PopStyleColor(2);
    ImGui::TextColored(kDim, "or press %s (global key, any footswitch that sends it)", kKeys[m_keyIndex].name);

    ImVec4 col = v.state == PedalState::Running ? kGood : v.state == PedalState::Idle ? kDim : kWarn;
    ImGui::TextColored(col, "%s", stateName(v.state));
    if (v.eventIndex >= 0 && v.eventIndex < (int)m_lib.events.size()) {
        ImGui::Text("speaking: %s", m_lib.events[v.eventIndex].name.c_str());
        ImGui::ProgressBar(v.eventDurationMs > 0 ? v.eventTimeMs / v.eventDurationMs : 0.f, ImVec2(-1, 0));
    }
    ImGui::Separator();
    ImGui::Text("Selected sound (click to choose):");
    if (ImGui::BeginListBox("##events", ImVec2(-1, 260))) {
        for (int i = 0; i < (int)m_lib.events.size(); ++i) {
            const Event& e = m_lib.events[i];
            char label[160];
            std::snprintf(label, sizeof label, "%2d  %-18s %5.0f ms  %s", i + 1, e.name.c_str(), e.durationMs, e.sourceText.c_str());
            if (ImGui::Selectable(label, i == sel)) m_engine.selectEvent(i);
        }
        ImGui::EndListBox();
    }
    if (ImGui::Button("< Prev")) m_engine.selectEvent(std::max(0, sel - 1));
    ImGui::SameLine();
    if (ImGui::Button("Next >")) m_engine.selectEvent(std::min((int)m_lib.events.size() - 1, sel + 1));
    ImGui::SameLine();
    if (ImGui::Button("PANIC (dry now)")) m_engine.panic();
    ImGui::Separator();
    int mode = m_ui.mode == Mode::A_Mouth ? 0 : 1;
    // THROAT on/off: OFF = the sound enters at the back of the mouth (a talk
    // box: the mouth alone shapes it). ON = the sound is what the vocal folds
    // make; it travels up the throat before the mouth, so it gets the throat's
    // shaping too (a singing voice).
    const bool throat = mode == 1;
    ImGui::PushStyleColor(ImGuiCol_Button, throat ? ImVec4(0.55f, 0.20f, 0.35f, 1.f) : ImVec4(0.22f, 0.22f, 0.28f, 1.f));
    if (ImGui::Button(throat ? "THROAT: ON" : "THROAT: OFF", ImVec2(150, 26))) {
        m_ui.mode = throat ? Mode::A_Mouth : Mode::B_FullTract;
        applyVoice(m_ui);
        pushSettings();
    }
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::TextDisabled(throat ? "the note is the vocal folds' buzz, shaped by throat + mouth"
                               : "the note enters at the back of the mouth (talk box)");
    if (m_ui.mode == Mode::B_FullTract && !m_voices.empty()) {
        ImGui::SetNextItemWidth(220);
        if (ImGui::BeginCombo("voice", m_voiceIdx >= 0 ? m_voices[(size_t)m_voiceIdx].first.c_str() : "(built-in)")) {
            for (int i = 0; i < (int)m_voices.size(); ++i)
                if (ImGui::Selectable(m_voices[(size_t)i].first.c_str(), i == m_voiceIdx)) { m_voiceIdx = i; applyVoice(m_ui); pushSettings(); }
            ImGui::EndCombo();
        }
        ImGui::SetNextItemWidth(220);
        if (ImGui::SliderFloat("mic distance (cm)", &m_ui.micCm, 3.f, 100.f, "%.0f")) pushSettings();
        if (ImGui::TreeNode("the folds")) {
            bool ch = false;
            ch |= ImGui::SliderFloat("rest opening", &m_ui.foldRest, 0.f, 0.1f, "%.3f cm2");
            ch |= ImGui::SliderFloat("swing", &m_ui.foldSwing, 0.03f, 0.3f, "%.2f cm2");
            ch |= ImGui::SliderFloat("softness of contact", &m_ui.foldSoft, 0.0005f, 0.02f, "%.4f", ImGuiSliderFlags_Logarithmic);
            ch |= ImGui::SliderFloat("gap (breathy)", &m_ui.foldChink, 0.f, 0.05f, "%.3f cm2");
            ch |= ImGui::SliderFloat("air noise", &m_ui.wordBreath, 0.f, 0.05f, "%.3f");
            ch |= ImGui::SliderFloat("lowest note (lower: octave up)", &m_ui.foldLowHz, 0.f, 300.f, "%.0f Hz");
            if (ch) pushSettings();
            ImGui::TreePop();
        }
    }
    if (ImGui::SliderFloat("mouth / guitar", &m_ui.wet, 0.f, 1.f, "%.2f mouth")) pushSettings();
    if (ImGui::SliderFloat("guitar <-> voice tilt", &m_ui.character, 0.f, 1.f, "%.2f")) pushSettings();
    if (ImGui::Checkbox("after each line, select the next (skit mode)", &m_ui.autoNext)) pushSettings();
}

void HotStuffEffect::uiEvents() {
    ImGui::TextColored(kDim, "File");
    ImGui::SetNextItemWidth(-140);
    ImGui::InputText("##path", m_path, sizeof m_path);
    ImGui::SameLine(); if (ImGui::Button("Load")) loadFile();
    ImGui::SameLine(); if (ImGui::Button("Save")) saveFile();
    if (!m_fileMsg.empty()) ImGui::TextColored(kDim, "%s", m_fileMsg.c_str());
    ImGui::Separator();

    if (ImGui::BeginListBox("##edlist", ImVec2(-1, 150))) {
        for (int i = 0; i < (int)m_lib.events.size(); ++i)
            if (ImGui::Selectable(m_lib.events[i].name.c_str(), i == m_edit)) { m_edit = i; loadEditor(); }
        ImGui::EndListBox();
    }
    ImGui::InputText("name", m_nameBuf, sizeof m_nameBuf);
    int kind = m_useSay ? 0 : 1;
    if (ImGui::RadioButton("say (letters)", &kind, 0)) m_useSay = true;
    ImGui::SameLine();
    if (ImGui::RadioButton("phonemes (F:1 UW:6 ...)", &kind, 1)) m_useSay = false;
    ImGui::InputText("text", m_textBuf, sizeof m_textBuf);
    ImGui::SliderFloat("duration", &m_durMs, 100.f, 8000.f, "%.0f ms", ImGuiSliderFlags_Logarithmic);
    ImGui::Checkbox("clock only while I play", &m_clockPlaying);
    ImGui::SameLine(); ImGui::Checkbox("loop", &m_loop);

    // Preview: the parts and their share of the time.
    std::string t = m_textBuf;
    auto w = m_useSay ? spellToPhonemes(t) : parsePhonemeList(t);
    float total = 0; for (auto& p : w) total += p.weight;
    ImGui::TextColored(kPink, "%s", describe(w).c_str());
    if (total > 0) {
        const auto& tab = phonemeTable();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float W = ImGui::GetContentRegionAvail().x, x = p.x;
        for (size_t i = 0; i < w.size(); ++i) {
            float ww = W * w[i].weight / total;
            ImU32 c = tab[w[i].phoneme].kind == PKind::Vowel ? IM_COL32(200, 30, 70, 255) : IM_COL32(90, 70, 120, 255);
            dl->AddRectFilled(ImVec2(x, p.y), ImVec2(x + ww - 1, p.y + 26), c);
            char lbl[48]; std::snprintf(lbl, sizeof lbl, "%s %.0f", tab[w[i].phoneme].sym, m_durMs * w[i].weight / total);
            dl->PushClipRect(ImVec2(x, p.y), ImVec2(x + ww - 1, p.y + 26), true);
            dl->AddText(ImVec2(x + 3, p.y + 6), IM_COL32(255, 255, 255, 255), lbl);
            dl->PopClipRect();
            x += ww;
        }
        ImGui::Dummy(ImVec2(W, 30));
    }
    if (ImGui::Button("Update selected")) {
        if (m_edit >= 0 && m_edit < (int)m_lib.events.size()) { m_lib.events[m_edit] = editorEvent(&m_lib.events[m_edit]); pushLibrary(); }
    }
    ImGui::SameLine();
    if (ImGui::Button("Add as new")) {
        m_lib.events.push_back(editorEvent(nullptr));
        m_edit = (int)m_lib.events.size() - 1;
        pushLibrary();
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete") && m_lib.events.size() > 1 && m_edit >= 0 && m_edit < (int)m_lib.events.size()) {
        m_lib.events.erase(m_lib.events.begin() + m_edit);
        m_edit = std::min(m_edit, (int)m_lib.events.size() - 1);
        pushLibrary(); loadEditor();
    }
    ImGui::SameLine();
    if (ImGui::Button("Fire it")) { m_engine.selectEvent(m_edit); m_engine.pedal(); }
    ImGui::Separator();
    ImGui::TextColored(kDim, "Letters: a run of N letters = N time units. a=ah e=eh i=ee o=oh u=oo, oo=oo, ee=ee.");
    ImGui::TextColored(kDim, "sh ch th ph ng ck qu, ',' = pause, [AE:3] = explicit phoneme. Free-play events");
    ImGui::TextColored(kDim, "(pose / key / lfo lines) are written in the .hot file -- see band_intro.hot.");
}

void HotStuffEffect::uiVoice() {
    ImGui::TextColored(kDim, "Who is speaking -- the same gestures land on any body.");
    bool ch = false;
    Body& b = m_ui.body;
    ch |= ImGui::SliderFloat("tract length (cm)", &b.lengthCm, 10.f, 19.f, "%.1f");
    ImGui::TextColored(kDim, "   female ~14.5, male ~17, child ~11 (all formants scale with 1/L)");
    ch |= ImGui::SliderFloat("mouth width", &b.mouthWidth, 0.6f, 1.5f);
    ch |= ImGui::SliderFloat("lip width", &b.lipWidth, 0.6f, 1.5f);
    ch |= ImGui::SliderFloat("tongue size", &b.tongueSize, 0.8f, 1.2f);
    ch |= ImGui::SliderFloat("jaw range", &b.jawRange, 0.5f, 1.5f);
    ch |= ImGui::SliderFloat("palate height", &b.palateHeight, 0.7f, 1.4f);
    ch |= ImGui::SliderFloat("teeth gap", &b.teethGap, 0.f, 1.f);
    ch |= ImGui::SliderFloat("throat share", &b.pharynxFraction, 0.45f, 0.70f, "%.2f (pharynx / whole tract)");
    ImGui::TextColored(kDim, "   female ~0.55, male ~0.60: the throat is what grows in men");
    ImGui::Separator();
    ImGui::TextColored(kDim, "Neck and throat");
    ch |= ImGui::SliderFloat("larynx height", &m_ui.larynx, -1.f, 1.f, m_ui.larynx < -0.05f ? "%.2f (lowered: darker)" : m_ui.larynx > 0.05f ? "%.2f (raised: brighter)" : "%.2f (rest)");
    ch |= ImGui::SliderFloat("metal throat", &m_ui.metal, 0.f, 1.f, m_ui.metal > 0.f ? "%.2f (growl: false folds + narrowed throat)" : "off");
    ch |= ImGui::SliderFloat("contact (tongue slap)", &m_ui.contact, 0.f, 1.f, "%.2f");
    ch |= ImGui::SliderFloat("breath (airflow)", &m_ui.airflow, 0.f, 1.f, m_ui.airflow > 0.f ? "%.2f (narrow shapes damp)" : "none: the guitar alone");
    ch |= ImGui::SliderFloat("pressure (compress at the gap)", &m_ui.pressureDrive, 0.f, 1.f, "%.2f");
    ImGui::Separator();
    ImGui::TextColored(kDim, "Mouth as an instrument");
    ch |= ImGui::SliderFloat("cheek puff", &m_ui.cheekPuff, 0.f, 1.f, m_ui.cheekPuff > 0.f ? "%.2f (bigger hollow: lower, fuller)" : "off");
    ch |= ImGui::SliderFloat("whistle (breath)", &m_ui.whistle, 0.f, 1.f, m_ui.whistle > 0.f ? "%.2f (pitch = mouth shape)" : "off");
    ch |= ImGui::SliderFloat("follow the note", &m_ui.formantTune, 0.f, 1.f, m_ui.formantTune > 0.f ? "%.2f (high: open + teeth, low: round)" : "off");
    ch |= ImGui::SliderFloat("liveliness", &m_ui.liveliness, 0.f, 1.f, m_ui.liveliness > 0.f ? "%.2f (mouth breathes)" : "frozen");
    ch |= ImGui::SliderFloat("sibilance (S, SH, F)", &m_ui.sibilance, 0.f, 1.f, "%.2f (hiss made of your playing)");
    if (ImGui::Button("Scream preset")) { m_ui.larynx = 0.7f; m_ui.metal = 0.85f; ch = true; }
    ImGui::SameLine(); if (ImGui::Button("Throat rest")) { m_ui.larynx = 0.f; m_ui.metal = 0.f; ch = true; }
    if (ImGui::Button("Female")) { b = Body{}; ch = true; }
    ImGui::SameLine(); if (ImGui::Button("Male")) { b = Body{}; b.lengthCm = 17.0f; b.mouthWidth = 1.1f; b.pharynxFraction = 0.60f; ch = true; }
    ImGui::SameLine(); if (ImGui::Button("Child")) { b = Body{}; b.lengthCm = 11.5f; b.mouthWidth = 0.85f; b.pharynxFraction = 0.52f; ch = true; }
    ImGui::SameLine(); if (ImGui::Button("Giant")) { b = Body{}; b.lengthCm = 19.0f; b.mouthWidth = 1.4f; b.jawRange = 1.3f; ch = true; }
    if (ch) pushSettings();
}

void HotStuffEffect::uiFreePlay() {
    if (!m_liveInit) { m_live = m_engine.view().pose; m_liveInit = true; }
    if (ImGui::Checkbox("LIVE: the mouth follows these sliders (always on)", &m_ui.livePose)) pushSettings();
    ImGui::TextColored(kDim, "Find a shape, then copy it into an event as  pose name=value ...");
    bool ch = false;
    for (int a = 0; a < ART_COUNT; ++a) ch |= ImGui::SliderFloat(artName(a), &m_live[a], artMin(a), artMax(a), "%.2f");
    if (ch) m_engine.setLivePose(m_live);
    ImGui::Text("Shapes:");
    const char* quick[] = {"IY", "EH", "AA", "OW", "UW", "M", "F", "S"};
    for (int i = 0; i < 8; ++i) {
        if (i) ImGui::SameLine();
        if (ImGui::Button(quick[i])) { m_live = poseFor(phonemeIndex(quick[i]), m_ui.mode == Mode::A_Mouth); m_engine.setLivePose(m_live); }
    }
    if (ImGui::Button("Tongue out")) { m_live[TIP_OUT] = 1.f; m_live[JAW] = 0.5f; m_live[LIP_LOWER] = -0.4f; m_engine.setLivePose(m_live); }
    ImGui::SameLine();
    if (ImGui::Button("Grin (teeth)")) { m_live[LIP_SPREAD] = 1.f; m_live[LIP_UPPER] = 0.8f; m_live[LIP_LOWER] = -0.6f; m_engine.setLivePose(m_live); }
    ImGui::SameLine();
    if (ImGui::Button("Copy as 'pose' line")) {
        std::string s = "pose";
        char buf[48];
        for (int a = 0; a < ART_COUNT; ++a) if (std::fabs(m_live[a]) > 1e-3f) { std::snprintf(buf, sizeof buf, " %s=%.2f", artName(a), m_live[a]); s += buf; }
        ImGui::SetClipboardText(s.c_str());
    }
}

void HotStuffEffect::uiSettings() {
    bool ch = false;
    ImGui::TextColored(kDim, "Pedal");
    if (ImGui::BeginCombo("pedal key", kKeys[m_keyIndex].name)) {
        for (int i = 0; i < (int)(sizeof(kKeys) / sizeof(kKeys[0])); ++i)
            if (ImGui::Selectable(kKeys[i].name, i == m_keyIndex)) { m_keyIndex = i; m_vk.store(kKeys[i].vk); }
        ImGui::EndCombo();
    }
    int rt = (int)m_ui.retrigger;
    const char* rts[] = {"restart the line", "fire the next line", "stop (back to guitar)"};
    if (ImGui::Combo("pedal while speaking", &rt, rts, 3)) { m_ui.retrigger = (Retrigger)rt; ch = true; }
    ch |= ImGui::SliderFloat("start level (dB)", &m_ui.triggerDb, -70.f, -10.f, "%.0f");
    ch |= ImGui::SliderFloat("silence level (dB)", &m_ui.releaseDb, -80.f, -20.f, "%.0f");
    ch |= ImGui::SliderFloat("silence ends line after", &m_ui.holdMs, 50.f, 3000.f, "%.0f ms");
    ch |= ImGui::SliderFloat("speed", &m_ui.speed, 0.25f, 3.f, "%.2fx");
    ch |= ImGui::SliderFloat("timed pedal", &m_ui.autoPedalSec, 0.f, 10.f, m_ui.autoPedalSec > 0 ? "every %.1f s" : "off");
    ImGui::Separator();
    ImGui::TextColored(kDim, "Sound");
    ch |= ImGui::SliderFloat("guitar <-> voice", &m_ui.character, 0.f, 1.f, m_ui.character < 0.5f ? "%.2f (guitar with vowels)" : "%.2f (more human)");
    ImGui::Checkbox("3D mouth", &m_use3D);
    ch |= ImGui::SliderFloat("guitar tone into the throat", &m_ui.brightness, -1.f, 1.f, "%.2f (- glottal, + bright)");
    ImGui::TextColored(kDim, "No sound of its own: the effect only shapes your input (no hiss, no synth).");
    ch |= ImGui::SliderFloat("mouth makeup gain", &m_ui.makeupDb, -12.f, 48.f, "%.1f dB");
    ch |= ImGui::SliderFloat("output", &m_ui.outputGainDb, -24.f, 12.f, "%.1f dB");
    if (ch) pushSettings();
}

LEPP_PLUGIN_EXPORTS(
    LEPP_SOUND_EFFECT("HotStuff Mouth", HotStuffEffect))
