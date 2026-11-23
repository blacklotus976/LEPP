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
#include "FxPanel.h"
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
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;
    bool isScopeVisible() const;
    float m_liveScope[fxui::kScopePoints] = {};   // last samples (a torn frame on a scope is harmless)
    int   m_liveScopePos = 0;
    float m_livePeak = 0.0f;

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

};