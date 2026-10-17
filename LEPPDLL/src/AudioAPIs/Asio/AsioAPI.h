// #pragma once
// #include "IAudioAPI.h"
// #include "CoreSynthesisBridge.h"
// #include <atomic>
// #include <string>

// #ifndef WINDOWS
// #define WINDOWS 1
// #endif
// #define IEEE754_64FLOAT 1

// // Steinberg SDK Headers
// #include "ASIO/common/asio.h"
// #include "ASIO/host/asiodrivers.h"

// class AsioAPI : public IAudioAPI {
// public:
//     AsioAPI();
//     ~AsioAPI() override;

//     bool initialize(std::unique_ptr<IMusicEngine> synth_engine, const std::map<std::string, std::string>& params, const std::map<std::string, std::string>& synth_params) override;
//     void noteOn(const std::string& note_name, std::optional<double> timeToNextNote) override { synth.noteOn(note_name, timeToNextNote); }
//     void noteOff(const std::string& note_name) override { synth.noteOff(note_name); }
//     void noteOn(const std::string& note_name, std::optional<double> timeToNextNote, const std::any& extra) override { synth.noteOn(note_name, timeToNextNote, extra); }
//     void noteOff(const std::string& note_name, const std::any& extra) override { synth.noteOff(note_name, extra); }
//     void noteOn(const std::string& note_name, float velocity, int channel,
//                 std::optional<double> timeToNextNote, const std::any& extra) override {
//         synth.noteOn(note_name, velocity, channel, timeToNextNote, extra);
//     }
//     void noteOff(const std::string& note_name, int channel, const std::any& extra) override {
//         synth.noteOff(note_name, channel, extra);
//     }
//     void setPlaybackState(bool is_playing) override { isPlaying.store(is_playing); }
//     IMusicEngine* getEngine() override { return synth.getActiveEngine(); }
//     bool startRecording() override { return synth.startRecording(); }
//     void stopRecording() override { synth.stopRecording(); }
//     bool isRecording() const override { return synth.isRecording(); }
//     int getSampleRate() const override { return synth.sampleRate(); }
//     size_t addEffectStage(std::unique_ptr<ISoundEffect> fx, std::optional<int> channelIndex) override {
//         return synth.addEffectStage(std::move(fx), channelIndex).id;
//     }
//     void removeEffectStage(size_t stageId) override { synth.removeEffectStage({stageId}); }

// private:
//     CoreSynthesisBridge synth;
//     std::atomic<bool> isPlaying{true};

//     bool driverLoaded = false;   // <--- ADD THIS
//     bool buffersCreated = false; // <--- ADD THIS
//     bool asioStarted = false;
    
//     long currentBufferSize = 0;             
//     std::vector<float> interleavedBuffer;
    
//     // ASIO specific structures
//     ASIOBufferInfo bufferInfos[2]; // Stereo (Left/Right)
//     ASIOChannelInfo channelInfos[2];
//     ASIOCallbacks asioCallbacks;

//     // We need a static instance pointer because ASIO callbacks are C-style (static)
//     static AsioAPI* instance;

//     // ASIO Static Callbacks
//     static void bufferSwitch(long doubleBufferIndex, ASIOBool directProcess);
//     static ASIOTime* bufferSwitchTimeInfo(ASIOTime* timeInfo, long doubleBufferIndex, ASIOBool directProcess);
//     static void sampleRateChanged(ASIOSampleRate sRate);
//     static long asioMessages(long selector, long value, void* message, double* opt);
// };



#pragma once
#include "IAudioAPI.h"
#include <string>
#include <vector>
#include <atomic>
#include <thread>
#include <memory>

class AudioApiSettingsPanel;

#ifndef WINDOWS
#define WINDOWS 1
#endif
#define IEEE754_64FLOAT 1

#include "ASIO/common/asio.h"
#include "ASIO/host/asiodrivers.h"

// ASIO output backend, FULL DUPLEX. Output as usual; additionally, when the
// driver has inputs and "guitar_input" isn't "off", the guitar is read in the
// SAME bufferSwitch that renders the output: input block -> LiveAudioBus ->
// the engine pulls exactly that block microseconds later. One clock, no
// buffer in between, no conversion -> round trip = the driver's own input +
// output latency (ASIOGetLatencies), the lowest the hardware allows.
//
// Reliability: ASIO drivers are apartment-threaded COM objects that must be
// loaded, driven and released by ONE STA thread. The host's calling thread
// may already be MTA (WASAPI initialises it so), which made drivers fail to
// load "sometimes". So the driver lives on its own STA thread for its whole
// life; that thread also re-opens the driver by itself when the driver asks
// for a reset (e.g. the buffer size was changed in its control panel).
//
// Two registrations of this class:
//   "ASIO_Engine"          : output follows the rule "sound goes to the Windows
//                            output device" -- only runs when the ASIO driver's
//                            interface IS that device.
//   "ASIO_GuitarInterface" : the guitar's interface is both input and output:
//                            guitar in -> engine -> effects -> the interface's
//                            own headphones, one clock, the interface's own
//                            rate, no converter. Windows audio (YouTube...)
//                            keeps playing on the Windows output device.
//
// Params (apiconfig "ASIO_Engine" / "ASIO_GuitarInterface"):
//   allow_non_windows_output  "false" (default): refuse unless the driver's interface is
//                 the Windows-selected output device -- sound never goes anywhere else
//   driver_name   "auto" = the installed hardware driver (skips ASIO4ALL /
//                 FlexASIO / generic wrappers), or an exact driver name
//   buffer_size   frames; 0 = the driver's preferred size (its control panel)
//   sample_rate   "device" = keep the rate the driver runs at, "engine" = ask for
//                 the Runtime's rate. An explicit setAudioAPISampleRate() wins.
//   guitar_input  "auto" (louder of inputs 1/2) | "1" | "2" | "off"
//   input_gain_db digital gain on the guitar input (the interface GAIN knob first!)
class AsioAPI : public IAudioAPI {
public:
    // interfaceMonitor = the "ASIO_GuitarInterface" API: guitar in AND processed
    // sound out on the same interface (its headphones), at its own rate.
    explicit AsioAPI(bool interfaceMonitor = false);
    ~AsioAPI() override;

    bool initialize(std::unique_ptr<IMusicEngine> synth_engine,
                    const std::map<std::string, std::string>& params,
                    const std::map<std::string, std::string>& synth_params) override;

    // Installed ASIO drivers (registry) and the one "auto" picks.
    static std::vector<std::string> installedDrivers();
    static std::string autoDriver();

private:
    // ── settings (set before the driver thread starts) ──────────────────────
    std::string driverName;
    double requestedRate = 0.0;      // 0 = keep the driver's rate
    long   requestedBuffer = 0;      // 0 = driver preferred
    std::string guitarParam = "auto";
    float  inputGain = 1.0f;
    const bool interfaceMonitor;
    bool   allowOtherOutput = false; // false: only when the driver's interface IS the Windows output device

    // ── driver thread ────────────────────────────────────────────────────────
    std::thread       driverThread;
    std::atomic<bool> quit{ false };
    std::atomic<bool> resetRequested{ false };
    void* wakeEvent = nullptr;       // HANDLE
    void* phaseEvent = nullptr;      // HANDLE: driver thread -> initialize()
    void* goEvent = nullptr;         // HANDLE: initialize() -> driver thread
    bool  phaseOk = false;
    bool  goOk = false;
    void  driverMain();
    bool  openDriver();              // driver thread: load + init + rate + buffer size
    bool  startStreaming();          // driver thread: buffers + start
    void  stopStreaming();           // driver thread
    void  closeDriver();             // driver thread

    bool driverLoaded   = false;
    bool driverClaimed  = false;     // holds AsioShared::driverOwner (one ASIO driver per process)
    bool buffersCreated = false;
    bool asioStarted    = false;
    bool postOutput     = false;     // driver supports ASIOOutputReady (saves one buffer of latency)

    long currentBufferSize = 0;
    std::vector<float> interleavedBuffer;

    // [0],[1] = stereo out; [2],[3] = inputs 1/2 when the guitar input is on.
    ASIOBufferInfo     bufferInfos[4];
    ASIOChannelInfo    channelInfos[4];
    int                numBuffers = 2;
    long               numInputs = 0, numOutputs = 0;
    ASIOCallbacks      asioCallbacks;

    // guitar input (callback-thread state)
    int   inputMode = -2;            // -2 off, -1 auto, 0 = input 1, 1 = input 2
    int   autoPick = 0;
    double chanEnergy[2] = { 0.0, 0.0 };
    double sampleRate = 48000.0;
    std::vector<float> inScratch[2];

    static std::atomic<AsioAPI*> instance;

    static void      bufferSwitch(long doubleBufferIndex, ASIOBool directProcess);
    static ASIOTime* bufferSwitchTimeInfo(ASIOTime* timeInfo, long doubleBufferIndex, ASIOBool directProcess);
    static void      sampleRateChanged(ASIOSampleRate sRate);
    static long      asioMessages(long selector, long value, void* message, double* opt);

    std::atomic<bool> openPanelRequested{ false };   // "open the driver's own panel" (driver thread)

protected:
    // SHOW button: this API's settings screen (AudioApiSettingsPanel).
    bool createScreen() override;
    void destroyScreen() override;
private:
    std::unique_ptr<AudioApiSettingsPanel> m_settingsPanel;
    std::map<std::string, std::string> m_params;   // the params this instance was opened with
    std::vector<std::string> m_statusLines;        // what it actually opened (shown on the screen)
};
