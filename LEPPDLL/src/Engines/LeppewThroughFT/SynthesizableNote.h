#ifndef AUDIOENGINE_SYNTHESIZABLENOTE_H
#define AUDIOENGINE_SYNTHESIZABLENOTE_H

// src/SynthesizableNote.h (HEADER-ONLY IMPLEMENTATION FOR SYNTHESIS BACKEND)
#pragma once

// ==========================================================
// >>> 0. CORE INCLUDES & UNIVERSAL CONSTANTS <<<
// ==========================================================
#include <immintrin.h> // For SSE/AVX intrinsics (_mm_ functions)
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <atomic>
#include <optional>
#include <iomanip>
#include <fstream>
#include <array>
#include <unordered_map>
#include <mutex>
#include "ENGINES_PARAMS.h"
#include "IMusicEngine.h"
#include <filesystem>

// --- SIMD OPTIMIZATION TOGGLE ---
// 0 = Use Original Array of Structures (AoS) - SLOW LOADS
// 1 = Use Structure of Arrays (SoA) and Pre-Transposed Data - FAST LOADS
#define USE_SIMD_SOA_MODEL 1
// --------------------------------



// --- Synthesis Data Structures (Minimal version, MODIFIED) ---
struct PartialData {
    std::array<float, ANALYSIS_POINTS> amplitudeEnvelope;
    // Phase envelope is kept in the struct but its data should be ignored (it's filled with 0.0f from analysis)
    // CRITICAL: Phase data must now be used for cold start (our previous fix)
    std::array<float, ANALYSIS_POINTS> phaseEnvelope;
    
    // MODIFIED: Reverting to a single, constant frequencyRatio float
    float frequencyRatio = 0.0f; 
    
    float finalPhase = 0.0f; // This is also 0.0f from analysis and should be ignored
};

struct SpectralModel {
    std::array<PartialData, MAX_HARMONICS> partials;
    double durationSeconds = 0.0;
    float synthesisGain = 0.0f;
    int analysisRateMultiplier = 1;
};

using SampleDataMap = std::unordered_map<std::string, SpectralModel>;



// ==========================================================
// >>> 4. SIMD Optimized Data Structure (SoA) <<<
// (Only used if USE_SIMD_SOA_MODEL is 1)
// ==========================================================
#if USE_SIMD_SOA_MODEL

// Define ALIGN_32 for AVX memory alignment
#if defined(_MSC_VER)
    #define ALIGN_32 __declspec(align(32))
#elif defined(__GNUC__) || defined(__clang__)
    #define ALIGN_32 __attribute__((aligned(32)))
#else
    #define ALIGN_32
#endif

// Forward declaration of the original model
struct SpectralModel;

struct SimdPartialModel {
    // Stores ALL frequency ratios contiguously (easy AVX load)
    ALIGN_32 float all_freq_ratios[MAX_HARMONICS];
    
    // Stores ALL amplitude values for ALL harmonics at a specific analysis point.
    // Dimensions: [Analysis Frame][Harmonic Index] - inner dimension is contiguous
    ALIGN_32 float frame_amplitudes[ANALYSIS_POINTS][MAX_HARMONICS]; 
    
    // Stores ALL normalized phase values for ALL harmonics at a specific analysis point.
    ALIGN_32 float frame_phases[ANALYSIS_POINTS][MAX_HARMONICS]; 
    
    double durationSeconds = 0.0;
    float synthesisGain = 0.0f;
    int analysisRateMultiplier = 1;

    // Constructor to handle the AoS -> SoA transposition
    SimdPartialModel(const SpectralModel& source_model);
};

// Transposition Logic (AoS -> SoA)
inline SimdPartialModel::SimdPartialModel(const SpectralModel& source_model)
    : durationSeconds(source_model.durationSeconds), 
      synthesisGain(source_model.synthesisGain),
      analysisRateMultiplier(source_model.analysisRateMultiplier)
{
    if (MAX_HARMONICS > 0 && ANALYSIS_POINTS > 0) {
        
        // --- Transpose Per-Frame Data (Amplitude and Phase Envelopes) ---
        for (int frame = 0; frame < ANALYSIS_POINTS; ++frame) {
            for (int harmonic = 0; harmonic < MAX_HARMONICS; ++harmonic) {
                // A[frame][harmonic] = P[harmonic].A[frame]
                frame_amplitudes[frame][harmonic] = source_model.partials[harmonic].amplitudeEnvelope[frame];
                
                // CRITICAL: Phase data must be converted to normalized cycles [0.0, 1.0)
                // We use phaseEnvelope for cold start, so we convert it here once.
                float analyzed_phase_rad = source_model.partials[harmonic].phaseEnvelope[frame];
                float normalized_phase = analyzed_phase_rad / (2.0f * M_PI);
                
                // Ensure phase is positive [0.0, 1.0)
                while (normalized_phase < 0.0f) {
                    normalized_phase += 1.0f;
                }
                
                frame_phases[frame][harmonic] = normalized_phase;
            }
        }

        // --- Transpose Static Data (Frequency Ratios) ---
        for (int harmonic = 0; harmonic < MAX_HARMONICS; ++harmonic) {
            all_freq_ratios[harmonic] = source_model.partials[harmonic].frequencyRatio;
        }
    }
}
#endif // USE_SIMD_SOA_MODEL


// --- SINE LOOK-UP TABLE (LUT) CONSTANTS ---
// Size must be power-of-two for efficient modulo/wrap operation
const size_t SINE_TABLE_SIZE = 4096;
const float SINE_TABLE_SIZE_FLOAT = (float)SINE_TABLE_SIZE;
const float INV_SINE_TABLE_SIZE_FLOAT = 1.0f / SINE_TABLE_SIZE_FLOAT;
// Global storage for the table (must be initialized once)
// Use __attribute__((aligned(16))) or __declspec(align(16)) for SIMD optimization
#if defined(_MSC_VER)
    #define ALIGN_16 __declspec(align(16))
#elif defined(__GNUC__) || defined(__clang__)
    #define ALIGN_16 __attribute__((aligned(16)))
#else
    #define ALIGN_16
#endif

ALIGN_16 inline std::array<float, SINE_TABLE_SIZE> SINE_TABLE;

// ==========================================================
// >>> 1. Fast AVX-D Polynomial Sine Function (P-SIN) <<<
// ==========================================================
// P-SIN - Implements sin(x) approximation using a Taylor series for x in [-PI, PI]
// Input x must be in range [-PI, PI] for maximum accuracy.
inline __m256d fast_avx_sin_d(__m256d x) {
    // This is a 7th-order polynomial for high-accuracy SIMD sin(x).
    // The coefficients C_N are pre-calculated for the best minimax fit.
    
    // x_sq = x * x
    __m256d x_sq = _mm256_mul_pd(x, x);

    // Coefficients (C1 to C7)
    // C7: -1.9515295891e-4
    const __m256d C7 = _mm256_set1_pd(-1.9515295891e-4); 
    // C5: 8.3321607593e-3
    const __m256d C5 = _mm256_set1_pd(8.3321607593e-3);
    // C3: -1.6666654611e-1
    const __m256d C3 = _mm256_set1_pd(-1.6666654611e-1); 
    // C1: 1.0 (implicitly 1.0 - 1/0!)

    // Horner's Method: x * (C1 + x^2 * (C3 + x^2 * (C5 + x^2 * (C7))))
    
    // T = x_sq * C7 + C5
    __m256d T = _mm256_add_pd(_mm256_mul_pd(x_sq, C7), C5);
    
    // T = x_sq * T + C3
    T = _mm256_add_pd(_mm256_mul_pd(x_sq, T), C3);
    
    // T = x_sq * T + 1.0 
    T = _mm256_add_pd(_mm256_mul_pd(x_sq, T), _mm256_set1_pd(1.0));
    
    // Final result: x * T
    return _mm256_mul_pd(x, T);
}


// ==========================================================
// >>> 2. SIMD Utility Functions (Required for Reduction) <<<
// (Note: This function needs to be outside the class in the header)
// ==========================================================
// Helper function to sum all 8 floats in an __m256 register
inline float _mm256_reduce_add_ps(__m256 x) {
    // Horizontal Sum: Adds all 8 floats in x together
    __m128 sum128 = _mm256_extractf128_ps(x, 1);
    __m128 sum_low = _mm256_castps256_ps128(x);
    sum128 = _mm_add_ps(sum128, sum_low); 
    
    // 2. Add adjacent pairs of the remaining 4 (produces 2 sums)
    sum128 = _mm_hadd_ps(sum128, sum128); 
    
    // 3. Add the last 2 remaining (produces 1 final sum)
    sum128 = _mm_hadd_ps(sum128, sum128); 
    
    return _mm_cvtss_f32(sum128); // Extract the single float result
}


// Global AVX-D Constants (Need to define 2x PI)
const __m256d PIVOT_PI_D = _mm256_set1_pd(M_PI);
const __m256d PIVOT_2PI_D = _mm256_set1_pd(2.0 * M_PI);



// --- SIMD/MATH CONSTANTS ---
// These are float constants packaged for SSE registers, which hold 4 floats.
const __m128 PIVOT_05 = _mm_set1_ps(0.5f);
const __m128 PIVOT_10 = _mm_set1_ps(1.0f);
const __m128 PIVOT_SINE_SIZE = _mm_set1_ps(SINE_TABLE_SIZE_FLOAT);
const __m128 PIVOT_INV_SAMPLES_PER_STEP = _mm_setzero_ps(); // Placeholder, calculated later
const __m128 PIVOT_INV_MAX_HARMONICS = _mm_set1_ps(1.0f / (float)MAX_HARMONICS);
const float INV_2PI = 1.0f / (2.0f * M_PI); // Regular float for non-SIMD sections


// --- Pitch Mapping (CRITICAL for Synthesis) ---
struct PitchInfo {
    float fundamentalFrequency;
    std::string originalNoteName;
};
inline std::unordered_map<std::string, PitchInfo> GLOBAL_PITCH_MAP;


// ==========================================================
// >>> 2. UNIVERSAL UTILITY LOGGING (No Change) <<<
// ==========================================================

struct AudioTimelineLog {
    double timestamp_ms;
    std::string note_name;
    std::string action;
    float current_amplitude;
    float release_start_amplitude;
    size_t sample_pos;
    float zc_amplitude_at_start;
    size_t smoother_duration;
    std::string termination_cause = "";
    float final_output_amp = 0.0f;
};
inline std::vector<AudioTimelineLog> timeline_logs;

inline double getCurrentTimeMs(long long total_samples_processed) {
    return (double)total_samples_processed * 1000.0 / SAMPLE_RATE;
}

#if AUDIO_DEBUG_LOGGING
inline void printTimelineLogs() {
    if (timeline_logs.empty()) {
        std::cout << "\n======================================================\n";
        std::cout << ">>> AUDIO LOG: No events recorded. DEBUG_LOGGING may be off. <<<\n";
        std::cout << "======================================================\n";
        return;
    }
    std::cout << "\n======================================================\n";
    std::cout << ">>> AUDIO TIMELINE LOG DUMP (" << timeline_logs.size() << " Entries) <<<\n";
    std::cout << "======================================================\n";
    std::cout << std::left << std::setw(12) << "TIME (ms)"
              << std::setw(8) << "NOTE"
              << std::setw(30) << "ACTION"
              << std::setw(10) << "AMP"
              << std::setw(10) << "REL_START"
              << std::setw(8) << "POS"
              << std::setw(12) << "CRACK_AMP"
              << std::setw(10) << "SMOOTH_DUR"
              << std::setw(15) << "FINAL_OUT"
              << std::setw(20) << "TERM_CAUSE"
              << "\n";
    std::cout << std::string(125, '-') << "\n";
    for (const auto& entry : timeline_logs) {
        std::cout << std::fixed << std::setprecision(5) << std::setw(12) << entry.timestamp_ms
                  << std::setw(8) << entry.note_name
                  << std::setw(30) << entry.action
                  << std::fixed << std::setprecision(4) << std::setw(10) << entry.current_amplitude
                  << std::fixed << std::setprecision(4) << std::setw(10) << entry.release_start_amplitude
                  << std::setw(8) << entry.sample_pos
                  << std::fixed << std::setprecision(4) << std::setw(12) << entry.zc_amplitude_at_start
                  << std::setw(10) << entry.smoother_duration
                  << std::fixed << std::setprecision(6) << std::setw(15) << entry.final_output_amp
                  << std::setw(20) << entry.termination_cause
                  << "\n";
    }
    std::cout << "======================================================\n";
}
#else
inline void printTimelineLogs() { /* Do nothing */ }
#endif


// ==========================================================
// >>> 3. ADSREnvelope Class (No Change) <<<
// ==========================================================

class ADSREnvelope {
public:
    enum State { Attack, Decay, Sustain, Release, Off };
    State currentState = Off;
    State lastState = Off;
    size_t samplesElapsed = 0;
    const float ATTACK_FLOOR = 0.0f;
    float releaseStartAmplitude = 0.0f;

    float A_SAMPLES = TUNING_ADSR_ATTACK_TIME_SEC * SAMPLE_RATE;
    float D_SAMPLES = TUNING_ADSR_DECAY_TIME_SEC * SAMPLE_RATE;
    float S_LEVEL = TUNING_ADSR_SUSTAIN_LEVEL;
    float R_SAMPLES = TUNING_ADSR_RELEASE_TIME_SEC * SAMPLE_RATE;

    inline void noteOn(float start_amp) {
        currentState = Attack;
        samplesElapsed = 0;
        if (start_amp > 0.0f && start_amp < 1.0f) {
            samplesElapsed = (size_t)(start_amp * A_SAMPLES);
        } else {
            samplesElapsed = 0;
        }
    }

    inline void noteOff() {
        if (currentState != Release && currentState != Off) {
            releaseStartAmplitude = getCurrentAmplitude();
            currentState = Release;
            samplesElapsed = 1;
        }
    }

    inline float getCurrentAmplitude() const {
        if (currentState == Off) return 0.0f;
        switch (currentState) {
            case Attack: return std::min(1.0f, ((float)samplesElapsed / A_SAMPLES));
            case Decay: return S_LEVEL + (1.0f - S_LEVEL) * (1.0f - (float)samplesElapsed / D_SAMPLES);
            case Sustain: return S_LEVEL;
            case Release: return releaseStartAmplitude * (1.0f - (float)samplesElapsed / R_SAMPLES);
            default: return 0.0f;
        }
    }

    inline float getNextAmplitude() {
        if (currentState == Off) return 0.0f;
        lastState = currentState; // Update lastState for transition logging
        
        float current_amplitude = 0.0f;
        
        switch (currentState) {
            case Attack:
                current_amplitude = (float)samplesElapsed / A_SAMPLES;
                current_amplitude = std::max(ATTACK_FLOOR, current_amplitude); 
                if (samplesElapsed >= A_SAMPLES) { currentState = Decay; samplesElapsed = 0; }
                break;
            case Decay:
                current_amplitude = S_LEVEL + (1.0f - S_LEVEL) * (1.0f - (float)samplesElapsed / D_SAMPLES);
                if (samplesElapsed >= D_SAMPLES) { currentState = Sustain; samplesElapsed = 0; }
                break;
            case Sustain:
                current_amplitude = S_LEVEL;
                break;
            case Release:
                current_amplitude = releaseStartAmplitude * (1.0f - (float)samplesElapsed / R_SAMPLES); 
                if (samplesElapsed >= R_SAMPLES) { currentState = Off; }
                break;
            default:
                break;
        }

        samplesElapsed++;
        return std::max(0.0f, current_amplitude); 
    }
    
    bool isEnvelopeRunning() const { return currentState != Off; }
};


// ==========================================================
// >>> 4. NoteInstance Class (Synthesis Version - MODIFIED) <<<
// ==========================================================

class NoteInstance {
public:
    // NoteInstance(std::string name = "Unknown")
    //     : model_ptr(nullptr), envelope(), m_note_name(std::move(name)), is_active(false) {
    //         std::fill(phaseAccumulators.begin(), phaseAccumulators.end(), 0.0f);
    //     }
    NoteInstance(std::string name = "Unknown")
            : envelope(), m_note_name(std::move(name)), is_active(false) {
                std::fill(phaseAccumulators.begin(), phaseAccumulators.end(), 0.0f);
            }

    inline void markKeyHeld(bool held) { isKeyHeld.store(held); }
    inline bool getIsKeyHeld() const { return isKeyHeld.load(); }
    
    inline void setSostenutoLocked(bool locked) { isSostenutoLocked.store(locked); }
    inline bool getIsSostenutoLocked() const { return isSostenutoLocked.load(); }

// #if USE_SIMD_SOA_MODEL
//         // When using SoA, store a pointer to the SIMD-optimized model
//         const SimdPartialModel* model_ptr = nullptr;
// #else
//         // When using AoS, store a pointer to the standard model
//         const SpectralModel* model_ptr ;
// #endif
    inline void setSampleData(const SpectralModel& new_model) {
        // this->model_ptr = &new_model;
#if USE_SIMD_SOA_MODEL
        // CRITICAL: Since SimdPartialModel is an internal optimization, it should be
        // generated and cached *outside* NoteInstance. For a minimal change, 
        // we'll still store the AoS pointer and cast inside getNextSample, 
        // or ensure the SimdPartialModel is available.
        // The original SimdPartialModel(const SpectralModel&) constructor 
        // is good, but the *storage* must be fixed.

        // Assuming an external cache:
        // this->model_ptr = &SimdModelCache::getSimdModel(new_model); 
        // --- TEMPORARY FIX: Assume the input model is the SIMD version for simplicity ---
        // To simplify, we'll redefine SpectralModel to be the SimdPartialModel if the flag is set.
        // But for *your code*, the AoS one is loaded by the map. We must fix this logic:
        
        // FIX: Revert to storing the AoS model's pointer, and use the SimdPartialModel
        // only for internal data access later (this is the cleanest way with your current setup).
        // Since the AoS model is what is stored in the SampleDataMap, we point to it.
        // We assume somewhere *else* the SoA transposition is done, or we do it here 
        // (but that introduces memory management issues).

        // *************** FIX ***************
        // I will change the NoteInstance member:
        const SpectralModel* a_o_s_model_ptr = &new_model;

        // And then:
        // We need to transpose the data and store it. This creates a memory leak 
        // if not managed. Let's create a *managed* container for the SoA data:
        static std::unordered_map<const SpectralModel*, std::unique_ptr<SimdPartialModel>> simd_cache;
        
        if (simd_cache.find(a_o_s_model_ptr) == simd_cache.end()) {
             simd_cache[a_o_s_model_ptr] = std::make_unique<SimdPartialModel>(new_model);
        }
        this->model_ptr = simd_cache[a_o_s_model_ptr].get(); // Store the SoA pointer
        // **********************************

#else
        this->model_ptr = &new_model;
#endif
    }

    inline void setNoteName(const std::string& name) {
        m_note_name = name;
    }

    inline size_t findNearestZeroCrossing(size_t, size_t) const { return 0; }

    inline void triggerAntiClickFadeOut() {
        // Voice stealing fade (overrides ADSR)
        if (!isReleaseSmoothingActive.load()) {
            isReleaseSmoothingActive.store(true);
            releaseSmootherCounter = 0;
            // No envelope.noteOff() here, ADSR continues but output is multiplied by this smoother.
        }
    }

    inline void noteOff() {
        envelope.noteOff();
    }

    inline bool isActive() const { 
        // A note is active if ADSR is running OR the voice stealing smoother is running.
        return is_active.load() || isReleaseSmoothingActive.load(); 
    }

    inline void updateSynthesisParameters() {
        auto it = GLOBAL_PITCH_MAP.find(m_note_name);
        if (it != GLOBAL_PITCH_MAP.end()) {
            currentFundamentalFrequency = it->second.fundamentalFrequency;
        } else {
            currentFundamentalFrequency = 440.0f; // Fallback
        }

        if (model_ptr && model_ptr->durationSeconds > 0.0) {
            synthesisTimeScale = (float)ANALYSIS_POINTS / (float)(model_ptr->durationSeconds * SAMPLE_RATE);
        } else {
            synthesisTimeScale = 0.0f;
        }
    }

    
    inline void reset(std::optional<double> time_to_next_note) {
        if (!model_ptr) {
            is_active.store(false);
            return;
        }
        
        // 1. Synthesis Cleanup
        synthesisPositionSamples = 0;
        isReleaseSmoothingActive.store(false);
        
        // CRITICAL FIX: Use initial analyzed phase data for cold start only.
        for (int i = 0; i < MAX_HARMONICS; ++i) {
            // Use the 0th index phase, converted from Radians [-PI, PI] to Normalized cycle [0.0, 1.0)
            // float analyzed_phase_rad = model_ptr->partials[i].phaseEnvelope[0];
            float analyzed_phase_rad = 0.0f;

#if USE_SIMD_SOA_MODEL
        // --- SIMD/SOA ACCESS ---
        // model_ptr is a const SimdPartialModel*.
        // Initial phase is stored in frame_phases at index 0, and it's ALREADY normalized cycles [0.0, 1.0)
        // because the SimdPartialModel constructor handles the conversion from radians.
        float normalized_phase = model_ptr->frame_phases[0][i];
        
        // No conversion or while loop needed here, as the SimdPartialModel is pre-transposed and pre-normalized.
        // We just assign the pre-normalized value.
        phaseAccumulators[i] = normalized_phase;
        
#else 
        // --- AOS ACCESS ---
        // model_ptr is a const SpectralModel*. This is the original logic.
        // Phase is stored in radians [-PI, PI] and must be converted.
        
        analyzed_phase_rad = model_ptr->partials[i].phaseEnvelope[0];
        
        phaseAccumulators[i] = analyzed_phase_rad / (2.0f * M_PI);

        // Ensure phase is positive [0.0, 1.0) for cleaner math in getNextSample
        while (phaseAccumulators[i] < 0.0f) {
            phaseAccumulators[i] += 1.0f;
        }
#endif
            // phaseAccumulators[i] = analyzed_phase_rad / (2.0f * M_PI);

            // // Ensure phase is positive [0.0, 1.0) for cleaner math in getNextSample
            // while (phaseAccumulators[i] < 0.0f) {
            //     phaseAccumulators[i] += 1.0f;
            // }
        }
        
        // 2. Look up the required pitch and time scale
        updateSynthesisParameters();
        
        // 3. ADSR State 
        float current_volume = envelope.getCurrentAmplitude();
        envelope.noteOn(current_volume); 
        nextNoteTimeDiff = time_to_next_note;
        is_active.store(true);
        
        // 4. Retrigger Logic (Kept for Input Smoother Compatibility)
        float zc_start_amp = 0.0f; // Kept for logging compatibility
        bool isHotRetrigger = nextNoteTimeDiff.has_value() && 
                              nextNoteTimeDiff.value() < TUNING_HOT_RETRIGGER_THRESHOLD_SEC &&
                              nextNoteTimeDiff.value() > 0.0;

        if (isHotRetrigger) {
            isColdStart.store(false); 
            fadeSampleCounter = 0;
            m_FADE_SAMPLES = 1; 
        } else {
            isColdStart.store(true); 
            fadeSampleCounter = 0;
            m_FADE_SAMPLES = TUNING_SMOOTHER_FADE_SAMPLES;
        }
        
        #if AUDIO_DEBUG_LOGGING
        std::string action = isHotRetrigger ? "NoteOn_ZC_Hot" : "NoteOn_Parabolic_Cold";
        timeline_logs.push_back({
            getCurrentTimeMs(synthesisPositionSamples), 
            m_note_name, 
            action,
            envelope.getCurrentAmplitude(), 0.0f, (size_t)synthesisPositionSamples, zc_start_amp, m_FADE_SAMPLES
        });
        #endif
    }



    // inline float getNextSample(long long total_samples_processed) {
    //     if (!model_ptr || (!is_active.load() && !isReleaseSmoothingActive.load())) return 0.0f; 

    //     // 1. End-of-sample check logic (Trigger ADSR Release if end of model reached)
    //     if (synthesisPositionSamples >= (long long)(model_ptr->durationSeconds * SAMPLE_RATE) && 
    //         envelope.currentState != ADSREnvelope::Release && 
    //         envelope.currentState != ADSREnvelope::Off) 
    //     {
    //         noteOff();
    //     }
        
    //     // Advance and Get Overall Amplitude
    //     float overall_amplitude = envelope.getNextAmplitude(); 
        
    //     // If envelope is off AND voice is not being stolen, deactivate and exit
    //     if (envelope.currentState == ADSREnvelope::Off && !isReleaseSmoothingActive.load()) {
    //         #if AUDIO_DEBUG_LOGGING
    //         timeline_logs.push_back({getCurrentTimeMs(total_samples_processed), m_note_name, "VOICE_DEACTIVATED", envelope.getCurrentAmplitude(), 0.0f, (size_t)synthesisPositionSamples, 0.0f, 0, "ADSR Off Complete", 0.0f});
    //         #endif
    //         is_active.store(false);
    //         return 0.0f;
    //     }
        
    //     // 2. Synthesis and Partial Tracking (The O(M) Loop - PHASE TRACKING IMPLEMENTATION)
    //     float mixed_sample = 0.0f;
        
    //     float analysis_pos = synthesisPositionSamples * synthesisTimeScale;
    //     int analysis_index = (int)std::floor(analysis_pos);
    //     int next_analysis_index = std::min(analysis_index + 1, ANALYSIS_POINTS - 1);
    //     float alpha = analysis_pos - (float)analysis_index; // Fractional part for interpolation 
        
    //     // Approximate number of samples between analysis frames (The "Hop Size")
    //     const float SAMPLES_PER_ANALYSIS_STEP = 1.0f / synthesisTimeScale;

    //     for (int i = 0; i < MAX_HARMONICS; ++i) {
    //         const PartialData& partial = model_ptr->partials[i];
            
    //         if (partial.frequencyRatio > 0.0f) { 
    //             // Linearly interpolate amplitude
    //             float amp1 = partial.amplitudeEnvelope[analysis_index];
    //             float amp2 = partial.amplitudeEnvelope[next_analysis_index];
    //             float harmonic_amplitude = amp1 + (amp2 - amp1) * alpha;

    //             // --- PHASE TRACKING (The Fix for Metallic Noise/Clacks) ---
                
    //             // 1. Nominal Frequency Increment (based on the expected harmonic frequency)
    //             float nominal_frequency = currentFundamentalFrequency * partial.frequencyRatio;
    //             float nominal_increment = nominal_frequency / (float)SAMPLE_RATE; // In cycles (0 to 1)

    //             // 2. Target Phase Interpolation (in normalized cycles)
    //             // Phase must be converted from radians [-PI, PI] to normalized cycle [0.0, 1.0)
    //             float target_phase_norm = partial.phaseEnvelope[analysis_index] / (2.0f * M_PI);
    //             float next_target_phase_norm = partial.phaseEnvelope[next_analysis_index] / (2.0f * M_PI);
                
    //             // Simple linear interpolation of the phase reference point
    //             float interpolated_target_phase = target_phase_norm + (next_target_phase_norm - target_phase_norm) * alpha;
                
    //             // 3. Phase Error Calculation
    //             float phase_error = interpolated_target_phase - phaseAccumulators[i];

    //             // Critical Step: Wrap the error to [-0.5, 0.5] cycles. 
    //             // This finds the shortest distance to the target phase, preventing 1-cycle jumps.
    //             if (phase_error > 0.5f) {
    //                 phase_error -= 1.0f;
    //             } else if (phase_error < -0.5f) {
    //                 phase_error += 1.0f;
    //             }
                
    //             // 4. Phase Correction/Frequency Shift
    //             // The error is distributed as a frequency shift over the hop length.
    //             float phase_correction_increment = phase_error / SAMPLES_PER_ANALYSIS_STEP;
                
    //             // 5. Update Phase Accumulator
    //             phaseAccumulators[i] += nominal_increment + phase_correction_increment;
                
    //             // 6. Wrap Phase Accumulator [0.0, 1.0)
    //             if (phaseAccumulators[i] >= 1.0f) {
    //                 phaseAccumulators[i] -= 1.0f; 
    //             } else if (phaseAccumulators[i] < 0.0f) {
    //                 phaseAccumulators[i] += 1.0f; 
    //             }
                
    //             // Final Synthesis (uses the stable phase accumulator)
    //             float sample = std::sin(phaseAccumulators[i] * 2.0f * M_PI);
    //             mixed_sample += sample * harmonic_amplitude;
    //         }
    //     }
        
    //     // 3. Position Advance
    //     synthesisPositionSamples++; 
        
    //     // --- Input Click Prevention (Cubic Ease-In) ---
    //     bool isStarting = isColdStart.load(); // Reload flag

    //     if (isStarting && fadeSampleCounter < m_FADE_SAMPLES) {
    //         float i = (float)fadeSampleCounter;
    //         float N = (float)m_FADE_SAMPLES;
            
    //         // Cubic Ease-In Ramp: x^3
    //         float x = i / N; 
    //         float fade_multiplier = x * x * x; 
            
    //         overall_amplitude = overall_amplitude * fade_multiplier; // Apply to ADSR output
    //         fadeSampleCounter++;
            
    //         if (fadeSampleCounter >= m_FADE_SAMPLES) {
    //             isColdStart.store(false);
    //         }
    //     } 
    //     // --- END INPUT CLICK PREVENTION ---
        
    //     // --- Release Phase Smoother (Anti-Click Fade-Out for Stealing ONLY) ---
    //     if (isReleaseSmoothingActive.load() && releaseSmootherCounter < R_SMOOTH_SAMPLES) {
    //         float i = (float)releaseSmootherCounter;
    //         float N = (float)R_SMOOTH_SAMPLES;
            
    //         // Cubic Ease-Out Ramp: 1 - (1 - x)^3. 
    //         float x = i / N; 
    //         float fade_out_multiplier = 1.0f - (x * x * x); 
            
    //         overall_amplitude = overall_amplitude * fade_out_multiplier; // Apply to ADSR output
    //         releaseSmootherCounter++;
            
    //         if (releaseSmootherCounter >= R_SMOOTH_SAMPLES) {
    //             #if AUDIO_DEBUG_LOGGING
    //             timeline_logs.push_back({getCurrentTimeMs(total_samples_processed), m_note_name, "VOICE_STOLEN_COMPLETE", overall_amplitude, 0.0f, (size_t)synthesisPositionSamples, 0.0f, 0, "Stealing Fade Complete", 0.0f});
    //             #endif
    //             isReleaseSmoothingActive.store(false);
    //             is_active.store(false); 
    //         }
    //     }
    //     // --- END RELEASE SMOOTHER ---

    //     // 4. Final Output Calculation
    //     // Normalize by the max number of harmonics and apply ADSR/Smoother output
    //     float output_sample = (mixed_sample / (float)MAX_HARMONICS) * overall_amplitude;
        
    //     // =========================================================================
    //     // === LOW NOTE VOLUME COMPENSATION (PER-VOICE FIX)
    //     // =========================================================================

    //     // float gain_factor = 1.0f;
    //     // float freq = currentFundamentalFrequency;

    //     // if (freq < LOW_NOTE_FREQ_THRESHOLD && freq > 0.0f) {
    //     //     // Calculate normalized distance: 0.0 at threshold, 1.0 at 0 Hz
    //     //     float normalized_dist = (LOW_NOTE_FREQ_THRESHOLD - freq) / LOW_NOTE_FREQ_THRESHOLD;
    //     //     normalized_dist = std::clamp(normalized_dist, 0.0f, 1.0f);
            
    //     //     // Interpolate the gain: 1.0f + (0.5f * normalized_dist)
    //     //     gain_factor = 1.0f + (LOW_NOTE_GAIN_MAX - 1.0f) * normalized_dist;
    //     // }

    //     // output_sample *= gain_factor; // Apply the frequency-dependent gain

    //     return output_sample;
    // }
    inline float getNextSample(long long total_samples_processed) {
        if (!model_ptr || (!is_active.load() && !isReleaseSmoothingActive.load())) return 0.0f;

        // 1. End-of-sample check logic
        if (synthesisPositionSamples >= (long long)(model_ptr->durationSeconds * SAMPLE_RATE) &&
            envelope.currentState != ADSREnvelope::Release &&
            envelope.currentState != ADSREnvelope::Off)
        {
            noteOff();
        }

        // Advance and Get Overall Amplitude (ADSR State)
        float overall_amplitude = envelope.getNextAmplitude();

        // If envelope is off AND voice is not being stolen, deactivate and exit
        if (envelope.currentState == ADSREnvelope::Off && !isReleaseSmoothingActive.load()) {
            #if AUDIO_DEBUG_LOGGING
            // ... (logging)
            #endif
            is_active.store(false);
            return 0.0f;
        }

        // =================================================================================
        // >>> 2. Synthesis and Partial Tracking (AVX-Optimized Loop) <<<
        // =================================================================================

        // Accumulator for the final mixed sample (8 floats in parallel)
        __m256 mixed_sample_simd = _mm256_setzero_ps(); 

        // --- Prepare Interpolation Factors (Non-SIMD) ---
        float analysis_pos = synthesisPositionSamples * synthesisTimeScale;
        int analysis_index = (int)std::floor(analysis_pos);
        int next_analysis_index = std::min(analysis_index + 1, ANALYSIS_POINTS - 1);
        float alpha = analysis_pos - (float)analysis_index; // Fractional part

        // --- Prepare Analysis Constants ---
        const float SAMPLES_PER_ANALYSIS_STEP = 1.0f / synthesisTimeScale;

        // --- Prepare AVX-F (Float) Constants (Vectors of 8 Floats) ---
        const __m256 PIVOT_ONE_MINUS_ALPHA = _mm256_set1_ps(1.0f - alpha);
        const __m256 PIVOT_ALPHA = _mm256_set1_ps(alpha);
        const __m256 PIVOT_FREQ = _mm256_set1_ps(currentFundamentalFrequency);
        const __m256 PIVOT_INV_SR = _mm256_set1_ps(INV_SAMPLE_RATE);
        

        const __m256 PIVOT_INV_2PI = _mm256_set1_ps(INV_2PI);
        const __m256 PIVOT_2PI = _mm256_set1_ps(2.0f * M_PI); // For final radian conversion of the float result
        // PIVOT_0_5, PIVOT_ONE, etc., are not strictly needed in the final synthesis but can be added if required elsewhere.

        // --- Prepare AVX-D (Double) Constants (Vectors of 4 Doubles) ---
        const double INV_SAMPLES_PER_STEP_D = 1.0 / SAMPLES_PER_ANALYSIS_STEP;
        const double TWO_PI_D = 2.0 * M_PI;

        const double INV_SAMPLE_RATE_D = 1.0 / (double)SAMPLE_RATE;
        
        const __m256d PIVOT_INV_SR_D = _mm256_set1_pd(INV_SAMPLE_RATE_D); // <-- FROM PREVIOUS FIX

        const __m256d PIVOT_INV_SAMPLES_PER_STEP_SIMD_D = _mm256_set1_pd(INV_SAMPLES_PER_STEP_D);
        // const __m256d PIVOT_2PI_D = _mm256_set1_pd(TWO_PI_D);
        const __m256d PIVOT_ONE_D = _mm256_set1_pd(1.0);

        const __m256d PIVOT_ALPHA_D = _mm256_set1_pd((double)alpha); 
        const __m256d PIVOT_ONE_MINUS_ALPHA_D = _mm256_set1_pd(1.0 - (double)alpha);

#if USE_SIMD_SOA_MODEL
        // --- Use the SIMD-Optimized Logic (Double-Precision Interpolation) ---
        const SimdPartialModel* simd_model = static_cast<const SimdPartialModel*>(model_ptr); 
        
        for (int i = 0; i < MAX_HARMONICS; i += 8) {

            // ----------------------------------------------------------------------
            // A. Load Phase Accumulators (CRITICAL: Load as 2x __m256d)
            // ----------------------------------------------------------------------
            __m256d phase_acc_d_1 = _mm256_loadu_pd(&phaseAccumulators[i]);      // Partials i+0 to i+3
            __m256d phase_acc_d_2 = _mm256_loadu_pd(&phaseAccumulators[i + 4]);  // Partials i+4 to i+7

            // ----------------------------------------------------------------------
            // B. Load All Data (Fast contiguous load - SoA advantage)
            // ----------------------------------------------------------------------
            
            // Load 8-float chunks of data from the SimdPartialModel (SoA layout)
            __m256 all_amps1   = _mm256_load_ps(&simd_model->frame_amplitudes[analysis_index][i]);
            __m256 all_amps2   = _mm256_load_ps(&simd_model->frame_amplitudes[next_analysis_index][i]);
            __m256 all_phases1 = _mm256_load_ps(&simd_model->frame_phases[analysis_index][i]);
            __m256 all_phases2 = _mm256_load_ps(&simd_model->frame_phases[next_analysis_index][i]);
            __m256 all_freqs   = _mm256_load_ps(&simd_model->all_freq_ratios[i]);

            // Interpolate Amplitudes (Float is fine for amplitude)
            __m256 harmonic_amplitude = _mm256_add_ps(
                _mm256_mul_ps(all_amps1, PIVOT_ONE_MINUS_ALPHA),
                _mm256_mul_ps(all_amps2, PIVOT_ALPHA) 
            );
            
            // ----------------------------------------------------------------------
            // C. CRITICAL: Convert Phase/Freq data to Double PRECISION (D) for core math
            // ----------------------------------------------------------------------

            // Convert Low 4 (i to i+3)
            __m256d phase1_d_1 = _mm256_cvtps_pd(_mm256_castps256_ps128(all_phases1));
            __m256d phase2_d_1 = _mm256_cvtps_pd(_mm256_castps256_ps128(all_phases2));
            __m256d freq_ratio_d_1 = _mm256_cvtps_pd(_mm256_castps256_ps128(all_freqs));
            
            // Convert High 4 (i+4 to i+7)
            __m256d phase1_d_2 = _mm256_cvtps_pd(_mm256_extractf128_ps(all_phases1, 1));
            __m256d phase2_d_2 = _mm256_cvtps_pd(_mm256_extractf128_ps(all_phases2, 1));
            __m256d freq_ratio_d_2 = _mm256_cvtps_pd(_mm256_extractf128_ps(all_freqs, 1));

            // Interpolate Phases in Double Precision (Fixed syntax to avoid C2660)
            
            // --- Set 1 Phase Interpolation (i to i+3) ---
            __m256d term1_1 = _mm256_mul_pd(phase1_d_1, PIVOT_ONE_MINUS_ALPHA_D);
            __m256d term2_1 = _mm256_mul_pd(phase2_d_1, PIVOT_ALPHA_D);
            __m256d target_phase_norm_d_1 = _mm256_add_pd(term1_1, term2_1); 
            
            // --- Set 2 Phase Interpolation (i+4 to i+7) ---
            __m256d term1_2 = _mm256_mul_pd(phase1_d_2, PIVOT_ONE_MINUS_ALPHA_D);
            __m256d term2_2 = _mm256_mul_pd(phase2_d_2, PIVOT_ALPHA_D);
            __m256d target_phase_norm_d_2 = _mm256_add_pd(term1_2, term2_2); 

            // ----------------------------------------------------------------------
            // D. Phase Tracking Calculation (Pure Double Precision - Matches AoS logic)
            // ----------------------------------------------------------------------
            
            // --- Set 1 (i to i+3) ---
            __m256d nominal_frequency_d_1 = _mm256_mul_pd(_mm256_set1_pd(currentFundamentalFrequency), freq_ratio_d_1);
            __m256d nominal_increment_d_1 = _mm256_mul_pd(nominal_frequency_d_1, PIVOT_INV_SR_D); 
            
            // Phase Error Calculation & Wrap
            __m256d phase_error_d_1 = _mm256_sub_pd(target_phase_norm_d_1, phase_acc_d_1);
            __m256d rounded_error_d_1 = _mm256_round_pd(phase_error_d_1, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
            phase_error_d_1 = _mm256_sub_pd(phase_error_d_1, rounded_error_d_1);

            // Phase Correction & Update Accumulator
            __m256d phase_correction_increment_d_1 = _mm256_mul_pd(phase_error_d_1, PIVOT_INV_SAMPLES_PER_STEP_SIMD_D);
            phase_acc_d_1 = _mm256_add_pd(phase_acc_d_1, nominal_increment_d_1);
            phase_acc_d_1 = _mm256_add_pd(phase_acc_d_1, phase_correction_increment_d_1);
            
            // Phase Accumulator Wrap to [0.0, 1.0)
            phase_acc_d_1 = _mm256_sub_pd(phase_acc_d_1, _mm256_floor_pd(phase_acc_d_1));

            // --- Set 2 (i+4 to i+7) ---
            __m256d nominal_frequency_d_2 = _mm256_mul_pd(_mm256_set1_pd(currentFundamentalFrequency), freq_ratio_d_2);
            __m256d nominal_increment_d_2 = _mm256_mul_pd(nominal_frequency_d_2, PIVOT_INV_SR_D); 

            // Phase Error Calculation & Wrap
            __m256d phase_error_d_2 = _mm256_sub_pd(target_phase_norm_d_2, phase_acc_d_2);
            __m256d rounded_error_d_2 = _mm256_round_pd(phase_error_d_2, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
            phase_error_d_2 = _mm256_sub_pd(phase_error_d_2, rounded_error_d_2);

            // Phase Correction & Update Accumulator
            __m256d phase_correction_increment_d_2 = _mm256_mul_pd(phase_error_d_2, PIVOT_INV_SAMPLES_PER_STEP_SIMD_D);
            phase_acc_d_2 = _mm256_add_pd(phase_acc_d_2, nominal_increment_d_2);
            phase_acc_d_2 = _mm256_add_pd(phase_acc_d_2, phase_correction_increment_d_2);
            
            // Phase Accumulator Wrap to [0.0, 1.0)
            phase_acc_d_2 = _mm256_sub_pd(phase_acc_d_2, _mm256_floor_pd(phase_acc_d_2));


            // Store back the double-precision phase accumulators
            _mm256_storeu_pd(&phaseAccumulators[i], phase_acc_d_1);
            _mm256_storeu_pd(&phaseAccumulators[i + 4], phase_acc_d_2);

            // ----------------------------------------------------------------------
            // E. Final Synthesis (Uses AVX-D P-SIN and combines)
            // ----------------------------------------------------------------------
            
            // Convert normalized phase [0.0, 1.0) to Radian Angle [0.0, 2PI]
            __m256d phase_rad_d_1 = _mm256_mul_pd(phase_acc_d_1, PIVOT_2PI_D);
            __m256d phase_rad_d_2 = _mm256_mul_pd(phase_acc_d_2, PIVOT_2PI_D);
            
            // Normalize Radian Angle to [-PI, PI] for the P-SIN function
            __m256d compare_1 = _mm256_cmp_pd(phase_rad_d_1, PIVOT_PI_D, _CMP_GT_OS);
            __m256d compare_2 = _mm256_cmp_pd(phase_rad_d_2, PIVOT_PI_D, _CMP_GT_OS);

            __m256d sin_input_1 = _mm256_sub_pd(phase_rad_d_1, _mm256_and_pd(compare_1, PIVOT_2PI_D));
            __m256d sin_input_2 = _mm256_sub_pd(phase_rad_d_2, _mm256_and_pd(compare_2, PIVOT_2PI_D));
            
            // Run the fast polynomial sine approximation (AVX-D)
            __m256d sample_d_1 = fast_avx_sin_d(sin_input_1);
            __m256d sample_d_2 = fast_avx_sin_d(sin_input_2);
            
            // Convert AVX-D sample back to AVX-F
            __m128 sample_f_1 = _mm256_cvtpd_ps(sample_d_1); 
            __m128 sample_f_2 = _mm256_cvtpd_ps(sample_d_2); 

            __m256 sin_samples = _mm256_insertf128_ps(_mm256_castps128_ps256(sample_f_1), sample_f_2, 1);
            
            // Apply amplitude (using the 8-float amplitude vector) and accumulate
            mixed_sample_simd = _mm256_add_ps(
                mixed_sample_simd, 
                _mm256_mul_ps(sin_samples, harmonic_amplitude)
            );
        }
        // Horizontal reduction (sum the 8 partials)
        // float mixed_sample = _mm256_reduce_add_ps(mixed_sample_simd);
 





#else
        // Loop in steps of 8 (AVX processes 8 partials at once)
        for (int i = 0; i < MAX_HARMONICS; i += 8) {

            // ----------------------------------------------------------------------
            // A. Load Phase Accumulators (CRITICAL: Load as 2x __m256d (4 doubles each))
            // ----------------------------------------------------------------------
            __m256d phase_acc_d_1 = _mm256_loadu_pd(&phaseAccumulators[i]);      // Partials i+0 to i+3
            __m256d phase_acc_d_2 = _mm256_loadu_pd(&phaseAccumulators[i + 4]);  // Partials i+4 to i+7

            // ----------------------------------------------------------------------
            // B. Load Data & Amplitude Interpolation (FLOAT AVX)
            // ----------------------------------------------------------------------
            __m256 amp1, amp2, harmonic_amplitude;
            __m256 freq_ratio;
            __m256 target_phase_norm, next_target_phase_norm;
            __m256 interpolated_target_phase;

            // Load partial data (Remains as __m256 setr_ps)
            amp1 = _mm256_setr_ps(
                model_ptr->partials[i+0].amplitudeEnvelope[analysis_index], model_ptr->partials[i+1].amplitudeEnvelope[analysis_index], 
                model_ptr->partials[i+2].amplitudeEnvelope[analysis_index], model_ptr->partials[i+3].amplitudeEnvelope[analysis_index],
                model_ptr->partials[i+4].amplitudeEnvelope[analysis_index], model_ptr->partials[i+5].amplitudeEnvelope[analysis_index], 
                model_ptr->partials[i+6].amplitudeEnvelope[analysis_index], model_ptr->partials[i+7].amplitudeEnvelope[analysis_index]
            );
            amp2 = _mm256_setr_ps(
                model_ptr->partials[i+0].amplitudeEnvelope[next_analysis_index], model_ptr->partials[i+1].amplitudeEnvelope[next_analysis_index], 
                model_ptr->partials[i+2].amplitudeEnvelope[next_analysis_index], model_ptr->partials[i+3].amplitudeEnvelope[next_analysis_index],
                model_ptr->partials[i+4].amplitudeEnvelope[next_analysis_index], model_ptr->partials[i+5].amplitudeEnvelope[next_analysis_index], 
                model_ptr->partials[i+6].amplitudeEnvelope[next_analysis_index], model_ptr->partials[i+7].amplitudeEnvelope[next_analysis_index]
            );
            freq_ratio = _mm256_setr_ps(
                model_ptr->partials[i+0].frequencyRatio, model_ptr->partials[i+1].frequencyRatio, model_ptr->partials[i+2].frequencyRatio, model_ptr->partials[i+3].frequencyRatio,
                model_ptr->partials[i+4].frequencyRatio, model_ptr->partials[i+5].frequencyRatio, model_ptr->partials[i+6].frequencyRatio, model_ptr->partials[i+7].frequencyRatio
            );
            target_phase_norm = _mm256_setr_ps(
                model_ptr->partials[i+0].phaseEnvelope[analysis_index], model_ptr->partials[i+1].phaseEnvelope[analysis_index], model_ptr->partials[i+2].phaseEnvelope[analysis_index], model_ptr->partials[i+3].phaseEnvelope[analysis_index],
                model_ptr->partials[i+4].phaseEnvelope[analysis_index], model_ptr->partials[i+5].phaseEnvelope[analysis_index], model_ptr->partials[i+6].phaseEnvelope[analysis_index], model_ptr->partials[i+7].phaseEnvelope[analysis_index]
            );
            next_target_phase_norm = _mm256_setr_ps(
                model_ptr->partials[i+0].phaseEnvelope[next_analysis_index], model_ptr->partials[i+1].phaseEnvelope[next_analysis_index], model_ptr->partials[i+2].phaseEnvelope[next_analysis_index], model_ptr->partials[i+3].phaseEnvelope[next_analysis_index],
                model_ptr->partials[i+4].phaseEnvelope[next_analysis_index], model_ptr->partials[i+5].phaseEnvelope[next_analysis_index], model_ptr->partials[i+6].phaseEnvelope[next_analysis_index], model_ptr->partials[i+7].phaseEnvelope[next_analysis_index]
            );

            // Calculate interpolated amplitude
            harmonic_amplitude = _mm256_add_ps(
                _mm256_mul_ps(amp1, PIVOT_ONE_MINUS_ALPHA), 
                _mm256_mul_ps(amp2, PIVOT_ALPHA)
            );

            // C. Nominal Frequency Increment (FLOAT AVX)
            __m256 nominal_freq = _mm256_mul_ps(PIVOT_FREQ, freq_ratio);
            __m256 nominal_increment = _mm256_mul_ps(nominal_freq, PIVOT_INV_SR);
            
            // D. Target Phase Interpolation (FLOAT AVX)
            target_phase_norm = _mm256_mul_ps(target_phase_norm, PIVOT_INV_2PI);
            next_target_phase_norm = _mm256_mul_ps(next_target_phase_norm, PIVOT_INV_2PI);
            
            interpolated_target_phase = _mm256_add_ps(
                _mm256_mul_ps(target_phase_norm, PIVOT_ONE_MINUS_ALPHA), 
                _mm256_mul_ps(next_target_phase_norm, PIVOT_ALPHA)
            );

            // // ----------------------------------------------------------------------
            // // --- CRITICAL SWITCH TO DOUBLE PRECISION FOR PHASE ACCUMULATION ---
            // // ----------------------------------------------------------------------

            // // Convert the 8 single-precision float results to 8 double-precision vectors
            // __m256d nominal_increment_d_1 = _mm256_cvtps_pd(_mm256_castps256_ps128(nominal_increment));         // Convert low 4 floats (i to i+3)
            // __m256d nominal_increment_d_2 = _mm256_cvtps_pd(_mm256_extractf128_ps(nominal_increment, 1));     // Convert high 4 floats (i+4 to i+7)
            
            // __m256d interpolated_target_phase_d_1 = _mm256_cvtps_pd(_mm256_castps256_ps128(interpolated_target_phase));
            // __m256d interpolated_target_phase_d_2 = _mm256_cvtps_pd(_mm256_extractf128_ps(interpolated_target_phase, 1));


            // // E. Phase Error Calculation (AVX-D)
            // __m256d phase_error_d_1 = _mm256_sub_pd(interpolated_target_phase_d_1, phase_acc_d_1);
            // __m256d phase_error_d_2 = _mm256_sub_pd(interpolated_target_phase_d_2, phase_acc_d_2);

            // // AVX-D Phase Error Wrap (Error to [-0.5, 0.5])
            // __m256d rounded_error_d_1 = _mm256_round_pd(phase_error_d_1, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
            // __m256d rounded_error_d_2 = _mm256_round_pd(phase_error_d_2, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
            // phase_error_d_1 = _mm256_sub_pd(phase_error_d_1, rounded_error_d_1);
            // phase_error_d_2 = _mm256_sub_pd(phase_error_d_2, rounded_error_d_2);

            // // F. Phase Correction (AVX-D)
            // __m256d phase_correction_increment_d_1 = _mm256_mul_pd(phase_error_d_1, PIVOT_INV_SAMPLES_PER_STEP_SIMD_D);
            // __m256d phase_correction_increment_d_2 = _mm256_mul_pd(phase_error_d_2, PIVOT_INV_SAMPLES_PER_STEP_SIMD_D);
            
            // // G. Update Phase Accumulator (CRITICAL: High-precision addition)
            // __m256d next_phase_acc_d_1 = _mm256_add_pd(phase_acc_d_1, nominal_increment_d_1);
            // next_phase_acc_d_1 = _mm256_add_pd(next_phase_acc_d_1, phase_correction_increment_d_1);

            // __m256d next_phase_acc_d_2 = _mm256_add_pd(phase_acc_d_2, nominal_increment_d_2);
            // next_phase_acc_d_2 = _mm256_add_pd(next_phase_acc_d_2, phase_correction_increment_d_2);
            
            // // AVX-D Phase Accumulator Wrap to [0.0, 1.0)
            // __m256d floored_acc_d_1 = _mm256_floor_pd(next_phase_acc_d_1);
            // __m256d floored_acc_d_2 = _mm256_floor_pd(next_phase_acc_d_2);
            // phase_acc_d_1 = _mm256_sub_pd(next_phase_acc_d_1, floored_acc_d_1);
            // phase_acc_d_2 = _mm256_sub_pd(next_phase_acc_d_2, floored_acc_d_2);
            
            // // Store updated Phase Accumulators (back to the double array)
            // _mm256_storeu_pd(&phaseAccumulators[i], phase_acc_d_1);
            // _mm256_storeu_pd(&phaseAccumulators[i + 4], phase_acc_d_2);

            // // ----------------------------------------------------------------------
            // // --- Switch Back to Single Precision for Final Synthesis ---
            // // ----------------------------------------------------------------------

            // // H. Final Synthesis (Convert Phase Accumulator back to Radians/Float for std::sin())
            // // 1. Convert normalized phase [0, 1) to radians [0, 2*PI) (AVX-D)
            // __m256d radian_phase_d_1 = _mm256_mul_pd(phase_acc_d_1, PIVOT_2PI_D);
            // __m256d radian_phase_d_2 = _mm256_mul_pd(phase_acc_d_2, PIVOT_2PI_D);
            
            // // 2. Convert 4 doubles to 4 floats (AVX-F)
            // __m128 radian_phase_f_low = _mm256_cvtpd_ps(radian_phase_d_1);
            // __m128 radian_phase_f_high = _mm256_cvtpd_ps(radian_phase_d_2);
            
            // // 3. Combine the 8 floats back into one 8-float AVX vector
            // __m256 radian_phase_f = _mm256_insertf128_ps(_mm256_castps128_ps256(radian_phase_f_low), radian_phase_f_high, 1);
            
            // // *** SLOW STEP: Extract and run cmath::sin on 8 elements ***
            // float radian_buffer[8];
            // _mm256_storeu_ps(radian_buffer, radian_phase_f);
            
            // float samples[8];
            // for(int j = 0; j < 8; ++j) {
            //     samples[j] = std::sin(radian_buffer[j]); 
            // }
            
            // // I. Load Sin Samples and Mix (FLOAT AVX)
            // __m256 sin_samples = _mm256_loadu_ps(samples);
            
            // // mixed_sample_simd += sin_samples * harmonic_amplitude
            // mixed_sample_simd = _mm256_add_ps(
            //     mixed_sample_simd, 
            //     _mm256_mul_ps(sin_samples, harmonic_amplitude)
            // );
            // ----------------------------------------------------------------------
            // --- CRITICAL SWITCH TO DOUBLE PRECISION FOR PHASE ACCUMULATION ---
            // ----------------------------------------------------------------------

            // Convert the 8 single-precision float results to 8 double-precision vectors
            __m256d nominal_increment_d_1 = _mm256_cvtps_pd(_mm256_castps256_ps128(nominal_increment));  // Convert low 4 floats (i to i+3)
            __m256d nominal_increment_d_2 = _mm256_cvtps_pd(_mm256_extractf128_ps(nominal_increment, 1));   // Convert high 4 floats (i+4 to i+7)
            
            __m256d interpolated_target_phase_d_1 = _mm256_cvtps_pd(_mm256_castps256_ps128(interpolated_target_phase));
            __m256d interpolated_target_phase_d_2 = _mm256_cvtps_pd(_mm256_extractf128_ps(interpolated_target_phase, 1));


            // E. Phase Error Calculation (AVX-D)
            __m256d phase_error_d_1 = _mm256_sub_pd(interpolated_target_phase_d_1, phase_acc_d_1);
            __m256d phase_error_d_2 = _mm256_sub_pd(interpolated_target_phase_d_2, phase_acc_d_2);

            // AVX-D Phase Error Wrap (Error to [-0.5, 0.5])
            __m256d rounded_error_d_1 = _mm256_round_pd(phase_error_d_1, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
            __m256d rounded_error_d_2 = _mm256_round_pd(phase_error_d_2, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
            phase_error_d_1 = _mm256_sub_pd(phase_error_d_1, rounded_error_d_1);
            phase_error_d_2 = _mm256_sub_pd(phase_error_d_2, rounded_error_d_2);

            // F. Phase Correction (AVX-D)
            __m256d phase_correction_increment_d_1 = _mm256_mul_pd(phase_error_d_1, PIVOT_INV_SAMPLES_PER_STEP_SIMD_D);
            __m256d phase_correction_increment_d_2 = _mm256_mul_pd(phase_error_d_2, PIVOT_INV_SAMPLES_PER_STEP_SIMD_D);
            
            // G. Update Phase Accumulator (CRITICAL: High-precision addition)
            __m256d next_phase_acc_d_1 = _mm256_add_pd(phase_acc_d_1, nominal_increment_d_1);
            next_phase_acc_d_1 = _mm256_add_pd(next_phase_acc_d_1, phase_correction_increment_d_1);

            __m256d next_phase_acc_d_2 = _mm256_add_pd(phase_acc_d_2, nominal_increment_d_2);
            next_phase_acc_d_2 = _mm256_add_pd(next_phase_acc_d_2, phase_correction_increment_d_2);
            
            // AVX-D Phase Accumulator Wrap to [0.0, 1.0)
            __m256d floored_acc_d_1 = _mm256_floor_pd(next_phase_acc_d_1);
            __m256d floored_acc_d_2 = _mm256_floor_pd(next_phase_acc_d_2);
            phase_acc_d_1 = _mm256_sub_pd(next_phase_acc_d_1, floored_acc_d_1);
            phase_acc_d_2 = _mm256_sub_pd(next_phase_acc_d_2, floored_acc_d_2);
            
            // Store updated Phase Accumulators (back to the double array)
            _mm256_storeu_pd(&phaseAccumulators[i], phase_acc_d_1);
            _mm256_storeu_pd(&phaseAccumulators[i + 4], phase_acc_d_2);

            // ----------------------------------------------------------------------
            // --- H. Final Synthesis (Uses AVX-D P-SIN) ---
            // ----------------------------------------------------------------------
            // Convert normalized phase [0.0, 1.0) to Radian Angle [0.0, 2PI]
            __m256d phase_rad_d_1 = _mm256_mul_pd(phase_acc_d_1, PIVOT_2PI_D);
            __m256d phase_rad_d_2 = _mm256_mul_pd(phase_acc_d_2, PIVOT_2PI_D);
            
            // Normalize Radian Angle to [-PI, PI] for the P-SIN function
            // We subtract 2PI from angles > PI.
            __m256d compare_1 = _mm256_cmp_pd(phase_rad_d_1, PIVOT_PI_D, _CMP_GT_OS);
            __m256d compare_2 = _mm256_cmp_pd(phase_rad_d_2, PIVOT_PI_D, _CMP_GT_OS);

            __m256d sin_input_1 = _mm256_sub_pd(phase_rad_d_1, _mm256_and_pd(compare_1, PIVOT_2PI_D));
            __m256d sin_input_2 = _mm256_sub_pd(phase_rad_d_2, _mm256_and_pd(compare_2, PIVOT_2PI_D));

            // 1. Run the fast polynomial sine approximation (AVX-D)
            __m256d sample_d_1 = fast_avx_sin_d(sin_input_1);
            __m256d sample_d_2 = fast_avx_sin_d(sin_input_2);
            
            // 2. Convert AVX-D sample back to AVX-F
            __m128 sample_f_1 = _mm256_cvtpd_ps(sample_d_1);
            __m128 sample_f_2 = _mm256_cvtpd_ps(sample_d_2);

            // Recombine the two __m128 results into one __m256 (sample_f)
            __m256 sin_samples = _mm256_insertf128_ps(_mm256_castps128_ps256(sample_f_1), sample_f_2, 1);

            // Apply amplitude and accumulate
            mixed_sample_simd = _mm256_add_ps(
                mixed_sample_simd, 
                _mm256_mul_ps(sin_samples, harmonic_amplitude)
            );
        }
        
#endif // USE_SIMD_SOA_MODEL

        // // --- 3. Final Summation (Horizontal Summation: Sum the 8 floats into one) ---
        // float mixed_sample;
        
        // // AVX Horizontal Sum (4-element sum + 2-element sum + final scalar sum)
        // __m256 sum256 = mixed_sample_simd;
        // __m128 sum128 = _mm_add_ps(_mm256_extractf128_ps(sum256, 1), _mm256_castps256_ps128(sum256));
        // __m128 sum64 = _mm_add_ps(_mm_shuffle_ps(sum128, sum128, _MM_SHUFFLE(1, 0, 3, 2)), sum128);
        // __m128 sum32 = _mm_add_ss(_mm_shuffle_ps(sum64, sum64, _MM_SHUFFLE(0, 0, 0, 0)), sum64);
        // _mm_store_ss(&mixed_sample, sum32); // Extract the result into the float variable
        
        // // 4. Position Advance
        // synthesisPositionSamples++;
        
        // // ------------------------------------------------------------------
        // // --- STEP 2: Input Click Prevention (Cubic Ease-In) ---
        // // NOTE: This applies a multiplier to the SCALAR 'overall_amplitude'
        // // ------------------------------------------------------------------
        // bool isStarting = isColdStart.load(); 
        // if (isStarting && fadeSampleCounter < m_FADE_SAMPLES) {
        //     float i = (float)fadeSampleCounter;
        //     float N = (float)m_FADE_SAMPLES;
            
        //     // Cubic Ease-In Ramp: x^3
        //     float x = i / N; 
        //     float fade_multiplier = x * x * x; 
            
        //     overall_amplitude = overall_amplitude * fade_multiplier; // Apply to ADSR output
        //     fadeSampleCounter++;
            
        //     if (fadeSampleCounter >= m_FADE_SAMPLES) {
        //         isColdStart.store(false);
        //     }
        // } 
        // // --- END INPUT CLICK PREVENTION ---
        
        // // ------------------------------------------------------------------
        // // --- STEP 3: Release Phase Smoother (Anti-Click Fade-Out for Stealing ONLY) ---
        // // NOTE: This also applies a multiplier to the SCALAR 'overall_amplitude'
        // // ------------------------------------------------------------------
        // if (isReleaseSmoothingActive.load() && releaseSmootherCounter < R_SMOOTH_SAMPLES) {
        //     float i = (float)releaseSmootherCounter;
        //     float N = (float)R_SMOOTH_SAMPLES;
            
        //     // Cubic Ease-Out Ramp: 1 - (1 - x)^3. 
        //     float x = i / N; 
        //     float fade_out_multiplier = 1.0f - (x * x * x); 
            
        //     overall_amplitude = overall_amplitude * fade_out_multiplier; // Apply to ADSR output
        //     releaseSmootherCounter++;
            
        //     if (releaseSmootherCounter >= R_SMOOTH_SAMPLES) {
        //         // ... (logging)
        //         isReleaseSmoothingActive.store(false);
        //         is_active.store(false); 
        //     }
        // }
        // // --- END RELEASE SMOOTHER ---

        // // ------------------------------------------------------------------
        // // --- STEP 4: Final Output Calculation ---
        // // ------------------------------------------------------------------
        
        // // Normalize by the max number of harmonics and apply ADSR/Smoother output
        // float inv_max_harmonics = 1.0f / (float)MAX_HARMONICS;
        // float output_sample = mixed_sample * inv_max_harmonics * overall_amplitude;

        // return output_sample;

        // --- 3. Final Summation (Horizontal Summation using the helper function) ---
        float mixed_sample = _mm256_reduce_add_ps(mixed_sample_simd);
        
        // 4. Position Advance
        synthesisPositionSamples++;
        
        // ------------------------------------------------------------------
        // --- STEP 2: Input Click Prevention (Cubic Ease-In) ---
        // ------------------------------------------------------------------
        bool isStarting = isColdStart.load(); 
        if (isStarting && fadeSampleCounter < m_FADE_SAMPLES) {
            float i = (float)fadeSampleCounter;
            float N = (float)m_FADE_SAMPLES;
            
            // Cubic Ease-In Ramp: x^3
            float x = i / N; 
            float fade_multiplier = x * x * x; 
            
            overall_amplitude = overall_amplitude * fade_multiplier; // Apply to ADSR output
            fadeSampleCounter++;
            
            if (fadeSampleCounter >= m_FADE_SAMPLES) {
                isColdStart.store(false);
            }
        } 
        // --- END INPUT CLICK PREVENTION ---
        
        // ------------------------------------------------------------------
        // --- STEP 3: Release Phase Smoother (Anti-Click Fade-Out for Stealing ONLY) ---
        // ------------------------------------------------------------------
        if (isReleaseSmoothingActive.load() && releaseSmootherCounter < R_SMOOTH_SAMPLES) {
            float i = (float)releaseSmootherCounter;
            float N = (float)R_SMOOTH_SAMPLES;
            
            // Cubic Ease-Out Ramp: 1 - (1 - x)^3. 
            float x = i / N; 
            float fade_out_multiplier = 1.0f - (x * x * x); 
            
            overall_amplitude = overall_amplitude * fade_out_multiplier; // Apply to ADSR output
            releaseSmootherCounter++;
            
            if (releaseSmootherCounter >= R_SMOOTH_SAMPLES) {
                // ... (logging)
                isReleaseSmoothingActive.store(false);
                is_active.store(false); 
            }
        }
        // --- END RELEASE SMOOTHER ---

        // ------------------------------------------------------------------
        // --- STEP 4: Final Output Calculation ---
        // ------------------------------------------------------------------
        
        // Normalize by the max number of harmonics and apply ADSR/Smoother output
        float inv_max_harmonics = 1.0f / (float)MAX_HARMONICS;
        float output_sample = mixed_sample * inv_max_harmonics * overall_amplitude;

        return output_sample;
    }




private:
    // --- Data Members (Unchanged) ---
    // private:
    // Conditional Pointer Type: Use AoS model or SoA model
#if USE_SIMD_SOA_MODEL
    const SimdPartialModel* model_ptr = nullptr;
#else
    const SpectralModel* model_ptr ;//= nullptr;
#endif
    // const SpectralModel* model_ptr;
    std::string m_note_name;
    ADSREnvelope envelope;
    size_t position;
    std::atomic<bool> releaseRequested {false};
    std::atomic<bool> isColdStart {false};
    std::atomic<bool> is_active {false};
    std::optional<double> nextNoteTimeDiff = std::nullopt;

    const float DEACTIVATION_THRESHOLD = 0.001f;
    std::atomic<bool> isReleaseSmoothingActive {false};
    size_t releaseSmootherCounter = 0;
    const size_t R_SMOOTH_SAMPLES = TUNING_SMOOTHER_FADE_SAMPLES;
    size_t fadeSampleCounter = 0;
    size_t m_FADE_SAMPLES = TUNING_SMOOTHER_FADE_SAMPLES;
    size_t total_samples_processed = 0;

    // --- Synthesis State Members (Unchanged) ---
    long long synthesisPositionSamples = 0;
    std::array<double, MAX_HARMONICS> phaseAccumulators {};
    float synthesisTimeScale = 0.0f;
    float currentFundamentalFrequency = 0.0f;

    const float INV_SAMPLE_RATE = 1.0f / (float)SAMPLE_RATE;
    const float INV_2PI = 1.0f / (2.0f * M_PI); 
    
    unsigned int randomSeed = 22050;

    std::atomic<bool> isKeyHeld {false};
    std::atomic<bool> isSostenutoLocked {false};

};


// ==========================================================
// >>> 5. OFFLINE LOADING/ANALYSIS FUNCTION DECLARATION <<<
// ==========================================================

using NoteToPathMap = std::unordered_map<std::string, std::string>;




extern bool loadAndAnalyzeWAVs(
    const std::unordered_map<std::string, std::string>& noteToWavPath,
    SampleDataMap& out_spectral_data, 
    std::unordered_map<std::string, PitchInfo>& out_pitch_map
);



// ==========================================================
// >>> THE SPECTRAL ENGINE CARTRIDGE <<<
// Deprecated, never wired into the GameEngine factory, and predates the
// current IMusicEngine (IChannel + IVisualizable) interface. Disabled rather
// than deleted since nothing references it.
// ==========================================================
#if 0
class SpectralEngine : public IMusicEngine {
private:
    SampleDataMap loadedSamples;
    std::array<NoteInstance, MAX_POLYPHONY> voicePool;
    std::array<std::atomic<int>, MAX_POLYPHONY> voiceStatusTracker; 
    std::unordered_map<std::string, int> activeNoteToVoiceIndex;
    std::array<std::atomic<int>, MAX_POLYPHONY> freeVoiceStack;
    std::atomic<int> freeVoiceStackPointer { MAX_POLYPHONY }; 
    std::recursive_mutex engineMutex;

    // --- Pedal Tracking Variables ---
    bool pedalSustain = false;
    bool pedalSostenuto = false;
    bool pedalSoft = false;
    
    // Soft Pedal Parameters
    float softVolumeDrop = 0.6f;
    float softLpfCutoff = 2000.0f;
    float smoothedVolumeMult = 1.0f;
    float smoothedCutoff = 20000.0f;
    float softLpfStateL = 0.0f;
    float softLpfStateR = 0.0f;

    // Sostenuto Parameters
    double sostenutoToleranceMs = 10.0;
    std::chrono::time_point<std::chrono::steady_clock> sostenutoPressTime;


public:
    SpectralEngine() {
        for (int i = 0; i < MAX_POLYPHONY; ++i) { 
            voiceStatusTracker[i].store(0); 
            freeVoiceStack[i].store(i); 
        }
        freeVoiceStackPointer.store(MAX_POLYPHONY);
    }
    
    ~SpectralEngine() override { shutdown(); }

    bool init(const std::string& samples_folder, const std::map<std::string, std::string>& params) override {
        namespace fs = std::filesystem;
        loadedSamples.clear();
        
        if (!fs::exists(samples_folder) || !fs::is_directory(samples_folder)) {
            std::cerr << "[SpectralEngine] Error: Samples folder not found: " << samples_folder << std::endl;
            return false;
        }

        NoteToPathMap noteToWavPath; 
        for (const auto& entry : fs::directory_iterator(samples_folder)) {
            if (entry.is_regular_file() && entry.path().extension() == ".wav") {
                noteToWavPath[entry.path().stem().string()] = entry.path().string();
            }
        }

        if (noteToWavPath.empty()) return false;
        
        std::cout << "--- SPECTRAL ENGINE ACTIVE: Pre-analyzing Spectral Models ---\n";
        bool success = loadAndAnalyzeWAVs(noteToWavPath, loadedSamples, GLOBAL_PITCH_MAP);
        std::cout << "[SpectralEngine] Loaded " << loadedSamples.size() << " Spectral Models." << std::endl;
        
        softVolumeDrop = params.count("soft_volume_drop") ? std::stof(params.at("soft_volume_drop")) : 0.6f;
        softLpfCutoff = params.count("soft_lpf_cutoff") ? std::stof(params.at("soft_lpf_cutoff")) : 2000.0f;
        sostenutoToleranceMs = params.count("sostenuto_tolerance_ms") ? std::stod(params.at("sostenuto_tolerance_ms")) : 10.0;
        
        smoothedVolumeMult = 1.0f;
        smoothedCutoff = 20000.0f;
        softLpfStateL = 0.0f;
        softLpfStateR = 0.0f;

        pedalSustain = false;
        pedalSostenuto = false;
        pedalSoft = false;
        
        return success;
    }

    // bool noteOn(const std::string& note_name, std::optional<double> timeToNextNote) override {
    //     std::lock_guard<std::recursive_mutex> lock(engineMutex);
        
    //     auto now = std::chrono::steady_clock::now();
    //     // --- 1. Catch Pedals ---
    //     if (note_name == "sustain" || note_name == "note_sustain") {
    //         pedalSustain = true; return true;
    //     }
    //     if (note_name == "sostenuto" || note_name == "note_sostenuto") {
    //         pedalSostenuto = true;
    //         sostenutoPressTime = now;
    //         // Lock all notes currently physically held down
    //         for (int i = 0; i < MAX_POLYPHONY; ++i) {
    //             if (voiceStatusTracker[i].load() != 0 && voicePool[i].getIsKeyHeld()) {
    //                 voicePool[i].setSostenutoLocked(true);
    //             }
    //         }
    //         return true;
    //     }
    //     if (note_name == "soft" || note_name == "note_soft") {
    //         pedalSoft = true; return true;
    //     }
        
        
    //     if (!loadedSamples.count(note_name)) return false;
        
        
        
    //     int voiceIndex = -1;
    //     auto it = activeNoteToVoiceIndex.find(note_name);
    //     if (it != activeNoteToVoiceIndex.end()) {
    //         voiceIndex = it->second;
    //         NoteInstance& targetVoice = voicePool[voiceIndex];
    //         targetVoice.setSampleData(loadedSamples.at(note_name)); 
    //         targetVoice.setNoteName(note_name);
    //         targetVoice.reset(timeToNextNote);
    //         targetVoice.markKeyHeld(true);
    //         return true;
    //     }
        
    //     int pointer = freeVoiceStackPointer.fetch_sub(1, std::memory_order_acquire);
    //     if (pointer > 0) {
    //         voiceIndex = freeVoiceStack[pointer - 1].load(std::memory_order_relaxed);
    //     } else {
    //         freeVoiceStackPointer.fetch_add(1, std::memory_order_release);
    //         return false; 
    //     }

    //     NoteInstance& targetVoice = voicePool[voiceIndex];
    //     targetVoice.setSampleData(loadedSamples.at(note_name)); 
    //     targetVoice.setNoteName(note_name); 
    //     targetVoice.reset(timeToNextNote); 
    //     targetVoice.markKeyHeld(true);
        
    //     // --- Sostenuto Grace Period Logic ---
    //     double msSinceSostenuto = std::chrono::duration<double, std::milli>(now - sostenutoPressTime).count();
    //     if (pedalSostenuto && msSinceSostenuto <= sostenutoToleranceMs) {
    //         targetVoice.setSostenutoLocked(true);
    //     } else {
    //         targetVoice.setSostenutoLocked(false);
    //     }
        
    //     voiceStatusTracker[voiceIndex].store(1);
    //     activeNoteToVoiceIndex[note_name] = voiceIndex;
    //     return true;
    // }

    
    
    bool noteOn(const std::string& note_name, std::optional<double> timeToNextNote) override {
        std::lock_guard<std::recursive_mutex> lock(engineMutex);
        
        auto now = std::chrono::steady_clock::now();

        // --- 1. Catch Pedals ---
        if (note_name == "sustain" || note_name == "note_sustain") {
            pedalSustain = true; return true;
        }
        if (note_name == "sostenuto" || note_name == "note_sostenuto") {
            pedalSostenuto = true;
            sostenutoPressTime = now;
            // Lock all notes currently physically held down
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                if (voiceStatusTracker[i].load() != 0 && voicePool[i].getIsKeyHeld()) {
                    voicePool[i].setSostenutoLocked(true);
                }
            }
            return true;
        }
        if (note_name == "soft" || note_name == "note_soft") {
            pedalSoft = true; return true;
        }
        
        // --- 2. Normal Note Logic ---
        if (!loadedSamples.count(note_name)) return false;
        
        int voiceIndex = -1;
        auto it = activeNoteToVoiceIndex.find(note_name);
        
        // STEP A: Decide which voice index to use (Existing OR New)
        if (it != activeNoteToVoiceIndex.end()) {
            voiceIndex = it->second;
            // DO NOT RETURN TRUE HERE! Let it flow down to the Sostenuto logic!
        } else {
            int pointer = freeVoiceStackPointer.fetch_sub(1, std::memory_order_acquire);
            if (pointer > 0) {
                voiceIndex = freeVoiceStack[pointer - 1].load(std::memory_order_relaxed);
            } else {
                freeVoiceStackPointer.fetch_add(1, std::memory_order_release);
                return false; // Out of polyphony
            }
        }

        // STEP B: Apply the data to the chosen voice (Written only once!)
        NoteInstance& targetVoice = voicePool[voiceIndex];
        targetVoice.setSampleData(loadedSamples.at(note_name)); 
        targetVoice.setNoteName(note_name); 
        targetVoice.reset(timeToNextNote); 
        targetVoice.markKeyHeld(true);
        
        // STEP C: Sostenuto Grace Period Logic (Now applies to all notes safely)
        double msSinceSostenuto = std::chrono::duration<double, std::milli>(now - sostenutoPressTime).count();
        if (pedalSostenuto && msSinceSostenuto <= sostenutoToleranceMs) {
            targetVoice.setSostenutoLocked(true);
        } else {
            targetVoice.setSostenutoLocked(false);
        }
        
        voiceStatusTracker[voiceIndex].store(1);
        activeNoteToVoiceIndex[note_name] = voiceIndex;
        return true;
    }
    
    void noteOff(const std::string& note_name) override {
        std::lock_guard<std::recursive_mutex> lock(engineMutex);
        
        
        // --- 1. Catch Pedal Releases ---
        if (note_name == "sustain" || note_name == "note_sustain") {
            pedalSustain = false;
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                if (voiceStatusTracker[i].load() == 1) { 
                    if (!voicePool[i].getIsKeyHeld() && !voicePool[i].getIsSostenutoLocked()) {
                        voicePool[i].noteOff();
                        voiceStatusTracker[i].store(2);
                    }
                }
            }
            return;
        }
        if (note_name == "sostenuto" || note_name == "note_sostenuto") {
            pedalSostenuto = false;
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                voicePool[i].setSostenutoLocked(false);
                if (voiceStatusTracker[i].load() == 1) {
                    if (!voicePool[i].getIsKeyHeld() && !pedalSustain) {
                        voicePool[i].noteOff();
                        voiceStatusTracker[i].store(2);
                    }
                }
            }
            return;
        }
        if (note_name == "soft" || note_name == "note_soft") {
            pedalSoft = false; return;
        }
        
        
        auto it = activeNoteToVoiceIndex.find(note_name);
        if (it != activeNoteToVoiceIndex.end()) {
            int voiceIndex = it->second;
            voicePool[voiceIndex].markKeyHeld(false); 


            // voicePool[voiceIndex].noteOff(); 
            activeNoteToVoiceIndex.erase(it);
            if (!pedalSustain && !voicePool[voiceIndex].getIsSostenutoLocked()) {
                voicePool[voiceIndex].noteOff(); 
                voiceStatusTracker[voiceIndex].store(2); 
            }

            // voiceStatusTracker[voiceIndex].store(2); 
        }
    }

    void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override {
        const unsigned long FRAME_COUNT_SIMD = frameCount & ~0x7; 
        const __m256 PIVOT_ZERO = _mm256_setzero_ps();
        const __m256 PIVOT_ONE = _mm256_set1_ps(1.0f);
        const float BRIDGE_FINAL_MIX_GAIN = 1.75f * 1.0f; // Hardcoded from old Bridge constants
        const __m256 PIVOT_FINAL_GAIN = _mm256_set1_ps(BRIDGE_FINAL_MIX_GAIN);
        const __m256 PIVOT_NEG_ONE = _mm256_set1_ps(-1.0f);

        for (unsigned long i = 0; i < FRAME_COUNT_SIMD; i += 8) {
            __m256 mix_vector = PIVOT_ZERO;
            
            for (int j = 0; j < MAX_POLYPHONY; ++j) {
                NoteInstance& note = voicePool[j];
                if (voiceStatusTracker[j].load(std::memory_order_relaxed) != 0) {
                    float samples[8] = {
                        note.getNextSample(globalSampleCounter + i + 0), note.getNextSample(globalSampleCounter + i + 1),
                        note.getNextSample(globalSampleCounter + i + 2), note.getNextSample(globalSampleCounter + i + 3),
                        note.getNextSample(globalSampleCounter + i + 4), note.getNextSample(globalSampleCounter + i + 5),
                        note.getNextSample(globalSampleCounter + i + 6), note.getNextSample(globalSampleCounter + i + 7)
                    };
                    
                    __m256 current_sample_vector = _mm256_loadu_ps(samples);
                    mix_vector = _mm256_add_ps(mix_vector, current_sample_vector);
                    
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
            
            __m256 final_sample_vector = _mm256_mul_ps(mix_vector, PIVOT_FINAL_GAIN);
            final_sample_vector = _mm256_min_ps(final_sample_vector, PIVOT_ONE);
            final_sample_vector = _mm256_max_ps(final_sample_vector, PIVOT_NEG_ONE);

            float temp_output[8]; 
            _mm256_storeu_ps(temp_output, final_sample_vector);
            
            unsigned long output_index = (i * 2);
            for (int k = 0; k < 8; ++k) {
                outputBuffer[output_index + (k * 2)] = temp_output[k];      
                outputBuffer[output_index + (k * 2) + 1] = temp_output[k];  
            }
        }
        
        for (unsigned long i = FRAME_COUNT_SIMD; i < frameCount; ++i) {
            float mix = 0.0f;
            long long sample_index_in_time = globalSampleCounter + i;
            
            for (int j = 0; j < MAX_POLYPHONY; ++j) {
                NoteInstance& note = voicePool[j];
                if (voiceStatusTracker[j].load(std::memory_order_relaxed) != 0) { 
                    mix += note.getNextSample(sample_index_in_time);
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
            float final_sample = std::clamp(mix * BRIDGE_FINAL_MIX_GAIN, -1.0f, 1.0f);
            unsigned long output_index = i * 2; 
            outputBuffer[output_index] = final_sample;
            outputBuffer[output_index + 1] = final_sample;
        }
    
        // --- 4. Master Bus: Soft Pedal & Anti-Click Smoothing ---
        float targetMult = pedalSoft ? softVolumeDrop : 1.0f;
        float targetCutoff = pedalSoft ? softLpfCutoff : 20000.0f;
        
        // Calculate the filter coefficient dynamically based on sample rate
        float dt = 1.0f / (float)SAMPLE_RATE;

        for (size_t i = 0; i < frameCount; ++i) {
            // Smoothly glide parameters to prevent zipper noise
            smoothedVolumeMult = (0.999f * smoothedVolumeMult) + (0.001f * targetMult);
            smoothedCutoff = (0.999f * smoothedCutoff) + (0.001f * targetCutoff);

            // Simple 1-Pole Low Pass Filter math
            float rc = 1.0f / (2.0f * M_PI * smoothedCutoff);
            float alpha = (smoothedCutoff >= 20000.0f) ? 1.0f : (dt / (rc + dt));

            float inL = outputBuffer[i*2];
            float inR = outputBuffer[i*2+1];

            softLpfStateL += alpha * (inL - softLpfStateL);
            softLpfStateR += alpha * (inR - softLpfStateR);

            outputBuffer[i*2]   = softLpfStateL * smoothedVolumeMult;
            outputBuffer[i*2+1] = softLpfStateR * smoothedVolumeMult;
        }
    
    
    }

    // void shutdown() override {
    //     loadedSamples.clear();
    //     for (int i = 0; i < MAX_POLYPHONY; ++i) { 
    //         voiceStatusTracker[i].store(0); 
    //         freeVoiceStack[i].store(i); 
    //     }
    //     freeVoiceStackPointer.store(MAX_POLYPHONY);
    //     activeNoteToVoiceIndex.clear();
    // }
    void shutdown() override {
        std::lock_guard<std::recursive_mutex> lock(engineMutex); // Good idea to lock this!
        loadedSamples.clear();
        for (int i = 0; i < MAX_POLYPHONY; ++i) { 
            voiceStatusTracker[i].store(0); 
            freeVoiceStack[i].store(i); 
        }
        freeVoiceStackPointer.store(MAX_POLYPHONY);
        activeNoteToVoiceIndex.clear();
        
        // --- Safely Reset Pedals ---
        pedalSustain = false;
        pedalSostenuto = false;
        pedalSoft = false;
        smoothedVolumeMult = 1.0f;
        smoothedCutoff = 20000.0f;
    }
};
#endif // SpectralEngine (deprecated)



bool loadAndAnalyzeWAVs(
    const NoteToPathMap& noteToWavPath,
    SampleDataMap& out_spectral_data,
    std::unordered_map<std::string, PitchInfo>& out_pitch_map
);

#endif // AUDIOENGINE_SYNTHESIZABLENOTE_H








/*
TODO LIST:
1) MAKE THE PARAMETERS OF FOURRIER ANALYSIS CONFIGURABLE
2) REMEMBER THE REST
*/