#pragma once
#include <string>
#include <vector>
#include <optional>
#include <atomic>
#include <unordered_map>
#include <mutex>
#include <array>
#include <memory>
#include <fstream>
#include <chrono>
#include <thread>
#include <any>
#include <cstdint>
#include "Config.h"
#include "ENGINES_PARAMS.h"
#include "IMusicEngine.h"
#include "ISoundEffect.h"
#include "dr_wav.h"
#include "Looper.h"
#include "WavFormat.h"
#include "Recording/LookaheadLimiter.h"
#include "Recording/InputClock.h"
#include "LiveClockBridge.h"
#include "Studio.h"


// #if USE_SYNTHESIS_ENGINE != 3
// #include <immintrin.h>
// #endif

// using SampleDataMap = SampleStorage;

const float BRIDGE_COMPENSATING_GAIN = 1.75f;
const float BRIDGE_MASTER_VOLUME_LEVEL = 1.0f;
const float BRIDGE_FINAL_MIX_GAIN = BRIDGE_COMPENSATING_GAIN * BRIDGE_MASTER_VOLUME_LEVEL;

// --- Shared Note Command Structure ---
// #if USE_SYNTHESIS_ENGINE != 3
// struct BRIDGE_NoteCommand {
//     std::string noteName;
//     bool isNoteOn;
//     std::optional<double> timeToNextNote;
//     std::atomic<bool> isPending { false }; 
// };
// #endif

// class CoreSynthesisBridge {
// public:
//     CoreSynthesisBridge();

//     // Logic called by any Audio API (PortAudio, WASAPI, etc.)
//     bool init(const SampleDataMap& samples, int sample_rate, int buffer_size);
//     void noteOn(const std::string& note_name, std::optional<double> timeToNextNote);
//     void noteOff(const std::string& note_name);
//     void render(float* outputBuffer, unsigned long frameCount);

// private:
//     std::atomic<long long> m_globalSampleCounter{0};
//     int currentSampleRate = 44100;

// #if USE_SYNTHESIS_ENGINE == 3
//     std::optional<NoteInstanceType> voiceManager; 
// #elif USE_SYNTHESIS_ENGINE == 4
//     maxiOsc maxiOscillators[MAX_POLYPHONY];
//     maxiEnv maxiEnvelopes[MAX_POLYPHONY];
//     double maxiFrequencies[MAX_POLYPHONY] = {0.0};
//     bool maxiVoiceActive[MAX_POLYPHONY] = {false};
//     std::string maxiNoteNames[MAX_POLYPHONY];
//     std::unordered_map<std::string, double> maxiPitchMap; 
//     std::unordered_map<std::string, int> maxiActiveNotes; 
//     std::recursive_mutex maxiMutex;
//     double parseNoteToFrequency(const std::string& noteName);
// #else
//     using NoteInstance = NoteInstanceType;
//     std::array<NoteInstance, MAX_POLYPHONY> voicePool;
//     std::array<std::atomic<int>, MAX_POLYPHONY> voiceStatusTracker; 
//     std::unordered_map<std::string, int> activeNoteToVoiceIndex;
//     const SampleDataMap* preloadedSamplesRef = nullptr; 
//     std::array<std::atomic<int>, MAX_POLYPHONY> freeVoiceStack;
//     std::atomic<int> freeVoiceStackPointer { MAX_POLYPHONY }; 
//     std::recursive_mutex audioMutex;

//     static constexpr int COMMAND_QUEUE_SIZE = 16;
//     std::array<NoteCommand, COMMAND_QUEUE_SIZE> commandQueue; 
//     std::atomic<int> commandWriteIndex { 0 }; 
//     std::atomic<int> commandReadIndex { 0 }; 

//     void processNoteOnInternal(const std::string& note_name, std::optional<double> timeToNextNote);
//     void processNoteOffInternal(const std::string& note_name);
// #endif
// };


class CoreSynthesisBridge {
public:
    CoreSynthesisBridge();
    ~CoreSynthesisBridge();

    // The Socket accepts a new Engine Cartridge, a folder, and parameters
    // bool init(std::unique_ptr<IMusicEngine> engine, const std::string& samples_folder, int sample_rate, int buffer_size, const std::map<std::string, std::string>& synth_params);
    bool init(std::unique_ptr<IMusicEngine> engine, const std::map<std::string, std::string>& synth_params);
    
    
    // Replace the active engine in place. Uses the SAME engineMutex that
    // render() already holds — so this briefly waits for the current audio
    // block to finish, exactly like a noteOn does. No stream teardown.
    bool swapEngine(std::unique_ptr<IMusicEngine> newEngine,
                    const std::map<std::string, std::string>& params);
    
    
    void noteOn(const std::string& note_name, std::optional<double> timeToNextNote);
    void noteOff(const std::string& note_name);
    // Payload-carrying variants (forward `extra` to the engine's std::any overloads).
    void noteOn(const std::string& note_name, std::optional<double> timeToNextNote, const std::any& extra);
    // Real-velocity variant — the plain overloads above hardcode 0.85f here;
    // this one forwards whatever the caller actually measured (MIDI velocity,
    // keyboard press force if ever supported, etc.) straight to the engine.
    void noteOn(const std::string& note_name, float velocity, int channel,
                std::optional<double> timeToNextNote, const std::any& extra);
    void noteOff(const std::string& note_name, const std::any& extra);
    // Channel-aware noteOff — the counterpart to the velocity+channel
    // noteOn above. Previously every noteOff path hardcoded channel 0.
    void noteOff(const std::string& note_name, int channel, const std::any& extra);

    // Raw (opaque payload) path -- external/SDK callers. Synchronous: takes
    // engineMutex (after replaying any queued typed notes, so order holds),
    // so `payload` only needs to live for the call. Returns the engine's
    // own accept/reject.
    bool noteOnRaw(const void* payload);
    void noteOffRaw(const void* payload);
    // Non-blocking variant for self-contained payloads: `size` bytes are
    // copied into the command ring and the engine gets a pointer to that
    // copy at the top of the next block.
    void noteRawCopy(bool isOn, const void* data, size_t size) { enqueueRaw(isOn, data, size); }

    void render(float* outputBuffer, unsigned long frameCount);

    // Health of the audio thread, for the UI. load: render time / block length
    // (1.0 = out of time). takePeaks() reads and resets the peaks.
    float loadAverage() const { return m_load.load(std::memory_order_relaxed); }
    float takeLoadPeak() { return m_loadPeak.exchange(0.0f, std::memory_order_relaxed); }
    uint64_t overruns() const { return m_overruns.load(std::memory_order_relaxed); }
    uint64_t lockMisses() const { return m_lockMisses.load(std::memory_order_relaxed); }
    float takeLimiterGain() { return m_limMin.exchange(1.0f, std::memory_order_relaxed); }
    bool channelFxSkipped() const { return m_channelFxSkipped.load(std::memory_order_relaxed); }

    // ── Engine-level default recording (WAV + a parallel note-events TXT) ──
    // Lives here, not in GameEngine, so any orchestrator that owns a bridge
    // (the old GameEngine/VisualTest demo, or the new control panel) gets it
    // for free — it hooks noteOn/noteOff/render directly instead of reaching
    // up into a GameEngine singleton.
    bool startRecording() { return startRecording(lepp_rec::SampleFormat::Float32); }
    // Session WAV in the chosen format (16/24/32-bit PCM, 32/64-bit float).
    bool startRecording(lepp_rec::SampleFormat format);

    // The looper runs after the effect chain, before the session WAV tap. It
    // is OWNED by the runtime (a loop survives audio-API and sample-rate
    // swaps); the bridge only borrows it. nullptr = no looper.
    // Takes engineMutex, which render() holds for its whole block: once this
    // returns, no block of THIS bridge is still inside the old looper.
    void setLooper(lepp_rec::Looper* l) {
        std::lock_guard<std::mutex> lock(engineMutex);
        m_looper.store(l, std::memory_order_release);
    }
    void stopRecording();
    bool isRecording() const { return m_recording.load(std::memory_order_relaxed); }

    // ── Takes (the Recording screen) ───────────────────────────────────────
    // Same session WAV as startRecording(format), plus:
    //   armFrame : nothing is written before this output frame (a count-in);
    //              -1 = start with the next block. Sample-accurate.
    //   stems    : every group's own track (pre-fader, post-effects) is
    //              written next to the mix as <stamp>_stem<N>_<name>.wav.
    bool startTake(lepp_rec::SampleFormat format, long long armFrame, bool stems);
    // Frames still to go before the armed take really starts (0 = recording).
    long long framesUntilTakeStarts() const {
        const long long a = m_recordArmFrame.load(std::memory_order_relaxed);
        const long long now = m_globalSampleCounter.load(std::memory_order_relaxed);
        return (isRecording() && a > now) ? a - now : 0;
    }
    const std::string& lastTakeStamp() const { return m_recordStamp; }
    long long currentFrame() const { return m_globalSampleCounter.load(std::memory_order_relaxed); }

    // ── Engine groups / studio (all OWNED by the Runtime, borrowed here) ───
    // The main engine (+ its effect chain) is group 0, mixed through
    // `mainMix`. Each extra group is its own bridge (its own engine, note
    // queue and effect chain) rendered and mixed in after it. Taking
    // engineMutex in these setters means: once they return, no block of
    // THIS bridge still uses the old pointers.
    struct Group { CoreSynthesisBridge* bridge; lepp_rec::GroupMix* mix; };
    void setGroups(lepp_rec::GroupMix* mainMix, std::vector<Group> groups) {
        {   // swap, never copy, under the lock; the old list is freed after it
            std::lock_guard<std::mutex> lock(engineMutex);
            m_mainMix = mainMix;
            m_groups.swap(groups);
        }
    }
    void setMetronome(lepp_rec::Metronome* m) { std::lock_guard<std::mutex> lock(engineMutex); m_metronome = m; }
    void setTakePlayer(lepp_rec::TakePlayer* p) { std::lock_guard<std::mutex> lock(engineMutex); m_takePlayer = p; }
    // The in-RAM take (mix + every group, see Studio.h TakeRecorder).
    void setTakeRecorder(lepp_rec::TakeRecorder* r) { std::lock_guard<std::mutex> lock(engineMutex); m_takeRec = r; }
    // A GROUP bridge logs its notes into its own strip's RAM track.
    void setOwnMix(lepp_rec::GroupMix* m) { std::lock_guard<std::mutex> lock(engineMutex); m_ownMix = m; }
    // Waits out the block in flight (after this, no block is inside a capture).
    void syncWithAudio() { std::lock_guard<std::mutex> lock(engineMutex); }

    // IAudioAPI::getEngine() forwards here so callers (the control panel, for
    // channel count / mute / pause) can reach the live engine without the
    // bridge exposing its whole internals. Raw pointer: lifetime is owned by
    // this bridge's activeEngine, never by the caller.
    IMusicEngine* getActiveEngine() const { return activeEngine.get(); }

    // ── Live effect-chain mutation (control panel's sequential circuit) ────
    // Unlike buildEffectChain() (JSON blob parsed once at init), these let the
    // panel add/remove stages while the engine keeps running. Guarded by
    // engineMutex — the same lock render() already holds for its whole
    // duration — so a stage never gets torn out mid-buffer.
    // `channelIndex` is std::nullopt for a plain sequential stage; a real
    // index (0..N-1) tags a stage as one parallel slot of a multi-channel
    // fan-out stage — see comment on renderChannel() in IMusicEngine.h for
    // why that tag doesn't yet change how the audio is actually rendered.
    struct EffectStageHandle { size_t id; };
    EffectStageHandle addEffectStage(std::unique_ptr<ISoundEffect> fx, std::optional<int> channelIndex = std::nullopt);
    void removeEffectStage(EffectStageHandle handle);
    size_t effectStageCount() const;
    int sampleRate() const { return m_sampleRate; }

private:
    void renderLocked(float* outputBuffer, unsigned long frameCount);
    void renderEngine(float* outputBuffer, unsigned long frameCount);   // the engine on ITS clock (the input card's)
    // The one clock correction, at the very end (see InputClock.h).
    LiveClockBridge m_outConvL, m_outConvR;
    DriftController m_outDrift;
    std::vector<float> m_engBuf, m_convInL, m_convInR, m_convOutL, m_convOutR;
    int m_outConvRate = 0, m_lastOwner = 0;
    uint64_t m_lastPulls = 0;
    int m_ownerQuiet = 0, m_cardQuiet = 1000, m_busQuiet = 1000;
    uint64_t m_lastCardAlive = 0, m_lastBusAlive = 0;
public:
    double outputDriftPpm() const { return m_outPpm.load(std::memory_order_relaxed); }
    int clockOwner() const { return m_lastOwner; }   // 0 = output keeps time, 1 = card input, 2 = guitar bus
private:
    std::atomic<double> m_outPpm{ 0.0 };
    void limitMaster(float* out, unsigned long frameCount);
    std::atomic<float> m_load{0.0f}, m_loadPeak{0.0f}, m_limMin{1.0f};
    std::atomic<uint64_t> m_overruns{0}, m_lockMisses{0};
    std::atomic<bool> m_channelFxSkipped{false};
    float m_limGain = 1.0f;
    lepp_rec::LookaheadLimiter m_lim;   // audio thread only (limitMaster runs outside engineMutex)
    int m_limRate = 0;
    float m_lastOut[2] = { 0.0f, 0.0f };   // the last sample sent, for a fade instead of a step
    std::chrono::steady_clock::time_point m_lastStart{};
    double m_lastBlockSec = 0.0;
    bool m_lastStartValid = false;
    std::unique_ptr<IMusicEngine> activeEngine;
    // Held by render() for its block, and briefly by swap/effect edits. Note
    // events do NOT take it any more (see the command ring below), so a UI/
    // input thread can never make the real-time audio thread wait on it.
    mutable std::mutex engineMutex;
    std::atomic<long long> m_globalSampleCounter{0};

    // ── Note-command ring (multi-producer -> audio thread) ────────────────
    // Every noteOn/noteOff overload records WHICH engine overload it maps to
    // plus its exact arguments, and render() replays them in order at the top
    // of the next block -- the same moment they took effect before (a note
    // arriving mid-block used to wait on engineMutex until the block ended).
    // Producers serialize among themselves on m_cmdProducerMutex, which the
    // audio thread never touches. Slots are overwritten (never destroyed) by
    // producers, so no string/any is freed on the audio thread. If the ring
    // is full (stream paused/not running), the producer falls back to the old
    // synchronous path: take engineMutex, replay everything pending, apply.
    struct NoteCmd {
        enum class Kind : uint8_t { OnFull, OnExtra, OffFull, OffExtra, RawOn, RawOff } kind = Kind::OnFull;
        std::string name;
        std::optional<double> timeToNextNote;
        std::any extra;
        float velocity = 0.85f;
        int channel = 0;
        std::vector<uint8_t> bytes;   // RawOn/RawOff: copied payload (capacity reused)
    };
    static constexpr size_t kCmdCapacity = 1024;   // power of two
    std::vector<NoteCmd> m_cmdRing = std::vector<NoteCmd>(kCmdCapacity);
    std::atomic<size_t> m_cmdWrite{0};
    std::atomic<size_t> m_cmdRead{0};
    std::mutex m_cmdProducerMutex;
    void enqueueNote(NoteCmd::Kind kind, const std::string& name, float velocity, int channel,
                     std::optional<double> t, const std::any& extra);
    void enqueueRaw(bool isOn, const void* data, size_t size);
    void drainNoteCommands();                       // caller holds engineMutex
    void applyNoteCommand(const NoteCmd& c);        // caller holds engineMutex

    std::atomic<bool> m_recording{false};
    size_t m_recordGap = 0;            // audio thread: dropped samples still to write as silence
    std::mutex m_recordMutex;          // guards m_wavWriter only -- never taken by render()
    drwav m_wavWriter{};
    std::string m_currentWavPath;
    // Format conversion + 4 GB rollover, both on the writer thread. A RIFF WAV
    // cannot exceed 4 GB (32-bit sizes), so a long take continues in
    // _part2, _part3... files instead of corrupting (64-bit stereo at 48 kHz
    // reaches 4 GB in ~93 minutes).
    lepp_rec::WavConverter m_wavConv;
    lepp_rec::SampleFormat m_wavFormat = lepp_rec::SampleFormat::Float32;
    uint64_t    m_wavBytes = 0;
    int         m_wavPart = 1;
    std::string m_recordStamp;
    std::string wavTempPath() const;
    bool        openWavPart();
    void        closeWavPart(const std::string& finalPath);
    std::atomic<lepp_rec::Looper*> m_looper{nullptr};
    std::mutex m_noteLogMutex;         // guards m_noteLogFile across start/stop vs the writer thread
    std::ofstream m_noteLogFile;
    std::string m_currentNoteLogPath;

    // ── Sample-accurate note log ───────────────────────────────────────────
    // Notes used to be stamped with the CALLER's wall clock, but they only
    // sound when render() drains them at the top of the next block -- so the
    // log was off from the WAV by up to one buffer (43 ms at 2048 frames) of
    // random jitter. Now the audio thread stamps each note with the exact
    // frame it was applied at, pushes it into this SPSC ring (fixed-size
    // POD, no allocation), and the writer thread formats it to disk.
    struct NoteLogEvent { long long frame; bool isDown; char name[32]; };
    static constexpr size_t kNoteLogCapacity = 4096;   // power of two
    std::array<NoteLogEvent, kNoteLogCapacity> m_noteLogRing{};
    std::atomic<size_t> m_noteLogWrite{0};             // audio thread
    std::atomic<size_t> m_noteLogRead{0};              // writer thread
    long long m_recordStartFrame = -1;                 // audio thread: frame of the first recorded sample
    std::atomic<long long> m_recordStartFrameShared{-1};
    std::atomic<uint64_t> m_recordFramesWritten{0};    // writer thread: exact take length
    void pushNoteLog(const std::string& name, bool isDown);   // audio thread, lock-free
    void drainNoteLog();                                      // writer thread

    // ── Real-time-safe recording pipeline ──────────────────────────────────
    // render() used to call drwav_write_pcm_frames() (blocking disk I/O)
    // directly on the WASAPI callback thread, while holding engineMutex.
    // Any disk stall there (seek, AV scan, OS paging) stalled the *live*
    // audio callback along with it -- that's what produced both the
    // aliasing/clicking and the stutters, in the recording AND in what you
    // hear live while recording. Fix (the same shape every real DAW uses):
    // render() only ever does a lock-free, non-blocking push of samples into
    // a ring buffer; a dedicated writer thread drains that ring and does the
    // actual (blocking) file I/O, entirely off the real-time path.
    // Capacity is a power of two so ring indices can be masked instead of
    // modulo'd; 1<<20 interleaved-stereo floats is ~10s of headroom at
    // 48kHz -- comfortably more than any real disk stall should ever need.
    static constexpr size_t kRecordRingCapacity = 1u << 20;
    std::vector<float> m_recordRing;
    std::atomic<size_t> m_recordRingWrite{0}; // producer-owned (render())
    std::atomic<size_t> m_recordRingRead{0};  // consumer-owned (writer thread)
    std::atomic<uint64_t> m_recordDroppedSamples{0};
    std::thread m_recordWriterThread;
    std::atomic<bool> m_recordWriterRunning{false};

    // Non-blocking: drops (and counts) samples instead of ever stalling the
    // caller if the writer thread somehow falls more than kRecordRingCapacity
    // behind. Safe to call from render() unconditionally.
    void pushRecordSamples(const float* interleaved, size_t sampleCount);
    // Runs on m_recordWriterThread: drains the ring (blocking file I/O lives
    // here, never on the audio thread) until told to stop AND the ring is
    // empty -- so stopRecording() never truncates the tail of the take.
    void recordWriterLoop();

    // ── Post-render insert effects (default EMPTY == None == unchanged) ───────
    // Built from a "sound_effects" JSON array in the engine params, e.g.
    //   "sound_effects": "[{\"type\":\"amp\", \"amp_model\":\"lead\", ...}]"
    // Applied in order to the rendered stereo buffer before it leaves the bridge.
    struct EffectEntry {
        size_t id;
        std::optional<int> channelIndex;   // see addEffectStage() comment
        std::unique_ptr<ISoundEffect> fx;
    };
    std::vector<EffectEntry> effects;

    // Studio (see setGroups()). m_groupScratch is sized once in the
    // constructor: the audio thread never allocates for a group.
    lepp_rec::GroupMix* m_mainMix = nullptr;
    std::vector<Group> m_groups;
    lepp_rec::Metronome* m_metronome = nullptr;
    lepp_rec::TakePlayer* m_takePlayer = nullptr;
    lepp_rec::TakeRecorder* m_takeRec = nullptr;
    void attachDeck(IMusicEngine& engine);
    void detachDeck(IMusicEngine& engine);
    std::vector<float> m_cardScratch = std::vector<float>(1u << 16, 0.0f);   // 32k stereo frames: no real block is longer
    void cardScratchTooSmall(unsigned long) {}                               // such a block simply carries no card input
    lepp_rec::GroupMix* m_ownMix = nullptr;
    static constexpr size_t kGroupChunk = 4096;
    std::vector<float> m_groupScratch = std::vector<float>(kGroupChunk * 2);
    std::atomic<long long> m_recordArmFrame{-1};
    bool m_takeStems = false;
    void mixGroups(float* out, unsigned long frameCount, long long recOffset, long long takeOffset);

    // Per-channel effects (stages with a channelIndex): the engine renders
    // its channels apart into m_split, each channel runs its own stages, the
    // channels are summed, then the group's ordinary stages run on the sum.
    static constexpr int    kMaxSplitChannels = 32;
    static constexpr size_t kSplitChunk = 2048;
    std::vector<float> m_split = std::vector<float>((size_t)kMaxSplitChannels * kSplitChunk * 2);
    bool m_hasChannelFx = false;            // guarded by engineMutex
    void refreshChannelFx() { m_hasChannelFx = false; for (auto& e : effects) if (e.channelIndex) m_hasChannelFx = true; }
    bool renderSplit(float* out, unsigned long frameCount, long long blockStart);
    std::atomic<size_t> m_nextEffectStageId{1};
    int m_sampleRate = SAMPLE_RATE;
    void buildEffectChain(const std::map<std::string, std::string>& synth_params);
};