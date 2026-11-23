// GuitarInputCaptureMode.h
// Live guitar / instrument capture from a sound card, NATIVE WASAPI (no
// PortAudio). One dedicated capture thread owns every COM object: it opens the
// endpoint, runs event-driven at MMCSS "Pro Audio" / critical priority, and
// pushes the captured mono signal -- converted to the ENGINE rate by
// LiveClockBridge -- into LiveAudioBus for IdentityForwardEngine.
//
// Signal path (capture thread, no allocation, no locks, no I/O):
//   WASAPI packet (device format) -> pick guitar channel + trim (AVX)
//   -> LiveClockBridge (capture rate -> engine rate, + clock-drift trim)
//   -> LiveAudioBus
//
// Sample rate: "capture_sample_rate" = "device" opens at whatever rate the
// driver panel is set to (no conversion anywhere). A number FORCES that rate:
// exclusive mode asks the hardware for it; shared mode lets Windows convert
// (reported as "Windows SRC" in the panel -- a debugging aid, not the goal).
// Nothing re-syncs automatically: what you set is what runs.
#pragma once
#include "IInputHandler.h"
#include "FxPanel.h"
#include <atomic>
#include <string>
#include <vector>
#include <memory>
#include <mutex>
#include <thread>
#include <map>
#include <future>

class GuitarInputSettingsPanel;

class GuitarInputCaptureMode : public IInputHandler {
public:
    // Waveform snapshot for visualizers (independent of GraphicsWireTap).
    bool isGraphicsCacheEnabled() const { return m_graphicsCacheEnabled.load(std::memory_order_relaxed); }
    void setGraphicsCacheEnabled(bool enabled) { m_graphicsCacheEnabled.store(enabled, std::memory_order_relaxed); }
    std::vector<float> graphicsWaveformSnapshot() const;

    GuitarInputCaptureMode();
    ~GuitarInputCaptureMode() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void start() override;
    void stop() override;
    void setNoteOnCallback(std::function<void(int, bool, int)>) override {}
    void setBlocked(bool) override {}
    void shutdown() override;
    std::any passInfo() const override;

    struct DeviceInfo {
        int index;
        std::string name;
        std::string hostApi;     // always "WASAPI"
        int maxInputCh;          // channels of the device's current format
        std::string id;          // WASAPI endpoint id
        int mixRate;             // the rate the driver panel currently runs at
    };
    // Cached capture-endpoint list (cheap; safe to call every paint).
    std::vector<DeviceInfo> enumerateInputs() const;
    void refreshDevices();       // re-enumerate (COM) -- UI action, not per frame

    // ── Tweakables (atomics; the panel writes them) ──────────────────────────
    // Live (take effect on the next packet): m_inputTrim, m_inputChannel.
    // On restart: everything else.
    std::mutex              m_mutex;
    std::atomic<int>        m_chosenDevice{ -1 };
    std::atomic<double>     m_captureSr{ 0.0 };       // 0 = the device's current rate
    std::atomic<int>        m_bufferSize{ 0 };        // frames; 0 = device minimum period
    std::atomic<bool>       m_wasapiExclusive{ true };
    std::atomic<float>      m_inputTrim{ 1.0f };
    std::atomic<size_t>     m_monitorCap{ 0 };        // samples; 0 = automatic
    std::atomic<int>        m_inputChannel{ -1 };     // -1 auto, 0 = ch1, 1 = ch2, 2 = mix all
    std::atomic<int>        m_bridgeQuality{ 12 };    // converter zero-crossings: 6 / 12 / 24
    std::atomic<bool>       m_bridgeAlwaysOn{ false };// false: plain copy while rates match and no drift is seen
    std::atomic<double>     m_marginMs{ 2.0 };        // bus jitter headroom
    std::atomic<double>     m_packetsAhead{ 2.0 };    // input packets kept in hand: 1.0 (least delay, riskiest) .. 4.0; 2.0 = safe
    std::atomic<bool>       m_rawMode{ true };        // ask Windows to skip all signal processing (RAW)
    std::string             m_deviceSelector = "auto";
    std::atomic<bool>       m_openUi{ false };

    void restartStream();
    std::atomic<int>  m_captureFormat{ 0 };   // 0 auto, 1 f32, 2 i32, 3 i24-in-32, 4 i24, 5 i16

    // ── IVisualizable ────────────────────────────────────────────────────────
    bool createScreen() override;
    void destroyScreen() override;
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;

    double engineTargetSr() const { return m_engineTargetSr; }

private:
    friend class GuitarInputSettingsPanel;

    // ── live status (written by the capture thread, read by the panel) ──────
    std::atomic<bool>     m_running{ false };
    std::atomic<bool>     m_exclusiveActive{ false };
    std::atomic<bool>     m_autoConvert{ false };     // shared mode, Windows resampling
    std::atomic<bool>     m_lowLatencyShared{ false };// IAudioClient3 small shared period
    std::atomic<bool>     m_rawActive{ false };
    std::atomic<double>   m_deviceRate{ 0.0 };        // driver panel's rate
    std::atomic<double>   m_openedRate{ 0.0 };        // rate the stream actually runs at
    std::atomic<int>      m_openedChannels{ 0 };
    std::atomic<int>      m_openedBits{ 0 };
    std::atomic<bool>     m_openedFloat{ false };
    std::atomic<int>      m_periodFrames{ 0 };
    std::atomic<int>      m_activeChannel{ 0 };
    std::atomic<int>      m_bridgeMode{ 0 };          // LiveClockBridge::Mode
    std::atomic<int>      m_bridgeTaps{ 0 };
    std::atomic<double>   m_bridgeLatencyMs{ 0.0 };
    std::atomic<double>   m_driftPpm{ 0.0 };
    std::atomic<size_t>   m_targetDepth{ 0 };
    std::atomic<uint64_t> m_discontinuities{ 0 };     // device-side overruns (DATA_DISCONTINUITY)
    std::atomic<uint64_t> m_packets{ 0 };
    std::atomic<uint64_t> m_silencePads{ 0 };
    std::atomic<float>    m_peakRaw{ 0.f };          // input peak before trim (linear)
    std::atomic<float>    m_peakOut{ 0.f };          // after trim
    mutable std::mutex    m_statusMutex;
    std::string           m_lastError;
    std::string           m_openedName;
    void setError(const std::string& e);
    std::string lastError() const;

    // ── graphics snapshot ────────────────────────────────────────────────────
    std::atomic<bool>  m_graphicsCacheEnabled{ false };
    mutable std::mutex m_graphicsMutex;   // capture thread only ever try_locks it
    std::vector<float> m_graphicsSnapshot;

    // ── devices ──────────────────────────────────────────────────────────────
    mutable std::mutex      m_devMutex;
    std::vector<DeviceInfo> m_devices;
    int  chooseDevice(const std::vector<DeviceInfo>& devs) const;
    void printDevices(const std::vector<DeviceInfo>& devs, int chosen) const;

    // ── stream / thread ──────────────────────────────────────────────────────
    bool setupStream();   // starts the capture thread; true when the stream opened
    void closeStream();
    void captureThreadMain(std::string deviceId, std::shared_ptr<std::promise<bool>> opened);
    void processPacket(const unsigned char* data, uint32_t frames, bool silent);

    std::thread       m_thread;
    std::atomic<bool> m_keepRunning{ false };
    void*             m_stopEvent = nullptr;   // HANDLE

    // capture-thread-only state (sized before the loop starts)
    std::vector<float> m_mono, m_out;
    double   m_chanEnergy[2] = { 0.0, 0.0 };
    int      m_autoPick = 0;
    double   m_runSeconds = 0.0;
    double   m_baselineDepth = -1.0;           // bypass: where the depth settled
    double   m_baselineLearnAt = 3.0;          // run time at which to (re)learn it
    static constexpr double kDriftEngageSamples = 48.0;   // walk that proves two clocks (~1 ms @ 48k)
    uint64_t m_lastUnderrunEvents = 0;
    bool     m_srcFloat = true;
    int      m_srcBits = 32, m_srcValidBits = 32, m_srcChannels = 2;
    double   m_srcRate = 48000.0;

    std::unique_ptr<GuitarInputSettingsPanel> m_settingsPanel;
    double m_engineTargetSr = 48000.0;
};
