#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h> // <--- CRITICAL FIX: Required for SetPriorityClass

#include "PortAudioAPI.h"
#include "../AudioApiSettingsPanel.h"
#include <iostream>

PortAudioAPI::PortAudioAPI() {}

PortAudioAPI::~PortAudioAPI() {
    m_settingsPanel.reset();   // the screen reads this object: close it first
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
    m_params = params;

    int sample_rate = synth_params.count("sample_rate") ? std::stoi(synth_params.at("sample_rate")) : SAMPLE_RATE;
    int buffer_size = params.count("buffer_size") ? std::stoi(params.at("buffer_size")) : 512;
    int device_id = params.count("device_id") ? std::stoi(params.at("device_id")) : -1;
    // a stale device index (devices unplugged / renumbered) -> the default device, never a crash
    if (device_id >= Pa_GetDeviceCount() ||
        (device_id >= 0 && (!Pa_GetDeviceInfo(device_id) || Pa_GetDeviceInfo(device_id)->maxOutputChannels < 2)))
        device_id = -1;

    // 1. Pass the unique_ptr and params into the Bridge!
    if (!synth.init(std::move(synth_engine), synth_params)) return false;

    // 2. Standard PortAudio stream opening
    PaDeviceIndex output = (device_id == -1) ? Pa_GetDefaultOutputDevice() : device_id;
    if (output == paNoDevice || !Pa_GetDeviceInfo(output)) return false;
    PaStreamParameters streamParams = { output, 2, paFloat32, Pa_GetDeviceInfo(output)->defaultLowOutputLatency, nullptr };

    if (Pa_OpenStream(&audioStream, nullptr, &streamParams, sample_rate, buffer_size, 0, paCallback, this) != paNoError) return false;

    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    const bool ok = Pa_StartStream(audioStream) == paNoError;
    {
        const PaDeviceInfo* di = Pa_GetDeviceInfo(output);
        const PaHostApiInfo* hi = di ? Pa_GetHostApiInfo(di->hostApi) : nullptr;
        const PaStreamInfo* si = Pa_GetStreamInfo(audioStream);
        char b[256];
        m_statusLines.clear();
        m_statusLines.push_back(std::string("Device: ") + (di ? di->name : "?") + "   [" + (hi ? hi->name : "?") + "]");
        sprintf_s(b, "%d Hz, block %d frames = %.2f ms   reported output latency %.2f ms", sample_rate, buffer_size,
                  1000.0 * buffer_size / sample_rate, si ? 1000.0 * si->outputLatency : -1.0);
        m_statusLines.push_back(b);
        m_statusLines.push_back(ok ? "Running." : "Failed to start.");
    }
    return ok;
}

// ── Settings screen ──────────────────────────────────────────────────────────
bool PortAudioAPI::createScreen() {
    if (m_settingsPanel) return false;
    auto cur = [&](const char* k, const std::string& d) { auto it = m_params.find(k); return it != m_params.end() ? it->second : d; };
    using F = AudioApiSettingsPanel::Field;
    F dev{ "device_id", "Output device", "PortAudio device. Its host API decides the latency: WASAPI / WDM-KS are fast, MME is slow." };
    dev.values = { "-1" }; dev.labels = { "default (PortAudio's default output)" };
    for (int i = 0; i < Pa_GetDeviceCount(); ++i) {
        const PaDeviceInfo* di = Pa_GetDeviceInfo(i);
        if (!di || di->maxOutputChannels < 2) continue;
        const PaHostApiInfo* hi = Pa_GetHostApiInfo(di->hostApi);
        dev.values.push_back(std::to_string(i));
        dev.labels.push_back(std::string(di->name) + "  [" + (hi ? hi->name : "?") + "]");
    }
    AudioApiSettingsPanel::select(dev, cur("device_id", "-1"));
    F buf{ "buffer_size", "Block (frames)", "Frames per callback. Smaller = less delay, more risk of crackles." };
    buf.values = { "64", "128", "256", "512", "1024", "2048" };
    buf.labels = buf.values;
    AudioApiSettingsPanel::select(buf, cur("buffer_size", "512"));
    m_settingsPanel = std::make_unique<AudioApiSettingsPanel>("PortAudio", std::vector<F>{ dev, buf },
        [this] { return m_statusLines; });
    m_settingsPanel->start("PortAudio settings", 820, 360);
    return true;
}
void PortAudioAPI::destroyScreen() { m_settingsPanel.reset(); }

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