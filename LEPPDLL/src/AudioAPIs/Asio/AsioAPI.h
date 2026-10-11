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

#ifndef WINDOWS
#define WINDOWS 1
#endif
#define IEEE754_64FLOAT 1

#include "ASIO/common/asio.h"
#include "ASIO/host/asiodrivers.h"

#include "../ComScope.h"

// ASIO backend, FULL DUPLEX. Output as before; additionally, when the driver
// has inputs and "guitar_input" isn't "off", the guitar is read in the SAME
// bufferSwitch that renders the output: input block -> LiveAudioBus -> the
// engine pulls exactly that block a few microseconds later. One clock, no
// ring-buffer backlog, no rate conversion -> round trip = the driver's own
// input + output latency (ASIOGetLatencies), the lowest the hardware allows.
//
// Params (apiconfig "ASIO_Engine"):
//   driver_name   e.g. "ASIO 2.0 - ESI UGM192", "FlexASIO", "ASIO4ALL v2"
//   buffer_size   frames; 0 = the driver's preferred size (its control panel)
//   sample_rate   "device" = keep the rate the driver runs at, "engine" = ask for
//                 the Runtime's rate. An explicit setAudioAPISampleRate() wins.
//   guitar_input  "auto" (louder of inputs 1/2) | "1" | "2" | "off"
//   input_gain_db digital gain on the guitar input (the UGM GAIN knob first!)
class AsioAPI : public IAudioAPI {
public:
    AsioAPI();
    ~AsioAPI() override;

    bool initialize(std::unique_ptr<IMusicEngine> synth_engine,
                    const std::map<std::string, std::string>& params,
                    const std::map<std::string, std::string>& synth_params) override;

private:
    ComScope m_com{ true };   // FIRST member, STA: COM outlives the driver released in ~AsioAPI (ComScope.h)
    bool driverLoaded   = false;
    bool driverClaimed  = false;   // holds AsioShared::driverOwner (one ASIO driver per process)
    bool buffersCreated = false;
    bool asioStarted    = false;
    bool postOutput     = false;   // driver supports ASIOOutputReady (saves one buffer of latency)

    long currentBufferSize = 0;
    std::vector<float> interleavedBuffer;

    // [0],[1] = stereo out; [2],[3] = inputs 1/2 when the guitar input is on.
    ASIOBufferInfo     bufferInfos[4];
    ASIOChannelInfo    channelInfos[4];
    int                numBuffers = 2;
    ASIOCallbacks      asioCallbacks;

    // guitar input (callback-thread state)
    int   inputMode = -2;          // -2 off, -1 auto, 0 = input 1, 1 = input 2
    int   autoPick = 0;
    float inputGain = 1.0f;
    double chanEnergy[2] = { 0.0, 0.0 };
    double sampleRate = 48000.0;
    std::vector<float> inScratch[2];

    static AsioAPI* instance;

    static void      bufferSwitch(long doubleBufferIndex, ASIOBool directProcess);
    static ASIOTime* bufferSwitchTimeInfo(ASIOTime* timeInfo, long doubleBufferIndex, ASIOBool directProcess);
    static void      sampleRateChanged(ASIOSampleRate sRate);
    static long      asioMessages(long selector, long value, void* message, double* opt);
};
