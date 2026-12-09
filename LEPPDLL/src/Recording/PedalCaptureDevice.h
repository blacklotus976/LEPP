// PedalCaptureDevice.h
// Detects presses of an analog momentary-switch footswitch pedal wired into
// a plain 3.5mm jack (NOT USB/MIDI -- there is no device descriptor to open
// by name; it just shows up as a click/transient on whatever WASAPI capture
// endpoint the jack is plugged into). This class opens ONE capture endpoint
// (user-selectable -- mic-in "pink" or line-in "blue", or any other capture
// device Windows lists), and does a two-phase job:
//
//   1. Calibration ("Detect Pedal"): capture ~1s of ambient noise floor,
//      then wait for the user to press the pedal and capture that
//      transient's peak level, deriving a threshold from the two.
//   2. Runtime: watches short-window RMS against that threshold and reports
//      a debounced press EDGE each time the signal crosses it (a single
//      mechanical click, so refractory-gated against re-triggering on its
//      own ringing/release).
//
// Deliberately NOT an IInputHandler / IMusicEngine -- this is a narrow,
// self-contained utility that drives the looper (Recording/Looper.h),
// independent of whatever the main INPUT MODE / instrument capture
// path (WasapiInputCaptureMode, GuitarInputCaptureMode) is doing on its own,
// possibly different, device.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Audioclient.h>
#include <mmdeviceapi.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

class PedalCaptureDevice {
public:
    PedalCaptureDevice();
    ~PedalCaptureDevice();

    struct DeviceInfo { std::string name; std::string id; };
    // Lists active capture (recording) endpoints -- the port dropdown's
    // contents. Windows doesn't expose "pink"/"blue" jack color over WASAPI
    // in a way every card implements reliably, so this lists real endpoint
    // names (e.g. "Microphone (Realtek ...)", "Line In (Realtek ...)") and
    // leaves picking the right one to the user, per their own request.
    static std::vector<DeviceInfo> listCaptureDevices();

    // Opens `deviceId` (from listCaptureDevices()) and starts the capture
    // thread. Returns false if the device couldn't be opened.
    bool open(const std::string& deviceId);
    void close();
    bool isOpen() const { return m_running.load(std::memory_order_relaxed); }

    // ── Calibration ("Detect Pedal") ────────────────────────────────────────
    enum class CalibrationState { Idle, MeasuringBaseline, WaitingForPress, Detected, TimedOut };
    // Starts (or restarts) the calibration flow: ~1s baseline capture, then
    // up to `timeoutSeconds` waiting for a press. Non-blocking -- poll
    // calibrationState()/calibrationInstruction() from the UI thread.
    void beginCalibration(float timeoutSeconds = 15.0f);
    CalibrationState calibrationState() const { return m_calState.load(std::memory_order_relaxed); }
    std::string calibrationInstruction() const; // human-readable "what to do now" line
    bool isCalibrated() const { return m_calibrated.load(std::memory_order_relaxed); }

    // ── Live readout (for a level meter) ────────────────────────────────────
    float currentLevel() const { return m_currentRms.load(std::memory_order_relaxed); }
    float threshold() const { return m_threshold.load(std::memory_order_relaxed); }

    // ── Runtime edge detection ──────────────────────────────────────────────
    // Monotonically increasing on each detected press; the caller polls this
    // once per frame and reacts whenever it's advanced since the last check
    // (a simple "consume the delta" pattern -- no queue needed since only the
    // COUNT of presses since last poll matters here, never per-press payload).
    uint64_t pressEdgeCount() const { return m_pressEdges.load(std::memory_order_relaxed); }

    // Called on the capture thread for every press, with the QPC time of the
    // sample where the press crossed the threshold (from the WASAPI packet's
    // own timestamp, not from when a UI happened to notice). Empty = none.
    void setPressCallback(std::function<void(int64_t qpc)> fn) {
        std::lock_guard<std::mutex> lk(m_cbMutex); m_onPress = std::move(fn);
    }

    // Every captured block (mono, the device's own rate), on the capture
    // thread. Set it BEFORE open(). Used by the gas-pedal reader (Footswitch.h).
    void setSampleTap(std::function<void(const float*, size_t, double)> fn) { m_tap = std::move(fn); }
    double sampleRate() const { return m_sampleRate; }

private:
    std::function<void(const float*, size_t, double)> m_tap;
    void captureLoop();
    void pushConverted(const BYTE* data, UINT32 frames, bool silent);
    void processWindow(const float* mono, size_t n);

    IMMDevice*            m_device        = nullptr;
    IAudioClient*         m_audioClient   = nullptr;
    IAudioCaptureClient*  m_captureClient = nullptr;
    HANDLE m_event  = nullptr;
    bool   m_comInit = false;
    int    m_srcChannels = 1;
    int    m_srcBits     = 32;
    bool   m_srcFloat    = true;
    double m_sampleRate  = 44100.0;

    std::atomic<bool> m_keepRunning{false};
    std::atomic<bool> m_running{false};
    std::thread m_captureThread;
    std::vector<float> m_monoScratch;

    // ── calibration state (written on capture thread, read on UI thread) ───
    std::atomic<CalibrationState> m_calState{CalibrationState::Idle};
    std::atomic<bool>  m_calibrated{false};
    std::atomic<float> m_threshold{0.05f};
    std::atomic<float> m_currentRms{0.0f};
    double m_baselineSumSq = 0.0;
    size_t m_baselineSamples = 0;
    size_t m_baselineTargetSamples = 0;
    size_t m_calTimeoutSamples = 0;
    size_t m_calElapsedSamples = 0;
    float  m_pressPeakRms = 0.0f;

    // ── runtime edge detector (capture thread only, besides the atomic) ────
    std::atomic<uint64_t> m_pressEdges{0};
    void firePress(size_t sampleInPacket);
    uint64_t m_packetQpc100ns = 0;      // WASAPI: time of the current packet's first sample
    int64_t  m_qpcFreq = 0;
    std::mutex m_cbMutex;
    std::function<void(int64_t)> m_onPress;
    bool m_above = false;
    size_t m_refractorySamplesLeft = 0;
};
