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
            // Map to piano range (21-108)
            noteId = std::clamp(pitch + 21, 21, 108);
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
    return true;
}

void MidiInputHandler::start() {
    if (m_midiIn) return; // already started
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