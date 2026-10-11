#ifndef AUDIOENGINE_VOICEMANAGER_LEGACY_H
#define AUDIOENGINE_VOICEMANAGER_LEGACY_H

#include <atomic>
#include <mutex>
#include <cmath>
#include <algorithm>
#include <iostream> 
#include <optional> 
#include <array> 
#include <string> 
#include <unordered_map>
#include <vector> 
#include <cstring> 
#include "Config.h"
#include "NoteInstanceConfig.h" 
#include "ENGINES_PARAMS.h" 
#include <immintrin.h> 


#include "IMusicEngine.h"
#include <filesystem>
#include "dr_wav.h"



// --- SETTINGS ---// --- SETTINGS ---

#define LPF_SMOOTHING_TIME_MS 20.0f // 20ms is the "Goldilocks" value

// --- THE CALCULATION (Inside your setup or where SAMPLE_RATE is defined) ---
// This ensures that whether you are at 44.1k or 96k, the glide takes exactly 20ms.
const float samplesToGlide = (LPF_SMOOTHING_TIME_MS / 1000.0f) * SAMPLE_RATE;

const float LPF_GLIDE_RESPONSIVENESS = 1.0f / samplesToGlide;
const float LPF_GLIDE_FRICTION = 1.0f - LPF_GLIDE_RESPONSIVENESS;

#define USE_AMP_INTERPOLATION 1

#define LPF_INTGERPOLATION_STEP 0.0005f// Step size for dynamic LPF alpha interpolation
#define USE_INTERPOLATION 1
#define LOW_PASS_FILTER_CONST 0.95f // Percentage of new info in low-pass filter
#define DYNAMIC_OR_STATIC_LPF 1
// LPF Alpha settings (0.0 to 1.0)
// Lower = More filtering (cleaner), Higher = More high frequencies (sparkle)
const float LPF_ALPHAS[] = {
    0.01f,  // OFF
    0.85f,  // ATTACK (Higher alpha = more "air" and "sparkle")
    0.50f,  // DECAY
    0.45f,  // SUSTAIN
    0.15f,  // RELEASE (Still kills hiss, but sounds more natural)
    0.05f   // RETRIGGER_FADE (Keep this low to prevent pops)
};
#define MAX_RETRIGGERS_PER_NOTE 4 // Allows 1 active + 3 tailing off
#define USE_STEREO_OUTPUT 0 // Set to 0 for Mono behavior
#define UPDATE_ADSR_EVERY_BUFFER_OR_EVERY_SAMPLE 1 // Set to 1 to update every sample (more accurate, more CPU). 0 = once per buffer.
#define USE_DYNAMIC_GAIN 1 //NOT SURE IF IT SBETTER AT 0 OR NO 1

// --- DEBUG FLAGS ---
#define VM_ENABLE_DEBUG 0
#define VM_DISABLE_CLEANUP_DEBUG 0 

// --- CRITICAL CONSTANT FOR STRING SAFETY ---
#define NOTE_NAME_MAX_LEN 16

// --- RETAINED CONSTANTS ---
// Note: SAMPLE_RATE is assumed to be defined in ENGINES_PARAMS.h
const float A_SAMPLES = (float)TUNING_ADSR_ATTACK_TIME_SEC * SAMPLE_RATE;
const float D_SAMPLES = (float)TUNING_ADSR_DECAY_TIME_SEC * SAMPLE_RATE;
const float S_LEVEL = TUNING_ADSR_SUSTAIN_LEVEL;
const float R_SAMPLES = (float)TUNING_ADSR_RELEASE_TIME_SEC * SAMPLE_RATE;

// Corrected: R_INV_SAMPLES was incorrectly defined in your original code.
const float A_INV_SAMPLES = 1.0f / A_SAMPLES;
const float D_INV_SAMPLES = 1.0f / D_SAMPLES;
const float R_INV_SAMPLES = 1.0f / R_SAMPLES;

const float FAST_R_SAMPLES = R_SAMPLES / 5.0f; // Faster release for retriggered notes
const float FAST_R_INV = 1.0f / FAST_R_SAMPLES;

// --- RETAINED ENUM (Matching Note.h) ---
enum ADSRState { 
    STATE_OFF = 0, 
    STATE_ATTACK = 1, 
    STATE_DECAY = 2, 
    STATE_SUSTAIN = 3, 
    STATE_RELEASE = 4,
    STATE_RETRIGGER_FADE = 5  // <--- The "Choke" state
};

class VoiceManagerLegacy : public IMusicEngine {
public:

    struct NoteVoiceStack {
        int voices[MAX_RETRIGGERS_PER_NOTE];
        int count = 0;

        void push(int voiceIdx) {
            if (count < MAX_RETRIGGERS_PER_NOTE) {
                voices[count++] = voiceIdx;
            } else {
                // If full, drop the oldest (FIFO)
                for(int i = 0; i < MAX_RETRIGGERS_PER_NOTE - 1; ++i) voices[i] = voices[i+1];
                voices[MAX_RETRIGGERS_PER_NOTE - 1] = voiceIdx;
            }
        }

        void remove(int voiceIdx) {
            for (int i = 0; i < count; ++i) {
                if (voices[i] == voiceIdx) {
                    for (int j = i; j < count - 1; ++j) voices[j] = voices[j+1];
                    count--;
                    break;
                }
            }
        }

        int getLatest() const { return count > 0 ? voices[count - 1] : -1; }
    };


	// ... (Constructor and Destructor remain the same) ...
// 	VoiceManager(const std::unordered_map<std::string, NoteInstanceConfig>& configs) 
// 		: voiceConfigs(configs) {
        
        
//         int id = 0;
//         for (auto const& [name, config] : configs) {
//             nameToIdMap[name] = id++;
//         }
// 		for (int i = 0; i < MAX_POLYPHONY; ++i) {
// 			voiceStatus[i].store(0); // Inactive
// 			envelopeState[i].store(STATE_OFF);
// 			releaseStartAmp[i] = 0.0f;
// 			voiceNoteNames[i][0] = '\0'; // Initialize C-string to empty
// #if USE_DYNAMIC_GAIN == 1
//             gainTable[i] = (i == 0) ? 0.0f : 0.25f / std::sqrt((float)i);
// #endif
// 		}
// 	}
// 	~VoiceManager() = default;

VoiceManagerLegacy() {
        for (int i = 0; i < MAX_POLYPHONY; ++i) {
            voiceStatus[i].store(0); 
            envelopeState[i].store(STATE_OFF);
            releaseStartAmp[i] = 0.0f;
            voiceNoteNames[i][0] = '\0'; 
#if USE_DYNAMIC_GAIN == 1
            gainTable[i] = (i == 0) ? 0.0f : 0.25f / std::sqrt((float)i);
#endif
        }
    }

    ~VoiceManagerLegacy() override { shutdown(); }

    bool init(const std::string& samples_folder, const std::map<std::string, std::string>& params) override {
        return loadSamples(samples_folder);
    }

    void shutdown() override {
        rawWavData.clear();
        voiceConfigs.clear();
        nameToIdMap.clear();
    }

    bool loadSamples(const std::string& folder_path) {
        namespace fs = std::filesystem;
        rawWavData.clear();
        voiceConfigs.clear();
        nameToIdMap.clear();

        if (!fs::exists(folder_path) || !fs::is_directory(folder_path)) {
            std::cerr << "[VoiceManagerLegacy] Error: Samples folder not found: " << folder_path << std::endl;
            return false;
        }

        std::cout << "--- VoiceManagerLegacy: Loading Raw WAVs directly ---\n";
        int id = 0;
        for (const auto& entry : fs::directory_iterator(folder_path)) {
            if (entry.is_regular_file() && entry.path().extension() == ".wav") {
                const std::string note_name = entry.path().stem().string(); 
                const std::string file_path = entry.path().string();

                drwav wav;
                if (!drwav_init_file(&wav, file_path.c_str(), NULL)) continue;

                unsigned int channels = wav.channels;
                unsigned int sampleRate = wav.sampleRate;
                drwav_uint64 totalPCMFrameCount = wav.totalPCMFrameCount;
                
                std::vector<float> floatData(totalPCMFrameCount * channels);
                drwav_read_pcm_frames_f32(&wav, totalPCMFrameCount * channels, floatData.data());
                drwav_uninit(&wav);

                if (sampleRate != SAMPLE_RATE) {
                    double ratio = (double)sampleRate / (double)SAMPLE_RATE;
                    size_t newFrameCount = (size_t)(totalPCMFrameCount / ratio);
                    std::vector<float> resampled(newFrameCount * channels);

                    for (size_t i = 0; i < newFrameCount; ++i) {
                        double srcFrame = i * ratio;
                        size_t low = (size_t)srcFrame;
                        size_t high = std::min(low + 1, (size_t)totalPCMFrameCount - 1);
                        float weight = (float)(srcFrame - low);
                        for (unsigned int ch = 0; ch < channels; ++ch) {
                            float v1 = floatData[low * channels + ch];
                            float v2 = floatData[high * channels + ch];
                            resampled[i * channels + ch] = v1 + weight * (v2 - v1);
                        }
                    }
                    floatData = std::move(resampled);
                    totalPCMFrameCount = newFrameCount;
                }

                std::vector<float> monoData;
                if (channels > 1) {
                    monoData.resize(totalPCMFrameCount);
                    for (drwav_uint64 i = 0; i < totalPCMFrameCount; ++i) {
                        monoData[i] = (floatData[i * channels] + floatData[i * channels + 1]) / 2.0f;
                    }
                } else {
                    monoData = std::move(floatData); 
                }

                // NaN Check
                bool file_has_nan = false;
                for (size_t i = 0; i < monoData.size(); ++i) {
                    if (std::isnan(monoData[i]) || std::isinf(monoData[i])) { file_has_nan = true; break; }
                }
                if (file_has_nan) std::fill(monoData.begin(), monoData.end(), 0.0f);

                rawWavData[note_name] = std::move(monoData);
                voiceConfigs.emplace(note_name, NoteInstanceConfig(rawWavData[note_name], note_name));
                nameToIdMap[note_name] = id++;
            }
        }
        std::cout << "[VoiceManagerLegacy] Loaded " << voiceConfigs.size() << " samples." << std::endl;
        return !voiceConfigs.empty();
    }

	// ... (noteOn and noteOff remain the same) ...
    bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote) override {
        std::lock_guard<std::recursive_mutex> lock(voiceControlMutex);
        
        // 1. Map note name to ID
        auto it = nameToIdMap.find(noteName);
        if (it == nameToIdMap.end()) return false;
        int noteID = it->second;

        // 2. Allocate an available voice
        int voiceIndex = allocateVoice();
        if (voiceIndex < 0) return false;

        // 3. GET THE CONFIG (Do the map lookup ONCE here)
        // We use a reference to avoid copying the whole config object
        const auto& config = voiceConfigs.at(noteName);

        // 4. ASSIGN RAW DATA (The "Direct Path" Optimization)
        // Instead of storing a pointer to a vector, we store the address of the floats
        voiceConfigsPointers[voiceIndex].store(config.sample_data_ptr, std::memory_order_release);
        voiceConfigsLengths[voiceIndex] = config.sample_length;
        
        // Store Note ID for quick referencing
        voiceNoteIDs[voiceIndex] = noteID; 
        std::strncpy(voiceNoteNames[voiceIndex], noteName.c_str(), NOTE_NAME_MAX_LEN);

        // 5. ENVELOPE & STATUS RESET
        // We use memory_order_release to ensure the pointers/lengths above 
        // are visible to the audio thread before the status becomes "1"
        int jitter = rand() % 32;
        samplePosition[voiceIndex].store(jitter, std::memory_order_relaxed);
        envelopeSamplesElapsed[voiceIndex].store(0, std::memory_order_relaxed);
        envelopeState[voiceIndex].store(STATE_ATTACK, std::memory_order_relaxed);

#if DYNAMIC_OR_STATIC_LPF == 1
        // --- ADD THESE THREE LINES ---
        voiceLPFStateL[voiceIndex] = 0.0f; // Clear audio memory (L)
        voiceLPFStateR[voiceIndex] = 0.0f; // Clear audio memory (R)
        voiceCurrentAlpha[voiceIndex] = LPF_ALPHAS[STATE_ATTACK]; // Set filter to "Attack" brightness immediately
#endif
        // Final step: push to FIFO and activate
        pitchToVoiceMap[noteID].push(voiceIndex); 
        voiceStatus[voiceIndex].store(1, std::memory_order_release);

        return true;
    }
    
    void noteOff(const std::string& noteName) override {
        std::lock_guard<std::recursive_mutex> lock(voiceControlMutex);
        auto it = nameToIdMap.find(noteName);
        if (it == nameToIdMap.end()) return;
        int noteID = it->second;

        if (pitchToVoiceMap[noteID].count > 0) {
            // 1. Identify the OLDEST voice (index 0)
            int voiceIdx = pitchToVoiceMap[noteID].voices[0]; 

            // std::cout << "[DE-ALLOCATING] NoteOff for " << noteName << ". Targeting oldest: Voice " << voiceIdx << std::endl;

            // 2. Put only the oldest voice into release
            if (voiceStatus[voiceIdx].load() == 1) {
                int current_state = envelopeState[voiceIdx].load();
                if (current_state != STATE_RELEASE && current_state != STATE_OFF) {
                    releaseStartAmp[voiceIdx] = calculateAmplitude(voiceIdx); 
                    envelopeState[voiceIdx].store(STATE_RELEASE, std::memory_order_release);
                    envelopeSamplesElapsed[voiceIdx].store(0, std::memory_order_relaxed); 
                }
            }

            // 3. FIFO SHIFT: Move everyone forward by 1
            for (int i = 0; i < pitchToVoiceMap[noteID].count - 1; ++i) {
                pitchToVoiceMap[noteID].voices[i] = pitchToVoiceMap[noteID].voices[i + 1];
            }
            pitchToVoiceMap[noteID].count--;
            
            // std::cout << "  -> Queue shifted. Remaining instances for " << noteName << ": " << pitchToVoiceMap[noteID].count << std::endl;
        } else {
            // std::cout << "[DEBUG] Received NoteOff for " << noteName << " but no active voices in stack." << std::endl;
        }
    }
        
    // inline float fastAbs(float f) {
    //     int i = *(int*)&f;     // Treat the bits of the float as an integer
    //     i &= 0x7FFFFFFF;       // Mask out the sign bit (the first bit)
    //     return *(float*)&i;    // Treat it back as a float
    // }

    inline float fastAbs(float f) {
        // This is recognized by compilers and turned into a single CPU instruction (VABSPS)
        return std::fabs(f); 
    }
	
    
    
    /**
	* @brief The core processing loop. Renders one audio buffer using AVX mixing and scalar ADSR.
	*/
    void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override {

        unsigned int old_mxcsr = _mm_getcsr();
        _mm_setcsr(old_mxcsr | 0x8040);


        // 1. Initialize buffer and local cache
        std::fill(outputBuffer, outputBuffer + frameCount * 2, 0.0f);
#if UPDATE_ADSR_EVERY_BUFFER_OR_EVERY_SAMPLE == 0
        updateADSRState_AVX(frameCount);
#endif
        // SNAPSHOT: Move atomic loads outside the frame loop
#if USE_AMP_INTERPOLATION == 1
        alignas(32) float ampSteps[MAX_POLYPHONY] = {0};
        alignas(32) float currentRampAmps[MAX_POLYPHONY] = {0};
        float invFrameCount = 1.0f / (float)frameCount;
#else
        alignas(32) float cachedAmps[MAX_POLYPHONY] = {0};
#endif
        
        alignas(32) bool activeMask[MAX_POLYPHONY] ={false};
        // const std::vector<float>* cachedPointers[MAX_POLYPHONY];
        const float* cachedRawPointers[MAX_POLYPHONY]= { nullptr }; // Changed from std::vector*
        // --- NEW: Local cache for Task 2 (Atomic Bottleneck) ---
        size_t localPositions[MAX_POLYPHONY]= { 0 }; 
        static alignas(32) float silence[1024] = {0.0f};
#if DYNAMIC_OR_STATIC_LPF == 1
        alignas(32) int cachedStates[MAX_POLYPHONY]; // ADD THIS
#endif
        // Panning Coefficients (Fixed to Center for now)
        alignas(32) float panL[MAX_POLYPHONY] = {0};
        alignas(32) float panR[MAX_POLYPHONY] = {0};
        
#if USE_DYNAMIC_GAIN == 1
        int activeCount = 0; // Initialize at 0 every buffer'
#endif

        for (int i = 0; i < MAX_POLYPHONY; ++i) {


            if (voiceStatus[i].load(std::memory_order_acquire) == 1) {
                // Logic happens ONCE per block here
                float amp = calculateAmplitude(i); 
#if USE_AMP_INTERPOLATION == 1
                // If the voice just started, don't ramp from 0 (prevents fade-in click)
                // if (lastBufferAmps[i] < 0.00001f && amp > 0.00001f) {
                //     lastBufferAmps[i] = amp; 
                // }
                
                currentRampAmps[i] = lastBufferAmps[i];
                ampSteps[i] = (amp - lastBufferAmps[i]) * invFrameCount;
                lastBufferAmps[i] = amp; // Store for next buffer call
                activeMask[i] = (amp > 0.00001f || currentRampAmps[i] > 0.00001f);
#else
                cachedAmps[i] = amp;
                activeMask[i] = (amp > 0.00001f); // This is your isVoiceActive fix
#endif
#if USE_DYNAMIC_GAIN == 1
                if (activeMask[i]) {
                        activeCount++; // <--- INCREASED HERE
                }
#endif
                cachedRawPointers[i] = voiceConfigsPointers[i].load(std::memory_order_relaxed);

                // --- NEW: Snapshots for the hot loop ---
                localPositions[i] = samplePosition[i].load(std::memory_order_relaxed);
                #if USE_STEREO_OUTPUT
                    // Constant Power Panning (Center = 0.707 for both)
                    panL[i] = 0.7071f; 
                    panR[i] = 0.7071f;
                #else
                    panL[i] = 1.0f;
                    panR[i] = 1.0f;
                #endif
            

#if DYNAMIC_OR_STATIC_LPF == 1
                cachedStates[i] = envelopeState[i].load(std::memory_order_relaxed);
#endif
            } else {
#if USE_AMP_INTERPOLATION == 1
                ampSteps[i] = 0.0f;
                currentRampAmps[i] = 0.0f;
                // Important: keep lastBufferAmps[i] at 0 so the "First Buffer" 
                // detection works when the voice eventually restarts.
                lastBufferAmps[i] = 0.0f; 
#else
                cachedAmps[i] = 0.0f;
#endif
                activeMask[i] = false;
                cachedRawPointers[i] = silence ; //nullptr;
                localPositions[i] = 0;
#if DYNAMIC_OR_STATIC_LPF == 1
               cachedStates[i] = 0;
#endif
            }
        }

        // Dynamic Gain: Prevents volume drop with high polyphony while avoiding clipping
        // const float DYNAMIC_GAIN = 1.0f / std::sqrt(std::max(1.0f, (float)activeCount));
        auto aroundZeroScale = [&](float x) {
            // checkNaN(x, "AroundZeroScaleInput");
            // float temp = fastAbs(x);
            // checkNaN(temp, "FastAbs");
            return x / (1.0f + (fastAbs(x) * 0.95f)); 
        };
        auto smoothClip = [](float x) -> float {
            if (x <= -3.0f) return -1.0f;
            if (x >= 3.0f) return 1.0f;
            // Top-tier rational approximation: x(27 + x^2) / (27 + 9x^2)
            return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
        };
        
        auto fastDilation = [](float x) {
            // 1. Shift to center (-0.5 to 0.5)
            float c = x - 0.5f;
            
            // 2. The "Magic" denominator. 
            // Instead of std::abs, we use c*c which is fast.
            // The 4.0f controls how "wide" the linear zone is.
            // A higher number (like 8.0) makes the linear zone wider.
            float denom = 1.0f + (c * c * 4.0f);
            
            // 3. Return to 0-1 range
            return 0.5f + (c / denom);
        };
#if USE_DYNAMIC_GAIN == 1
        
        // 1. Calculate the ideal target gain for this buffer
        // We use 1/sqrt(activeCount) so 10 notes don't sound 10x quieter than 1 note.
        float targetGain = gainTable[std::min(activeCount, MAX_POLYPHONY)];
        // 3. Calculate the increment (The "Slide")
        // currentGain is a class member that persists between buffers
        float gainIncrement = (targetGain - currentGain) / (float)frameCount;
        // DEBUG 2: Is the gain stuck at zero?
        if (activeCount > 0 && targetGain < 0.0001f) {
            std::cerr << "CRITICAL: Target Gain is ZERO even with " << activeCount << " active voices!" << std::endl;
        }
        
#else
        const float FIXED_GAIN = 1.0f / (float)MAX_POLYPHONY;
        // const float FIXED_GAIN = 0.25f;
#endif
        
        try {
#if USE_DYNAMIC_GAIN == 1
            if (activeCount > 0 && currentGain < 0.001f) {
                dcBlockerStateL = 0.0f; dcBlockerStateR = 0.0f;
                prevInputL = 0.0f;      prevInputR = 0.0f;
                lowPassStateL = 0.0f;   lowPassStateR = 0.0f;
            }
#endif

            for (size_t frame = 0; frame < frameCount; ++frame) {


#if USE_DYNAMIC_GAIN == 1
                currentGain += gainIncrement;
#endif
                // __m256 total_output = _mm256_setzero_ps(); 
                __m256 total_L = _mm256_setzero_ps(); 
                __m256 total_R = _mm256_setzero_ps();

                for (int i = 0; i < MAX_POLYPHONY; i += 8) {
                    alignas(32) float raw_sample_data[8] = {0};
                    // alignas(32) float scalar_amp_data[8];

                    // --- Scalar Sample Fetch & Sample Management ---
                    for (int v = 0; v < 8; ++v) {
                        int voice_idx = i + v;
                        if (voice_idx >= MAX_POLYPHONY) break;

                        // scalar_amp_data[v] = cachedAmps[voice_idx];

                        // if (isVoiceActive[voice_idx]) {
                        if (activeMask[voice_idx]) {
                            
                            // size_t index = samplePosition[voice_idx].load(std::memory_order_relaxed); 
                            size_t index = localPositions[voice_idx]; // NEW: Using local RAM
                            size_t length = voiceConfigsLengths[voice_idx]; 
                            // const std::vector<float>* ptr = voiceConfigsPointers[voice_idx].load(std::memory_order_acquire);
                            const float* ptr = cachedRawPointers[voice_idx]; // No vector lookup!
                            float sample = 0.0f;
                            if (ptr == silence) {
                                raw_sample_data[v] = 0.0f; 
                                continue; 
                            }
                            if (ptr && index < (length)) {
                                _mm_prefetch((const char*)(ptr + index + 16), _MM_HINT_T0);
#if USE_INTERPOLATION == 1
                                // --- 1. UNIFIED HERMITE FETCH (No separate edge case needed) ---
                                float s1 = ptr[index];
                                float s0 = (index > 0) ? ptr[index - 1] : s1; 
                                float s2 = (index + 1 < length) ? ptr[index + 1] : s1; // Clamps to last sample
                                float s3 = (index + 2 < length) ? ptr[index + 2] : s2; // Clamps to s2

                                const float t = 0.5f; // Note: Link this to fractional position if pitching
                                float c0 = s1;
                                float c1 = 0.5f * (s2 - s0);
                                float c2 = s0 - 2.5f * s1 + 2.0f * s2 - 0.5f * s3;
                                float c3 = 0.5f * (s3 - s0) + 1.5f * (s1 - s2);

                                float virtualSample = ((c3 * t + c2) * t + c1) * t + c0;
#else
                                float virtualSample = ptr[index];
#endif
                                

#if DYNAMIC_OR_STATIC_LPF == 1
                                // --- 2. ANALOG-STYLE ALPHA GLIDE (The "Smooth Scaler") ---
                                float targetAlpha = LPF_ALPHAS[cachedStates[voice_idx]];
                                if (voiceCurrentAlpha[voice_idx] < 0.0001f) voiceCurrentAlpha[voice_idx] = targetAlpha;

                                // Exponential Glide (Creamier than linear addition)
                                // Adjust 0.999f / 0.001f to change how fast the filter "settles"
                                voiceCurrentAlpha[voice_idx] = (voiceCurrentAlpha[voice_idx] * LPF_GLIDE_FRICTION) + 
                                   (targetAlpha * LPF_GLIDE_RESPONSIVENESS);

                                // Safety rail for LPF math
                                float alpha;

                                // Use simple logic instead of heavy math
                                // This is linear from 0.05 to 0.95
                                if (voiceCurrentAlpha[voice_idx] > 0.95f) {
                                    float overshoot = voiceCurrentAlpha[voice_idx] - 0.95f;
                                    alpha = 0.95f + (overshoot / (1.0f + overshoot * 20.0f));
                                } else if (voiceCurrentAlpha[voice_idx] < 0.05f) {
                                    // Keeps it from hitting 0.0
                                    alpha = 0.001f + (voiceCurrentAlpha[voice_idx] * voiceCurrentAlpha[voice_idx] * 19.6f); 
                                } else {
                                    alpha = voiceCurrentAlpha[voice_idx]; // 100% Linear Accuracy
                                }

                                // --- 3. ONE-PASS FILTERING (Perfect Phase Alignment) ---
                                voiceLPFStateL[voice_idx] += alpha * (virtualSample - voiceLPFStateL[voice_idx]);
                                voiceLPFStateR[voice_idx] += alpha * (virtualSample - voiceLPFStateR[voice_idx]);

                                raw_sample_data[v] = voiceLPFStateL[voice_idx];
#else
                                raw_sample_data[v] = virtualSample;
#endif
                                localPositions[voice_idx]++;
                            } else if  (ptr != silence) { //(ptr) {
                                // End of sample transition: trigger release state
                                int current_state = envelopeState[voice_idx].load(std::memory_order_relaxed);
                                if (current_state != STATE_RELEASE && current_state != STATE_OFF) {
                                    // releaseStartAmp[voice_idx] = cachedAmps[voice_idx];
#if USE_AMP_INTERPOLATION == 1
                                    // FIX: Grab the current value of the smooth ramp!
                                    releaseStartAmp[voice_idx] = currentRampAmps[voice_idx];
#else
                                    // Fallback for flat-block processing
                                    releaseStartAmp[voice_idx] = cachedAmps[voice_idx];
#endif
                                    // releaseStartAmp[voice_idx] = scalar_amp_data[v]; 
                                    envelopeState[voice_idx].store(STATE_RELEASE, std::memory_order_release);
                                    envelopeSamplesElapsed[voice_idx].store(1, std::memory_order_relaxed);
                                    activeMask[voice_idx] = false; // Stop processing this buffer
                                }
                            }
                        } else {
                            raw_sample_data[v] = 0.0f; 
                        }
                    }

                    __m256 samples = _mm256_load_ps(raw_sample_data); 
#if USE_AMP_INTERPOLATION == 1
                    // Load the current ramp values and the pre-calculated steps
                    __m256 vCurrAmp = _mm256_load_ps(&currentRampAmps[i]);
                    __m256 vSteps = _mm256_load_ps(&ampSteps[i]);
                    
                    __m256 voiced_mono = _mm256_mul_ps(samples, vCurrAmp);
                    
                    // Step the amplitudes forward for the next frame
                    vCurrAmp = _mm256_add_ps(vCurrAmp, vSteps);
                    _mm256_store_ps(&currentRampAmps[i], vCurrAmp);
#else
                    __m256 amps = _mm256_load_ps(&cachedAmps[i]);
                    __m256 voiced_mono = _mm256_mul_ps(samples, amps);
#endif
                    
                    
                    // Common mono-multiplication
                    
                    
                    // Split into L/R using the pan masks
                    __m256 voiced_L = _mm256_mul_ps(voiced_mono, _mm256_load_ps(&panL[i]));
                    __m256 voiced_R = _mm256_mul_ps(voiced_mono, _mm256_load_ps(&panR[i]));

                    total_L = _mm256_add_ps(total_L, voiced_L);
                    total_R = _mm256_add_ps(total_R, voiced_R);
                    

                    // Update ADSR sample counters (Once per sample)
#if UPDATE_ADSR_EVERY_BUFFER_OR_EVERY_SAMPLE == 1
                    updateADSRState_ScalarAtomic(i);
#endif
                } 

                // Final Summation
#if USE_DYNAMIC_GAIN == 1
                float finalL = horizontal_sum_ps(total_L) * currentGain;
                float finalR = horizontal_sum_ps(total_R) * currentGain;

                
#else
                
                float finalL = horizontal_sum_ps(total_L) * FIXED_GAIN;
                float finalR = horizontal_sum_ps(total_R) * FIXED_GAIN;

#endif
                // Apply Tanh Clipping (Never hits a square wave ceiling)
                // finalL = smoothClip(finalL);
                // finalR = smoothClip(finalR);
                finalL = aroundZeroScale(finalL);
                finalR = aroundZeroScale(finalR);
                // DC Blocker + Simple Low-Pass Filter
                

                float filteredL = finalL - prevInputL + (0.995f * dcBlockerStateL);
                float filteredR = finalR - prevInputR + (0.995f * dcBlockerStateR);

            // Check the DC Blocker state specifically
                // Update states for next sample
                prevInputL = finalL;
                prevInputR = finalR;
                dcBlockerStateL = filteredL;
                dcBlockerStateR = filteredR;
                

#if DYNAMIC_OR_STATIC_LPF == 0
                // 3. LOW PASS FILTER (The "Warmer/No Static" Filter)
                // We use a simple 1-pole filter logic here:
                // NewValue = (Current * 0.1) + (Previous * 0.9)
                lowPassStateL = (filteredL * LOW_PASS_FILTER_CONST) + (lowPassStateL * (1 - LOW_PASS_FILTER_CONST));
                lowPassStateR = (filteredR * LOW_PASS_FILTER_CONST) + (lowPassStateR * (1 - LOW_PASS_FILTER_CONST));

                // 4. FINAL OUTPUT (Using the lowPassState result)
                size_t out_idx = frame * 2;
                #if USE_STEREO_OUTPUT
                    outputBuffer[out_idx]     = std::clamp(lowPassStateL, -1.0f, 1.0f);
                    outputBuffer[out_idx + 1] = std::clamp(lowPassStateR, -1.0f, 1.0f);
                #else
                    float mono_mix = (lowPassStateL + lowPassStateR) * 0.5f;
                    outputBuffer[out_idx]     = std::clamp(mono_mix, -1.0f, 1.0f);
                    outputBuffer[out_idx + 1] = std::clamp(mono_mix, -1.0f, 1.0f);
                #endif
#else
                // 4. FINAL OUTPUT (Using the lowPassState result)
                size_t out_idx = frame * 2;
                #if USE_STEREO_OUTPUT
                    outputBuffer[out_idx]     = std::clamp(filteredL, -1.0f, 1.0f);
                    outputBuffer[out_idx + 1] = std::clamp(filteredR, -1.0f, 1.0f);
                #else
                    float mono_mix = (filteredL + filteredR) * 0.5f;
                    outputBuffer[out_idx]     = std::clamp(mono_mix, -1.0f, 1.0f);
                    outputBuffer[out_idx + 1] = std::clamp(mono_mix, -1.0f, 1.0f);
                #endif
#endif
                
            } // End frame loop

            // --- Task 2: Sync back to atomics ONCE at the very end ---
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                if (activeMask[i]) {
                    samplePosition[i].store(localPositions[i], std::memory_order_relaxed);
                }
            }
            
        } catch (const std::exception& e) {
            std::cerr << "[VM_CRASH] Exception in renderBuffer: " << e.what() << std::endl;
        } catch (...) {
            std::cerr << "[VM_CRASH] Unknown exception in renderBuffer." << std::endl;
        }
        

        _mm_setcsr(old_mxcsr); // Restore FPU state
        // 3. Cleanup: Use try_lock to ensure the audio thread never blocks on UI operations
        if (voiceControlMutex.try_lock()) {
            cleanupFinishedVoices();
            voiceControlMutex.unlock();
        }
    }
    
private:
#if USE_AMP_INTERPOLATION == 1
    alignas(32) std::array<float, MAX_POLYPHONY> lastBufferAmps = {0.0f};
#endif
#if DYNAMIC_OR_STATIC_LPF == 1
    alignas(32) std::array<float, MAX_POLYPHONY> voiceLPFStateL;
    alignas(32) std::array<float, MAX_POLYPHONY> voiceLPFStateR;
    alignas(32) float voiceCurrentAlpha[MAX_POLYPHONY] = {0};
#endif
#if USE_DYNAMIC_GAIN == 1
    float gainTable[MAX_POLYPHONY];
    float currentGain = 0.1f; // Initial safe value
#endif
    float dcBlockerStateL = 0.0f;
    float dcBlockerStateR = 0.0f;
    float prevInputL = 0.0f;
    float prevInputR = 0.0f;
    float lowPassStateL = 0, lowPassStateR = 0;
    inline static std::atomic<uint64_t> globalHitCounter{0};

    std::recursive_mutex voiceControlMutex; // Only for noteOn/noteOff/config access/cleanup
    alignas(32) std::array<int, MAX_POLYPHONY> voiceNoteIDs; // Store the ID here
    
    // VoiceManager now OWNS and manages the config map.
    // const std::unordered_map<std::string, NoteInstanceConfig> voiceConfigs; 
    // std::unordered_map<std::string, int> nameToIdMap;
    std::unordered_map<std::string, std::vector<float>> rawWavData;
    std::unordered_map<std::string, NoteInstanceConfig> voiceConfigs; 
    std::unordered_map<std::string, int> nameToIdMap;

    std::array<NoteVoiceStack, 1024> pitchToVoiceMap;

    
    // Core SoA for Voice State and Position (aligned for AVX)
    // CRITICAL FIX: Shared state variables are now ATOMIC
    alignas(32) std::array<std::atomic<int>, MAX_POLYPHONY> voiceStatus; 
    alignas(32) std::array<std::atomic<size_t>, MAX_POLYPHONY> samplePosition; // Audio-thread only writes/reads this
    
    // Core SoA for ADSR (aligned for AVX)
    mutable alignas(32) std::array<std::atomic<int>, MAX_POLYPHONY> envelopeState; 
    mutable alignas(32) std::array<std::atomic<uint32_t>, MAX_POLYPHONY> envelopeSamplesElapsed; 
    alignas(32) std::array<float, MAX_POLYPHONY> releaseStartAmp; 

    // CRITICAL FIX: Pointers must be atomic for thread-safe reading/writing
    // alignas(32) std::array<std::atomic<const std::vector<float>*>, MAX_POLYPHONY> voiceConfigsPointers;
    alignas(32) std::array<std::atomic<const float*>, MAX_POLYPHONY> voiceConfigsPointers;
    alignas(32) std::array<size_t, MAX_POLYPHONY> voiceConfigsLengths; // Set under lock, read by audio thread
    
    alignas(32) std::array<char[NOTE_NAME_MAX_LEN], MAX_POLYPHONY> voiceNoteNames;
    
    
    /**
     * @brief Finds a free voice or steals the oldest one (FIFO).
     * Protected by the controlMutex.
     */

    int allocateVoice() {
        // PASS 1: Look for a TRULY free voice (the ideal scenario)
        for (int i = 0; i < MAX_POLYPHONY; ++i) {
            if (voiceStatus[i].load(std::memory_order_relaxed) == 0) {
                return i;
            }
        }

        // PASS 2: We are maxed out. We MUST steal.
        // Look for the best candidate: someone in RELEASE state with lowest amplitude.
        int bestToSteal = -1;
        float lowestAmp = 2.0f; // Higher than any possible volume

        for (int i = 0; i < MAX_POLYPHONY; ++i) {
            int state = envelopeState[i].load(std::memory_order_relaxed);
            float currentAmp = calculateAmplitude(i);

            // Prioritize stealing voices that are already fading out
            if (state == STATE_RELEASE) {
                if (currentAmp < lowestAmp) {
                    lowestAmp = currentAmp;
                    bestToSteal = i;
                }
            }
        }

        // If we didn't find anyone in RELEASE, just steal the first voice (Emergency FIFO)
        if (bestToSteal == -1) {
            bestToSteal = 0; 
        }
        else{
            // std::cout << "[DEBUG] STEALING Voice " << bestToSteal << " for new note." << std::endl;
        }

        // Since we are stealing this voice, we need to make sure the 
        // pitchToVoiceMap doesn't still think this voice belongs to the old note.
        auto it = nameToIdMap.find(voiceNoteNames[bestToSteal]);
        if (it != nameToIdMap.end()) {
            int oldNoteID = it->second;
            // FIX: Use the .remove() method you defined in NoteVoiceStack
            pitchToVoiceMap[oldNoteID].remove(bestToSteal);
        }

        // std::cout << "[STEAL] Max polyphony reached. Stealing voice: " << bestToSteal << std::endl;
        return bestToSteal;
    }
    


    /**
     * @brief Cleans up voices that have finished their release phase.
     * Protected by the controlMutex.
     */
    void cleanupFinishedVoices() {
        for (int i = 0; i < MAX_POLYPHONY; ++i) {
            if (voiceStatus[i].load(std::memory_order_acquire) == 1) {
                if (envelopeState[i].load(std::memory_order_relaxed) == STATE_OFF) {
                    int noteID = voiceNoteIDs[i]; // Fast integer access
                    pitchToVoiceMap[noteID].remove(i);
                    voiceStatus[i].store(0, std::memory_order_release);
                }
            }
        }
    }
        
    
     // RETAINED: Scalar ADSR calculation (for noteOff logic)
    float calculateAmplitude(int i) const {
        // Read state variables atomically (relaxed memory order is fine here)
        float elapsed = (float)envelopeSamplesElapsed[i].load(std::memory_order_relaxed);
        int state = envelopeState[i].load(std::memory_order_relaxed);
        
        switch (state) {
            case STATE_ATTACK:
                return std::max(0.0f, std::min(1.0f, elapsed / A_SAMPLES));
            case STATE_DECAY:
                return S_LEVEL + (1.0f - S_LEVEL) * (1.0f - elapsed / D_SAMPLES);
            case STATE_SUSTAIN:
                return S_LEVEL;
            case STATE_RELEASE:
                // return releaseStartAmp[i] * (1.0f - elapsed * R_INV_SAMPLES);
                {
                    float amp = releaseStartAmp[i] * (1.0f - elapsed * R_INV_SAMPLES);
                    // FLUSH TO ZERO: Prevent denormal math stalls
                    if (amp < 0.0001f || elapsed >= R_SAMPLES) {
                        envelopeState[i].store(STATE_OFF, std::memory_order_relaxed);
                        envelopeSamplesElapsed[i].store(0, std::memory_order_relaxed); // Reset for next use
                        return 0.0f;

                    }
                    return amp;
                }
            case STATE_RETRIGGER_FADE: // The "Hammer Muffle" Fast Fade
                return releaseStartAmp[i] * (1.0f - elapsed * FAST_R_INV);
            default:
                return 0.0f;
        }
    } 

    /**
     * @brief AVX-optimized ADSR amplitude calculation. 
     * Uses the AVX registers loaded atomically in renderBuffer.
     */
    __m256 calculateADSR_AVX(__m256 state, __m256 elapsed, __m256 r_start_amp) {
        __m256 amp = _mm256_setzero_ps();
        const __m256 zero = _mm256_setzero_ps();
        const __m256 one = _mm256_set1_ps(1.0f);
        const __m256 s_level = _mm256_set1_ps(S_LEVEL);
        const __m256 a_inv = _mm256_set1_ps(A_INV_SAMPLES);
        const __m256 d_inv = _mm256_set1_ps(D_INV_SAMPLES);
        const __m256 r_inv = _mm256_set1_ps(R_INV_SAMPLES);
        const __m256 fast_r_inv = _mm256_set1_ps(FAST_R_INV); // Added this
        
        // Attack 
        __m256 is_attack = _mm256_cmp_ps(state, _mm256_set1_ps((float)STATE_ATTACK), _CMP_EQ_OQ);
        __m256 attack_amp = _mm256_mul_ps(elapsed, a_inv);
        attack_amp = _mm256_max_ps(zero, _mm256_min_ps(one, attack_amp)); 
        amp = _mm256_blendv_ps(amp, attack_amp, is_attack);

        // Decay 
        __m256 is_decay = _mm256_cmp_ps(state, _mm256_set1_ps((float)STATE_DECAY), _CMP_EQ_OQ);
        __m256 decay_amp_ratio = _mm256_sub_ps(one, _mm256_mul_ps(elapsed, d_inv)); 
        __m256 decay_amp = _mm256_add_ps(s_level, _mm256_mul_ps(_mm256_sub_ps(one, s_level), decay_amp_ratio)); 
        amp = _mm256_blendv_ps(amp, decay_amp, is_decay);

        // Sustain
        __m256 is_sustain = _mm256_cmp_ps(state, _mm256_set1_ps((float)STATE_SUSTAIN), _CMP_EQ_OQ);
        amp = _mm256_blendv_ps(amp, s_level, is_sustain);



        // Natural Release
        __m256 is_release = _mm256_cmp_ps(state, _mm256_set1_ps((float)STATE_RELEASE), _CMP_EQ_OQ);
        __m256 release_fade = _mm256_sub_ps(one, _mm256_mul_ps(elapsed, _mm256_set1_ps(R_INV_SAMPLES)));
        __m256 release_amp = _mm256_mul_ps(r_start_amp, release_fade);
        amp = _mm256_blendv_ps(amp, release_amp, is_release);

        return _mm256_max_ps(zero, amp);
    }

    /**
     * @brief Scalar ADSR state machine update. 
     * Uses atomic operations to update shared state variables.
     */
    void updateADSRState_ScalarAtomic(int voice_start_index) {
        
        for (int v = 0; v < 8; ++v) {
            int i = voice_start_index + v;
            if (i >= MAX_POLYPHONY || voiceStatus[i].load(std::memory_order_relaxed) == 0) continue;

            // Load state and samples atomically
            int current_state = envelopeState[i].load(std::memory_order_relaxed);
            size_t current_elapsed = envelopeSamplesElapsed[i].load(std::memory_order_relaxed);
            
            switch (current_state) {
                case STATE_ATTACK:
                    if (current_elapsed >= (size_t)A_SAMPLES) { 
                        envelopeState[i].store(STATE_DECAY, std::memory_order_relaxed); 
                        envelopeSamplesElapsed[i].store(0, std::memory_order_relaxed); 
                    }
                    break;
                case STATE_DECAY:
                    if (current_elapsed >= (size_t)D_SAMPLES) { 
                        envelopeState[i].store(STATE_SUSTAIN, std::memory_order_relaxed); 
                        envelopeSamplesElapsed[i].store(0, std::memory_order_relaxed); 
                    }
                    break;
                case STATE_RELEASE:
                    // Use scalar calculation function (which reads state atomically)
                    if (current_elapsed >= (size_t)R_SAMPLES || calculateAmplitude(i) <= 0.0f) { 
                        envelopeState[i].store(STATE_OFF, std::memory_order_relaxed); 
                        envelopeSamplesElapsed[i].store(0, std::memory_order_relaxed); 
                    }
                    break;
                case STATE_SUSTAIN:
                case STATE_OFF:
                default:
                    break;
            }
            
            // Increment samples elapsed atomically if not sustaining/off
            if (current_state != STATE_OFF && current_state != STATE_SUSTAIN) {
                envelopeSamplesElapsed[i].fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    

    void updateADSRState_AVX(size_t framesProcessed) {
        const __m256i vFrames = _mm256_set1_epi32((int)framesProcessed);
        
        // Limits as floats to match your A_SAMPLES/D_SAMPLES constants
        const __m256 vA_Limit = _mm256_set1_ps(A_SAMPLES);
        const __m256 vD_Limit = _mm256_set1_ps(D_SAMPLES);
        const __m256 vR_Limit = _mm256_set1_ps(R_SAMPLES);

        for (int i = 0; i < MAX_POLYPHONY; i += 8) {
            // 1. Load 8 states and 8 elapsed counters
            // Note: Since these are atomics in your struct, we use relaxed loads
            __m256i vState = _mm256_loadu_si256((__m256i*)&envelopeState[i]);
            __m256i vElapsed = _mm256_loadu_si256((__m256i*)&envelopeSamplesElapsed[i]);

            // 2. Identify which voices are active (State != OFF)
            __m256i isOff = _mm256_cmpeq_epi32(vState, _mm256_set1_epi32(STATE_OFF));
            __m256i isSustain = _mm256_cmpeq_epi32(vState, _mm256_set1_epi32(STATE_SUSTAIN));
            __m256i skipMask = _mm256_or_si256(isOff, isSustain);

            // 3. Increment elapsed time
            __m256i nextElapsed = _mm256_add_epi32(vElapsed, vFrames);

            // 4. Boundary Checks (Using floats for the comparison)
            __m256 fNextElapsed = _mm256_cvtepi32_ps(nextElapsed);
            
            // Attack -> Decay
            __m256i isAttack = _mm256_cmpeq_epi32(vState, _mm256_set1_epi32(STATE_ATTACK));
            __m256i attackDone = _mm256_castps_si256(_mm256_cmp_ps(fNextElapsed, vA_Limit, _CMP_GE_OQ));
            __m256i transitionAttack = _mm256_and_si256(isAttack, attackDone);

            // Decay -> Sustain
            __m256i isDecay = _mm256_cmpeq_epi32(vState, _mm256_set1_epi32(STATE_DECAY));
            __m256i decayDone = _mm256_castps_si256(_mm256_cmp_ps(fNextElapsed, vD_Limit, _CMP_GE_OQ));
            __m256i transitionDecay = _mm256_and_si256(isDecay, decayDone);

            // Release -> Off
            __m256i isRelease = _mm256_cmpeq_epi32(vState, _mm256_set1_epi32(STATE_RELEASE));
            __m256i releaseDone = _mm256_castps_si256(_mm256_cmp_ps(fNextElapsed, vR_Limit, _CMP_GE_OQ));
            __m256i transitionRelease = _mm256_and_si256(isRelease, releaseDone);

            // 5. Apply State Transitions
            // If transition triggered: new state, elapsed = 0. Else: keep state, elapsed = nextElapsed.
            vState = _mm256_blendv_epi8(vState, _mm256_set1_epi32(STATE_DECAY), transitionAttack);
            vState = _mm256_blendv_epi8(vState, _mm256_set1_epi32(STATE_SUSTAIN), transitionDecay);
            vState = _mm256_blendv_epi8(vState, _mm256_set1_epi32(STATE_OFF), transitionRelease);
            
            
            __m256i anyTransition = _mm256_or_si256(transitionAttack, _mm256_or_si256(transitionDecay, transitionRelease));
            vElapsed = _mm256_blendv_epi8(nextElapsed, _mm256_setzero_si256(), anyTransition);

            // 6. Write back (Masking out voices that were OFF or SUSTAIN)
            // We only write back to voices that weren't in the skipMask
            for (int v = 0; v < 8; ++v) {
                int idx = i + v;
                // Only update if not (OFF or SUSTAIN)
                if (!((int*)&skipMask)[v]) {
                    envelopeState[idx].store(((int*)&vState)[v], std::memory_order_relaxed);
                    envelopeSamplesElapsed[idx].store(((int*)&vElapsed)[v], std::memory_order_relaxed);
                }
            }
        }
    }

    /**
     * @brief Utility for horizontal summation of an AVX register.
     */
    float horizontal_sum_ps(__m256 v) const {
        __m128 vlow = _mm256_castps256_ps128(v);
        __m128 vhigh = _mm256_extractf128_ps(v, 1);
        vlow = _mm_add_ps(vlow, vhigh);
        __m128 shuf = _mm_movehdup_ps(vlow);
        __m128 sums = _mm_add_ps(vlow, shuf);
        shuf = _mm_movehl_ps(shuf, sums);
        sums = _mm_add_ss(sums, shuf);
        // return _mm_cvtss_f32(sums);
        float result = _mm_cvtss_f32(sums);
        return result;
    }
    
    
    // inline float horizontal_sum_ps(__m256 v) {
    //     alignas(32) float f[8];
    //     _mm256_store_ps(f, v);
    //     return f[0] + f[1] + f[2] + f[3] + f[4] + f[5] + f[6] + f[7];
    // }
};
#endif // AUDIOENGINE_VOICEMANAGER_LEGACY_H