#include "MidiInputHandlerLight.h"
#include "ImGuiPanel.h"          // for the panel base class
#include "imgui.h"
#include <iostream>
#include <map>
#include <any>
#include <algorithm>




// ── ImGui panel for MidiInputHandler ──────────────────────────────────────────
class MidiInputPanel : public ImGuiPanel {
public:
    explicit MidiInputPanel(MidiInputHandler* h) : m_handler(h) {
        refreshPorts();
    }

protected:
    void onFrame(ImGuiIO&, int W, int H) override {
        ImGui::Text("MIDI Input Settings");
        ImGui::Separator();

        // ── Port selection ──────────────────────────────────────────────────
        ImGui::Text("Available ports:");
        if (ImGui::Button("Refresh")) refreshPorts();

        int currentPort = m_handler ? m_handler->getPortIndex() : -1;
        int selected = currentPort;
        if (ImGui::Combo("Port", &selected, m_portCStrs.data(), (int)m_portCStrs.size())) {
            if (m_handler) m_handler->setPortIndex(selected);
        }

        // ── Raw mode toggle ──────────────────────────────────────────────────
        bool raw = m_handler ? m_handler->getRawMode() : false;
        if (ImGui::Checkbox("Send raw MIDI numbers (0-127)", &raw)) {
            if (m_handler) m_handler->setRawMode(raw);
        }
        ImGui::TextColored(ImVec4(0.6f,0.6f,0.6f,1),
            "If ON: note numbers are 0-127. If OFF: mapped to 21-108 (piano range).");

        // ── Info ─────────────────────────────────────────────────────────────
        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.5f,0.5f,0.5f,1),
            "Changes take effect immediately. MIDI callback is lock‑free.");
    }

    void onClose() {
        if (m_handler) m_handler->onScreenClosed();
    }

private:
    void refreshPorts() {
        m_ports = MidiInputHandler::getAvailablePorts();
        m_portCStrs.clear();
        for (auto& p : m_ports) m_portCStrs.push_back(p.c_str());
    }

    MidiInputHandler* m_handler;
    std::vector<std::string> m_ports;
    std::vector<const char*> m_portCStrs;
};

MidiInputHandler::MidiInputHandler() = default;
MidiInputHandler::~MidiInputHandler() = default;

// ─── IVisualizable ──────────────────────────────────────────────────────────
bool MidiInputHandler::createScreen() {
    if (m_panel) return false;
    m_panel = std::make_unique<MidiInputPanel>(this);
    m_panel->start("MIDI Input Settings", 400, 200);
    return true;
}

void MidiInputHandler::destroyScreen() {
    if (m_panel) {
        m_panel->stop();
        m_panel.reset();
    }
}

// ─── UI access (thread‑safe) ──────────────────────────────────────────────
int MidiInputHandler::getPortIndex() const {
    std::lock_guard<std::mutex> lock(m_uiMutex);
    return m_uiPortIndex;
}

void MidiInputHandler::setPortIndex(int port) {
    {
        std::lock_guard<std::mutex> lock(m_uiMutex);
        m_uiPortIndex = port;
        m_portIndex = port;   // update the real‑time member
    }
    if (m_started) { stop(); start(); }   // a new port takes effect at once
    // If the handler is already running, we should restart the MIDI stream.
    // For simplicity, we'll let the user manually restart via the engine.
    // We could call stop() and start() here, but that might be disruptive.
    // We'll just update the index; the next start() will use it.
}

bool MidiInputHandler::getRawMode() const {
    return m_rawMode.load();
}

void MidiInputHandler::setRawMode(bool raw) {
    m_rawMode.store(raw);
}



// ---------- static port listing ----------
std::vector<std::string> MidiInputHandler::getAvailablePorts() {
    std::vector<std::string> ports;
    try {
        RtMidiIn midiIn;
        unsigned int n = midiIn.getPortCount();
        for (unsigned int i = 0; i < n; ++i) {
            ports.push_back(midiIn.getPortName(i));
        }
    } catch (...) {}
    return ports;
}

// ---------- MIDI callback ----------
void MidiInputHandler::midiCallback(double /*deltatime*/,
                                    std::vector<unsigned char>* msg,
                                    void* userData) {
    if (!msg || msg->empty()) return;
    auto* handler = static_cast<MidiInputHandler*>(userData);
    if (handler->m_blocked.load()) return;
    if (msg->size() >= 3) {   // the screen sees everything the port sends
        const unsigned char st = msg->at(0) & 0xF0;
        char line[48]; line[0] = 0;
        if (st == 0x90 || st == 0x80) {
            const bool on = st == 0x90 && msg->at(2) > 0;
            handler->m_keyLevel[msg->at(1) & 127].store(on ? msg->at(2) : 0, std::memory_order_relaxed);
            static const char* nn[] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
            sprintf_s(line, "%s %s%d  vel %d", on ? "ON " : "OFF", nn[msg->at(1) % 12], msg->at(1) / 12 - 1, msg->at(2));
        } else if (st == 0xB0) {
            const int cc = msg->at(1);
            if (cc == 64 || cc == 66 || cc == 67) handler->m_pedals[cc == 64 ? 0 : cc == 66 ? 1 : 2].store(msg->at(2) >= 64, std::memory_order_relaxed);
            sprintf_s(line, "CC %d = %d", cc, msg->at(2));
        }
        if (line[0]) {
            std::lock_guard<std::mutex> lock(handler->m_uiMutex);
            handler->m_log.push_front(line);
            if (handler->m_log.size() > 10) handler->m_log.pop_back();
        }
    }
    if (!handler->m_noteCallback) return;

    unsigned char status = msg->at(0) & 0xF0;
    int pitch = 0, velocity = 0, cc = 0;

    if (status == 0x90 || status == 0x80) { // Note On / Off
        if (msg->size() < 3) return;
        pitch = msg->at(1);
        velocity = msg->at(2);
        bool down = (status == 0x90 && velocity > 0);
        int noteId = pitch;   // default: raw
        if (!handler->m_rawMode.load()) {
            // Keep to the piano range (21-108). The number is already the pitch:
            // the layers name it directly, so adding to it played every note 21 up.
            noteId = std::clamp(pitch, 21, 108);
        }
        handler->m_noteCallback(noteId, down, velocity);
    }
    else if (status == 0xB0) { // Control Change (pedals)
        if (msg->size() < 3) return;
        cc = msg->at(1);
        int val = msg->at(2);
        bool down = (val >= 64);
        if (cc == 64)       handler->m_noteCallback(-1, down, val);
        else if (cc == 66)  handler->m_noteCallback(-2, down, val);
        else if (cc == 67)  handler->m_noteCallback(-3, down, val);
    }
}

// ---------- public methods ----------
bool MidiInputHandler::init(const std::map<std::string, std::string>& params) {
    // Expect "port" parameter
    auto it = params.find("port");
    if (it != params.end()) {
        try { m_portIndex = std::stoi(it->second); }
        catch (...) { m_portIndex = -1; }
    }
    m_uiPortIndex = m_portIndex;
    return true;
}

void MidiInputHandler::start() {
    if (m_midiIn) return; // already started
    m_started = true;
    try {
        m_midiIn = new RtMidiIn();
        if (m_portIndex >= 0 && m_portIndex < (int)m_midiIn->getPortCount()) {
            m_midiIn->openPort(m_portIndex);
            m_midiIn->setCallback(&MidiInputHandler::midiCallback, this);
            m_midiIn->ignoreTypes(false, false, false);
        }
    } catch (...) {
        delete m_midiIn;
        m_midiIn = nullptr;
    }
}

void MidiInputHandler::stop() {
    for (auto& k : m_keyLevel) k.store(0, std::memory_order_relaxed);   // a new port must not inherit held keys
    if (m_midiIn) {
        if (m_midiIn->isPortOpen()) {
            m_midiIn->cancelCallback();
            m_midiIn->closePort();
        }
        delete m_midiIn;
        m_midiIn = nullptr;
    }
}

void MidiInputHandler::setNoteOnCallback(
    std::function<void(int, bool, int)> cb) {
    m_noteCallback = std::move(cb);
}

void MidiInputHandler::setBlocked(bool blocked) {
    m_blocked.store(blocked);
}

void MidiInputHandler::shutdown() {
    stop();
}

// MidiInputHandler.cpp
std::any MidiInputHandler::passInfo() const {
    std::map<std::string, std::any> info;
    info["available_ports"] = getAvailablePorts();
    info["current_port"] = m_portIndex;
    return info;
}

// ─── Raylib screen: lepp_fxui.exe "midi" ─────────────────────────────────────
bool MidiInputHandler::createRaylibScreen() {
    using namespace fxpanel;
    auto ports = std::make_shared<std::vector<std::string>>(getAvailablePorts());
    std::vector<Row> rows = {
        toggle("RAW 0-127", "MIDI", [this] { return getRawMode() ? 1.f : 0.f; }, [this](float v) { setRawMode(v > 0.5f); }),
    };
    return open(m_ui, this, "midi", "LEPP MIDI", std::move(rows),
        [this, ports](fxui::Shared& s) {
            for (int n = 0; n < 128; ++n) s.keyLevel[n] = m_keyLevel[(size_t)n].load(std::memory_order_relaxed);
            for (int p = 0; p < 3; ++p) s.pedals[p] = m_pedals[(size_t)p].load(std::memory_order_relaxed);
            s.textCount = std::min<int>((int)ports->size(), 12);
            for (int i = 0; i < s.textCount; ++i) copyText(s.text[i], sizeof(s.text[i]), (*ports)[(size_t)i]);
            s.textSelected = getPortIndex();
            std::lock_guard<std::mutex> lock(m_uiMutex);
            s.logCount = (int)m_log.size();
            for (int i = 0; i < s.logCount; ++i) copyText(s.log[i], sizeof(s.log[i]), m_log[(size_t)i]);
        },
        [this, ports](const fxui::Cmd& c) {
            if (c.kind == fxui::MidiPort) setPortIndex(c.a);
            else if (c.kind == fxui::MidiRefresh) *ports = getAvailablePorts();
            else if (c.kind == fxui::MidiNote) {   // a key clicked on the screen
                const bool down = c.f > 0.5f;
                m_keyLevel[(size_t)(c.a & 127)].store(down ? 110 : 0, std::memory_order_relaxed);
                if (m_noteCallback) m_noteCallback(c.a, down, down ? 110 : 0);
            }
        });
}
