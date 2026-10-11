#ifndef AUDIOENGINE_NOTE_H
#define AUDIOENGINE_NOTE_H


// src/Note.h (ULTIMATE CONTEXT-AWARE ANTI-CLICK VERSION)
#pragma once
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <atomic> 
#include <optional> // REQUIRED for std::optional
#include <iomanip>
#include <fstream>

#include "ENGINES_PARAMS.h"



// The time difference threshold for determining a "hot re-trigger" (e.g., shorter than Release)
const double HOT_RETRIGGER_THRESHOLD_SECONDS = TUNING_HOT_RETRIGGER_THRESHOLD_SEC;
struct AudioTimelineLog {
    double timestamp_ms;
    std::string note_name;
    std::string action;
    float current_amplitude;
    float release_start_amplitude;
    size_t sample_pos;
     float zc_amplitude_at_start; 
    size_t smoother_duration; 
    std::string termination_cause = ""; // E.g., "ADSR Off", "Stealing Fade"
    float final_output_amp = 0.0f;  
};
// Global vector to store logs (or a local one passed around, but global is easier for now)
inline std::vector<AudioTimelineLog> timeline_logs;

// Helper function to get current time in milliseconds (approximation)
inline double getCurrentTimeMs(size_t total_samples_processed) {
    return (double)total_samples_processed * 1000.0 / SAMPLE_RATE;
}

// Helper function to print the timeline logs to the console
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

    // Set formatting for consistent output
    // Update Header
    std::cout << std::left << std::setw(12) << "TIME (ms)" 
            << std::setw(8) << "NOTE"
            << std::setw(30) << "ACTION"
            << std::setw(10) << "AMP"           // Reduced width
            << std::setw(10) << "REL_START"     // Reduced width
            << std::setw(8) << "POS"           // Reduced width
            << std::setw(12) << "CRACK_AMP"     // <--- NEW COLUMN 1: ZC/Crack Amplitude
            << std::setw(10) << "SMOOTH_DUR"    // <--- NEW COLUMN 2: Smoother Duration
            << std::setw(15) << "FINAL_OUT"     // <--- NEW COLUMN
            << std::setw(20) << "TERM_CAUSE"    // <--- NEW COLUMN
            << "\n";
    std::cout << std::string(125, '-') << "\n"; // Extend line length

    // Iterate and print each entry
    for (const auto& entry : timeline_logs) {
        std::cout << std::fixed << std::setprecision(5) << std::setw(12) << entry.timestamp_ms
              << std::setw(8) << entry.note_name
              << std::setw(30) << entry.action
              << std::fixed << std::setprecision(4) << std::setw(10) << entry.current_amplitude
              << std::fixed << std::setprecision(4) << std::setw(10) << entry.release_start_amplitude
              << std::setw(8) << entry.sample_pos
              << std::fixed << std::setprecision(4) << std::setw(12) << entry.zc_amplitude_at_start // <--- NEW PRINT 1
              << std::setw(10) << entry.smoother_duration                             // <--- NEW PRINT 2
              << std::fixed << std::setprecision(6) << std::setw(15) << entry.final_output_amp
              << std::setw(20) << entry.termination_cause
              << "\n";
    }
    
    std::cout << "======================================================\n";
    std::cout << ">>> END OF LOG DUMP <<<\n";
    std::cout << "======================================================\n";
}

// --- ADSREnvelope Class ---
class ADSREnvelope {
public:
    enum State { Attack, Decay, Sustain, Release, Off };
    State currentState = Off;
    State lastState = Off;
    size_t samplesElapsed = 0;
     
    // ATTACK_FLOOR is used as the minimum level for the Attack phase
    const float ATTACK_FLOOR = 0.0f; 
    float releaseStartAmplitude = 0.0f; 

    float A_SAMPLES = TUNING_ADSR_ATTACK_TIME_SEC * SAMPLE_RATE; // Attack: 10 ms 
    float D_SAMPLES = TUNING_ADSR_DECAY_TIME_SEC * SAMPLE_RATE; // Decay: 50 ms
    float S_LEVEL = TUNING_ADSR_SUSTAIN_LEVEL;                   // Sustain: 100%
    float R_SAMPLES = TUNING_ADSR_RELEASE_TIME_SEC * SAMPLE_RATE; // Release: 200 ms 
    
    // NOTE: forceStateToSustain() is REMOVED, as state hijacking is no longer needed.

    void noteOn(float start_amp) {
        currentState = Attack; 
        samplesElapsed = 0; 
        if (start_amp > 0.0f && start_amp < 1.0f) {
            // Hot re-trigger: Start Attack phase part-way up the ramp
            samplesElapsed = (size_t)(start_amp * A_SAMPLES);
        } else {
            samplesElapsed = 0;
        }
    }
    
    void noteOff() { 
        if (currentState != Release && currentState != Off) {
            releaseStartAmplitude = getCurrentAmplitude(); 
            currentState = Release; 
            samplesElapsed = 1; 
        }
    }
    
    float getCurrentAmplitude() const {
        if (currentState == Off) return 0.0f;
        
        switch (currentState) {
            case Attack:
                return std::max(ATTACK_FLOOR, std::min(1.0f, (float)samplesElapsed / A_SAMPLES));
            case Decay:
                return S_LEVEL + (1.0f - S_LEVEL) * (1.0f - (float)samplesElapsed / D_SAMPLES);
            case Sustain:
                return S_LEVEL;
            case Release:
                return releaseStartAmplitude * (1.0f - (float)samplesElapsed / R_SAMPLES);
            default:
                return 0.0f;
        }
    }
    
    float getNextAmplitude() {
        if (currentState == Off) return 0.0f;
        lastState = currentState;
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


// --- NoteInstance Class ---
class NoteInstance {
public:
    NoteInstance(std::string name = "Unknown") // <--- ADDED name with default
    : sample_ptr(nullptr), envelope(), position(0), releaseRequested(false), isColdStart(true), m_note_name(std::move(name)) { 
#if AUDIO_DEBUG_LOGGING
        // --- FIX: Reference the member object 'envelope' ---
        std::cout << "DEBUG: NoteInstance created. R_SAMPLES=" << envelope.R_SAMPLES << std::endl;
#endif
        }

   // Original Sample Data Constructor
    NoteInstance(const std::vector<float>& sample_data, std::string name) // <--- ADDED name
        : sample_ptr(&sample_data), envelope(), position(0), releaseRequested(false), isColdStart(false), m_note_name(std::move(name)) {} // <--- INITIALIZE m_note_name 
            void setSampleData(const std::vector<float>& new_sample) {
            this->sample_ptr = &new_sample;
        }
    

    // You also need a setter for when a Voice Manager reuses an instance:
    void setNoteName(const std::string& name) {
        m_note_name = name;
    }

    // --- ZC Helper: Finds true Zero-Crossing or closest point to zero (BEST EFFORT) ---
    size_t findNearestZeroCrossing(size_t start_pos, size_t max_search_samples) const {
        if (!sample_ptr || sample_ptr->empty()) return 0;
        
        size_t search_end = std::min(sample_ptr->size(), start_pos + max_search_samples);
        size_t closest_index = start_pos;
        float min_amplitude = std::abs((*sample_ptr)[start_pos]);

        for (size_t i = start_pos + 1; i < search_end; ++i) {
            // Check for true sign change (Zero-Crossing)
            if ((*sample_ptr)[i] * (*sample_ptr)[i - 1] < 0.0f) {
#if AUDIO_DEBUG_LOGGING
                std::cout << "ZC_FOUND: True Zero-Crossing at pos " << i << std::endl;
#endif
                return i; // Found a true ZC, use it immediately!
            }
            
            // If no sign change, track the point closest to zero (fallback)
            float current_amplitude = std::abs((*sample_ptr)[i]);
            if (current_amplitude < min_amplitude) {
                min_amplitude = current_amplitude;
                closest_index = i;
            }
        }
        

#if AUDIO_DEBUG_LOGGING
        if (closest_index != start_pos) {
            std::cout << "ZC_FALLBACK: Closest-to-zero at pos " << closest_index 
                      << " (Amplitude: " << min_amplitude << ")" << std::endl;
        } else {
            std::cout << "ZC_FAIL: No ZC/Close found. Sticking to start pos " << start_pos << std::endl;
        }
#endif        
        return closest_index; // If no true ZC, return the point closest to 0
    }
    
    // --- Context-Aware Reset Method (Replaces old reset()) ---
    // The Voice Manager passes the time_to_next_note context.
    void reset(std::optional<double> time_to_next_note) {
#if AUDIO_DEBUG_LOGGING
        std::cout << "\n>>> PRE-RESET STATE FOR: " << m_note_name << std::endl;
        // ... (other variables)
        std::cout << "  ColdStartFlag: " << isColdStart.load() << std::endl;
        std::cout << "  FadeSampleCounter: " << fadeSampleCounter << std::endl;
        std::cout << "  Envelope State (Current): " << envelope.getCurrentAmplitude() << std::endl;
        std::cout << "  *** PREV_WAVEFORM_POS: " << position << std::endl; // <-- DUMP
        std::cout << "<<< END PRE-RESET DUMP >>>\n" << std::endl;
        // Log the key internal states *before* the logic runs
        timeline_logs.push_back({
            getCurrentTimeMs(total_samples_processed), 
            m_note_name, 
            "RESET_STATE_DUMP", // Use explicit action string
            envelope.getCurrentAmplitude(),
            (float)releaseSmootherCounter, 
            (size_t)isReleaseSmoothingActive.load(),
            0.0f, // Not applicable for state dump
            0 
        });
#endif
        isReleaseSmoothingActive.store(false); 
        releaseSmootherCounter = 0;
        float current_volume = envelope.getCurrentAmplitude();
        
        // 1. ADSR State: Always start a new Attack phase
        envelope.noteOn(current_volume); 
        releaseRequested.store(false); 
        nextNoteTimeDiff = time_to_next_note; // Store context

        // --- FIX A: ACTIVATE THE VOICE ---
        is_active.store(true);

        // --- CRITICAL PRE-CALCULATION: Find safest start point and its amplitude ---
        // High Quality: Find the safest place to restart the waveform
        position = findNearestZeroCrossing(0, TUNING_ZC_SEARCH_SAMPLES); 
        float zc_start_amp = 0.0f;
        if (sample_ptr && !sample_ptr->empty() && position < sample_ptr->size()) {
            // CAPTURE THE CRACK POTENTIAL: The raw amplitude at the chosen start position
            zc_start_amp = std::abs((*sample_ptr)[position]); 
        }
        // --- END PRE-CALCULATION ---

        // 2. Click Prevention Strategy
        bool isHotRetrigger = nextNoteTimeDiff.has_value() && 
                            nextNoteTimeDiff.value() < HOT_RETRIGGER_THRESHOLD_SECONDS &&
                            nextNoteTimeDiff.value() > 0.0; // Added check for positivity

        if (isHotRetrigger) 
        {
    #if AUDIO_DEBUG_LOGGING
            std::cout << "RESET_MODE: ZC (PC Play). Diff: " << nextNoteTimeDiff.value() << "s" << std::endl;
    #endif
            // --- PC PLAY / HOT RE-TRIGGER (Zero-Crossing) ---
            // position is already set above
            isColdStart.store(false); // <--- CRITICAL: Turn OFF fade
            fadeSampleCounter = 0;
            m_FADE_SAMPLES = 1;  // <--- CRITICAL: Ensure fade length is zero!
    #if AUDIO_DEBUG_LOGGING
            // *** LOG POINT 1: NoteOn (Hot Retrigger) ***
            timeline_logs.push_back({
                getCurrentTimeMs(total_samples_processed),
                m_note_name, 
                "NoteOn_ZC_Hot",
                envelope.getCurrentAmplitude(),
                0.0f,
                position,
                zc_start_amp,   // <--- LOG THE CRACK POTENTIAL
                m_FADE_SAMPLES  // <--- LOG THE SMOOTHER DURATION (should be 1)
            });
    #endif
        } else {
    #if AUDIO_DEBUG_LOGGING
            if (!nextNoteTimeDiff.has_value()) {
                std::cout << "RESET_MODE: Parabolic (User Play / No Context)" << std::endl;
            } else {
                std::cout << "RESET_MODE: Parabolic (Wide Gap / Diff: " << nextNoteTimeDiff.value() << "s)" << std::endl;
            }
    #endif
            // --- FREE PLAY / COLD START / WIDE GAP (Parabolic Smoother Fallback) ---
            // position is already set above
            isColdStart.store(true); // Triggers the parabolic output ramp
            fadeSampleCounter = 0;
            m_FADE_SAMPLES = TUNING_SMOOTHER_FADE_SAMPLES; // Extended ramp for safety (256 samples)
    #if AUDIO_DEBUG_LOGGING
            // *** LOG POINT 2: NoteOn (Cold Start/Parabolic Fade) ***
            timeline_logs.push_back({
                getCurrentTimeMs(total_samples_processed),
                m_note_name, 
                "NoteOn_Parabolic_Cold",
                envelope.getCurrentAmplitude(),
                0.0f,
                position,
                zc_start_amp,   // <--- LOG THE CRACK POTENTIAL
                m_FADE_SAMPLES  // <--- LOG THE SMOOTHER DURATION (should be 256)
            });
    #endif
        }
    }
    
    // src/Note.h (Inside NoteInstance class)

    // Helper method used by the VoiceManager when the voice MUST be instantly stolen/silenced.
    void triggerAntiClickFadeOut() {
        // 1. Force the ADSR into Release immediately (capturing current amplitude)
        envelope.noteOff(); 
        releaseRequested.store(false); 

        // 2. Activate the short, 256-sample smoothing ramp (overrides the ADSR output temporarily)
        isReleaseSmoothingActive.store(true); 
        releaseSmootherCounter = 0;
        
    #if AUDIO_DEBUG_LOGGING
        timeline_logs.push_back({
            getCurrentTimeMs(total_samples_processed),
            m_note_name, 
            "VOICE_STOLEN_FADE_START",
            envelope.getCurrentAmplitude(),
            envelope.releaseStartAmplitude, 
            position,
            std::abs(position < sample_ptr->size() ? (*sample_ptr)[position] : 0.0f),
            R_SMOOTH_SAMPLES,
            "Stealing Fade Started", 
            0.0f
        });
    #endif
    }

    float getNextSample(long long total_samples_processed) {

        // ----------------------------------------------------------------------
        // 0. Initial Checks & State Preparation
        // ----------------------------------------------------------------------
        if (!sample_ptr || !is_active.load()) return 0.0f; // Fast exit if data missing or already deactivated.

        // Load atomic flags once for use in this frame's calculation
        bool isStarting = isColdStart.load();
        bool wasExternalReleaseRequested = releaseRequested.load(); 
        bool sampleEnded = (position >= sample_ptr->size());
        
        // Defer the full 'Off' check to the end. If the ADSR is Off, we still process 
        // this final frame before returning 0.0f next time.

        // ----------------------------------------------------------------------
        // 1. Release Trigger Logic (Transition to ADSR Release Stage)
        // ----------------------------------------------------------------------
        // CRITICAL FIX: We must check and trigger the release BEFORE calling 
        // getNextAmplitude() so the ADSR calculation for THIS frame uses the 
        // correct Release rate.
        if (envelope.currentState != ADSREnvelope::Release && envelope.currentState != ADSREnvelope::Off) {
            if (wasExternalReleaseRequested || sampleEnded) {
        #if AUDIO_DEBUG_LOGGING
                std::cout << "RELEASE_TRIGGER: External (" << wasExternalReleaseRequested << ") or EndOfSample (" << sampleEnded << ")" << std::endl;
                // *** LOG POINT 5: NoteOff (Start Release) ***
                // Log BEFORE envelope.noteOff() is called, as noteOff() sets the state
                timeline_logs.push_back({
                    getCurrentTimeMs(total_samples_processed),
                    m_note_name, 
                    "NoteOff_Start_Release",
                    envelope.getCurrentAmplitude(), // Current amplitude before state change
                    envelope.getCurrentAmplitude(), 
                    position,
                    0.0f, // No ZC check for release
                    0,    // No smoother on normal release
                    "ADSR Release Started", 
                    0.0f
                });
        #endif
                // CRITICAL: Call noteOff() to set the state and capture releaseStartAmplitude
                envelope.noteOff(); 
                releaseRequested.store(false); 
            }
        }

        // ----------------------------------------------------------------------
        // 2. Get Amplitude and Sample Value & Advance ADSR State
        // ----------------------------------------------------------------------
        // Now that the state is correct (Attack, Decay, Sustain, or *just* Release),
        // we advance and get the amplitude for this frame.
        float final_amplitude = envelope.getNextAmplitude(); 

    #if AUDIO_DEBUG_LOGGING
        // *** LOG POINT 4: ADSR Transitions (A->D, D->S) ***
        // Note: The R->Off transition log will be handled at the end of the function.
        if (envelope.currentState != envelope.lastState && 
            envelope.currentState != ADSREnvelope::Release && 
            envelope.lastState != ADSREnvelope::Release) 
        {
            std::string transition = "";
            if (envelope.currentState == ADSREnvelope::Decay && envelope.lastState == ADSREnvelope::Attack) { 
                transition = "ADSR_Transition: A -> D"; 
            } else if (envelope.currentState == ADSREnvelope::Sustain && envelope.lastState == ADSREnvelope::Decay) {
                transition = "ADSR_Transition: D -> S";
            }
            if (!transition.empty()) {
                timeline_logs.push_back({
                    getCurrentTimeMs(total_samples_processed),
                    m_note_name, 
                    transition,
                    final_amplitude,
                    0.0f,
                    position
                });
            }
        }
    #endif

        // Get sample value (will be 0.0f if position is out of bounds)
        float sampleValue = (position < sample_ptr->size()) ? (*sample_ptr)[position] : 0.0f;

        // ----------------------------------------------------------------------
        // 3. Click Prevention (Parabolic Input Smoother) - Cold-Start Only
        // ----------------------------------------------------------------------
        if (isStarting && fadeSampleCounter < m_FADE_SAMPLES) {
    #if AUDIO_DEBUG_LOGGING
            if (fadeSampleCounter == 0) {
                std::cout << "FADE_START: Activating Parabolic Ramp over " << m_FADE_SAMPLES << " samples." << std::endl;
            }
    #endif
            float i = (float)fadeSampleCounter;
            float N = (float)m_FADE_SAMPLES;
            
            // Use a Cubic Ease-In Ramp: x^3
            float x = i / N; 
            float fade_multiplier = x * x * x; 
            
            final_amplitude = final_amplitude * fade_multiplier; 
            fadeSampleCounter++;
            
            if (fadeSampleCounter >= m_FADE_SAMPLES) {
    #if AUDIO_DEBUG_LOGGING
                std::cout << "FADE_END: Parabolic Ramp complete." << std::endl;
    #endif
                isColdStart.store(false);
            }
        } 
        // --- END INPUT CLICK PREVENTION ---


        // ----------------------------------------------------------------------
        // 4. Release Phase Smoother (Anti-Click Fade-Out for Stealing ONLY)
        // ----------------------------------------------------------------------
        // This ONLY runs if manually triggered by triggerAntiClickFadeOut() by the Voice Manager.
        if (isReleaseSmoothingActive.load() && releaseSmootherCounter < R_SMOOTH_SAMPLES) {
            
            float i = (float)releaseSmootherCounter;
            float N = (float)R_SMOOTH_SAMPLES;
            
            // Cubic Ease-Out Ramp: 1 - (1 - x)^3. Starts at 1.0, ends at 0.0
            float x = i / N; 
            // Fade multiplier goes from 1.0 (start) down to 0.0 (end)
            float fade_out_multiplier = 1.0f - (x * x * x); 
            
            final_amplitude = final_amplitude * fade_out_multiplier; 
            releaseSmootherCounter++;
            
            if (releaseSmootherCounter >= R_SMOOTH_SAMPLES) {
        #if AUDIO_DEBUG_LOGGING
                std::cout << "RELEASE_FADE_END: Smoother complete. Deactivating voice." << std::endl;
        #endif
                // CRITICAL: Force deactivation after the fast fade is done
                isReleaseSmoothingActive.store(false);
                is_active.store(false); 
            }
        }
        // --- END RELEASE SMOOTHER ---

        // ----------------------------------------------------------------------
        // 5. Position, Output, and DEACTIVATION
        // ----------------------------------------------------------------------
        if (position < sample_ptr->size()) position++; 
        
    #if AUDIO_DEBUG_LOGGING
        // Only increment the global counter if we are debugging/logging
        total_samples_processed++;
    #endif
        
        float output_sample = sampleValue * final_amplitude;
        
        // CRITICAL: Check ADSR state and deactivate only if fully OFF
        // This MUST be checked after all processing for this frame is done.
        if (envelope.currentState == ADSREnvelope::Off) {
        #if AUDIO_DEBUG_LOGGING
            // *** LOG POINT 6: Final Deactivation Check ***
            timeline_logs.push_back({
                getCurrentTimeMs(total_samples_processed),
                m_note_name,
                "VOICE_DEACTIVATED",
                envelope.getCurrentAmplitude(), // Should be 0.0f
                0.0f,
                position,
                0.0f,
                0,
                "ADSR Off Complete", 
                output_sample // The sample calculated for this final frame
            });
        #endif
            // Set the active flag to false for the Voice Manager to reuse the voice 
            // on the next audio buffer iteration.
            is_active.store(false); 
        }
        
        return output_sample;
    }
    
    
    // --- In NoteInstance::noteOff() ---
    void noteOff() { 
        releaseRequested = true; 
        // CRITICAL: Activate the short smoothing ramp on Note Off
        isReleaseSmoothingActive.store(false); 
        releaseSmootherCounter = 0; 
    }
    // --- Decoupled Release/Deactivation Logic (UNCHANGED) ---
    // bool isActive() const { 
    //     if (envelope.isEnvelopeRunning() == false) {
    //         return false;
    //     }
        
    //     if (envelope.currentState != ADSREnvelope::Release) {
    //         return true;
    //     }
        
    //     return envelope.getCurrentAmplitude() > DEACTIVATION_THRESHOLD; 
    // }
    bool isActive() const { 
        // --- FIX B: Voice Manager checks the single, atomic flag ---
        return is_active.load();
    }
    
private:
    const std::vector<float>* sample_ptr; 
    std::string m_note_name;
    ADSREnvelope envelope;
    size_t position; 
    std::atomic<bool> releaseRequested;
    std::atomic<bool> isColdStart; 
    std::atomic<bool> is_active {false};
    // <<< NEW MEMBER: Context from the Sequencer >>>
    std::optional<double> nextNoteTimeDiff = std::nullopt; 
    
    const float DEACTIVATION_THRESHOLD = 0.001f; 
    

    // Release Smoother Flags
    std::atomic<bool> isReleaseSmoothingActive {false}; // Tracks if the anti-click fade-out is running
    size_t releaseSmootherCounter = 0;                  // Samples elapsed in the anti-click fade-out
    const size_t R_SMOOTH_SAMPLES = TUNING_SMOOTHER_FADE_SAMPLES;


    size_t fadeSampleCounter = 0; 
    // <<< MODIFIED: Flexible Fade Samples Member >>>
    size_t m_FADE_SAMPLES = TUNING_SMOOTHER_FADE_SAMPLES; 
    size_t total_samples_processed = 0;
};


#endif // AUDIOENGINE_NOTE_H




