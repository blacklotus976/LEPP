// #pragma once

// #include "IMusicEngine.h"
#include "FxPanel.h"
// #include "Config.h"
// #include "ENGINES_PARAMS.h"
// #include "maximilian.h"
// #include <unordered_set>
// #include <string>
// #include <mutex>
// #include <filesystem>
// #include <iostream>
// #include <algorithm>
// #include <cctype>

// class MaxiEngine : public IMusicEngine {
// private:
//     std::unordered_set<std::string> validNotes;
    
//     maxiOsc maxiOscillators[MAX_POLYPHONY];
//     maxiEnv maxiEnvelopes[MAX_POLYPHONY];
//     double maxiFrequencies[MAX_POLYPHONY] = {0.0};
//     bool maxiVoiceActive[MAX_POLYPHONY] = {false};
//     std::string maxiNoteNames[MAX_POLYPHONY]; 
    
//     // --- NEW: Track the age of each voice for smart stealing and NoteOffs ---
//     unsigned long long voiceAge[MAX_POLYPHONY] = {0}; 
    
//     std::recursive_mutex engineMutex;

//     // --- Dynamic Parameters ---
//     int waveType = 1; // 0=Sine, 1=Saw, 2=Square, 3=Triangle, 4=Noise
//     float masterVolume = 0.15f;

//     double parseNoteToFrequency(const std::string& noteName) {
//         std::string name = noteName;
//         if (name.rfind("note_", 0) == 0) name = name.substr(5); 
//         if (name.empty()) return 440.0;

//         char pitch = std::toupper(name[0]);
//         int pitchClass = 0;
//         switch (pitch) {
//             case 'C': pitchClass = 0; break; case 'D': pitchClass = 2; break;
//             case 'E': pitchClass = 4; break; case 'F': pitchClass = 5; break;
//             case 'G': pitchClass = 7; break; case 'A': pitchClass = 9; break;
//             case 'B': pitchClass = 11; break; default: return 440.0;
//         }

//         int cursor = 1;
//         if (name.length() > 1) {
//             if (name[cursor] == '#' || name[cursor] == 's' || name[cursor] == 'S') { pitchClass += 1; cursor++; } 
//             else if (name[cursor] == 'b' || name[cursor] == 'B') { pitchClass -= 1; cursor++; }
//         }

//         int octave = 4; 
//         if (cursor < name.length()) {
//             try { octave = std::stoi(name.substr(cursor)); } catch (...) {}
//         }
//         int midiNote = (octave + 1) * 12 + pitchClass;
//         return 440.0 * std::pow(2.0, (midiNote - 69.0) / 12.0);
//     }

// public:
//     MaxiEngine() {}
//     ~MaxiEngine() override { shutdown(); }

//     bool init(const std::string& samples_folder, const std::map<std::string, std::string>& params) override {
//         namespace fs = std::filesystem;
//         validNotes.clear();

//         // 1. Scan folder to get valid note names (so we don't play phantom notes)
//         if (fs::exists(samples_folder) && fs::is_directory(samples_folder)) {
//             for (const auto& entry : fs::directory_iterator(samples_folder)) {
//                 if (entry.is_regular_file() && entry.path().extension() == ".wav") {
//                     validNotes.insert(entry.path().stem().string());
//                 }
//             }
//         }
//         std::cout << "--- MAXI ENGINE: Loaded " << validNotes.size() << " valid notes ---\n";

//         // 2. Parse Dynamic JSON Parameters
//         int buffer_size = params.count("buffer_size") ? std::stoi(params.at("buffer_size")) : 512;
//         waveType = params.count("wave_type") ? std::stoi(params.at("wave_type")) : 1;
//         masterVolume = params.count("volume") ? std::stof(params.at("volume")) : 0.15f;
        
//         double p_atk = params.count("attack") ? std::stod(params.at("attack")) : (TUNING_ADSR_ATTACK_TIME_SEC * 1000.0);
//         double p_dec = params.count("decay") ? std::stod(params.at("decay")) : (TUNING_ADSR_DECAY_TIME_SEC * 1000.0);
//         double p_sus = params.count("sustain") ? std::stod(params.at("sustain")) : TUNING_ADSR_SUSTAIN_LEVEL;
//         double p_rel = params.count("release") ? std::stod(params.at("release")) : (TUNING_ADSR_RELEASE_TIME_SEC * 1000.0);

//         maxiSettings::setup(SAMPLE_RATE, 2, buffer_size);

//         for (int i = 0; i < MAX_POLYPHONY; ++i) {
//             maxiEnvelopes[i].setAttack(p_atk);
//             maxiEnvelopes[i].setDecay(p_dec);
//             maxiEnvelopes[i].setSustain(p_sus);
//             maxiEnvelopes[i].setRelease(p_rel);
//             maxiVoiceActive[i] = false;
//             voiceAge[i] = 0;
//         }
        
//         std::cout << "--- MAXI ENGINE: Wave Type " << waveType << " initialized ---\n";
//         return true;
//     }

//     bool noteOn(const std::string& note_name, std::optional<double> timeToNextNote) override {
//         std::lock_guard<std::recursive_mutex> lock(engineMutex);
//         if (!validNotes.count(note_name)) return false;

//         double freq = parseNoteToFrequency(note_name); 
//         int voiceToUse = -1;

//         // 1. Find a completely free voice
//         for (int i = 0; i < MAX_POLYPHONY; ++i) {
//             if (!maxiVoiceActive[i]) { voiceToUse = i; break; }
//         }

//         // 2. SMART STEALING: If full, steal the oldest voice!
//         if (voiceToUse == -1) { 
//             unsigned long long oldestAge = 0;
            
//             // First try to steal a voice that is already fading out (trigger == 0)
//             for (int i = 0; i < MAX_POLYPHONY; ++i) {
//                 if (maxiEnvelopes[i].trigger == 0 && voiceAge[i] >= oldestAge) { 
//                     oldestAge = voiceAge[i];
//                     voiceToUse = i; 
//                 }
//             }
            
//             // Emergency: Steal the oldest active playing voice
//             if (voiceToUse == -1) {
//                 oldestAge = 0;
//                 for (int i = 0; i < MAX_POLYPHONY; ++i) {
//                     if (voiceAge[i] >= oldestAge) { 
//                         oldestAge = voiceAge[i];
//                         voiceToUse = i; 
//                     }
//                 }
//             }
//         }

//         // 3. Activate Note
//         maxiVoiceActive[voiceToUse] = true; 
//         maxiFrequencies[voiceToUse] = freq;
//         maxiNoteNames[voiceToUse] = note_name; 
//         voiceAge[voiceToUse] = 0; // Reset age to 0!
        
//         // HARD RESET the Maximilian Oscillator to 0 to guarantee a punchy click!
//         maxiOscillators[voiceToUse].phaseReset(0.0);
//         maxiEnvelopes[voiceToUse].trigger = 1;

//         return true;
//     }

//     void noteOff(const std::string& note_name) override {
//         std::lock_guard<std::recursive_mutex> lock(engineMutex);
        
//         // THE SNIPER FIX: Find the OLDEST active instance of this note, and turn ONLY that one off.
//         int oldestVoiceIdx = -1;
//         unsigned long long oldestAge = 0;

//         for (int i = 0; i < MAX_POLYPHONY; ++i) {
//             if (maxiVoiceActive[i] && maxiNoteNames[i] == note_name && maxiEnvelopes[i].trigger == 1) {
//                 if (voiceAge[i] >= oldestAge) {
//                     oldestAge = voiceAge[i];
//                     oldestVoiceIdx = i;
//                 }
//             }
//         }

//         // Trigger the release phase ONLY for the specific key that was lifted
//         if (oldestVoiceIdx != -1) {
//             maxiEnvelopes[oldestVoiceIdx].trigger = 0;
//         }
//     }

//     void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override {
//         std::lock_guard<std::recursive_mutex> lock(engineMutex);
//         for (unsigned long i = 0; i < frameCount; ++i) {
//             double currentSampleMix = 0.0;
            
//             for (int v = 0; v < MAX_POLYPHONY; ++v) {
//                 if (!maxiVoiceActive[v]) continue;

//                 // Age the voice so our Sniper and Stealer know how old it is
//                 voiceAge[v]++; 

//                 double wave = 0.0;
//                 switch (waveType) {
//                     case 0: wave = maxiOscillators[v].sinewave(maxiFrequencies[v]); break;
//                     case 1: wave = maxiOscillators[v].saw(maxiFrequencies[v]); break;
//                     case 2: wave = maxiOscillators[v].square(maxiFrequencies[v]); break;
//                     case 3: wave = maxiOscillators[v].triangle(maxiFrequencies[v]); break;
//                     case 4: wave = maxiOscillators[v].noise(); break;
//                     default: wave = maxiOscillators[v].saw(maxiFrequencies[v]); break;
//                 }

//                 double adsrVolume = maxiEnvelopes[v].adsr(1.0, maxiEnvelopes[v].trigger);
                
//                 if (maxiEnvelopes[v].trigger == 0 && adsrVolume < 0.005) { 
//                     maxiVoiceActive[v] = false; 
//                     adsrVolume = 0.0; 
//                 }
//                 currentSampleMix += wave * adsrVolume;
//             }
            
//             float final_sample = std::clamp((float)(currentSampleMix * masterVolume), -1.0f, 1.0f);
//             outputBuffer[i*2] = final_sample;
//             outputBuffer[i*2+1] = final_sample;
//         }
//     }

//     void shutdown() override {
//         std::lock_guard<std::recursive_mutex> lock(engineMutex);
//         validNotes.clear();
//         for (int i = 0; i < MAX_POLYPHONY; ++i) {
//             maxiVoiceActive[i] = false;
//             maxiEnvelopes[i].trigger = 0;
//             voiceAge[i] = 0;
//         }
//     }
// };









#pragma once
#include "IMusicEngine.h"
#include "Config.h"
#include "ENGINES_PARAMS.h"
#include "maximilian.h"
#include <unordered_set>
#include <string>
#include <mutex>
#include <filesystem>
#include <iostream>
#include <algorithm>
#include <cctype>


#include "imgui.h"


class MaxiEngine : public IMusicEngine {
public:
    int fixedSampleRate() const override { return SAMPLE_RATE; }   // tuning and envelopes use the constant
private:
    std::unordered_set<std::string> validNotes;
    
    // Core Audio Generators
    maxiOsc maxiOscillators[MAX_POLYPHONY];
    maxiEnv maxiEnvelopes[MAX_POLYPHONY];
    maxiFilter maxiFilters[MAX_POLYPHONY]; // NEW: Low-Pass Filters
    maxiOsc lfoOscillators[MAX_POLYPHONY]; // NEW: Low-Frequency Oscillators
    
    // Frequency & Glide Tracking
    double targetFrequencies[MAX_POLYPHONY] = {0.0};
    double currentFrequencies[MAX_POLYPHONY] = {0.0};
    
    bool maxiVoiceActive[MAX_POLYPHONY] = {false};
    std::string maxiNoteNames[MAX_POLYPHONY]; 
    unsigned long long voiceAge[MAX_POLYPHONY] = {0}; 
    
    std::recursive_mutex engineMutex;

    // --- Dynamic Parameters ---
    int waveType = 1; 
    float masterVolume = 0.15f;
    
    // New Synth Parameters
    // double filterCutoff = 20000.0;
    // double filterResonance = 1.0;
    // double lfoFreq = 0.0;
    // double lfoPitchDepth = 0.0;
    // double lfoAmpDepth = 0.0;
    // double glideTimeMs = 0.0;
    float filterCutoff = 20000.0f;
    float filterResonance = 1.0f;
    float lfoFreq = 0.0f;
    float lfoPitchDepth = 0.0f;
    float lfoAmpDepth = 0.0f;
    float glideTimeMs = 0.0f;

    // --- Pedal Tracking Variables ---
    bool pedalSustain = false;
    bool pedalSostenuto = false;
    bool pedalSoft = false;
    
    // Per-voice physical state
    bool isKeyHeld[MAX_POLYPHONY] = {false};
    bool isSostenutoLocked[MAX_POLYPHONY] = {false};

    // Soft Pedal Parameters
    // double softVolumeDrop = 0.6;   // Multiplier for master volume
    // double softLpfCutoff = 2000.0; // Cutoff when soft pedal is down
    double sostenutoToleranceMs = 10.0;
    std::chrono::time_point<std::chrono::steady_clock> sostenutoPressTime;
    // double smoothedVolume = 0.0;
    // double smoothedCutoff = 20000.0;


    float softVolumeDrop = 0.6f;
    float softLpfCutoff = 2000.0f;
    float smoothedVolume = 0.0f;
    float smoothedCutoff = 20000.0f;


    float defAttack = 10.0f;
    float defDecay = 10.0f;
    float defSustain = 1.0f;
    float defRelease = 300.0f;


    double parseNoteToFrequency(const std::string& noteName) {
        std::string name = noteName;
        if (name.rfind("note_", 0) == 0) name = name.substr(5); 
        if (name.empty()) return 440.0;

        char pitch = std::toupper(name[0]);
        int pitchClass = 0;
        switch (pitch) {
            case 'C': pitchClass = 0; break; case 'D': pitchClass = 2; break;
            case 'E': pitchClass = 4; break; case 'F': pitchClass = 5; break;
            case 'G': pitchClass = 7; break; case 'A': pitchClass = 9; break;
            case 'B': pitchClass = 11; break; default: return 440.0;
        }

        int cursor = 1;
        if (name.length() > 1) {
            if (name[cursor] == '#' || name[cursor] == 's' || name[cursor] == 'S') { pitchClass += 1; cursor++; } 
            else if (name[cursor] == 'b' || name[cursor] == 'B') { pitchClass -= 1; cursor++; }
        }

        int octave = 4; 
        if (cursor < name.length()) {
            try { octave = std::stoi(name.substr(cursor)); } catch (...) {}
        }
        int midiNote = (octave + 1) * 12 + pitchClass;
        return 440.0 * std::pow(2.0, (midiNote - 69.0) / 12.0);
    }

public:


    // --- IChannel overrides ---
    int getChannelCount() const override { return 1; }
    std::string getChannelName(int /*channel*/) const override { return "Main"; }
    void setChannelPreset(int /*channel*/, int /*preset*/) override { /* single channel, ignore */ }
    int getChannelPreset(int /*channel*/) const override { return 0; }
    void setChannelVolume(int /*channel*/, float /*vol*/) override { /* ignore */ }
    float getChannelVolume(int /*channel*/) const override { return 1.0f; }
    void setChannelMute(int /*channel*/, bool /*mute*/) override { /* ignore */ }
    bool getChannelMute(int /*channel*/) const override { return false; }
    MaxiEngine() {}
    ~MaxiEngine() override { shutdown(); }

    bool init(const std::map<std::string, std::string>& params) override {
        auto get = [&](const std::string& k, const std::string& d) {
            auto it = params.find(k);
            return (it != params.end()) ? it->second : d;
        };
        // Extract samples folder
        std::string samples_folder = get("samples_folder", "");
        if (samples_folder.empty()) {
            std::cerr << "[MaxiEngine] No samples_folder provided.\n";
            return false;
        }
        
        namespace fs = std::filesystem;
        validNotes.clear();

        // 1. Scan folder for valid notes
        if (fs::exists(samples_folder) && fs::is_directory(samples_folder)) {
            for (const auto& entry : fs::directory_iterator(samples_folder)) {
                if (entry.is_regular_file() && entry.path().extension() == ".wav") {
                    validNotes.insert(entry.path().stem().string());
                }
            }
        }
        std::cout << "--- MAXI ENGINE: Loaded " << validNotes.size() << " valid notes ---\n";

        // 2. Parse Dynamic JSON Parameters
        int buffer_size = params.count("buffer_size") ? std::stoi(params.at("buffer_size")) : 512;
        waveType = params.count("wave_type") ? std::stoi(params.at("wave_type")) : 1;
        masterVolume = params.count("volume") ? std::stof(params.at("volume")) : 0.15f;
        
        double p_atk = params.count("attack") ? std::stod(params.at("attack")) : (TUNING_ADSR_ATTACK_TIME_SEC * 1000.0);
        double p_dec = params.count("decay") ? std::stod(params.at("decay")) : (TUNING_ADSR_DECAY_TIME_SEC * 1000.0);
        double p_sus = params.count("sustain") ? std::stod(params.at("sustain")) : TUNING_ADSR_SUSTAIN_LEVEL;
        double p_rel = params.count("release") ? std::stod(params.at("release")) : (TUNING_ADSR_RELEASE_TIME_SEC * 1000.0);

        // NEW: Advanced Synth Parameters
        filterCutoff = params.count("filter_cutoff") ? std::stod(params.at("filter_cutoff")) : 20000.0;
        filterResonance = params.count("filter_resonance") ? std::stod(params.at("filter_resonance")) : 1.0;
        lfoFreq = params.count("lfo_freq") ? std::stod(params.at("lfo_freq")) : 0.0;
        lfoPitchDepth = params.count("lfo_pitch_depth") ? std::stod(params.at("lfo_pitch_depth")) : 0.0;
        lfoAmpDepth = params.count("lfo_amp_depth") ? std::stod(params.at("lfo_amp_depth")) : 0.0;
        glideTimeMs = params.count("glide_time_ms") ? std::stod(params.at("glide_time_ms")) : 0.0;

        softVolumeDrop = params.count("soft_volume_drop") ? std::stod(params.at("soft_volume_drop")) : 0.6;
        softLpfCutoff = params.count("soft_lpf_cutoff") ? std::stod(params.at("soft_lpf_cutoff")) : 2000.0;
        sostenutoToleranceMs = params.count("sostenuto_tolerance_ms") ? std::stod(params.at("sostenuto_tolerance_ms")) : 10.0;

        smoothedVolume = masterVolume;
        smoothedCutoff = filterCutoff;
        maxiSettings::setup(SAMPLE_RATE, 2, buffer_size);

        for (int i = 0; i < MAX_POLYPHONY; ++i) {
            maxiEnvelopes[i].setAttack(defAttack);
            maxiEnvelopes[i].setDecay(defDecay);
            maxiEnvelopes[i].setSustain(defSustain);
            maxiEnvelopes[i].setRelease(defRelease);
            maxiVoiceActive[i] = false;
            voiceAge[i] = 0;
            currentFrequencies[i] = 440.0;
            targetFrequencies[i] = 440.0;

            isKeyHeld[i] = false;
            isSostenutoLocked[i] = false;

        }
        
        pedalSustain = false;
        pedalSostenuto = false;
        pedalSoft = false;

        std::cout << "--- MAXI ENGINE: Initialized successfully ---\n";
        return true;
    }
    



    // --- IChannel overrides (already there) ---
    
    // --- UI overrides ---
    void drawCustomUI() override { renderUI(); }
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;

    void drawCustomChannelUI() override { renderChannelUI(); }
    void renderUI();
    void renderChannelUI();

    // --- Extended note events (forward to plain) ---
    bool noteOn(const std::string& noteName, float velocity, int channel,
                std::optional<double> timeToNextNote = std::nullopt,
                const std::any& extra = {}) override {
        return noteOn(noteName, timeToNextNote);
    }
    void noteOff(const std::string& noteName, int channel,
                const std::any& extra = {}) override {
        noteOff(noteName);
    }


    

    // bool noteOn(const std::string& note_name, std::optional<double> timeToNextNote) override {
    //     std::lock_guard<std::recursive_mutex> lock(engineMutex);
        
        
    //     // --- 1. Catch Pedals ---
    //     if (note_name == "sustain" || note_name == "note_sustain") {
    //         pedalSustain = true; return true;
    //     }
    //     if (note_name == "sostenuto" || note_name == "note_sostenuto") {
    //         pedalSostenuto = true;
    //         // Lock only the notes currently being physically held down!
    //         for (int i = 0; i < MAX_POLYPHONY; ++i) {
    //             if (maxiVoiceActive[i] && isKeyHeld[i]) {
    //                 isSostenutoLocked[i] = true;
    //             }
    //         }
    //         return true;
    //     }
    //     if (note_name == "soft" || note_name == "note_soft") {
    //         pedalSoft = true; return true;
    //     }
        
        
    //     if (!validNotes.count(note_name)) return false;

    //     double freq = parseNoteToFrequency(note_name); 
    //     int voiceToUse = -1;

    //     // 1. Find a completely free voice
    //     for (int i = 0; i < MAX_POLYPHONY; ++i) {
    //         if (!maxiVoiceActive[i]) { voiceToUse = i; break; }
    //     }

    //     // 2. SMART STEALING
    //     if (voiceToUse == -1) { 
    //         unsigned long long oldestAge = 0;
    //         for (int i = 0; i < MAX_POLYPHONY; ++i) {
    //             if (maxiEnvelopes[i].trigger == 0 && voiceAge[i] >= oldestAge) { 
    //                 oldestAge = voiceAge[i]; voiceToUse = i; 
    //             }
    //         }
    //         if (voiceToUse == -1) {
    //             oldestAge = 0;
    //             for (int i = 0; i < MAX_POLYPHONY; ++i) {
    //                 if (voiceAge[i] >= oldestAge) { oldestAge = voiceAge[i]; voiceToUse = i; }
    //             }
    //         }
    //     }

    //     // 3. Portamento / Glide Prep
    //     targetFrequencies[voiceToUse] = freq;
    //     // If glide is off OR the voice is starting from absolute silence, snap to pitch instantly
    //     if (glideTimeMs <= 0.0 || !maxiVoiceActive[voiceToUse] || maxiEnvelopes[voiceToUse].trigger == 0) {
    //         currentFrequencies[voiceToUse] = freq;
    //     }

    //     // 4. Activate Note
    //     maxiVoiceActive[voiceToUse] = true; 
    //     maxiNoteNames[voiceToUse] = note_name; 
    //     voiceAge[voiceToUse] = 0; 
        
    //     isKeyHeld[voiceToUse] = true;             // Mark finger as down
    //     isSostenutoLocked[voiceToUse] = false;    // New notes are not sostenuto locked


    //     maxiOscillators[voiceToUse].phaseReset(0.0);
    //     maxiEnvelopes[voiceToUse].trigger = 1;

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
            sostenutoPressTime = now; // RECORD THE EXACT TIME OF PRESS
            
            // Lock all notes currently being physically held down
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                if (maxiVoiceActive[i] && isKeyHeld[i]) {
                    isSostenutoLocked[i] = true;
                }
            }
            return true;
        }
        if (note_name == "soft" || note_name == "note_soft") {
            pedalSoft = true; return true;
        }
        
        // --- 2. Normal Note Logic ---
        if (!validNotes.count(note_name)) return false;

        double freq = parseNoteToFrequency(note_name); 
        int voiceToUse = -1;

        // Find a completely free voice
        for (int i = 0; i < MAX_POLYPHONY; ++i) {
            if (!maxiVoiceActive[i]) { voiceToUse = i; break; }
        }

        // SMART STEALING
        if (voiceToUse == -1) { 
            unsigned long long oldestAge = 0;
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                if (maxiEnvelopes[i].trigger == 0 && voiceAge[i] >= oldestAge) { 
                    oldestAge = voiceAge[i]; voiceToUse = i; 
                }
            }
            if (voiceToUse == -1) {
                oldestAge = 0;
                for (int i = 0; i < MAX_POLYPHONY; ++i) {
                    if (voiceAge[i] >= oldestAge) { oldestAge = voiceAge[i]; voiceToUse = i; }
                }
            }
        }

        // Portamento / Glide Prep
        targetFrequencies[voiceToUse] = freq;
        if (glideTimeMs <= 0.0 || !maxiVoiceActive[voiceToUse] || maxiEnvelopes[voiceToUse].trigger == 0) {
            currentFrequencies[voiceToUse] = freq;
        }

        // Activate Note
        maxiVoiceActive[voiceToUse] = true; 
        maxiNoteNames[voiceToUse] = note_name; 
        voiceAge[voiceToUse] = 0; 
        isKeyHeld[voiceToUse] = true;             // Mark finger as down
        
        // THE GRACE PERIOD LOGIC:
        // If sostenuto is active, and this note was played within 'tolerance' ms of the pedal press, lock it!
        double msSinceSostenuto = std::chrono::duration<double, std::milli>(now - sostenutoPressTime).count();
        if (pedalSostenuto && msSinceSostenuto <= sostenutoToleranceMs) {
            isSostenutoLocked[voiceToUse] = true;
        } else {
            isSostenutoLocked[voiceToUse] = false;
        }

        maxiOscillators[voiceToUse].phaseReset(0.0);
        maxiEnvelopes[voiceToUse].trigger = 1;

        return true;
    }

    void noteOff(const std::string& note_name) override {
        std::lock_guard<std::recursive_mutex> lock(engineMutex);
        

        // --- 1. Catch Pedal Releases ---
        if (note_name == "sustain" || note_name == "note_sustain") {
            pedalSustain = false;
            // Any notes that were being held by sustain but NOT physically held, go to release
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                if (maxiVoiceActive[i] && !isKeyHeld[i] && !isSostenutoLocked[i]) {
                    maxiEnvelopes[i].trigger = 0;
                }
            }
            return;
        }
        if (note_name == "sostenuto" || note_name == "note_sostenuto") {
            pedalSostenuto = false;
            // Unlock sostenuto notes, release them if sustain isn't holding them
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                isSostenutoLocked[i] = false;
                if (maxiVoiceActive[i] && !isKeyHeld[i] && !pedalSustain) {
                    maxiEnvelopes[i].trigger = 0;
                }
            }
            return;
        }
        if (note_name == "soft" || note_name == "note_soft") {
            pedalSoft = false;
            return;
        }


        int oldestVoiceIdx = -1;
        unsigned long long oldestAge = 0;

        for (int i = 0; i < MAX_POLYPHONY; ++i) {
            if (maxiVoiceActive[i] && maxiNoteNames[i] == note_name && maxiEnvelopes[i].trigger == 1) {
                if (voiceAge[i] >= oldestAge) {
                    oldestAge = voiceAge[i];
                    oldestVoiceIdx = i;
                }
            }
        }

        if (oldestVoiceIdx != -1) {
            isKeyHeld[oldestVoiceIdx] = false;

            if (!pedalSustain && !isSostenutoLocked[oldestVoiceIdx]) {
                maxiEnvelopes[oldestVoiceIdx].trigger = 0;
            }
        }
    }

    void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override {
        std::lock_guard<std::recursive_mutex> lock(engineMutex);
        
        // Calculate glide interpolation factor once per block
        double glideAlpha = 1.0;
        if (glideTimeMs > 0.0) {
            double glideSamples = (glideTimeMs / 1000.0) * SAMPLE_RATE;
            glideAlpha = 1.0 - std::exp(-1.0 / glideSamples); // Exponential smoothing
        }

        // Calculate active Soft Pedal effects
        double targetFilterCutoff = pedalSoft ? std::min(filterCutoff, softLpfCutoff) : filterCutoff;
        double targetMasterVolume = pedalSoft ? (masterVolume * softVolumeDrop) : masterVolume;


        for (unsigned long i = 0; i < frameCount; ++i) {
            // --- NEW: Parameter Smoothing (Audio Anti-Click) ---
            // Slides the current value 0.1% towards the target every sample (~2-3ms fade)
            smoothedVolume = (0.999 * smoothedVolume) + (0.001 * targetMasterVolume);
            smoothedCutoff = (0.999 * smoothedCutoff) + (0.001 * targetFilterCutoff);


            double currentSampleMix = 0.0;
            
            for (int v = 0; v < MAX_POLYPHONY; ++v) {
                if (!maxiVoiceActive[v]) continue;
                voiceAge[v]++; 

                // A. Portamento (Glide) Smoothing
                if (glideAlpha < 1.0) {
                    currentFrequencies[v] += (targetFrequencies[v] - currentFrequencies[v]) * glideAlpha;
                } else {
                    currentFrequencies[v] = targetFrequencies[v];
                }

                // B. LFO Modulation
                double lfoValue = 0.0;
                if (lfoFreq > 0.0) {
                    lfoValue = lfoOscillators[v].sinewave(lfoFreq); // Generates -1.0 to 1.0
                }
                
                // Apply Vibrato (Pitch Shift)
                double modulatedFreq = currentFrequencies[v] + (lfoValue * lfoPitchDepth);

                // C. Wave Generation
                double wave = 0.0;
                switch (waveType) {
                    case 0: wave = maxiOscillators[v].sinewave(modulatedFreq); break;
                    case 1: wave = maxiOscillators[v].saw(modulatedFreq); break;
                    case 2: wave = maxiOscillators[v].square(modulatedFreq); break;
                    case 3: wave = maxiOscillators[v].triangle(modulatedFreq); break;
                    case 4: wave = maxiOscillators[v].noise(); break;
                    default: wave = maxiOscillators[v].saw(modulatedFreq); break;
                }

                // D. Envelopes & Tremolo (Amp Modulation)
                double adsrVolume = maxiEnvelopes[v].adsr(1.0, maxiEnvelopes[v].trigger);
                
                // Apply Tremolo (Volume Ducking)
                if (lfoAmpDepth > 0.0) {
                    // Shift LFO from [-1.0, 1.0] to [0.0, 1.0], then scale by depth
                    double ampMod = 1.0 - (lfoAmpDepth * 0.5 * (lfoValue + 1.0));
                    adsrVolume *= ampMod;
                }
                
                if (maxiEnvelopes[v].trigger == 0 && adsrVolume < 0.005) { 
                    maxiVoiceActive[v] = false; 
                    adsrVolume = 0.0; 
                }

                // E. Filter (Low-Pass)
                if (filterCutoff < 20000.0) {
                    wave = maxiFilters[v].lores(wave, filterCutoff, filterResonance);
                }

                currentSampleMix += wave * adsrVolume;
            }
            
            // float final_sample = std::clamp((float)(currentSampleMix * masterVolume), -1.0f, 1.0f);
            float final_sample = std::clamp((float)(currentSampleMix * smoothedVolume), -1.0f, 1.0f);
            outputBuffer[i*2] = final_sample;
            outputBuffer[i*2+1] = final_sample;
        }
    }

    void shutdown() override {
        std::lock_guard<std::recursive_mutex> lock(engineMutex);
        validNotes.clear();
        for (int i = 0; i < MAX_POLYPHONY; ++i) {
            maxiVoiceActive[i] = false;
            maxiEnvelopes[i].trigger = 0;
            voiceAge[i] = 0;
        }
        // Safely reset pedals
        pedalSustain = false;
        pedalSostenuto = false;
        pedalSoft = false;
    }
};








// ============================================================================
// UI rendering for MaxiEngine
// ============================================================================
inline void MaxiEngine::renderUI() {
    // --- Master ---
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("MASTER");
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::SliderFloat("Volume", &masterVolume, 0.0f, 1.0f, "%.2f");

    // --- Waveform ---
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("WAVEFORM");
    ImGui::PopStyleColor();
    ImGui::Separator();
    static const char* waveNames[] = {"Sine", "Saw", "Square", "Triangle", "Noise"};
    ImGui::Combo("Type", &waveType, waveNames, IM_ARRAYSIZE(waveNames));

    // --- Envelope (ADSR) ---
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("ENVELOPE (ADSR)");
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::SliderFloat("Attack (ms)", &defAttack, 0.0f, 200.0f, "%.1f");
    ImGui::SliderFloat("Decay (ms)", &defDecay, 0.0f, 200.0f, "%.1f");
    ImGui::SliderFloat("Sustain", &defSustain, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Release (ms)", &defRelease, 0.0f, 1000.0f, "%.1f");
    // Update all voices with new ADSR
    for (int i = 0; i < MAX_POLYPHONY; ++i) {
        maxiEnvelopes[i].setAttack(defAttack);
        maxiEnvelopes[i].setDecay(defDecay);
        maxiEnvelopes[i].setSustain(defSustain);
        maxiEnvelopes[i].setRelease(defRelease);
    }

    // --- Filter ---
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("FILTER");
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::SliderFloat("Cutoff (Hz)", &filterCutoff, 20.0f, 20000.0f, "%.0f");
    ImGui::SliderFloat("Resonance", &filterResonance, 0.5f, 10.0f, "%.1f");

    // --- LFO ---
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("LFO");
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::SliderFloat("Frequency (Hz)", &lfoFreq, 0.0f, 20.0f, "%.1f");
    ImGui::SliderFloat("Pitch Depth", &lfoPitchDepth, 0.0f, 12.0f, "%.1f");
    ImGui::SliderFloat("Amp Depth", &lfoAmpDepth, 0.0f, 1.0f, "%.2f");

    // --- Glide ---
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("GLIDE");
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::SliderFloat("Glide Time (ms)", &glideTimeMs, 0.0f, 500.0f, "%.1f");

    // --- Pedals ---
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("PEDALS");
    ImGui::PopStyleColor();
    ImGui::Separator();
    bool soft = pedalSoft;
    ImGui::Checkbox("Soft Pedal", &soft);
    pedalSoft = soft;
}


inline void MaxiEngine::renderChannelUI() {
    ImGui::Text("This engine supports only one channel.");
}





/*------------------TODOS------------------
1) replace clamp with smooth of VoiceManager.h, i have a strange good one with abs x in denominator
2) make al haradcoded values dynamic parameters
3) i can't remember the rest now
*/


// ─── Raylib screen: lepp_fxui.exe "panel" ────────────────────────────────────
inline bool MaxiEngine::createRaylibScreen() {
    using namespace fxpanel;
    auto env = [this](float& field, float lo, float hi, const char* label) {
        float* p = &field;
        return knob(label, "ENVELOPE", lo, hi, [p] { return *p; }, [this, p](float v) {
            *p = v;
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                maxiEnvelopes[i].setAttack(defAttack); maxiEnvelopes[i].setDecay(defDecay);
                maxiEnvelopes[i].setSustain(defSustain); maxiEnvelopes[i].setRelease(defRelease);
            }
        });
    };
    std::vector<Row> rows = {
        knob("VOLUME", "MASTER", masterVolume, 0.f, 1.f),
        selector("WAVE", "MASTER", { "Sine", "Saw", "Square", "Triangle", "Noise" }, [this] { return (float)waveType; }, [this](float v) { waveType = (int)std::lround(v); }),
        toggle("SOFT PEDAL", "MASTER", [this] { return pedalSoft ? 1.f : 0.f; }, [this](float v) { pedalSoft = v > 0.5f; }),
        env(defAttack, 0.f, 200.f, "ATTACK"), env(defDecay, 0.f, 200.f, "DECAY"), env(defSustain, 0.f, 1.f, "SUSTAIN"), env(defRelease, 0.f, 1000.f, "RELEASE"),
        knob("CUTOFF", "FILTER", filterCutoff, 20.f, 20000.f), knob("RESONANCE", "FILTER", filterResonance, 0.5f, 10.f),
        knob("RATE", "LFO", lfoFreq, 0.f, 20.f), knob("PITCH", "LFO", lfoPitchDepth, 0.f, 12.f), knob("AMP", "LFO", lfoAmpDepth, 0.f, 1.f),
        knob("GLIDE", "LFO", glideTimeMs, 0.f, 500.f),
    };
    return open(m_ui, this, "panel", "LEPP Synth", std::move(rows));
}
