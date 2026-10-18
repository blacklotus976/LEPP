// Looper.h -- sample-accurate looper with overdub, undo/redo and waveform peaks.
//
// Where it sits: CoreSynthesisBridge::render() calls process() after the effect
// chain, on the audio thread. `io` holds what you are playing right now; the
// looper records it and adds the loop's playback on top. The session WAV
// (bridge recorder) taps the result, so it holds both.
//
// Real-time rules kept here:
//   * process() never allocates, locks, waits or touches the disk.
//   * Audio is stored in fixed-size chunks that the worker thread allocates
//     AHEAD of the write position (and zeroes for overdub layers). The audio
//     thread only writes into chunks already published to it.
//   * Commands (press, undo, ...) reach the audio thread through a small ring,
//     each stamped with the QueryPerformanceCounter time of the press.
//
// Timing: a press is mapped from its QPC time to the engine frame you were
// HEARING when you pressed (render clock minus output latency). Because that
// moment is already in the past when the command is processed, the looper
// keeps a ~2.7 s pre-roll of what you played, so a loop's start and end land
// on the exact frame of the press, not on the next audio block. (At a 2048
// frame block, block-quantised presses were up to 43 ms off.)
//
// State machine (one footswitch, like a hardware looper):
//   Empty --press--> Recording --press--> Playing --press--> Overdubbing
//                                           ^  \--stop--> Stopped  |
//                                           +-------press----------+
//   undo / redo step through overdub layers; clear empties everything.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "WavFormat.h"

namespace lepp_rec {

class Looper {
public:
    enum class State : int { Empty = 0, Recording = 1, Playing = 2, Overdubbing = 3, Stopped = 4 };

    static constexpr int       kChunkShift   = 15;                    // 32768 frames per chunk
    static constexpr long long kChunkFrames  = 1LL << kChunkShift;
    static constexpr int       kMaxChunks    = 8192;                  // ~93 min per layer at 48 kHz
    static constexpr int       kMaxLayers    = 32;                    // base + 31 overdubs
    static constexpr int       kPeak0        = 256;                   // frames per level-0 peak
    static constexpr int       kPeak1        = 4096;                  // frames per level-1 peak
    static constexpr long long kPrerollFrames = 1LL << 17;            // ~2.7 s at 48 kHz

    Looper();
    ~Looper();

    // ── control: any thread ─────────────────────────────────────────────
    // `qpc` = QueryPerformanceCounter at the moment of the press; 0 = now.
    void press(int64_t qpc = 0);
    void stop(int64_t qpc = 0);     // Playing/Overdubbing -> Stopped; Stopped -> Playing from the top
    void undo();
    void redo();
    void clear();
    void setLoopGain(float g)      { m_loopGain.store(g, std::memory_order_relaxed); }
    float loopGain() const         { return m_loopGain.load(std::memory_order_relaxed); }
    // Output latency to subtract when mapping a press time to the heard frame.
    // < 0 (default): one audio block, measured from process().
    void setLatencyFrames(int frames) { m_latencyOverride.store(frames, std::memory_order_relaxed); }

    // ── status: any thread ──────────────────────────────────────────────
    State     state() const       { return (State)m_stateShared.load(std::memory_order_acquire); }
    long long loopLength() const  { return m_loopLenShared.load(std::memory_order_acquire); }
    long long position() const    { return m_posShared.load(std::memory_order_relaxed); }
    long long recordedFrames() const { return m_layers[0].written.load(std::memory_order_relaxed); }
    int       layerCount() const  { return m_activeShared.load(std::memory_order_acquire); }
    int       redoCount() const   { return m_totalShared.load(std::memory_order_acquire) - layerCount(); }
    int       sampleRate() const  { return m_sr.load(std::memory_order_relaxed); }
    uint64_t  droppedFrames() const { return m_dropped.load(std::memory_order_relaxed); }

    // Waveform for the UI: `buckets` min/max pairs (mono mix of L/R) of one
    // layer over [startFrame, endFrame). Reads the peak pyramid, never audio.
    // Returns the number of buckets filled.
    int peaks(int layer, long long startFrame, long long endFrame, int buckets,
              float* outMin, float* outMax) const;

    // Writes the current loop (all active layers summed, seam-crossfaded) as
    // a WAV. Runs on the caller's thread; the audio thread is not touched.
    bool exportLoop(const std::string& path, SampleFormat fmt) const;

    // ── audio thread ────────────────────────────────────────────────────
    // `io`: interleaved stereo, frames long. `frameStart`: engine frame of io[0].
    void process(float* io, size_t frames, long long frameStart, int sampleRate);

private:
    struct Layer {
        std::unique_ptr<float*[]> chunks;           // kMaxChunks entries
        std::atomic<int>       nChunks{0};          // published by the worker (release)
        std::atomic<long long> written{0};          // base layer: frames recorded so far
        std::atomic<long long> peaksDone{0};        // base layer: frames with level-0 peaks
        std::atomic<bool>      dirty{false};        // overdub layer changed: worker re-peaks it
    };
    // Chunk layout: [2*kChunkFrames samples][peak0 min/max][peak1 min/max]
    static constexpr size_t kPeak0PerChunk = (size_t)(kChunkFrames / kPeak0);
    static constexpr size_t kPeak1PerChunk = (size_t)(kChunkFrames / kPeak1);
    static constexpr size_t kChunkFloats   = 2 * (size_t)kChunkFrames + 2 * kPeak0PerChunk + 2 * kPeak1PerChunk;

    enum class CmdType : uint8_t { Press, Stop, Undo, Redo, Clear };
    struct Cmd { CmdType type; int64_t qpc; };
    static constexpr size_t kCmdCap = 256;

    // audio-thread helpers
    inline float* frameAt(const Layer& l, long long f) const;
    long long mapQpcToFrame(int64_t qpc, long long frameStart, int sr) const;
    void applyCommand(const Cmd& c, long long frameStart, int sr);
    void retroCopy(Layer& dst, long long dstIndex, long long fromAbs, long long toAbs, bool sum, float gain);

    // worker thread
    void workerLoop();
    bool ensureChunks(Layer& l, int count, bool zero);
    void freeChunksFrom(Layer& l, int first);
    void buildPeaks(Layer& l, long long from, long long to);

    void post(CmdType t, int64_t qpc);

    std::array<Layer, kMaxLayers> m_layers;
    std::unique_ptr<float[]> m_preroll;              // 2 * kPrerollFrames, indexed by abs frame

    // command ring (multi-producer under m_cmdMutex, single consumer: audio)
    std::array<Cmd, kCmdCap> m_cmds{};
    std::atomic<size_t> m_cmdW{0}, m_cmdR{0};
    std::mutex m_cmdMutex;

    // audio-thread-only state
    State     m_state = State::Empty;
    long long m_recStart = 0;        // abs frame of base sample 0
    long long m_origin = 0;          // abs frame where loop position 0 sits
    long long m_len = 0;             // loop length in frames
    long long m_tailEnd = 0;         // base keeps recording until this index (seam crossfade tail)
    long long m_xfade = 0;           // seam crossfade length
    long long m_seamFrom = 0;        // abs frame from which the seam crossfade applies (the first wrap)
    long long m_fadeInLeft = 0;      // playback fade-in after (re)start
    int       m_active = 0;          // layers audible (1 = base only)
    int       m_total = 0;           // layers that exist (>= m_active; the rest are redo)
    int       m_dubLayer = -1;       // overdub target, -1 = none
    float     m_dubGain = 0.0f;      // overdub punch in/out ramp (0..1)
    bool      m_pendingDub = false;  // press arrived before the spare layer was ready
    int64_t   m_prevQpc = 0;         // clock model: QPC and frame at the previous block
    long long m_prevFrame = 0;
    int       m_lastBlock = 0;

    // shared with UI / worker
    std::atomic<int>       m_stateShared{0};
    std::atomic<long long> m_loopLenShared{0};
    std::atomic<long long> m_posShared{0};
    std::atomic<int>       m_activeShared{0};
    std::atomic<int>       m_totalShared{0};
    std::atomic<int>       m_sr{48000};
    std::atomic<float>     m_loopGain{1.0f};
    std::atomic<int>       m_latencyOverride{-1};
    std::atomic<uint64_t>  m_dropped{0};
    std::atomic<int>       m_spareIdx{-1};           // worker: layer index that is allocated + zeroed for L
    std::atomic<bool>      m_spareReady{false};
    std::atomic<uint32_t>  m_clearGen{0};            // audio bumps on clear; worker frees memory

    std::thread       m_worker;
    std::atomic<bool> m_workerRun{true};
    int64_t           m_qpcFreq = 1;
};

} // namespace lepp_rec
