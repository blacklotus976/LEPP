// Runtime.h
// Step 5 of the DAW/SDK reorg: the four hot-swappable slots (audio API,
// music engine, input handler, translation layer) plus their retired-object
// graveyard, mute flag, and GraphicsInfo machinery, extracted out of
// ControlPanel so a future lepp_sdk.h C ABI can drive them without any
// ImGui/UI dependency. ControlPanel keeps its own UI-facing name fields
// (m_musicEngineName etc, for the dropdowns) and calls through here for the
// actual swap mechanics -- this is a "cut, don't rewrite" extraction of the
// exact bodies swapAudioAPI()/swapEngine()/swapLayer()/swapInput()/
// dispatchToEngine()/teardownGraphics()/applyGraphicsBudgets()/
// flushPendingDestroy() already had, not a redesign.
//
// Deliberately does NOT own: the effect chain (m_chain -- stays in
// ControlPanel, tightly coupled to its ImGui drawing code), the GAME slots
// (m_midiEditorGame etc -- IGame objects aren't "hot-swap slots" the way
// api/engine/input/layer are), or any UI-only state (settings modal,
// notifications, error popup, memory monitor, loop pedal). Those are a
// later step's problem, if ever.
#pragma once
#include <memory>
#include <string>
#include <vector>
#include "IAudioAPI.h"
#include "IMusicEngine.h"
#include "IInputHandler.h"
#include "ITranslationLayer.h"
#include "IGame.h"
#include "IGraphicsInfo.h"
#include "TapRecord.h"
#include "SpscQueue.h"
#include "VST3Loader.h"
#include "Looper.h"
#include "CardInput.h"
#include <atomic>
#include <thread>

namespace lepp {

class Runtime {
public:
    Runtime() = default;
    ~Runtime();

    // ── Slot setters. Empty-string return = success (the slot now holds
    // the new object; ControlPanel updates its own UI-facing name field and
    // calls repointGames()/repointGraphicsInfo() itself). Non-empty return
    // = a human-readable rejection reason -- the slot is UNTOUCHED, exactly
    // the "selection rejected, still using the previous one" contract the
    // original swap*() functions had. ─────────────────────────────────────
    std::string setAudioAPI(const std::string& name);
    // Rebuilds the CURRENT audio API (same name/engine already selected)
    // with a different sample rate -- there's no such thing as changing an
    // open stream's sample rate in place, so this is "remove API, re-set
    // with new rate" (Step 10 of the DAW/SDK reorg), not a live parameter
    // tweak. Same rejection contract as the other setters: empty string on
    // success, and the old API/engine keep running untouched on failure.
    std::string setAudioAPISampleRate(int sampleRate);
    std::string setMusicEngine(const std::string& name);
    std::string setMusicEngineVst3(const std::string& path, const LEPP_VST3::PluginClassInfo& classInfo);
    std::string setInput(const std::string& name);
    std::string setLayer(const std::string& name);

    // ── Accessors ────────────────────────────────────────────────────────
    IAudioAPI* api() const { return m_api.get(); }
    // The looper outlives every audio API: it is handed to each new one.
    lepp_rec::Looper& looper() { return *m_looper; }
    IMusicEngine* engine() const { return m_api ? m_api->getEngine() : nullptr; }
    IInputHandler* input() const { return m_input.get(); }
    ITranslationLayer* layer() const { return m_layer.get(); }
    bool musicEngineIsVst3() const { return m_musicEngineIsVst3; }
    const std::string& musicEngineName() const { return m_musicEngineName; }
    const std::string& inputName() const { return m_inputName; }
    const std::string& soundApiName() const { return m_soundApiName; }

    // ── The hot path -- every note-event producer (input callbacks, game
    // note sinks, QML buttons) funnels through this. One virtual call into
    // the layer (a pure function), one virtual call into the API. ─────────
    void dispatchToEngine(const InputEvent& ev);

    // ── The raw path -- external/SDK callers only (lepp_note_on/off in the
    // C ABI). Bypasses InputEvent and IAudioAPI entirely: goes straight to
    // whichever engine is active, since a raw call has no notion of "the
    // API" the way a typed one does. transformRaw() is called for whatever
    // side effect the layer wants (logging, reshaping through the pointer
    // it was handed) but never changes which pointer reaches the engine --
    // see ITranslationLayer::transformRaw()'s own comment for why.
    void noteOnRaw(const void* anything);
    void noteOffRaw(const void* anything);
    // Non-blocking variant for self-contained (pointer-free) payloads: the
    // bytes are copied and replayed on the audio thread. false = not taken
    // (muted, no engine, or the engine isn't raw-aware).
    bool noteRawCopy(bool isOn, const void* data, size_t size);

    // Named-note event (what games / UIs send): through the translation layer
    // to the engine, exactly like an input's NamedNote.
    void noteNamed(const std::string& name, bool isOn, int velocity127, int channel);

    // Loads a VST3 instrument by its class NAME (scans the module). Same
    // rejection contract as the setters.
    std::string setMusicEngineVst3ByName(const std::string& vst3Path, const std::string& className);
    // Rebuilds the current engine in place (VST3 or not) -- how a changed
    // GraphicsInfo selection/on-off is applied.
    std::string reapplyGraphics();

    // ── Effect chain (owned HERE, not by the audio API) ──────────────────
    // Survives sound-API / sample-rate swaps: every effect is re-created in
    // the new API, in order. Ids are stable for the chain's lifetime; 0 =
    // failure (message in the out-param).
    // `group` picks the chain: 0 = the main engine's, otherwise that engine
    // group's own chain (the amp on the guitar group never touches the piano).
    // `channel` >= 0 puts the effect on ONE channel of that group's engine
    // (it runs on that channel alone, before the channels are summed; needs
    // an engine that can split its channels, e.g. SoundFontEngine).
    size_t addEffect(const std::string& name, std::string& err, int group = 0, int channel = -1);
    size_t addEffectVst3(const std::string& vst3Path, const std::string& className, std::string& err, int group = 0, int channel = -1);
    bool   removeEffect(size_t id);
    ISoundEffect* effect(size_t id) const;   // nullptr if unknown

    // ── Game slot ────────────────────────────────────────────────────────
    // Creates the named IGame from ComponentRegistry (built-in or DLL),
    // wires it (note sink -> dispatchToEngine, active engine, GraphicsInfo
    // cache -- kept current across every swap) and shows its screen.
    // "None"/"" closes the current game. Same rejection contract as the
    // other setters.
    std::string setGame(const std::string& name);
    IGame* game() const { return m_game.get(); }
    const std::string& gameName() const { return m_gameName; }
    // Call once per UI frame from the host's main thread.
    void tickGame();

    bool muted() const { return m_muted; }
    void setMuted(bool m) { m_muted = m; }

    // ── Recording ────────────────────────────────────────────────────────
    // Thin wrapper over IAudioAPI::startRecording()/stopRecording() -- moved
    // here so the "is a recording currently in flight" bit lives next to the
    // slot it's actually about, same as muted() above. ControlPanel still
    // owns the Settings-modal UI (button, notification text); it just reads/
    // drives this instead of its own local bool.
    bool startRecording(lepp_rec::SampleFormat fmt = lepp_rec::SampleFormat::Float32) {
        if (!m_api || !m_api->startRecording(fmt)) return false;
        m_recording = true;
        return true;
    }
    void stopRecording() {
        stopTake();
        if (m_api) m_api->stopRecording();
        m_recording = false;
    }
    bool isRecording() const { return m_recording || m_takeRecording; }

    // ── Takes: count-in on the metronome, mix + one stem per group ───────
    // countInBars > 0 starts the click (if off) and re-anchors it so the take
    // begins exactly on a downbeat after that many bars.
    // Takes live in RAM: a "Mix" track (everything you hear except the click
    // -- loop and "with base" playback included) plus one track per engine
    // group (after its effects, before its fader) with that group's notes.
    // Nothing touches the disk until a track or a mixdown is saved.
    // overdub: 0 = no playback, 1 = play the selected tracks but record alone,
    //          2 = play them and record WITH them in the new mix.
    bool startTake(lepp_rec::SampleFormat fmt, int countInBars, bool stems, int overdub = 0);
    void stopTake();
    long long framesUntilTakeStarts() const;
    std::string lastTakeStamp() const { return m_takes.empty() ? std::string() : m_takes.front()->stamp; }

    struct Take {
        int id = 0;
        std::string stamp;                 // YYYYmmdd_HHMMSS
        std::string info;                  // what was captured, from what, how
        std::vector<std::shared_ptr<lepp_rec::Track>> tracks;   // [0] = Mix
    };
    const std::vector<std::shared_ptr<Take>>& takes() const { return m_takes; }   // newest first
    std::shared_ptr<Take> take(int id) const;
    bool deleteTake(int id);
    // The take editor (Studio): read a track's samples, add edited audio as a
    // new take in RAM, or put edited audio in place of a track (its clips are
    // rebuilt on the new audio at the same place, volume, mute, loop and REC).
    long long takeRead(int id, int track, long long start, long long frames, float* stereoOut) const;
    // STORE at another rate (0 = as recorded): converted with the engine's best converter.
    void setStoreRate(int hz) { m_storeRate = hz; }
    int  storeRate() const { return m_storeRate; }
    int  m_storeRate = 0;
    int  takeRate(int id, int track) const;
    int  takeAddAudio(const std::string& name, int rate, const float* stereo, long long frames, const std::string& info);
    bool takeReplaceTrack(int id, int track, const float* stereo, long long frames, std::string& err);
    bool saveTrack(int takeId, int track, const std::string& path, lepp_rec::SampleFormat fmt, std::string& err) const;
    // Sums the chosen tracks into one WAV, each starting at its `offset`
    // (frames; the arrangement position, or 0). Negative offsets cut the head.
    struct MixSel { int take = 0, track = 0; long long offset = 0; };
    bool mixdown(const std::vector<MixSel>& sel, const std::string& path, lepp_rec::SampleFormat fmt, std::string& err) const;

    // ── Arrangement: clips on one timeline, played while you record ─────
    // A clip is a finished track (any take, or a loaded WAV) at an offset,
    // with loop / mute / gain. Overdub modes 1 and 2 play the arrangement
    // from timeline 0 at the take's downbeat.
    int  arrAddTrack(int takeId, int track, std::string& err);    // clip id, 0 = failed
    int  arrImportWav(const std::string& path, std::string& err); // loads into RAM as a take + clip
    bool arrRemove(int clipId);
    void arrPlayFrom(long long frame);                            // the whole list, from this timeline frame
    void arrToggleClip(int clipId);                               // this clip alone: play / pause / resume
    int  arrSoloClip() const;
    void arrPlay();                                               // from timeline 0
    const std::vector<std::shared_ptr<lepp_rec::Clip>>& arrangement() const { return m_arr; }
    lepp_rec::Clip* clip(int id) const;
    bool playTracks(const std::vector<std::pair<int, int>>& sel);

    // ── The sound card as a recording source ─────────────────────────────
    const std::vector<lepp_rec::CardInput::Device>& cardDevices() {   // asked of Windows once, not per frame
        if (m_cardDevices.empty()) m_cardDevices = lepp_rec::CardInput::list();
        return m_cardDevices;
    }
    void cardRefreshDevices() { m_cardDevices.clear(); }
    bool cardOpen(const lepp_rec::CardInput::Device& device, std::string& err);
    void cardClose();
    lepp_rec::CardInput& card() { return *m_card; }

    // ── Extra effect places: a clip's own chain, or the card's (clip 0) ──
    size_t slotAddEffect(int clip, const std::string& name, const std::string& vst3Path, std::string& err);
    std::vector<size_t> slotEffects(int clip) const;
    std::string effectName(size_t id) const;

    // ── Editing clips: none of these copies audio, the take stays whole ──
    int  arrSplit(int clip, long long clipFrame, std::string& err);                  // the new right-hand clip, 0 = failed
    bool arrCrop(int clip, long long fromFrame, long long toFrame, std::string& err); // keep only this part
    bool arrCut(int clip, long long fromFrame, long long toFrame, std::string& err);  // take this part out
    int arrMerge(const std::vector<int>& clips, std::string& err, bool keepOriginals = false);                  // one new clip, with gains and effects printed in

    // ── Export: what the clips really sound like, on its own thread ──────
    // format: 0..4 WAV (LeppSampleFormat), 5 MP3. rate 0 = the recording's own.
    bool arrExport(const std::vector<int>& clips, const std::string& path, int rate, int format, std::string& err);
    int  exportState() const { return m_exportState.load(); }   // 0 idle, 1 running, 2 finished, -1 failed
    std::string exportMessage() const { std::lock_guard<std::mutex> lk(m_exportMutex); return m_exportMessage; }
    size_t takesMemoryBytes() const;
    lepp_rec::Metronome& metronome() { return *m_metronome; }
    lepp_rec::TakePlayer& takePlayer() { return *m_takePlayer; }

    // ── Engine groups ────────────────────────────────────────────────────
    // Group 0 is the main engine (setMusicEngine/setInput above). Every other
    // group is one more engine playing AT THE SAME TIME, with its own input
    // (an input can only feed one group), its own effect chain, and its own
    // mixer strip. Ids are stable; 0 = failure (message in err).
    int  addGroup(const std::string& engineName, const std::string& inputName, std::string& err);
    size_t groupEffectStageCount(int id) const { auto* g = findGroup(id); return g && g->bridge ? g->bridge->effectStageCount() : 999; }   // tests
    bool removeGroup(int id);
    std::string setGroupEngine(int id, const std::string& engineName);
    std::string setGroupInput(int id, const std::string& inputName);
    // Each group has its own translation layer between its input and engine
    // (group 0's is setLayer()). "None" = events pass unchanged.
    std::string setGroupLayer(int id, const std::string& layerName);
    std::string groupLayerName(int id) const;
    ITranslationLayer* groupLayer(int id) const;
    bool groupCanSplitChannels(int id) const;
    // GraphicsInfo taps ONE group's engine at a time (games read that one).
    std::string setGraphicsGroup(int id);
    int graphicsGroup() const { return m_graphicsGroup; }
    std::vector<int> groupIds() const;
    std::string groupEngineName(int id) const;
    std::string groupInputName(int id) const;
    IMusicEngine* groupEngine(int id) const;       // id 0 = the main engine
    IInputHandler* groupInput(int id) const;       // id 0 = the main input
    lepp_rec::GroupMix* groupMix(int id) const;    // id 0 = the main strip
    // Which group (0 = main) already uses this input, or -1 if it is free.
    int groupUsingInput(const std::string& inputName) const;

    // ── GraphicsInfo ─────────────────────────────────────────────────────
    // Selection state the GRAPHICSINFO row edits directly (ControlPanel
    // owns the ImGui widgets; these are just the backing fields+mechanics).
    std::string& graphicsInfoImplNameRef() { return m_graphicsInfoImplName; }
    bool& graphicsInfoEnabledRef() { return m_graphicsInfoEnabled; }
    int& graphicsMaxKbRef() { return m_graphicsMaxKb; }
    float& graphicsMaxSecondsRef() { return m_graphicsMaxSeconds; }
    IGraphicsInfo* graphicsImpl() const { return m_graphicsImpl.get(); }
    void applyGraphicsBudgets();
    void teardownGraphics();
    // An engine swap that may FAIL: the current GraphicsInfo tap is put aside
    // (not retired) while the new engine is built; on success it is retired,
    // on failure the new engine's tap is discarded and the old one restored --
    // the old engine keeps playing into its own, still-alive queue.
    struct StashedGraphics {
        std::unique_ptr<SpscQueue<TapRecord, 512>> queue;
        std::unique_ptr<IGraphicsInfo> impl;
        bool enabled = false; std::string implName;
    };
    StashedGraphics stashGraphics();
    void retireStashedGraphics(StashedGraphics& g);
    void restoreStashedGraphics(StashedGraphics& g);
    void restorePreviousEngine();

    // Called once per frame from ControlPanelMain.cpp's main loop, AFTER it
    // releases ImGuiPanel::globalImGuiCallMutex() for the frame -- see the
    // original big comment (now on this function) for why this can't
    // happen synchronously inside a slot swap.
    void flushPendingDestroy();
    // The output device ("default" = follow Windows). Re-opens the audio API on it.
    std::string setOutputDevice(const std::string& selector);
    std::string outputDevice() const;

private:
    // Wraps `engine` with a GraphicsInfo tap if the row is on and the
    // implementation matches `engineName` -- shared tail of both rebuild
    // paths. Returns `engine` unchanged (bare) if graphics are off/mismatched.
    std::unique_ptr<IMusicEngine> maybeWrapGraphics(std::unique_ptr<IMusicEngine> engine,
                                                     const std::string& engineName,
                                                     std::string& outMismatchMsg, int forGroup = 0);
    int m_graphicsGroup = 0;          // which group GraphicsInfo taps
    bool graphicsOnMain() const { return m_graphicsGroup == 0; }

    std::unique_ptr<IInputHandler>     m_input;
    std::string m_inputName;
    int m_inputEngineRate = 0;        // output rate the live-input bus converts to
    void refreshInputRate();          // tell LiveAudioBus the new output (universal) rate
    std::string installAudioAPI(const std::string& name, int rate);   // shared by setAudioAPI / setAudioAPISampleRate
    // The universal sample rate everything from the engine onward runs at.
    // 0 = whatever the audio API picks; set by setAudioAPISampleRate() and kept
    // for every later API swap.
    int m_universalRate = 0;
    std::unique_ptr<lepp_rec::Looper>  m_looper = std::make_unique<lepp_rec::Looper>();
    std::unique_ptr<IAudioAPI>         m_api;
    std::unique_ptr<ITranslationLayer> m_layer;
    std::string m_layerName = "None";

    std::string m_soundApiName = "PortAudio";
    bool m_outputLost = false;            // the output failed to reopen: retried every second
    long long m_lastReopenMs = 0;
    std::string m_musicEngineName = "LEPPEW";
    bool m_musicEngineIsVst3 = false;
    std::string m_vst3EnginePath;
    LEPP_VST3::PluginClassInfo m_vst3EngineClass;

    std::unique_ptr<SpscQueue<TapRecord, 512>> m_graphicsQueue;
    std::unique_ptr<IGraphicsInfo>   m_graphicsImpl;
    std::string m_graphicsInfoImplName = "None";
    bool        m_graphicsInfoEnabled = false;
    int         m_graphicsMaxKb = 512;
    float       m_graphicsMaxSeconds = 8.0f;

    std::vector<std::unique_ptr<IInputHandler>>     m_retiredInputs;
    std::vector<std::unique_ptr<IAudioAPI>>         m_retiredApis;
    std::vector<std::unique_ptr<ITranslationLayer>> m_retiredLayers;
    // A tapped engine keeps pushing into its queue from the audio thread
    // until the swap/API retirement completes, so the queue (and the worker
    // draining it) must outlive it -- freed in flushPendingDestroy(), after
    // the retired APIs whose engines may still reference them.
    std::vector<std::unique_ptr<IGraphicsInfo>>              m_retiredGraphicsImpls;
    std::vector<std::unique_ptr<SpscQueue<TapRecord, 512>>>  m_retiredGraphicsQueues;

    // Owned here, borrowed by every audio API in turn (like the looper).
    std::unique_ptr<lepp_rec::GroupMix>   m_mainMix    = std::make_unique<lepp_rec::GroupMix>();
    std::unique_ptr<lepp_rec::Metronome>  m_metronome  = std::make_unique<lepp_rec::Metronome>();
    std::unique_ptr<lepp_rec::TakePlayer> m_takePlayer = std::make_unique<lepp_rec::TakePlayer>();
    std::unique_ptr<lepp_rec::TakeRecorder> m_takeRec = std::make_unique<lepp_rec::TakeRecorder>();
    std::unique_ptr<lepp_rec::CardInput> m_card = std::make_unique<lepp_rec::CardInput>();
    struct SlotFx { size_t id = 0; int clip = 0; std::shared_ptr<ISoundEffect> fx; };
    std::vector<SlotFx> m_slotFx;
    uint64_t m_cardLostAtStart = 0;
    std::vector<lepp_rec::CardInput::Device> m_cardDevices;
    void slotRebuild(int clip);
    void dropClipFx(int clip);
    struct RenderJob;
    bool buildRenderJob(const lepp_rec::Clip& c, int rate, RenderJob& job, std::string& err) const;
    std::thread m_exportThread;
    std::atomic<int> m_exportState{0};
    mutable std::mutex m_exportMutex;
    std::string m_exportMessage;
    std::vector<std::shared_ptr<Take>> m_takes;
    std::vector<std::shared_ptr<lepp_rec::Clip>> m_arr;
    int m_nextClipId = 1;
    void arrChanged() { m_takePlayer->setClips(m_arr); }
    int m_nextTakeId = 1;
    bool m_takeRecording = false;
    std::string groupDescription(int id) const;

    struct EngineGroup {
        int id = 0;
        std::string engineName, inputName;
        int rate = 0;                                  // the rate its engine/effects were built at
        std::unique_ptr<CoreSynthesisBridge> bridge;   // engine + note queue + effect chain
        std::unique_ptr<IInputHandler> input;
        std::unique_ptr<ITranslationLayer> layer;   // between its input and its engine
        std::string layerName = "None";
        std::unique_ptr<lepp_rec::GroupMix> mix = std::make_unique<lepp_rec::GroupMix>();
    };
    std::vector<std::unique_ptr<EngineGroup>> m_groups;
    std::vector<std::unique_ptr<EngineGroup>> m_retiredGroups;   // freed in flushPendingDestroy()
    int m_nextGroupId = 1;
    EngineGroup* findGroup(int id) const;
    mutable std::mutex m_groupListMutex;   // m_groups changes vs. a game's note thread
    class GameHostImpl;
    std::shared_ptr<GameHostImpl> m_gameHost;   // shared: the class is private to Runtime.cpp
    std::map<std::string, std::string> engineParams(const std::string& engineName, int rate) const;
    std::string buildGroupEngine(EngineGroup& g, const std::string& engineName);
    std::string buildGroupInput(EngineGroup& g, const std::string& inputName);
    void dispatchToGroup(EngineGroup& g, const InputEvent& ev);
    void attachStudio(IAudioAPI* api);     // hands the borrowed pieces to an API
    void detachStudio(IAudioAPI* api);     // ... and takes them back before it is retired
    void pushGroups();                     // the current group list -> the running API
    void rebuildGroupsForRate();           // after the output rate changed

    struct EffectEntry {
        size_t id = 0;
        int group = 0;                    // 0 = main chain, else that engine group's chain
        int channel = -1;                 // >= 0: on that engine channel only
        std::string name;                 // registry name, or the VST3 class name
        std::string vst3Path;             // non-empty = VST3 effect
        size_t stage = 0;                 // stage id inside the CURRENT api's bridge
        ISoundEffect* raw = nullptr;      // owned by that bridge
        std::string lastSaved;            // what is on disk now ("<name>_lepp_config"), to skip rewrites
    };
    std::vector<EffectEntry> m_effects;
    size_t m_nextEffectId = 1;
    static constexpr int kSlotGroup = -1;   // an effect on a clip or on the card, not in a bridge
    std::unique_ptr<ISoundEffect> createEffect(const EffectEntry& e, std::string& err, int rate = 0) const;
    std::unique_ptr<ISoundEffect> copySlotEffect(const EffectEntry& e, int rate, std::string& err) const;
    void rebuildEffects();               // re-create the chain in a freshly installed API
    // Last-used effect settings: "<name>_lepp_config" next to the loadable
    // (lepp.dll for built-ins, the .vst3 for plugins), or %APPDATA%\LEPP\effects
    // when that folder isn't writable. Saved every few seconds when changed,
    // and when an effect is removed / the API is rebuilt / on exit.
    std::string effectConfigPath(const EffectEntry& e, bool forWrite) const;
    void saveEffectSettings();
    long long m_lastEffectSaveMs = 0;

    std::unique_ptr<IGame> m_game;
    std::string m_gameName = "None";
    std::vector<std::unique_ptr<IGame>> m_retiredGames;
    void repointGame();
    void retireGame();
    bool m_muted = false;
    bool m_recording = false;
};

} // namespace lepp
