#include "VST3InstrumentEngine.h"
#include <algorithm>
#include "ENGINES_PARAMS.h"
#include <iostream>

using namespace Steinberg;
using namespace Steinberg::Vst;

VST3InstrumentEngine::VST3InstrumentEngine() {}

VST3InstrumentEngine::~VST3InstrumentEngine() {
    shutdown();
}

bool VST3InstrumentEngine::init(const std::map<std::string, std::string>& params) {
    // CoreSynthesisBridge::init() calls engine->init(synth_params) again once
    // it owns the engine -- that call carries the audio API's REAL sample rate
    // (e.g. 48000 in WASAPI shared mode): re-prepare the plugin for it.
    if (m_loaded) {
        auto sr = params.find("sample_rate");
        if (sr != params.end()) {
            int rate = 0;
            try { rate = std::stoi(sr->second); } catch (...) {}
            if (rate > 0 && !m_plugin.setSampleRate(rate))
                std::cerr << "[VST3InstrumentEngine] '" << m_displayName << "' refused " << rate << " Hz." << std::endl;
        }
        return true;
    }

    auto pathIt = params.find("vst3_path");
    auto uidIt = params.find("vst3_class_uid");
    if (pathIt == params.end() || uidIt == params.end()) {
        std::cerr << "[VST3InstrumentEngine] init: missing 'vst3_path'/'vst3_class_uid' params." << std::endl;
        return false;
    }
    int sampleRate = SAMPLE_RATE;
    try { if (params.count("sample_rate")) sampleRate = std::stoi(params.at("sample_rate")); } catch (...) {}
    // 2048: the largest block any of our audio APIs delivers in one callback
    // (bigger ones are split by LEPP_VST3::Plugin::process).
    std::string err;
    if (!m_plugin.load(pathIt->second, uidIt->second, /*instrument*/ true, sampleRate > 0 ? sampleRate : SAMPLE_RATE, 2048, err)) {
        std::cerr << "[VST3InstrumentEngine] init: " << err << std::endl;
        return false;
    }
    m_pendingEvents.reserve(1024);   // note events are queued from the audio thread: no allocation there

    m_displayName = pathIt->second;
    size_t slash = m_displayName.find_last_of("/\\");
    if (slash != std::string::npos) m_displayName = m_displayName.substr(slash + 1);

    m_loaded = true;
    return true;
}

void VST3InstrumentEngine::queueNoteEvent(int pitch, float velocity, bool isOn) {
    if (!m_loaded) return;
    Event e{};
    e.busIndex = 0;
    e.sampleOffset = 0;
    e.ppqPosition = 0;
    e.flags = Event::kIsLive;
    if (isOn) {
        e.type = Event::kNoteOnEvent;
        e.noteOn.channel = 0;
        e.noteOn.pitch = pitch;
        e.noteOn.tuning = 0.f;
        e.noteOn.velocity = velocity;
        e.noteOn.length = 0;
        e.noteOn.noteId = pitch; // stable id so the matching note-off (same pitch) can reference it
    } else {
        e.type = Event::kNoteOffEvent;
        e.noteOff.channel = 0;
        e.noteOff.pitch = pitch;
        e.noteOff.velocity = velocity;
        e.noteOff.noteId = pitch;
        e.noteOff.tuning = 0.f;
    }
    std::lock_guard<std::mutex> lock(m_eventMutex);
    m_pendingEvents.push_back(e);
}

bool VST3InstrumentEngine::noteOn(const std::string& noteName, std::optional<double>) {
    queueNoteEvent(LEPP_VST3::noteNameToMidi(noteName), 0.85f, true);
    return true;
}
void VST3InstrumentEngine::noteOff(const std::string& noteName) {
    queueNoteEvent(LEPP_VST3::noteNameToMidi(noteName), 0.0f, false);
}
bool VST3InstrumentEngine::noteOn(const std::string& noteName, float velocity, int /*channel*/,
                                   std::optional<double>, const std::any&) {
    queueNoteEvent(LEPP_VST3::noteNameToMidi(noteName), velocity, true);
    return true;
}
void VST3InstrumentEngine::noteOff(const std::string& noteName, int /*channel*/, const std::any&) {
    queueNoteEvent(LEPP_VST3::noteNameToMidi(noteName), 0.0f, false);
}

void VST3InstrumentEngine::renderBuffer(float* outputBuffer, size_t frameCount, long long /*globalSampleCounter*/) {
    if (!m_loaded) {
        std::fill(outputBuffer, outputBuffer + frameCount * 2, 0.0f);
        return;
    }

    // Member EventList, reused every block (no allocation on the audio thread).
    m_inputEvents.clear();
    {
        std::lock_guard<std::mutex> lock(m_eventMutex);
        for (auto& e : m_pendingEvents) m_inputEvents.addEvent(e);
        m_pendingEvents.clear();
    }

    // Silence on failure or if the plugin crashed (it is then disabled).
    if (!m_plugin.process(nullptr, outputBuffer, frameCount, &m_inputEvents)) {
        std::fill(outputBuffer, outputBuffer + frameCount * 2, 0.0f);
        return;
    }
    const float gain = m_muted ? 0.0f : m_volume;
    if (gain != 1.0f)
        for (size_t i = 0; i < frameCount * 2; ++i) outputBuffer[i] *= gain;
}

bool VST3InstrumentEngine::createScreen() {
    m_editorShown = m_plugin.openEditor(m_displayName);
    return m_editorShown;
}

void VST3InstrumentEngine::destroyScreen() {
    m_plugin.closeEditor();
    m_editorShown = false;
}

void VST3InstrumentEngine::shutdown() {
    destroyScreen();
    m_plugin.unload();
    m_loaded = false;
}
