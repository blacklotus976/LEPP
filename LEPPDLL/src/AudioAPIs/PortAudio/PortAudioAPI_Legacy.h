// src/PortAudioAPI_Legacy.h
#pragma once
#include "IAudioAPI.h"
#include <portaudio.h>
#include "ENGINES_PARAMS.h"
#include <mutex>
#include <atomic>
#include <string>
#include <vector>
#include <memory>
#include <array>
#include <optional>

// --- REQUIRED FOR OPTIMIZATION: USE UNORDERED_MAP ---
#include <unordered_map>
// --- END REQUIRED FOR OPTIMIZATION ---

#include "Config.h"  // Include your NoteInstance class (defines MAX_POLYPHONY)
const float COMPENSATING_GAIN = 1.75f;
const float MASTER_VOLUME_LEVEL = 1.0f;
const float FINAL_MIX_GAIN = COMPENSATING_GAIN * MASTER_VOLUME_LEVEL;

// --- Lock-Free Command Structure (The Message Payload) ---
#if USE_SYNTHESIS_ENGINE != 3
struct NoteCommand {
    std::string noteName; // Sequencer writes this (Producer)
    bool isNoteOn;
    std::optional<double> timeToNextNote;
    // CRITICAL: Sentinel flag. Read by Consumer, Written by Producer.
    std::atomic<bool> isPending { false }; 
};
#endif

class PortAudioAPI_Legacy : public IAudioAPI {
public:
    PortAudioAPI_Legacy();
    ~PortAudioAPI_Legacy() override;

    // Public functions remain UNCHANGED (API contract maintained)
    bool initialize(const SampleDataMap& samples, int sample_rate, const std::map<std::string, std::string>& params) override;
    // bool initialize(const SampleDataMap& samples, int sample_rate, int buffer_size, int device_id = -1) override;
    void noteOn(const std::string& note_name, std::optional<double> timeToNextNote) override;
    void noteOff(const std::string& note_name) override;
    void setPlaybackState(bool is_playing) override;

private:
    // --- SHARED MEMBERS (Always Required) ---
    PaStream* audioStream = nullptr;
    std::atomic<long long> m_globalSampleCounter{0};
    int currentSampleRate = 44100;
    std::atomic<bool> isPlaying{true}; // Controls mixer loop execution

    // ... getCurrentTimeMs helper ...
    float getCurrentTimeMs(long long samples) const {
        if (currentSampleRate == 0) return 0.0f;
        return (static_cast<float>(samples) / static_cast<float>(currentSampleRate)) * 1000.0f;
    }

    // ====================================================================
    // --- MODE-DEPENDENT MEMBERS ---
    // ====================================================================

#if USE_SYNTHESIS_ENGINE == 3
    // Mode 3: Uses a single, encapsulated VoiceManager object
    std::optional<NoteInstanceType> voiceManager; 

#elif USE_SYNTHESIS_ENGINE == 4
    // Mode 4: Pure Math Synthesis (Maximilian)
    maxiOsc maxiOscillators[MAX_POLYPHONY];
    maxiEnv maxiEnvelopes[MAX_POLYPHONY];
    
    double maxiFrequencies[MAX_POLYPHONY] = {0.0};
    bool maxiVoiceActive[MAX_POLYPHONY] = {false};
    
    // --- THE O(1) OPTIMIZATION MAP ---
    std::string maxiNoteNames[MAX_POLYPHONY]; // Tracks which note is in which slot
    std::unordered_map<std::string, double> maxiPitchMap; // Caches the frequencies
    std::unordered_map<std::string, int> maxiActiveNotes; 

    std::recursive_mutex maxiMutex;

    // Helper function
    double parseNoteToFrequency(const std::string& noteName);
#else
    // Modes 1 & 2: Individual Voice Pool Logic (Old System)

    using NoteInstance = NoteInstanceType;
    
    // --- Core Voice Pool and Reclaim ---
    std::array<NoteInstance, MAX_POLYPHONY> voicePool;
    std::array<std::atomic<int>, MAX_POLYPHONY> voiceStatusTracker; 
    
    // --- O(1) Voice Lookup & Sample Reference ---
    std::unordered_map<std::string, int> activeNoteToVoiceIndex;
    // Note: SampleDataMap must be aliased to SampleStorage in Config.h
    const SampleDataMap* preloadedSamplesRef = nullptr; 
    
    // --- O(1) Lock-Free Stack (Using std::array for consistency) ---
    std::array<std::atomic<int>, MAX_POLYPHONY> freeVoiceStack;
    std::atomic<int> freeVoiceStackPointer { MAX_POLYPHONY }; 
    
    // --- Mutex (Used briefly for command execution) ---
    std::recursive_mutex audioMutex;

    // --- Lock-Free Communication Channel (SPSC Queue) ---
    // NoteCommand struct MUST also be conditional (see header file above the class)
    static constexpr int COMMAND_QUEUE_SIZE = 16;
    std::array<NoteCommand, COMMAND_QUEUE_SIZE> commandQueue; 
    std::atomic<int> commandWriteIndex { 0 }; 
    std::atomic<int> commandReadIndex { 0 }; 
    
#endif
    
    // ====================================================================
    // --- MODE-DEPENDENT INTERNAL FUNCTIONS (Only for Modes 1/2) ---
    // ====================================================================

#if USE_SYNTHESIS_ENGINE != 3
    // These process the command queue payload under a brief lock in the audio thread.
    void processNoteOnInternal(const std::string& note_name, std::optional<double> timeToNextNote);
    void processNoteOffInternal(const std::string& note_name);
#endif

    // --- PortAudio Callback Functions (Always Required) ---
    static int paCallback(const void* input, void* output, unsigned long frameCount, 
                          const PaStreamCallbackTimeInfo* timeInfo, PaStreamCallbackFlags statusFlags, 
                          void* userData);
    
    // The fast consumer loop
    int audioCallback(float* outputBuffer, unsigned long frameCount);
};