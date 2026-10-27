// ControlPanel.h
// LEPP Control is built on lepp.dll's C API ONLY (lepp_sdk.h) -- it includes
// no engine header and calls no C++ symbol of the engine. Anything the panel
// shows or changes goes through a lepp_* function, exactly like a Python or
// C# host would.
#pragma once
#include <string>
#include <vector>
#include <map>
#include <set>
#include <cstdint>
#include "lepp_sdk.h"
#include "imgui.h"

static const std::string kBrowseVst3Entry = "Browse VST3...";
static const std::string kBrowseDllEntry  = "Browse DLL...";

// LeppComponentKind (lepp_plugin.h) -- the row a component DLL belongs to.
enum LeppKind : int {
    kKindEngine = 1, kKindAudioApi = 2, kKindInput = 3, kKindEffect = 4,
    kKindLayer = 5, kKindGame = 6, kKindGraphicsInfo = 7
};

class ControlPanel {
public:
    ControlPanel();
    ~ControlPanel();

    void draw();

    // Actually destroys whatever a swap retired this frame. Called from
    // ControlPanelMain.cpp's main loop after the frame, never from inside
    // draw() (see lepp_runtime_flush_pending_destroy()).
    void flushPendingDestroy();

private:
    // The engine runtime: slots, retired-object graveyard, effect chain,
    // game slot, GraphicsInfo -- all behind the C API.
    LeppRuntime* m_rt = nullptr;

    // ── component selection ──────────────────────────────────────────────
    // What each dropdown shows. A swap function updates its name only when
    // the runtime accepted the selection, so a rejected pick never leaves
    // the combo showing something that isn't running.
    std::string m_inputModeName        = "None";
    std::string m_translationLayerName = "None";
    std::string m_soundApiName         = "PortAudio";
    std::string m_musicEngineName      = "LEPPEW";
    std::string m_gameName             = "None";

    void setActiveGame(const std::string& name); // "None" tears down whatever's running

    // ── UI state ──────────────────────────────────────────────────────────
    bool m_showSettings = false;

    float m_notificationTimer = 0.0f;
    std::string m_notificationMessage;
    void showNotification(const std::string& msg);

    // ── Swaps — one slot each, fully independent ──────────────────────────
    void swapAudioAPI(const std::string& name);
    void swapEngine  (const std::string& name);
    void swapEngineVst3(const std::string& path, const std::string& className, const std::string& label);
    void swapLayer   (const std::string& name);
    void swapInput   (const std::string& name);
    void syncEngineName();   // the runtime may change the engine itself (a game's default engine)

    std::string m_mismatchMsg;
    float m_mismatchTimer = 0.0f;
    void notifyMismatch(const std::string& msg);
    std::string lastError() const;

    // ── error popup ───────────────────────────────────────────────────────
    struct ErrorNotice {
        std::string title;
        std::string details;
        bool        show = false;
    };
    ErrorNotice m_errorNotice;
    // Prints to stderr AND shows the popup. Never throws. withStack=false for
    // user-facing, non-crash errors (e.g. a moved DLL).
    void notifyError(const std::string& title, const std::string& details, bool withStack = true);
    void drawErrorPopup();

    // ── memory monitor ────────────────────────────────────────────────────
    bool m_memPaused = false;
    float m_memPollAccum = 0.0f;
    size_t m_procMemBytes = 0;
    void pollMemoryIfDue(float dt);
    void drawMemoryTile();

    bool m_booted = false;

    // ── drawing helpers ──────────────────────────────────────────────────
    void drawTopBar();
    void drawSettingsModal();
    void drawNotification();
    void drawSignalFlow();
    void drawEffectChain();

    // ── sound‑effect chain (the effects live in the runtime; a slot keeps
    //    only the id lepp_effect_add() returned) ──────────────────────────
    struct EffectSlot {
        std::string effectName;
        int  effectId = 0;
        bool pending  = false;   // picked while no audio API ran -- added once one does
        bool isVst3   = false;
        std::string vst3Path;
    };
    struct EffectStage {
        std::vector<EffectSlot> slots;
        int parallelSlots = 1;      // user‑controlled parallel count
    };
    // One chain per engine group (0 = the main engine). The panel edits the
    // chain of m_chainGroup; each stage's effects go into THAT group only.
    std::map<int, std::vector<EffectStage>> m_chains;
    int m_chainGroup = 0;
    std::vector<EffectStage>& chain() { return m_chains[m_chainGroup]; }

    void addChainStage();
    void removeChainStage(size_t idx);
    void adjustParallelSlots(size_t idx, int delta);
    void syncStageSlots(EffectStage& stage);   // ensures slots.size() == parallelSlots
    void clearSlot(EffectSlot& slot);
    void selectSlotEffect(EffectSlot& slot, const std::string& name);

    // ── VST3 browsing ────────────────────────────────────────────────────
    void browseMusicEngineVst3();
    void browseSlotEffectVst3(size_t stageIdx, size_t slotIdx);

    // ── Component DLLs ("Browse DLL..." in every dropdown) ───────────────
    // Pick a DLL -> lepp_plugin_probe() lists what it offers -> the user
    // names the component ONCE -> it is registered (lazily) and saved to
    // lepp_control.json, so every later launch shows it by that name without
    // re-browsing. If its DLL has moved when it's selected, the user is told
    // and the entry is removed (re-add it with Browse DLL...).
    struct ProbedComponent { int kind = 0; std::string name; };
    struct PendingComponentDll {
        bool open = false;
        bool vst3 = false;                         // a .vst3 bundle (Browse VST3...) rather than a component DLL
        int requested = kKindEngine;               // the row Browse DLL... was opened from
        std::string path;
        std::vector<ProbedComponent> components;   // EVERYTHING the DLL offers (any kind)
        int choice = 0;                            // preselected: first of the requested kind
        char name[128] = {};
        size_t stageIdx = 0, slotIdx = 0;          // effect target (kind == effect)
    };
    PendingComponentDll m_pendingDll;
    void registerSavedComponentDlls();
    void browseComponentDll(int kind, size_t stageIdx = 0, size_t slotIdx = 0);
    void drawComponentDllPopup();
    // true if `name` failed because its DLL couldn't be loaded (and it has
    // now been reported + forgotten); false for any ordinary failure.
    bool handleComponentDllFailure(int kind, const std::string& name);

    // ── Engine groups + mixer (ControlPanelGroups.cpp) ──────────────────
    // Group 0 = the main engine/input rows above; every extra group is one
    // more engine playing at the same time, with its own input and chain.
    void drawEngineGroups();
    void drawMixerStrip(int groupId, bool compact);
    std::string groupLabel(int groupId);
    std::string m_newGroupEngine = "SoundFontEngine";
    std::string m_newGroupInput  = "None";
    std::map<int, bool> m_showSubChannels;
    std::map<int, std::vector<bool>> m_channelMuted;   // panel-side state of each sub-channel's mute

    // ── Recording screen (ControlPanelRecorder.cpp) ─────────────────────
    // Opened by the START RECORDING button at the end of the panel: the
    // looper (record / play / overdub / undo), its waveform, the session WAV
    // in a chosen format, and the footswitch pedal that drives it all.
    void drawRecordButton();
    void drawRecorderWindow();
    void drawRecorderPedal();
    void drawRecorderWaveform(float height);
    bool m_showRecorder = false;
    int  m_recFormat = 3;                  // LeppSampleFormat, default 32-bit float
    int  m_recLatency = -1;                // looper press latency override (-1 = auto)
    std::vector<float> m_peakMin, m_peakMax;
    std::vector<std::string> m_pedalDeviceList;
    int  m_pedalDeviceIndex = -1;
    bool m_pedalDrivesLooper = false;

    // Takes (the studio page)
    void drawStudioTransport();
    void drawStudioTakes();
    void drawArrangement();
    void drawTrackWave(int takeId, int track, long long startFrame, long long frames, ImVec2 p0, ImVec2 size, unsigned int col);
    void openStoreDialog();
    void drawStoreDialog();
    // Takes and clips live in the DLL's RAM; the panel keeps only which
    // tracks are ticked (take id, track index) and view state.
    std::set<std::pair<int, int>> m_selected;
    std::pair<int, int> m_listening{0, -1};
    int  m_countInBars = 1;
    bool m_recordStems = true;          // capture every engine group as its own track
    int  m_overdubMode = 0;             // 0 alone, 1 over the loops (not recorded), 2 WITH the loops
    // arrangement view
    float m_pxPerSec = 60.0f;
    bool  m_snapToBeat = false;
    int   m_dragClip = 0;
    long long m_dragStartOffset = 0;
    float m_dragAccum = 0.0f;
    // store dialog
    struct StoreRow { int take = 0, track = 0; long long offset = 0; char name[160] = {}; std::string folder; };
    std::vector<StoreRow> m_storeRows;
    bool m_storeOpen = false, m_storeTogether = false;
    std::string m_storeFolder;
    char m_storeMixName[160] = {};
};
