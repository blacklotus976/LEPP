// WeedReaperUi.cpp -- the game window: setup screen, run screen, boards, effects.
// Runs on its own thread; talks to the host only through wr::Shared.
#include "UiKit.h"
#include "Shared.h"
#include "GameAudio.h"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <nlohmann/json.hpp>
#include <thread>
#include <atomic>
#include <cstdlib>
#include <memory>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>

using namespace wr;
using namespace wr::ui;

namespace {

std::atomic<bool> g_xClicked{false};
void onWindowClose(GLFWwindow*) { g_xClicked = true; }

constexpr const char* kPolyImpl = "Polyphonic notes (soundcard guitar)";

bool isWhite(int midi) { const int pc = ((midi % 12) + 12) % 12; return pc == 0 || pc == 2 || pc == 4 || pc == 5 || pc == 7 || pc == 9 || pc == 11; }

struct Floater { Vector2 p; std::string s; Color c; float age = 0, size = 28; };
struct Score { int bestBpm = 0; long long bestScore = 0; int bestStreak = 0; int plays = 0; };

class App {
public:
    explicit App(Shared& s) : sh_(s) {}
    void run();
    void session(bool& menusBuilt);

private:
    // ── model ──────────────────────────────────────────────────────────
    Shared& sh_;
    GameAudio audio_;
    GameLogic logic_;
    Settings set_;
    Particles fx_;
    HostStatus host_;
    Exercise preview_;
    std::vector<std::vector<FretPos>> fretPos_;          // guitar positions per step
    std::map<std::string, Score> scores_;
    std::string saveFile_;
    std::string graphicsOverride_;
    int sensitivity_ = 65, latencyMs_ = 60;
    bool audioOk_ = false;
    float shake_ = 0, flashGood_ = 0, flashBad_ = 0;
    double now_ = 0, startedAt_ = 0, lastSave_ = 0;
    long long lastScore_ = 0;
    uint64_t seenSuccess_ = 0, seenFail_ = 0;
    Phase lastPhase_ = Phase::Setup;
    std::vector<Floater> floaters_;
    bool shotPending_ = false; int shotFrames_ = 0;
    std::vector<MenuGroup> scaleMenu_, chordMenu_, progMenu_, rootMenu_, gfxMenu_;

    // ── helpers ────────────────────────────────────────────────────────
    void buildMenus();
    void rebuildPreview();
    void applyInstrument();
    void ensureEngine();
    void drawEngineAsk();
    void drawReaper(Vector2 base, float size);
    void drawBigReaper();
    void drawReaperHand();
    void reaperPlace(float& x, float& y, float& w, float& h, float& rot, Vector2& pivot) const;
    void loadAssets();
    Texture2D texReaper_{}, texHand_{};
    float handIn_ = 0.f; bool autoPending_ = false;
    bool askEngine_ = false, engineChecked_ = false, showScope_ = false;
    struct Ready { bool input = false, engine = false, gfx = false; std::string inputMsg, engineMsg, gfxMsg; bool ok() const { return input && engine && gfx; } };
    Ready readiness() const;
    void drawScope(Rectangle area);
    void startGame();
    void load();
    void save();
    std::string scoreKey() const;
    bool ownSynth() const { return set_.instrument == Instrument::Guitar || !host_.engineCanPlay; }
    void pumpHost();
    void handleActions();
    void sendRequest(UiRequest r) { std::lock_guard<std::mutex> lk(sh_.m); sh_.outbox.push_back(std::move(r)); }

    // ── drawing ────────────────────────────────────────────────────────
    void drawBackground();
    void bakeBackground();
    RenderTexture2D bgRT_{};
    void drawHeader(bool inGame);
    void screenSetup();
    void screenRun();
    void drawPiano(Rectangle area);
    void drawFretboard(Rectangle area);
    void drawStepStrip(Rectangle area);
    void drawBanner(Rectangle area);
    void drawBottomBar(Rectangle area);
    void drawHeardRow(Rectangle area);
    void drawFloaters();
    bool labeled(float x, float y, const char* s) { text(s, x, y, 14.f, pal::faint, true); return true; }
    bool stepper(const std::string& id, float x, float y, int& v, int lo, int hi, int step, const std::string& suffix = "");
    bool toggle(const std::string& id, Rectangle r, const std::string& label, bool& v);
    Vector2 keyCenter(int midi) const;
    Rectangle pianoArea_{}; int pianoLo_ = 48, pianoHi_ = 72;
    Rectangle fretArea_{};
    float fretX(int f) const;
    Vector2 fretPoint(const FretPos& p) const;
};

// ─────────────────────────────────────────────────────────────────────────
std::string App::scoreKey() const {
    return "M" + std::to_string((int)set_.mode) + "I" + std::to_string((int)set_.instrument) + "D" + std::to_string((int)set_.difficulty);
}

void App::load() {
    std::ifstream f(saveFile_);
    if (!f) return;
    try {
        nlohmann::json j; f >> j;
        if (j.contains("settings")) {
            const auto& s = j["settings"];
            set_.mode = (Mode)s.value("mode", 0); set_.instrument = (Instrument)s.value("instrument", 0);
            set_.difficulty = (Difficulty)s.value("difficulty", 0); set_.direction = (Direction)s.value("direction", 0);
            set_.root = s.value("root", 0); set_.scaleIndex = s.value("scale", 0); set_.chordIndex = s.value("chord", 0); set_.progIndex = s.value("prog", 0);
            set_.startBpm = s.value("startBpm", 60); set_.bpmStep = s.value("bpmStep", 5); set_.countdownSec = s.value("countdown", 5);
            set_.metronomeAudible = s.value("click", true); set_.randomKey = s.value("randomKey", false);
            sensitivity_ = s.value("sensitivity", 65); latencyMs_ = s.value("latencyMs", 60);
            graphicsOverride_ = s.value("gfx", std::string());
        }
        if (j.contains("scores"))
            for (auto it = j["scores"].begin(); it != j["scores"].end(); ++it) {
                Score sc; sc.bestBpm = it.value().value("bpm", 0); sc.bestScore = it.value().value("score", 0LL);
                sc.bestStreak = it.value().value("streak", 0); sc.plays = it.value().value("plays", 0);
                scores_[it.key()] = sc;
            }
    } catch (...) {}
    set_.scaleIndex = std::clamp(set_.scaleIndex, 0, (int)scales().size() - 1);
    set_.chordIndex = std::clamp(set_.chordIndex, 0, (int)chords().size() - 1);
    set_.progIndex  = std::clamp(set_.progIndex, 0, (int)progressions().size() - 1);
    set_.root = ((set_.root % 12) + 12) % 12;
}

void App::save() {
    if (saveFile_.empty()) return;
    nlohmann::json j;
    j["settings"] = { {"mode", (int)set_.mode}, {"instrument", (int)set_.instrument}, {"difficulty", (int)set_.difficulty},
        {"direction", (int)set_.direction}, {"root", set_.root}, {"scale", set_.scaleIndex}, {"chord", set_.chordIndex}, {"prog", set_.progIndex},
        {"startBpm", set_.startBpm}, {"bpmStep", set_.bpmStep}, {"countdown", set_.countdownSec}, {"click", set_.metronomeAudible},
        {"randomKey", set_.randomKey}, {"sensitivity", sensitivity_}, {"latencyMs", latencyMs_}, {"gfx", graphicsOverride_} };
    for (auto& [k, v] : scores_) j["scores"][k] = { {"bpm", v.bestBpm}, {"score", v.bestScore}, {"streak", v.bestStreak}, {"plays", v.plays} };
    std::ofstream f(saveFile_); if (f) f << j.dump(1);
}

void App::buildMenus() {
    rootMenu_ = { MenuGroup{ "", {} } };
    for (int i = 0; i < 12; ++i) rootMenu_[0].items.push_back(rootName(i));
    auto build = [](auto& defs, std::vector<MenuGroup>& out) {
        for (auto& d : defs) {
            auto it = std::find_if(out.begin(), out.end(), [&](const MenuGroup& g) { return g.name == d.category; });
            if (it == out.end()) { out.push_back(MenuGroup{ d.category, {} }); it = out.end() - 1; }
            it->items.push_back(d.name);
        }
    };
    build(scales(), scaleMenu_); build(chords(), chordMenu_); build(progressions(), progMenu_);
}

void App::rebuildPreview() {
    ExerciseRequest rq;
    rq.mode = set_.mode; rq.instrument = set_.instrument; rq.root = set_.root;
    rq.scaleIndex = set_.scaleIndex; rq.chordIndex = set_.chordIndex; rq.progIndex = set_.progIndex; rq.direction = set_.direction;
    preview_ = makeExercise(rq);
}

void App::applyInstrument() {
    UiRequest r; r.type = UiRequest::SetInstrument; r.instrument = set_.instrument;
    sendRequest(r);
    UiRequest g; g.type = UiRequest::SetGraphicsOverride; g.text = graphicsOverride_; sendRequest(g);
    UiRequest s; s.type = UiRequest::SetSensitivity; s.value = sensitivity_ / 100.f; sendRequest(s);
}

// Guitar needs the IdentityForwardEngine (it passes the soundcard signal through);
// piano needs a note engine, and the player decides between SoundFont and LEPPEW.
void App::ensureEngine() {
    if (set_.instrument == Instrument::Guitar) {
        askEngine_ = false;
        if (host_.engineName != "IdentityForwardEngine") { UiRequest r; r.type = UiRequest::SetEngine; r.text = "IdentityForwardEngine"; sendRequest(r); }
    } else {
        askEngine_ = !(host_.engineName == "SoundFontEngine" || host_.engineName == "LEPPEW");
    }
}

App::Ready App::readiness() const {
    Ready r;
    const bool guitar = set_.instrument == Instrument::Guitar;
    const std::string& in = host_.inputName;
    const bool hasIn = !(in.empty() || in == "None");
    r.input = hasIn && (!guitar || in == "GuitarInputCapture" || in == "WasapiGuitarInput");
    r.inputMsg = !hasIn ? "No INPUT MODE is on (this game has no input of its own)"
               : (r.input ? "Input: " + in : "Guitar needs GuitarInputCapture (sound card)");
    const std::string& en = host_.engineName;
    r.engine = guitar ? en == "IdentityForwardEngine" : (en == "SoundFontEngine" || en == "LEPPEW");
    r.engineMsg = r.engine ? "Engine: " + en : (guitar ? "Engine must be IdentityForwardEngine" : "Engine must be SoundFont or LEPPEW");
    const std::string& g = host_.graphicsImpl;
    const bool right = !graphicsOverride_.empty() ? g == graphicsOverride_
        : (guitar ? g == "Polyphonic notes (soundcard guitar)" : (g == "Note events (SoundFont / LEPPEW)" || g == "Notes (any engine)"));
    r.gfx = host_.attached && host_.graphicsOn && right;
    r.gfxMsg = r.gfx ? "GraphicsInfo: " + g : "Waiting for the " + std::string(guitar ? "waveform" : "notes") + " GraphicsInfo";
    return r;
}

void App::drawScope(Rectangle a) {
    softShadow(a, 16, 18, 0.5f); rrect(a, 16, rgba(9, 14, 11)); rrectLines(a, 16, 1.6f, pal::line);
    for (int i = 1; i < 4; ++i) DrawLineEx(Vector2{a.x + 10, a.y + a.height * i / 4.f}, Vector2{a.x + a.width - 10, a.y + a.height * i / 4.f}, 1.f, alpha(pal::line, 0.5f));
    // live only while it is the player's turn: the game's own demo / click must not move the trace
    const Phase ph = logic_.phase();
    const bool live = ph == Phase::Listening || ph == Phase::CountIn;
    float gain = 0; for (float v : host_.scope) gain = std::max(gain, std::fabs(v));
    gain = gain > 0.002f ? 0.42f / gain : 1.f; gain = std::min(gain, 60.f);
    Vector2 pts[96];                                                  // one light polyline, no glow passes
    for (int i = 0; i < 96; ++i)
        pts[i] = Vector2{a.x + 14 + (a.width - 28) * i / 95.f, a.y + a.height * 0.5f - (live ? host_.scope[i] * gain : 0.f) * a.height};
    DrawLineStrip(pts, 96, live ? pal::leaf : alpha(pal::leaf, 0.35f));
    text("LIVE WAVEFORM", a.x + 16, a.y + 6, 12, pal::faint, true);
    float x = a.x + a.width - 560;
    for (int pc = 0; pc < 12; ++pc) if (logic_.heardStrength(pc) > 0.2f) {
        static const char* pn[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
        text(pn[pc], x, a.y + (a.height - 32.f) * 0.5f, 30, pal::cyan, true); x += 52.f;
    }
}

void App::drawEngineAsk() {
    if (!askEngine_) return;
    DrawRectangle(0, 0, (int)kW, (int)kH, alpha(rgba(0, 0, 0), 0.62f));
    Rectangle p{340, 230, 600, 250};
    softShadow(p, 18, 24, 0.6f); rrect(p, 18, pal::panel2); rrectLines(p, 18, 2.f, pal::leaf);
    text("Which piano sound?", p.x + 32, p.y + 26, 30, pal::white, true);
    text("Piano needs a note engine. Pick the one LEPP Control should load:", p.x + 32, p.y + 70, 16, pal::dim);
    BtnStyle st; st.font = 20;
    if (button("askSF", Rectangle{p.x + 32, p.y + 116, 256, 64}, "SOUNDFONT  (recommended)", st, true, true)) {
        UiRequest r; r.type = UiRequest::SetEngine; r.text = "SoundFontEngine"; sendRequest(r); askEngine_ = false; }
    if (button("askLE", Rectangle{p.x + 312, p.y + 116, 256, 64}, "LEPPEW", st)) {
        UiRequest r; r.type = UiRequest::SetEngine; r.text = "LEPPEW"; sendRequest(r); askEngine_ = false; }
    text("(you can change it later in LEPP Control)", p.x + 32, p.y + 206, 14, pal::faint);
}

// A hooded reaper with a scythe, puffing a joint. Procedural; `size` ~ height.
void App::drawReaper(Vector2 b, float size) {
    const float u = size / 100.f, t = (float)F().time;
    const Vector2 head{b.x, b.y - 62 * u};
    // scythe: long handle + curved blade
    DrawLineEx(Vector2{b.x + 30 * u, b.y + 4 * u}, Vector2{b.x + 22 * u, b.y - 96 * u}, 3.2f * u, rgba(120, 84, 52));
    fillPoly({ Vector2{b.x + 22 * u, b.y - 96 * u}, Vector2{b.x - 4 * u, b.y - 98 * u}, Vector2{b.x - 24 * u, b.y - 84 * u}, Vector2{b.x - 8 * u, b.y - 90 * u}, Vector2{b.x + 22 * u, b.y - 91 * u} }, rgba(200, 215, 205));
    // robe
    fillPoly({ Vector2{b.x - 6 * u, b.y - 52 * u}, Vector2{b.x + 6 * u, b.y - 52 * u}, Vector2{b.x + 26 * u, b.y + 4 * u}, Vector2{b.x - 26 * u, b.y + 4 * u} }, rgba(16, 24, 19));
    DrawLineEx(Vector2{b.x - 26 * u, b.y + 4 * u}, Vector2{b.x + 26 * u, b.y + 4 * u}, 2.f * u, alpha(pal::leaf, 0.5f));
    // hood + face shadow
    DrawCircleV(head, 15 * u, rgba(16, 24, 19));
    fillPoly({ Vector2{head.x - 13 * u, head.y + 4 * u}, Vector2{head.x, head.y - 24 * u}, Vector2{head.x + 13 * u, head.y + 4 * u}, Vector2{head.x + 8 * u, head.y + 20 * u}, Vector2{head.x - 8 * u, head.y + 20 * u} }, rgba(16, 24, 19));
    DrawCircleV(Vector2{head.x, head.y + 3 * u}, 9 * u, rgba(4, 6, 5));
    DrawCircleV(Vector2{head.x - 3.5f * u, head.y + 1 * u}, 1.6f * u, pal::leaf);
    DrawCircleV(Vector2{head.x + 3.5f * u, head.y + 1 * u}, 1.6f * u, pal::leaf);
    // arm + joint
    DrawLineEx(Vector2{b.x + 4 * u, b.y - 44 * u}, Vector2{head.x + 11 * u, head.y + 12 * u}, 4.f * u, rgba(16, 24, 19));
    const Vector2 j0{head.x + 9 * u, head.y + 10 * u}, j1{head.x + 19 * u, head.y + 6 * u};
    DrawLineEx(j0, j1, 2.2f * u, rgba(235, 232, 215));
    DrawCircleV(j1, 1.8f * u, pal::amber);
    glow(j1, 10 * u, alpha(pal::amber, 0.6f));
    for (int i = 0; i < 5; ++i) {                                         // smoke curling up
        const float k = std::fmod(t * 0.6f + i * 0.2f, 1.f);
        glow(Vector2{j1.x + std::sin(t * 2 + i * 1.7f) * 6 * u * k + k * 6 * u, j1.y - k * 46 * u}, (4 + 14 * k) * u, alpha(pal::leaf, 0.22f * (1 - k)));
    }
}

// The reaper is an offline ray-marched render (tools/render_reaper.py -> assets/*.png).
// Behind the panels: the full figure. In front: his skeletal hand, resting on the
// inside of the top edge; when a round starts it creeps further into the screen.
void App::loadAssets() {
    if (texReaper_.id) return;
    const std::string dir = (sh_.dataDir.empty() ? std::string(".") : sh_.dataDir) + "/assets/";
    auto load = [&](const char* n) {
        Texture2D t{};
        if (FileExists((dir + n).c_str())) { t = LoadTexture((dir + n).c_str()); if (t.id) { GenTextureMipmaps(&t); SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR); } }
        return t;
    };
    texReaper_ = load("reaper.png");
    texHand_ = load("hand.png");
    bakeBackground();
}

namespace {
// where things sit inside assets/reaper.png (fractions of its size; written by tools/prep_user_reaper.py)
constexpr float kEyeLx = 0.4873f, kEyeLy = 0.4751f, kEyeRx = 0.5743f, kEyeRy = 0.4404f, kEmberX = 0.4699f, kEmberY = 0.6591f;
constexpr float kReaperH = 700.f;
}

// The reaper is one picture. He sways a little left and right (pivot: the bottom of the picture), the hand
// layer is drawn again IN FRONT of the screens so his fingers rest on them.
void App::reaperPlace(float& x, float& y, float& w, float& h, float& rot, Vector2& pivot) const {
    const float t = (float)F().time;
    h = kReaperH; w = h * (float)texReaper_.width / (float)texReaper_.height;
    const float sway = std::sin(t * 0.55f);
    x = 640.f + sway * 16.f;                       // pivot point on screen (bottom centre of the picture)
    y = 40.f + h;
    rot = sway * 0.9f + std::sin(t * 1.3f) * 0.25f;
    pivot = Vector2{w * 0.5f, h};
}

void App::drawBigReaper() {
    if (!texReaper_.id) return;
    float x, y, w, h, rot; Vector2 pv; reaperPlace(x, y, w, h, rot, pv);
    const float t = (float)F().time;
    DrawTexturePro(texReaper_, Rectangle{0, 0, (float)texReaper_.width, (float)texReaper_.height}, Rectangle{x, y, w, h}, pv, rot, pal::white);
    // fraction -> screen, through the same rotation
    auto at = [&](float fx, float fy) {
        const float px = fx * w - pv.x, py = fy * h - pv.y, c = std::cos(rot * DEG2RAD), sn = std::sin(rot * DEG2RAD);
        return Vector2{x + px * c - py * sn, y + px * sn + py * c};
    };
    // eyes: a hot core, a pulsing halo, and a faint green wash that breathes on the skull
    const float pulse = 0.78f + 0.22f * std::sin(t * 2.3f), fl = 0.9f + 0.1f * std::sin(t * 11.f + std::sin(t * 3.f) * 2.f);
    for (int e = 0; e < 2; ++e) {
        const Vector2 c = e ? at(kEyeRx, kEyeRy) : at(kEyeLx, kEyeLy);
        glow(c, 120.f * pulse, alpha(pal::leaf, 0.20f * fl));
        glow(c, 62.f * pulse, alpha(pal::leaf, 0.42f * fl));
        glow(c, 26.f, alpha(Color{200, 255, 215, 255}, 0.55f * fl));
    }
    // the joint: a glowing ember and a lazy curl of smoke that drifts up and to the left, away from his face
    const Vector2 j = at(kEmberX, kEmberY);
    const float ember = 0.55f + 0.45f * std::sin(t * 1.9f);                     // he drags on it
    glow(j, 34.f + 12.f * ember, alpha(pal::amber, 0.30f + 0.30f * ember));
    glow(j, 12.f, alpha(Color{255, 210, 120, 255}, 0.7f));
    for (int i = 0; i < 6; ++i) {
        const float k = std::fmod(t * 0.17f + i * (1.f / 6.f), 1.f);
        const float sx = std::sin(t * 0.9f + i * 1.7f + k * 5.f) * (10.f + 38.f * k);
        glow(Vector2{j.x - k * 70.f + sx, j.y - 8.f - k * 330.f}, 10.f + 46.f * k, alpha(Color{205, 220, 205, 255}, 0.16f * std::sin(k * 3.14159f)));
    }
}

void App::drawReaperHand() {
    if (!texHand_.id || !texReaper_.id) return;
    const bool inGame = logic_.phase() != Phase::Setup;
    ease(handIn_, inGame ? 1.f : 0.f, 3.0f);
    const float t = (float)F().time;
    const float h = kReaperH, w = h * (float)texHand_.width / (float)texHand_.height;
    // His fingers rest on the top edge of whatever the screen is built around, so the hand sits at a different
    // height on each: setup card top y=98, fretboard frame top y~150, piano frame top y~168 (canvas px).
    // The longest claw reaches 40 px past that edge, the shorter ones 10-25 px, so all four visibly touch it.
    const float edge = inGame ? (set_.instrument == Instrument::Guitar ? 160.f : 168.f) : 98.f;
    const float tipY = edge + 70.f + std::sin(t * 1.7f) * 1.5f;
    const float cx = 975.f + std::sin(t * 0.55f) * 6.f;
    static float tipSm = -1.f; if (tipSm < 0.f) tipSm = tipY;
    tipSm += (tipY - tipSm) * std::min(1.f, (float)F().dt * 5.f);            // glides when the screen changes
    const float x = cx - 0.75f * w, y = tipSm - 0.84f * h;
    const Rectangle src{0, 0, (float)texHand_.width, (float)texHand_.height};
    DrawTexturePro(texHand_, src, Rectangle{x + 7.f, y + 11.f, w, h}, Vector2{0, 0}, 0.f, Color{0, 0, 0, 120});   // contact shadow on the card
    DrawTexturePro(texHand_, src, Rectangle{x, y, w, h}, Vector2{0, 0}, 0.f, pal::white);
}

void App::startGame() {
    if (!readiness().ok()) return;
    logic_.configure(set_);
    logic_.setLatencies(set_.instrument == Instrument::Guitar ? latencyMs_ / 1000.0 : 0.015, 0.0);
    logic_.start(GameAudio::steadyNow());
    const Exercise& ex = logic_.exercise();
    fretPos_.clear();
    if (set_.instrument == Instrument::Guitar) {
        if (ex.mode == Mode::Scales) {
            std::vector<int> m; for (auto& s : ex.steps) m.push_back(s.midi.empty() ? 60 : s.midi[0]);
            auto p = fingerMelody(m);
            for (auto& q : p) fretPos_.push_back({ q });
        } else {
            for (auto& s : ex.steps) {
                std::vector<FretPos> v;
                for (int m : s.midi) for (int st = kStrings - 1; st >= 0; --st) {
                    const int fr = m - kOpenString[st];
                    if (fr >= 0 && fr <= kGuitarFrets) {
                        bool used = false; for (auto& q : v) if (q.string == st) used = true;
                        if (!used) { v.push_back({ st, fr }); break; }
                    }
                }
                fretPos_.push_back(v);
            }
            // prefer the real voicing the exercise was built from
            for (size_t i = 0; i < ex.steps.size(); ++i) {
                int root = ex.rootsUsed.size() > i ? ex.rootsUsed[i] : ex.root;
                const ChordDef* cd = nullptr;
                if (ex.mode == Mode::Chords) cd = &chords()[(size_t)set_.chordIndex];
                else if (ex.mode == Mode::Progressions) cd = &chords()[(size_t)progressions()[(size_t)set_.progIndex].steps[i].chord];
                if (cd) { auto v = fingerChord(root, cd->intervals); if (!v.empty()) fretPos_[i] = v; }
            }
        }
    }
    {   // piano range
        int lo = 127, hi = 0;
        for (auto& s : ex.steps) for (int m : s.midi) { lo = std::min(lo, m); hi = std::max(hi, m); }
        if (lo > hi) { lo = 60; hi = 72; }
        pianoLo_ = (lo - 2) / 12 * 12; if (pianoLo_ > lo - 2) pianoLo_ -= 12; pianoLo_ = std::max(0, pianoLo_);
        pianoHi_ = (hi + 3) / 12 * 12 + 11;
        if (pianoHi_ - pianoLo_ < 23) pianoHi_ = pianoLo_ + 23;
        if (pianoHi_ - pianoLo_ > 47) pianoHi_ = pianoLo_ + 47;
    }
    ++scores_[scoreKey()].plays;
    audio_.setAudible(set_.metronomeAudible);
    startedAt_ = now_;
    lastScore_ = 0;
}

void App::pumpHost() {
    std::vector<HeardNote> ev;
    {
        std::lock_guard<std::mutex> lk(sh_.m);
        ev.swap(sh_.inbox);
        host_ = sh_.status;
    }
    for (auto& e : ev) logic_.onHeard(e);
}

void App::handleActions() {
    for (const Action& a : logic_.takeActions()) {
        switch (a.type) {
        case Action::PlayNotes:
            if (ownSynth()) { int i = 0; for (int m : a.midi) audio_.pluck(m, 0.85f, a.dur, 0.018 * (double)i++); }
            else { UiRequest r; r.type = UiRequest::PlayNotes; r.midi = a.midi; r.dur = a.dur; sendRequest(r); }
            break;
        case Action::StopNotes: { UiRequest r; r.type = UiRequest::StopNotes; sendRequest(r); break; }
        case Action::MetronomeStart: audio_.metronomeStart(a.bpm, a.startAt); break;
        case Action::MetronomeStop: audio_.metronomeStop(); break;
        case Action::MetronomeSetAudible: audio_.setAudible(a.flag); break;
        case Action::Tick: audio_.tick(a.flag); break;
        case Action::Chime: audio_.chime(); break;
        case Action::Buzz: audio_.buzz(); break;
        case Action::StepLit: break;
        }
    }
    // success / fail reactions (counters, so a frame is never missed)
    if (logic_.successCounter() != seenSuccess_) {
        seenSuccess_ = logic_.successCounter(); flashGood_ = 1.f;
        fx_.burst(Vector2{kW * 0.5f, 250}, 46, pal::leaf, 330.f, 1);
        fx_.burst(Vector2{kW * 0.5f, 250}, 40, pal::amber, 280.f, 0);
        floaters_.push_back({ Vector2{kW * 0.5f, 520}, "+" + std::to_string((long long)(logic_.stats().score - lastScore_)), pal::amber, 0, 30 });
        lastScore_ = logic_.stats().score;
        auto& sc = scores_[scoreKey()];
        sc.bestBpm = std::max(sc.bestBpm, logic_.stats().bestBpm);
        sc.bestScore = std::max<long long>(sc.bestScore, logic_.stats().score);
        sc.bestStreak = std::max(sc.bestStreak, logic_.stats().bestStreak);
        save();
    }
    if (logic_.failCounter() != seenFail_) {
        seenFail_ = logic_.failCounter(); flashBad_ = 1.f; shake_ = 1.f;
        fx_.burst(Vector2{kW * 0.5f, 250}, 26, pal::red, 260.f, 0);
    }
}

// ─────────────────────────────────────────────────────────────────────────
//  background
// ─────────────────────────────────────────────────────────────────────────
// The backdrop never changes shape, so it is drawn ONCE into a texture (bakeBackground) and then blitted:
// one textured quad per frame instead of two screen-sized radial gradients, five leaves and a gradient fill.
void App::bakeBackground() {
    bgRT_ = LoadRenderTexture((int)kW, (int)kH);
    BeginTextureMode(bgRT_);
    DrawRectangleGradientV(0, 0, (int)kW, (int)kH, pal::bg1, pal::bg0);
    glow(Vector2{kW * 0.18f, 120.f}, 520.f, alpha(pal::leafD, 0.22f));
    glow(Vector2{kW * 0.86f, 640.f}, 460.f, alpha(rgba(255, 170, 60), 0.07f));
    for (int i = 0; i < 5; ++i) {
        const float ph = i * 1.7f;
        const Vector2 p{ 120.f + i * 260.f + std::sin(ph) * 40.f, 120.f + std::fmod(i * 173.f, 520.f) + std::cos(ph * 1.3f) * 28.f };
        drawLeaf(p, 120.f + i * 18.f, std::sin(ph * 0.7f) * 40.f + i * 30.f, alpha(pal::leafD, 0.055f), false);
    }
    EndTextureMode();
    SetTextureFilter(bgRT_.texture, TEXTURE_FILTER_BILINEAR);
}

void App::drawBackground() {
    if (bgRT_.id) DrawTextureRec(bgRT_.texture, Rectangle{0, 0, kW, -kH}, Vector2{0, 0}, pal::white);
    else DrawRectangleGradientV(0, 0, (int)kW, (int)kH, pal::bg1, pal::bg0);
    // ambient smoke: a few slow puffs
    static float acc = 0; acc += F().dt;
    if (acc > 0.45f && fx_.list.size() < 24) { acc = 0; fx_.list.push_back({ Vector2{fx_.rnd() * kW, kH + 20.f}, Vector2{(fx_.rnd() - 0.5f) * 14.f, -20.f - fx_.rnd() * 18.f}, 0.f, 6.f + fx_.rnd() * 4.f, 30.f + fx_.rnd() * 40.f, 0.f, 0.f, alpha(pal::leaf, 0.10f), 2 }); }
}

void App::drawHeader(bool inGame) {
    drawLeaf(Vector2{56, 64}, 26.f, 0.f, pal::leaf);
    text("LEARN YOUR NOTES", 98, 14, 32, pal::white, true);
    text("W E E D R E A P E R", 100, 50, 17, pal::amber, true);
    // host status chip
    const std::string eng = host_.engineName.empty() ? "no engine" : host_.engineName;
    std::string gfx = host_.graphicsOn ? host_.graphicsImpl : "GraphicsInfo off";
    if (gfx.size() > 34) gfx = gfx.substr(0, 33) + ".";
    Rectangle chip{inGame ? 760.f : 700.f, 22, inGame ? 480.f : 540.f, 44};
    rrect(chip, 12, alpha(pal::panel, 0.9f)); rrectLines(chip, 12, 1.4f, pal::line);
    const bool ok = host_.hostAlive && host_.attached;
    DrawCircleV(Vector2{chip.x + 22, chip.y + 22}, 6.f, ok ? pal::leaf : pal::amber);
    glow(Vector2{chip.x + 22, chip.y + 22}, 18.f, alpha(ok ? pal::leaf : pal::amber, 0.35f));
    text(eng, chip.x + 40, chip.y + 12, 18, pal::text, true);
    textR(gfx, chip.x + chip.width - 16, chip.y + 14, 15, ok ? pal::dim : pal::amber);
}

// ─────────────────────────────────────────────────────────────────────────
//  small widgets
// ─────────────────────────────────────────────────────────────────────────
bool App::stepper(const std::string& id, float x, float y, int& v, int lo, int hi, int step, const std::string& suffix) {
    bool changed = false;
    BtnStyle st = BtnStyle(); st.font = 26; st.radius = 10;
    if (button(id + "-", Rectangle{x, y, 42, 42}, "-", st) && v > lo) { v = std::max(lo, v - step); changed = true; }
    Rectangle mid{x + 46, y, 96, 42};
    rrect(mid, 10, alpha(pal::bg0, 0.5f)); rrectLines(mid, 10, 1.2f, pal::line);
    textC(std::to_string(v) + suffix, mid, 22, pal::white, true);
    if (button(id + "+", Rectangle{x + 146, y, 42, 42}, "+", st) && v < hi) { v = std::min(hi, v + step); changed = true; }
    return changed;
}

bool App::toggle(const std::string& id, Rectangle r, const std::string& label, bool& v) {
    Frame& f = F();
    const bool hov = !f.blocked && hit(r, f.mouse);
    float& a = f.anim[id]; ease(a, v ? 1.f : 0.f, 16.f);
    bool clicked = false;
    if (hov && f.pressed) f.activeId = id;
    if (hov && f.released && f.activeId == id) { v = !v; clicked = true; }
    if (f.released && f.activeId == id) f.activeId.clear();
    const Rectangle sw{r.x, r.y + (r.height - 26) * 0.5f, 50, 26};
    rrect(sw, 13, mix(pal::line, pal::leafD, a)); rrectLines(sw, 13, 1.4f, mix(pal::line, pal::leaf, a));
    DrawCircleV(Vector2{sw.x + 13 + a * 24, sw.y + 13}, 9.f, mix(pal::dim, pal::white, a));
    if (a > 0.1f) glow(Vector2{sw.x + 13 + a * 24, sw.y + 13}, 22.f, alpha(pal::leaf, 0.25f * a));
    text(label, r.x + 64, r.y + (r.height - 19) * 0.5f, 19, hov ? pal::white : pal::text);
    return clicked;
}

// ─────────────────────────────────────────────────────────────────────────
//  SETUP screen
// ─────────────────────────────────────────────────────────────────────────
void App::screenSetup() {
    Frame& f = F();
    bool dirty = false;

    // ── left card: what to practise ──
    Rectangle L{40, 98, 596, 496};
    softShadow(L, 18, 18, 0.35f); rrect(L, 18, pal::panel); rrectLines(L, 18, 1.4f, pal::line);
    text("1   WHAT DO YOU WANT TO PRACTISE?", L.x + 24, L.y + 20, 16, pal::leaf, true);

    const char* tabs[3] = {"SCALES", "CHORDS", "PROGRESSIONS"};
    for (int i = 0; i < 3; ++i) {
        BtnStyle st; st.font = 20; st.radius = 12;
        if (button(std::string("tab") + tabs[i], Rectangle{L.x + 24 + i * 188.f, L.y + 52, 176, 52}, tabs[i], st, true, (int)set_.mode == i)) {
            set_.mode = (Mode)i; dirty = true; }
    }
    const float sy = L.y + 128;
    labeled(L.x + 24, sy, set_.mode == Mode::Progressions ? "KEY" : "ROOT");
    int r = menu("root", Rectangle{L.x + 24, sy + 22, 130, 46}, rootName(set_.root), rootMenu_, true, 4);
    if (r >= 0) { set_.root = r & 0xFFFF; dirty = true; }

    if (set_.mode == Mode::Scales) {
        labeled(L.x + 176, sy, "SCALE / MODE   (hover a family)");
        const std::string cur = scales()[(size_t)set_.scaleIndex].name;
        int s = menu("scale", Rectangle{L.x + 176, sy + 22, 396, 46}, cur, scaleMenu_);
        if (s >= 0) {
            const std::string cat = scaleMenu_[(size_t)(s >> 16)].name, nm = scaleMenu_[(size_t)(s >> 16)].items[(size_t)(s & 0xFFFF)];
            for (size_t i = 0; i < scales().size(); ++i) if (scales()[i].category == cat && scales()[i].name == nm) set_.scaleIndex = (int)i;
            dirty = true;
        }
        labeled(L.x + 24, sy + 92, "DIRECTION");
        const char* dn[3] = {"Up", "Down", "Up & Down"};
        for (int i = 0; i < 3; ++i) {
            BtnStyle st; st.font = 18; st.radius = 10;
            if (button(std::string("dir") + dn[i], Rectangle{L.x + 24 + i * 138.f, sy + 114, 128, 42}, dn[i], st, true, (int)set_.direction == i)) { set_.direction = (Direction)i; dirty = true; }
        }
    } else if (set_.mode == Mode::Chords) {
        labeled(L.x + 176, sy, "CHORD   (hover a family)");
        const std::string cur = chords()[(size_t)set_.chordIndex].name;
        int s = menu("chord", Rectangle{L.x + 176, sy + 22, 396, 46}, cur, chordMenu_);
        if (s >= 0) {
            const std::string cat = chordMenu_[(size_t)(s >> 16)].name, nm = chordMenu_[(size_t)(s >> 16)].items[(size_t)(s & 0xFFFF)];
            for (size_t i = 0; i < chords().size(); ++i) if (chords()[i].category == cat && chords()[i].name == nm) set_.chordIndex = (int)i;
            dirty = true;
        }
        text("A chord has no tempo - play it once, in any order, any voicing.", L.x + 24, sy + 100, 16, pal::dim);
    } else {
        labeled(L.x + 176, sy, "PROGRESSION   (hover a family)");
        const std::string cur = progressions()[(size_t)set_.progIndex].name;
        int s = menu("prog", Rectangle{L.x + 176, sy + 22, 396, 46}, cur, progMenu_);
        if (s >= 0) {
            const std::string cat = progMenu_[(size_t)(s >> 16)].name, nm = progMenu_[(size_t)(s >> 16)].items[(size_t)(s & 0xFFFF)];
            for (size_t i = 0; i < progressions().size(); ++i) if (progressions()[i].category == cat && progressions()[i].name == nm) set_.progIndex = (int)i;
            dirty = true;
        }
        text("Every chord of the progression, in order, on the beat of its bar.", L.x + 24, sy + 100, 16, pal::dim);
    }
    if (dirty) rebuildPreview();

    // GraphicsInfo: which feed the game reads. Automatic follows the instrument; the dropdown overrides it.
    labeled(L.x + 24, L.y + 424, "GRAPHICSINFO FEED   (what the game reads your playing from)");
    {
        std::vector<MenuGroup> g(1);
        g[0].items.push_back("Automatic (recommended)");
        for (auto& n : host_.graphicsChoices) if (n != "None") g[0].items.push_back(n);
        const std::string cur = graphicsOverride_.empty() ? "Automatic (recommended)" : graphicsOverride_;
        const int s = menu("gfx", Rectangle{L.x + 24, L.y + 444, L.width - 48, 40}, cur.size() > 52 ? cur.substr(0, 51) + "." : cur, g);
        if (s >= 0) {
            const int item = s & 0xFFFF;
            graphicsOverride_ = item == 0 ? std::string() : g[0].items[(size_t)item];
            UiRequest u; u.type = UiRequest::SetGraphicsOverride; u.text = graphicsOverride_; sendRequest(u);
        }
    }

    // preview
    Rectangle P{L.x + 24, L.y + 316, L.width - 48, 100};
    rrect(P, 14, alpha(pal::bg0, 0.55f)); rrectLines(P, 14, 1.2f, pal::line);
    text(preview_.title, P.x + 16, P.y + 8, 24, pal::white, true);
    {
        std::string sub = preview_.subtitle; if (sub.size() > 70) sub = sub.substr(0, 69) + ".";
        text(sub, P.x + 16, P.y + 38, 14, pal::dim);
    }
    float cx = P.x + 16, cy = P.y + 62;
    for (size_t i = 0; i < preview_.steps.size(); ++i) {
        const std::string lab = preview_.steps[i].label;
        const float w = std::max(36.f, measure(lab, 17, true).x + 18);
        if (cx + w > P.x + P.width - 10) { cx = P.x + 16; cy += 30; if (cy > P.y + P.height - 22) break; }
        Rectangle c{cx, cy, w, 24};
        rrect(c, 8, alpha(pal::leaf, 0.14f)); rrectLines(c, 8, 1.1f, alpha(pal::leaf, 0.55f));
        textC(lab, c, 16, pal::leaf, true);
        cx += w + 5;
    }

    // ── right card: how ──
    Rectangle R{656, 98, 584, 496};
    softShadow(R, 18, 18, 0.35f); rrect(R, 18, pal::panel); rrectLines(R, 18, 1.4f, pal::line);
    text("2   HOW DO YOU WANT TO PLAY?", R.x + 24, R.y + 20, 16, pal::leaf, true);

    labeled(R.x + 24, R.y + 52, "INSTRUMENT");
    {
        const char* nm[2] = {"PIANO", "GUITAR"};
        for (int i = 0; i < 2; ++i) {
            Rectangle b{R.x + 24 + i * 270.f, R.y + 74, 260, 62};
            auto icon = [i](Rectangle rr, Color c) {
                const float cx = rr.x + 36, cy = rr.y + rr.height * 0.5f;
                if (i == 0) {                                                // piano keys
                    for (int k = 0; k < 4; ++k) DrawRectangleRounded(Rectangle{cx - 22 + k * 11.f, cy - 15, 10, 30}, 0.25f, 4, c);
                    for (int k = 0; k < 3; ++k) DrawRectangle((int)(cx - 14 + k * 11.f), (int)(cy - 15), 6, 18, pal::bg0);
                } else {                                                     // guitar neck
                    for (int k = 0; k < 4; ++k) DrawLineEx(Vector2{cx - 22, cy - 13 + k * 8.7f}, Vector2{cx + 22, cy - 13 + k * 8.7f}, 1.8f, c);
                    for (int k = 0; k < 4; ++k) DrawLineEx(Vector2{cx - 22 + k * 14.f, cy - 15}, Vector2{cx - 22 + k * 14.f, cy + 15}, 1.4f, alpha(c, 0.6f));
                    DrawCircleV(Vector2{cx + 4, cy - 4}, 4.f, c);
                }
            };
            BtnStyle st; st.font = 22;
            if (button(std::string("ins") + nm[i], b, nm[i], st, true, (int)set_.instrument == i, icon)) {
                set_.instrument = (Instrument)i; dirty = true; applyInstrument(); rebuildPreview(); engineChecked_ = false; }
        }
    }
    labeled(R.x + 24, R.y + 152, "DIFFICULTY");
    {
        const char* nm[2] = {"EASY", "HARD"};
        for (int i = 0; i < 2; ++i) {
            BtnStyle st; st.font = 20; if (i == 1) st.accent = pal::amber;
            if (button(std::string("dif") + nm[i], Rectangle{R.x + 24 + i * 270.f, R.y + 174, 260, 46}, nm[i], st, true, (int)set_.difficulty == i)) set_.difficulty = (Difficulty)i;
        }
        text(set_.difficulty == Difficulty::Easy ? "Take your time - only the ORDER matters. The tempo still climbs; silence the click if you like."
                                                  : "On the beat or it doesn't count. A miss means redo this BPM from a count-in.", R.x + 24, R.y + 226, 15, pal::dim);
    }
    labeled(R.x + 24, R.y + 258, "START BPM");  labeled(R.x + 270, R.y + 258, "BPM STEP");
    stepper("bpm", R.x + 24, R.y + 278, set_.startBpm, 30, 200, 5);
    stepper("step", R.x + 270, R.y + 278, set_.bpmStep, 1, 20, 1);
    labeled(R.x + 24, R.y + 334, "COUNTDOWN");
    for (int i = 0; i < 3; ++i) {
        static const int cd[3] = {3, 5, 8};
        BtnStyle st; st.font = 18; st.radius = 10;
        if (button("cd" + std::to_string(cd[i]), Rectangle{R.x + 24 + i * 62.f, R.y + 356, 54, 38}, std::to_string(cd[i]) + "s", st, true, set_.countdownSec == cd[i])) set_.countdownSec = cd[i];
    }
    toggle("click", Rectangle{R.x + 270, R.y + 352, 290, 40}, "Metronome click", set_.metronomeAudible);
    toggle("rkey", Rectangle{R.x + 270, R.y + 396, 290, 40}, "New key after every win", set_.randomKey);

    if (set_.instrument == Instrument::Guitar) {
        labeled(R.x + 24, R.y + 442, "MIC SENSITIVITY"); labeled(R.x + 24, R.y + 472, "LATENCY COMP");
        auto slider = [&](const std::string& id, Rectangle tr, int& v, int lo, int hi, const std::string& suf) {
            Frame& ff = F();
            const bool hov = !ff.blocked && hit(Rectangle{tr.x - 8, tr.y - 10, tr.width + 16, tr.height + 20}, ff.mouse);
            if (hov && ff.pressed) ff.activeId = id;
            bool ch = false;
            if (ff.activeId == id && ff.down) { const int nv = lo + (int)std::lround(std::clamp((ff.mouse.x - tr.x) / tr.width, 0.f, 1.f) * (hi - lo)); if (nv != v) { v = nv; ch = true; } }
            if (ff.released && ff.activeId == id) ff.activeId.clear();
            const float u = (float)(v - lo) / (float)(hi - lo);
            rrect(tr, 4, pal::line); rrect(Rectangle{tr.x, tr.y, tr.width * u, tr.height}, 4, pal::leaf);
            DrawCircleV(Vector2{tr.x + tr.width * u, tr.y + tr.height * 0.5f}, 9.f, pal::white);
            text(std::to_string(v) + suf, tr.x + tr.width + 14, tr.y - 8, 17, pal::text, true);
            return ch;
        };
        if (slider("sens", Rectangle{R.x + 150, R.y + 453, 220, 8}, sensitivity_, 0, 100, "")) { UiRequest s; s.type = UiRequest::SetSensitivity; s.value = sensitivity_ / 100.f; sendRequest(s); }
        slider("lat", Rectangle{R.x + 150, R.y + 483, 220, 8}, latencyMs_, 20, 250, " ms");
    } else {
        text("Play on your keyboard / MIDI controller through LEPP Control.", R.x + 24, R.y + 424, 16, pal::dim);
    }
    // ── bottom: start ──
    const Score sc = scores_.count(scoreKey()) ? scores_[scoreKey()] : Score();
    char buf[200];
    std::snprintf(buf, sizeof buf, "Your best here:  %d BPM   |   %lld pts   |   streak %d   |   %d plays", sc.bestBpm, sc.bestScore, sc.bestStreak, sc.plays);
    text(buf, 44, 618, 17, pal::dim);
    std::string hint = host_.hint;
    if (!hint.empty() && false) { Rectangle hb{44, 646, 640, 40}; rrect(hb, 10, alpha(pal::amber, 0.10f)); rrectLines(hb, 10, 1.2f, alpha(pal::amber, 0.6f)); text(hint, hb.x + 14, hb.y + 10, 16, pal::amber); }
    BtnStyle go = primaryStyle(); go.font = 30;
    const Ready rd = readiness();
    {
        const char* ttl[3] = {"INPUT", "ENGINE", "GRAPHICSINFO"};
        const bool okv[3] = {rd.input, rd.engine, rd.gfx};
        const std::string* msg[3] = {&rd.inputMsg, &rd.engineMsg, &rd.gfxMsg};
        for (int i = 0; i < 3; ++i) {
            const float y = 606.f + i * 28.f;
            DrawCircleV(Vector2{704, y + 11}, 9.f, okv[i] ? pal::leaf : alpha(pal::amber, 0.9f));
            if (okv[i]) iconCheck(Vector2{704, y + 11}, 9.f, pal::bg0, 2.4f); else iconCross(Vector2{704, y + 11}, 8.f, pal::bg0, 2.4f);
            std::string m = *msg[i]; if (m.size() > 54) m = m.substr(0, 53) + ".";
            text(std::string(ttl[i]) + "   " + m, 722, y, 15, okv[i] ? pal::dim : pal::amber);
        }
    }
    if (button("start", Rectangle{1000, 612, 240, 78}, rd.ok() ? "START" : "WAITING...", go, rd.ok())) {
        startGame();
        if (set_.instrument == Instrument::Guitar) { UiRequest s; s.type = UiRequest::SetSensitivity; s.value = sensitivity_ / 100.f; sendRequest(s); }
    }
    (void)f;
}

// ─────────────────────────────────────────────────────────────────────────
//  boards
// ─────────────────────────────────────────────────────────────────────────
Vector2 App::keyCenter(int midi) const {
    int whites = 0, idx = 0;
    for (int m = pianoLo_; m <= pianoHi_; ++m) if (isWhite(m)) { ++whites; if (m < midi) ++idx; }
    const float kw = pianoArea_.width / (float)std::max(1, whites);
    if (isWhite(midi)) return Vector2{pianoArea_.x + (idx + 0.5f) * kw, pianoArea_.y + pianoArea_.height * 0.72f};
    return Vector2{pianoArea_.x + idx * kw, pianoArea_.y + pianoArea_.height * 0.34f};
}

void App::drawPiano(Rectangle area) {
    pianoArea_ = area;
    const Exercise& ex = logic_.exercise();
    int whites = 0; for (int m = pianoLo_; m <= pianoHi_; ++m) if (isWhite(m)) ++whites;
    const float kw = area.width / (float)std::max(1, whites), bh = area.height * 0.62f, bw = kw * 0.62f;
    const double t = F().time;

    // per-key state
    struct KS { int order = 0; bool target = false, done = false, cur = false, demo = false; };
    std::map<int, KS> st;
    const auto& done = logic_.stepDone();
    const bool chordLike = ex.mode != Mode::Scales;
    for (size_t i = 0; i < ex.steps.size(); ++i)
        for (int m : ex.steps[i].midi) {
            KS& k = st[m]; k.target = true; if (k.order == 0) k.order = (int)i + 1;
            if (i < done.size() && done[i]) k.done = true;
            if ((int)i == logic_.stepIndex()) k.cur = true;
            if ((int)i == logic_.demoStep()) k.demo = true;
        }
    softShadow(area, 14, 16, 0.5f);
    rrect(Rectangle{area.x - 10, area.y - 12, area.width + 20, area.height + 24}, 14, rgba(12, 18, 14));
    int idx = 0;
    auto drawKey = [&](int m, bool white) {
        auto it = st.find(m); const KS k = it != st.end() ? it->second : KS();
        const bool heard = logic_.heardStrength(pcOf(m)) > 0.2f && std::abs(logic_.heardMidi(pcOf(m)) - m) < 6;
        Rectangle r;
        if (white) { r = Rectangle{area.x + idx * kw + 1.5f, area.y, kw - 3.f, area.height}; }
        else       { r = Rectangle{area.x + idx * kw - bw * 0.5f, area.y, bw, bh}; }
        Color base = white ? rgba(244, 247, 243) : rgba(18, 24, 20);
        float lit = 0;
        if (k.demo) lit = 1.f;
        else if (logic_.phase() == Phase::Listening || logic_.phase() == Phase::CountIn) lit = (k.cur && !k.done) ? 0.35f + 0.25f * (float)std::sin(t * 5.0) : 0.f;
        else if (chordLike && k.target && (logic_.phase() == Phase::Demo)) lit = 0.f;
        Color fill = k.done ? mix(base, pal::leaf, 0.55f) : mix(base, pal::leaf, lit * 0.85f);
        if (white) {
            DrawRectangleRounded(r, 0.12f, 6, fill);
            DrawRectangleRec(Rectangle{r.x, r.y, r.width, r.height * 0.35f}, fill);       // square top, round bottom
            DrawRectangleGradientV((int)r.x, (int)(r.y + r.height * 0.78f), (int)r.width, (int)(r.height * 0.22f), alpha(rgba(0, 0, 0), 0.0f), alpha(rgba(0, 0, 0), 0.10f));
        } else {
            DrawRectangleRounded(r, 0.22f, 6, fill);
            DrawRectangleRec(Rectangle{r.x, r.y, r.width, r.height * 0.3f}, fill);
            DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)(r.height * 0.5f), alpha(rgba(255, 255, 255), 0.10f), alpha(rgba(255, 255, 255), 0.0f));
            DrawRectangleLinesEx(r, 1.2f, alpha(rgba(0, 0, 0), 0.6f));
        }
        if (lit > 0.05f) glow(Vector2{r.x + r.width * 0.5f, r.y + r.height * (white ? 0.8f : 0.7f)}, kw * 1.6f, alpha(pal::leaf, 0.35f * lit));
        // markers
        const Vector2 mc{r.x + r.width * 0.5f, r.y + r.height - (white ? 34.f : 26.f)};
        if (k.target && !k.done && ex.mode == Mode::Scales) {
            DrawCircleV(mc, 11.f, k.cur ? pal::leaf : alpha(pal::leafD, 0.85f));
            textC(std::to_string(k.order), Rectangle{mc.x - 11, mc.y - 11, 22, 22}, 14, k.cur ? pal::bg0 : pal::white, true);
        } else if (k.target && !k.done) {
            DrawCircleV(mc, 9.f, alpha(pal::leaf, 0.9f));
        } else if (k.done) iconCheck(mc, 14.f, pal::bg0, 3.f);
        if (white && pcOf(m) == 0) text("C" + std::to_string(m / 12 - 1), r.x + 6, r.y + r.height - 20, 13, rgba(120, 130, 124), true);
        if (heard) { DrawRing(Vector2{r.x + r.width * 0.5f, r.y + 20}, 6.f, 9.f, 0, 360, 20, pal::cyan); glow(Vector2{r.x + r.width * 0.5f, r.y + 20}, 22.f, alpha(pal::cyan, 0.4f)); }
    };
    // whites first, then blacks on top
    idx = 0; for (int m = pianoLo_; m <= pianoHi_; ++m) if (isWhite(m)) { drawKey(m, true); ++idx; }
    idx = 0; for (int m = pianoLo_; m <= pianoHi_; ++m) { if (isWhite(m)) ++idx; else drawKey(m, false); }
}

float App::fretX(int f) const {
    const float nut = fretArea_.x + 78.f, right = fretArea_.x + fretArea_.width - 16.f;
    const float L = (right - nut) / (1.f - std::pow(2.f, -(float)kGuitarFrets / 12.f));
    return nut + L * (1.f - std::pow(2.f, -(float)f / 12.f));
}
Vector2 App::fretPoint(const FretPos& p) const {
    const float top = fretArea_.y + 26.f, gap = (fretArea_.height - 52.f) / 5.f;
    const float y = top + (float)(kStrings - 1 - p.string) * gap;
    const float x = p.fret == 0 ? fretX(0) - 30.f : (fretX(p.fret - 1) + fretX(p.fret)) * 0.5f;
    return Vector2{x, y};
}

void App::drawFretboard(Rectangle area) {
    fretArea_ = area;
    const Exercise& ex = logic_.exercise();
    const double t = F().time;
    softShadow(area, 16, 18, 0.55f);
    DrawRectangleGradientV((int)area.x, (int)area.y, (int)area.width, (int)area.height, rgba(52, 33, 21), rgba(34, 21, 14));
    rrectLines(area, 6, 2.f, rgba(18, 11, 8));
    // grain
    for (int i = 0; i < 40; ++i) { const float y = area.y + 6.f + std::fmod(i * 37.3f, area.height - 12.f); DrawLineEx(Vector2{area.x + 80, y}, Vector2{area.x + area.width - 6, y + std::sin(i * 1.7f) * 3.f}, 1.f, alpha(rgba(0, 0, 0), 0.07f)); }
    // inlays
    for (int fr : {3, 5, 7, 9, 15}) { const float x = (fretX(fr - 1) + fretX(fr)) * 0.5f; DrawCircleV(Vector2{x, area.y + area.height * 0.5f}, 9.f, alpha(rgba(235, 225, 200), 0.28f)); }
    { const float x = (fretX(11) + fretX(12)) * 0.5f; DrawCircleV(Vector2{x, area.y + area.height * 0.3f}, 9.f, alpha(rgba(235, 225, 200), 0.28f)); DrawCircleV(Vector2{x, area.y + area.height * 0.7f}, 9.f, alpha(rgba(235, 225, 200), 0.28f)); }
    // frets + numbers
    DrawRectangleRec(Rectangle{fretX(0) - 5.f, area.y, 8.f, area.height}, rgba(230, 224, 205));           // nut
    for (int fr = 1; fr <= kGuitarFrets; ++fr) {
        DrawLineEx(Vector2{fretX(fr), area.y + 2}, Vector2{fretX(fr), area.y + area.height - 2}, 3.f, rgba(176, 176, 170));
        const std::string n = std::to_string(fr);
        text(n, (fretX(fr - 1) + fretX(fr)) * 0.5f - measure(n, 14).x * 0.5f, area.y + area.height + 6, 14, pal::faint);
    }
    // strings (index 0 = low E at the bottom)
    const float top = area.y + 26.f, gap = (area.height - 52.f) / 5.f;
    static const char* nm[6] = {"E", "A", "D", "G", "B", "e"};
    for (int s = 0; s < kStrings; ++s) {
        const float y = top + (float)(kStrings - 1 - s) * gap;
        const float th = 3.0f - 0.38f * (float)s;                          // low E thickest, high e thinnest
        DrawLineEx(Vector2{fretX(0), y}, Vector2{area.x + area.width - 6, y}, th + 1.6f, alpha(rgba(0, 0, 0), 0.35f));
        DrawLineEx(Vector2{fretX(0), y - 0.6f}, Vector2{area.x + area.width - 6, y - 0.6f}, th, s >= 3 ? rgba(216, 214, 204) : rgba(206, 170, 112));
        text(nm[s], area.x + 8, y - 11, 19, pal::dim, true);
    }
    // targets
    const auto& done = logic_.stepDone();
    const bool scale = ex.mode == Mode::Scales;
    for (size_t i = 0; i < fretPos_.size(); ++i) {
        const bool isDone = i < done.size() && done[i], cur = (int)i == logic_.stepIndex(), demo = (int)i == logic_.demoStep();
        const bool running = logic_.phase() == Phase::Listening || logic_.phase() == Phase::CountIn;
        for (const FretPos& p : fretPos_[i]) {
            const Vector2 c = fretPoint(p);
            float rad = scale ? 12.f : 11.f;
            Color col = isDone ? pal::leaf : (demo ? pal::white : (cur && running ? pal::leaf : alpha(pal::leafD, 0.9f)));
            if (demo) { glow(c, 46.f, alpha(pal::leaf, 0.6f)); rad += 3.f; }
            else if (cur && running && !isDone) { glow(c, 40.f, alpha(pal::leaf, 0.45f + 0.2f * (float)std::sin(t * 5.0))); }
            else if (isDone) glow(c, 28.f, alpha(pal::leaf, 0.25f));
            if (!scale || (i == (size_t)logic_.stepIndex() || demo || isDone || true)) {
                DrawCircleV(c, rad, col);
                DrawRing(c, rad - 1.2f, rad + 1.f, 0, 360, 24, alpha(rgba(0, 0, 0), 0.5f));
                if (isDone) iconCheck(c, 10.f, pal::bg0, 2.4f);
                else if (scale) textC(std::to_string(i + 1), Rectangle{c.x - rad, c.y - rad, rad * 2, rad * 2}, 12, (demo || cur) ? pal::bg0 : pal::white, true);
            }
        }
        if (!scale) {                                                       // mark muted strings
            for (int s = 0; s < kStrings; ++s) {
                bool used = false; for (auto& p : fretPos_[i]) if (p.string == s) used = true;
                if (!used && (cur || demo || logic_.phase() == Phase::Demo)) iconCross(fretPoint(FretPos{s, 0}), 12.f, alpha(pal::red, 0.8f), 2.4f);
            }
        }
    }
    // what the game hears, shown as cyan rings on the nearest position
    for (int pc = 0; pc < 12; ++pc) {
        if (logic_.heardStrength(pc) < 0.2f) continue;
        const int m = logic_.heardMidi(pc);
        if (m < 0) continue;
        FretPos best{-1, 0}; float bd = 1e9f;
        const float tf = (logic_.stepIndex() < (int)fretPos_.size() && !fretPos_[(size_t)logic_.stepIndex()].empty()) ? (float)fretPos_[(size_t)logic_.stepIndex()][0].fret : 5.f;
        for (int s = 0; s < kStrings; ++s) { const int fr = m - kOpenString[s]; if (fr >= 0 && fr <= kGuitarFrets && std::fabs(fr - tf) < bd) { bd = std::fabs(fr - tf); best = {s, fr}; } }
        if (best.string >= 0) { const Vector2 c = fretPoint(best); DrawRing(c, 20.f, 24.f, 0, 360, 28, pal::cyan); glow(c, 40.f, alpha(pal::cyan, 0.30f)); }
    }
}

void App::drawStepStrip(Rectangle area) {
    const Exercise& ex = logic_.exercise();
    const size_t n = ex.steps.size();
    if (!n) return;
    const float gap = 6.f, w = std::min(86.f, (area.width - gap * (float)(n - 1)) / (float)n);
    const float total = w * (float)n + gap * (float)(n - 1);
    float x = area.x + (area.width - total) * 0.5f;
    const auto& done = logic_.stepDone();
    const bool running = logic_.phase() == Phase::Listening || logic_.phase() == Phase::CountIn;
    for (size_t i = 0; i < n; ++i) {
        const bool d = i < done.size() && done[i], cur = (int)i == logic_.stepIndex() && running, demo = (int)i == logic_.demoStep();
        Rectangle c{x, area.y, w, area.height};
        Color fill = d ? alpha(pal::leaf, 0.85f) : (demo ? alpha(pal::white, 0.95f) : (cur ? alpha(pal::leaf, 0.22f) : alpha(pal::panel2, 0.9f)));
        if (cur) glow(Vector2{c.x + c.width * 0.5f, c.y + c.height * 0.5f}, 54.f, alpha(pal::leaf, 0.22f));
        rrect(c, 10, fill);
        rrectLines(c, 10, cur ? 2.4f : 1.2f, d ? pal::leaf : (cur ? pal::leaf : pal::line));
        const float fs = w > 60 ? 21.f : 15.f;
        textC(ex.steps[i].label, Rectangle{c.x, c.y + 2, c.width, c.height * 0.62f}, fs, (d || demo) ? pal::bg0 : pal::text, true);
        if (!ex.steps[i].sublabel.empty() && w > 52) textC(ex.steps[i].sublabel, Rectangle{c.x, c.y + c.height * 0.52f, c.width, c.height * 0.44f}, 12, (d || demo) ? alpha(pal::bg0, 0.7f) : pal::dim);
        x += w + gap;
    }
}

void App::drawHeardRow(Rectangle area) {
    const Exercise& ex = logic_.exercise();
    uint16_t want = 0; if (logic_.stepIndex() < (int)ex.steps.size()) want = ex.steps[(size_t)logic_.stepIndex()].pcMask;
    text("HEARING", area.x, area.y, 13, pal::faint, true);
    for (int pc = 0; pc < 12; ++pc) {
        const Vector2 c{area.x + 12.f + pc * 27.f, area.y + 36.f};
        const float h = logic_.heardStrength(pc);
        const bool w = (want >> pc) & 1;
        DrawCircleV(c, 10.f, alpha(pal::bg0, 0.6f));
        if (h > 0.05f) { DrawCircleV(c, 10.f, alpha(pal::cyan, std::min(1.f, h))); glow(c, 24.f, alpha(pal::cyan, 0.4f * h)); }
        DrawRing(c, 9.f, 11.f, 0, 360, 20, w ? pal::leaf : alpha(pal::line, 0.9f));
        static const char* pn[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
        textC(pn[pc], Rectangle{c.x - 14, c.y + 13, 28, 14}, 11, h > 0.1f ? pal::cyan : pal::faint);
    }
    if (set_.instrument == Instrument::Guitar) {                      // input level
        const float lvl = std::clamp(host_.inputRms * 6.f, 0.f, 1.f);
        const bool live = (GameAudio::steadyNow() - host_.lastLevelT) < 1.0;
        Rectangle m{area.x, area.y + 62, 330, 8};
        rrect(m, 4, alpha(pal::bg0, 0.7f)); rrect(Rectangle{m.x, m.y, m.width * (live ? lvl : 0.f), m.height}, 4, lvl > 0.85f ? pal::red : pal::leaf);
        text(live ? "GUITAR IN" : "NO GUITAR SIGNAL", m.x, m.y + 12, 12, live ? pal::dim : pal::amber, true);
    }
}

void App::drawBanner(Rectangle area) {
    softShadow(area, 16, 14, 0.4f); rrect(area, 16, pal::panel); rrectLines(area, 16, 1.4f, pal::line);
    const Phase ph = logic_.phase();
    const double now = now_;
    Rectangle left{area.x + 24, area.y + 12, 520, area.height - 24};
    std::string title, sub; Color tc = pal::white;
    switch (ph) {
        case Phase::Demo:      title = "LISTEN"; sub = "Watch the " + std::string(set_.instrument == Instrument::Guitar ? "fretboard" : "keys") + " light up in order"; tc = pal::amber; break;
        case Phase::YourTurn:  title = "YOUR TURN"; sub = "Get ready to play it back"; tc = pal::leaf; break;
        case Phase::Countdown: title = "GET READY"; sub = "Starting in " + std::to_string(logic_.countdownNumber()); tc = pal::leaf; break;
        case Phase::CountIn:   title = "COUNT IN"; sub = "Feel the beat - you come in on the next bar"; tc = pal::amber; break;
        case Phase::Listening: title = logic_.exercise().mode == Mode::Scales ? "PLAY THE SCALE" : (logic_.exercise().mode == Mode::Chords ? "PLAY THE CHORD" : "PLAY THE PROGRESSION");
                               sub = set_.difficulty == Difficulty::Hard && logic_.exercise().usesBpm ? "On the beat!" : (set_.instrument == Instrument::Guitar ? "I'm listening to your guitar" : "I'm listening"); tc = pal::leaf; break;
        case Phase::Success:   title = "NICE!"; sub = logic_.message(); tc = pal::leaf; break;
        case Phase::Fail:      title = "TRY AGAIN"; sub = logic_.message(); tc = pal::red; break;
        case Phase::Paused:    title = "PAUSED"; sub = "Take a breath"; tc = pal::dim; break;
        default: break;
    }
    text(title, left.x, left.y + 2, 40, tc, true);
    if (sub.size() > 60) sub = sub.substr(0, 59) + ".";
    text(sub, left.x + 2, left.y + 52, 18, pal::dim);

    // centre: countdown ring or beat dots
    const Vector2 mid{area.x + 640.f, area.y + area.height * 0.5f};
    if (ph == Phase::Countdown) {
        const double left_ = logic_.countdownLeft();
        const float frac = (float)std::clamp(left_ - std::floor(left_), 0.0, 1.0);
        DrawRing(mid, 38.f, 45.f, 0, 360, 48, alpha(pal::line, 0.9f));
        DrawRing(mid, 38.f, 45.f, -90.f, -90.f + 360.f * (frac == 0.f ? 1.f : frac), 48, pal::leaf);
        textC(std::to_string(logic_.countdownNumber()), Rectangle{mid.x - 40, mid.y - 34, 80, 68}, 58, pal::white, true);
        glow(mid, 80.f, alpha(pal::leaf, 0.18f));
    } else if (logic_.exercise().usesBpm && (ph == Phase::Listening || ph == Phase::CountIn)) {
        const int bi = logic_.beatIndex(now);
        for (int i = 0; i < 4; ++i) {
            const Vector2 c{mid.x - 90.f + i * 60.f, mid.y};
            const bool on = bi >= 0 && (bi % 4) == i;
            const float ph_ = (float)logic_.beatPhase(now);
            const float pulse = on ? (1.f - ph_) : 0.f;
            DrawCircleV(c, 16.f + pulse * 6.f, on ? (i == 0 ? pal::amber : pal::leaf) : alpha(pal::line, 0.9f));
            if (on) glow(c, 52.f, alpha(i == 0 ? pal::amber : pal::leaf, 0.5f * pulse));
        }
        if (ph == Phase::CountIn) textC(std::to_string(std::min(4, bi + 1)), Rectangle{mid.x - 20, mid.y + 28, 40, 24}, 16, pal::amber, true);
    } else if (ph == Phase::Success) {
        iconCheck(mid, 54.f, pal::leaf, 9.f); glow(mid, 100.f, alpha(pal::leaf, 0.25f));
    } else if (ph == Phase::Fail) {
        iconCross(mid, 54.f, pal::red, 9.f); glow(mid, 100.f, alpha(pal::red, 0.25f));
    } else if (ph == Phase::Demo) {
        iconNote(mid, 38.f, pal::amber);
    }

    // right: bpm
    const Rectangle bp{area.x + area.width - 250, area.y + 10, 226, area.height - 20};
    if (logic_.exercise().usesBpm) {
        text("BPM", bp.x + bp.width - 62, bp.y + 4, 14, pal::faint, true);
        textR(std::to_string(logic_.bpm()), bp.x + bp.width, bp.y + 14, 66, pal::white, true);
        char b[40]; std::snprintf(b, sizeof b, "next  %d", std::min(set_.maxBpm, logic_.bpm() + set_.bpmStep));
        textR(b, bp.x + bp.width, bp.y + bp.height - 26, 15, pal::dim);
        if (!set_.metronomeAudible) iconSpeaker(Vector2{bp.x + 16, bp.y + bp.height - 16}, 11.f, pal::dim, false);
    } else {
        text("CHORD", bp.x + bp.width - 76, bp.y + 4, 14, pal::faint, true);
        textR(logic_.exercise().steps.empty() ? "" : logic_.exercise().steps[0].label, bp.x + bp.width, bp.y + 22, 52, pal::white, true);
    }
    drawHeardRow(Rectangle{area.x + 24, area.y + area.height - 62, 330, 50});
}

void App::drawBottomBar(Rectangle area) {
    Frame& f = F();
    (void)f;
    const double now = now_;
    const Phase ph = logic_.phase();
    float x = area.x;
    BtnStyle st; st.font = 17; st.radius = 12;
    const bool paused = ph == Phase::Paused;
    if (button("pause", Rectangle{x, area.y, 150, 52}, paused ? "RESUME" : "PAUSE", st, true, false,
               [paused](Rectangle r, Color c) { if (paused) iconPlay(Vector2{r.x + 28, r.y + r.height * 0.5f}, 13.f, c); else iconPause(Vector2{r.x + 28, r.y + r.height * 0.5f}, 13.f, c); })) {
        if (paused) logic_.resume(now); else logic_.pause(now);
    }
    x += 160;
    if (button("restart", Rectangle{x, area.y, 150, 52}, "RESTART", st, true, false, [](Rectangle r, Color c) { iconRestart(Vector2{r.x + 28, r.y + r.height * 0.5f}, 12.f, c); })) logic_.restart(now);
    x += 160;
    if (button("replay", Rectangle{x, area.y, 150, 52}, "REPLAY", st, true, false, [](Rectangle r, Color c) { iconNote(Vector2{r.x + 28, r.y + r.height * 0.5f}, 12.f, c); })) logic_.replayDemo(now);
    x += 160;
    const bool canSkip = ph == Phase::Countdown || ph == Phase::Demo || ph == Phase::YourTurn;
    if (button("skip", Rectangle{x, area.y, 120, 52}, "SKIP", st, canSkip, false, [](Rectangle r, Color c) { iconSkip(Vector2{r.x + 28, r.y + r.height * 0.5f}, 11.f, c); })) logic_.skipCountdown(now);
    x += 130;
    if (logic_.exercise().usesBpm) {
        const bool on = set_.metronomeAudible;
        if (button("click", Rectangle{x, area.y, 150, 52}, on ? "CLICK ON" : "CLICK OFF", st, true, false,
                   [on](Rectangle r, Color c) { iconSpeaker(Vector2{r.x + 28, r.y + r.height * 0.5f}, 12.f, c, on); })) {
            set_.metronomeAudible = !set_.metronomeAudible; logic_.setMetronomeAudible(set_.metronomeAudible);
        }
    }
    // stats
    const Stats& s = logic_.stats();
    const float sx = area.x + area.width - 440;
    struct Stat { const char* k; std::string v; } stats[4] = {
        {"SCORE", std::to_string(s.score)}, {"STREAK", std::to_string(s.streak)}, {"BEST BPM", std::to_string(s.bestBpm)},
        {"ACCURACY", s.attempts ? std::to_string((int)std::lround(100.0 * s.successes / s.attempts)) + "%" : "-"} };
    for (int i = 0; i < 4; ++i) {
        text(stats[i].k, sx + i * 112.f, area.y + 2, 12, pal::faint, true);
        text(stats[i].v, sx + i * 112.f, area.y + 18, i == 0 ? 30 : 28, i == 0 ? pal::amber : pal::white, true);
    }
}

void App::drawFloaters() {
    for (auto& fl : floaters_) {
        fl.age += F().dt;
        const float t = fl.age / 1.4f;
        text(fl.s, fl.p.x - measure(fl.s, fl.size, true).x * 0.5f, fl.p.y - t * 70.f, fl.size, alpha(fl.c, 1.f - t), true);
    }
    floaters_.erase(std::remove_if(floaters_.begin(), floaters_.end(), [](const Floater& f) { return f.age > 1.4f; }), floaters_.end());
}

void App::screenRun() {
    const bool guitar = set_.instrument == Instrument::Guitar;
    // top: back + title
    BtnStyle bs; bs.font = 17; bs.radius = 10;
    if (button("back", Rectangle{40, 96, 120, 42}, "MENU", bs, true, false, [](Rectangle r, Color c) { iconBack(Vector2{r.x + 26, r.y + r.height * 0.5f}, 10.f, c); })) {
        logic_.backToSetup(); save(); return;
    }
    if (!host_.hint.empty()) { Rectangle hb{560, 96, 680, 40}; rrect(hb, 10, alpha(pal::amber, 0.12f)); rrectLines(hb, 10, 1.2f, alpha(pal::amber, 0.7f));
        std::string h = host_.hint; if (h.size() > 78) h = h.substr(0, 77) + "."; text(h, hb.x + 12, hb.y + 11, 15, pal::amber); }
    text(logic_.exercise().title, 180, 94, 30, pal::white, true);
    text(logic_.exercise().subtitle, 182, 128, 15, pal::dim);

    const Rectangle board = guitar ? Rectangle{50, 160, 1180, 196} : Rectangle{70, 178, 1140, 232};
    if (guitar) { drawFretboard(board); drawScope(Rectangle{50, 366, 1180, 62}); } else drawPiano(board);
    drawStepStrip(Rectangle{50, 440, 1180, 50});
    drawBanner(Rectangle{40, 504, 1200, 104});
    drawBottomBar(Rectangle{40, 628, 1200, 62});
}

// ─────────────────────────────────────────────────────────────────────────
// The window thread lives for the whole process and the window is only ever
// HIDDEN, never closed: raylib's CloseWindow() calls glfwTerminate(), which
// would tear down LEPP Control's own GLFW ("GLFW library is not initialized"
// spam, then a hang).
void App::run() {
    bool windowUp = false, menusBuilt = false;
    for (;;) {
        while (!sh_.wantOpen.load()) std::this_thread::sleep_for(std::chrono::milliseconds(40));
        sh_.parked = false;
        if (!windowUp) {
            SetConfigFlags((std::getenv("WEEDREAPER_NOVSYNC") ? 0u : FLAG_VSYNC_HINT) | FLAG_WINDOW_RESIZABLE);   // no MSAA: it multiplied the fill cost of every glow
            SetTraceLogLevel(LOG_WARNING);
            InitWindow(1280, 720, "Learn Your Notes - WeedReaper");
            if (!IsWindowReady()) { sh_.uiAlive = false; sh_.wantOpen = false; sh_.parked = true; continue; }
            glfwSetWindowCloseCallback(glfwGetCurrentContext(), onWindowClose);   // raylib's own callback swallows the X; this one reports it
            glfwDefaultWindowHints();                           // raylib leaves a core-profile hint set; other windows in LEPP Control must not inherit it
            SetWindowMinSize(900, 506);
            SetExitKey(0);                                      // Esc must not close: the host owns keyboard input
            loadFonts();
            loadAssets();
            windowUp = true;
        } else ClearWindowState(FLAG_WINDOW_HIDDEN);
        g_xClicked = false;
        session(menusBuilt);
        SetWindowState(FLAG_WINDOW_HIDDEN);
        sh_.uiAlive = false;
        sh_.wantOpen = false;
        sh_.parked = true;
    }
}

void App::session(bool& menusBuilt) {
    audioOk_ = audio_.open();
    if (!menusBuilt) { buildMenus(); menusBuilt = true; }
    saveFile_ = (sh_.dataDir.empty() ? std::string(".") : sh_.dataDir) + "\\weedreaper_save.json";
    load();
    logic_.backToSetup();
    rebuildPreview();
    applyInstrument();
    engineChecked_ = false; askEngine_ = false;
    sh_.uiAlive = true;
    seenSuccess_ = logic_.successCounter(); seenFail_ = logic_.failCounter();
    if (const int am = sh_.autoStartMode.load(); am >= 0) {
        set_.mode = (Mode)am;
        if (const int ai = sh_.autoStartInstrument.load(); ai >= 0) { set_.instrument = (Instrument)ai; applyInstrument(); }
        rebuildPreview(); autoPending_ = true;       // dev/test: starts as soon as the host reports a ready setup
    }

    while (!g_xClicked.load() && sh_.wantOpen.load()) {
        now_ = GameAudio::steadyNow();
        beginFrame();
        pumpHost();
        if (!engineChecked_ && !host_.engineName.empty()) { engineChecked_ = true; ensureEngine(); }
        if (autoPending_ && readiness().ok()) { autoPending_ = false; startGame(); }
        logic_.update(now_);
        handleActions();
        sh_.dbgPhase = (int)logic_.phase(); sh_.dbgSuccess = (int)logic_.successCounter(); sh_.dbgFail = (int)logic_.failCounter();
        sh_.dbgBpm = logic_.bpm(); sh_.dbgStep = logic_.stepIndex();
        fx_.update(F().dt);
        flashGood_ = std::max(0.f, flashGood_ - F().dt * 2.2f);
        flashBad_ = std::max(0.f, flashBad_ - F().dt * 2.2f);
        shake_ = std::max(0.f, shake_ - F().dt * 3.f);

        BeginDrawing();
        ClearBackground(pal::bg0);
        pushCanvas();
        if (shake_ > 0) { rlTranslatef(std::sin((float)F().time * 90.f) * 7.f * shake_, std::cos((float)F().time * 77.f) * 4.f * shake_, 0.f); }
        drawBackground();
        drawBigReaper();
        fx_.draw();
        const bool inGame = logic_.phase() != Phase::Setup;
        drawHeader(inGame);
        if (!inGame) screenSetup(); else screenRun();
        drawReaperHand();                                          // in front: his fingers hold the top border
        drawFloaters();
        if (!inGame) drawEngineAsk();
        for (auto& ov : F().overlays) ov();                         // dropdown panels on top
        if (flashGood_ > 0) DrawRectangle(0, 0, (int)kW, (int)kH, alpha(pal::leaf, 0.10f * flashGood_));
        if (flashBad_ > 0)  DrawRectangle(0, 0, (int)kW, (int)kH, alpha(pal::red, 0.12f * flashBad_));
        popCanvas();

        if (sh_.hasScreenshotRequest.load() && ++shotFrames_ > 20) {      // dev/test: capture after the scene has settled
            std::string p; { std::lock_guard<std::mutex> lk(sh_.m); p = sh_.screenshotPath; }
            rlDrawRenderBatchActive();
            TakeScreenshot(p.c_str());
            sh_.hasScreenshotRequest = false; shotFrames_ = 0;
        }
        EndDrawing();
        { static double last = GetTime(); const double n = GetTime(); sh_.dbgFrameMs = sh_.dbgFrameMs.load() * 0.95f + (float)((n - last) * 1000.0) * 0.05f; last = n; }
    }
    save();
    audio_.metronomeStop();
    audio_.close();
}

} // namespace

void wr::runUi(Shared& sh) {
    auto app = std::make_unique<App>(sh);     // big object (audio voices): keep it off the thread stack
    app->run();
}
