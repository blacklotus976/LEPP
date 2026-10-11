// WasapiInputCaptureMode.h
// A standalone IInputHandler that captures live audio (guitar/line-in) using
// NATIVE WASAPI — pure Audioclient.h / mmdeviceapi.h + Win32, NO PortAudio.
// Mirrors WasapiAPI (the output engine): exclusive + event-driven + MMCSS
// "Pro Audio" real-time thread, so it is ASIO-class and the input path no longer
// depends on PortAudio at all. Captured mono is pushed into LiveAudioBus for the
// IdentityForwardEngine to forward into the effect chain (the amp).
//
// Device selection via the "input_device" param: "default" (default recording
// endpoint), an index, or a case-insensitive name substring (e.g. "line").
#pragma once
#include "IInputHandler.h"
#include <Audioclient.h>
#include <mmdeviceapi.h>
#include <atomic>
#include <thread>
#include <string>
#include <vector>
#include <memory>

class GuitarScopePanel;   // fwd-decl: keep Win32Panel/Windows.h out of this header

class WasapiInputCaptureMode : public IInputHandler {
public:
    WasapiInputCaptureMode();
    ~WasapiInputCaptureMode() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void start() override;
    void stop() override;
    void setNoteOnCallback(std::function<void(int, bool, int)>) override {}   // no note events
    void setBlocked(bool) override {}
    void shutdown() override;
    std::any passInfo() const override;

private:
    int  chooseAndActivateDevice();                                  // 0 = ok, sets pDevice
    void captureLoop();                                              // MMCSS real-time drain loop
    void pushConverted(const BYTE* data, UINT32 frames, bool silent);// any format -> mono float -> bus

    // ── config (from init params) ───────────────────────────────────────────
    std::string deviceSelector = "default";   // "default" | index | name substring
    double captureSr        = 44100.0;
    bool   wasapiExclusive  = true;
    bool   showScope        = true;
    size_t monitorCap       = 1024;           // LiveAudioBus latency cap (0 = unbounded)

    // ── COM / stream ────────────────────────────────────────────────────────
    IMMDevice*           pDevice        = nullptr;
    IAudioClient*        pAudioClient   = nullptr;
    IAudioCaptureClient* pCaptureClient = nullptr;
    HANDLE hEvent   = nullptr;
    bool   comInit  = false;
    bool   exclusiveActive = false;

    // negotiated stream format, used to convert -> mono float
    int  srcChannels = 2;
    int  srcBits     = 32;
    bool srcFloat    = true;

    std::atomic<bool> keepRunning{false};
    std::atomic<bool> running{false};
    std::thread captureThread;

    std::vector<float> monoScratch;
    std::unique_ptr<GuitarScopePanel> scope;   // reuse the live oscilloscope window
    std::string chosenName = "?";
};
