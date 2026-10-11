#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h> // <--- CRITICAL FIX: Required for SetPriorityClass

#include "PortAudioAPI.h"
#include <iostream>

PortAudioAPI::PortAudioAPI() {}

PortAudioAPI::~PortAudioAPI() {
    if (audioStream) { 
        Pa_StopStream(audioStream); 
        Pa_CloseStream(audioStream); 
    }
    Pa_Terminate();
}

// bool PortAudioAPI::initialize(const SampleDataMap& samples, int sample_rate, const std::map<std::string, std::string>& params) {
//     if (Pa_Initialize() != paNoError) return false;
    
//     // --- EXTRACT PARAMETERS FROM DICTIONARY ---
//     int buffer_size = params.count("buffer_size") ? std::stoi(params.at("buffer_size")) : 512;
//     int device_id = params.count("device_id") ? std::stoi(params.at("device_id")) : -1;
    
//     // 1. Init the Synthesis Logic (The detached math)
//     if (!synth.init(samples, sample_rate, buffer_size)) return false;

//     // 2. Standard PortAudio stream opening
//     PaDeviceIndex output = (device_id == -1) ? Pa_GetDefaultOutputDevice() : device_id;
//     PaStreamParameters streamParams = { output, 2, paFloat32, Pa_GetDeviceInfo(output)->defaultLowOutputLatency, nullptr };

//     if (Pa_OpenStream(&audioStream, nullptr, &streamParams, sample_rate, buffer_size, 0, paCallback, this) != paNoError) return false;
    
//     // Windows API call requires <windows.h>
//     SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
//     return Pa_StartStream(audioStream) == paNoError;
// }

bool PortAudioAPI::initialize(std::unique_ptr<IMusicEngine> synth_engine, const std::map<std::string, std::string>& params, const std::map<std::string, std::string>& synth_params) {
    if (Pa_Initialize() != paNoError) return false;

    int sample_rate = synth_params.count("sample_rate") ? std::stoi(synth_params.at("sample_rate")) : SAMPLE_RATE;
    int buffer_size = params.count("buffer_size") ? std::stoi(params.at("buffer_size")) : 512;
    int device_id = params.count("device_id") ? std::stoi(params.at("device_id")) : -1;

    // 1. Pass the unique_ptr and params into the Bridge!
    if (!synth.init(std::move(synth_engine), synth_params)) return false;

    // 2. Standard PortAudio stream opening
    PaDeviceIndex output = (device_id == -1) ? Pa_GetDefaultOutputDevice() : device_id;
    PaStreamParameters streamParams = { output, 2, paFloat32, Pa_GetDeviceInfo(output)->defaultLowOutputLatency, nullptr };

    if (Pa_OpenStream(&audioStream, nullptr, &streamParams, sample_rate, buffer_size, 0, paCallback, this) != paNoError) return false;
    
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    return Pa_StartStream(audioStream) == paNoError;
}

// void PortAudioAPI::noteOn(const std::string& note, std::optional<double> t) { synth.noteOn(note, t); }
// void PortAudioAPI::noteOff(const std::string& note) { synth.noteOff(note); }
// void PortAudioAPI::noteOn(const std::string& note, std::optional<double> t, const std::any& extra) { synth.noteOn(note, t, extra); }
// void PortAudioAPI::noteOff(const std::string& note, const std::any& extra) { synth.noteOff(note, extra); }
// void PortAudioAPI::setPlaybackState(bool p) { isPlaying.store(p); }

int PortAudioAPI::paCallback(const void* in, void* out, unsigned long frames, const PaStreamCallbackTimeInfo* t, PaStreamCallbackFlags f, void* userData) {
    try {
        PortAudioAPI* api = static_cast<PortAudioAPI*>(userData);
        float* output = static_cast<float*>(out);

        // if (!api->isPlaying.load()) {
        if (!api->m_isPlaying.load()) {
            std::memset(output, 0, frames * 2 * sizeof(float));
        } else {
            api->synth.render(output, frames);
        }
        return paContinue;
    } catch (const std::exception& e) {
        std::cerr << "[FINAL_NET_CATCH] Exception in paCallback wrapper: " << e.what() << std::endl;
        return paAbort;
    } catch (...) {
        std::cerr << "[FINAL_NET_CATCH] Unknown exception in paCallback wrapper." << std::endl;
        return paAbort;
    }
}