// src/PortAudioAPI_Legacy.cpp
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h> // <--- MUST BE AT THE VERY TOP
#include "PortAudioAPI_Legacy.h"
#include <iostream>
#include <cstring>
#include <algorithm>
#include <cmath>
#include "portaudio.h"
#include <array>
#include <optional>
#include <atomic>
#include <unordered_map>
#include <iomanip> // <-- ADD THIS LINE
// Include the Intrinsics header for AVX, but only if not in Mode 3
#if USE_SYNTHESIS_ENGINE != 3
#include <immintrin.h>
#endif


// =========================================================================
// === LIFECYCLE AND INITIALIZATION (O(1) ACQUIRE SETUP)
// =========================================================================

PortAudioAPI_Legacy::PortAudioAPI_Legacy() {
    // voiceStatusTracker is implicitly default-initialized to 0 (Free)
}

PortAudioAPI_Legacy::~PortAudioAPI_Legacy() {
    if (audioStream) {
        Pa_StopStream(audioStream);
        Pa_CloseStream(audioStream);
    }
    Pa_Terminate();
}

bool PortAudioAPI_Legacy::initialize(const SampleDataMap& samples, int sample_rate, const std::map<std::string, std::string>& params) {
    if (Pa_Initialize() != paNoError) {
        std::cerr << "PortAudio Error: Failed to initialize PortAudio." << std::endl;
        return false;
    }
    int buffer_size = params.count("buffer_size") ? std::stoi(params.at("buffer_size")) : 512;
    int device_id = params.count("device_id") ? std::stoi(params.at("device_id")) : -1;
    // --- MODE-SPECIFIC VOICE ENGINE INITIALIZATION ---
#if USE_SYNTHESIS_ENGINE == 3
    // 1. Cast the SampleStorage reference to the expected type (std::vector<NoteInstanceConfig>)
    const std::vector<NoteInstanceConfig>* configs_ptr =
        static_cast<const std::vector<NoteInstanceConfig>*>(&samples);

    if (configs_ptr->empty()) {
        std::cerr << "CRITICAL ERROR: Mode 3 VoiceManager initialized with ZERO NoteInstanceConfig." << std::endl;
        Pa_Terminate();
        return false;
    }

    // ---------------------------------------------------------------------
    // ** THE FIX IS HERE: CONVERT VECTOR TO MAP **
    // ---------------------------------------------------------------------
    std::unordered_map<std::string, NoteInstanceConfig> configMap;
    
    // Loop through the vector and populate the map.
    // Assuming 'config.note_name' is the field used as the unique string key.
    // **NOTE: Ensure you use the correct field name from NoteInstanceConfig for the map key.**
    for (const auto& config : *configs_ptr) {
        configMap[config.note_name] = config; 
    }
    // ---------------------------------------------------------------------

    // 2. Construct the VoiceManager object inside the optional container
    try {
        // Pass the correctly typed map (configMap) to the constructor
        voiceManager.emplace(configMap); 
    } catch (const std::exception& e) {
        std::cerr << "CRITICAL ERROR: Failed to construct VoiceManager (Mode 3): " << e.what() << std::endl;
        Pa_Terminate();
        return false;
    }
#elif USE_SYNTHESIS_ENGINE == 4
    // 1. We completely ignore the 'samples' parameter!
    maxiSettings::setup(sample_rate, 2, buffer_size);

    // 2. Initialize all ADSR envelopes with your config values
    for (int i = 0; i < MAX_POLYPHONY; ++i) {
        // Maximilian takes milliseconds (sec * 1000)
        maxiEnvelopes[i].setAttack(TUNING_ADSR_ATTACK_TIME_SEC * 1000.0);
        maxiEnvelopes[i].setDecay(TUNING_ADSR_DECAY_TIME_SEC * 1000.0);
        maxiEnvelopes[i].setSustain(TUNING_ADSR_SUSTAIN_LEVEL);
        maxiEnvelopes[i].setRelease(TUNING_ADSR_RELEASE_TIME_SEC * 1000.0);
    }
#else
    // Modes 1 & 2 Initialization
    this->preloadedSamplesRef = &samples; 

    if (this->preloadedSamplesRef->empty()) {
#if USE_SYNTHESIS_ENGINE == 1
        std::cerr << "CRITICAL ERROR: PortAudioAPI_Legacy initialized with ZERO Spectral Models. Check analysis/loading." << std::endl;
#else
        std::cerr << "CRITICAL ERROR: PortAudioAPI_Legacy initialized with ZERO samples. Check paths and loading." << std::endl;
#endif
        Pa_Terminate();
        return false;
    }

    // 1. Initialize the atomic voice status tracker (for lock-free mixing)
    for (int i = 0; i < MAX_POLYPHONY; ++i) {
        voiceStatusTracker[i].store(0); // 0 marks the voice as FREE
    }

    // 2. Initialize the Atomic Free Voice Stack (O(1) Acquire/Release)
    for (int i = 0; i < MAX_POLYPHONY; ++i) {
        freeVoiceStack[i].store(i); // Fill the stack data structure with indices 0, 1, ...
    }
    // Set the pointer to the top of the stack (which is MAX_POLYPHONY)
    freeVoiceStackPointer.store(MAX_POLYPHONY); 
#endif
    
    currentSampleRate = sample_rate;

    // --- PortAudio Device/Stream Setup (UNCHANGED) ---
    PaDeviceIndex defaultOutput = Pa_GetDefaultOutputDevice();
    if (defaultOutput == paNoDevice) {
        std::cerr << "PortAudio ERROR: No default output device found!" << std::endl;
        Pa_Terminate();
        return false;
    }

    const PaDeviceInfo* deviceInfo = Pa_GetDeviceInfo(defaultOutput);
    std::cout << "DEBUG: PortAudio selected device: " << deviceInfo->name 
              << " (Channels: " << deviceInfo->maxOutputChannels << ")" << std::endl;

    PaStreamParameters outputParameters;
    outputParameters.device = defaultOutput;
    outputParameters.channelCount = 2; 
    outputParameters.sampleFormat = paFloat32;
    outputParameters.suggestedLatency = deviceInfo->defaultLowOutputLatency;
    outputParameters.hostApiSpecificStreamInfo = nullptr;

    PaError err = Pa_OpenStream(
        &audioStream, nullptr, &outputParameters, sample_rate, buffer_size, 
        0,//paAllowConversion, //0,
        PortAudioAPI_Legacy::paCallback, this
    );

    if (err != paNoError) {
        std::cerr << "PortAudio Error: " << Pa_GetErrorText(err) << std::endl;
        Pa_Terminate();
        return false;
    }

    // ====================================================================
    // === NEW DEBUG LINE: CHECK ACTUAL STREAM RATE ===
    // ====================================================================
    if (audioStream) {
        double actual_rate = Pa_GetStreamInfo(audioStream)->sampleRate;
        if (std::abs(actual_rate - currentSampleRate) > 0.1) {
            std::cerr << "\n!! CRITICAL WARNING: Driver Overrode Requested Sample Rate !!" << std::endl;
            std::cerr << "Requested Rate: " << currentSampleRate << " Hz" << std::endl;
            std::cerr << "Actual Stream Rate: " << actual_rate << " Hz" << std::endl;
            std::cerr << "This will cause PITCH DISTORTION (radio sound) if you did not resample your WAVs." << std::endl;
        } else {
            std::cout << "\nDEBUG: Stream successfully opened at " 
                      << std::fixed << std::setprecision(0) << actual_rate 
                      << " Hz (MATCHES REQUESTED RATE)." << std::endl;
        }
    }
    // ====================================================================

    // Set Priority (UNCHANGED)
    if (audioStream) {
        if (!SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS)) {
            std::cerr << "WARNING: Failed to set process priority to HIGH_PRIORITY_CLASS." << std::endl;
        } else {
            std::cout << "DEBUG: Process priority set to HIGH_PRIORITY_CLASS for stability." << std::endl;
        }
    }

    if (Pa_StartStream(audioStream) != paNoError) {
        std::cerr << "Failed to start stream." << std::endl;
        return false;
    }

    return true;
}

// =========================================================================
// === ASYNCHRONOUS LOGIC: SEQUENCER THREAD (LOCK-FREE PRODUCER - CONDITIONAL)
// =========================================================================

void PortAudioAPI_Legacy::noteOn(const std::string& note_name, std::optional<double> timeToNextNote) { 
#if USE_SYNTHESIS_ENGINE == 3
    try {
        if (voiceManager) {
            voiceManager->noteOn(note_name, timeToNextNote);
        }
    } catch (const std::exception& e) {
        std::cerr << "[NOTEON_CRASH_CATCH] FATAL EXCEPTION on noteOn '" << note_name << "': " << e.what() << std::endl;
    } catch (...) {
        std::cerr << "[NOTEON_CRASH_CATCH] UNKNOWN FATAL EXCEPTION on noteOn '" << note_name << "'." << std::endl;
    }
#elif USE_SYNTHESIS_ENGINE == 4
    std::lock_guard<std::recursive_mutex> lock(maxiMutex);
    
    // 1. If note is already playing, retrigger it (O(1) check)
    if (maxiActiveNotes.count(note_name)) {
        int idx = maxiActiveNotes[note_name];
        maxiEnvelopes[idx].trigger = 1; 
        return;
    }

    // Fast O(1) dictionary lookup for frequency
    double freq = 440.0;
    auto it = maxiPitchMap.find(note_name);
    if (it != maxiPitchMap.end()) {
        freq = it->second;
    } else {
        freq = parseNoteToFrequency(note_name); 
    }
    
    int voiceToUse = -1;

    // 2. Find a completely free voice
    for (int i = 0; i < MAX_POLYPHONY; ++i) {
        if (!maxiVoiceActive[i]) {
            voiceToUse = i;
            break;
        }
    }

    // 3. VOICE STEALING (The Fix for Unravel!)
    if (voiceToUse == -1) {
        // We hit the Polyphony Wall! Find a voice that is fading out (Release phase)
        for (int i = 0; i < MAX_POLYPHONY; ++i) {
            if (maxiEnvelopes[i].trigger == 0) { // trigger == 0 means it's fading out
                voiceToUse = i;
                break;
            }
        }
        
        // If ALL 64 notes are held down at max volume (Extreme!), steal slot 0
        if (voiceToUse == -1) {
            voiceToUse = 0; 
        }

        // CRITICAL: We are stealing this slot, so remove the old note from the hash map!
        std::string stolenNote = maxiNoteNames[voiceToUse];
        maxiActiveNotes.erase(stolenNote);
    }

    // 4. Fire the new note in the secured slot
    maxiVoiceActive[voiceToUse] = true;
    maxiFrequencies[voiceToUse] = freq;
    maxiNoteNames[voiceToUse] = note_name;
    maxiActiveNotes[note_name] = voiceToUse; 
    maxiEnvelopes[voiceToUse].trigger = 1;
#else // Modes 1 & 2: Use the Lock-Free Queue
    int index = commandWriteIndex.fetch_add(1, std::memory_order_relaxed) % COMMAND_QUEUE_SIZE;
    NoteCommand& command = commandQueue[index];
    
    if (command.isPending.load(std::memory_order_acquire)) { return; }
    
    command.noteName = note_name; 
    command.isNoteOn = true;
    command.timeToNextNote = timeToNextNote;
    command.isPending.store(true, std::memory_order_release);
#endif
}

void PortAudioAPI_Legacy::noteOff(const std::string& note_name) {
#if USE_SYNTHESIS_ENGINE == 3
    if (voiceManager) {
        voiceManager->noteOff(note_name);
    }
#elif USE_SYNTHESIS_ENGINE == 4
    std::lock_guard<std::recursive_mutex> lock(maxiMutex);
    
    // O(1) HASH TABLE LOOKUP (No For-Loops!)
    auto it = maxiActiveNotes.find(note_name);
    if (it != maxiActiveNotes.end()) {
        int voiceIndex = it->second;
        
        // Tell Maximilian to start the release fade
        maxiEnvelopes[voiceIndex].trigger = 0;
        
        // Remove from active tracking map
        maxiActiveNotes.erase(it);
        
        // Note: we leave maxiVoiceActive[voiceIndex] = true 
        // so the audioCallback continues to render the Release tail!
        // We will need a cleanup function in audioCallback to set it to false when the envelope finishes.
    }
#else // Modes 1 & 2: Use the Lock-Free Queue
    int index = commandWriteIndex.fetch_add(1, std::memory_order_relaxed) % COMMAND_QUEUE_SIZE;
    NoteCommand& command = commandQueue[index];
    
    if (command.isPending.load(std::memory_order_acquire)) { return; }
    
    command.noteName = note_name;
    command.isNoteOn = false; 
    command.timeToNextNote = std::nullopt; 
    command.isPending.store(true, std::memory_order_release);
#endif
}

// =========================================================================
// === VOICE MANAGEMENT HELPERS (MODE 1/2 ONLY)
// =========================================================================

#if USE_SYNTHESIS_ENGINE != 3 && USE_SYNTHESIS_ENGINE != 4

// --- OPTIMIZED: processNoteOnInternal (O(1) Acquire) ---
void PortAudioAPI_Legacy::processNoteOnInternal(const std::string& note_name, std::optional<double> timeToNextNote) { 
    if (!preloadedSamplesRef || !preloadedSamplesRef->count(note_name)) return;
    const auto& sample_data = preloadedSamplesRef->at(note_name);

    int voiceIndex = -1;

    // 1. O(1) Check for Retrigger using the map (FASTEST path)
    auto it = activeNoteToVoiceIndex.find(note_name);
    if (it != activeNoteToVoiceIndex.end()) {
        voiceIndex = it->second;
        NoteInstance& targetVoice = voicePool[voiceIndex];
        
        targetVoice.setSampleData(sample_data); 
        targetVoice.setNoteName(note_name);
        targetVoice.reset(timeToNextNote); // Re-trigger
        return;
    }
    
    // 2. O(1) New Note Acquisition: Pop the next free voice index from the atomic stack
    
    // Atomically decrement the pointer (Pushes the stack pointer down)
    int pointer = freeVoiceStackPointer.fetch_sub(1, std::memory_order_acquire);
    
    if (pointer > 0) {
        // Pointer is valid, load the index from the stack slot
        voiceIndex = freeVoiceStack[pointer - 1].load(std::memory_order_relaxed);
    } else {
        // Stack was empty (polyphony limit reached). Restore the pointer.
        freeVoiceStackPointer.fetch_add(1, std::memory_order_release);
        return; 
    }

    // 3. Activate the Found Voice
    NoteInstance& targetVoice = voicePool[voiceIndex];
    targetVoice.setSampleData(sample_data); 
    targetVoice.setNoteName(note_name); 
    targetVoice.reset(timeToNextNote); 
    
    // 4. Update both trackers (under audioMutex lock)
    voiceStatusTracker[voiceIndex].store(1); // 1 = Active
    activeNoteToVoiceIndex[note_name] = voiceIndex; // Map note name to voice index
}

// --- OPTIMIZED: processNoteOffInternal (O(1) Release) ---
void PortAudioAPI_Legacy::processNoteOffInternal(const std::string& note_name) {
    auto it = activeNoteToVoiceIndex.find(note_name);
    if (it != activeNoteToVoiceIndex.end()) {
        int voiceIndex = it->second;
        
        voicePool[voiceIndex].noteOff(); // Triggers the smooth fade-out (Release state)
        
        // Remove from the map (Note Off received), but keep the voice running for Release fade.
        activeNoteToVoiceIndex.erase(it);
        voiceStatusTracker[voiceIndex].store(2); // 2 = Releasing (for lock-free cleanup)
    }
}

#endif // USE_SYNTHESIS_ENGINE != 3


#if USE_SYNTHESIS_ENGINE == 4
double PortAudioAPI_Legacy::parseNoteToFrequency(const std::string& noteName) {
    std::string name = noteName;
    
    // 1. Strip the "note_" prefix if it exists
    if (name.rfind("note_", 0) == 0) {
        name = name.substr(5); 
    }
    if (name.empty()) return 440.0;

    // 2. Identify the base pitch (C, D, E...)
    char pitch = std::toupper(name[0]);
    int pitchClass = 0;
    switch (pitch) {
        case 'C': pitchClass = 0; break;
        case 'D': pitchClass = 2; break;
        case 'E': pitchClass = 4; break;
        case 'F': pitchClass = 5; break;
        case 'G': pitchClass = 7; break;
        case 'A': pitchClass = 9; break;
        case 'B': pitchClass = 11; break;
        default: return 440.0; // Fallback
    }

    // 3. Check for accidentals (#, s, b)
    int cursor = 1;
    if (name.length() > 1) {
        if (name[cursor] == '#' || name[cursor] == 's' || name[cursor] == 'S') {
            pitchClass += 1;
            cursor++;
        } else if (name[cursor] == 'b' || name[cursor] == 'B') {
            pitchClass -= 1;
            cursor++;
        }
    }

    // 4. Extract the octave
    int octave = 4; // Default to 4th octave
    if (cursor < name.length()) {
        try {
            octave = std::stoi(name.substr(cursor));
        } catch (...) {
            // If string to integer fails, stick with octave 4
        }
    }

    // 5. Calculate MIDI Note (Middle C / C4 is MIDI 60)
    int midiNote = (octave + 1) * 12 + pitchClass;

    // 6. Convert MIDI to Frequency (Standard A440 tuning)
    return 440.0 * std::pow(2.0, (midiNote - 69.0) / 12.0);
}
#endif



void PortAudioAPI_Legacy::setPlaybackState(bool is_playing) {
    isPlaying.store(is_playing);
}

// --- PortAudio Callback Wrapper (UNCHANGED) ---
int PortAudioAPI_Legacy::paCallback(const void* input, void* output, unsigned long frameCount, 
                             const PaStreamCallbackTimeInfo* timeInfo, PaStreamCallbackFlags statusFlags, 
                             void* userData) 
{
    // return static_cast<PortAudioAPI_Legacy*>(userData)->audioCallback(static_cast<float*>(output), frameCount);
    try {
        return static_cast<PortAudioAPI_Legacy*>(userData)->audioCallback(static_cast<float*>(output), frameCount);
    } catch (const std::exception& e) {
        std::cerr << "[FINAL_NET_CATCH] Exception in paCallback wrapper: " << e.what() << std::endl;
        return paAbort;
    } catch (...) {
        std::cerr << "[FINAL_NET_CATCH] Unknown exception in paCallback wrapper." << std::endl;
        return paAbort;
    }
}

// =========================================================================
// === HIGH-SPEED MIXER LOGIC: AUDIO THREAD (ULTRA-FAST CONSUMER)
// =========================================================================

int PortAudioAPI_Legacy::audioCallback(float* outputBuffer, unsigned long frameCount) 
{
    if (!isPlaying.load()) {
        std::memset(outputBuffer, 0, frameCount * 2 * sizeof(float));
        m_globalSampleCounter += frameCount;
        return paContinue;
    }
    
#if USE_SYNTHESIS_ENGINE != 3 && USE_SYNTHESIS_ENGINE != 4
    // --- STEP 1: CONSUME PENDING NOTE COMMANDS (Protected by Brief Lock) ---
    // This is ONLY needed for Modes 1 and 2, where the API uses the SPSC queue
    int currentWrite = commandWriteIndex.load(std::memory_order_relaxed);
    int currentRead = commandReadIndex.load(std::memory_order_relaxed);
    
    while (currentRead != currentWrite) {
        int index = currentRead % COMMAND_QUEUE_SIZE;
        NoteCommand& command = commandQueue[index];
        
        if (command.isPending.load(std::memory_order_acquire)) { 
            std::lock_guard<std::recursive_mutex> lock(audioMutex); 
            
            if (command.isNoteOn) {
                processNoteOnInternal(command.noteName, command.timeToNextNote);
            } else {
                processNoteOffInternal(command.noteName);
            }

            command.isPending.store(false, std::memory_order_release);
        }
        currentRead++; 
    }
    commandReadIndex.store(currentWrite, std::memory_order_release); 
#endif
    
    // =======================================================================
    // --- STEP 2: MIXER LOGIC AND VOICE CLEANUP (CONDITIONAL) ---
    // =======================================================================
#if USE_SYNTHESIS_ENGINE == 3
    try {
        if (voiceManager) {
            // Mode 3: Hand off rendering to the single VoiceManager object
            voiceManager->renderBuffer(outputBuffer, frameCount, m_globalSampleCounter.load());
        }   
    } catch (const std::exception& e) {
        std::cerr << "[RENDER_CRASH_CATCH] FATAL EXCEPTION in audio thread: " << e.what() << std::endl;
        // Force silence in the output buffer for safety
        std::memset(outputBuffer, 0, frameCount * 2 * sizeof(float));
        return paAbort; // Tell PortAudio to stop the stream
    } catch (...) {
        std::cerr << "[RENDER_CRASH_CATCH] UNKNOWN FATAL EXCEPTION in audio thread." << std::endl;
        // Force silence in the output buffer for safety
        std::memset(outputBuffer, 0, frameCount * 2 * sizeof(float));
        return paAbort; // Tell PortAudio to stop the stream
    }

    m_globalSampleCounter.fetch_add(frameCount); 
    return paContinue;

#elif USE_SYNTHESIS_ENGINE == 4
    std::lock_guard<std::recursive_mutex> lock(maxiMutex);
    
    for (unsigned long i = 0; i < frameCount; ++i) {
        double currentSampleMix = 0.0;

        for (int v = 0; v < MAX_POLYPHONY; ++v) {
            // Maximilian generates the wave and multiplies by the ADSR
            double wave = maxiOscillators[v].saw(maxiFrequencies[v]);
            double adsrVolume = maxiEnvelopes[v].adsr(1.0, maxiEnvelopes[v].trigger);
            // THE FIX: Raise threshold to 0.005. Once it drops below this, KILL IT.
            if (maxiEnvelopes[v].trigger == 0 && adsrVolume < 0.005) {
                maxiVoiceActive[v] = false; 
                adsrVolume = 0.0; // Force absolute digital silence
            }
            currentSampleMix += wave * adsrVolume;
        }

        // Apply master mix gain to prevent blowing out speakers
        float final_sample = currentSampleMix * 0.15f; 
        final_sample = std::clamp(final_sample, -1.0f, 1.0f);

        unsigned long output_index = i * 2; 
        outputBuffer[output_index] = final_sample;
        outputBuffer[output_index + 1] = final_sample;
    }
    
    m_globalSampleCounter.fetch_add(frameCount); 
    return paContinue;


#else // Modes 1 & 2: Legacy Mixer with Voice Pool and AVX
    long long current_global_count = m_globalSampleCounter.load();
    
    // FRAME_COUNT_SIMD must be a multiple of 8 for AVX
    const unsigned long FRAME_COUNT_SIMD = frameCount & ~0x7; // Process 8 at a time (0x7 is 7, mask is 111)
    
    // --- AVX Constants ---
    const __m256 PIVOT_ZERO = _mm256_setzero_ps();
    const __m256 PIVOT_ONE = _mm256_set1_ps(1.0f);
    const __m256 PIVOT_FINAL_GAIN = _mm256_set1_ps(FINAL_MIX_GAIN);
    const __m256 PIVOT_NEG_ONE = _mm256_set1_ps(-1.0f);

    // 2a. AVX Time-Domain Loop (Processes 8 output samples at once)
    for (unsigned long i = 0; i < FRAME_COUNT_SIMD; i += 8) {
        
        // This vector holds the sum of all voices for 8 time steps (i to i+7).
        __m256 mix_vector = PIVOT_ZERO;
        
        // 1. Generate 8 mixed samples from the Voice Pool
        for (int j = 0; j < MAX_POLYPHONY; ++j) {
            NoteInstance& note = voicePool[j];

            if (voiceStatusTracker[j].load(std::memory_order_relaxed) != 0) {
                // Get 8 samples from the note, one for each time step.
                // NOTE: This is the critical part where we make 8 sequential calls 
                // to the AVX-optimized NoteInstance::getNextSample().
                float samples[8] = {
                    note.getNextSample(current_global_count + i + 0),
                    note.getNextSample(current_global_count + i + 1),
                    note.getNextSample(current_global_count + i + 2),
                    note.getNextSample(current_global_count + i + 3),
                    note.getNextSample(current_global_count + i + 4),
                    note.getNextSample(current_global_count + i + 5),
                    note.getNextSample(current_global_count + i + 6),
                    note.getNextSample(current_global_count + i + 7)
                };
                
                // Load and accumulate the samples
                __m256 current_sample_vector = _mm256_loadu_ps(samples);
                mix_vector = _mm256_add_ps(mix_vector, current_sample_vector);
                
                // --- O(1) LOCK-FREE Voice Reclaim (Executed for the last sample in the batch) ---
                if (voiceStatusTracker[j].load(std::memory_order_acquire) == 2 && !note.isActive()) {
                    int expected = 2;
                    if (voiceStatusTracker[j].compare_exchange_strong(expected, 0, std::memory_order_acq_rel)) {
                        int pointer = freeVoiceStackPointer.load(std::memory_order_relaxed);
                        if (pointer < MAX_POLYPHONY) {
                            freeVoiceStack[pointer].store(j, std::memory_order_relaxed);
                            freeVoiceStackPointer.fetch_add(1, std::memory_order_release);
                        }
                    }
                }
            }
        }
        
        // 2. Volume Gain and Clamping (AVX operations)
        __m256 final_sample_vector = mix_vector;
        
        // Final Gain: final_sample_vector *= FINAL_MIX_GAIN
        final_sample_vector = _mm256_mul_ps(final_sample_vector, PIVOT_FINAL_GAIN);
        
        // Clamping to [-1.0, 1.0]: SIMD max and min
        final_sample_vector = _mm256_min_ps(final_sample_vector, PIVOT_ONE);
        final_sample_vector = _mm256_max_ps(final_sample_vector, PIVOT_NEG_ONE);

        // 3. Stereo Write (Interleaving Left/Right for 8 frames, 16 total floats)
        // Store the 8 final samples into an aligned temporary buffer
        // Note: ALIGN_16 is not defined here, assuming float temp_output[8] is sufficient or alignment is handled elsewhere.
        float temp_output[8]; 
        _mm256_storeu_ps(temp_output, final_sample_vector);
        
        // Write interleaved stereo data for 8 frames (L/R pairs)
        unsigned long output_index = (i * 2);

        // This unrolled loop writes 8 stereo frames (16 floats)
        for (int k = 0; k < 8; ++k) {
            outputBuffer[output_index + (k * 2)] = temp_output[k];      // Left
            outputBuffer[output_index + (k * 2) + 1] = temp_output[k];  // Right
        }
    }
    
    // 2b. Cleanup Loop (Process remaining samples if frameCount wasn't a multiple of 8)
    for (unsigned long i = FRAME_COUNT_SIMD; i < frameCount; ++i) {
        float mix = 0.0f;
        long long sample_index_in_time = current_global_count + i;
        
        for (int j = 0; j < MAX_POLYPHONY; ++j) {
            NoteInstance& note = voicePool[j];

            if (voiceStatusTracker[j].load(std::memory_order_relaxed) != 0) { 
                
                mix += note.getNextSample(sample_index_in_time);
                
                // O(1) LOCK-FREE Voice Reclaim (Standard Check)
                if (voiceStatusTracker[j].load(std::memory_order_acquire) == 2 && !note.isActive()) {
                    int expected = 2;
                    if (voiceStatusTracker[j].compare_exchange_strong(expected, 0, std::memory_order_acq_rel)) {
                        int pointer = freeVoiceStackPointer.load(std::memory_order_relaxed);
                        if (pointer < MAX_POLYPHONY) {
                            freeVoiceStack[pointer].store(j, std::memory_order_relaxed);
                            freeVoiceStackPointer.fetch_add(1, std::memory_order_release);
                        }
                    }
                }
            }
        }
        
        float final_sample = mix * FINAL_MIX_GAIN;
        final_sample = std::clamp(final_sample, -1.0f, 1.0f);
        
        unsigned long output_index = i * 2; 
        outputBuffer[output_index] = final_sample;
        outputBuffer[output_index + 1] = final_sample;
    }

    m_globalSampleCounter += frameCount;
#endif // USE_SYNTHESIS_ENGINE == 3 / else

    return paContinue;
}

