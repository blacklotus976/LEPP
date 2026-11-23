// WasapiAPI.h
// Native WASAPI output (no PortAudio). One render thread at MMCSS "Pro Audio" /
// critical priority, event-driven.
//
//   EXCLUSIVE : the hardware runs at the engine rate in our format, one period
//               per event, the whole period refilled each time (double-buffered
//               by WASAPI) -> latency ~ 2 periods.
//   SHARED    : at the device's own rate the Windows mixer does no conversion;
//               IAudioClient3 asks for its smallest engine period (e.g. 2-3 ms
//               instead of 10 ms). Only a rate DIFFERENT from the device's
//               uses Windows' converter (AUTOCONVERTPCM) -- reported loudly.
//
// Params (apiconfig "WASAPI_Exclusive"):
//   device       "default" | name substring | index   (render endpoint)
//   exclusive    "true" | "false"
//   buffer_size  frames; 0 = the device minimum period
//   sample_rate  "device" = run the whole engine at the device's current rate
//                (zero conversions anywhere), "engine" = use the rate the
//                Runtime asks for. An explicit setAudioAPISampleRate() always wins.
#pragma once
#include "IAudioAPI.h"
#include <Audioclient.h>
#include <mmdeviceapi.h>
#include <thread>
#include <atomic>
#include <vector>
#include <string>

#include "../ComScope.h"
#include <memory>

class AudioApiSettingsPanel;

// The active output devices' names, in Windows' order (for an output picker).
std::vector<std::string> wasapiOutputDevices();

class WasapiAPI : public IAudioAPI {
public:
    WasapiAPI();
    ~WasapiAPI() override;
    bool initialize(std::unique_ptr<IMusicEngine> synth_engine,
                    const std::map<std::string, std::string>& params,
                    const std::map<std::string, std::string>& synth_params) override;
private:
    ComScope m_com;   // FIRST member: COM outlives every COM object below (ComScope.h)
    std::atomic<bool> keepRunning{true};
    std::thread renderThread;
    IMMDevice*          pDevice       = nullptr;
    IAudioClient*       pAudioClient  = nullptr;
    IAudioRenderClient* pRenderClient = nullptr;
    HANDLE              hEvent        = nullptr;

    bool   m_exclusive = false;
    UINT32 m_bufferFrames = 0;
    UINT32 m_sharedFill = 0;            // shared mode: frames kept queued (= latency)
    int    m_devChannels = 2;           // channels of the opened format
    int    m_devBits = 32;              // container bits
    bool   m_devFloat = true;
    std::vector<float> m_scratch;       // stereo float render target (preallocated)

    // Windows device events: unplugging, a new default output, a device coming back.
    struct DeviceWatcher;
    DeviceWatcher*        m_watcher = nullptr;
    IMMDeviceEnumerator*  m_watchEnum = nullptr;
    std::string m_selector = "default";   // what the user chose ("default" follows Windows)
    std::wstring m_deviceId;              // the endpoint actually opened
    bool m_fellBack = false;              // the chosen device was missing: opened the default instead
    void onDeviceEvent(bool defaultChanged, LPCWSTR id, bool nowActive);

    void renderLoop();
    void writeFrames(BYTE* dst, const float* stereo, UINT32 frames) const;

protected:
    // SHOW button: this API's settings screen (AudioApiSettingsPanel).
    bool createScreen() override;
    void destroyScreen() override;
private:
    std::unique_ptr<AudioApiSettingsPanel> m_settingsPanel;
    std::map<std::string, std::string> m_params;   // the params this instance was opened with
    std::vector<std::string> m_statusLines;        // what it actually opened (shown on the screen)
};
