// ControlPanel.cpp -- LEPP Control's UI, built on lepp.dll's C API only.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <shellapi.h>
#include <commdlg.h>
#include <shobjidl.h>

// DbgHelp is used only to walk the stack for the error-report path below.
// It initialises lazily on first use and stays initialised for the life of
// the process. Available in every Windows SDK; no additional dependency.
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#include <sstream>
#include <iomanip>

#include "ControlPanel.h"
#include "ControlConfig.h"
#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <iostream>

namespace {

// A discovery list (lepp_xxx_count / lepp_xxx_name) as a vector.
std::vector<std::string> nameList(size_t (*count)(void), const char* (*name)(size_t)) {
    std::vector<std::string> out;
    const size_t n = count();
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) out.emplace_back(name(i));
    return out;
}

const char* kindName(int kind) {
    switch (kind) {
        case kKindEngine:       return "Music engine";
        case kKindAudioApi:     return "Audio API";
        case kKindInput:        return "Input handler";
        case kKindEffect:       return "Sound effect";
        case kKindLayer:        return "Translation layer";
        case kKindGame:         return "Game";
        case kKindGraphicsInfo: return "GraphicsInfo";
    }
    return "Component";
}

const std::string kVst3Prefix = "VST3: ";

bool pathExists(const std::string& p) {
    return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// Saved VST3s of one kind (1 instrument, 4 effect) as dropdown entries.
std::vector<std::string> savedVst3Entries(int kind) {
    std::vector<std::string> out;
    for (const auto& v : ControlConfig::instance().vst3Plugins)
        if (v.kind == kind) out.push_back(kVst3Prefix + v.name);
    return out;
}

// Folder picker for .vst3 bundles (a .vst3 is a folder on disk).
std::string browseForVst3Folder() {
    std::string result;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool needUninit = SUCCEEDED(hr);
    // RPC_E_CHANGED_MODE: some other COM user on this thread picked another
    // model -- the dialog still works, we just must not uninit.
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return result;

    IFileDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&dialog)))) {
        DWORD opts = 0;
        dialog->GetOptions(&opts);
        dialog->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
        dialog->SetTitle(L"Select a .vst3 plugin bundle");

        IShellItem* startFolder = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(
                L"C:\\Program Files\\Common Files\\VST3", nullptr, IID_PPV_ARGS(&startFolder)))) {
            dialog->SetFolder(startFolder);
            startFolder->Release();
        }

        if (SUCCEEDED(dialog->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR pathW = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &pathW))) {
                    int len = WideCharToMultiByte(CP_UTF8, 0, pathW, -1, nullptr, 0, nullptr, nullptr);
                    if (len > 0) {
                        std::string buf((size_t)len, '\0');
                        WideCharToMultiByte(CP_UTF8, 0, pathW, -1, buf.data(), len, nullptr, nullptr);
                        buf.resize(strlen(buf.c_str()));
                        result = buf;
                    }
                    CoTaskMemFree(pathW);
                }
                item->Release();
            }
        }
        dialog->Release();
    }
    if (needUninit) CoUninitialize();
    return result;
}

// ── Stack trace for error reports ────────────────────────────────────────
// Just enough to name the frames on the current thread. Fails gracefully
// (raw addresses) if PDBs aren't available.
std::string captureStackTrace() {
    void* frames[64] = {};
    USHORT n = CaptureStackBackTrace(0, 64, frames, nullptr);

    static bool symInit = false;
    if (!symInit) {
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
        SymInitialize(GetCurrentProcess(), nullptr, TRUE);
        symInit = true;
    }

    HANDLE process = GetCurrentProcess();
    std::ostringstream out;

    char symBuf[sizeof(SYMBOL_INFO) + MAX_SYM_NAME] = {};
    SYMBOL_INFO* sym = reinterpret_cast<SYMBOL_INFO*>(symBuf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen   = MAX_SYM_NAME;

    IMAGEHLP_LINE64 line = {};
    line.SizeOfStruct = sizeof(IMAGEHLP_LINE64);

    for (USHORT i = 0; i < n; ++i) {
        DWORD64 addr     = reinterpret_cast<DWORD64>(frames[i]);
        DWORD64 symDisp  = 0;
        DWORD   lineDisp = 0;
        out << "  [" << std::setw(2) << i << "] ";
        if (SymFromAddr(process, addr, &symDisp, sym)) {
            out << sym->Name;
            if (SymGetLineFromAddr64(process, addr, &lineDisp, &line) && line.FileName) {
                out << "   (" << line.FileName << ":" << line.LineNumber << ")";
            }
        } else {
            out << "0x" << std::hex << addr << std::dec;
        }
        out << "\n";
    }
    return out.str();
}

} // namespace


ControlPanel::ControlPanel() {
    m_rt = lepp_runtime_create();
    registerSavedComponentDlls();
}

ControlPanel::~ControlPanel() {
    // The runtime stops input, audio and the game, then frees everything.
    lepp_runtime_destroy(m_rt);
    m_rt = nullptr;
}

void ControlPanel::flushPendingDestroy() {
    lepp_runtime_flush_pending_destroy(m_rt);
}

std::string ControlPanel::lastError() const {
    return lepp_last_error(m_rt);
}

void ControlPanel::syncEngineName() {
    m_musicEngineName = lepp_current_music_engine(m_rt);
}

// ───────────────────────── VST3 ────────────────────────────────────────────

void ControlPanel::browseMusicEngineVst3() {
    std::string path = browseForVst3Folder();
    if (path.empty()) return;
    const int n = lepp_vst3_scan(path.c_str(), 1);
    if (n <= 0) { notifyMismatch(lepp_vst3_scan_error()); return; }
    // First time: the user names it once (same dialog as Browse DLL...); it is
    // saved to lepp_control.json and listed by that name from then on.
    PendingComponentDll p;
    p.vst3 = true;
    p.requested = kKindEngine;
    p.path = path;
    for (int i = 0; i < n; ++i) p.components.push_back({kKindEngine, lepp_vst3_class_name(i)});
    strncpy_s(p.name, p.components[0].name.c_str(), _TRUNCATE);
    p.open = true;
    m_pendingDll = std::move(p);
}

void ControlPanel::browseSlotEffectVst3(size_t stageIdx, size_t slotIdx) {
    std::string path = browseForVst3Folder();
    if (path.empty()) return;
    const int n = lepp_vst3_scan(path.c_str(), 2);
    if (n <= 0) { notifyMismatch(lepp_vst3_scan_error()); return; }
    PendingComponentDll p;   // named once, then remembered (see browseMusicEngineVst3)
    p.vst3 = true;
    p.requested = kKindEffect;
    p.path = path;
    p.stageIdx = stageIdx;
    p.slotIdx = slotIdx;
    for (int i = 0; i < n; ++i) p.components.push_back({kKindEffect, lepp_vst3_class_name(i)});
    strncpy_s(p.name, p.components[0].name.c_str(), _TRUNCATE);
    p.open = true;
    m_pendingDll = std::move(p);
}

// ───────────────────────── slot swaps ──────────────────────────────────────
// The runtime does the swap (and pauses component screens while it does);
// the panel only keeps the dropdown names in step and reports failures.

void ControlPanel::swapAudioAPI(const std::string& name) {
    const std::string gfx = lepp_graphics_info_impl(m_rt);
    const bool ok = lepp_set_audio_api(m_rt, name.c_str()) != 0;
    const std::string err = lastError();
    handleComponentDllFailure(kKindGraphicsInfo, gfx);
    if (!ok) {
        if (!handleComponentDllFailure(kKindAudioApi, name) &&
            !handleComponentDllFailure(kKindEngine, m_musicEngineName))
            notifyMismatch(err);
        return;
    }
    m_soundApiName = name;
}

void ControlPanel::swapEngine(const std::string& name) {
    if (name.rfind(kVst3Prefix, 0) == 0) {   // a remembered VST3 instrument
        const std::string cls = name.substr(kVst3Prefix.size());   // the user's name for it
        const Vst3Entry* v = ControlConfig::instance().findVst3(1, cls);
        if (!v) { notifyMismatch("Unknown VST3 instrument '" + cls + "'."); return; }
        if (!pathExists(v->path)) {
            const std::string path = v->path;
            ControlConfig::instance().removeVst3(1, cls);
            notifyError("'" + cls + "' could not be loaded",
                        "File not found: " + path + "\n\nIt has been removed from the list (and from lepp_control.json). "
                        "If the plugin moved, add it again with \"Browse VST3...\".", false);
            return;
        }
        swapEngineVst3(v->path, v->cls, name);
        return;
    }
    const std::string gfx = lepp_graphics_info_impl(m_rt);   // the runtime resets it if a DLL impl fails
    const bool ok = lepp_set_music_engine(m_rt, name.c_str()) != 0;
    const std::string err = lastError();
    handleComponentDllFailure(kKindGraphicsInfo, gfx);
    if (!ok) {
        if (!handleComponentDllFailure(kKindEngine, name)) notifyMismatch(err);
        return;
    }
    syncEngineName();
}

void ControlPanel::swapEngineVst3(const std::string& path, const std::string& className, const std::string& label) {
    if (!lepp_set_music_engine_vst3(m_rt, path.c_str(), className.c_str())) {
        notifyMismatch(lastError());
        return;
    }
    m_musicEngineName = label;
}

void ControlPanel::swapLayer(const std::string& name) {
    if (!lepp_set_translation_layer(m_rt, name.c_str())) {
        const std::string err = lastError();
        if (!handleComponentDllFailure(kKindLayer, name)) notifyMismatch(err);
        return;
    }
    m_translationLayerName = name;
}

void ControlPanel::swapInput(const std::string& name) {
    if (!lepp_set_input(m_rt, name.c_str())) {
        const std::string err = lastError();
        if (!handleComponentDllFailure(kKindInput, name)) notifyMismatch(err);
        return;
    }
    m_inputModeName = name;
}

// ───────────────────────── GAME ─────────────────────────────────────────────
// Every game -- built-in (MIDI Editor, DJ Mode, Guitar Visualizer) or from a
// DLL -- lives in the runtime's game slot: it wires the note sink, the active
// engine and GraphicsInfo, switches to the game's default engine, and keeps
// them current across swaps.
void ControlPanel::setActiveGame(const std::string& name) {
    if (!lepp_set_game(m_rt, name.c_str())) {
        const std::string err = lastError();
        if (!handleComponentDllFailure(kKindGame, name)) notifyMismatch(err);
        m_gameName = lepp_current_game(m_rt);
        return;
    }
    const std::string current = lepp_current_game(m_rt);
    m_gameName = current.empty() ? "None" : current;
    if (!lepp_current_music_engine_is_vst3(m_rt)) syncEngineName();   // the game may have requested an engine
}

// ───────────────────────── mismatch notification ───────────────────────────

void ControlPanel::notifyMismatch(const std::string& msg) {
    std::cerr << "[ControlPanel] " << msg << std::endl;
    m_mismatchMsg = msg;
    m_mismatchTimer = 6.0f;
}

// ───────────────────────── memory monitor ──────────────────────────────────

void ControlPanel::pollMemoryIfDue(float dt) {
    if (m_memPaused) return;
    m_memPollAccum += dt;
    if (m_memPollAccum < 1.0f) return;
    m_memPollAccum = 0.0f;

    PROCESS_MEMORY_COUNTERS pmc{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        m_procMemBytes = pmc.WorkingSetSize;
    }
}

void ControlPanel::drawMemoryTile() {
    ImGui::BeginChild("MemTile", ImVec2(240, 80), true);
    ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "Memory");
    ImGui::Separator();
    ImGui::Text("Process: %.1f MB", m_procMemBytes / (1024.0 * 1024.0));

    if (lepp_component_has_ui(m_rt, LEPP_SLOT_ENGINE)) {   // an engine is running
        const long long bytes = lepp_engine_memory_bytes(m_rt);
        if (bytes >= 0) ImGui::Text("Engine: %.2f MB", bytes / (1024.0 * 1024.0));
        else            ImGui::TextDisabled("Engine: n/a");
    }

    if (ImGui::IsWindowHovered()) {
        ImGui::SameLine();
        if (ImGui::SmallButton(m_memPaused ? ">" : "||")) m_memPaused = !m_memPaused;
    }
    ImGui::EndChild();
}

// ───────────────────────── sound-effect chain ──────────────────────────────

void ControlPanel::clearSlot(EffectSlot& slot) {
    if (slot.effectId != 0) lepp_effect_remove(m_rt, slot.effectId);
    slot.effectId = 0;
    slot.pending = false;
}

void ControlPanel::syncStageSlots(EffectStage& stage) {
    int target = stage.parallelSlots;
    if (target < 1) target = 1;
    if ((int)stage.slots.size() < target) {
        stage.slots.resize((size_t)target);
    } else if ((int)stage.slots.size() > target) {
        for (size_t i = (size_t)target; i < stage.slots.size(); ++i) clearSlot(stage.slots[i]);
        stage.slots.resize((size_t)target);
    }
    // Effects picked before any audio API ran are added once one does.
    if (lepp_get_sample_rate(m_rt) > 0)
        for (auto& slot : stage.slots)
            if (slot.pending) selectSlotEffect(slot, slot.effectName);
}

void ControlPanel::selectSlotEffect(EffectSlot& slot, const std::string& name) {
    clearSlot(slot);
    slot.effectName = name;
    slot.isVst3 = false;
    slot.vst3Path.clear();
    if (name.empty()) return;
    if (lepp_get_sample_rate(m_rt) <= 0) { slot.pending = true; return; }

    if (name.rfind(kVst3Prefix, 0) == 0) {   // a remembered VST3 effect
        const std::string cls = name.substr(kVst3Prefix.size());
        const Vst3Entry* v = ControlConfig::instance().findVst3(4, cls);
        if (v && !pathExists(v->path)) {
            const std::string path = v->path;
            ControlConfig::instance().removeVst3(4, cls);
            slot.effectName.clear();
            notifyError("'" + cls + "' could not be loaded",
                        "File not found: " + path + "\n\nIt has been removed from the list (and from lepp_control.json). "
                        "If the plugin moved, add it again with \"Browse VST3...\".", false);
            return;
        }
        const int vid = v ? lepp_effect_add_vst3_to_group(m_rt, m_chainGroup, v->path.c_str(), v->cls.c_str()) : 0;
        if (!vid) {
            slot.effectName.clear();
            notifyMismatch(v ? lastError() : "Unknown VST3 effect '" + cls + "'.");
            return;
        }
        slot.effectId = vid;
        slot.isVst3 = true;
        slot.vst3Path = v->path;
        return;
    }

    int id = lepp_effect_add_to_group(m_rt, m_chainGroup, name.c_str());
    if (!id) {
        const std::string err = lastError();
        slot.effectName.clear();
        if (!handleComponentDllFailure(kKindEffect, name)) notifyMismatch(err);
        return;
    }
    slot.effectId = id;
}

void ControlPanel::addChainStage() {
    EffectStage stage;
    stage.parallelSlots = 1;
    stage.slots.resize(1);
    chain().push_back(std::move(stage));
}

void ControlPanel::removeChainStage(size_t idx) {
    if (idx >= chain().size()) return;
    for (auto& slot : chain()[idx].slots) clearSlot(slot);
    chain().erase(chain().begin() + (std::ptrdiff_t)idx);
}

void ControlPanel::adjustParallelSlots(size_t idx, int delta) {
    if (idx >= chain().size()) return;
    int newVal = chain()[idx].parallelSlots + delta;
    if (newVal < 1) newVal = 1;
    if (newVal > 16) newVal = 16;
    chain()[idx].parallelSlots = newVal;
    syncStageSlots(chain()[idx]);
}


void ControlPanel::drawEffectChain() {
    ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "SOUND EFFECT CHAIN");
    ImGui::SameLine();
    // Which group's chain is being edited ("FX" in ENGINE GROUPS picks it too).
    ImGui::SetNextItemWidth(320);
    if (ImGui::BeginCombo("##chainGroup", groupLabel(m_chainGroup).c_str())) {
        if (ImGui::Selectable(groupLabel(0).c_str(), m_chainGroup == 0)) m_chainGroup = 0;
        for (int i = 0, n = lepp_group_count(m_rt); i < n; ++i) {
            const int id = lepp_group_id(m_rt, i);
            if (ImGui::Selectable(groupLabel(id).c_str(), m_chainGroup == id)) m_chainGroup = id;
        }
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("Effects here process only this group (e.g. the amp on the guitar, not on the piano). "
                        "Add stages in the order the sound goes through them -- an EQ before and another after the amp is just three stages.");
    ImGui::Separator();

    std::vector<std::string> effectNames = nameList(lepp_sound_effect_count, lepp_sound_effect_name);
    for (auto& v : savedVst3Entries(4)) effectNames.push_back(std::move(v));

    // Never collapse to a sliver at small window heights -- the panel itself
    // scrolls, so a fixed minimum keeps added stages visible.
    ImGui::BeginChild("ChainScroll", ImVec2(0, std::max(160.0f, ImGui::GetContentRegionAvail().y - 60.0f)), true,
                      ImGuiWindowFlags_HorizontalScrollbar);

    if (chain().empty()) {
        ImGui::TextDisabled("No stages. Add one below.");
    }

    for (size_t i = 0; i < chain().size(); ++i) {
        auto& stage = chain()[i];
        syncStageSlots(stage);

        ImGui::PushID((int)i);

        // ── Stage header ──────────────────────────────────────────────────
        ImGui::Text("Stage %zu", i + 1);
        ImGui::SameLine();
        if (ImGui::SmallButton("+")) { adjustParallelSlots(i, 1); }
        ImGui::SameLine();
        if (ImGui::SmallButton("-")) { adjustParallelSlots(i, -1); }
        ImGui::SameLine();
        ImGui::Text("(slots: %d)", stage.parallelSlots);

        // ── Per‑slot controls (arranged horizontally) ───────────────────
        for (int s = 0; s < (int)stage.slots.size(); ++s) {
            auto& slot = stage.slots[(size_t)s];
            ImGui::PushID(s);

            if (stage.parallelSlots > 1) {
                ImGui::Text("ch %d", s);
                ImGui::SameLine();
            }

            ImGui::SetNextItemWidth(180);
            std::string preview = slot.effectName.empty() ? "(none)" : slot.effectName;
            if (ImGui::BeginCombo(("##effect" + std::to_string(s)).c_str(), preview.c_str())) {
                if (ImGui::Selectable("(none)", slot.effectName.empty())) selectSlotEffect(slot, "");
                for (auto& name : effectNames) {
                    if (ImGui::Selectable(name.c_str(), slot.effectName == name)) {
                        selectSlotEffect(slot, name);
                    }
                }
                ImGui::Separator();
                if (ImGui::Selectable(kBrowseVst3Entry.c_str())) browseSlotEffectVst3(i, (size_t)s);
                if (ImGui::Selectable(kBrowseDllEntry.c_str())) browseComponentDll(kKindEffect, i, (size_t)s);
                ImGui::EndCombo();
            }

            // Show/Hide button on the same line
            ImGui::SameLine();
            const int visible = slot.effectId ? lepp_effect_ui(m_rt, slot.effectId, LEPP_UI_QUERY) : -1;
            if (visible >= 0) {
                if (ImGui::Button(visible ? "HIDE" : "SHOW", ImVec2(60, 22))) {
                    lepp_effect_ui(m_rt, slot.effectId, LEPP_UI_TOGGLE);
                }
            } else {
                ImGui::Dummy(ImVec2(60, 22));
            }

            if (s + 1 < (int)stage.slots.size()) {
                ImGui::SameLine();
                ImGui::TextUnformatted("||");
                ImGui::SameLine();
            }

            ImGui::PopID();
        }

        // ── Remove stage ──────────────────────────────────────────────────
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) {
            removeChainStage(i);
            ImGui::PopID();
            break;   // the rest of the list shifted; draw it next frame
        }

        if (i + 1 < chain().size()) {
            ImGui::SameLine();
            ImGui::TextUnformatted("->");
            ImGui::SameLine();
        }

        ImGui::PopID();
        ImGui::Spacing();
    }

    ImGui::EndChild();

    if (ImGui::Button("+ Add Stage", ImVec2(120, 28))) {
        addChainStage();
    }

    if (m_mismatchTimer > 0.0f) {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.65f, 0.0f, 1.0f));
        ImGui::TextWrapped("[!] %s", m_mismatchMsg.c_str());
        ImGui::PopStyleColor();
    }
}


// ───────────────────────── UI drawing ─────────────────────────────────────

void ControlPanel::drawNotification() {
    if (m_notificationTimer <= 0.0f) return;
    m_notificationTimer -= ImGui::GetIO().DeltaTime;

    ImGui::SetNextWindowBgAlpha(0.85f);
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 420.0f, 20.0f),
                            ImGuiCond_Always);
    if (ImGui::Begin("##Notification", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse)) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.2f, 0.8f, 0.2f, 1.0f));
        ImGui::TextWrapped("%s", m_notificationMessage.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::End();
}

void ControlPanel::showNotification(const std::string& msg) {
    m_notificationMessage = msg;
    m_notificationTimer = 5.0f;
}

void ControlPanel::drawTopBar() {
    // Universal output sample rate: the rate everything from the engine onward
    // (engine, effects, output API) runs at. Changing it rebuilds the audio API
    // at that rate; a live guitar input keeps its own rate and LiveAudioBus
    // converts it. Set it to what a picky effect (e.g. a 44.1k-only VST3) needs.
    static const int kRates[] = { 44100, 48000, 88200, 96000, 176400, 192000 };
    const int cur = lepp_get_sample_rate(m_rt);
    char preview[32];
    if (cur > 0) std::snprintf(preview, sizeof(preview), "%d Hz", cur); else std::snprintf(preview, sizeof(preview), "-");
    ImGui::SameLine(ImGui::GetWindowWidth() - 360.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Out rate");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110.0f);
    if (ImGui::BeginCombo("##outrate", preview)) {
        for (int r : kRates) {
            char label[32]; std::snprintf(label, sizeof(label), "%d Hz", r);
            if (ImGui::Selectable(label, r == cur) && r != cur) {
                if (lepp_set_audio_api_sample_rate(m_rt, r)) showNotification("Output sample rate: " + std::to_string(lepp_get_sample_rate(m_rt)) + " Hz");
                else notifyMismatch(lastError());
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Sample rate of the engine, effects and output.\nThe guitar input keeps its own rate and is converted automatically.");

    ImGui::SameLine(ImGui::GetWindowWidth() - 120.0f);
    if (ImGui::Button("Settings", ImVec2(100, 28))) {
        m_showSettings = !m_showSettings;
    }
}

void ControlPanel::drawSettingsModal() {
    if (!m_showSettings) return;
    ImGui::OpenPopup("Settings");
    if (ImGui::BeginPopupModal("Settings", &m_showSettings, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(ImVec4(0.8f, 0.7f, 0.5f, 1.0f), "Settings");
        ImGui::Separator();

        const std::string folder = lepp_recording_folder();
        ImGui::TextDisabled("Recording and the looper: START RECORDING, at the end of the panel.");
        ImGui::TextDisabled("Takes are saved to: %s", folder.c_str());
        ImGui::Spacing();

        ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "About");
        ImGui::Separator();
        ImGui::TextWrapped("LEPP Control Panel v1.0\n"
                           "Modular audio workstation with:\n"
                           "  - Hot-swappable backends (PortAudio/WASAPI/ASIO)\n"
                           "  - Physical modelling (guitar, drums, strings)\n"
                           "  - Amp simulation (oversampled nonlinear core)\n"
                           "  - VST3 hosting (instruments & effects)\n"
                           "  - Real-time DJ mode (system audio -> notes)");
        ImGui::Spacing();

        if (ImGui::Button("Open Recording Folder")) {
            if (!folder.empty()) ShellExecuteA(nullptr, "open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }

        if (ImGui::Button("Close")) m_showSettings = false;
        ImGui::EndPopup();
    }
}

// ───────────────────────── signal-flow diagram ─────────────────────────────

void ControlPanel::drawSignalFlow() {
    const std::vector<std::string> translationOptions = nameList(lepp_translation_layer_count, lepp_translation_layer_name);
    std::vector<std::string> gameOptions = { "None" };
    for (const auto& g : nameList(lepp_game_count, lepp_game_name))
        if (std::find(gameOptions.begin(), gameOptions.end(), g) == gameOptions.end()) gameOptions.push_back(g);

    ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "SIGNAL FLOW");
    ImGui::Separator();
    ImGui::Spacing();

    // One row: label, dropdown, SHOW/HIDE (the slot's own screen), Mute (engine).
    auto drawComponent = [&](const char* label,
                        std::string& current,
                        const std::vector<std::string>& options,
                        int slot,
                        int dllKind,
                        bool showBrowse = false,
                        bool showDll = false,
                        bool showMute = false,
                        bool isEngine = false) {
        ImGui::PushID(label);
        ImGui::TextUnformatted(label);

        // DEFERRED SWAP: the selection is applied at the end of the row, after
        // the row finished drawing against the component that is still there.
        std::string pendingName;
        bool pending = false;

        ImGui::SetNextItemWidth(280);
        if (ImGui::BeginCombo(("##" + std::string(label)).c_str(), current.c_str())) {
            for (auto& name : options) {
                if (ImGui::Selectable(name.c_str(), current == name)) { pendingName = name; pending = true; }
            }
            if (showBrowse || showDll) ImGui::Separator();
            if (showBrowse && ImGui::Selectable(kBrowseVst3Entry.c_str())) {
                if (isEngine) browseMusicEngineVst3();
                else notifyMismatch("Browse VST3 not implemented for this component yet.");
            }
            if (showDll && ImGui::Selectable(kBrowseDllEntry.c_str())) {
                browseComponentDll(dllKind);   // only opens the naming popup; no swap happens here
            }
            ImGui::EndCombo();
        }

        if (lepp_component_has_ui(m_rt, slot)) {
            const bool visible = lepp_component_ui(m_rt, slot, LEPP_UI_QUERY) == 1;
            if (ImGui::Button(visible ? "HIDE" : "SHOW", ImVec2(60, 22))) {
                lepp_component_ui(m_rt, slot, LEPP_UI_TOGGLE);
            }
        } else {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.5f);
            ImGui::Button("SHOW", ImVec2(60, 22));
            ImGui::PopStyleVar();
        }
        if (showMute && lepp_component_has_ui(m_rt, LEPP_SLOT_ENGINE)) {
            ImGui::SameLine();
            bool muted = lepp_is_muted(m_rt) != 0;
            if (ImGui::Checkbox("Mute", &muted)) {
                lepp_set_muted(m_rt, muted ? 1 : 0);
                const int channels = lepp_engine_channel_count(m_rt);
                for (int c = 0; c < channels; ++c) lepp_engine_set_channel_muted(m_rt, c, muted ? 1 : 0);
            }
        }
        ImGui::Spacing();
        ImGui::Spacing();
        ImGui::PopID();

        // ── NOW run the deferred swap. The swap functions set the row's name
        //    on success (and leave it alone on failure).
        if (!pending) return;
        switch (slot) {
            case LEPP_SLOT_INPUT:     swapInput(pendingName);     break;
            case LEPP_SLOT_LAYER:     swapLayer(pendingName);     break;
            case LEPP_SLOT_AUDIO_API: swapAudioAPI(pendingName);  break;
            case LEPP_SLOT_ENGINE:    swapEngine(pendingName);    break;
            case LEPP_SLOT_GAME:      setActiveGame(pendingName); break;
        }
    };

    // ── INPUT MODE ────────────────────────────────────────────────────────
    drawComponent("INPUT MODE", m_inputModeName, nameList(lepp_input_mode_count, lepp_input_mode_name),
                  LEPP_SLOT_INPUT, kKindInput, true, true, false, false);

    // ── TRANSLATION LAYER ───────────────────────────────────────────────
    drawComponent("TRANSLATION LAYER", m_translationLayerName, translationOptions,
                  LEPP_SLOT_LAYER, kKindLayer, false, true, false, false);

    // ── GRAPHICSINFO ─────────────────────────────────────────────────────
    // Its own row: which implementation caches note/audio events off the
    // active engine for games to read, an on/off, and the cache budgets.
    {
        ImGui::TextUnformatted("GRAPHICSINFO");

        // Re-applies the selection to the running engine (VST3 too).
        auto reapply = [&]() {
            const std::string gfx = lepp_graphics_info_impl(m_rt);
            const bool ok = lepp_reapply_graphics(m_rt) != 0;
            const std::string err = lastError();
            handleComponentDllFailure(kKindGraphicsInfo, gfx);
            if (!ok && !handleComponentDllFailure(kKindEngine, m_musicEngineName)) notifyMismatch(err);
        };

        const std::string impl = lepp_graphics_info_impl(m_rt);
        ImGui::SetNextItemWidth(220);
        if (ImGui::BeginCombo("##graphicsInfoImpl", impl.c_str())) {
            for (const auto& name : nameList(lepp_graphics_info_impl_count, lepp_graphics_info_impl_name)) {
                bool sel = (impl == name);
                if (ImGui::Selectable(name.c_str(), sel)) {
                    lepp_set_graphics_info_impl(m_rt, name.c_str());
                    if (lepp_graphics_info_enabled(m_rt)) reapply();
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::Separator();
            if (ImGui::Selectable(kBrowseDllEntry.c_str())) browseComponentDll(kKindGraphicsInfo);
            ImGui::EndCombo();
        }

        ImGui::SameLine();
        const std::string implNow = lepp_graphics_info_impl(m_rt);
        bool canEnable = !implNow.empty() && implNow != "None";
        if (!canEnable) ImGui::BeginDisabled();
        bool enabled = lepp_graphics_info_enabled(m_rt) != 0;
        if (ImGui::Checkbox("On", &enabled)) {
            lepp_set_graphics_info_enabled(m_rt, enabled ? 1 : 0);
            reapply();
        }
        if (!canEnable) ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        int kb = lepp_graphics_max_kb(m_rt);
        if (ImGui::InputInt("KB", &kb, 0)) {
            kb = std::clamp(kb, 16, 32768);
            lepp_set_graphics_max_kb(m_rt, kb);
            lepp_apply_graphics_budgets(m_rt);
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        float seconds = lepp_graphics_max_seconds(m_rt);
        if (ImGui::InputFloat("s", &seconds, 0.0f, 0.0f, "%.1f")) {
            seconds = std::clamp(seconds, 0.5f, 60.0f);
            lepp_set_graphics_max_seconds(m_rt, seconds);
            lepp_apply_graphics_budgets(m_rt);
        }
        ImGui::Spacing(); ImGui::Spacing();
    }

    // ── SOUND API ────────────────────────────────────────────────────────
    drawComponent("SOUND API", m_soundApiName, nameList(lepp_audio_api_count, lepp_audio_api_name),
                  LEPP_SLOT_AUDIO_API, kKindAudioApi, false, true, false, false);

    // ── IMUSICENGINE ──────────────────────────────────────────────────────
    std::vector<std::string> engineOptions = nameList(lepp_music_engine_count, lepp_music_engine_name);
    for (auto& v : savedVst3Entries(1)) engineOptions.push_back(std::move(v));
    drawComponent("IMUSICENGINE", m_musicEngineName, engineOptions,
                  LEPP_SLOT_ENGINE, kKindEngine, true, true, true, true);

    // ── ENGINE GROUPS (more engines at once + the mixer) ─────────────────
    drawEngineGroups();

    // ── GAME ─────────────────────────────────────────────────────────────
    drawComponent("GAME", m_gameName, gameOptions,
                  LEPP_SLOT_GAME, kKindGame, false, true, false, false);

    drawEffectChain();

    drawRecordButton();

    if (m_mismatchTimer > 0.0f) {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.65f, 0.0f, 1.0f));
        ImGui::TextWrapped("[!] %s", m_mismatchMsg.c_str());
        ImGui::PopStyleColor();
    }
}

// ───────────────────────── frame entry point ──────────────────────────────

void ControlPanel::draw() {
    if (!m_booted) {
        m_booted = true;
        swapAudioAPI(m_soundApiName);
        syncEngineName();
        swapInput(m_inputModeName);
        swapLayer(m_translationLayerName);
    }
    ImGuiIO& io = ImGui::GetIO();
    lepp_game_tick(m_rt);
    // A game (or any SDK client) may have changed the engine / input behind the
    // panel's back: show what is REALLY selected, every frame.
    if (!lepp_current_music_engine_is_vst3(m_rt)) syncEngineName();
    if (const char* in = lepp_current_input(m_rt); in && *in) m_inputModeName = in;
    if (!lepp_current_music_engine_is_vst3(m_rt)) syncEngineName();   // a game may switch the engine itself
    pollMemoryIfDue(io.DeltaTime);
    if (m_mismatchTimer > 0.0f) m_mismatchTimer -= io.DeltaTime;

    // This window exactly fills the host GLFW window, every frame, with no
    // decorations of its own (one window, not two nested title bars).
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 12));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

    ImGui::Begin("LEPP Control Panel", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                 ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings);

    ImGui::TextColored(ImVec4(0.8f, 0.7f, 0.5f, 1.0f), "LEPP Control Panel");
    drawTopBar();
    ImGui::Separator();

    drawMemoryTile();
    ImGui::Separator();

    // The recording studio is its own screen: it replaces the panel until
    // "< Back" (the audio and every selection keep running underneath).
    if (m_showRecorder) drawRecorderWindow();
    else                drawSignalFlow();
    drawSettingsModal();
    drawComponentDllPopup();
    drawErrorPopup();
    drawNotification();

    ImGui::End();

    ImGui::PopStyleVar(3);
}


// ───────────────────────── error popup ─────────────────────────────────────

void ControlPanel::notifyError(const std::string& title, const std::string& details, bool withStack) {
    if (!withStack) {
        std::cerr << "[ControlPanel ERROR] " << title << "\n" << details << std::endl;
        m_errorNotice.title   = title;
        m_errorNotice.details = details;
        m_errorNotice.show    = true;
        return;
    }
    const std::string stack = captureStackTrace();
    std::cerr
        << "\n============================================================\n"
        << "[ControlPanel ERROR] " << title << "\n"
        << "------------------------------------------------------------\n"
        << details << "\n"
        << "Stack trace (most recent call first):\n"
        << stack
        << "============================================================\n"
        << std::endl;

    m_errorNotice.title   = title;
    m_errorNotice.details = details + "\n\nStack trace (top frames):\n" +
                            stack.substr(0, std::min<size_t>(stack.size(), 1200));
    m_errorNotice.show    = true;
}

void ControlPanel::drawErrorPopup() {
    if (!m_errorNotice.show) return;

    ImGui::SetNextWindowSize(ImVec2(620, 0), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(
        ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f,
               ImGui::GetIO().DisplaySize.y * 0.35f),
        ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    // Title-bar [X] and "Dismiss" both hide it -- the full report stays in the console.
    bool keepOpen = true;
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, ImVec4(0.45f, 0.12f, 0.12f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_TitleBg,       ImVec4(0.35f, 0.10f, 0.10f, 1.0f));
    if (ImGui::Begin("LEPP Control - Error", &keepOpen,
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.65f, 0.35f, 1.0f));
        ImGui::TextWrapped("%s", m_errorNotice.title.c_str());
        ImGui::PopStyleColor();
        ImGui::Separator();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.88f, 0.88f, 0.88f, 1.0f));
        ImGui::TextWrapped("%s", m_errorNotice.details.c_str());
        ImGui::PopStyleColor();
        ImGui::Separator();
        if (ImGui::Button("Dismiss", ImVec2(120, 28))) keepOpen = false;
        ImGui::SameLine();
        ImGui::TextDisabled("(full report also printed to the console)");
    }
    ImGui::End();
    ImGui::PopStyleColor(2);

    if (!keepOpen) m_errorNotice.show = false;
}

// ───────────────────────── component DLLs ─────────────────────────────────

void ControlPanel::registerSavedComponentDlls() {
    auto& cfg = ControlConfig::instance();
    std::vector<ComponentDllEntry> bad;
    for (const auto& e : cfg.componentDlls) {
        // Lazy: nothing is loaded here -- the name just appears in its dropdown.
        if (!lepp_register_plugin(m_rt, e.kind, e.name.c_str(), e.path.c_str(), e.component.c_str())) {
            std::cerr << "[ControlPanel] saved component DLL '" << e.name << "' skipped: " << lastError() << std::endl;
            bad.push_back(e);
        }
    }
    for (const auto& e : bad) cfg.removeComponentDll(e.kind, e.name);
}

void ControlPanel::browseComponentDll(int kind, size_t stageIdx, size_t slotIdx) {
    char file[MAX_PATH] = "";
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = "LEPP component DLL (*.dll)\0*.dll\0";
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = MAX_PATH;
    std::string title = std::string("Load a ") + kindName(kind) + " DLL";
    ofn.lpstrTitle  = title.c_str();
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameA(&ofn)) return;

    const int count = lepp_plugin_probe(file);
    if (count < 0) { notifyError("Not a LEPP component DLL", lepp_plugin_probe_error(), false); return; }
    if (count == 0) { notifyError("Not a LEPP component DLL", "This DLL offers no components.", false); return; }

    // Offer EVERYTHING the DLL provides, whichever row Browse DLL... was opened
    // from -- a Game picked from the engine row simply goes to the GAME row.
    // Preselect the first component of the requested kind, if there is one.
    PendingComponentDll p;
    p.requested = kind;
    p.path = file;
    p.stageIdx = stageIdx;
    p.slotIdx = slotIdx;
    for (int i = 0; i < count; ++i)
        p.components.push_back({lepp_plugin_probe_kind(i), lepp_plugin_probe_name(i)});
    for (int i = 0; i < (int)p.components.size(); ++i)
        if (p.components[(size_t)i].kind == kind) { p.choice = i; break; }
    strncpy_s(p.name, p.components[(size_t)p.choice].name.c_str(), _TRUNCATE);
    p.open = true;
    m_pendingDll = std::move(p);
}

void ControlPanel::drawComponentDllPopup() {
    auto& p = m_pendingDll;
    if (!p.open || p.components.empty()) return;

    ImGui::SetNextWindowSize(ImVec2(600, 0), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f, ImGui::GetIO().DisplaySize.y * 0.35f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    bool keepOpen = true;
    bool add = false;
    const ProbedComponent chosen = p.components[(size_t)p.choice];
    if (ImGui::Begin(p.vst3 ? "Add VST3 plugin" : "Add component DLL", &keepOpen,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::TextWrapped("%s", p.path.c_str());
        ImGui::Separator();
        auto label = [&](const ProbedComponent& c) {
            return std::string(p.vst3 ? (c.kind == kKindEngine ? "VST3 instrument" : "VST3 effect") : kindName(c.kind))
                 + ":  " + c.name;
        };
        if (p.components.size() > 1) {
            ImGui::SetNextItemWidth(420);
            if (ImGui::BeginCombo("Component", label(chosen).c_str())) {
                for (int i = 0; i < (int)p.components.size(); ++i)
                    if (ImGui::Selectable(label(p.components[(size_t)i]).c_str(), i == p.choice)) {
                        p.choice = i;
                        strncpy_s(p.name, p.components[(size_t)i].name.c_str(), _TRUNCATE);
                    }
                ImGui::EndCombo();
            }
        } else {
            ImGui::Text("Component: %s", label(chosen).c_str());
        }
        if (chosen.kind != p.requested) {
            ImGui::TextColored(ImVec4(0.55f, 0.8f, 1.0f, 1.0f), "This is a %s -- it will be added to the %s row.",
                               kindName(chosen.kind), kindName(chosen.kind));
        }
        ImGui::SetNextItemWidth(420);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        bool enter = ImGui::InputText("Name", p.name, sizeof(p.name), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::TextDisabled("Asked once -- saved to lepp_control.json and listed by this name on every launch.");
        ImGui::Separator();
        add = ImGui::Button("Add and select", ImVec2(160, 28)) || enter;
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 28))) keepOpen = false;
    }
    ImGui::End();

    if (add) {
        std::string name = p.name;
        name.erase(0, name.find_first_not_of(" \t"));
        name.erase(name.find_last_not_of(" \t") + 1);
        const int kind = chosen.kind;
        if (p.vst3) {   // remembered in lepp_control.json, listed as "VST3: <name>"
            if (name.empty()) { notifyMismatch("Please enter a name."); return; }
            ControlConfig::instance().addVst3({kind, name, p.path, chosen.name});
            p.open = false;
            if (kind == kKindEngine) {
                swapEngine(kVst3Prefix + name);
            } else if (p.stageIdx < chain().size() && p.slotIdx < chain()[p.stageIdx].slots.size()) {
                selectSlotEffect(chain()[p.stageIdx].slots[p.slotIdx], kVst3Prefix + name);
            }
            return;
        }
        std::string err;
        if (name.empty()) err = "Please enter a name.";
        else if (!lepp_register_plugin(m_rt, kind, name.c_str(), p.path.c_str(), chosen.name.c_str())) err = lastError();
        if (!err.empty()) { notifyMismatch(err); return; }   // popup stays open to fix the name
        ControlConfig::instance().addComponentDll({kind, name, p.path, chosen.name});
        const bool effectTarget = (p.requested == kKindEffect);
        p.open = false;
        switch (kind) {
            case kKindEngine:   swapEngine(name);   break;
            case kKindAudioApi: swapAudioAPI(name); break;
            case kKindInput:    swapInput(name);    break;
            case kKindLayer:    swapLayer(name);    break;
            case kKindEffect:
                // Into the slot Browse DLL... was opened from; otherwise it is
                // simply listed in every effect slot's dropdown from now on.
                if (effectTarget && p.stageIdx < chain().size() && p.slotIdx < chain()[p.stageIdx].slots.size())
                    selectSlotEffect(chain()[p.stageIdx].slots[p.slotIdx], name);
                else
                    showNotification("Effect '" + name + "' added -- pick it in any effect slot.");
                break;
            case kKindGame:     setActiveGame(name); break;
            case kKindGraphicsInfo:
                lepp_set_graphics_info_impl(m_rt, name.c_str());
                if (lepp_graphics_info_enabled(m_rt)) {   // re-wrap with the new impl
                    const bool ok = lepp_reapply_graphics(m_rt) != 0;
                    const std::string why = lastError();
                    if (!handleComponentDllFailure(kKindGraphicsInfo, name) && !ok) notifyMismatch(why);
                }
                break;
        }
        return;
    }
    if (!keepOpen) p.open = false;
}

bool ControlPanel::handleComponentDllFailure(int kind, const std::string& name) {
    if (name.empty()) return false;
    const std::string why = lepp_plugin_take_load_error(kind, name.c_str());
    if (why.empty()) return false;
    lepp_unregister_plugin(kind, name.c_str());
    ControlConfig::instance().removeComponentDll(kind, name);
    notifyError("'" + name + "' could not be loaded",
                why + "\n\nIt has been removed from the list (and from lepp_control.json). "
                      "If the DLL moved, add it again with \"Browse DLL...\".", false);
    return true;
}
