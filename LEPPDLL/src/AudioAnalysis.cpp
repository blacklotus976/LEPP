// src/AudioAnalysis.cpp (The FFT/WAV processing file)
#include "SynthesizableNote.h" 
#include <iostream>
#include <vector>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <iomanip>
#include <algorithm>
#include <memory> // Required for std::unique_ptr

// --- EXTERNAL LIBRARY INCLUDES ---
#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h" 
#include <fftw3.h> 
// --- END EXTERNAL LIBRARY INCLUDES ---

// ==========================================================
// >>> HELPER FUNCTIONS <<<
// ==========================================================

// --- F0 Estimation using Simplified Autocorrelation (Time Domain) ---
float estimateFundamentalFrequency(const std::vector<float>& data, float sampleRate) {
    // ... (F0 estimation function remains unchanged, included for completeness) ...
    if (data.empty()) return 0.0f;
    
    // Convert Freq limits to Sample limits (Period = SampleRate / Frequency)
    const size_t MIN_PERIOD_SAMPLES = (size_t)std::round(sampleRate / F_MAX); 
    const size_t MAX_PERIOD_SAMPLES = (size_t)std::round(sampleRate / F_MIN);
    
    // Use a short window for F0 analysis (e.g., 1024 samples or half the data length, whichever is smaller)
    const size_t CORR_LENGTH = std::min((size_t)1024, data.size() / 2); 

    // Autocorrelation function R(k)
    std::vector<double> R(CORR_LENGTH, 0.0);

    // Only analyze the first half-second of the attack phase (where pitch is clearest)
    size_t analysis_window_end = std::min(data.size(), (size_t)std::round(sampleRate / 2.0f));

    // Calculate Autocorrelation R(k) for k = 0 to CORR_LENGTH
    for (size_t k = 0; k < CORR_LENGTH; ++k) {
        for (size_t n = 0; n < analysis_window_end - k; ++n) {
            R[k] += data[n] * data[n + k];
        }
    }

    // Find the first major peak in the expected musical range
    double max_R = -1.0;
    size_t period_samples = 0;
    
    for (size_t k = MIN_PERIOD_SAMPLES; k < MAX_PERIOD_SAMPLES && k < CORR_LENGTH; ++k) {
        // Look for a maximum that is preceded by a smaller value (a valley)
        if (R[k] > max_R && R[k] > R[k-1]) {
            max_R = R[k];
            period_samples = k;
        }
    }

    if (period_samples > 0) {
        // Frequency = SampleRate / Period_in_Samples
        return sampleRate / (float)period_samples;
    }
    
    return 0.0f; 
}


// ==========================================================
// >>> CORE TRANSFORMATION: loadAndAnalyzeWAVs <<<
// ==========================================================

bool loadAndAnalyzeWAVs(
    const NoteToPathMap& noteToWavPath,
    SampleDataMap& out_spectral_data, 
    std::unordered_map<std::string, PitchInfo>& out_pitch_map
) {
    // Moved declarations outside try block so cleanup can access them
    fftw_complex* fft_output = nullptr;
    double* fft_input = nullptr;
    fftw_plan plan = nullptr;

    try {
        // --- Input Validation ---
        if (noteToWavPath.empty()) {
            std::cerr << "ERROR: Note path map is empty. Cannot start analysis." << std::endl;
            return false; // Exit immediately
        }

        // --- Analysis Parameters ---
        const size_t N_FFT = ANALYSIS_POINTS; 
        const size_t HOP_SIZE = N_FFT / 4; 

        // Initial Debug Log
        std::cout << "\n[DEBUG] Analysis Settings:" 
                  << "\n ├─ FFT Window Size (N_FFT): " << N_FFT 
                  << "\n ├─ Hop Size: " << HOP_SIZE 
                  << "\n ├─ Max Harmonics: " << MAX_HARMONICS 
                  << "\n └─ Max Analysis Steps: " << ANALYSIS_POINTS << std::endl;
        
        
        // --- FFTW Setup and Memory Allocation ---
        std::cout << "[DEBUG] Allocating FFTW buffers..." << std::endl;
        
        // Allocate FFT buffers.
        fft_output = (fftw_complex*)fftw_malloc(sizeof(fftw_complex) * N_FFT);
        fft_input = (double*)fftw_malloc(sizeof(double) * N_FFT);

        if (!fft_output || !fft_input) {
            throw std::bad_alloc(); // Will be caught below
        }

        plan = fftw_plan_dft_r2c_1d(N_FFT, fft_input, fft_output, FFTW_ESTIMATE); 
        
        // Hanning Window pre-calculation
        std::vector<double> hanning_window(N_FFT);
        for (size_t i = 0; i < N_FFT; ++i) {
            hanning_window[i] = 0.5 * (1.0 - std::cos(2.0 * M_PI * i / (N_FFT - 1)));
        }
        
        int note_count = 0;
        std::cout << "\n--- Starting Spectral Analysis (" << noteToWavPath.size() << " notes) ---\n";
        
        for (const auto& pair : noteToWavPath) {
            const std::string& noteName = pair.first;
            const std::string& filePath = pair.second;
            note_count++;

            // --- 1. Load Data (Using dr_wav) ---
            drwav wav;
            if (!drwav_init_file(&wav, filePath.c_str(), NULL)) {
                std::cerr << "ERROR: Failed to open or decode WAV file: " << filePath << std::endl;
                continue;
            }
            if (wav.sampleRate != SAMPLE_RATE || wav.channels != 1) { 
                std::cerr << "WARNING: WAV " << noteName << " must be mono at " << SAMPLE_RATE << "Hz. Skipping." << std::endl;
                drwav_uninit(&wav);
                continue;
            }

            std::vector<float> audioData(wav.totalPCMFrameCount);
            drwav_read_pcm_frames_f32(&wav, wav.totalPCMFrameCount * wav.channels, audioData.data());
            
            if (wav.channels > 1) {
                 std::cerr << "WARNING: WAV " << noteName << " must be mono. Skipping." << std::endl;
                 drwav_uninit(&wav);
                 continue;
            }
            drwav_uninit(&wav);
            
            // --- 2. DISCOVER Pitch (F0) from the sample itself ---
            float discovered_f0 = estimateFundamentalFrequency(audioData, (float)SAMPLE_RATE);
            if (discovered_f0 < F_MIN || discovered_f0 > F_MAX) { 
                 std::cerr << "WARNING: F0 (" << std::fixed << std::setprecision(2) << discovered_f0 
                           << " Hz) is out of musical range [" << F_MIN << "Hz - " << F_MAX << "Hz] for " 
                           << noteName << ". Skipping." << std::endl;
                 continue;
            }

            // --- 3. Prepare Model (CRITICAL CHANGE: Heap Allocation) ---
            // Use unique_ptr to manage memory automatically and prevent stack overflow
            std::unique_ptr<SpectralModel> model_ptr = std::make_unique<SpectralModel>();
            SpectralModel& model = *model_ptr; // Use reference for cleaner access

            model.durationSeconds = (double)audioData.size() / SAMPLE_RATE;
            size_t total_samples = audioData.size();

            size_t num_windows = (total_samples > N_FFT) ? ((total_samples - N_FFT) / HOP_SIZE) + 1 : 1;
            size_t actual_analysis_steps = std::min(num_windows, (size_t)ANALYSIS_POINTS);

            std::cout << " ├─ Note: " << noteName << ". F0: " << discovered_f0 << " Hz. Steps: " << actual_analysis_steps << std::endl;

            // --- 4. STFT and Harmonic Tracking (PHASE CALCULATION ADDED) ---
            float max_overall_magnitude = 1e-6f; 

            for (size_t step = 0; step < actual_analysis_steps; ++step) {
                size_t start_sample = step * HOP_SIZE;
                
                // Apply Hanning window and copy to FFT input
                for (size_t i = 0; i < N_FFT; ++i) {
                    if (start_sample + i < total_samples) {
                        fft_input[i] = audioData[start_sample + i] * hanning_window[i];
                    } else {
                        fft_input[i] = 0.0; 
                    }
                }

                fftw_execute(plan); 
                
                // Harmonic Tracking
                for (int h = 0; h < MAX_HARMONICS; ++h) {
                    
                    if (h >= MAX_HARMONICS) { 
                        throw std::out_of_range("Harmonic index exceeded MAX_HARMONICS constant in model.partials.");
                    }
                    
                    float ratio = (float)(h + 1);
                    float target_freq = discovered_f0 * ratio;
                    
                    size_t bin_index = (size_t)std::round(target_freq * N_FFT / SAMPLE_RATE);
                    
                    float magnitude = 0.0f;
                    float phase = 0.0f; // Initialize phase
                    
                    if (bin_index < N_FFT / 2) { 
                        // Real and Imaginary components
                        double real = fft_output[bin_index][0];
                        double imag = fft_output[bin_index][1];

                        // Calculate Magnitude
                        magnitude = (float)std::sqrt(real * real + imag * imag);
                        
                        // CRITICAL ADDITION: Calculate Phase (Angle in Radians [-PI, PI])
                        phase = (float)std::atan2(imag, real);
                        
                    }
                    
                    if (step == 0) {
                        model.partials[h].frequencyRatio = ratio;
                    }
                    
                    if (step >= ANALYSIS_POINTS) {
                         throw std::out_of_range("Step index exceeded ANALYSIS_POINTS while writing amplitudeEnvelope.");
                    }

                    // Store both Magnitude and Phase
                    model.partials[h].amplitudeEnvelope[step] = magnitude;
                    model.partials[h].phaseEnvelope[step] = phase; // <-- NEW
                    
                    if (magnitude > max_overall_magnitude) {
                        max_overall_magnitude = magnitude;
                    }
                } // end harmonic loop
            } // end step loop

            // --- 5. Finalize (Normalization and Padding) ---
            // Note: Phase data is NOT normalized, as it is an angle (already in [-PI, PI]).
            for(size_t h = 0; h < MAX_HARMONICS; ++h) {
                float last_amp = 0.0f;
                float last_phase = 0.0f; // Track last phase for padding
                
                for(size_t step = 0; step < ANALYSIS_POINTS; ++step) {
                    
                    if (step >= ANALYSIS_POINTS) {
                         throw std::out_of_range("Finalization loop step index exceeded ANALYSIS_POINTS.");
                    }

                    if (step < actual_analysis_steps) {
                        // Normalize Amplitude
                        float normalized_amp = model.partials[h].amplitudeEnvelope[step] / max_overall_magnitude;
                        model.partials[h].amplitudeEnvelope[step] = normalized_amp;
                        
                        // Update tracking variables
                        last_amp = normalized_amp;
                        last_phase = model.partials[h].phaseEnvelope[step];
                    } else {
                        // Pad amplitude with the last value (for sustain)
                        model.partials[h].amplitudeEnvelope[step] = last_amp; 
                        
                        // Pad phase with the last value (crucial for stable decay)
                        model.partials[h].phaseEnvelope[step] = last_phase; // <-- NEW
                    }
                }
            }

            // --- 6. Store Results ---
            // Move the heap-allocated object into the map
            out_spectral_data[noteName] = std::move(*model_ptr); 
            out_pitch_map[noteName] = {discovered_f0, noteName}; 

            std::cout << "  ✔ Analyzed " << noteName << ". F0: " << std::fixed << std::setprecision(2) << discovered_f0 
                      << "Hz. Progress: " << (int)((float)note_count / noteToWavPath.size() * 100) << "%" << "\r"; 
        } // end note loop
        
        std::cout << "\n✅ Spectral Analysis Complete. Data ready for synthesis." << std::endl;
        
        // Return true if successful
        return true;

    } catch (const std::bad_alloc& e) {
        std::cerr << "\nFATAL ERROR: Memory allocation failure during FFT/Model setup or data processing." << std::endl;
        std::cerr << "Reason: std::bad_alloc (" << e.what() << "). **Solution: Set MAX_HARMONICS < 128 or increase system stack size.**" << std::endl;
    } catch (const std::out_of_range& e) {
        std::cerr << "\nFATAL ERROR: Array/Container bounds check failed (out_of_range)." << std::endl;
        std::cerr << "Reason: " << e.what() << ". **POSSIBLE CAUSE: MAX_HARMONICS or ANALYSIS_POINTS mismatch.**" << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "\nFATAL ERROR: Unhandled standard exception during analysis." << std::endl;
        std::cerr << "Reason: " << e.what() << std::endl;
    } catch (...) {
        std::cerr << "\nFATAL ERROR: Unknown unhandled exception during analysis." << std::endl;
    }

    // --- Cleanup (Runs if an exception was caught) ---
    if (plan) fftw_destroy_plan(plan);
    if (fft_input) fftw_free(fft_input);
    if (fft_output) fftw_free(fft_output);

    // Return false if any catch block was executed
    return false; 
}