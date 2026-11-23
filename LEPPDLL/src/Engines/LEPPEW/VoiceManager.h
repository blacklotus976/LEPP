#ifndef AUDIOENGINE_VOICEMANAGER_H
#define AUDIOENGINE_VOICEMANAGER_H

#include <atomic>
#include <mutex>
#include <cmath>
#include <cctype>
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
#include <fstream>
#include <shobjidl.h>   // the folder picker (IFileOpenDialog)
#include <shlobj.h>
#include "dr_wav.h"
#include "RtLog.h"
#include "FxPanel.h"
#include <chrono>



#include "imgui.h"
#include <filesystem>   



// --- RETAINED MEMORY CONSTANTS ---
#define MAX_RETRIGGERS_PER_NOTE_THISFILESTUPIDCOMPILERERROR 4 
#define NOTE_NAME_MAX_LEN_THISFILESTUPIDCOMPILERERROR 16
#define INCLUDE_PEDALS 1

const float LPF_ALPHAS_THISFILESTUPIDCOMPILERERROR[] = {
    0.01f,  // OFF
    0.85f,  // ATTACK 
    0.50f,  // DECAY
    0.45f,  // SUSTAIN
    0.15f,  // RELEASE 
    0.05f   // RETRIGGER_FADE 
};

// Note: SAMPLE_RATE is assumed to be defined in ENGINES_PARAMS.h
const float A_SAMPLES_THISFILESTUPIDCOMPILERERROR = (float)TUNING_ADSR_ATTACK_TIME_SEC * SAMPLE_RATE;
const float D_SAMPLES_THISFILESTUPIDCOMPILERERROR = (float)TUNING_ADSR_DECAY_TIME_SEC * SAMPLE_RATE;
const float S_LEVEL_THISFILESTUPIDCOMPILERERROR = TUNING_ADSR_SUSTAIN_LEVEL;
const float R_SAMPLES_THISFILESTUPIDCOMPILERERROR = (float)TUNING_ADSR_RELEASE_TIME_SEC * SAMPLE_RATE;

const float A_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR = 1.0f / A_SAMPLES_THISFILESTUPIDCOMPILERERROR;
const float D_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR = 1.0f / D_SAMPLES_THISFILESTUPIDCOMPILERERROR;
const float R_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR = 1.0f / R_SAMPLES_THISFILESTUPIDCOMPILERERROR;

const float FAST_R_SAMPLES_THISFILESTUPIDCOMPILERERROR = R_SAMPLES_THISFILESTUPIDCOMPILERERROR / 5.0f;
const float FAST_R_INV_THISFILESTUPIDCOMPILERERROR = 1.0f / FAST_R_SAMPLES_THISFILESTUPIDCOMPILERERROR;

enum ADSRState_THISFILESTUPIDCOMPILERERROR { 
    STATE_OFF_THISFILESTUPIDCOMPILERERROR = 0, 
    STATE_ATTACK_THISFILESTUPIDCOMPILERERROR = 1, 
    STATE_DECAY_THISFILESTUPIDCOMPILERERROR = 2, 
    STATE_SUSTAIN_THISFILESTUPIDCOMPILERERROR = 3, 
    STATE_RELEASE_THISFILESTUPIDCOMPILERERROR = 4,
    STATE_RETRIGGER_FADE_THISFILESTUPIDCOMPILERERROR = 5  // <--- The "Choke" state
};




// --- SETTINGS ---// --- SETTINGS ---

// #define LPF_SMOOTHING_TIME_MS 20.0f // 20ms is the "Goldilocks" value

// // --- THE CALCULATION (Inside your setup or where SAMPLE_RATE is defined) ---
// // This ensures that whether you are at 44.1k or 96k, the glide takes exactly 20ms.
// const float samplesToGlide = (LPF_SMOOTHING_TIME_MS / 1000.0f) * SAMPLE_RATE;

// const float LPF_GLIDE_RESPONSIVENESS = 1.0f / samplesToGlide;
// const float LPF_GLIDE_FRICTION = 1.0f - LPF_GLIDE_RESPONSIVENESS;

// #define USE_AMP_INTERPOLATION 1

// #define LPF_INTGERPOLATION_STEP 0.0005f// Step size for dynamic LPF alpha interpolation
// #define USE_INTERPOLATION 1
// #define LOW_PASS_FILTER_CONST 0.95f // Percentage of new info in low-pass filter
// #define DYNAMIC_OR_STATIC_LPF 1
// // LPF Alpha settings (0.0 to 1.0)
// // Lower = More filtering (cleaner), Higher = More high frequencies (sparkle)
// const float LPF_ALPHAS_THISFILESTUPIDCOMPILERERROR[] = {
//     0.01f,  // OFF
//     0.85f,  // ATTACK (Higher alpha = more "air" and "sparkle")
//     0.50f,  // DECAY
//     0.45f,  // SUSTAIN
//     0.15f,  // RELEASE (Still kills hiss, but sounds more natural)
//     0.05f   // RETRIGGER_FADE (Keep this low to prevent pops)
// };
// #define MAX_RETRIGGERS_PER_NOTE_THISFILESTUPIDCOMPILERERROR 4 // Allows 1 active + 3 tailing off
// #define USE_STEREO_OUTPUT 0 // Set to 0 for Mono behavior
// #define UPDATE_ADSR_EVERY_BUFFER_OR_EVERY_SAMPLE 1 // Set to 1 to update every sample (more accurate, more CPU). 0 = once per buffer.
// #define USE_DYNAMIC_GAIN 1 //NOT SURE IF IT SBETTER AT 0 OR NO 1

// // --- DEBUG FLAGS ---
// #define VM_ENABLE_DEBUG 0
// #define VM_DISABLE_CLEANUP_DEBUG 0 

// // --- CRITICAL CONSTANT FOR STRING SAFETY ---
// #define NOTE_NAME_MAX_LEN_THISFILESTUPIDCOMPILERERROR 16

// // --- RETAINED CONSTANTS ---
// // Note: SAMPLE_RATE is assumed to be defined in ENGINES_PARAMS.h
// const float A_SAMPLES_THISFILESTUPIDCOMPILERERROR = (float)TUNING_ADSR_ATTACK_TIME_SEC * SAMPLE_RATE;
// const float D_SAMPLES_THISFILESTUPIDCOMPILERERROR = (float)TUNING_ADSR_DECAY_TIME_SEC * SAMPLE_RATE;
// const float S_LEVEL_THISFILESTUPIDCOMPILERERROR = TUNING_ADSR_SUSTAIN_LEVEL;
// const float R_SAMPLES_THISFILESTUPIDCOMPILERERROR = (float)TUNING_ADSR_RELEASE_TIME_SEC * SAMPLE_RATE;

// // Corrected: R_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR was incorrectly defined in your original code.
// const float A_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR = 1.0f / A_SAMPLES_THISFILESTUPIDCOMPILERERROR;
// const float D_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR = 1.0f / D_SAMPLES_THISFILESTUPIDCOMPILERERROR;
// const float R_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR = 1.0f / R_SAMPLES_THISFILESTUPIDCOMPILERERROR;

// const float FAST_R_SAMPLES_THISFILESTUPIDCOMPILERERROR = R_SAMPLES_THISFILESTUPIDCOMPILERERROR / 5.0f; // Faster release for retriggered notes
// const float FAST_R_INV_THISFILESTUPIDCOMPILERERROR = 1.0f / FAST_R_SAMPLES_THISFILESTUPIDCOMPILERERROR;

// --- RETAINED ENUM (Matching Note.h) ---
// enum ADSRState { 
//     STATE_OFF_THISFILESTUPIDCOMPILERERROR = 0, 
//     STATE_ATTACK_THISFILESTUPIDCOMPILERERROR = 1, 
//     STATE_DECAY_THISFILESTUPIDCOMPILERERROR = 2, 
//     STATE_SUSTAIN_THISFILESTUPIDCOMPILERERROR = 3, 
//     STATE_RELEASE_THISFILESTUPIDCOMPILERERROR = 4,
//     STATE_RETRIGGER_FADE_THISFILESTUPIDCOMPILERERROR = 5  // <--- The "Choke" state
// };

class VoiceManager : public IMusicEngine {
public:
    int fixedSampleRate() const override { return SAMPLE_RATE; }   // tuning and envelopes use the constant
private:
    // Real, confirmed bug (not hypothetical): ControlPanel::wireInputToApi()'s
    // keyboard-hook/MIDI-in path sends names like "note_60" (a raw MIDI note
    // NUMBER), but this engine's samples are loaded keyed by pitch-letter
    // filenames ("note_A0", "note_C#4", ... -- see the real_samples_wav
    // folder). nameToIdMap.find("note_60") therefore NEVER matches anything,
    // so every keyboard/MIDI note into this engine silently produced no
    // sound. SoundFontEngine already tolerates both formats (see its
    // parseNoteToMidi() for the identical numeric-vs-letter split) -- this
    // mirrors that same fix here. A non-numeric name (a real pitch name, or
    // one of the pedal control strings) passes through unchanged.
    static std::string normalizeNoteName(const std::string& raw) {
        std::string body = raw;
        bool hadPrefix = body.rfind("note_", 0) == 0;
        if (hadPrefix) body = body.substr(5);
        if (body.empty() || !std::all_of(body.begin(), body.end(),
                [](unsigned char c) { return std::isdigit(c); })) {
            return raw; // not a bare MIDI number -- already a pitch name or a pedal string
        }
        int midi = std::clamp(std::stoi(body), 0, 127);
        static const char* names[] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
        int octave = midi / 12 - 1;
        return "note_" + std::string(names[midi % 12]) + std::to_string(octave);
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
    

    struct NoteVoiceStack {
        int voices[MAX_RETRIGGERS_PER_NOTE_THISFILESTUPIDCOMPILERERROR];
        int count = 0;

        void push(int voiceIdx) {
            if (count < MAX_RETRIGGERS_PER_NOTE_THISFILESTUPIDCOMPILERERROR) {
                voices[count++] = voiceIdx;
            } else {
                // If full, drop the oldest (FIFO)
                for(int i = 0; i < MAX_RETRIGGERS_PER_NOTE_THISFILESTUPIDCOMPILERERROR - 1; ++i) voices[i] = voices[i+1];
                voices[MAX_RETRIGGERS_PER_NOTE_THISFILESTUPIDCOMPILERERROR - 1] = voiceIdx;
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
// 			envelopeState[i].store(STATE_OFF_THISFILESTUPIDCOMPILERERROR);
// 			releaseStartAmp[i] = 0.0f;
// 			voiceNoteNames[i][0] = '\0'; // Initialize C-string to empty
// #if USE_DYNAMIC_GAIN == 1
//             gainTable[i] = (i == 0) ? 0.0f : 0.25f / std::sqrt((float)i);
// #endif
// 		}
// 	}
// 	~VoiceManager() = default;

VoiceManager() {
        for (int i = 0; i < MAX_POLYPHONY; ++i) {
            voiceStatus[i].store(0); 
            envelopeState[i].store(STATE_OFF_THISFILESTUPIDCOMPILERERROR);
            releaseStartAmp[i] = 0.0f;
            voiceNoteNames[i][0] = '\0'; 
            gainTable[i] = (i == 0) ? 0.0f : 0.25f / std::sqrt((float)i);
        }
    }

    ~VoiceManager() override { shutdown(); }

    bool init(const std::map<std::string, std::string>& params) override {
        

        auto get = [&](const std::string& k, const std::string& d) {
            auto it = params.find(k);
            return (it != params.end()) ? it->second : d;
        };
        std::string samples_folder = get("samples_folder", "");
        if (samples_folder.empty()) {
            std::cerr << "[VoiceManager] No samples_folder provided.\n";
            return false;
        }


        // 1. Load from JSON (with your default fallbacks)
        USE_AMP_INTERPOLATION = params.count("use_amp_interpolation") ? std::stoi(params.at("use_amp_interpolation")) : 1;
        USE_INTERPOLATION = params.count("use_interpolation") ? std::stoi(params.at("use_interpolation")) : 1;
        DYNAMIC_OR_STATIC_LPF = params.count("dynamic_or_static_lpf") ? std::stoi(params.at("dynamic_or_static_lpf")) : 1;
        USE_STEREO_OUTPUT = params.count("use_stereo_output") ? std::stoi(params.at("use_stereo_output")) : 0;
        UPDATE_ADSR_EVERY_BUFFER_OR_EVERY_SAMPLE = params.count("update_adsr_every_sample") ? std::stoi(params.at("update_adsr_every_sample")) : 1;
        USE_DYNAMIC_GAIN = params.count("use_dynamic_gain") ? std::stoi(params.at("use_dynamic_gain")) : 1;
        
        LPF_SMOOTHING_TIME_MS = params.count("lpf_smoothing_time_ms") ? std::stof(params.at("lpf_smoothing_time_ms")) : 20.0f;
        LOW_PASS_FILTER_CONST = params.count("low_pass_filter_const") ? std::stof(params.at("low_pass_filter_const")) : 0.95f;
        LPF_INTGERPOLATION_STEP = params.count("lpf_interpolation_step") ? std::stof(params.at("lpf_interpolation_step")) : 0.0005f;

        // 2. RECALCULATE THE DEPENDENT MATH
        samplesToGlide = (LPF_SMOOTHING_TIME_MS / 1000.0f) * SAMPLE_RATE;
        LPF_GLIDE_RESPONSIVENESS = 1.0f / samplesToGlide;
        LPF_GLIDE_FRICTION = 1.0f - LPF_GLIDE_RESPONSIVENESS;




#if INCLUDE_PEDALS == 1
        // --- 3. Load Pedal Parameters ---
        softVolumeDrop = params.count("soft_volume_drop") ? std::stof(params.at("soft_volume_drop")) : 0.6f;
        softLpfCutoff = params.count("soft_lpf_cutoff") ? std::stof(params.at("soft_lpf_cutoff")) : 2000.0f;
        sostenutoToleranceMs = params.count("sostenuto_tolerance_ms") ? std::stod(params.at("sostenuto_tolerance_ms")) : 10.0;

        smoothedVolumeMult = 1.0f;
        smoothedCutoff = 20000.0f;
        softMasterLpfStateL = 0.0f;
        softMasterLpfStateR = 0.0f;

        pedalSustain = false;
        pedalSostenuto = false;
        pedalSoft = false;
        
        for (int i = 0; i < MAX_POLYPHONY; ++i) {
            isKeyHeld[i] = false;
            isSostenutoLocked[i] = false;
        }
#endif

        {   // the tape put in last time wins over the config
            std::ifstream saved("lepp_samples_folder.txt"); std::string line;
            if (std::getline(saved, line) && !line.empty() && std::filesystem::is_directory(line)) samples_folder = line;
        }
        m_samplesFolder = samples_folder;
        return loadSamples(samples_folder);
    }

    void shutdown() override {
        rawWavData.clear();
        voiceConfigs.clear();
        nameToIdMap.clear();
#if INCLUDE_PEDALS == 1
        pedalSustain = false;
        pedalSostenuto = false;
        pedalSoft = false;
#endif
    }

    bool loadSamples(const std::string& folder_path) {
        namespace fs = std::filesystem;
        rawWavData.clear();
        voiceConfigs.clear();
        nameToIdMap.clear();

        if (!fs::exists(folder_path) || !fs::is_directory(folder_path)) {
            std::cerr << "[VoiceManager] Error: Samples folder not found: " << folder_path << std::endl;
            return false;
        }

        std::cout << "--- VoiceManager: Loading Raw WAVs directly ---\n";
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
        std::cout << "[VoiceManager] Loaded " << voiceConfigs.size() << " samples." << std::endl;
        return !voiceConfigs.empty();
    }




    // --- UI overrides ---
    void drawCustomUI() override { renderUI(); }
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;

    void drawCustomChannelUI() override { renderChannelUI(); }
    void renderUI();
    void renderChannelUI();


    // --- Extended note events (forward to plain noteOn/Off) ---
    // The graphics cache is pushed HERE, not in the plain 2-arg overloads
    // below — this is the only place real velocity/channel are actually
    // known (VoiceManager itself is single-channel and ignores both when
    // producing sound, but a visualizer reading this cache still wants
    // what the caller asked for).
    bool noteOn(const std::string& noteName, float velocity, int channel,
                std::optional<double> timeToNextNote = std::nullopt,
                const std::any& extra = {}) override {
        return noteOn(noteName, timeToNextNote);
    }
    void noteOff(const std::string& noteName, int channel,
                const std::any& extra = {}) override {
        noteOff(noteName);
    }

	// ... (noteOn and noteOff remain the same) ...
    bool noteOn(const std::string& rawNoteName, std::optional<double> timeToNextNote) override {
        const std::string noteName = normalizeNoteName(rawNoteName);
        std::lock_guard<std::recursive_mutex> lock(voiceControlMutex);
        
#if INCLUDE_PEDALS == 1
        auto now = std::chrono::steady_clock::now();

        // --- 1. Catch Pedals ---
        if (noteName == "sustain" || noteName == "note_sustain") {
            pedalSustain = true; return true;
        }
        if (noteName == "sostenuto" || noteName == "note_sostenuto") {
            pedalSostenuto = true;
            sostenutoPressTime = now;
            // Lock all notes currently physically held down
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                if (voiceStatus[i].load() != 0 && isKeyHeld[i]) {
                    isSostenutoLocked[i] = true;
                }
            }
            return true;
        }
        if (noteName == "soft" || noteName == "note_soft") {
            pedalSoft = true; return true;
        }
#endif




        // 1. Map note name to ID
        auto it = nameToIdMap.find(noteName);
        if (it == nameToIdMap.end()) {
            rtlog::post("[VoiceManager] note rejected (not in sample map, pick the Keyboard/MIDI -> LEPPEW layer): ", noteName.c_str());
            return false;
        }
        // if (it == nameToIdMap.end()) return false;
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
        std::strncpy(voiceNoteNames[voiceIndex], noteName.c_str(), NOTE_NAME_MAX_LEN_THISFILESTUPIDCOMPILERERROR);

        // 5. ENVELOPE & STATUS RESET
        // We use memory_order_release to ensure the pointers/lengths above 
        // are visible to the audio thread before the status becomes "1"
        int jitter = rand() % 32;
        samplePosition[voiceIndex].store(jitter, std::memory_order_relaxed);
        envelopeSamplesElapsed[voiceIndex].store(0, std::memory_order_relaxed);
        envelopeState[voiceIndex].store(STATE_ATTACK_THISFILESTUPIDCOMPILERERROR, std::memory_order_relaxed);

#if INCLUDE_PEDALS == 1
        isKeyHeld[voiceIndex] = true; // MARK FINGER DOWN
        // Grace Period Logic
        double msSinceSostenuto = std::chrono::duration<double, std::milli>(now - sostenutoPressTime).count();
        if (pedalSostenuto && msSinceSostenuto <= sostenutoToleranceMs) {
            isSostenutoLocked[voiceIndex] = true;
        } else {
            isSostenutoLocked[voiceIndex] = false;
        }
#endif

    

        if (DYNAMIC_OR_STATIC_LPF == 1){
        // --- ADD THESE THREE LINES ---
            voiceLPFStateL[voiceIndex] = 0.0f; // Clear audio memory (L)
            voiceLPFStateR[voiceIndex] = 0.0f; // Clear audio memory (R)
            voiceCurrentAlpha[voiceIndex] = LPF_ALPHAS_THISFILESTUPIDCOMPILERERROR[STATE_ATTACK_THISFILESTUPIDCOMPILERERROR]; // Set filter to "Attack" brightness immediately
        }

        // Final step: push to FIFO and activate
        pitchToVoiceMap[noteID].push(voiceIndex); 
        voiceStatus[voiceIndex].store(1, std::memory_order_release);
        
        return true;
    }
    
    void noteOff(const std::string& rawNoteName) override {
        const std::string noteName = normalizeNoteName(rawNoteName);
        std::lock_guard<std::recursive_mutex> lock(voiceControlMutex);
        
#if INCLUDE_PEDALS == 1
        // --- 1. Catch Pedal Releases ---
        if (noteName == "sustain" || noteName == "note_sustain") {
            pedalSustain = false;
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                if (voiceStatus[i].load() == 1 && !isKeyHeld[i] && !isSostenutoLocked[i]) {
                    int state = envelopeState[i].load();
                    if (state != STATE_RELEASE_THISFILESTUPIDCOMPILERERROR && state != STATE_OFF_THISFILESTUPIDCOMPILERERROR) {
                        releaseStartAmp[i] = calculateAmplitude(i); 
                        envelopeState[i].store(STATE_RELEASE_THISFILESTUPIDCOMPILERERROR, std::memory_order_release);
                        envelopeSamplesElapsed[i].store(0, std::memory_order_relaxed);
                    }
                }
            }
            return;
        }
        if (noteName == "sostenuto" || noteName == "note_sostenuto") {
            pedalSostenuto = false;
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                isSostenutoLocked[i] = false;
                if (voiceStatus[i].load() == 1 && !isKeyHeld[i] && !pedalSustain) {
                    int state = envelopeState[i].load();
                    if (state != STATE_RELEASE_THISFILESTUPIDCOMPILERERROR && state != STATE_OFF_THISFILESTUPIDCOMPILERERROR) {
                        releaseStartAmp[i] = calculateAmplitude(i); 
                        envelopeState[i].store(STATE_RELEASE_THISFILESTUPIDCOMPILERERROR, std::memory_order_release);
                        envelopeSamplesElapsed[i].store(0, std::memory_order_relaxed);
                    }
                }
            }
            return;
        }
        if (noteName == "soft" || noteName == "note_soft") {
            pedalSoft = false; return;
        }
#endif
        
        
        
        
        
        
        
        
        
        
        
        auto it = nameToIdMap.find(noteName);
        if (it == nameToIdMap.end()) return;
        int noteID = it->second;

        if (pitchToVoiceMap[noteID].count > 0) {
            // 1. Identify the OLDEST voice (index 0)
            int voiceIdx = pitchToVoiceMap[noteID].voices[0]; 
#if INCLUDE_PEDALS == 1
            isKeyHeld[voiceIdx] = false;
#endif
            // std::cout << "[DE-ALLOCATING] NoteOff for " << noteName << ". Targeting oldest: Voice " << voiceIdx << std::endl;

            // 2. Put only the oldest voice into release
            if (voiceStatus[voiceIdx].load() == 1) {
                int current_state = envelopeState[voiceIdx].load();
                if (current_state != STATE_RELEASE_THISFILESTUPIDCOMPILERERROR && current_state != STATE_OFF_THISFILESTUPIDCOMPILERERROR) {
                    
#if INCLUDE_PEDALS == 1
                    if (!pedalSustain && !isSostenutoLocked[voiceIdx]) {
                        releaseStartAmp[voiceIdx] = calculateAmplitude(voiceIdx); 
                        envelopeState[voiceIdx].store(STATE_RELEASE_THISFILESTUPIDCOMPILERERROR, std::memory_order_release);
                        envelopeSamplesElapsed[voiceIdx].store(0, std::memory_order_relaxed); 
                    }

#else
                    releaseStartAmp[voiceIdx] = calculateAmplitude(voiceIdx); 
                    envelopeState[voiceIdx].store(STATE_RELEASE_THISFILESTUPIDCOMPILERERROR, std::memory_order_release);
                    envelopeSamplesElapsed[voiceIdx].store(0, std::memory_order_relaxed); 
#endif
                    
                    
                    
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

        if (UPDATE_ADSR_EVERY_BUFFER_OR_EVERY_SAMPLE == 0){
            updateADSRState_AVX(frameCount);
        }

        // SNAPSHOT: Move atomic loads outside the frame loop
        // if (USE_AMP_INTERPOLATION ==1) {
        alignas(32) float ampSteps[MAX_POLYPHONY] = {0};
        alignas(32) float currentRampAmps[MAX_POLYPHONY] = {0};
        float invFrameCount = 1.0f / (float)frameCount;
        // }
        // else {
        alignas(32) float cachedAmps[MAX_POLYPHONY] = {0};
        // }

        
        alignas(32) bool activeMask[MAX_POLYPHONY] ={false};
        // const std::vector<float>* cachedPointers[MAX_POLYPHONY];
        const float* cachedRawPointers[MAX_POLYPHONY]= { nullptr }; // Changed from std::vector*
        // --- NEW: Local cache for Task 2 (Atomic Bottleneck) ---
        size_t localPositions[MAX_POLYPHONY]= { 0 }; 
        static alignas(32) float silence[1024] = {0.0f};

        // if (DYNAMIC_OR_STATIC_LPF == 1){
        alignas(32) int cachedStates[MAX_POLYPHONY]; // ADD THIS
        // }

        // Panning Coefficients (Fixed to Center for now)
        alignas(32) float panL[MAX_POLYPHONY] = {0};
        alignas(32) float panR[MAX_POLYPHONY] = {0};
        

        // if (USE_DYNAMIC_GAIN == 1) {
        int activeCount = 0; // Initialize at 0 every buffer'
        // }


        for (int i = 0; i < MAX_POLYPHONY; ++i) {

            if (voiceStatus[i].load(std::memory_order_acquire) == 1) {
                // Logic happens ONCE per block here
                float amp = calculateAmplitude(i); 

                if (USE_AMP_INTERPOLATION ==1) {
                    // If the voice just started, don't ramp from 0 (prevents fade-in click)
                    // if (lastBufferAmps[i] < 0.00001f && amp > 0.00001f) {
                    //     lastBufferAmps[i] = amp; 
                    // }
                    
                    currentRampAmps[i] = lastBufferAmps[i];
                    ampSteps[i] = (amp - lastBufferAmps[i]) * invFrameCount;
                    lastBufferAmps[i] = amp; // Store for next buffer call
                    activeMask[i] = (amp > 0.00001f || currentRampAmps[i] > 0.00001f);
                }
                else{
                    cachedAmps[i] = amp;
                    activeMask[i] = (amp > 0.00001f); // This is your isVoiceActive fix
                }


                if (USE_DYNAMIC_GAIN == 1) {
                    if (activeMask[i]) {
                            activeCount++; // <--- INCREASED HERE
                    }
                }

                cachedRawPointers[i] = voiceConfigsPointers[i].load(std::memory_order_relaxed);

                // --- NEW: Snapshots for the hot loop ---
                localPositions[i] = samplePosition[i].load(std::memory_order_relaxed);
                if (USE_STEREO_OUTPUT == 1) {
                    // Constant Power Panning (Center = 0.707 for both)
                    panL[i] = 0.7071f; 
                    panR[i] = 0.7071f;
                }
                else {
                    panL[i] = 1.0f;
                    panR[i] = 1.0f;
                }

        
                if (DYNAMIC_OR_STATIC_LPF == 1) {
                    cachedStates[i] = envelopeState[i].load(std::memory_order_relaxed);
                }

            } else {
                if (USE_AMP_INTERPOLATION ==1) {
                    ampSteps[i] = 0.0f;
                    currentRampAmps[i] = 0.0f;
                    // Important: keep lastBufferAmps[i] at 0 so the "First Buffer" 
                    // detection works when the voice eventually restarts.
                    lastBufferAmps[i] = 0.0f; 
                }
                else{
                    cachedAmps[i] = 0.0f;
                }

                activeMask[i] = false;
                cachedRawPointers[i] = silence ; //nullptr;
                localPositions[i] = 0;

                if (DYNAMIC_OR_STATIC_LPF == 1) {
                    cachedStates[i] = 0;
                }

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

        float gainIncrement = 0.0f;
        const float FIXED_GAIN = 1.0f / (float)MAX_POLYPHONY;


        if (USE_DYNAMIC_GAIN == 1) {
            // 1. Calculate the ideal target gain for this buffer
            // We use 1/sqrt(activeCount) so 10 notes don't sound 10x quieter than 1 note.
            float targetGain = gainTable[std::min(activeCount, MAX_POLYPHONY)];
            // 3. Calculate the increment (The "Slide")
            // currentGain is a class member that persists between buffers
            // float gainIncrement = (targetGain - currentGain) / (float)frameCount;
            gainIncrement = (targetGain - currentGain) / (float)frameCount;
            // DEBUG 2: Is the gain stuck at zero?
            if (activeCount > 0 && targetGain < 0.0001f) {
                rtlog::post("[VoiceManager] target gain is zero with active voices");
            }
        }
        // else {
        //     const float FIXED_GAIN = 1.0f / (float)MAX_POLYPHONY;
        //     // const float FIXED_GAIN = 0.25f;
        // }
        
        
        try {

            if (USE_DYNAMIC_GAIN == 1) {
                if (activeCount > 0 && currentGain < 0.001f) {
                    dcBlockerStateL = 0.0f; dcBlockerStateR = 0.0f;
                    prevInputL = 0.0f;      prevInputR = 0.0f;
                    lowPassStateL = 0.0f;   lowPassStateR = 0.0f;
                }
            }

            for (size_t frame = 0; frame < frameCount; ++frame) {



                if (USE_DYNAMIC_GAIN == 1) {
                    currentGain += gainIncrement;
                }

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
                            float virtualSample = 0.0f;
                            if (ptr == silence) {
                                raw_sample_data[v] = 0.0f; 
                                continue; 
                            }
                            if (ptr && index < (length)) {
                                _mm_prefetch((const char*)(ptr + index + 16), _MM_HINT_T0);

                                if (USE_INTERPOLATION == 1) {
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

                                    virtualSample = ((c3 * t + c2) * t + c1) * t + c0;
                                }
                                else{
                                    virtualSample = ptr[index];
                                }

                                
                                if (DYNAMIC_OR_STATIC_LPF ==1){
                                    // --- 2. ANALOG-STYLE ALPHA GLIDE (The "Smooth Scaler") ---
                                    float targetAlpha = LPF_ALPHAS_THISFILESTUPIDCOMPILERERROR[cachedStates[voice_idx]];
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
                                }
                                else{
                                    raw_sample_data[v] = virtualSample;
                                }

                                localPositions[voice_idx]++;
                            } else if  (ptr != silence) { //(ptr) {
                                // End of sample transition: trigger release state
                                int current_state = envelopeState[voice_idx].load(std::memory_order_relaxed);
                                if (current_state != STATE_RELEASE_THISFILESTUPIDCOMPILERERROR && current_state != STATE_OFF_THISFILESTUPIDCOMPILERERROR) {
                                    // releaseStartAmp[voice_idx] = cachedAmps[voice_idx];

                                    if (USE_INTERPOLATION == 1) {
                                        // FIX: Grab the current value of the smooth ramp!
                                        releaseStartAmp[voice_idx] = currentRampAmps[voice_idx];
                                    } else {
                                        releaseStartAmp[voice_idx] = cachedAmps[voice_idx];
                                    }

                                    // releaseStartAmp[voice_idx] = scalar_amp_data[v]; 
                                    envelopeState[voice_idx].store(STATE_RELEASE_THISFILESTUPIDCOMPILERERROR, std::memory_order_release);
                                    envelopeSamplesElapsed[voice_idx].store(1, std::memory_order_relaxed);
                                    activeMask[voice_idx] = false; // Stop processing this buffer
                                }
                            }
                        } else {
                            raw_sample_data[v] = 0.0f; 
                        }
                    }

                    __m256 samples = _mm256_load_ps(raw_sample_data); 
                    __m256 voiced_mono; // <--- DECLARE OUTSIDE


                    if (USE_AMP_INTERPOLATION ==1) {
                        // Load the current ramp values and the pre-calculated steps
                        __m256 vCurrAmp = _mm256_load_ps(&currentRampAmps[i]);
                        __m256 vSteps = _mm256_load_ps(&ampSteps[i]);
                        
                        voiced_mono = _mm256_mul_ps(samples, vCurrAmp);
                        
                        // Step the amplitudes forward for the next frame
                        vCurrAmp = _mm256_add_ps(vCurrAmp, vSteps);
                        _mm256_store_ps(&currentRampAmps[i], vCurrAmp);
                    }
                    else {
                        __m256 amps = _mm256_load_ps(&cachedAmps[i]);
                        voiced_mono = _mm256_mul_ps(samples, amps);
                    }

                    
                    
                    // Common mono-multiplication
                    
                    
                    // Split into L/R using the pan masks
                    __m256 voiced_L = _mm256_mul_ps(voiced_mono, _mm256_load_ps(&panL[i]));
                    __m256 voiced_R = _mm256_mul_ps(voiced_mono, _mm256_load_ps(&panR[i]));

                    total_L = _mm256_add_ps(total_L, voiced_L);
                    total_R = _mm256_add_ps(total_R, voiced_R);
                    

                    // Update ADSR sample counters (Once per sample)
                    if (UPDATE_ADSR_EVERY_BUFFER_OR_EVERY_SAMPLE ==1){
                        updateADSRState_ScalarAtomic(i);
                    }

                } 

                // Final Summation
                // if (USE_DYNAMIC_GAIN == 1){
                //     float finalL = horizontal_sum_ps(total_L) * currentGain;
                //     float finalR = horizontal_sum_ps(total_R) * currentGain;
                // }
                // else{
                //     float finalL = horizontal_sum_ps(total_L) * FIXED_GAIN;
                //     float finalR = horizontal_sum_ps(total_R) * FIXED_GAIN;
                // }
                // Final Summation
                float finalL = 0.0f; // <--- ADD THIS
                float finalR = 0.0f; // <--- ADD THIS

                if (USE_DYNAMIC_GAIN == 1){
                    finalL = horizontal_sum_ps(total_L) * currentGain; // <--- REMOVE 'float'
                    finalR = horizontal_sum_ps(total_R) * currentGain; // <--- REMOVE 'float'
                }
                else{
                    finalL = horizontal_sum_ps(total_L) * FIXED_GAIN; // <--- REMOVE 'float'
                    finalR = horizontal_sum_ps(total_R) * FIXED_GAIN; // <--- REMOVE 'float'
                }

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
                

                if (DYNAMIC_OR_STATIC_LPF ==0){
                    // 3. LOW PASS FILTER (The "Warmer/No Static" Filter)
                    // We use a simple 1-pole filter logic here:
                    // NewValue = (Current * 0.1) + (Previous * 0.9)
                    lowPassStateL = (filteredL * LOW_PASS_FILTER_CONST) + (lowPassStateL * (1 - LOW_PASS_FILTER_CONST));
                    lowPassStateR = (filteredR * LOW_PASS_FILTER_CONST) + (lowPassStateR * (1 - LOW_PASS_FILTER_CONST));

                    // 4. FINAL OUTPUT (Using the lowPassState result)
                    size_t out_idx = frame * 2;
                    if (USE_STEREO_OUTPUT ==1) {
                        outputBuffer[out_idx]     = std::clamp(lowPassStateL, -1.0f, 1.0f);
                        outputBuffer[out_idx + 1] = std::clamp(lowPassStateR, -1.0f, 1.0f);
                    }
                    else {
                        float mono_mix = (lowPassStateL + lowPassStateR) * 0.5f;
                        outputBuffer[out_idx]     = std::clamp(mono_mix, -1.0f, 1.0f);
                        outputBuffer[out_idx + 1] = std::clamp(mono_mix, -1.0f, 1.0f);
                    }

                }
                else {
                    // 4. FINAL OUTPUT (Using the lowPassState result)
                    size_t out_idx = frame * 2;
                    if (USE_STEREO_OUTPUT == 1){
                        outputBuffer[out_idx]     = std::clamp(filteredL, -1.0f, 1.0f);
                        outputBuffer[out_idx + 1] = std::clamp(filteredR, -1.0f, 1.0f);
                    }
                    else{
                        float mono_mix = (filteredL + filteredR) * 0.5f;
                        outputBuffer[out_idx]     = std::clamp(mono_mix, -1.0f, 1.0f);
                        outputBuffer[out_idx + 1] = std::clamp(mono_mix, -1.0f, 1.0f);
                    }
                }
                
            } // End frame loop


#if INCLUDE_PEDALS == 1
            // --- MASTER BUS: Soft Pedal (Anti-Click Volume + LPF) ---
            float targetMult = pedalSoft ? softVolumeDrop : 1.0f;
            float targetCutoff = pedalSoft ? softLpfCutoff : 20000.0f;
            float dt = 1.0f / (float)SAMPLE_RATE;

            for (size_t i = 0; i < frameCount; ++i) {
                smoothedVolumeMult = (0.999f * smoothedVolumeMult) + (0.001f * targetMult);
                smoothedCutoff = (0.999f * smoothedCutoff) + (0.001f * targetCutoff);

                float rc = 1.0f / (2.0f * M_PI * smoothedCutoff);
                float alpha = (smoothedCutoff >= 20000.0f) ? 1.0f : (dt / (rc + dt));

                float inL = outputBuffer[i*2];
                float inR = outputBuffer[i*2+1];

                softMasterLpfStateL += alpha * (inL - softMasterLpfStateL);
                softMasterLpfStateR += alpha * (inR - softMasterLpfStateR);

                outputBuffer[i*2]   = softMasterLpfStateL * smoothedVolumeMult;
                outputBuffer[i*2+1] = softMasterLpfStateR * smoothedVolumeMult;
            }
#endif

            // --- Task 2: Sync back to atomics ONCE at the very end ---
            for (int i = 0; i < MAX_POLYPHONY; ++i) {
                if (activeMask[i]) {
                    samplePosition[i].store(localPositions[i], std::memory_order_relaxed);
                }
            }
            
        } catch (const std::exception& e) {
            rtlog::post("[VM_CRASH] Exception in renderBuffer: ", e.what());
        } catch (...) {
            rtlog::post("[VM_CRASH] Unknown exception in renderBuffer.");
        }
        

        _mm_setcsr(old_mxcsr); // Restore FPU state
        // 3. Cleanup: Use try_lock to ensure the audio thread never blocks on UI operations
        if (voiceControlMutex.try_lock()) {
            cleanupFinishedVoices();
            voiceControlMutex.unlock();
        }
    }
    


    
private:

    std::string m_samplesFolder;   // store current folder
    // Another notes folder ("tape"): loaded under the voice lock, remembered for next time.
    void switchSamples(const std::string& folder) {
        if (!std::filesystem::is_directory(folder)) return;
        std::lock_guard<std::recursive_mutex> lock(voiceControlMutex);
        if (loadSamples(folder)) { m_samplesFolder = folder; std::ofstream("lepp_samples_folder.txt") << folder; }
        else loadSamples(m_samplesFolder);   // a folder without notes: keep the old tape
    }
    static std::string pickFolder(const std::string& start) {
        std::string out;
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IFileOpenDialog* d = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d))) && d) {
            DWORD o = 0; d->GetOptions(&o); d->SetOptions(o | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST);
            d->SetTitle(L"Pick the folder of LEPPEW notes (note_C4.wav ...)");
            IShellItem* si = nullptr;
            const std::wstring ws(start.begin(), start.end());
            if (!start.empty() && SUCCEEDED(SHCreateItemFromParsingName(ws.c_str(), nullptr, IID_PPV_ARGS(&si)))) { d->SetFolder(si); si->Release(); si = nullptr; }
            if (SUCCEEDED(d->Show(nullptr)) && SUCCEEDED(d->GetResult(&si)) && si) {
                PWSTR w = nullptr;
                if (SUCCEEDED(si->GetDisplayName(SIGDN_FILESYSPATH, &w)) && w) {
                    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
                    out.assign(n > 0 ? n - 1 : 0, 0); if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, &out[0], n, nullptr, nullptr);
                    CoTaskMemFree(w);
                }
                si->Release();
            }
            d->Release();
        }
        if (SUCCEEDED(co)) CoUninitialize();
        return out;
    }

    float LPF_SMOOTHING_TIME_MS = 20.0f; 
    float samplesToGlide = 0.0f;
    float LPF_GLIDE_RESPONSIVENESS = 0.0f;
    float LPF_GLIDE_FRICTION = 0.0f;

    bool USE_AMP_INTERPOLATION = true;
    float LPF_INTGERPOLATION_STEP = 0.0005f;
    bool USE_INTERPOLATION = true;
    float LOW_PASS_FILTER_CONST =  0.95f; 
    bool DYNAMIC_OR_STATIC_LPF =  true; 

    int USE_STEREO_OUTPUT = 0; 
    bool UPDATE_ADSR_EVERY_BUFFER_OR_EVERY_SAMPLE = true; 
    bool USE_DYNAMIC_GAIN = true; 

    bool VM_ENABLE_DEBUG = false;
    bool VM_DISABLE_CLEANUP_DEBUG = false;


#if INCLUDE_PEDALS
    // --- Pedal Tracking Variables ---
    bool pedalSustain = false;
    bool pedalSostenuto = false;
    bool pedalSoft = false;
    
    bool isKeyHeld[MAX_POLYPHONY] = {false};
    bool isSostenutoLocked[MAX_POLYPHONY] = {false};

    float softVolumeDrop = 0.6f;
    float softLpfCutoff = 2000.0f;
    float smoothedVolumeMult = 1.0f;
    float smoothedCutoff = 20000.0f;
    float softMasterLpfStateL = 0.0f;
    float softMasterLpfStateR = 0.0f;

    double sostenutoToleranceMs = 10.0;
    std::chrono::time_point<std::chrono::steady_clock> sostenutoPressTime;
#endif


    alignas(32) std::array<float, MAX_POLYPHONY> lastBufferAmps = {0.0f};
    alignas(32) std::array<float, MAX_POLYPHONY> voiceLPFStateL;
    alignas(32) std::array<float, MAX_POLYPHONY> voiceLPFStateR;
    alignas(32) float voiceCurrentAlpha[MAX_POLYPHONY] = {0};
    float gainTable[MAX_POLYPHONY];
    float currentGain = 0.1f; // Initial safe value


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
    
    alignas(32) std::array<char[NOTE_NAME_MAX_LEN_THISFILESTUPIDCOMPILERERROR], MAX_POLYPHONY> voiceNoteNames;
    
    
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
            if (state == STATE_RELEASE_THISFILESTUPIDCOMPILERERROR) {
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
                if (envelopeState[i].load(std::memory_order_relaxed) == STATE_OFF_THISFILESTUPIDCOMPILERERROR) {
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
            case STATE_ATTACK_THISFILESTUPIDCOMPILERERROR:
                return std::max(0.0f, std::min(1.0f, elapsed / A_SAMPLES_THISFILESTUPIDCOMPILERERROR));
            case STATE_DECAY_THISFILESTUPIDCOMPILERERROR:
                return S_LEVEL_THISFILESTUPIDCOMPILERERROR + (1.0f - S_LEVEL_THISFILESTUPIDCOMPILERERROR) * (1.0f - elapsed / D_SAMPLES_THISFILESTUPIDCOMPILERERROR);
            case STATE_SUSTAIN_THISFILESTUPIDCOMPILERERROR:
                return S_LEVEL_THISFILESTUPIDCOMPILERERROR;
            case STATE_RELEASE_THISFILESTUPIDCOMPILERERROR:
                // return releaseStartAmp[i] * (1.0f - elapsed * R_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR);
                {
                    float amp = releaseStartAmp[i] * (1.0f - elapsed * R_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR);
                    // FLUSH TO ZERO: Prevent denormal math stalls
                    if (amp < 0.0001f || elapsed >= R_SAMPLES_THISFILESTUPIDCOMPILERERROR) {
                        envelopeState[i].store(STATE_OFF_THISFILESTUPIDCOMPILERERROR, std::memory_order_relaxed);
                        envelopeSamplesElapsed[i].store(0, std::memory_order_relaxed); // Reset for next use
                        return 0.0f;

                    }
                    return amp;
                }
            case STATE_RETRIGGER_FADE_THISFILESTUPIDCOMPILERERROR: // The "Hammer Muffle" Fast Fade
                return releaseStartAmp[i] * (1.0f - elapsed * FAST_R_INV_THISFILESTUPIDCOMPILERERROR);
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
        const __m256 s_level = _mm256_set1_ps(S_LEVEL_THISFILESTUPIDCOMPILERERROR);
        const __m256 a_inv = _mm256_set1_ps(A_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR);
        const __m256 d_inv = _mm256_set1_ps(D_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR);
        const __m256 r_inv = _mm256_set1_ps(R_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR);
        const __m256 fast_r_inv = _mm256_set1_ps(FAST_R_INV_THISFILESTUPIDCOMPILERERROR); // Added this
        
        // Attack 
        __m256 is_attack = _mm256_cmp_ps(state, _mm256_set1_ps((float)STATE_ATTACK_THISFILESTUPIDCOMPILERERROR), _CMP_EQ_OQ);
        __m256 attack_amp = _mm256_mul_ps(elapsed, a_inv);
        attack_amp = _mm256_max_ps(zero, _mm256_min_ps(one, attack_amp)); 
        amp = _mm256_blendv_ps(amp, attack_amp, is_attack);

        // Decay 
        __m256 is_decay = _mm256_cmp_ps(state, _mm256_set1_ps((float)STATE_DECAY_THISFILESTUPIDCOMPILERERROR), _CMP_EQ_OQ);
        __m256 decay_amp_ratio = _mm256_sub_ps(one, _mm256_mul_ps(elapsed, d_inv)); 
        __m256 decay_amp = _mm256_add_ps(s_level, _mm256_mul_ps(_mm256_sub_ps(one, s_level), decay_amp_ratio)); 
        amp = _mm256_blendv_ps(amp, decay_amp, is_decay);

        // Sustain
        __m256 is_sustain = _mm256_cmp_ps(state, _mm256_set1_ps((float)STATE_SUSTAIN_THISFILESTUPIDCOMPILERERROR), _CMP_EQ_OQ);
        amp = _mm256_blendv_ps(amp, s_level, is_sustain);



        // Natural Release
        __m256 is_release = _mm256_cmp_ps(state, _mm256_set1_ps((float)STATE_RELEASE_THISFILESTUPIDCOMPILERERROR), _CMP_EQ_OQ);
        __m256 release_fade = _mm256_sub_ps(one, _mm256_mul_ps(elapsed, _mm256_set1_ps(R_INV_SAMPLES_THISFILESTUPIDCOMPILERERROR)));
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
                case STATE_ATTACK_THISFILESTUPIDCOMPILERERROR:
                    if (current_elapsed >= (size_t)A_SAMPLES_THISFILESTUPIDCOMPILERERROR) { 
                        envelopeState[i].store(STATE_DECAY_THISFILESTUPIDCOMPILERERROR, std::memory_order_relaxed); 
                        envelopeSamplesElapsed[i].store(0, std::memory_order_relaxed); 
                    }
                    break;
                case STATE_DECAY_THISFILESTUPIDCOMPILERERROR:
                    if (current_elapsed >= (size_t)D_SAMPLES_THISFILESTUPIDCOMPILERERROR) { 
                        envelopeState[i].store(STATE_SUSTAIN_THISFILESTUPIDCOMPILERERROR, std::memory_order_relaxed); 
                        envelopeSamplesElapsed[i].store(0, std::memory_order_relaxed); 
                    }
                    break;
                case STATE_RELEASE_THISFILESTUPIDCOMPILERERROR:
                    // Use scalar calculation function (which reads state atomically)
                    if (current_elapsed >= (size_t)R_SAMPLES_THISFILESTUPIDCOMPILERERROR || calculateAmplitude(i) <= 0.0f) { 
                        envelopeState[i].store(STATE_OFF_THISFILESTUPIDCOMPILERERROR, std::memory_order_relaxed); 
                        envelopeSamplesElapsed[i].store(0, std::memory_order_relaxed); 
                    }
                    break;
                case STATE_SUSTAIN_THISFILESTUPIDCOMPILERERROR:
                case STATE_OFF_THISFILESTUPIDCOMPILERERROR:
                default:
                    break;
            }
            
            // Increment samples elapsed atomically if not sustaining/off
            if (current_state != STATE_OFF_THISFILESTUPIDCOMPILERERROR && current_state != STATE_SUSTAIN_THISFILESTUPIDCOMPILERERROR) {
                envelopeSamplesElapsed[i].fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    

    void updateADSRState_AVX(size_t framesProcessed) {
        const __m256i vFrames = _mm256_set1_epi32((int)framesProcessed);
        
        // Limits as floats to match your A_SAMPLES_THISFILESTUPIDCOMPILERERROR/D_SAMPLES_THISFILESTUPIDCOMPILERERROR constants
        const __m256 vA_Limit = _mm256_set1_ps(A_SAMPLES_THISFILESTUPIDCOMPILERERROR);
        const __m256 vD_Limit = _mm256_set1_ps(D_SAMPLES_THISFILESTUPIDCOMPILERERROR);
        const __m256 vR_Limit = _mm256_set1_ps(R_SAMPLES_THISFILESTUPIDCOMPILERERROR);

        for (int i = 0; i < MAX_POLYPHONY; i += 8) {
            // 1. Load 8 states and 8 elapsed counters
            // Note: Since these are atomics in your struct, we use relaxed loads
            __m256i vState = _mm256_loadu_si256((__m256i*)&envelopeState[i]);
            __m256i vElapsed = _mm256_loadu_si256((__m256i*)&envelopeSamplesElapsed[i]);

            // 2. Identify which voices are active (State != OFF)
            __m256i isOff = _mm256_cmpeq_epi32(vState, _mm256_set1_epi32(STATE_OFF_THISFILESTUPIDCOMPILERERROR));
            __m256i isSustain = _mm256_cmpeq_epi32(vState, _mm256_set1_epi32(STATE_SUSTAIN_THISFILESTUPIDCOMPILERERROR));
            __m256i skipMask = _mm256_or_si256(isOff, isSustain);

            // 3. Increment elapsed time
            __m256i nextElapsed = _mm256_add_epi32(vElapsed, vFrames);

            // 4. Boundary Checks (Using floats for the comparison)
            __m256 fNextElapsed = _mm256_cvtepi32_ps(nextElapsed);
            
            // Attack -> Decay
            __m256i isAttack = _mm256_cmpeq_epi32(vState, _mm256_set1_epi32(STATE_ATTACK_THISFILESTUPIDCOMPILERERROR));
            __m256i attackDone = _mm256_castps_si256(_mm256_cmp_ps(fNextElapsed, vA_Limit, _CMP_GE_OQ));
            __m256i transitionAttack = _mm256_and_si256(isAttack, attackDone);

            // Decay -> Sustain
            __m256i isDecay = _mm256_cmpeq_epi32(vState, _mm256_set1_epi32(STATE_DECAY_THISFILESTUPIDCOMPILERERROR));
            __m256i decayDone = _mm256_castps_si256(_mm256_cmp_ps(fNextElapsed, vD_Limit, _CMP_GE_OQ));
            __m256i transitionDecay = _mm256_and_si256(isDecay, decayDone);

            // Release -> Off
            __m256i isRelease = _mm256_cmpeq_epi32(vState, _mm256_set1_epi32(STATE_RELEASE_THISFILESTUPIDCOMPILERERROR));
            __m256i releaseDone = _mm256_castps_si256(_mm256_cmp_ps(fNextElapsed, vR_Limit, _CMP_GE_OQ));
            __m256i transitionRelease = _mm256_and_si256(isRelease, releaseDone);

            // 5. Apply State Transitions
            // If transition triggered: new state, elapsed = 0. Else: keep state, elapsed = nextElapsed.
            vState = _mm256_blendv_epi8(vState, _mm256_set1_epi32(STATE_DECAY_THISFILESTUPIDCOMPILERERROR), transitionAttack);
            vState = _mm256_blendv_epi8(vState, _mm256_set1_epi32(STATE_SUSTAIN_THISFILESTUPIDCOMPILERERROR), transitionDecay);
            vState = _mm256_blendv_epi8(vState, _mm256_set1_epi32(STATE_OFF_THISFILESTUPIDCOMPILERERROR), transitionRelease);
            
            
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


// ============================================================================
// UI rendering for VoiceManager
// ============================================================================
inline void VoiceManager::renderUI() {
    // --- Sample folder ---
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("SAMPLE FOLDER");
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::Text("Current: %s", m_samplesFolder.c_str());
    static char folderBuf[512] = "";
    ImGui::InputText("New Folder", folderBuf, 512);
    if (ImGui::Button("Reload Samples")) {
        if (strlen(folderBuf) > 0) {
            std::string newFolder = folderBuf;
            if (std::filesystem::exists(newFolder) && std::filesystem::is_directory(newFolder)) {
                switchSamples(newFolder);
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Browse...")) {
        const std::string f = pickFolder(m_samplesFolder);
        if (!f.empty()) switchSamples(f);
    }

    ImGui::Spacing();

    // --- Parameters ---
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("PARAMETERS");
    ImGui::PopStyleColor();
    ImGui::Separator();

    ImGui::SliderFloat("LPF Smoothing (ms)", &LPF_SMOOTHING_TIME_MS, 0.0f, 100.0f, "%.1f");
    // Update derived values
    samplesToGlide = (LPF_SMOOTHING_TIME_MS / 1000.0f) * SAMPLE_RATE;
    LPF_GLIDE_RESPONSIVENESS = 1.0f / samplesToGlide;
    LPF_GLIDE_FRICTION = 1.0f - LPF_GLIDE_RESPONSIVENESS;

    ImGui::Checkbox("Use Amp Interpolation", (bool*)&USE_AMP_INTERPOLATION);
    ImGui::Checkbox("Use Interpolation", (bool*)&USE_INTERPOLATION);
    ImGui::Checkbox("Dynamic LPF", (bool*)&DYNAMIC_OR_STATIC_LPF);
    ImGui::Checkbox("Stereo Output", (bool*)&USE_STEREO_OUTPUT);
    ImGui::Checkbox("Update ADSR per sample", (bool*)&UPDATE_ADSR_EVERY_BUFFER_OR_EVERY_SAMPLE);
    ImGui::Checkbox("Dynamic Gain", (bool*)&USE_DYNAMIC_GAIN);

    // Soft pedal parameters (if needed)
    ImGui::SliderFloat("Soft Volume Drop", &softVolumeDrop, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Soft LPF Cutoff", &softLpfCutoff, 20.0f, 20000.0f, "%.0f");
}

// ─── Raylib screen: lepp_fxui.exe "panel" ────────────────────────────────────
inline bool VoiceManager::createRaylibScreen() {
    using namespace fxpanel;
    auto flag = [](const char* label, const std::string& group, auto& v) {
        auto* p = &v;
        return toggle(label, group, [p] { return *p ? 1.f : 0.f; }, [p](float x) { *p = x > 0.5f ? 1 : 0; });
    };
    std::vector<Row> rows = {
        knob("LPF SMOOTH", "TONE", 0.f, 100.f, [this] { return LPF_SMOOTHING_TIME_MS; }, [this](float v) {
            LPF_SMOOTHING_TIME_MS = v;
            samplesToGlide = (v / 1000.0f) * SAMPLE_RATE;
            LPF_GLIDE_RESPONSIVENESS = 1.0f / samplesToGlide;
            LPF_GLIDE_FRICTION = 1.0f - LPF_GLIDE_RESPONSIVENESS;
        }),
        knob("SOFT DROP", "TONE", softVolumeDrop, 0.f, 1.f),
        knob("SOFT LPF", "TONE", softLpfCutoff, 20.f, 20000.f),
        flag("AMP INTERP", "ENGINE", USE_AMP_INTERPOLATION), flag("INTERP", "ENGINE", USE_INTERPOLATION),
        flag("DYN LPF", "ENGINE", DYNAMIC_OR_STATIC_LPF), flag("STEREO", "ENGINE", USE_STEREO_OUTPUT),
        flag("ADSR SAMPLE", "ENGINE", UPDATE_ADSR_EVERY_BUFFER_OR_EVERY_SAMPLE), flag("DYN GAIN", "ENGINE", USE_DYNAMIC_GAIN),
        button("FOLDER", "TAPE", [this] { const std::string f = pickFolder(m_samplesFolder); if (!f.empty()) switchSamples(f); }),
        button("RELOAD", "TAPE", [this] { switchSamples(m_samplesFolder); }),
    };
    return open(m_ui, this, "leppew", "LEPPEW", std::move(rows), [this](fxui::Shared& s) {
        s.textCount = 2;
        strncpy_s(s.tapePath, sizeof(s.tapePath), m_samplesFolder.c_str(), _TRUNCATE);
        char info[64]; sprintf_s(info, "%d notes on this tape", (int)nameToIdMap.size());
        strncpy_s(s.text[1], sizeof(s.text[1]), info, _TRUNCATE);
    });
}

inline void VoiceManager::renderChannelUI() {
    ImGui::Text("This engine supports only one channel.");
}

#endif // AUDIOENGINE_VOICEMANAGER_H