#include "Recording/MidiDeck.h"
#include "Recording/CardInput.h"
#include "LiveAudioBus.h"
#include "CoreSynthesisBridge.h"
#include <iostream>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <ctime>
#include <iterator>
#include <xmmintrin.h>
#include <chrono>
#include "RtLog.h"
#include "AmpEffect.h"
#include "WaterEffect.h"
#include "EqEffect.h"
#include <nlohmann/json.hpp>

// type string -> ISoundEffect instance (extend here as the effect collection grows)
static std::unique_ptr<ISoundEffect> makeEffect(const std::string& type) {
    if (type == "amp" || type == "Lepp-Amp") return std::make_unique<AmpEffect>();
    if (type == "water") return std::make_unique<WaterEffect>();
    if (type == "eq" || type == "Lepp-Eq")   return std::make_unique<EqEffect>();
    return nullptr;
}
// CoreSynthesisBridge::CoreSynthesisBridge() {}

// bool CoreSynthesisBridge::init(const SampleDataMap& samples, int sample_rate, int buffer_size) {
//     currentSampleRate = sample_rate;
// #if USE_SYNTHESIS_ENGINE == 3
//     const std::vector<NoteInstanceConfig>* configs_ptr = static_cast<const std::vector<NoteInstanceConfig>*>(&samples);
//     if (configs_ptr->empty()) return false;
//     std::unordered_map<std::string, NoteInstanceConfig> configMap;
//     for (const auto& config : *configs_ptr) { configMap[config.note_name] = config; }
//     try { voiceManager.emplace(configMap); } catch (...) { return false; }
// #elif USE_SYNTHESIS_ENGINE == 4
//     maxiSettings::setup(sample_rate, 2, buffer_size);
//     for (int i = 0; i < MAX_POLYPHONY; ++i) {
//         maxiEnvelopes[i].setAttack(TUNING_ADSR_ATTACK_TIME_SEC * 1000.0);
//         maxiEnvelopes[i].setDecay(TUNING_ADSR_DECAY_TIME_SEC * 1000.0);
//         maxiEnvelopes[i].setSustain(TUNING_ADSR_SUSTAIN_LEVEL);
//         maxiEnvelopes[i].setRelease(TUNING_ADSR_RELEASE_TIME_SEC * 1000.0);
//     }
// #else
//     this->preloadedSamplesRef = &samples;
//     if (this->preloadedSamplesRef->empty()) return false;
//     for (int i = 0; i < MAX_POLYPHONY; ++i) { voiceStatusTracker[i].store(0); freeVoiceStack[i].store(i); }
//     freeVoiceStackPointer.store(MAX_POLYPHONY);
// #endif
//     return true;
// }

// void CoreSynthesisBridge::noteOn(const std::string& note_name, std::optional<double> timeToNextNote) {
// #if USE_SYNTHESIS_ENGINE == 3
//     try {
//         if (voiceManager) voiceManager->noteOn(note_name, timeToNextNote);
//     } catch (const std::exception& e) {
//         std::cerr << "[NOTEON_CRASH_CATCH] FATAL EXCEPTION on noteOn '" << note_name << "': " << e.what() << std::endl;
//     } catch (...) {
//         std::cerr << "[NOTEON_CRASH_CATCH] UNKNOWN FATAL EXCEPTION on noteOn '" << note_name << "'." << std::endl;
//     }
// #elif USE_SYNTHESIS_ENGINE == 4
//     std::lock_guard<std::recursive_mutex> lock(maxiMutex);
//     if (maxiActiveNotes.count(note_name)) { 
//         maxiEnvelopes[maxiActiveNotes[note_name]].trigger = 1; 
//         return; 
//     }
    
//     double freq = 440.0;
//     auto it = maxiPitchMap.find(note_name);
//     if (it != maxiPitchMap.end()) freq = it->second;
//     else freq = parseNoteToFrequency(note_name); 

//     int v = -1;
//     for (int i = 0; i < MAX_POLYPHONY; ++i) if (!maxiVoiceActive[i]) { v = i; break; }
//     if (v == -1) { 
//         for (int i = 0; i < MAX_POLYPHONY; ++i) if (maxiEnvelopes[i].trigger == 0) { v = i; break; }
//         if (v == -1) v = 0;
//         maxiActiveNotes.erase(maxiNoteNames[v]);
//     }
//     maxiVoiceActive[v] = true; maxiFrequencies[v] = freq;
//     maxiNoteNames[v] = note_name; maxiActiveNotes[note_name] = v; maxiEnvelopes[v].trigger = 1;
// #else
//     int index = commandWriteIndex.fetch_add(1, std::memory_order_relaxed) % COMMAND_QUEUE_SIZE;
//     if (commandQueue[index].isPending.load(std::memory_order_acquire)) return;
//     commandQueue[index].noteName = note_name; commandQueue[index].isNoteOn = true;
//     commandQueue[index].timeToNextNote = timeToNextNote;
//     commandQueue[index].isPending.store(true, std::memory_order_release);
// #endif
// }

// void CoreSynthesisBridge::noteOff(const std::string& note_name) {
// #if USE_SYNTHESIS_ENGINE == 3
//     if (voiceManager) voiceManager->noteOff(note_name);
// #elif USE_SYNTHESIS_ENGINE == 4
//     std::lock_guard<std::recursive_mutex> lock(maxiMutex);
//     auto it = maxiActiveNotes.find(note_name);
//     if (it != maxiActiveNotes.end()) { maxiEnvelopes[it->second].trigger = 0; maxiActiveNotes.erase(it); }
// #else
//     int index = commandWriteIndex.fetch_add(1, std::memory_order_relaxed) % COMMAND_QUEUE_SIZE;
//     if (commandQueue[index].isPending.load(std::memory_order_acquire)) return;
//     commandQueue[index].noteName = note_name; commandQueue[index].isNoteOn = false;
//     commandQueue[index].timeToNextNote = std::nullopt;
//     commandQueue[index].isPending.store(true, std::memory_order_release);
// #endif
// }

// void CoreSynthesisBridge::render(float* outputBuffer, unsigned long frameCount) {
// #if USE_SYNTHESIS_ENGINE != 3 && USE_SYNTHESIS_ENGINE != 4
//     // Process Command Queue for Modes 1/2
//     int currentWrite = commandWriteIndex.load(std::memory_order_relaxed);
//     int currentRead = commandReadIndex.load(std::memory_order_relaxed);
//     while (currentRead != currentWrite) {
//         int index = currentRead % COMMAND_QUEUE_SIZE;
//         BRIDGE_NoteCommand& command = commandQueue[index];
//         if (command.isPending.load(std::memory_order_acquire)) { 
//             std::lock_guard<std::recursive_mutex> lock(audioMutex); 
//             if (command.isNoteOn) processNoteOnInternal(command.noteName, command.timeToNextNote);
//             else processNoteOffInternal(command.noteName);
//             command.isPending.store(false, std::memory_order_release);
//         }
//         currentRead++; 
//     }
//     commandReadIndex.store(currentWrite, std::memory_order_release); 
// #endif

// #if USE_SYNTHESIS_ENGINE == 3
//     try {
//         if (voiceManager) {
//             voiceManager->renderBuffer(outputBuffer, frameCount, m_globalSampleCounter.load());
//         }   
//     } catch (const std::exception& e) {
//         std::cerr << "[RENDER_CRASH_CATCH] FATAL EXCEPTION in audio thread: " << e.what() << std::endl;
//         std::memset(outputBuffer, 0, frameCount * 2 * sizeof(float));
//     } catch (...) {
//         std::cerr << "[RENDER_CRASH_CATCH] UNKNOWN FATAL EXCEPTION in audio thread." << std::endl;
//         std::memset(outputBuffer, 0, frameCount * 2 * sizeof(float));
//     }
//     m_globalSampleCounter.fetch_add(frameCount);

// #elif USE_SYNTHESIS_ENGINE == 4
//     std::lock_guard<std::recursive_mutex> lock(maxiMutex);
//     for (unsigned long i = 0; i < frameCount; ++i) {
//         double mix = 0.0;
//         for (int v = 0; v < MAX_POLYPHONY; ++v) {
//             double wave = maxiOscillators[v].saw(maxiFrequencies[v]);
//             double adsr = maxiEnvelopes[v].adsr(1.0, maxiEnvelopes[v].trigger);
//             if (maxiEnvelopes[v].trigger == 0 && adsr < 0.005) { maxiVoiceActive[v] = false; adsr = 0.0; }
//             mix += wave * adsr;
//         }
//         float final_sample = std::clamp((float)(mix * 0.15), -1.0f, 1.0f);
//         outputBuffer[i*2] = final_sample;
//         outputBuffer[i*2+1] = final_sample;
//     }
//     m_globalSampleCounter.fetch_add(frameCount);

// #else
//     long long current_global_count = m_globalSampleCounter.load();
//     const unsigned long FRAME_COUNT_SIMD = frameCount & ~0x7; 
    
//     const __m256 PIVOT_ZERO = _mm256_setzero_ps();
//     const __m256 PIVOT_ONE = _mm256_set1_ps(1.0f);
//     const __m256 PIVOT_FINAL_GAIN = _mm256_set1_ps(BRIDGE_FINAL_MIX_GAIN);
//     const __m256 PIVOT_NEG_ONE = _mm256_set1_ps(-1.0f);

//     for (unsigned long i = 0; i < FRAME_COUNT_SIMD; i += 8) {
//         __m256 mix_vector = PIVOT_ZERO;
        
//         for (int j = 0; j < MAX_POLYPHONY; ++j) {
//             NoteInstance& note = voicePool[j];
//             if (voiceStatusTracker[j].load(std::memory_order_relaxed) != 0) {
//                 float samples[8] = {
//                     note.getNextSample(current_global_count + i + 0), note.getNextSample(current_global_count + i + 1),
//                     note.getNextSample(current_global_count + i + 2), note.getNextSample(current_global_count + i + 3),
//                     note.getNextSample(current_global_count + i + 4), note.getNextSample(current_global_count + i + 5),
//                     note.getNextSample(current_global_count + i + 6), note.getNextSample(current_global_count + i + 7)
//                 };
                
//                 __m256 current_sample_vector = _mm256_loadu_ps(samples);
//                 mix_vector = _mm256_add_ps(mix_vector, current_sample_vector);
                
//                 if (voiceStatusTracker[j].load(std::memory_order_acquire) == 2 && !note.isActive()) {
//                     int expected = 2;
//                     if (voiceStatusTracker[j].compare_exchange_strong(expected, 0, std::memory_order_acq_rel)) {
//                         int pointer = freeVoiceStackPointer.load(std::memory_order_relaxed);
//                         if (pointer < MAX_POLYPHONY) {
//                             freeVoiceStack[pointer].store(j, std::memory_order_relaxed);
//                             freeVoiceStackPointer.fetch_add(1, std::memory_order_release);
//                         }
//                     }
//                 }
//             }
//         }
        
//         __m256 final_sample_vector = _mm256_mul_ps(mix_vector, PIVOT_FINAL_GAIN);
//         final_sample_vector = _mm256_min_ps(final_sample_vector, PIVOT_ONE);
//         final_sample_vector = _mm256_max_ps(final_sample_vector, PIVOT_NEG_ONE);

//         float temp_output[8]; 
//         _mm256_storeu_ps(temp_output, final_sample_vector);
        
//         unsigned long output_index = (i * 2);
//         for (int k = 0; k < 8; ++k) {
//             outputBuffer[output_index + (k * 2)] = temp_output[k];      
//             outputBuffer[output_index + (k * 2) + 1] = temp_output[k];  
//         }
//     }
    
//     for (unsigned long i = FRAME_COUNT_SIMD; i < frameCount; ++i) {
//         float mix = 0.0f;
//         long long sample_index_in_time = current_global_count + i;
        
//         for (int j = 0; j < MAX_POLYPHONY; ++j) {
//             NoteInstance& note = voicePool[j];
//             if (voiceStatusTracker[j].load(std::memory_order_relaxed) != 0) { 
//                 mix += note.getNextSample(sample_index_in_time);
//                 if (voiceStatusTracker[j].load(std::memory_order_acquire) == 2 && !note.isActive()) {
//                     int expected = 2;
//                     if (voiceStatusTracker[j].compare_exchange_strong(expected, 0, std::memory_order_acq_rel)) {
//                         int pointer = freeVoiceStackPointer.load(std::memory_order_relaxed);
//                         if (pointer < MAX_POLYPHONY) {
//                             freeVoiceStack[pointer].store(j, std::memory_order_relaxed);
//                             freeVoiceStackPointer.fetch_add(1, std::memory_order_release);
//                         }
//                     }
//                 }
//             }
//         }
//         float final_sample = std::clamp(mix * BRIDGE_FINAL_MIX_GAIN, -1.0f, 1.0f);
//         unsigned long output_index = i * 2; 
//         outputBuffer[output_index] = final_sample;
//         outputBuffer[output_index + 1] = final_sample;
//     }
//     m_globalSampleCounter += frameCount;
// #endif
// }

// #if USE_SYNTHESIS_ENGINE == 4
// double CoreSynthesisBridge::parseNoteToFrequency(const std::string& noteName) {
//     std::string name = noteName;
//     if (name.rfind("note_", 0) == 0) name = name.substr(5); 
//     if (name.empty()) return 440.0;

//     char pitch = std::toupper(name[0]);
//     int pitchClass = 0;
//     switch (pitch) {
//         case 'C': pitchClass = 0; break; case 'D': pitchClass = 2; break;
//         case 'E': pitchClass = 4; break; case 'F': pitchClass = 5; break;
//         case 'G': pitchClass = 7; break; case 'A': pitchClass = 9; break;
//         case 'B': pitchClass = 11; break; default: return 440.0;
//     }

//     int cursor = 1;
//     if (name.length() > 1) {
//         if (name[cursor] == '#' || name[cursor] == 's' || name[cursor] == 'S') { pitchClass += 1; cursor++; } 
//         else if (name[cursor] == 'b' || name[cursor] == 'B') { pitchClass -= 1; cursor++; }
//     }

//     int octave = 4; 
//     if (cursor < name.length()) {
//         try { octave = std::stoi(name.substr(cursor)); } catch (...) {}
//     }

//     int midiNote = (octave + 1) * 12 + pitchClass;
//     return 440.0 * std::pow(2.0, (midiNote - 69.0) / 12.0);
// }
// #endif

// #if USE_SYNTHESIS_ENGINE != 3 && USE_SYNTHESIS_ENGINE != 4
// void CoreSynthesisBridge::processNoteOnInternal(const std::string& note_name, std::optional<double> timeToNextNote) { 
//     if (!preloadedSamplesRef || !preloadedSamplesRef->count(note_name)) return;
//     const auto& sample_data = preloadedSamplesRef->at(note_name);
//     int voiceIndex = -1;

//     auto it = activeNoteToVoiceIndex.find(note_name);
//     if (it != activeNoteToVoiceIndex.end()) {
//         voiceIndex = it->second;
//         NoteInstance& targetVoice = voicePool[voiceIndex];
//         targetVoice.setSampleData(sample_data); 
//         targetVoice.setNoteName(note_name);
//         targetVoice.reset(timeToNextNote);
//         return;
//     }
    
//     int pointer = freeVoiceStackPointer.fetch_sub(1, std::memory_order_acquire);
//     if (pointer > 0) {
//         voiceIndex = freeVoiceStack[pointer - 1].load(std::memory_order_relaxed);
//     } else {
//         freeVoiceStackPointer.fetch_add(1, std::memory_order_release);
//         return; 
//     }

//     NoteInstance& targetVoice = voicePool[voiceIndex];
//     targetVoice.setSampleData(sample_data); 
//     targetVoice.setNoteName(note_name); 
//     targetVoice.reset(timeToNextNote); 
    
//     voiceStatusTracker[voiceIndex].store(1);
//     activeNoteToVoiceIndex[note_name] = voiceIndex;
// }

// void CoreSynthesisBridge::processNoteOffInternal(const std::string& note_name) {
//     auto it = activeNoteToVoiceIndex.find(note_name);
//     if (it != activeNoteToVoiceIndex.end()) {
//         int voiceIndex = it->second;
//         voicePool[voiceIndex].noteOff(); 
//         activeNoteToVoiceIndex.erase(it);
//         voiceStatusTracker[voiceIndex].store(2); 
//     }
// }
// #endif



CoreSynthesisBridge::CoreSynthesisBridge() {
    m_globalSampleCounter.store(0);
}

void CoreSynthesisBridge::attachDeck(IMusicEngine& engine) {
    engine.midiDeck = std::make_shared<MidiDeck>();
    IMusicEngine* e = &engine;
    engine.midiDeck->setSinks(
        [this](const std::string& name, float velocity, int channel, bool on) {
            if (on) noteOn(name, velocity, channel, std::nullopt, {});
            else noteOff(name, channel, {});
        },
        [e](int channel, int program) {
            if (channel != 9 && channel < e->getChannelCount()) e->setChannelPreset(channel, program);   // channel 10 stays the drum kit
        });
}
void CoreSynthesisBridge::detachDeck(IMusicEngine& engine) {
    if (!engine.midiDeck) return;
    engine.midiDeck->stop();              // releases what it holds
    engine.midiDeck->setSinks({}, {});
}

CoreSynthesisBridge::~CoreSynthesisBridge() {
    if (activeEngine) detachDeck(*activeEngine);
    // A joinable std::thread destructing while still running calls
    // std::terminate() -- stopRecording() already handles the normal path,
    // this just covers "the app closed mid-recording" without a crash.
    if (m_recording.load(std::memory_order_relaxed)) stopRecording();

    std::lock_guard<std::mutex> lock(engineMutex);
    if (activeEngine) {
        activeEngine->hideUI();
        activeEngine->hideChannelUI();
        activeEngine->shutdown();
        activeEngine.reset();
    }
    for (auto& e : effects) { e.fx->hideUI(); e.fx->hideChannelUI(); }
}

// bool CoreSynthesisBridge::init(std::unique_ptr<IMusicEngine> engine, const std::string& samples_folder, int sample_rate, int buffer_size, const std::map<std::string, std::string>& synth_params) {
//     std::lock_guard<std::mutex> lock(engineMutex);
    
//     if (!engine) {
//         std::cerr << "[CoreSynthesisBridge] FATAL: No IMusicEngine provided!" << std::endl;
//         return false;
//     }

//     activeEngine = std::move(engine);
//     m_sampleRate = sample_rate;

//     // Build the post-render effect chain (empty == None == unchanged behavior).
//     buildEffectChain(synth_params);

//     // The Specific engine loads its own WAVs! No more GameEngine interference.
//     return activeEngine->init(samples_folder, synth_params);
// }


bool CoreSynthesisBridge::init(std::unique_ptr<IMusicEngine> engine,
                               const std::map<std::string, std::string>& synth_params) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!engine) {
        std::cerr << "[CoreSynthesisBridge] FATAL: No IMusicEngine provided!" << std::endl;
        return false;
    }

    activeEngine = std::move(engine);
    attachDeck(*activeEngine);
    m_sampleRate = SAMPLE_RATE; // fallback

    // Extract sample rate from synth_params if present
    auto it = synth_params.find("sample_rate");
    if (it != synth_params.end()) {
        try { m_sampleRate = std::stoi(it->second); }
        catch (...) { /* keep default */ }
    }

    // Build post‑render effect chain (empty == None)
    buildEffectChain(synth_params);

    // The engine’s init expects ONLY a map; it must contain "samples_folder" etc.
    // We pass synth_params as is – the caller (GameEngine) will have inserted
    // samples_folder, sample_rate, buffer_size if needed.
    return activeEngine->init(synth_params);
}




bool CoreSynthesisBridge::swapEngine(std::unique_ptr<IMusicEngine> newEngine,
                                     const std::map<std::string, std::string>& params) {
    if (!newEngine) return false;

    // Hot-swap without stalling the audio thread. Same ORDER as always (old
    // shutdown -> new init -> new becomes active): two engines never run at
    // once. The slow parts (tsf file load, VST3 module init, sample loading)
    // run outside the lock render() needs; render() outputs silence meanwhile.
    std::unique_ptr<IMusicEngine> old;
    if (activeEngine) detachDeck(*activeEngine);   // before the lock: it may be sending notes
    {
        std::lock_guard<std::mutex> lock(engineMutex);
        drainNoteCommands();              // pending notes belong to the old engine
        old = std::move(activeEngine);    // render() now outputs silence
    }
    if (old) {
        // Close its screens while it is still whole (their threads call back
        // into it every frame), then shut down, then destroy.
        old->hideUI();
        old->hideChannelUI();
        old->shutdown();
        old.reset();
    }

    int newRate = SAMPLE_RATE;
    if (auto it = params.find("sample_rate"); it != params.end()) {
        try { newRate = std::stoi(it->second); } catch (...) {}
    }
    attachDeck(*newEngine);
    if (!newEngine->init(params)) {
        detachDeck(*newEngine);
        // A failed engine is NOT installed (it used to be: every note then went
        // to a dead engine -- silence). The slot stays empty; the Runtime puts
        // the previous engine back.
        newEngine->hideUI();
        newEngine->hideChannelUI();
        newEngine->shutdown();
        std::lock_guard<std::mutex> lock(engineMutex);
        m_sampleRate = newRate;
        return false;
    }
    std::lock_guard<std::mutex> lock(engineMutex);
    m_sampleRate = newRate;
    activeEngine = std::move(newEngine);
    return true;
}

void CoreSynthesisBridge::buildEffectChain(const std::map<std::string, std::string>& synth_params) {
    effects.clear();
    auto it = synth_params.find("sound_effects");
    if (it == synth_params.end() || it->second.empty()) return;   // None

    try {
        auto arr = nlohmann::json::parse(it->second);
        if (!arr.is_array()) return;
        for (const auto& obj : arr) {
            if (!obj.is_object() || !obj.contains("type")) continue;
            std::string type = obj["type"].get<std::string>();
            auto fx = makeEffect(type);
            if (!fx) { std::cerr << "[Bridge] unknown sound effect '" << type << "' — skipped\n"; continue; }
            // flatten the object's fields into a string map (same convention as engine params)
            std::map<std::string, std::string> fxParams;
            for (auto f = obj.begin(); f != obj.end(); ++f) {
                if (f.key() == "type") continue;
                fxParams[f.key()] = f.value().is_string() ? f.value().get<std::string>() : f.value().dump();
            }
            if (fx->init(fxParams, m_sampleRate)) {
                std::cout << "[Bridge] sound effect added: " << fx->name() << "\n";
                effects.push_back({m_nextEffectStageId++, std::nullopt, std::move(fx)});
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "[Bridge] bad 'sound_effects' JSON: " << e.what() << "\n";
    }
}

CoreSynthesisBridge::EffectStageHandle CoreSynthesisBridge::addEffectStage(
        std::unique_ptr<ISoundEffect> fx, std::optional<int> channelIndex) {
    std::lock_guard<std::mutex> lock(engineMutex);
    size_t id = m_nextEffectStageId++;
    effects.push_back({id, channelIndex, std::move(fx)});
    refreshChannelFx();
    return {id};
}

void CoreSynthesisBridge::removeEffectStage(EffectStageHandle handle) {
    // Detach under the lock, destroy after releasing it -- an effect's
    // destructor (UI window teardown, buffer frees) never stalls render().
    std::vector<EffectEntry> removed;
    {
        std::lock_guard<std::mutex> lock(engineMutex);
        auto it = std::stable_partition(effects.begin(), effects.end(),
            [&](const EffectEntry& e) { return e.id != handle.id; });
        std::move(it, effects.end(), std::back_inserter(removed));
        effects.erase(it, effects.end());
        refreshChannelFx();
    }
    for (auto& e : removed) { e.fx->hideUI(); e.fx->hideChannelUI(); }   // screens first, then destroy
}

size_t CoreSynthesisBridge::effectStageCount() const {
    std::lock_guard<std::mutex> lock(engineMutex);
    return effects.size();
}

// ── Note events ─────────────────────────────────────────────────────────────
// Each public overload keeps calling the SAME engine overload it always did;
// it is just replayed on the audio thread at the top of the next block (see
// NoteCmd in the header). The recording note log is stamped there too, with
// the exact frame the note took effect at (see pushNoteLog).
void CoreSynthesisBridge::noteOn(const std::string& note_name, std::optional<double> timeToNextNote) {
    enqueueNote(NoteCmd::Kind::OnFull, note_name, 0.85f, 0, timeToNextNote, {});
}

void CoreSynthesisBridge::noteOff(const std::string& note_name) {
    enqueueNote(NoteCmd::Kind::OffFull, note_name, 0.0f, 0, std::nullopt, {});
}

void CoreSynthesisBridge::noteOn(const std::string& note_name, std::optional<double> timeToNextNote, const std::any& extra) {
    enqueueNote(NoteCmd::Kind::OnExtra, note_name, 0.0f, 0, timeToNextNote, extra);
}

void CoreSynthesisBridge::noteOff(const std::string& note_name, const std::any& extra) {
    enqueueNote(NoteCmd::Kind::OffExtra, note_name, 0.0f, 0, std::nullopt, extra);
}

void CoreSynthesisBridge::noteOn(const std::string& note_name, float velocity, int channel,
                                  std::optional<double> timeToNextNote, const std::any& extra) {
    enqueueNote(NoteCmd::Kind::OnFull, note_name, velocity, channel, timeToNextNote, extra);
}

void CoreSynthesisBridge::noteOff(const std::string& note_name, int channel, const std::any& extra) {
    enqueueNote(NoteCmd::Kind::OffFull, note_name, 0.0f, channel, std::nullopt, extra);
}

void CoreSynthesisBridge::enqueueNote(NoteCmd::Kind kind, const std::string& name, float velocity,
                                      int channel, std::optional<double> t, const std::any& extra) {
    std::lock_guard<std::mutex> producer(m_cmdProducerMutex);   // producers only, never the audio thread
    size_t w = m_cmdWrite.load(std::memory_order_relaxed);
    if (w - m_cmdRead.load(std::memory_order_acquire) >= kCmdCapacity) {
        // Ring full: the audio thread isn't draining (stream paused/stopped).
        // Old synchronous behaviour -- replay everything pending in order,
        // then apply this one directly. Nothing is dropped or reordered.
        std::lock_guard<std::mutex> lock(engineMutex);
        drainNoteCommands();
        NoteCmd c{kind, name, t, extra, velocity, channel};
        applyNoteCommand(c);
        return;
    }
    NoteCmd& slot = m_cmdRing[w & (kCmdCapacity - 1)];
    slot.kind = kind;
    slot.name = name;               // overwrites (and frees) the old slot content HERE, off the audio thread
    slot.timeToNextNote = t;
    slot.extra = extra;
    slot.velocity = velocity;
    slot.channel = channel;
    m_cmdWrite.store(w + 1, std::memory_order_release);
}

void CoreSynthesisBridge::enqueueRaw(bool isOn, const void* data, size_t size) {
    std::lock_guard<std::mutex> producer(m_cmdProducerMutex);
    size_t w = m_cmdWrite.load(std::memory_order_relaxed);
    NoteCmd::Kind kind = isOn ? NoteCmd::Kind::RawOn : NoteCmd::Kind::RawOff;
    const uint8_t* b = static_cast<const uint8_t*>(data);
    if (w - m_cmdRead.load(std::memory_order_acquire) >= kCmdCapacity) {
        std::lock_guard<std::mutex> lock(engineMutex);     // same full-ring fallback as typed notes
        drainNoteCommands();
        NoteCmd c; c.kind = kind; c.bytes.assign(b, b + size);
        applyNoteCommand(c);
        return;
    }
    NoteCmd& slot = m_cmdRing[w & (kCmdCapacity - 1)];
    slot.kind = kind;
    slot.bytes.assign(b, b + size);   // reuses the slot's capacity; any growth happens HERE, off the audio thread
    m_cmdWrite.store(w + 1, std::memory_order_release);
}

bool CoreSynthesisBridge::noteOnRaw(const void* payload) {
    std::lock_guard<std::mutex> lock(engineMutex);
    drainNoteCommands();
    return activeEngine && activeEngine->noteOnRaw(payload);
}

void CoreSynthesisBridge::noteOffRaw(const void* payload) {
    std::lock_guard<std::mutex> lock(engineMutex);
    drainNoteCommands();
    if (activeEngine) activeEngine->noteOffRaw(payload);
}

void CoreSynthesisBridge::drainNoteCommands() {
    size_t r = m_cmdRead.load(std::memory_order_relaxed);
    const size_t w = m_cmdWrite.load(std::memory_order_acquire);
    if (r == w) return;
    for (; r != w; ++r) applyNoteCommand(m_cmdRing[r & (kCmdCapacity - 1)]);
    m_cmdRead.store(r, std::memory_order_release);
}

void CoreSynthesisBridge::applyNoteCommand(const NoteCmd& c) {
    if (!activeEngine) {
        if (c.kind == NoteCmd::Kind::OnFull)
            rtlog::post("[CoreSynthesisBridge] note dropped, no engine: ", c.name.c_str());
        return;
    }
    if (c.kind != NoteCmd::Kind::RawOn && c.kind != NoteCmd::Kind::RawOff)
        if (lepp_rec::GroupMix* own = m_ownMix ? m_ownMix : m_mainMix)
            own->ram.pushNote(c.name, c.kind == NoteCmd::Kind::OnFull || c.kind == NoteCmd::Kind::OnExtra);
    if (m_recording.load(std::memory_order_relaxed) && m_recordStartFrame >= 0 && c.kind != NoteCmd::Kind::RawOn && c.kind != NoteCmd::Kind::RawOff)
        pushNoteLog(c.name, c.kind == NoteCmd::Kind::OnFull || c.kind == NoteCmd::Kind::OnExtra);
    switch (c.kind) {
        case NoteCmd::Kind::OnFull:   activeEngine->noteOn(c.name, c.velocity, c.channel, c.timeToNextNote, c.extra); break;
        case NoteCmd::Kind::OnExtra:  activeEngine->noteOn(c.name, c.timeToNextNote, c.extra); break;
        case NoteCmd::Kind::OffFull:  activeEngine->noteOff(c.name, c.channel, c.extra); break;
        case NoteCmd::Kind::OffExtra: activeEngine->noteOff(c.name, c.extra); break;
        case NoteCmd::Kind::RawOn:    activeEngine->noteOnRaw(c.bytes.data()); break;
        case NoteCmd::Kind::RawOff:   activeEngine->noteOffRaw(c.bytes.data()); break;
    }
}

// Flush-to-zero + denormals-are-zero for the duration of one render, then the
// caller's MXCSR is restored exactly. Only values below 1.18e-38 (~ -760 dBFS)
// are affected -- 31 orders of magnitude under a 24-bit converter's LSB
// (1.19e-7), so no audible or measurable signal content changes, while the
// 10-100x slow path x86 takes on denormal arithmetic (decaying IIR/reverb/
// waveguide/modal tails) disappears for every engine and effect, not just the
// two that used to set it themselves.
namespace {
struct ScopedFlushDenormals {
    unsigned int saved;
    ScopedFlushDenormals() : saved(_mm_getcsr()) { _mm_setcsr(saved | 0x8040u); }
    ~ScopedFlushDenormals() { _mm_setcsr(saved); }
};
}

// The output asks for `frameCount` frames on ITS clock. With a live input
// running, the input card is the master clock (InputClock.h): the engine renders
// on the card's clock and ONE converter here, at the very end, takes it to the
// output's clock -- steered by how full the input's buffer is. Takes, stems and
// every effect therefore hold exactly the card's samples. Without a live input
// this is a plain call: no converter, no delay.
void CoreSynthesisBridge::render(float* outputBuffer, unsigned long frameCount) {
    auto& clk = lepp_rec::inputClock();
    const bool top = (m_ownMix == nullptr);
    if (!top) { renderEngine(outputBuffer, frameCount); return; }
    // Who is master this block: the card input if it is open, else the guitar bus
    // if something is pulling from it. A master that stops pulling hands back.
    // An input counts only while it really DELIVERS sound (each input bumps its
    // own counter on every pull that gave audio, master or not). Quiet for 50
    // blocks = not a master; it becomes one again the moment it delivers. So the
    // master changes only on a real change -- never back and forth.
    lepp_rec::CardInput* card = m_takeRec ? m_takeRec->card.load(std::memory_order_acquire) : nullptr;
    const uint64_t cardA = clk.cardAlive.load(std::memory_order_relaxed), busA = clk.busAlive.load(std::memory_order_relaxed);
    m_cardQuiet = cardA != m_lastCardAlive ? 0 : std::min(m_cardQuiet + 1, 1000);
    m_busQuiet  = busA  != m_lastBusAlive  ? 0 : std::min(m_busQuiet + 1, 1000);
    m_lastCardAlive = cardA; m_lastBusAlive = busA;
    int owner = 0;
    if (card && card->isOpen() && m_cardQuiet <= 50) owner = lepp_rec::InputClock::Card;
    else if (LiveAudioBus::instance().isActive() && !LiveAudioBus::instance().hasDirectProducer() && m_busQuiet <= 50) owner = lepp_rec::InputClock::Bus;
    clk.owner.store(owner, std::memory_order_relaxed);
    if (owner == 0) {
        if (m_lastOwner != 0) { m_lastOwner = 0; m_outPpm.store(0.0, std::memory_order_relaxed); }
        renderEngine(outputBuffer, frameCount);
        return;
    }
    constexpr size_t kChunk = 2048;
    if (m_outConvRate != m_sampleRate || m_lastOwner != owner) {   // once per rate / master: small allocation on this thread
        const size_t inMax = kChunk + kChunk / 50 + 256;
        m_outConvL.configure(m_sampleRate, m_sampleRate, 12, inMax, false);
        m_outConvR.configure(m_sampleRate, m_sampleRate, 12, inMax, false);
        m_engBuf.assign(2 * inMax, 0.0f);
        m_convInL.assign(inMax, 0.0f); m_convInR.assign(inMax, 0.0f);
        m_convOutL.assign(kChunk, 0.0f); m_convOutR.assign(kChunk, 0.0f);
        m_outDrift.reset(5000.0);
        m_outConvRate = m_sampleRate;
        m_ownerQuiet = 0;
    }
    m_lastOwner = owner;
    // depth > target: the card delivers faster than the output plays -> the
    // engine renders a little more per output block (consumes the card faster).
    const double dt = (double)frameCount / std::max(1, m_sampleRate);
    const double trim = m_outDrift.update(clk.depth.load(std::memory_order_relaxed), clk.target.load(std::memory_order_relaxed), dt,
                                          clk.rate.load(std::memory_order_relaxed));
    m_outConvL.setDriftTrim(trim); m_outConvR.setDriftTrim(trim);
    m_outPpm.store(trim * 1e6, std::memory_order_relaxed);
    for (unsigned long at = 0; at < frameCount;) {
        const size_t k = std::min<size_t>(frameCount - at, kChunk);
        const size_t need = std::min(m_outConvL.inputNeededFor(k), m_convInL.size());
        if (need) {
            renderEngine(m_engBuf.data(), (unsigned long)need);
            for (size_t i = 0; i < need; ++i) { m_convInL[i] = m_engBuf[2 * i]; m_convInR[i] = m_engBuf[2 * i + 1]; }
            m_outConvL.feed(m_convInL.data(), need); m_outConvR.feed(m_convInR.data(), need);
        }
        const size_t got = std::min(m_outConvL.generate(m_convOutL.data(), k), m_outConvR.generate(m_convOutR.data(), k));
        float* o = outputBuffer + 2 * at;
        for (size_t i = 0; i < got; ++i) { o[2 * i] = m_convOutL[i]; o[2 * i + 1] = m_convOutR[i]; }
        for (size_t i = got; i < k; ++i) { o[2 * i] = 0.0f; o[2 * i + 1] = 0.0f; }   // never happens: need was computed for k
        at += k;
    }
}

void CoreSynthesisBridge::renderEngine(float* outputBuffer, unsigned long frameCount) {
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    const bool top = (m_ownMix == nullptr);       // a group's bridge is measured as part of its parent
    const double blockSec = (double)frameCount / std::max(1, m_sampleRate);
    if (top) {
        // Woken far later than the previous block lasted: the device ran dry.
        if (m_lastStartValid) {
            const double gap = std::chrono::duration<double>(t0 - m_lastStart).count();
            if (gap > 2.0 * m_lastBlockSec && gap < 1.0) m_overruns.fetch_add(1, std::memory_order_relaxed);
        }
        m_lastStart = t0; m_lastBlockSec = blockSec; m_lastStartValid = true;
    }
    // The audio thread never waits on another thread: holders of this lock
    // only do short edits, so a few tries cover nearly every collision. If it
    // is still taken (the holder got descheduled) this block is silent and
    // counted, instead of an unbounded wait for a UI thread.
    std::unique_lock<std::mutex> lock(engineMutex, std::defer_lock);
    bool locked = false;
    // Wait at most a quarter of this block's time for a UI edit to finish
    // (was a fixed ~2000 spins, about 0.1 ms: a UI thread paused by Windows
    // mid-edit made the whole block silent, a crack).
    {
        const auto giveUp = t0 + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(0.25 * blockSec));
        for (int i = 0; !(locked = lock.try_lock()); ++i) {
            _mm_pause();
            if ((i & 63) == 63 && Clock::now() > giveUp) break;
        }
    }
    if (locked) {
        renderLocked(outputBuffer, frameCount);
        if (frameCount) { m_lastOut[0] = outputBuffer[2 * frameCount - 2]; m_lastOut[1] = outputBuffer[2 * frameCount - 1]; }
    } else {
        // Still taken: no step to silence (a click) -- the sound fades out over 64 samples.
        for (unsigned long i = 0; i < frameCount; ++i) {
            const float g = std::max(0.0f, 1.0f - (float)(i + 1) / 64.0f);
            outputBuffer[2 * i] = m_lastOut[0] * g; outputBuffer[2 * i + 1] = m_lastOut[1] * g;
        }
        m_lastOut[0] = m_lastOut[1] = 0.0f;
        m_globalSampleCounter.fetch_add(frameCount, std::memory_order_relaxed);
        m_lockMisses.fetch_add(1, std::memory_order_relaxed);
    }
    if (locked) lock.unlock();
    if (!top) return;
    limitMaster(outputBuffer, frameCount);
    const double load = std::chrono::duration<double>(Clock::now() - t0).count() / std::max(1e-6, blockSec);
    m_load.store(m_load.load(std::memory_order_relaxed) * 0.95f + (float)load * 0.05f, std::memory_order_relaxed);
    if ((float)load > m_loadPeak.load(std::memory_order_relaxed)) m_loadPeak.store((float)load, std::memory_order_relaxed);
    if (load > 1.0) m_overruns.fetch_add(1, std::memory_order_relaxed);
}

// Safety net on the final mix only: a 1.5 ms look-ahead limiter (see
// LookaheadLimiter.h). Below the ceiling it is a pure 1.5 ms delay; over it the
// volume dips smoothly just before the peak instead of chopping the wave, so
// overlapping loud parts no longer crunch. Takes are captured before this, so
// they keep the real levels. A NaN/inf from any effect becomes silence here.
void CoreSynthesisBridge::limitMaster(float* out, unsigned long frameCount) {
    if (m_limRate != m_sampleRate) {   // first block, or a new rate: ~1 KB once, on this thread (the only user)
        m_lim.init(std::max(1, m_sampleRate));
        m_limRate = m_sampleRate;
    }
    const float minG = m_lim.process(out, frameCount);
    if (minG < m_limMin.load(std::memory_order_relaxed)) m_limMin.store(minG, std::memory_order_relaxed);
}

void CoreSynthesisBridge::renderLocked(float* outputBuffer, unsigned long frameCount) {
    ScopedFlushDenormals ftz;
    const long long blockStart = m_globalSampleCounter.load(std::memory_order_relaxed);
    const bool recording = m_recording.load(std::memory_order_acquire);
    // recOffset: first frame of THIS block that belongs to the take, -1 = none
    // (not recording, or an armed take still counting in).
    long long recOffset = -1;
    if (recording) {
        long long arm = m_recordArmFrame.load(std::memory_order_relaxed);
        if (arm < 0) { arm = blockStart; m_recordArmFrame.store(arm, std::memory_order_relaxed); }
        if (blockStart + (long long)frameCount > arm) {
            recOffset = std::max<long long>(0, arm - blockStart);
            if (m_recordStartFrame < 0) {
                // Frame 0 of the WAV. Set before draining so notes applied in
                // this block are logged at t = 0, not before it.
                m_recordStartFrame = blockStart + recOffset;
                m_recordStartFrameShared.store(m_recordStartFrame, std::memory_order_release);
            }
        }
    }
    // The in-RAM take: same arming rule, its own arm frame.
    long long takeOffset = -1;
    if (m_takeRec && m_takeRec->active.load(std::memory_order_acquire)) {
        long long arm = m_takeRec->armFrame.load(std::memory_order_relaxed);
        if (arm < 0) { arm = blockStart; m_takeRec->armFrame.store(arm, std::memory_order_relaxed); }
        if (blockStart + (long long)frameCount > arm) takeOffset = std::max<long long>(0, arm - blockStart);
    }
    // No engine = a swap is loading the next one: keep its notes queued so
    // they land on the new engine once installed (what the old blocking swap
    // did implicitly), instead of dropping them.
    if (activeEngine) drainNoteCommands();
    if (activeEngine) {
        // Per-channel effects need the channels apart; otherwise one mix.
        const bool split = m_hasChannelFx && activeEngine->canRenderChannels() && renderSplit(outputBuffer, frameCount, blockStart);
        if (m_hasChannelFx) m_channelFxSkipped.store(!split, std::memory_order_relaxed);
        if (!split) activeEngine->renderBuffer(outputBuffer, frameCount, blockStart);
        // Post-render insert chain (amp, etc.). Empty == None == no-op.
        // This is this group's chain: other engine groups have their own (in
        // their own bridge), so the guitar amp never colours the piano.
        // Per-channel stages already ran inside renderSplit().
        for (auto& entry : effects) if (!entry.channelIndex) entry.fx->process(outputBuffer, frameCount);
    } else {
        std::memset(outputBuffer, 0, frameCount * 2 * sizeof(float));
    }
    // Group 0's fader + stem, then every other engine group mixed in.
    mixGroups(outputBuffer, frameCount, recOffset, takeOffset);

    // Looper: records what was just played, adds the loop on top. Runs with or
    // without an engine (a swap in progress must not stop a loop).
    if (lepp_rec::Looper* lp = m_looper.load(std::memory_order_acquire))
        lp->process(outputBuffer, frameCount, blockStart, m_sampleRate);
    m_globalSampleCounter.fetch_add(frameCount, std::memory_order_relaxed);

    // The clips ticked "record" go into what is captured; the others are only heard, below.
    if (m_takePlayer) { m_takePlayer->begin(frameCount, blockStart); m_takePlayer->mix(outputBuffer, frameCount, true); }
    // A click kept in the take goes in here, and is then already in what you hear.
    const bool clickIn = m_metronome && m_metronome->intoTake.load(std::memory_order_relaxed);
    if (clickIn) m_metronome->process(outputBuffer, frameCount, blockStart, m_sampleRate);

    // The sound card: its own track, part of the take's Mix, in the speakers only when monitored.
    lepp_rec::CardInput* card = m_takeRec ? m_takeRec->card.load(std::memory_order_acquire) : nullptr;
    const bool cardOn = card && card->isOpen();
    if (cardOn) {
        if (m_cardScratch.size() < (size_t)frameCount * 2) cardScratchTooSmall(frameCount);
        else card->pull(m_cardScratch.data(), frameCount);
    }
    const bool cardFits = cardOn && m_cardScratch.size() >= (size_t)frameCount * 2;
    if (takeOffset >= 0) {
        const size_t n = (size_t)((long long)frameCount - takeOffset);
        if (cardFits) {
            const float* c = m_cardScratch.data() + 2 * takeOffset;
            m_takeRec->cardTrack.push(c, n);
        }
        m_takeRec->mix.push(outputBuffer + 2 * takeOffset, n);   // the card joins the Mix at stop, in time
    }
    if (cardFits && card->monitor.load(std::memory_order_relaxed))
        for (size_t i = 0; i < (size_t)frameCount * 2; ++i) outputBuffer[i] += m_cardScratch[i];

    if (recOffset >= 0) {
        // Lock-free, non-blocking push -- no mutex, no I/O, no possible
        // stall here. See kRecordRingCapacity's comment for why this can't
        // glitch live playback the way the old direct drwav_write_pcm_frames
        // call (blocking disk I/O, right here, holding engineMutex) did.
        pushRecordSamples(outputBuffer + 2 * recOffset, static_cast<size_t>(frameCount - recOffset) * 2);
    }
    // Monitoring only -- AFTER the recording tap, so neither the click nor an
    // auditioned take ever ends up inside a recording.
    if (m_metronome && !clickIn) m_metronome->process(outputBuffer, frameCount, blockStart, m_sampleRate);
    if (m_takePlayer) { m_takePlayer->mix(outputBuffer, frameCount, false); m_takePlayer->end(frameCount); }
}

bool CoreSynthesisBridge::renderSplit(float* out, unsigned long frameCount, long long blockStart) {
    const int n = activeEngine->getChannelCount();
    if (n <= 0 || n > kMaxSplitChannels) return false;   // never lose channels: plain mix instead
    float* ptrs[kMaxSplitChannels];
    for (int c = 0; c < n; ++c) ptrs[c] = m_split.data() + (size_t)c * kSplitChunk * 2;
    for (unsigned long done = 0; done < frameCount; done += (unsigned long)kSplitChunk) {
        const size_t len = std::min<size_t>(kSplitChunk, frameCount - done);
        if (!activeEngine->renderChannels(ptrs, n, len, blockStart + (long long)done)) {
            if (done == 0) return false;   // engine declined: caller renders the plain mix
            std::memset(out + done * 2, 0, (frameCount - done) * 2 * sizeof(float));
            return true;
        }
        for (auto& e : effects)
            if (e.channelIndex && *e.channelIndex >= 0 && *e.channelIndex < n) e.fx->process(ptrs[*e.channelIndex], len);
        float* o = out + done * 2;
        std::memcpy(o, ptrs[0], len * 2 * sizeof(float));
        for (int c = 1; c < n; ++c) { const float* p = ptrs[c]; for (size_t i = 0; i < len * 2; ++i) o[i] += p[i]; }
    }
    return true;
}

void CoreSynthesisBridge::mixGroups(float* out, unsigned long frameCount, long long recOffset, long long takeOffset) {
    if (!m_mainMix && m_groups.empty()) return;
    bool anySolo = m_mainMix && m_mainMix->solo.load(std::memory_order_relaxed);
    for (const auto& g : m_groups) anySolo = anySolo || g.mix->solo.load(std::memory_order_relaxed);
    auto audible = [&](lepp_rec::GroupMix* m) {
        return !m->mute.load(std::memory_order_relaxed) && (!anySolo || m->solo.load(std::memory_order_relaxed));
    };
    if (m_mainMix) {
        if (recOffset >= 0) m_mainMix->stem.push(out + 2 * recOffset, (size_t)(frameCount - recOffset));
        if (takeOffset >= 0) m_mainMix->ram.push(out + 2 * takeOffset, (size_t)(frameCount - takeOffset));
        m_mainMix->applyFader(out, frameCount, audible(m_mainMix));
    }
    for (const auto& g : m_groups) {
        const bool on = audible(g.mix);
        for (unsigned long c = 0; c < frameCount; c += (unsigned long)kGroupChunk) {
            const unsigned long n = std::min<unsigned long>((unsigned long)kGroupChunk, frameCount - c);
            float* buf = m_groupScratch.data();
            g.bridge->render(buf, n);   // its own engine, queue and effect chain
            if (recOffset >= 0) {
                const long long from = std::max<long long>((long long)c, recOffset);
                if (from < (long long)(c + n))
                    g.mix->stem.push(buf + 2 * (from - (long long)c), (size_t)((long long)(c + n) - from));
            }
            if (takeOffset >= 0) {
                const long long from = std::max<long long>((long long)c, takeOffset);
                if (from < (long long)(c + n))
                    g.mix->ram.push(buf + 2 * (from - (long long)c), (size_t)((long long)(c + n) - from));
            }
            g.mix->applyFader(buf, n, on);
            for (unsigned long i = 0; i < n * 2; ++i) out[2 * c + i] += buf[i];
        }
    }
}

void CoreSynthesisBridge::pushRecordSamples(const float* interleaved, size_t sampleCount) {
    const size_t cap = m_recordRing.size();
    size_t w = m_recordRingWrite.load(std::memory_order_relaxed);
    size_t r = m_recordRingRead.load(std::memory_order_acquire);
    size_t freeSlots = cap - (w - r);
    if (sampleCount > freeSlots) {
        // Writer thread is more than ~10s behind (should never happen in
        // practice) -- drop these samples rather than block the real-time
        // audio callback. A dropped sample beats a stalled audio graph. The
        // gap is written as silence once there is room, so the take keeps time.
        m_recordDroppedSamples.fetch_add(sampleCount, std::memory_order_relaxed);
        m_recordGap += sampleCount;
        return;
    }
    if (m_recordGap > 0) {
        const size_t z = std::min(m_recordGap, freeSlots - sampleCount);
        for (size_t i = 0; i < z; ++i) m_recordRing[(w + i) & (cap - 1)] = 0.0f;
        w += z; m_recordGap -= z;
    }
    for (size_t i = 0; i < sampleCount; ++i) {
        m_recordRing[(w + i) & (cap - 1)] = interleaved[i];
    }
    m_recordRingWrite.store(w + sampleCount, std::memory_order_release);
}

void CoreSynthesisBridge::recordWriterLoop() {
    std::vector<float> scratch;
    scratch.reserve(8192);
    const size_t cap = m_recordRing.size();

    while (true) {
        size_t w = m_recordRingWrite.load(std::memory_order_acquire);
        size_t r = m_recordRingRead.load(std::memory_order_relaxed);
        size_t avail = w - r;

        drainNoteLog();

        if (avail == 0) {
            // Nothing to drain right now. Stop only once told to AND the
            // ring is fully caught up, so the tail of the take is never
            // truncated by a stopRecording() that races the last buffer.
            if (!m_recordWriterRunning.load(std::memory_order_acquire)) { drainNoteLog(); break; }
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
            continue;
        }

        scratch.resize(avail);
        for (size_t i = 0; i < avail; ++i) scratch[i] = m_recordRing[(r + i) & (cap - 1)];
        m_recordRingRead.store(r + avail, std::memory_order_release);

        // The only place m_recordMutex is taken now -- guards m_wavWriter
        // against startRecording()/stopRecording() re-init'ing it out from
        // under this thread. render() never touches this mutex anymore.
        std::lock_guard<std::mutex> lock(m_recordMutex);
        // avail is an interleaved-stereo sample count -- /2 for frames.
        // Convert to the take's format here, on the writer thread, and roll to
        // a new file part before the RIFF 4 GB limit.
        constexpr uint64_t kMaxWavBytes = 0xF0000000ull;
        const uint64_t bytes = (uint64_t)(avail / 2) * 2 * (uint64_t)lepp_rec::bitsOf(m_wavFormat) / 8;
        if (m_wavBytes > 0 && m_wavBytes + bytes > kMaxWavBytes) {
            closeWavPart("");
            ++m_wavPart;
            if (!openWavPart()) { m_recordDroppedSamples.fetch_add(avail, std::memory_order_relaxed); continue; }
        }
        m_recordFramesWritten.fetch_add(m_wavConv.write(&m_wavWriter, scratch.data(), avail / 2, 2),
                                        std::memory_order_relaxed);
        m_wavBytes += bytes;
    }
}

void CoreSynthesisBridge::pushNoteLog(const std::string& name, bool isDown) {
    // Caller holds engineMutex, so producers are already serialized: SPSC.
    const size_t w = m_noteLogWrite.load(std::memory_order_relaxed);
    if (w - m_noteLogRead.load(std::memory_order_acquire) >= kNoteLogCapacity) return;   // full: drop, never block
    NoteLogEvent& e = m_noteLogRing[w & (kNoteLogCapacity - 1)];
    e.frame  = m_globalSampleCounter.load(std::memory_order_relaxed);
    e.isDown = isDown;
    const size_t n = std::min(name.size(), sizeof(e.name) - 1);
    std::memcpy(e.name, name.data(), n);
    e.name[n] = '\0';
    m_noteLogWrite.store(w + 1, std::memory_order_release);
}

void CoreSynthesisBridge::drainNoteLog() {
    size_t r = m_noteLogRead.load(std::memory_order_relaxed);
    const size_t w = m_noteLogWrite.load(std::memory_order_acquire);
    if (r == w) return;
    const long long start = m_recordStartFrameShared.load(std::memory_order_acquire);
    std::lock_guard<std::mutex> lock(m_noteLogMutex);
    for (; r != w; ++r) {
        const NoteLogEvent& e = m_noteLogRing[r & (kNoteLogCapacity - 1)];
        if (!m_noteLogFile.is_open()) continue;
        // Seconds from the first sample of the WAV, exact to the frame.
        const double t = (start >= 0 && e.frame > start) ? (double)(e.frame - start) / (double)m_sampleRate : 0.0;
        m_noteLogFile << (e.isDown ? "ON  " : "OFF ") << e.name << " " << t << "\n";
    }
    m_noteLogRead.store(r, std::memory_order_release);
}

std::string CoreSynthesisBridge::wavTempPath() const {
    return RECORDING_STORING_FOLDER + m_recordStamp + "_recording"
         + (m_wavPart > 1 ? "_part" + std::to_string(m_wavPart) : std::string()) + "_TEMP.wav";
}

bool CoreSynthesisBridge::openWavPart() {
    m_currentWavPath = wavTempPath();
    drwav_data_format format = lepp_rec::makeDrwavFormat(m_wavFormat, 2, m_sampleRate);
    m_wavBytes = 0;
    return drwav_init_file_write(&m_wavWriter, m_currentWavPath.c_str(), &format, NULL);
}

void CoreSynthesisBridge::closeWavPart(const std::string& suffix) {
    drwav_uninit(&m_wavWriter);
    std::string finalWavPath = m_currentWavPath;
    if (size_t pos = finalWavPath.find("_TEMP.wav"); pos != std::string::npos) {
        finalWavPath.replace(pos, 9, suffix + ".wav");
        std::rename(m_currentWavPath.c_str(), finalWavPath.c_str());
    }
    std::cout << "[Bridge] recording saved -> " << finalWavPath << std::endl;
}

bool CoreSynthesisBridge::startRecording(lepp_rec::SampleFormat fmt) {
    return startTake(fmt, -1, false);
}

bool CoreSynthesisBridge::startTake(lepp_rec::SampleFormat fmt, long long armFrame, bool stems) {
    std::lock_guard<std::mutex> lock(m_recordMutex);
    if (m_recording.load()) return false;

    try {
        if (!RECORDING_STORING_FOLDER.empty() && !std::filesystem::exists(RECORDING_STORING_FOLDER))
            std::filesystem::create_directories(RECORDING_STORING_FOLDER);
        if (!NOTES_RECORDING_STORING_FOLDER.empty() && !std::filesystem::exists(NOTES_RECORDING_STORING_FOLDER))
            std::filesystem::create_directories(NOTES_RECORDING_STORING_FOLDER);
    } catch (...) { return false; }

    std::time_t t = std::time(nullptr);
    char timeBuf[32];
    std::strftime(timeBuf, sizeof(timeBuf), "%Y%m%d_%H%M%S", std::localtime(&t));

    m_recordStamp = timeBuf;
    m_wavFormat = fmt;
    m_wavConv.setFormat(fmt);
    m_wavPart = 1;
    if (!openWavPart()) return false;

    {
        std::lock_guard<std::mutex> noteLock(m_noteLogMutex);
        m_currentNoteLogPath = NOTES_RECORDING_STORING_FOLDER + std::string(timeBuf) + "_recording_TEMP.txt";
        m_noteLogFile.open(m_currentNoteLogPath, std::ios::trunc);
    }

    // Real-time-safe recording pipeline: allocate/reset the ring and start
    // the dedicated writer thread BEFORE flipping m_recording -- so render()
    // never gets a chance to push into a ring the writer thread isn't
    // already draining. See recordWriterLoop()'s comment for the full story.
    if (m_recordRing.empty()) m_recordRing.assign(kRecordRingCapacity, 0.0f);
    m_recordRingWrite.store(0, std::memory_order_relaxed);
    m_recordRingRead.store(0, std::memory_order_relaxed);
    m_recordGap = 0;
    m_recordDroppedSamples.store(0, std::memory_order_relaxed);
    m_recordFramesWritten.store(0, std::memory_order_relaxed);
    m_noteLogWrite.store(0, std::memory_order_relaxed);
    m_noteLogRead.store(0, std::memory_order_relaxed);
    {
        // render() owns m_recordStartFrame; reset it where render() can't be mid-block.
        std::lock_guard<std::mutex> engineLock(engineMutex);
        m_recordStartFrame = -1;
        m_recordStartFrameShared.store(-1, std::memory_order_relaxed);
        m_recordArmFrame.store(armFrame, std::memory_order_relaxed);
        // Stems: one file per group, started before m_recording flips so the
        // first recorded block reaches every file. A stem that cannot be
        // created is skipped (the mix still records).
        m_takeStems = stems;
        if (stems) {
            int n = 1;
            auto stemPath = [&](const std::string& name) {
                std::string clean = name.empty() ? "group" : name;
                for (char& ch : clean) if (!isalnum((unsigned char)ch) && ch != '-' && ch != '_') ch = '_';
                return RECORDING_STORING_FOLDER + m_recordStamp + "_stem" + std::to_string(n++) + "_" + clean + ".wav";
            };
            if (m_mainMix && !m_mainMix->stem.start(stemPath(m_mainMix->name), fmt, m_sampleRate))
                std::cerr << "[Bridge] could not create the stem for '" << m_mainMix->name << "'\n";
            for (auto& g : m_groups)
                if (!g.mix->stem.start(stemPath(g.mix->name), fmt, m_sampleRate))
                    std::cerr << "[Bridge] could not create the stem for '" << g.mix->name << "'\n";
        }
    }
    m_recordWriterRunning.store(true, std::memory_order_relaxed);
    m_recordWriterThread = std::thread(&CoreSynthesisBridge::recordWriterLoop, this);

    m_recording.store(true, std::memory_order_release);
    std::cout << "[Bridge] recording started -> " << m_currentWavPath << std::endl;
    return true;
}

void CoreSynthesisBridge::stopRecording() {
    if (!m_recording.load()) return;
    m_recording.store(false); // render() stops pushing new samples immediately
    // A render() that read the flag just before this may still be pushing its
    // last block. render() holds engineMutex for the whole block, so taking it
    // once waits that block out: after this, nothing writes the rings again
    // until the next startRecording() has reset them.
    { std::lock_guard<std::mutex> engineLock(engineMutex); }

    // Tell the writer thread to finish, then wait for it: recordWriterLoop()
    // only exits once the ring is fully drained (see its comment), so this
    // join is exactly "flush whatever's still in flight before closing the
    // file" -- the tail of the take is never truncated.
    m_recordWriterRunning.store(false, std::memory_order_release);
    if (m_recordWriterThread.joinable()) m_recordWriterThread.join();
    if (m_takeStems) {
        // No block is inside a push any more (engineMutex was taken above).
        std::vector<lepp_rec::GroupMix*> mixes;
        {
            std::lock_guard<std::mutex> engineLock(engineMutex);
            if (m_mainMix) mixes.push_back(m_mainMix);
            for (auto& g : m_groups) mixes.push_back(g.mix);
        }
        for (auto* m : mixes) m->stem.stop();
        m_takeStems = false;
    }

    if (uint64_t dropped = m_recordDroppedSamples.load(std::memory_order_relaxed); dropped > 0) {
        std::cout << "[Bridge] recording: " << dropped << " sample(s) dropped "
                     "(writer thread fell behind the " << (kRecordRingCapacity / 2)
                  << "-frame ring -- should not happen under normal disk load)" << std::endl;
    }

    long long durationSec;
    {
        std::lock_guard<std::mutex> lock(m_recordMutex);
        // Length of what was actually written, not wall-clock time since start.
        durationSec = (long long)(m_recordFramesWritten.load(std::memory_order_relaxed) / (uint64_t)std::max(1, m_sampleRate));
        closeWavPart("_" + std::to_string(durationSec) + "s");
    }

    {
        std::lock_guard<std::mutex> noteLock(m_noteLogMutex);
        if (m_noteLogFile.is_open()) m_noteLogFile.close();
        std::string finalTxtPath = m_currentNoteLogPath;
        size_t pos = finalTxtPath.find("_TEMP.txt");
        if (pos != std::string::npos) {
            finalTxtPath.replace(pos, 9, "_" + std::to_string(durationSec) + "s.txt");
            std::rename(m_currentNoteLogPath.c_str(), finalTxtPath.c_str());
        }
    }
}









