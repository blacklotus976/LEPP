// WeedReaperGame.cpp -- host-thread side of the game.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "WeedReaperGame.h"
#include "IGraphicsInfo.h"
#include "GraphicsPayloads.h"
#include "PolyNotesTap.h"
#include "lepp_plugin.h"
#include "lepp_sdk.h"
#include <algorithm>
#include <cstring>
#include <iostream>

namespace {
constexpr const char* kPolyName = "Polyphonic notes (soundcard guitar)";
constexpr const char* kAnyName  = "Notes (any engine)";
constexpr const char* kBuiltinNotes = "Note events (SoundFont / LEPPEW)";

double steadyNow() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::string thisModulePath() {
    HMODULE h = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&thisModulePath), &h);
    char buf[MAX_PATH * 2] = {};
    GetModuleFileNameA(h, buf, (DWORD)sizeof(buf));
    return buf;
}
bool isOurs(const std::string& n) { return n == kPolyName || n == kAnyName; }
} // namespace

namespace { std::atomic<WeedReaperGame*> g_current{nullptr}; }
WeedReaperGame* WeedReaperGame::current() { return g_current.load(); }

namespace {
// The window thread is started once and never ends (the window is hidden, not
// closed -- see WeedReaperUi.cpp), so its state must never be destroyed.
wr::Shared& sharedInstance() { static wr::Shared* s = new wr::Shared(); return *s; }
std::once_flag g_threadOnce;
}

WeedReaperGame::WeedReaperGame() : m_shared(sharedInstance()) { g_current = this; }
WeedReaperGame::~WeedReaperGame() {
    shutdown();
    WeedReaperGame* me = this;
    g_current.compare_exchange_strong(me, nullptr);
}

bool WeedReaperGame::init(const std::map<std::string, std::string>&) {
    m_dllPath = thisModulePath();
    const size_t cut = m_dllPath.find_last_of("\\/");
    m_dataDir = cut == std::string::npos ? "." : m_dllPath.substr(0, cut);
    startReader();
    return true;
}

void WeedReaperGame::startReader() {
    if (m_readerRun.exchange(true)) return;
    m_reader = std::thread([this] {
        while (m_readerRun.load(std::memory_order_relaxed)) {
            { std::lock_guard<std::mutex> lk(m_readMx); readCache(); }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    });
}
void WeedReaperGame::stopReader() {
    m_readerRun = false;
    if (m_reader.joinable()) m_reader.join();
}

void WeedReaperGame::setGraphicsInfo(IGraphicsInfo* gi) {
    std::lock_guard<std::mutex> lk(m_readMx);
    m_gi = gi;
    m_seq = gi ? gi->lastSeq() : 0;                    // never replay history
    m_noteEvents = 0;
}

bool WeedReaperGame::createScreen() {
    m_shared.dataDir = m_dataDir;
    m_shared.quit = false;
    m_shared.uiAlive = true;                           // visible from the moment it starts opening
    std::call_once(g_threadOnce, [this] {
        wr::Shared* sh = &m_shared;
        std::thread([sh] { wr::runUi(*sh); }).detach();
    });
    m_shared.wantOpen = true;
    return true;
}

void WeedReaperGame::destroyScreen() {
    m_shared.wantOpen = false;
    for (int i = 0; i < 100 && !m_shared.parked.load() && m_shared.uiAlive.load(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    releaseDueNotes(true);
}

void WeedReaperGame::shutdown() {
    stopReader();
    destroyScreen();
    // put the GraphicsInfo selection back the way we found it (best effort)
    if (LeppRuntime* host = lepp_game_host()) {
        const std::string cur = lepp_graphics_info_impl(host);
        if (m_havePrev && isOurs(cur)) {
            lepp_set_graphics_info_impl(host, isOurs(m_prevImpl) ? "None" : m_prevImpl.c_str());
            lepp_set_graphics_info_enabled(host, m_prevEnabled && !isOurs(m_prevImpl) ? 1 : 0);
            lepp_reapply_graphics(host);
        }
    }
    m_havePrev = false;
    { std::lock_guard<std::mutex> lk(m_readMx); m_gi = nullptr; }
}

// ── host thread, once per LEPP Control frame ─────────────────────────────
void WeedReaperGame::tick() {
    registerComponents();
    processOutbox();
    autoSetup();
    applyGraphics();
    updateStatus();
    releaseDueNotes(false);
}

void WeedReaperGame::registerComponents() {
    if (m_registered) return;
    LeppRuntime* host = lepp_game_host();
    if (!host || m_dllPath.empty()) return;
    // The GraphicsInfo implementations live in this same DLL; hand them to the
    // host so the GRAPHICSINFO row can list and select them.
    lepp_register_plugin(host, LEPP_KIND_GRAPHICS_INFO, kPolyName, m_dllPath.c_str(), kPolyName);
    lepp_register_plugin(host, LEPP_KIND_GRAPHICS_INFO, kAnyName,  m_dllPath.c_str(), kAnyName);
    m_registered = true;
}

void WeedReaperGame::processOutbox() {
    std::vector<wr::UiRequest> reqs;
    { std::lock_guard<std::mutex> lk(m_shared.m); reqs.swap(m_shared.outbox); }
    for (auto& r : reqs) {
        switch (r.type) {
        case wr::UiRequest::SetInstrument:
            if (m_instrument != r.instrument) { m_instrument = r.instrument; m_applyWanted = true; m_setupWanted = true; m_setupTries = 0; }
            break;
        case wr::UiRequest::SetGraphicsOverride:
            if (m_override != r.text) { m_override = r.text; m_applyWanted = true; }
            break;
        case wr::UiRequest::SetEngine:
            if (LeppRuntime* host = lepp_game_host()) {
                if (r.text != lepp_current_music_engine(host)) {
                    prepareGraphicsFor(host, r.text);
                    if (!lepp_set_music_engine(host, r.text.c_str())) std::cerr << "[WeedReaper] engine '" << r.text << "': " << lepp_last_error(host) << std::endl;
                    m_applyWanted = true;
                }
            }
            break;
        case wr::UiRequest::SetSensitivity:
            wr::g_sensitivity.store(r.value);
            break;
        case wr::UiRequest::PlayNotes:
            if (m_sink) {
                const double t = steadyNow();
                for (int m : r.midi) {
                    const std::string n = wr::midiToNoteName(m);
                    m_sink(n, true, 0.8f, 0);
                    m_pendingOff.push_back({ t + r.dur, n });
                }
            }
            break;
        case wr::UiRequest::StopNotes:
            releaseDueNotes(true);
            break;
        }
    }
}

void WeedReaperGame::releaseDueNotes(bool all) {
    if (m_pendingOff.empty()) return;
    const double t = steadyNow();
    for (size_t i = 0; i < m_pendingOff.size();) {
        if (all || m_pendingOff[i].at <= t) {
            if (m_sink) m_sink(m_pendingOff[i].name, false, 0.0f, 0);
            m_pendingOff.erase(m_pendingOff.begin() + (long)i);
        } else ++i;
    }
}

// Puts LEPP Control into the state this instrument needs, through lepp.dll:
// guitar = IdentityForwardEngine + the sound-card input; piano = any input
// (the keyboard hook if none is on). The control panel mirrors the real state.
// The GraphicsInfo must be selected (and on) BEFORE the engine changes, otherwise the
// engine is rebuilt with the old feed and the runtime turns GraphicsInfo off ("cannot tap").
std::string WeedReaperGame::desiredGraphicsFor(const std::string& engine) const {
    if (!m_override.empty()) return m_override;
    if (m_instrument == wr::Instrument::Guitar) return kPolyName;
    return (engine == "SoundFontEngine" || engine == "LEPPEW") ? kBuiltinNotes : kAnyName;
}
void WeedReaperGame::prepareGraphicsFor(LeppRuntime* host, const std::string& engine) {
    const std::string want = desiredGraphicsFor(engine);
    if (!m_havePrev) { m_havePrev = true; m_prevImpl = lepp_graphics_info_impl(host); m_prevEnabled = lepp_graphics_info_enabled(host) != 0; }
    lepp_set_graphics_info_impl(host, want.c_str());
    lepp_set_graphics_info_enabled(host, 1);
}

void WeedReaperGame::autoSetup() {
    LeppRuntime* host = lepp_game_host();
    if (!host || !m_registered || !m_setupWanted) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - m_lastSetup < std::chrono::milliseconds(600)) return;
    m_lastSetup = now;
    const std::string in = lepp_current_input(host), en = lepp_current_music_engine(host);
    bool done = true;
    if (m_instrument == wr::Instrument::Guitar) {
        if (en != "IdentityForwardEngine") { prepareGraphicsFor(host, "IdentityForwardEngine"); lepp_set_music_engine(host, "IdentityForwardEngine"); done = false; m_applyWanted = true; }
        if (in != "GuitarInputCapture" && in != "WasapiGuitarInput") { lepp_set_input(host, "GuitarInputCapture"); done = false; }
    } else if (in.empty() || in == "None") {
        lepp_set_input(host, "NativeKeyboardHook"); done = false;
    }
    if (done || ++m_setupTries >= 4) m_setupWanted = false;
}

// Which GraphicsInfo should feed the game right now? Guitar -> the polyphonic
// analyser. Piano -> the built-in note tap when the engine is one it supports,
// else the any-engine tap. The player can override this in the game's settings.
void WeedReaperGame::applyGraphics() {
    LeppRuntime* host = lepp_game_host();
    if (!host || !m_registered) return;
    const std::string engine = lepp_current_music_engine(host);
    if (engine != m_lastEngine) { m_lastEngine = engine; m_applyWanted = true; }

    const std::string desired = desiredGraphicsFor(engine);

    const std::string cur = lepp_graphics_info_impl(host);
    const bool enabled = lepp_graphics_info_enabled(host) != 0;
    const bool correct = (cur == desired) && enabled;
    if (correct) { m_applyWanted = false; m_lastDesired = desired; return; }
    if (!m_applyWanted && desired == m_lastDesired) {
        // someone changed it from LEPP Control while the game is open: respect that for a moment
        // (the game's own selection wins again the next time the instrument / override / engine changes)
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - m_lastApply < std::chrono::milliseconds(800)) return;      // never thrash the engine
    m_lastApply = now;
    if (!m_havePrev) { m_havePrev = true; m_prevImpl = cur; m_prevEnabled = enabled; }
    lepp_set_graphics_info_impl(host, desired.c_str());
    lepp_set_graphics_info_enabled(host, 1);
    lepp_reapply_graphics(host);
    m_lastDesired = desired;
    m_applyWanted = false;
}

void WeedReaperGame::readCache() {
    if (!m_gi) return;
    const auto* blob = m_gi->readSince(m_seq);
    if (!blob || !blob->data || blob->totalBytes == 0) { if (blob && blob->newestSeq > m_seq) m_seq = blob->newestSeq; return; }
    const std::string impl = [&] { LeppRuntime* h = lepp_game_host(); return h ? std::string(lepp_graphics_info_impl(h)) : std::string(); }();
    m_polyActive = (impl == kPolyName);

    const uint8_t* p = static_cast<const uint8_t*>(blob->data);
    const uint8_t* end = p + blob->totalBytes;
    std::vector<wr::HeardNote> out;
    uint64_t lastSeq = m_seq;
    while (p + 20 <= end) {
        uint64_t seq, tsUs; uint32_t bytes;
        std::memcpy(&seq, p, 8); p += 8;
        std::memcpy(&tsUs, p, 8); p += 8;
        std::memcpy(&bytes, p, 4); p += 4;
        if (p + bytes > end) break;
        lastSeq = seq;
        if (bytes == sizeof(NoteEventPayload)) {
            NoteEventPayload n{};
            std::memcpy(&n, p, sizeof(n));
            char name[sizeof(n.name) + 1] = {};
            std::memcpy(name, n.name, sizeof(n.name));
            const int midi = wr::noteNameToMidi(name);
            if (midi >= 0) {
                wr::HeardNote h;
                h.midi = midi; h.on = n.isOn != 0;
                h.strength = m_polyActive ? n.velocity : 1.0f;      // the analyser reports confidence; note taps report velocity
                h.t = (double)tsUs * 1e-6;                          // same steady clock the game uses
                out.push_back(h);
                ++m_noteEvents;
            }
        } else if (bytes == sizeof(wr::ScopePayload)) {
            wr::ScopePayload sp; std::memcpy(&sp, p, sizeof(sp));
            if (sp.magic == wr::kScopeMagic) std::memcpy(m_scope, sp.v, sizeof(m_scope));
        } else if (bytes == sizeof(wr::LevelPayload)) {
            wr::LevelPayload lv; std::memcpy(&lv, p, sizeof(lv));
            if (lv.magic == wr::kLevelMagic) { m_lastRms = lv.rms; m_lastLevelT = (double)tsUs * 1e-6; }
        }
        p += bytes;
    }
    m_seq = std::max(lastSeq, blob->newestSeq);
    if (!out.empty()) {
        std::lock_guard<std::mutex> lk(m_shared.m);
        for (auto& h : out) m_shared.inbox.push_back(h);
        if (m_shared.inbox.size() > 4096) m_shared.inbox.erase(m_shared.inbox.begin(), m_shared.inbox.begin() + 2048);
    }
}

void WeedReaperGame::updateStatus() {
    wr::HostStatus s;
    LeppRuntime* host = lepp_game_host();
    s.hostAlive = host != nullptr;
    if (host) {
        s.engineName = lepp_current_music_engine(host);
        s.inputName = lepp_current_input(host);
        s.graphicsImpl = lepp_graphics_info_impl(host);
        s.graphicsOn = lepp_graphics_info_enabled(host) != 0;
        const size_t n = lepp_graphics_info_impl_count();
        for (size_t i = 0; i < n; ++i) if (const char* nm = lepp_graphics_info_impl_name(i)) s.graphicsChoices.push_back(nm);
    }
    s.attached = m_gi != nullptr;
    { std::lock_guard<std::mutex> lk(m_readMx); std::memcpy(s.scope, m_scope, sizeof(s.scope)); s.inputRms = m_lastRms; s.lastLevelT = m_lastLevelT; s.noteEvents = m_noteEvents; s.attached = m_gi != nullptr; }
    s.engineCanPlay = s.engineName != "IdentityForwardEngine";

    const double now = steadyNow();
    if (!host) s.hint = "Open this game from LEPP Control (GAME row) so it can read your playing.";
    else if (!s.attached) s.hint = "Connecting the GraphicsInfo feed...";
    else if (s.inputName.empty() || s.inputName == "None")
        s.hint = "This game has no input of its own. Turn an INPUT MODE on in LEPP Control: " +
                 std::string(m_instrument == wr::Instrument::Guitar ? "GuitarInputCapture (your sound card)." : "NativeKeyboardHook or MIDI.");
    else if (m_instrument == wr::Instrument::Guitar) {
        if (!m_polyActive) s.hint = "Guitar mode wants the 'Polyphonic notes (soundcard guitar)' GraphicsInfo.";
        else if (now - m_lastLevelT > 1.5) s.hint = "No guitar signal. In LEPP Control set INPUT MODE to GuitarInputCapture (your sound card).";
        else if (m_lastRms < 0.0008f) s.hint = "Guitar signal is very quiet - raise your interface gain or the MIC SENSITIVITY here.";
    } else {
        if (!s.engineCanPlay) s.hint = "The IdentityForwardEngine plays audio, not notes: pick SoundFontEngine or LEPPEW for piano.";
    }
    std::lock_guard<std::mutex> lk(m_shared.m);
    m_shared.status = std::move(s);
}
