// // // IdentityForwardEngine.h
// // // An IMusicEngine that produces NO synthesis. It simply forwards live captured
// // // audio (mono, from LiveAudioBus) to its stereo output, so the bridge's
// // // ISoundEffect chain (e.g. the amp) can process a real plugged-in guitar
// // // exactly like any synthesized source. Note events are ignored — the audio
// // // arrives on the audio plane (LiveAudioBus), not the control plane.
// // //
// // // Latency note: capture stream → ring buffer → render stream is two streams +
// // // a small buffer, so it is low but NOT as low as a true single duplex stream.
// // // Keep capture/output buffers small (ASIO/WASAPI) for playable monitoring.
// // #pragma once
// // #include "IMusicEngine.h"
// // #include <vector>

// // class IdentityForwardEngine : public IMusicEngine {
// // public:
// //     bool init(const std::string& samples_folder,
// //               const std::map<std::string, std::string>& params) override;
// //     bool noteOn(const std::string&, std::optional<double>) override { return true; }   // ignored
// //     void noteOff(const std::string&) override {}                                       // ignored
// //     void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override;
// //     void shutdown() override {}

// // private:
// //     std::vector<float> monoScratch;
// //     float inputTrim = 1.0f;     // pre-effects gain on the captured signal
// // };








// // IdentityForwardEngine.h
// #pragma once
// #include "IMusicEngine.h"
// #include <vector>
// #include <memory>
// #include <atomic>

// class IdentityScopePanel;

// class IdentityForwardEngine : public IMusicEngine {
// public:
//     IdentityForwardEngine();                           // <-- ADD
//     ~IdentityForwardEngine() override;                 // <-- ADD

//     bool init(const std::string& samples_folder,
//               const std::map<std::string, std::string>& params, bool openScreen = true) override;
//     bool noteOn(const std::string&, std::optional<double>) override { return true; }
//     void noteOff(const std::string&) override {}
//     void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override;
//     void shutdown() override;

//     // Show/hide the live waveform scope (non‑blocking, non‑consuming)
//     void showScope(bool show);
//     bool isScopeVisible() const;


//     // --- IChannel overrides ---
//     int getChannelCount() const override { return 1; }
//     std::string getChannelName(int) const override { return "Main"; }
//     void setChannelPreset(int, int) override {}
//     int  getChannelPreset(int) const override { return 0; }
//     void setChannelVolume(int, float) override {}
//     float getChannelVolume(int) const override { return 1.0f; }
//     void setChannelMute(int, bool) override {}
//     bool getChannelMute(int) const override { return false; }

//     // --- UI overrides (the engine already has its own Win32 scope panel) ---
//     void renderUI() override {}
//     void renderChannelUI() override {}
//     bool isUIVisible() const override { return m_uiVisible; }
//     void setUIVisible(bool vis) override { m_uiVisible = vis; }

//     // --- Extended note events (forward to plain noteOn/Off, which are no-ops) ---
//     bool noteOn(const std::string& noteName, float velocity, int channel,
//                 std::optional<double> timeToNextNote = std::nullopt,
//                 const std::any& extra = {}) override {
//         return noteOn(noteName, timeToNextNote);
//     }
//     void noteOff(const std::string& noteName, int channel,
//                 const std::any& extra = {}) override {
//         noteOff(noteName);
//     }

// private:
//     std::vector<float> monoScratch;
//     bool openUi = false;
//     std::unique_ptr<IdentityScopePanel> m_scopePanel;
//     std::atomic<bool> m_scopeVisible{false};
//     bool m_uiVisible = true;
// };
// IdentityForwardEngine.h
#pragma once
#include "IMusicEngine.h"
#include <vector>
#include <memory>
#include <atomic>
#include <mutex>

class IdentityScopePanel;

class IdentityForwardEngine : public IMusicEngine {
public:
    IdentityForwardEngine();
    ~IdentityForwardEngine() override;

    // ─── init – only the dictionary ──────────────────────────────────────────
    bool init(const std::map<std::string, std::string>& params) override;

    bool noteOn(const std::string&, std::optional<double>) override { return true; }
    void noteOff(const std::string&) override {}
    void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override;
    void shutdown() override;

    // ─── Scope control (existing) ──────────────────────────────────────────
    void showScope(bool show);
    bool isScopeVisible() const;

    // ─── Loop pedal: record + loop playback ─────────────────────────────────
    // Deliberately simple: captures whatever this engine is already
    // forwarding (LiveAudioBus, mono) into an in-memory buffer while
    // recording is on, and can play a (trimmed) captured buffer back on a
    // continuous loop, mixed ADDITIVELY with the live passthrough -- so
    // playing live over your own loop (the whole point of a loop pedal)
    // just works, exactly like a real loop pedal (Boss RC-class).
    void startLoopRecording();
    // Stops recording and returns the raw captured mono buffer (for the
    // trim/preview popup to work with); this engine keeps no reference to
    // it until setLoopBuffer() hands a (possibly trimmed) copy back.
    std::vector<float> stopLoopRecording();
    bool isLoopRecording() const { return m_loopRecording.load(std::memory_order_relaxed); }
    // Sets (or, with an empty vector, clears) the loop to play back.
    // Restarts playback position at 0.
    void setLoopBuffer(std::vector<float> trimmedMono);
    void setLoopPlaying(bool playing) { m_loopPlaying.store(playing, std::memory_order_relaxed); }
    bool isLoopPlaying() const { return m_loopPlaying.load(std::memory_order_relaxed); }
    bool hasLoopBuffer() const { return m_hasLoopBuffer.load(std::memory_order_relaxed); }

    // One-shot preview playback (for the trim popup's "Play Selection"
    // button) -- plays `mono` through once, additively, then stops on its
    // own; entirely separate from the looping buffer above.
    void playPreview(std::vector<float> mono);
    bool isPreviewPlaying() const { return m_previewPlaying.load(std::memory_order_relaxed); }

    // --- IChannel overrides ---
    int getChannelCount() const override { return 1; }
    std::string getChannelName(int) const override { return "Main"; }
    void setChannelPreset(int, int) override {}
    int  getChannelPreset(int) const override { return 0; }
    void setChannelVolume(int, float) override {}
    float getChannelVolume(int) const override { return 1.0f; }
    void setChannelMute(int, bool) override {}
    bool getChannelMute(int) const override { return false; }

    // --- Extended note events (forward to plain, no‑ops) ---
    bool noteOn(const std::string& noteName, float velocity, int channel,
                std::optional<double> timeToNextNote = std::nullopt,
                const std::any& extra = {}) override {
        return noteOn(noteName, timeToNextNote);
    }
    void noteOff(const std::string& noteName, int channel,
                 const std::any& extra = {}) override {
        noteOff(noteName);
    }

protected:
    // ─── IVisualizable overrides ──────────────────────────────────────────
    bool createScreen() override;
    void destroyScreen() override;

private:
    std::vector<float> monoScratch;
    std::unique_ptr<IdentityScopePanel> m_scopePanel;
    std::atomic<bool> m_scopeVisible{false};

    // ── loop-record capture (real-time thread writes by index, never
    // reallocates -- pre-reserved to kMaxLoopRecordSeconds) ────────────────
    static constexpr size_t kMaxLoopRecordSeconds = 60;
    static constexpr size_t kLoopRecordSampleRateAssumed = 48000; // fallback when init() gets no sample_rate
    std::atomic<bool> m_loopRecording{false};
    std::vector<float> m_loopRecordBuffer;
    size_t m_loopRecordWritePos = 0;

    // ── loop playback (swapped in under m_loopMutex; render() takes the
    // lock once per call, not per-sample -- cheap, uncontended in practice) ─
    std::mutex m_loopMutex;
    std::vector<float> m_loopBuffer;
    size_t m_loopPlayPos = 0;
    std::atomic<bool> m_loopPlaying{false};
    std::atomic<bool> m_hasLoopBuffer{false};

    // ── one-shot preview (separate buffer/position from the loop above) ────
    std::mutex m_previewMutex;
    std::vector<float> m_previewBuffer;
    size_t m_previewPos = 0;
    std::atomic<bool> m_previewPlaying{false};
};