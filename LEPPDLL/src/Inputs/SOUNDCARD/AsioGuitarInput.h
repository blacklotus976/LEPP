// AsioGuitarInput.h
// Guitar input through an ASIO driver (e.g. "ASIO 2.0 - ESI UGM192"), INPUT
// ONLY. The output stays on whatever audio API the Runtime uses (WASAPI /
// PortAudio). The guitar is captured at whatever rate the driver runs at (or a
// rate you ask for) and pushed into LiveAudioBus at that rate; the bus converts
// it to the universal rate where the engine pulls. Nothing else needs to know.
//
// Params (apiconfig INPUT_MODES "AsioGuitarInput"):
//   driver_name    ASIO driver to open
//   sample_rate    "device" = the rate the driver is set to, or a number
//   buffer_size    frames; 0 = the driver's preferred size
//   input_channel  "auto" (louder of inputs 1/2) | "1" | "2"
//   input_gain_db  digital gain (use the interface's GAIN knob first)
#pragma once
#include "IInputHandler.h"
#include <atomic>
#include <string>
#include <vector>
#include <thread>
#include <memory>
#include <map>
#include <mutex>
class AudioApiSettingsPanel;

struct ASIOTime;

class AsioGuitarInput : public IInputHandler {
public:
    AsioGuitarInput();
    ~AsioGuitarInput() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void start() override;
    void stop() override;
    void setNoteOnCallback(std::function<void(int, bool, int)>) override {}
    void setBlocked(bool) override {}
    void shutdown() override { stop(); }
    std::any passInfo() const override;

protected:
    // SHOW: driver, sample rate, buffer, channel, gain + live health. APPLY
    // stores them (INPUT_MODES / AsioGuitarInput) and restarts this input.
    bool createScreen() override;
    void destroyScreen() override;

private:
    // ASIO drivers are apartment-threaded COM objects: they only load on an STA
    // thread, and every ASIO call must come from the thread that loaded them.
    // The host's thread may already be MTA (WASAPI initialises it so), so the
    // driver lives on its OWN STA thread for its whole life.
    std::thread       m_thread;
    std::atomic<bool> m_quit{ false };
    std::atomic<bool> m_resetReq{ false };   // the driver asked to be restarted (USB hiccup, new buffer size / rate)
    void* m_wake = nullptr;       // HANDLE: set by stop() to end the thread
    void driverThread(void* openedEvent, bool* openedOk);
    bool openDriver();            // driver thread only
    void closeDriver();           // driver thread only

    std::unique_ptr<AudioApiSettingsPanel> m_panel;
    std::map<std::string, std::string> m_params;
    std::mutex m_restartMx;
    std::string m_status = "not started";
    std::string m_openedDriver;
    void restartWith(const std::map<std::string, std::string>& params);
    std::string m_driverName = "auto";
    std::string m_rateParam  = "device";
    long  m_requestedBuffer = 0;
    int   m_inputMode = -1;          // -1 auto, 0 = input 1, 1 = input 2
    float m_gain = 1.0f;

    bool  m_running = false;
    bool  m_driverLoaded = false, m_buffersCreated = false;
    long  m_bufferSize = 0;
    double m_rate = 0.0;
    int   m_numIn = 0;
    long  m_types[2] = { 0, 0 };
    void* m_bufs[2][2] = { { nullptr, nullptr }, { nullptr, nullptr } };   // [channel][half]
    std::vector<float> m_scratch[2];
    double m_energy[2] = { 0.0, 0.0 };
    int   m_autoPick = 0;

    void onBuffer(long half);
    static AsioGuitarInput* s_self;
    static void      cbBufferSwitch(long half, long directProcess);
    static ASIOTime* cbBufferSwitchTimeInfo(ASIOTime* t, long half, long directProcess);
    static void      cbSampleRateChanged(double rate);
    static long      cbMessage(long selector, long value, void* message, double* opt);
};
