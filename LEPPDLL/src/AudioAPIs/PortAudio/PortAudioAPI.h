// // #pragma once
// #include "IAudioAPI.h"
// #include "CoreSynthesisBridge.h"
// #include <portaudio.h>
// #include <atomic>

// class PortAudioAPI : public IAudioAPI {
// public:
//     PortAudioAPI();
//     ~PortAudioAPI() override;

//     bool initialize(std::unique_ptr<IMusicEngine> synth_engine, const std::map<std::string, std::string>& params, const std::map<std::string, std::string>& synth_params) override;
//     void noteOn(const std::string& note_name, std::optional<double> timeToNextNote) override;
//     void noteOff(const std::string& note_name) override;
//     void noteOn(const std::string& note_name, std::optional<double> timeToNextNote, const std::any& extra) override;
//     void noteOff(const std::string& note_name, const std::any& extra) override;
//     void noteOn(const std::string& note_name, float velocity, int channel,
//                 std::optional<double> timeToNextNote, const std::any& extra) override {
//         synth.noteOn(note_name, velocity, channel, timeToNextNote, extra);
//     }
//     void noteOff(const std::string& note_name, int channel, const std::any& extra) override {
//         synth.noteOff(note_name, channel, extra);
//     }
//     void setPlaybackState(bool is_playing) override;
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
//     CoreSynthesisBridge synth; // The "Detangled" Brain
//     PaStream* audioStream = nullptr;
//     std::atomic<bool> isPlaying{true};

//     static int paCallback(const void* input, void* output, unsigned long frameCount, 
//                           const PaStreamCallbackTimeInfo* timeInfo, PaStreamCallbackFlags statusFlags, void* userData);
// };




#pragma once
#include "IAudioAPI.h"
#include <portaudio.h>
#include <memory>
#include <vector>

class AudioApiSettingsPanel;

class PortAudioAPI : public IAudioAPI {
public:
    PortAudioAPI();
    ~PortAudioAPI() override;
    bool initialize(std::unique_ptr<IMusicEngine> synth_engine,
                    const std::map<std::string, std::string>& params,
                    const std::map<std::string, std::string>& synth_params) override;
private:
    PaStream* audioStream = nullptr;
    static int paCallback(const void* in, void* out, unsigned long frames,
                          const PaStreamCallbackTimeInfo* t,
                          PaStreamCallbackFlags f, void* userData);

protected:
    // SHOW button: this API's settings screen (AudioApiSettingsPanel).
    bool createScreen() override;
    void destroyScreen() override;
private:
    std::unique_ptr<AudioApiSettingsPanel> m_settingsPanel;
    std::map<std::string, std::string> m_params;   // the params this instance was opened with
    std::vector<std::string> m_statusLines;        // what it actually opened (shown on the screen)
};