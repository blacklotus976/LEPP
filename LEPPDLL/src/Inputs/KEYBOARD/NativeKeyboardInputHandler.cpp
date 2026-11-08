#include "NativeKeyboardInputHandler.h"
#include <algorithm>
#include <map>
#include <string>
#include <cctype>
#include <vector>
#include <iostream>
static NativeKeyboardInputHandler* g_activeHandler = nullptr;


// ── ImGui panel for NativeKeyboardInputHandler ──────────────────────────────
class NativeKeyboardPanel : public ImGuiPanel {
public:
    explicit NativeKeyboardPanel(NativeKeyboardInputHandler* h) : m_handler(h) {
        if (m_handler) m_editMap = m_handler->getKeyMapping();
    }

protected:
    void onFrame(ImGuiIO&, int W, int H) override {
        ImGui::Text("Native Keyboard Mapping");
        ImGui::Separator();

        // Refresh mapping if it changed externally (e.g. by the handler)
        if (m_handler && m_editMap != m_handler->getKeyMapping()) {
            m_editMap = m_handler->getKeyMapping();
        }

        if (ImGui::BeginTable("MapTable", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 80);
            ImGui::TableSetupColumn("Note Name", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();

            for (auto& pair : m_editMap) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Text("%s", pair.first.c_str());
                ImGui::TableSetColumnIndex(1);
                char buf[32];
                strncpy_s(buf, pair.second.c_str(), 31);
                // Use EnterReturnsTrue to avoid constant callbacks on every keystroke
                if (ImGui::InputText(("##" + pair.first).c_str(), buf, 32, ImGuiInputTextFlags_EnterReturnsTrue)) {
                    pair.second = buf;
                }
            }
            ImGui::EndTable();
        }

        // Apply button – updates the handler atomically
        if (ImGui::Button("Apply Changes")) {
            if (m_handler) m_handler->updateKeyMapping(m_editMap);
        }
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.6f,0.6f,0.6f,1), "Changes take effect immediately.");
    }

    void onClose()  {
        if (m_handler) m_handler->onScreenClosed();
    }

private:
    NativeKeyboardInputHandler* m_handler;
    std::map<std::string, std::string> m_editMap;
};



NativeKeyboardInputHandler::NativeKeyboardInputHandler() = default;
NativeKeyboardInputHandler::~NativeKeyboardInputHandler() = default;

// ---------- static VK lookup table ----------
static std::unordered_map<std::string, int> stringToVk = {
    {"A", 0x41}, {"B", 0x42}, {"C", 0x43}, {"D", 0x44}, {"E", 0x45},
    {"F", 0x46}, {"G", 0x47}, {"H", 0x48}, {"I", 0x49}, {"J", 0x4A},
    {"K", 0x4B}, {"L", 0x4C}, {"M", 0x4D}, {"N", 0x4E}, {"O", 0x4F},
    {"P", 0x50}, {"Q", 0x51}, {"R", 0x52}, {"S", 0x53}, {"T", 0x54},
    {"U", 0x55}, {"V", 0x56}, {"W", 0x57}, {"X", 0x58}, {"Y", 0x59},
    {"Z", 0x5A},
    {"0", 0x30}, {"1", 0x31}, {"2", 0x32}, {"3", 0x33}, {"4", 0x34},
    {"5", 0x35}, {"6", 0x36}, {"7", 0x37}, {"8", 0x38}, {"9", 0x39},
    {"SPACE", VK_SPACE}, {"SHIFT", VK_SHIFT}, {"CTRL", VK_CONTROL},
    {"TAB", VK_TAB}, {"ALT", VK_MENU}, {"ENTER", VK_RETURN},
    {"ESC", VK_ESCAPE}, {"BACKSPACE", VK_BACK},
    {"UP", VK_UP}, {"DOWN", VK_DOWN}, {"LEFT", VK_LEFT}, {"RIGHT", VK_RIGHT},
    {",", VK_OEM_COMMA}, {".", VK_OEM_PERIOD}, {"/", VK_OEM_2},
    {";", VK_OEM_1}, {"'", VK_OEM_7}, {"[", VK_OEM_4}, {"]", VK_OEM_6},
    {"-", VK_OEM_MINUS}, {"=", VK_OEM_PLUS}, {"\\", VK_OEM_5}, {"`", VK_OEM_3}
};

// ---------- helper: note name -> integer ID ----------
static int noteNameToId(const std::string& note) {
    if (note == "sustain")      return -1;
    if (note == "sostenuto")    return -2;
    if (note == "soft")         return -3;

    std::string clean = note;
    if (clean.find("note_") == 0) clean = clean.substr(5);
    clean.erase(std::remove_if(clean.begin(), clean.end(),
                [](unsigned char c) { return std::isspace(c); }), clean.end());
    std::vector<std::string> names = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    std::string pitch, oct;
    if (clean.length() >= 2) {
        if (clean[1] == '#') { pitch = clean.substr(0,2); oct = clean.substr(2); }
        else                 { pitch = clean.substr(0,1); oct = clean.substr(1); }
    }
    int octave = 4;
    try { if (!oct.empty()) octave = std::stoi(oct); } catch(...) {}
    int noteIndex = 0;
    for (size_t i = 0; i < names.size(); ++i) if (names[i] == pitch) { noteIndex = i; break; }
    return (octave + 1) * 12 + noteIndex;
}

// ---------- hook procedure ----------
LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION)
        return CallNextHookEx(nullptr, nCode, wParam, lParam);

    auto* self = g_activeHandler;
    if (!self || self->blocked.load())
        return CallNextHookEx(nullptr, nCode, wParam, lParam);

    auto* p = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
    DWORD vk = p->vkCode;
    bool down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);

    if (down) {
        // ignore auto‑repeat (key already marked as pressed)
        if (self->m_pressedKeys.count(vk)) return CallNextHookEx(nullptr, nCode, wParam, lParam);
        self->m_pressedKeys.insert(vk);
    } else {
        // key released – remove from set only if it was there
        if (!self->m_pressedKeys.erase(vk)) return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }


    self->m_capDown[vk & 255].store(down ? 1 : 0, std::memory_order_relaxed);
    auto it = self->vkToNote.find(vk);
    if (it != self->vkToNote.end() && self->noteCallback) {
        self->noteCallback(it->second, down, down ? 127 : 0);
    }

    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

// ---------- public methods ----------
bool NativeKeyboardInputHandler::init(const std::map<std::string, std::string>& params) {
    m_keyMapping = params;
    buildVkMap(params);
    std::cout << "[Handler] Mapped " << vkToNote.size() << " keys" << std::endl;
    return true;
}

std::any NativeKeyboardInputHandler::passInfo() const {
    return m_keyMapping;
}

void NativeKeyboardInputHandler::buildVkMap(const std::map<std::string, std::string>& keyToNote) {
    vkToNote.clear();
    for (auto& n : m_capNote) n.store(-999, std::memory_order_relaxed);
    for (const auto& [keyStr, noteName] : keyToNote) {
        // Config names are "Space", "Shift"...; the table is upper case.
        std::string upper = keyStr;
        std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return (char)std::toupper(c); });
        auto it = stringToVk.find(upper);
        if (it == stringToVk.end()) continue;
        int id = noteNameToId(noteName);
        auto assign = [&](int vk) { vkToNote[vk] = id; m_capNote[vk & 255].store(id, std::memory_order_relaxed); };
        assign(it->second);
        // The hook reports left/right modifiers, never the generic code.
        if (it->second == VK_SHIFT)   { assign(VK_LSHIFT); assign(VK_RSHIFT); }
        if (it->second == VK_CONTROL) { assign(VK_LCONTROL); assign(VK_RCONTROL); }
        if (it->second == VK_MENU)    { assign(VK_LMENU); assign(VK_RMENU); }
    }
}

void NativeKeyboardInputHandler::start() {
    if (running.load()) return;
    running.store(true);
    g_activeHandler = this;
    m_hook = SetWindowsHookEx(WH_KEYBOARD_LL, LowLevelKeyboardProc, NULL, 0);
    if (!m_hook) std::cout << "[Hook] FAILED to install hook\n";
    else         std::cout << "[Hook] installed (m_hook=" << m_hook << ")\n";
}

void NativeKeyboardInputHandler::stop() {
    if (!running.load()) return;
    if (m_hook) { UnhookWindowsHookEx(m_hook); m_hook = nullptr; }
    g_activeHandler = nullptr;
    running.store(false);
}

void NativeKeyboardInputHandler::setNoteOnCallback(
    std::function<void(int, bool, int)> cb) { noteCallback = cb; }

void NativeKeyboardInputHandler::setBlocked(bool b) { blocked.store(b); }
void NativeKeyboardInputHandler::shutdown() { stop(); }





// ─── IVisualizable ──────────────────────────────────────────────────────────
bool NativeKeyboardInputHandler::createScreen() {
    if (m_panel) return false;   // already open
    m_panel = std::make_unique<NativeKeyboardPanel>(this);
    m_panel->start("Native Keyboard Mapping", 600, 400);
    return true;
}

void NativeKeyboardInputHandler::destroyScreen() {
    if (m_panel) {
        m_panel->stop();
        m_panel.reset();
    }
}


// ─── UI access (thread‑safe) ──────────────────────────────────────────────
const std::map<std::string, std::string>& NativeKeyboardInputHandler::getKeyMapping() const {
    std::lock_guard<std::mutex> lock(m_mapMutex);
    return m_keyMapping;
}


void NativeKeyboardInputHandler::updateKeyMapping(const std::map<std::string, std::string>& newMap) {
    {
        std::lock_guard<std::mutex> lock(m_mapMutex);
        m_keyMapping = newMap;
    }
    // Rebuild the VK map from the new mapping
    vkToNote.clear();
    buildVkMap(newMap);
}


// ─── Raylib screen: lepp_fxui.exe "keys" ─────────────────────────────────────
bool NativeKeyboardInputHandler::createRaylibScreen() {
    return fxpanel::open(m_ui, this, "keys", "LEPP Keyboard", {},
        [this](fxui::Shared& s) {
            int held[128] = {};
            for (int vk = 0; vk < 256; ++vk) {
                const int on = m_capDown[(size_t)vk].load(std::memory_order_relaxed);
                const int note = m_capNote[(size_t)vk].load(std::memory_order_relaxed);
                s.capDown[vk] = on; s.capNote[vk] = note;
                if (on && note >= 0 && note < 128) held[note] = 127;
                if (note < 0 && note >= -3) s.pedals[-note - 1] = on;
            }
            for (int n = 0; n < 128; ++n) s.keyLevel[n] = held[n];
        },
        [this](const fxui::Cmd& c) {
            if (c.kind == fxui::KeyNote) {          // a key clicked with the mouse: a = VK or 0, b = note, f = down
                const bool down = c.f > 0.5f;
                if (c.a > 0 && c.a < 256) m_capDown[(size_t)c.a].store(down ? 1 : 0, std::memory_order_relaxed);
                if (noteCallback) noteCallback(c.b, down, down ? 110 : 0);
            } else if (c.kind == fxui::KeyBind) {   // a = VK, b = note
                std::map<std::string, std::string> map;
                { std::lock_guard<std::mutex> lock(m_mapMutex); map = m_keyMapping; }
                std::string keyName;
                int vk = c.a;
                if (vk == VK_LSHIFT || vk == VK_RSHIFT) vk = VK_SHIFT;
                if (vk == VK_LCONTROL || vk == VK_RCONTROL) vk = VK_CONTROL;
                if (vk == VK_LMENU || vk == VK_RMENU) vk = VK_MENU;
                for (const auto& kv : stringToVk) if (kv.second == vk) keyName = kv.first;
                if (keyName.empty()) return;
                static const char* nn[] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
                map[keyName] = std::string("note_") + nn[c.b % 12] + std::to_string(c.b / 12 - 1);
                updateKeyMapping(map);
            }
        });
}
