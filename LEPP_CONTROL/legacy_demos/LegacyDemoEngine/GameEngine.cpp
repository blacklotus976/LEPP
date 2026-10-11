#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h> // <--- MUST BE AT THE VERY TOP
#include "GameEngine.h"
#include <filesystem>
#include <chrono>
#include <algorithm>
#include <iostream>
#include <cmath> 
#include <cstdint>
#include <algorithm>
#include <iostream>
#include "Config.h"
#include <fftw3.h>
#include <fstream>
#include <nlohmann/json.hpp>

// ----------------- CRITICAL FIX: DR_WAV IMPLEMENTATION -----------------

#include "dr_wav.h" 
// -----------------------------------------------------------------------

// --- Constants ---
const int BUFFER_SIZE = 512; 
// Assume SAMPLE_RATE is defined in GameEngine.h (e.g., 44100)

// --- Singleton Access ---
GameEngine& GameEngine::instance() {
    static GameEngine engine;
    return engine;
}

// --- Lifecycle ---
GameEngine::~GameEngine() {
    shutdown();
}

// bool GameEngine::init(const std::string& api_name, 
//                       const std::string& samples_folder, 
//                       const std::map<std::string, std::string>& keyboard_map, 
//                       const std::map<std::string, std::string>& user_api_overrides) {
bool GameEngine::init(const std::string& api_name, 
                      const std::string& music_engine_name, 
                        const std::string& input_mode_name,
                      const std::string& samples_folder, 
                      const std::map<std::string, std::string>& user_api_overrides,
                      const std::map<std::string, std::string>& user_music_overrides,
                        const std::map<std::string, std::string>& user_input_overrides,
                      const std::string& apiconfig_location) {
    // 1. Load Samples & Keyboard Mapping
    // if (!loadSamplesFromFolder(samples_folder)) return false;

    m_api_name = api_name;
    m_music_engine_name = music_engine_name;
    m_samples_folder = samples_folder;
    m_api_overrides = user_api_overrides;
    m_music_overrides = user_music_overrides;
    m_isMuted.store(false);


    // 2. LIVE LOAD JSON CONFIG
    nlohmann::json API_CONFIG;
    // std::ifstream configFile("C:\\Users\\james\\PycharmProjects\\LEPP\\AUDIO_ENGINE_CPP\\src\\apiconfig.json"); 
    std::ifstream configFile(apiconfig_location);
    // Fallback if running from build folder
    // if (!configFile.is_open()) configFile.open("../src/apiconfig.json"); 
    
    if (configFile.is_open()) {
        try {
            configFile >> API_CONFIG;
        } catch (const nlohmann::json::parse_error& e) {
            std::cerr << "FACTORY ERROR: JSON Parse Error in apiconfig.json: " << e.what() << std::endl;
            return false;
        }
    } else {
        std::cerr << "FACTORY ERROR: Could not find or open apiconfig.json!" << std::endl;
        return false;
    }

    // 3. VERIFY API IN GENERIC JSON CONFIG
    if (!API_CONFIG.contains("AUDIO_DRIVERS") || !API_CONFIG["AUDIO_DRIVERS"].contains(api_name)) {
        std::cerr << "FACTORY ERROR: API '" << api_name << "' not found in apiconfig.json!" << std::endl;
        return false;
    }

    // 3. VERIFY MUSIC ENGINE
    if (!API_CONFIG.contains("MUSIC_ENGINES") || !API_CONFIG["MUSIC_ENGINES"].contains(music_engine_name)) {
        std::cerr << "FACTORY ERROR: Music Engine '" << music_engine_name << "' not found in JSON!" << std::endl;
        return false;
    }

    

    // --- NEW: OS Compatibility Check ---
    std::string api_os = API_CONFIG["AUDIO_DRIVERS"][api_name]["metadata"]["os"].get<std::string>();
#if defined(_WIN32)
    if (api_os != "Windows" && api_os != "All") {
        std::cerr << "FACTORY ERROR: API '" << api_name << "' is not supported on Windows!" << std::endl;
        return false;
    }
#elif defined(__linux__)
    if (api_os != "Linux" && api_os != "All") {
        std::cerr << "FACTORY ERROR: API '" << api_name << "' is not supported on Linux!" << std::endl;
        return false;
    }
#endif

    // 4. BUILD THE RUNTIME DICTIONARY
    std::map<std::string, std::string> final_api_params;
    
    // A. Load Defaults ONLY from the "params" block!
    for (auto& [key, value] : API_CONFIG["AUDIO_DRIVERS"][api_name]["params"].items()) {
        final_api_params[key] = value.is_string() ? value.get<std::string>() : value.dump();
    }

    // B. Overwrite defaults with user overrides
    for (const auto& [key, user_value] : user_api_overrides) {
        final_api_params[key] = user_value;
    }

    std::map<std::string, std::string> final_music_params;
    for (auto& [key, value] : API_CONFIG["MUSIC_ENGINES"][music_engine_name]["params"].items()) {
        final_music_params[key] = value.is_string() ? value.get<std::string>() : value.dump();
    }
    for (const auto& [key, user_value] : user_music_overrides) {
        final_music_params[key] = user_value;
    }

    // --- NEW: Cache params for fast unmuting! ---
    m_final_api_params = final_api_params;
    m_final_music_params = final_music_params;
    // --------------------------------------------
    

    std::unique_ptr<IMusicEngine> activeMusicEngine;
    if (music_engine_name == "LEPPEW") {
        std::cout << "FACTORY: Building VoiceManager Cartridge..." << std::endl;
        activeMusicEngine = std::make_unique<VoiceManager>(); 
    }
    // else if (music_engine_name == "LEPPEW_Legacy") {
    //     std::cout << "FACTORY: Building VoiceManagerLegacy Cartridge..." << std::endl;
    //     activeMusicEngine = std::make_unique<VoiceManagerLegacy>(); 
    // }
    else if (music_engine_name == "Maximilian") {
        std::cout << "FACTORY: Building Maximilian Algorithmic Cartridge..." << std::endl;
        activeMusicEngine = std::make_unique<MaxiEngine>(); 
    // } else if (music_engine_name == "SpectralEngine") {
    //     std::cout << "FACTORY: Building Spectral Synthesis Cartridge..." << std::endl;
    //     activeMusicEngine = std::make_unique<SpectralEngine>(); 
    } else if (music_engine_name == "SoundFontEngine") {
        std::cout << "FACTORY: Building SoundFont Cartridge..." << std::endl;
        activeMusicEngine = std::make_unique<SoundFontEngine>(); 
    // }else if (music_engine_name == "ExperimentalMathEngine") {
    //     std::cout << "FACTORY: Building ExperimentalMathEngine Cartridge..." << std::endl;
    //     activeMusicEngine = std::make_unique<ExperimentalMathEngine>();
    // } else if (music_engine_name == "EMAEngine") {
    //     std::cout << "FACTORY: Building EMAEngine Cartridge..." << std::endl;
    //     activeMusicEngine = std::make_unique<EMAEngine>();
    } else if (music_engine_name == "GuitarStringEngine") {
        std::cout << "FACTORY: Building GuitarStringEngine Cartridge..." << std::endl;
        activeMusicEngine = std::make_unique<GuitarStringEngine>();
    } else if (music_engine_name == "DrumEngine") {
        std::cout << "FACTORY: Building DrumEngine (modal drums)..." << std::endl;
        activeMusicEngine = std::make_unique<DrumEngine>();
    } else if (music_engine_name == "IdentityForwardEngine") {
        std::cout << "FACTORY: Building IdentityForwardEngine (live passthrough)..." << std::endl;
        activeMusicEngine = std::make_unique<IdentityForwardEngine>();
    } else {
        std::cerr << "FACTORY ERROR: No C++ class mapped for Music Engine: " << music_engine_name << std::endl;
        return false;
    }

    // STORE the raw pointer BEFORE moving it
    m_activeEngine = activeMusicEngine.get();



    //TODO REMOVE HTIS AND ALLWO EPR ENGINE BUFFER SIZE CONFIG
    if (final_api_params.count("buffer_size")) {
        final_music_params["buffer_size"] = final_api_params.at("buffer_size");
    }



    // 5. FACTORY: Instantiate the correct API
    // if (api_name == "PortAudio_STABLE_V0") {
    //     api = std::make_unique<PortAudioAPI_Legacy>(); 
    // } 
    if (api_name == "PortAudio") {
        api = std::make_unique<PortAudioAPI>();
    }
    else if (api_name == "WASAPI_Exclusive") {
        std::cout << "FACTORY: Launching [Native WASAPI - Exclusive Mode]" << std::endl;
        api = std::make_unique<WasapiAPI>(); // Uncomment when ready
    }
    else if (api_name == "ASIO_Engine") {
        std::cout << "FACTORY: Launching [Native ASIO Hardware Driver]" << std::endl;
        api = std::make_unique<AsioAPI>(); // Uncomment when ready
    }
    else {
        std::cerr << "FACTORY ERROR: No C++ class mapped for API: " << api_name << std::endl;
        return false;
    }

    // 6. INITIALIZE API (Wrapped in Try/Catch for maximum safety)
    try {
        // if (!api->initialize(loadedSamples, SAMPLE_RATE, final_api_params)) { 
        // if (!api->initialize(std::move(activeMusicEngine), samples_folder, SAMPLE_RATE, final_api_params, final_music_params)) {
        // Inject required keys into the music params
        final_music_params["samples_folder"] = samples_folder;
        final_music_params["sample_rate"] = std::to_string(SAMPLE_RATE);
        if (final_api_params.count("buffer_size")) {
            final_music_params["buffer_size"] = final_api_params.at("buffer_size");
        }

        if (!api->initialize(std::move(activeMusicEngine), final_api_params, final_music_params)) {
            std::cerr << "\n==================================================" << std::endl;
            std::cerr << " [!] CRITICAL ENGINE ERROR [!]" << std::endl;
            std::cerr << " Failed to initialize audio driver: " << api_name << std::endl;
            std::cerr << " -> If using ASIO, verify the driver (e.g., FlexASIO) is installed on your PC." << std::endl;
            std::cerr << " -> If using WASAPI Exclusive, verify your sample rate/buffer size is supported by your hardware." << std::endl;
            std::cerr << "==================================================\n" << std::endl;
            
            api.reset();
            return false;
        }
    } catch (const std::exception& e) {
        std::cerr << "\n==================================================" << std::endl;
        std::cerr << " [!] EXCEPTION DURING API INITIALIZATION [!]" << std::endl;
        std::cerr << " Exception in audio driver '" << api_name << "': " << e.what() << std::endl;
        std::cerr << "==================================================\n" << std::endl;
        
        api.reset();
        return false;
    } catch (...) {
        std::cerr << "\n==================================================" << std::endl;
        std::cerr << " [!] UNKNOWN FATAL EXCEPTION [!]" << std::endl;
        std::cerr << " Unknown exception crashed audio driver '" << api_name << "' during initialization." << std::endl;
        std::cerr << "==================================================\n" << std::endl;
        
        api.reset();
        return false;
    }
    

    // --- NEW: Load Input Mode from JSON ---
    std::string inputModeName = input_mode_name.empty() ? "NativeKeyboardHook" : input_mode_name;

    if (!API_CONFIG.contains("INPUT_MODES") || !API_CONFIG["INPUT_MODES"].contains(inputModeName)) {
        std::cerr << "FACTORY ERROR: Input mode '" << inputModeName << "' not found in JSON!" << std::endl;
        return false;
    }

    std::map<std::string, std::string> final_input_params;
    for (auto& [key, value] : API_CONFIG["INPUT_MODES"][inputModeName]["params"].items()) {
        final_input_params[key] = value.is_string() ? value.get<std::string>() : value.dump();
    }

    // B. Overwrite defaults with user overrides and the keyboard map
    for (const auto& [key, user_value] : user_input_overrides) {
        final_input_params[key] = user_value;
    }

    if (!changeInputMode(inputModeName, final_input_params)) {
        std::cerr << "Failed to start input mode '" << inputModeName << "'!" << std::endl;
    }



    std::cout << "GameEngine successfully initialized Tier 1 Audio API." << std::endl;
    return true;
}



bool GameEngine::changeInputMode(const std::string& name,
                                 const std::map<std::string, std::string>& params) {
    if (inputHandler) {
        inputHandler->stop();
        inputHandler->shutdown();
        inputHandler.reset();
    }

    if (name == "NativeKeyboardHook") {
        inputHandler = std::make_unique<NativeKeyboardInputHandler>();
    }
    else if (name == "MIDI") {
        inputHandler = std::make_unique<MidiInputHandler>();
    }
    else if (name == "None") {
        inputHandler = std::make_unique<NullInputHandler>();
    }
    else if (name == "GuitarFretboardInput") {
        inputHandler = std::make_unique<GuitarFretboardInputHandler>();
    }
    else if (name == "GuitarInputCapture") {
        inputHandler = std::make_unique<GuitarInputCaptureMode>();      // PortAudio (WASAPI backend)
    }
    else if (name == "WasapiGuitarInput") {
        inputHandler = std::make_unique<WasapiInputCaptureMode>();      // NATIVE WASAPI, zero PortAudio
    }
    // future else if for other handlers...

    if (!inputHandler) return false;

    if (!inputHandler->init(params)) return false;

    inputHandler->setNoteOnCallback([this](int noteID, bool down, int /*velocity*/) {

        std::string noteName;
        if (noteID == -1)      noteName = "sustain";
        else if (noteID == -2) noteName = "sostenuto";
        else if (noteID == -3) noteName = "soft";
        else                   noteName = midiToNoteName(noteID);
        processUserNote(noteName, down);
    });

    // Generic payload-carrying channel. Set UNCONDITIONALLY for every input
    // handler — legacy keyboard/MIDI handlers simply never fire it, rich modes
    // (guitar) do. The payload is forwarded verbatim to the engine's std::any
    // noteOn/noteOff overloads, so there is NO input-mode/engine-type branching
    // here: polymorphism decides what each engine does with it.
    inputHandler->setEventCallback([this](const std::string& name, bool isDown,
                                          std::optional<double> t, const std::any& extra) {
        if (!api) return;
        if (isDown) api->noteOn(name, t, extra);
        else        api->noteOff(name, extra);
    });

    inputHandler->start();
    inputHandler->setBlocked(currentSequencerMode.load() == SequencerMode::COMPUTER_ONLY);
    return true;
}


// void GameEngine::setSequencerMode(SequencerMode mode) {
//     currentSequencerMode.store(mode);
//     if (mode == SequencerMode::FREE_PLAY) stopGame(); // Stop PC if switching to Free Play
// }
void GameEngine::setSequencerMode(SequencerMode mode) {
     if (currentSequencerMode.load() == SequencerMode::DJ_MODE && mode != SequencerMode::DJ_MODE)
        disableDJMode();

    currentSequencerMode.store(mode);

    if (mode == SequencerMode::DJ_MODE) {
        enableDJMode();
        currentScore.clear();
        // Stop any running sequencer
        isSequencePlaying.store(false);
        isPaused.store(false);
        if (sequencerThread.joinable()) sequencerThread.join();
        return;
    }



    if (mode == SequencerMode::FREE_PLAY) stopGame(); 

    // Calculate ONLY for Train Left/Right. Remove for everything else!
    if (mode == SequencerMode::TRAIN_LEFT || mode == SequencerMode::TRAIN_RIGHT) {
        applyHandSplitting();
    } else {
        removeHandSplitting();
    }
}



void GameEngine::enableDJMode() {
    if (m_djHandler) return;
    m_djHandler = std::make_unique<DJModeHandler>();
    bool ok = m_djHandler->init(SAMPLE_RATE, 512,
        [this](const std::string& noteName, bool isOn) {
            if (isOn && onUiNoteOn) onUiNoteOn(noteName, std::nullopt);
            else if (!isOn && onUiNoteOff) onUiNoteOff(noteName);
        });
    if (!ok) {
        m_djHandler.reset();
        std::cerr << "[GameEngine] Failed to initialise DJ Mode\n";
    } else {
        // Initially paused – user must press Play
        m_djHandler->stopProcessing();
        setDeepMute(true);
        std::cout << "[GameEngine] DJ Mode ready – press Play to start capture\n";
    }
}

void GameEngine::disableDJMode() {
    if (m_djHandler) {
        m_djHandler->shutdown();
        m_djHandler.reset();
    }
    setDeepMute(false);
}

void GameEngine::djStartPlayback() {
    if (m_djHandler) m_djHandler->startProcessing();
}

void GameEngine::djStopPlayback() {
    if (m_djHandler) m_djHandler->stopProcessing();
}


std::string GameEngine::getInputHandlerInfoJson() const {
    if (!inputHandler) return "{}";
    auto info = inputHandler->passInfo();
    nlohmann::json j;
    if (info.type() == typeid(std::map<std::string, std::string>)) {
        j = std::any_cast<std::map<std::string, std::string>>(info);
    } else if (info.type() == typeid(std::vector<std::string>)) {
        j = std::any_cast<std::vector<std::string>>(info);
    } else {
        j = nullptr;  // unknown type -> null
    }
    return j.dump();
}

// --- FLUSH BUFFER TO DISK ---
// Caller must hold m_noteRecordMutex!
void GameEngine::flushTextRecording() {
    if (m_currentTextRecordingPath.empty() || m_recordedScore.empty()) return;
    
    // Open in APPEND mode so we don't overwrite previous chunks!
    std::ofstream outFile(m_currentTextRecordingPath, std::ios::app);
    if (outFile.is_open()) {
        for (const auto& ev : m_recordedScore) {
            std::string cleanName = ev.noteName;
            if (cleanName.find("note_") == 0) cleanName = cleanName.substr(5); 
            outFile << cleanName << ", " << ev.startTimeSec << ", " << ev.durationSec << "\n";
        }
        outFile.close();
    }
    m_recordedScore.clear(); // Empty the RAM buffer
}

// --- TEXT RECORDER (O(1) Memory Stable) ---
// --- STANDALONE TEXT RECORDER ---
// (We check m_isRecording externally for guaranteed 0-overhead bypass)
void GameEngine::logNoteRecording(const std::string& noteName, bool isDown) {
    std::lock_guard<std::mutex> recLock(m_noteRecordMutex);
    double recElapsed = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::high_resolution_clock::now() - m_recordingStartTime).count() / 1000000.0;
            
    if (isDown) {
        m_activeRecordedNotes[noteName] = recElapsed;
    } else {
        if (m_activeRecordedNotes.count(noteName)) {
            double start = m_activeRecordedNotes[noteName];
            double dur = recElapsed - start;
            if (dur > 0) {
                m_recordedScore.push_back({noteName, start, dur, true});
                if (m_recordedScore.size() >= 1000) flushTextRecording(); // Buffer flush
            }
            m_activeRecordedNotes.erase(noteName);
        }
    }
}


bool GameEngine::changeVoiceState(const std::string& noteName, bool isPC, bool isDown, std::optional<double> timeToNextNote, std::optional<NoteHand> hand) {
    
    auto mode = currentSequencerMode.load(std::memory_order_relaxed);

    // =========================================================================
    // TIER 1: FREE PLAY & PC ONLY 
    // Absolute raw speed. No control. No hands.
    // =========================================================================
    if (mode == SequencerMode::FREE_PLAY || mode == SequencerMode::COMPUTER_ONLY) {
        if (isDown) {
            if (onUiNoteOn) onUiNoteOn(noteName, std::nullopt); 
            if (api && !m_isMuted.load(std::memory_order_relaxed)) {
                if (isPC) { if (!safeApiNoteOn(noteName, timeToNextNote)) return false; } 
                else { api->noteOn(noteName, timeToNextNote); }
            }
            if (m_isRecording.load(std::memory_order_relaxed)) logNoteRecording(noteName, true);
        } else {
            if (onUiNoteOff) onUiNoteOff(noteName);
            if (!isPC && m_isUnmuting.load(std::memory_order_relaxed)) {
                auto it = std::find(m_ghostNotes.begin(), m_ghostNotes.end(), noteName);
                if (it != m_ghostNotes.end()) {
                    m_ghostNotes.erase(it);
                    if (m_ghostNotes.empty()) m_isUnmuting.store(false);
                    return true; 
                }
            }
            if (api && !m_isMuted.load(std::memory_order_relaxed)) api->noteOff(noteName);
            if (m_isRecording.load(std::memory_order_relaxed)) logNoteRecording(noteName, false);
        }
        return true; // FASTEST EXIT.
    }

    // =========================================================================
    // COMMON CONTROL FOR TIERS 2 & 3
    // =========================================================================
    std::lock_guard<std::mutex> lock(voiceStateMutex);
    VoiceHoldState& state = activeVoiceStates[noteName];
    bool wasActive = state.isActive();
    
    if (isPC) {
        if (isDown) state.pcCount++; else if (state.pcCount > 0) state.pcCount--;
    } else {
        if (isDown) state.userCount++; else if (state.userCount > 0) state.userCount--;
    }
    bool isNowActive = state.isActive();
    
    // =========================================================================
    // TIER 2: JAM & TRAIN_ALL 
    // Control applied, NO hands, return immediately!
    // =========================================================================
    if (mode == SequencerMode::COMPUTER_AND_USER_JAM || mode == SequencerMode::TRAIN_ALL) {
        if (!wasActive && isNowActive) {
            if (onUiNoteOn) onUiNoteOn(noteName, std::nullopt); // NO HANDS
            if (api && !m_isMuted.load(std::memory_order_relaxed)) {
                if (isPC) { if (!safeApiNoteOn(noteName, timeToNextNote)) return false; } 
                else { api->noteOn(noteName, timeToNextNote); }
                if (m_isRecording.load(std::memory_order_relaxed)) logNoteRecording(noteName, true);
            }
        } else if (wasActive && !isNowActive) {
            if (onUiNoteOff) onUiNoteOff(noteName);
            if (api && !m_isMuted.load(std::memory_order_relaxed)) api->noteOff(noteName);
            if (m_isRecording.load(std::memory_order_relaxed)) logNoteRecording(noteName, false);
        }
        return true; // FAST EXIT FOR TIER 2.
    }

    // =========================================================================
    // TIER 3: TRAIN_LEFT & TRAIN_RIGHT
    // Control applied, Hands explicitly passed.
    // =========================================================================
    if (!wasActive && isNowActive) {
        if (onUiNoteOn) onUiNoteOn(noteName, hand); // PASS HANDS
        if (api && !m_isMuted.load(std::memory_order_relaxed)) {
            if (isPC) { if (!safeApiNoteOn(noteName, timeToNextNote)) return false; } 
            else { api->noteOn(noteName, timeToNextNote); }
            if (m_isRecording.load(std::memory_order_relaxed)) logNoteRecording(noteName, true);
        }
    } else if (wasActive && !isNowActive) {
        if (onUiNoteOff) onUiNoteOff(noteName);
        if (api && !m_isMuted.load(std::memory_order_relaxed)) api->noteOff(noteName);
        if (m_isRecording.load(std::memory_order_relaxed)) logNoteRecording(noteName, true);
    }
    return true;
}




void GameEngine::setDeepMute(bool mute) {
    if (mute == m_isMuted.load(std::memory_order_relaxed)) return; 

    if (mute) {
        // Just destroy the API. Do not touch userNoteState or send NoteOffs.
        api.reset(); 
        m_isMuted.store(true);
        std::cout << "\n[GameEngine] DEEP MUTE: Audio API destroyed. Running headless." << std::endl;
    } else {
        std::cout << "\n[GameEngine] DEEP UNMUTE: Fast Rebuilding Audio API..." << std::endl;
        
        // 1. Fast Rebuild Music Engine
        std::unique_ptr<IMusicEngine> activeMusicEngine;
        if (m_music_engine_name == "LEPPEW") activeMusicEngine = std::make_unique<VoiceManager>(); 
        // else if (m_music_engine_name == "LEPPEW_Legacy") activeMusicEngine = std::make_unique<VoiceManagerLegacy>(); 
        else if (m_music_engine_name == "Maximilian") activeMusicEngine = std::make_unique<MaxiEngine>(); 
        // else if (m_music_engine_name == "SpectralEngine") activeMusicEngine = std::make_unique<SpectralEngine>(); 
        else if (m_music_engine_name == "SoundFontEngine") activeMusicEngine = std::make_unique<SoundFontEngine>(); 
        else if (m_music_engine_name == "ExperimentalMathEngine") {
            std::cout << "FACTORY: Building ExperimentalMathEngine Cartridge..." << std::endl;
            // activeMusicEngine = std::make_unique<ExperimentalMathEngine>();
        } else if (m_music_engine_name == "EMAEngine") {
            std::cout << "FACTORY: Building EMAEngine Cartridge..." << std::endl;
            // activeMusicEngine = std::make_unique<EMAEngine>();
        }

        // 2. Fast Rebuild Audio API
        if (m_api_name == "PortAudio") api = std::make_unique<PortAudioAPI>();
        else if (m_api_name == "WASAPI_Exclusive") api = std::make_unique<WasapiAPI>(); 
        else if (m_api_name == "ASIO_Engine") api = std::make_unique<AsioAPI>(); 

        // 3. Initialize instantly from cached RAM parameters
        // if (api) {
        //     api->initialize(std::move(activeMusicEngine), m_samples_folder, SAMPLE_RATE, m_final_api_params, m_final_music_params);
        // }
        if (api) {
            // Ensure the map has the required keys (they may already be present, but this is safe)
            m_final_music_params["samples_folder"] = m_samples_folder;
            m_final_music_params["sample_rate"] = std::to_string(SAMPLE_RATE);
            if (m_final_api_params.count("buffer_size")) {
                m_final_music_params["buffer_size"] = m_final_api_params.at("buffer_size");
            }
            api->initialize(std::move(activeMusicEngine), m_final_api_params, m_final_music_params);
        }

        // 4. Ghost Note Snapshot
        m_ghostNotes.clear();
        for (const auto& [note, isDown] : userNoteState) {
            if (isDown) m_ghostNotes.push_back(note);
        }
        
        // 5. Engage unmuting protection if keys are currently held down
        m_isUnmuting.store(!m_ghostNotes.empty());
        m_isMuted.store(false);
    }
}
void GameEngine::shutdown() {
    if (inputHandler) {
        inputHandler->stop();
        inputHandler->shutdown();
        inputHandler.reset();
    }



    // 2. Safely stop the sequencer thread
    isSequencePlaying.store(false);
    isPaused.store(false);
    if (sequencerThread.joinable()) sequencerThread.join();

    // 3. Force stop recording if the user closed the app without clicking "Stop"
    stopRecording();


    // 2. The IAudioAPI destructor handles the PortAudio shutdown
    api.reset();
    // loadedSamples.clear();
    
    std::cout << "GameEngine shut down complete." << std::endl;
}

// --- ADDITION: Public NoteOn/NoteOff for API/Mouse Input ---

UserInputFeedback GameEngine::noteOn(const std::string& noteName) {
    return processUserNote(noteName, true);
}

UserInputFeedback GameEngine::noteOff(const std::string& noteName) {
    return processUserNote(noteName, false);
}

// --- MODIFIED: GameEngine::playNote (Tier 1 Pass-through Functions) ---
// This requires the new signature be defined in GameEngine.h:
// void playNote(const std::string& note_name, std::optional<double> timeToNextNote = std::nullopt);

void GameEngine::playNote(const std::string& note_name, std::optional<double> timeToNextNote) {
    // If the public caller doesn't provide timeToNextNote, we assume Free Play (std::nullopt).
    // The sequencerLoop() is the only place expected to provide context.
    if (api) api->noteOn(note_name, timeToNextNote); 
}
void GameEngine::stopNote(const std::string& note_name) {
    if (api) api->noteOff(note_name);
}
void GameEngine::setPlaybackState(bool is_playing) {
    if (api) api->setPlaybackState(is_playing);
}


void GameEngine::loadScore(const std::vector<NoteEvent>& score) {
    currentScore = score;
    currentSequenceIndex = 0;
}




std::string GameEngine::peekScoreTracks(const std::string& filepath) {

    nlohmann::json j = nlohmann::json::array();
    
    MidiFile midifile;

    std::string actualPath = filepath;
    std::string ext = filepath.substr(filepath.find_last_of(".") + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    
    if (ext == "mxl") {
        std::cout << "\n[GameEngine] Intercepted MXL. Translating via Python exe..." << std::endl;
        
        // 1. Build the absolute command path using your global config variable
        // CRITICAL: Windows system() requires wrapping the entire command in outer quotes if there are internal quotes!
        std::string cmd = "\"\"" + MXL_PARSER_EXE_PATH + "\" \"" + filepath + "\"\""; 
        
        // std::cout << "[DEBUG] Executing command: " << cmd << std::endl;
        system(cmd.c_str());
        
        actualPath = filepath.substr(0, filepath.find_last_of('.')) + ".mid";
    }


    if (!midifile.read(actualPath)) {
        std::cerr << "[GameEngine] Failed to read MIDI file: " << actualPath << std::endl;
        return j.dump(); // Return empty array
    }

    // Midifile organizes events by track
    for (int track = 0; track < midifile.getTrackCount(); track++) {
        std::string trackName = "Track " + std::to_string(track);
        bool isDrum = false;
        int program = 0;
        int noteCount = 0;

        for (int i = 0; i < midifile[track].size(); i++) {
            auto& event = midifile[track][i];
            
            if (event.isTrackName() || event.isInstrumentName()) {
                trackName = event.getMetaContent();
            }
            if (event.isPatchChange()) {
                program = event.getP1(); // Program number
            }
            if (event.isNoteOn()) {
                noteCount++;
                if (event.getChannel() == 9) isDrum = true; // Channel 10 is index 9
            }
        }

        // Only show tracks to the user that actually contain notes!
        if (noteCount > 0) {
            nlohmann::json trackJson;
            trackJson["id"] = track;
            trackJson["name"] = trackName;
            trackJson["is_drum"] = isDrum;
            trackJson["program"] = program;
            trackJson["note_count"] = noteCount;
            j.push_back(trackJson);
        }
    }
    return j.dump();

}


// --- REPLACEMENT 1: Put this where your current stringToMidiPitch is ---
int stringToMidiPitch(const std::string& noteName) {
    std::string cleanName = noteName;
    // Strip "note_" if it exists
    if (cleanName.find("note_") == 0) cleanName = cleanName.substr(5);
    
    // CRITICAL FIX: Erase carriage returns or spaces that crash std::stoi
    cleanName.erase(std::remove_if(cleanName.begin(), cleanName.end(), [](unsigned char c) { return std::isspace(c); }), cleanName.end());

    std::vector<std::string> names = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    std::string noteStr = ""; std::string octaveStr = "";

    if (cleanName.length() >= 2) {
        if (cleanName[1] == '#') { noteStr = cleanName.substr(0, 2); octaveStr = cleanName.substr(2); }
        else { noteStr = cleanName.substr(0, 1); octaveStr = cleanName.substr(1); }
    }
    
    int octave = 4; // Safe fallback
    try { if (!octaveStr.empty()) octave = std::stoi(octaveStr); } catch(...) {}

    int noteIndex = 0;
    for (int i = 0; i < names.size(); i++) {
        if (names[i] == noteStr) { noteIndex = i; break; }
    }
    return (octave + 1) * 12 + noteIndex;
}


// --- REPLACEMENT 2: Put this where your current transposeScore is ---
// void GameEngine::transposeScore(int semitones) {
//     if (currentScore.empty() || semitones == 0) return;

//     std::cout << "[GameEngine] Transposing score by " << semitones << " semitones." << std::endl;
//     std::vector<std::string> names = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

//     for (auto& event : currentScore) {
//         int currentMidi = stringToMidiPitch(event.noteName);
//         int newMidi = currentMidi + semitones;

//         // OCTAVE WRAP: Keep it on the physical piano
//         while (newMidi > 108) newMidi -= 12;
//         while (newMidi < 21)  newMidi += 12;

//         int octave = (newMidi / 12) - 1;
//         std::string cleanPitch = names[newMidi % 12] + std::to_string(octave);

//         // SAFELY OVERWRITE: Exactly "note_C4", guaranteeing no double prefixes!
//         event.noteName = "note_" + cleanPitch;
//     }

//     // Stop playback and reload the modified buffer
//     stopGame();
//     loadScore(currentScore); 
// }


void GameEngine::transposeScore(int semitones) {
    if (currentScore.empty() || semitones == 0) return;

    bool wasPlaying = isSequencePlaying.load();
    if (wasPlaying) {
        pauseGame();
        // Ensure the playback thread has safely parked and saved the playhead
        if (sequencerThread.joinable()) sequencerThread.join(); 
    }

    std::cout << "[GameEngine] Transposing score by " << semitones << " semitones." << std::endl;
    std::vector<std::string> names = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

    for (auto& event : currentScore) {
        int currentMidi = stringToMidiPitch(event.noteName);
        int newMidi = currentMidi + semitones;

        // OCTAVE WRAP: Keep it on the physical piano
        while (newMidi > 108) newMidi -= 12;
        while (newMidi < 21)  newMidi += 12;

        int octave = (newMidi / 12) - 1;
        std::string cleanPitch = names[newMidi % 12] + std::to_string(octave);

        // SAFELY OVERWRITE: Exactly "note_C4", guaranteeing no double prefixes!
        event.noteName = "note_" + cleanPitch;
    }

    if (wasPlaying) {
        resumeGame(); // Pick up exactly where we left off!
    }
}



double GameEngine::loadScoreFromTracks(const std::string& filepath, const std::vector<int>& selectedTrackIds) {
    std::vector<NoteEvent> newScore;
    
    
    std::string actualPath = filepath;
    std::string ext = filepath.substr(filepath.find_last_of(".") + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    if (ext == "mxl") {
        actualPath = filepath.substr(0, filepath.find_last_of('.')) + ".mid";
    }
    
    
    MidiFile midifile;


    if (!midifile.read(actualPath)) return -1.0;

    midifile.doTimeAnalysis();
    midifile.linkNotePairs(); 

    std::cout << "[GameEngine] Extracting selected tracks (Accurate Sustain Logic)..." << std::endl;

    struct RawNote { int pitch; double start; double end; int vel; };
    std::vector<RawNote> rawNotes;

    for (int trackId : selectedTrackIds) {
        if (trackId >= midifile.getTrackCount()) continue;

        // 1. Scan for Sustain Pedal Windows (CC 64)
        struct PedalWindow { double start; double end; };
        std::vector<PedalWindow> pedals;
        bool isPedalDown = false;
        double pedalDownTime = 0.0;

        for (int i = 0; i < midifile[trackId].size(); i++) {
            auto& event = midifile[trackId][i];
            // CC 64 is the Sustain Pedal. >= 64 means pressed.
            if (event.isController() && event.getP1() == 64) {
                if (event.getP2() >= 64 && !isPedalDown) {
                    isPedalDown = true;
                    pedalDownTime = event.seconds;
                } else if (event.getP2() < 64 && isPedalDown) {
                    isPedalDown = false;
                    pedals.push_back({pedalDownTime, event.seconds});
                }
            }
        }
        if (isPedalDown) pedals.push_back({pedalDownTime, midifile.getFileDurationInSeconds()});

        // 2. Extract Notes (Ignoring zero-velocity NoteOff hacks)
        for (int i = 0; i < midifile[trackId].size(); i++) {
            auto& event = midifile[trackId][i];
            
            if (event.isNoteOn() && event.isLinked() && event.getVelocity() > 0) {
                if (event.getChannel() == 9) continue; // Ignore drums
                rawNotes.push_back({event.getP1(), event.seconds, event.getLinkedEvent()->seconds, event.getVelocity()});
            }
        }

        // 3. Apply 88-Key Bounds (Strictly playing the notes exactly as written!)
        for (auto& note : rawNotes) {
            if (note.pitch < 21 || note.pitch > 108) continue; 
            double duration = note.end - note.start;
            if (duration > 0) {
                // Add the note to the timeline exactly as long as the finger is held
                newScore.push_back({midiToNoteName(note.pitch), note.start, duration, true}); 
            }
        }

        // 4. Inject Real Pedals directly into the timeline!
        // If the MIDI had no CC 64 events, 'pedals' is empty, and this loop instantly skips!
        for (const auto& pedal : pedals) {
            double duration = pedal.end - pedal.start;
            if (duration > 0) {
                // Translate the MIDI CC 64 pedal into our engine's readable format
                newScore.push_back({"sustain", pedal.start, duration, true});
            }
        }
    }

    if (newScore.empty()) { std::cerr << "[GameEngine] No valid notes found." << std::endl; return -1.0; }
    
    // Crucial Sort
    std::sort(newScore.begin(), newScore.end(), [](const NoteEvent& a, const NoteEvent& b) {
        return a.startTimeSec < b.startTimeSec;
    });

    std::cout << "[GameEngine] Successfully loaded " << newScore.size() << " notes." << std::endl;
    loadScore(newScore); 
    const auto& lastEvent = newScore.back();
    return lastEvent.startTimeSec + lastEvent.durationSec;
}


double GameEngine::loadScoreFromFile(const std::string& filepath) {
    std::vector<NoteEvent> score;
    std::ifstream file(filepath);
    
    if (!file.is_open()) {
        std::cerr << "[GameEngine] Error: Could not open score file: " << filepath << std::endl;
        return -1.0;
    }
    
    std::string line, segment;
    while (std::getline(file, line)) {
        if (line.empty()) continue;
        std::stringstream ss(line);
        std::vector<std::string> parts;
        while(std::getline(ss, segment, ',')) {
            parts.push_back(segment);
        }
        if (parts.size() >= 3) {
            try {
                // Future MIDI / MXL logic can be routed here!
                score.push_back({"note_" + parts[0], std::stod(parts[1]), std::stod(parts[2]), true});
            } catch (...) {}
        }
    }
    
    if (!score.empty()) {
        loadScore(score); // Pass to the internal engine
        const auto& lastEvent = score.back();
        return lastEvent.startTimeSec + lastEvent.durationSec; 
    }
    
    return -1.0; 
}



// ==========================================
// --- TEMPO SCALING LOGIC ---
// ==========================================
// void GameEngine::applyTempo(double oldSpeedMultiplier, double newSpeedMultiplier) {
//     if (currentScore.empty() || oldSpeedMultiplier <= 0.0 || newSpeedMultiplier <= 0.0) return;
    
//     // If going from 1.0 (normal) to 2.0 (double speed), times should be cut in half (ratio = 0.5)
//     double ratio = oldSpeedMultiplier / newSpeedMultiplier; 
    
//     std::cout << "[GameEngine] Applying Tempo scale. Ratio: " << ratio << std::endl;

//     for (auto& event : currentScore) {
//         event.startTimeSec *= ratio;
//         event.durationSec *= ratio;
//     }

//     // Stop playback and rebuild timeline with the scaled score
//     stopGame();
//     loadScore(currentScore); 
// }

void GameEngine::applyTempo(double oldSpeedMultiplier, double newSpeedMultiplier) {
    if (currentScore.empty() || oldSpeedMultiplier <= 0.0 || newSpeedMultiplier <= 0.0) return;
    
    bool wasPlaying = isSequencePlaying.load();
    double currentPlayhead = 0.0;

    if (wasPlaying) {
        pauseGame();
        if (sequencerThread.joinable()) sequencerThread.join();
        currentPlayhead = m_pauseTimeSec.load();
    } else {
        currentPlayhead = m_pauseTimeSec.load(); 
    }

    double ratio = oldSpeedMultiplier / newSpeedMultiplier; 
    std::cout << "[GameEngine] Applying Tempo scale. Ratio: " << ratio << std::endl;

    for (auto& event : currentScore) {
        event.startTimeSec *= ratio;
        event.durationSec *= ratio;
    }

    // CRITICAL: Scale the saved playhead so the song resumes at the exact same musical moment!
    m_pauseTimeSec.store(currentPlayhead * ratio);

    if (wasPlaying) {
        resumeGame();
    }
}

// ==========================================
// --- WAV RECORDING LOGIC ---
// ==========================================
// void GameEngine::startRecording() {
//     if (RECORDING_STORING_FOLDER.empty() || NOTES_RECORDING_STORING_FOLDER.empty()) return;

//     // --- NEW: CREATE DIRECTORY IF IT DOESN'T EXIST ---
//     if (!std::filesystem::exists(RECORDING_STORING_FOLDER)) {
//         try {
//             std::filesystem::create_directories(RECORDING_STORING_FOLDER);
//             std::cout << "[GameEngine] Created recording folder: " << RECORDING_STORING_FOLDER << std::endl;
//         } catch (const std::exception& e) {
//             std::cerr << "[GameEngine] ERROR: Could not create recording folder: " << e.what() << std::endl;
//             return;
//         }
//     }

//     if (!std::filesystem::exists(NOTES_RECORDING_STORING_FOLDER)) {
//         try {
//             std::filesystem::create_directories(NOTES_RECORDING_STORING_FOLDER);
//             std::cout << "[GameEngine] Created recording folder: " << NOTES_RECORDING_STORING_FOLDER << std::endl;
//         } catch (const std::exception& e) {
//             std::cerr << "[GameEngine] ERROR: Could not create recording folder for notes: " << e.what() << std::endl;
//             return;
//         }
//     }





//     std::lock_guard<std::mutex> lock(m_recordMutex);
//     if (m_isRecording.load()) return;


//     // Reset the Text Recording Arrays
//     {
//         std::lock_guard<std::mutex> noteLock(m_noteRecordMutex);
//         m_activeRecordedNotes.clear();
//         m_recordedScore.clear();
//         m_recordedScore.reserve(1000); // Reserve a tiny 1,000 note buffer
        
//         // Create the TEMP text file instantly
//         if (!NOTES_RECORDING_STORING_FOLDER.empty()) {
//             std::string baseFileName = std::string(timeBuf) + "_recording_TEMP.txt";
//             m_currentTextRecordingPath = NOTES_RECORDING_STORING_FOLDER + baseFileName;
//             // Open with 'trunc' to create an empty file
//             std::ofstream outFile(m_currentTextRecordingPath, std::ios::trunc); 
//             outFile.close();
//         }
//     }


//     // 1. Generate timestamp formatting
//     auto now = std::chrono::system_clock::now();
//     std::time_t now_c = std::chrono::system_clock::to_time_t(now);
//     std::tm parts;
//     localtime_s(&parts, &now_c);
//     char timeBuf[64];
//     std::strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d_%H-%M-%S", &parts);

//     // 2. Set temporary file name
//     m_currentRecordingPath = RECORDING_STORING_FOLDER + std::string(timeBuf) + "_recording_TEMP.wav";

//     drwav_data_format format;
//     format.container = drwav_container_riff;
//     format.format = DR_WAVE_FORMAT_IEEE_FLOAT;
//     format.channels = 2; // Assuming stereo buffer from your engine
//     format.sampleRate = SAMPLE_RATE;
//     format.bitsPerSample = 32;

//     if (!drwav_init_file_write(&m_wavWriter, m_currentRecordingPath.c_str(), &format, NULL)) {
//         std::cerr << "[GameEngine] Failed to open WAV for recording: " << m_currentRecordingPath << std::endl;
//         return;
//     }

//     m_recordingStartTime = std::chrono::high_resolution_clock::now();
//     m_isRecording.store(true);
//     std::cout << "[GameEngine] Started recording..." << std::endl;
// }


void GameEngine::startRecording() {
    if (RECORDING_STORING_FOLDER.empty() || NOTES_RECORDING_STORING_FOLDER.empty()) return;

    // --- 1. GENERATE TIMESTAMP FIRST (So it's available for both files) ---
    auto now = std::chrono::system_clock::now();
    std::time_t now_c = std::chrono::system_clock::to_time_t(now);
    std::tm parts;
    localtime_s(&parts, &now_c);
    char timeBuf[64];
    std::strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d_%H-%M-%S", &parts);

    // --- 2. CREATE DIRECTORIES ---
    if (!std::filesystem::exists(RECORDING_STORING_FOLDER)) {
        try { std::filesystem::create_directories(RECORDING_STORING_FOLDER); } catch (...) { return; }
    }
    if (!std::filesystem::exists(NOTES_RECORDING_STORING_FOLDER)) {
        try { std::filesystem::create_directories(NOTES_RECORDING_STORING_FOLDER); } catch (...) { return; }
    }

    std::lock_guard<std::mutex> lock(m_recordMutex);
    if (m_isRecording.load()) return;

    // --- 3. RESET TEXT ARRAYS & CREATE TEMP TXT ---
    {
        std::lock_guard<std::mutex> noteLock(m_noteRecordMutex);
        m_activeRecordedNotes.clear();
        m_recordedScore.clear();
        m_recordedScore.reserve(1000); 
        
        // timeBuf is now correctly defined above
        std::string baseFileName = std::string(timeBuf) + "_recording_TEMP.txt";
        m_currentTextRecordingPath = NOTES_RECORDING_STORING_FOLDER + baseFileName;
        
        std::ofstream outFile(m_currentTextRecordingPath, std::ios::trunc); 
        outFile.close();
    }

    // --- 4. INITIALIZE AUDIO FILE ---
    m_currentRecordingPath = RECORDING_STORING_FOLDER + std::string(timeBuf) + "_recording_TEMP.wav";

    drwav_data_format format;
    format.container = drwav_container_riff;
    format.format = DR_WAVE_FORMAT_IEEE_FLOAT;
    format.channels = 2; 
    format.sampleRate = SAMPLE_RATE;
    format.bitsPerSample = 32;

    if (!drwav_init_file_write(&m_wavWriter, m_currentRecordingPath.c_str(), &format, NULL)) return;

    m_recordingStartTime = std::chrono::high_resolution_clock::now();
    m_isRecording.store(true);
}


void GameEngine::stopRecording() {
    std::lock_guard<std::mutex> lock(m_recordMutex);
    if (!m_isRecording.load()) return;

    m_isRecording.store(false);
    drwav_uninit(&m_wavWriter); // Finalizes the WAV header

    // Calculate duration
    auto now = std::chrono::high_resolution_clock::now();
    long long durationSec = std::chrono::duration_cast<std::chrono::seconds>(now - m_recordingStartTime).count();

    // Rename the file to include the final duration
    std::string finalPath = m_currentRecordingPath;
    size_t tempPos = finalPath.find("_TEMP.wav");
    if (tempPos != std::string::npos) {
        finalPath.replace(tempPos, 9, "_" + std::to_string(durationSec) + "s.wav");
        std::rename(m_currentRecordingPath.c_str(), finalPath.c_str());
    }

    std::cout << "[GameEngine] Recording saved to: " << finalPath << std::endl;
    // --- NEW: SAVE THE TEXT SCORE ---
    // --- NEW: FLUSH AND CLEAN RAM ---
    if (!NOTES_RECORDING_STORING_FOLDER.empty()) {
        std::lock_guard<std::mutex> noteLock(m_noteRecordMutex);
        
        // 1. Flush any leftover notes in the buffer
        flushTextRecording();
        
        // 2. Rename the TEMP text file to match the WAV file's duration name
        if (!m_currentTextRecordingPath.empty() && std::filesystem::exists(m_currentTextRecordingPath)) {
            std::string finalWavName = finalPath.substr(finalPath.find_last_of("/\\") + 1);
            std::string finalTxtName = finalWavName;
            finalTxtName.replace(finalTxtName.find(".wav"), 4, ".txt");
            std::string finalTxtPath = NOTES_RECORDING_STORING_FOLDER + finalTxtName;
            
            std::rename(m_currentTextRecordingPath.c_str(), finalTxtPath.c_str());
            std::cout << "[GameEngine] Saved Text Score to: " << finalTxtPath << std::endl;
            m_currentTextRecordingPath = "";
        }

        // 3. DROP THE MEMORY COMPLETELY
        m_activeRecordedNotes.clear();
        m_recordedScore.clear();
        m_recordedScore.shrink_to_fit(); // <--- Forces RAM release back to OS
    }
}

void GameEngine::writeBufferToWav(const float* buffer, size_t frameCount) {
    if (!m_isRecording.load()) return;
    // m_recordMutex is only ever otherwise held by startRecording()/stopRecording()
    // — brief, one-time filesystem/drwav setup, not disk I/O per buffer — so a
    // real lock here costs nothing measurable. The previous try_lock silently
    // DROPPED whole buffers of PCM data on any contention (i.e. right as
    // recording starts or stops), splicing a discontinuity into the WAV file
    // and desyncing its audible duration from its declared/renamed duration.
    // That's the other half of the "electrical noise" bug (see render()).
    std::lock_guard<std::mutex> lock(m_recordMutex);
    drwav_write_pcm_frames(&m_wavWriter, frameCount, buffer);
}


// void GameEngine::startGame(GameMode mode) {
//     // Ensure cleanup of previous state
//     isInputMonitoring.store(false);
//     isSequencePlaying.store(false);
//     if (sequencerThread.joinable()) sequencerThread.join();
//     if (inputMonitorThread.joinable()) inputMonitorThread.join();
    
//     currentMode.store(mode);
//     m_pauseTimeSec.store(0.0); // Reset playhead on fresh start!
//     isPaused.store(false);


    
//     // Start Input Thread if needed (Mode 2, 6)
//     if (mode == GameMode::FREE_PLAY_EKEYBOARD_INPUT || mode == GameMode::USER_PRACTISE_KEYBOARD_MOUSE) 
//         startNativeKeyboardInput();
//     }
    
//     // Start Sequencer Thread if needed (Mode 4, 5, 6)
//     if (mode == GameMode::COMPUTER_ONLY || mode == GameMode::USER_PRACTISE_KEYBOARD_MOUSE || mode == GameMode::COMPUTER_USER_SYNC_NOT_MIDI) {
//         isSequencePlaying.store(true);
//         // isPaused.store(false);
//         sequencerThread = std::thread(&GameEngine::sequencerLoop, this);
//         // sequencerThread.detach(); 
//     }
// }

// void GameEngine::startGame() {
//     // Ensure cleanup of previous state
//     isSequencePlaying.store(false);
//     if (sequencerThread.joinable()) sequencerThread.join();
    
//     m_pauseTimeSec.store(0.0); // Reset playhead on fresh start!
//     isPaused.store(false);

//     // Input thread is now fully managed by setInputMode! We only worry about the sequencer.
//     if (currentSequencerMode.load() != SequencerMode::FREE_PLAY) {
//         isSequencePlaying.store(true);
//         sequencerThread = std::thread(&GameEngine::sequencerLoop, this);
//     }
// }


void GameEngine::startGame() {

    if (currentSequencerMode.load() == SequencerMode::DJ_MODE) {
        djStartPlayback();
        return;
    }


    isSequencePlaying.store(false);
    if (sequencerThread.joinable()) sequencerThread.join();
    
    m_pauseTimeSec.store(0.0); // Reset playhead on fresh start!
    isPaused.store(false);

    auto mode = currentSequencerMode.load();

    // --- ONLY calculate hand-splitting if we actually enter a training mode ---
    if (mode == SequencerMode::TRAIN_ALL || mode == SequencerMode::TRAIN_LEFT || mode == SequencerMode::TRAIN_RIGHT) {
        applyHandSplitting(); 
    }

    if (mode != SequencerMode::FREE_PLAY) {
        isSequencePlaying.store(true);
        sequencerThread = std::thread(&GameEngine::sequencerLoop, this);
    }
}


void GameEngine::applyHandSplitting() {
    if (currentScore.empty()) return;
    
    // Only calculate if we are in a mode that actually needs hands!
    auto mode = currentSequencerMode.load(std::memory_order_relaxed);
    if (mode != SequencerMode::TRAIN_LEFT && mode != SequencerMode::TRAIN_RIGHT) {
        for (auto& ev : currentScore) ev.hand = std::nullopt;
        return;
    }
    
    if (currentScore[0].hand.has_value()) return; // Already split

    std::cout << "[GameEngine] Executing 44/44 8-Finger Hand-Splitting..." << std::endl;
    size_t i = 0;
    while (i < currentScore.size()) {
        size_t j = i;
        // Group simultaneous notes (15ms window)
        while (j < currentScore.size() && std::abs(currentScore[j].startTimeSec - currentScore[i].startTimeSec) < 0.015) { 
            j++; 
        }

        std::vector<NoteEvent*> chordNotes;
        for (size_t k = i; k < j; ++k) {
            if (currentScore[k].noteName == "sustain" || currentScore[k].noteName == "soft" || currentScore[k].noteName == "sostenuto") {
                currentScore[k].hand = std::nullopt; // Pedals have no hand
            } else {
                chordNotes.push_back(&currentScore[k]);
            }
        }

        if (!chordNotes.empty()) {
            // Sort physical keys by pitch
            extern int stringToMidiPitch(const std::string&); 
            std::sort(chordNotes.begin(), chordNotes.end(), [](const NoteEvent* a, const NoteEvent* b) {
                return stringToMidiPitch(a->noteName) < stringToMidiPitch(b->noteName);
            });

            // 1. The 44/44 Split (Middle C is 60)
            int leftCount = 0;
            for (auto* note : chordNotes) {
                if (stringToMidiPitch(note->noteName) < 60) leftCount++;
            }
            int rightCount = chordNotes.size() - leftCount;

            // 2. The 8-Finger Constraint
            if (chordNotes.size() <= 8) {
                if (leftCount > 4) leftCount = 4; // Overflow highest to right
                else if (rightCount > 4) leftCount = chordNotes.size() - 4; // Overflow lowest to left
            } else {
                leftCount = chordNotes.size() / 2; // Fallback for physically impossible chords
            }

            // Assign hands
            for (size_t k = 0; k < chordNotes.size(); ++k) {
                if (k < leftCount) chordNotes[k]->hand = NoteHand::LEFT;
                else chordNotes[k]->hand = NoteHand::RIGHT;
            }
        }
        i = j; 
    }
}


// --- NEW: THE HAND REMOVER ---
void GameEngine::removeHandSplitting() {
    if (currentScore.empty() || !currentScore[0].hand.has_value()) return;
    std::cout << "[GameEngine] Removing Hand-Splitting..." << std::endl;
    for (auto& ev : currentScore) {
        ev.hand = std::nullopt; // Strip it cleanly
    }
}

void GameEngine::pauseGame() {

    if (currentSequencerMode.load() == SequencerMode::DJ_MODE) {
        djStopPlayback();
        return;
    }

    
    if (!isSequencePlaying.load() || isPaused.load()) return;
    
    // INSTANTLY freeze the exact playhead time for the visualizer!
    auto now = std::chrono::high_resolution_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - startTime);
    m_pauseTimeSec.store(elapsed.count() / 1000000.0);
    
    isPaused.store(true); 
}


void GameEngine::resumeGame() {
    if (isSequencePlaying.load() && !isPaused.load()) return;
    isPaused.store(false);
    isSequencePlaying.store(true);
    if (sequencerThread.joinable()) sequencerThread.join();
    // Spawn a brand new thread! It will read m_pauseTimeSec and fast-forward.
    sequencerThread = std::thread(&GameEngine::sequencerLoop, this);
    // sequencerThread.detach(); 
}



void GameEngine::stopGame() {
    isSequencePlaying.store(false);
    isPaused.store(false);
    if (sequencerThread.joinable()) sequencerThread.join();
    m_pauseTimeSec.store(0.0); // Reset playhead
}


// --- TIER 2: MODIFIED: Native Keyboard Input Logic (Windows-specific) ---

// Helper function to convert a WinAPI Virtual Key Code (VK_CODE) to a string (e.g., "A", "Space")
// This is a minimal implementation, you'll need to expand it for all keys you want to support.
// Helper function remains the same
std::string vkCodeToString(int vk_code) {
    if (vk_code >= 0x41 && vk_code <= 0x5A) { return std::string(1, (char)vk_code); } // A-Z
    if (vk_code >= 0x30 && vk_code <= 0x39) { return std::string(1, (char)vk_code); } // 0-9
    switch (vk_code) {
        case VK_SPACE: return "SPACE";
        case VK_SHIFT: return "SHIFT";
        case VK_CONTROL: return "CTRL";
        case VK_TAB: return "TAB";
        case VK_MENU: return "ALT";
        case VK_RETURN: return "ENTER";
        case VK_ESCAPE: return "ESC";
        case VK_BACK: return "BACKSPACE";
        case VK_UP: return "UP";
        case VK_DOWN: return "DOWN";
        case VK_LEFT: return "LEFT";
        case VK_RIGHT: return "RIGHT";
        case VK_OEM_COMMA: return ",";
        case VK_OEM_PERIOD: return ".";
        case VK_OEM_2: return "/";
        case VK_OEM_1: return ";";
        case VK_OEM_7: return "'";
        case VK_OEM_4: return "[";
        case VK_OEM_6: return "]";
        case VK_OEM_MINUS: return "-";
        case VK_OEM_PLUS: return "=";
        case VK_OEM_5: return "\\";
        case VK_OEM_3: return "`";
        default: return "VK_" + std::to_string(vk_code);
    }
}



// bool GameEngine::loadSamplesFromFolder(const std::string& folder_path) {
//     namespace fs = std::filesystem;
//     loadedSamples.clear(); 
    
//     // 1. Initial Validation
//     if (!fs::exists(folder_path) || !fs::is_directory(folder_path)) {
//         std::cerr << "Error: Samples folder not found or is not a directory: " << folder_path << std::endl;
//         return false;
//     }

//     // 2. Scan the folder and build a map of NoteName to FilePath
//     // This is necessary for both modes, as it establishes the files to process.
//     InputNoteMap noteToWavPath; 
//     for (const auto& entry : fs::directory_iterator(folder_path)) {
//         if (entry.is_regular_file() && entry.path().extension() == ".wav") {
//             const std::string note_name = entry.path().stem().string(); 
//             // NoteToPathMap / InputNoteMap resolves to <string, string> (NoteName, FilePath)
//             noteToWavPath[note_name] = entry.path().string();
//         }
//     }

//     if (noteToWavPath.empty()) {
//         std::cerr << "Error: No WAV files found in samples folder: " << folder_path << std::endl;
//         return false;
//     }
    
//     // 3. Conditional Loading/Analysis based on the Engine Selection
//     #if USE_SYNTHESIS_ENGINE == 1
//     {
//         // ====================================================================
//         // === SYNTHESIS MODE FIX: Call the bulk analysis function ===
//         // ====================================================================
//         // loadAndAnalyzeWAVs is defined in AudioAnalysis.cpp and handles file loading, 
//         // downmixing, analysis, and population of the loadedSamples map (SpectralModel).
//         std::cout << "--- SYNTHESIS MODE ACTIVE: Pre-analyzing Spectral Models ---\n";
        
//         // This is where the actual analysis happens, populating loadedSamples and GLOBAL_PITCH_MAP.
//         bool success = loadAndAnalyzeWAVs(noteToWavPath, loadedSamples, GLOBAL_PITCH_MAP);
        
//         std::cout << "Loaded " << loadedSamples.size() << " Spectral Models into memory." << std::endl;
        
//         return success;
//     }
//     #elif USE_SYNTHESIS_ENGINE == 3
//     {
//         // ====================================================================
//         // === SOA VOICE MANAGER MODE (Mode 3): Load Raw (Inline Block) ===
//         // ====================================================================
//         std::cout << "--- SOA VOICE MANAGER MODE ACTIVE: Loading Raw WAV and creating Configs ---\n";
        
//         // --- START RAW WAV LOADING BLOCK (Duplicated Logic) ---
//         RawWavDataMap outRawData;
//         int successfulLoads = 0;
//         outRawData.clear();

//         for (const auto& pair : noteToWavPath) {
//             const std::string& note_name = pair.first;
//             const std::string& file_path = pair.second;

//             drwav wav;
//             if (!drwav_init_file(&wav, file_path.c_str(), NULL)) {
//                 std::cerr << "Error: Failed to initialize drwav for file: " << note_name << std::endl;
//                 continue;
//             }

//             unsigned int channels = wav.channels;
//             unsigned int sampleRate = wav.sampleRate;
//             drwav_uint64 totalPCMFrameCount = wav.totalPCMFrameCount;
            
//             // if (sampleRate != SAMPLE_RATE) { 
//             //     std::cerr << "Warning: Skipping " << note_name 
//             //               << ". Sample rate mismatch (" << sampleRate << "Hz) expected " 
//             //               << SAMPLE_RATE << "Hz." << std::endl;
//             //     drwav_uninit(&wav);
//             //     continue;
//             // }
            
//             // std::vector<float> floatData(totalPCMFrameCount * channels); 
//             // drwav_uint64 framesRead = drwav_read_pcm_frames_f32(&wav, totalPCMFrameCount * channels, floatData.data());
//             // drwav_uninit(&wav); 
//             // === CONSOLIDATED LOAD & RESAMPLE BLOCK ===
//             std::vector<float> floatData(totalPCMFrameCount * channels);
//             drwav_uint64 framesRead = drwav_read_pcm_frames_f32(&wav, totalPCMFrameCount * channels, floatData.data());
//             drwav_uninit(&wav); // File is read, close it safely now.

//             if (sampleRate != SAMPLE_RATE) {
//                 std::cout << "[RESAMPLE] " << note_name << ": " << sampleRate << "Hz -> " << SAMPLE_RATE << "Hz" << std::endl;
                
//                 double ratio = (double)sampleRate / (double)SAMPLE_RATE;
//                 size_t newFrameCount = (size_t)(totalPCMFrameCount / ratio);
//                 std::vector<float> resampled(newFrameCount * channels);

//                 for (size_t i = 0; i < newFrameCount; ++i) {
//                     double srcFrame = i * ratio;
//                     size_t low = (size_t)srcFrame;
//                     size_t high = std::min(low + 1, (size_t)totalPCMFrameCount - 1);
//                     float weight = (float)(srcFrame - low);

//                     for (unsigned int ch = 0; ch < channels; ++ch) {
//                         float v1 = floatData[low * channels + ch];
//                         float v2 = floatData[high * channels + ch];
//                         resampled[i * channels + ch] = v1 + weight * (v2 - v1);
//                     }
//                 }
//                 floatData = std::move(resampled); // Replace original with resampled bits
//                 totalPCMFrameCount = newFrameCount; // Update count for the mono logic below
//                 framesRead = totalPCMFrameCount * channels; // Force success for the check below
//             }
//             // ==========================================

//             if (framesRead != totalPCMFrameCount * channels) {
//                 std::cerr << "Error: Could not read all PCM frames for: " << note_name << std::endl;
//                 continue;
//             }
            
//             std::vector<float> monoData;
//             if (channels > 1) {
//                 monoData.resize(totalPCMFrameCount);
//                 for (drwav_uint64 i = 0; i < totalPCMFrameCount; ++i) {
//                     monoData[i] = (floatData[i * channels] + floatData[i * channels + 1]) / 2.0f;
//                 }
//             } else {
//                 monoData = std::move(floatData); 
//             }

//             // =========================================================
//             // === NEW: PEAK/LOW ANALYSIS BLOCK (Insert Here) ===
//             // =========================================================
//             // float max_peak = 0.0f;
//             // float min_peak = 0.0f;
//             // for (float sample : monoData) {
//             //     if (sample > max_peak) max_peak = sample;
//             //     if (sample < min_peak) min_peak = sample;
//             // }
            
//             // // Note: max_abs is used to calculate normalization factor later
//             // float max_abs = std::max(std::abs(max_peak), std::abs(min_peak));

//             // std::cout << "[PEAK_ANALYSIS] Note: " << note_name
//             //           << " | Peak Max: " << max_peak
//             //           << " | Peak Min: " << min_peak
//             //           << " | Max Abs: " << max_abs
//             //           << " | Samples: " << monoData.size()
//             //           << std::endl;
//             // =========================================================
//             // =========================================================
//             // === NAN & CORRUPTION SCANNER ===
//             // =========================================================
//             float max_peak = -1.0f;
//             float min_peak = 1.0f;
//             bool file_has_nan = false;
//             size_t nan_index = 0;

//             for (size_t i = 0; i < monoData.size(); ++i) {
//                 float sample = monoData[i];
                
//                 // 1. Check for NaN or Infinity
//                 if (std::isnan(sample) || std::isinf(sample)) {
//                     file_has_nan = true;
//                     nan_index = i;
//                     break; 
//                 }

//                 // 2. Track Peaks
//                 if (sample > max_peak) max_peak = sample;
//                 if (sample < min_peak) min_peak = sample;
//             }

//             if (file_has_nan) {
//                 std::cerr << "\n[!!!] CRITICAL CORRUPTION: " << note_name << ".wav contains NaN!" << std::endl;
//                 std::cerr << "Found at sample index: " << nan_index << std::endl;
//                 std::cerr << "Action: This file will cause the engine to crash. Replace it." << std::endl;
                
//                 // Optional: Fix it in memory so it doesn't crash the engine immediately
//                 std::fill(monoData.begin(), monoData.end(), 0.0f); 
//             } else {
//                 // Basic stats to ensure the file isn't just silence or garbage
//                 std::cout << "[LOADED] " << note_name << " | Samples: " << monoData.size() 
//                         << " | Peak Range: [" << min_peak << " to " << max_peak << "]" << std::endl;
//             }
//             // =========================================================
            
//             outRawData[note_name] = std::move(monoData);
//             successfulLoads++;
//         }
        
//         if (successfulLoads == 0) {
//             std::cerr << "Failed to load raw WAV data for Mode 3." << std::endl;
//             return false;
//         }
//         // --- END RAW WAV LOADING BLOCK ---
        
//         // Assign the temporary raw data to the persistent member variable
//         // CRITICAL: This MUST be done to ensure data lifetime!
//         rawWavData = std::move(outRawData); 

//         // Now convert the raw data map into the final configuration vector (loadedSamples)
//         loadedSamples.clear();
//         for (const auto& pair : rawWavData) {
//             // NoteInstanceConfig takes a reference to the vector<float> (pair.second)
//             // loadedSamples.emplace_back(pair.second, pair.first); 
//             loadedSamples.emplace_back(std::move(pair.second), pair.first);
//         }
        
//         std::cout << "Loaded " << loadedSamples.size() << " Note Configs into memory." << std::endl;
//         return true;
//     }
//     #elif USE_SYNTHESIS_ENGINE !=4
//     {
//         // ====================================================================
//         // === SAMPLER MODE: Load Raw into loadedSamples ===
//         // ====================================================================
//         std::cout << "--- SAMPLER MODE ACTIVE: Loading Raw WAV Samples ---\n";
        
//         // CRITICAL: Since SampleDataMap is defined as RawWavDataMap in Sampler Mode,
//         // we can call the function and cast/rely on the underlying type being the same.
//         // We must cast loadedSamples to the correct reference type.
        
//         // Note: This relies on SampleDataMap == RawWavDataMap when USE_SYNTHESIS_ENGINE != 3 (and != 1)
//         RawWavDataMap& rawMap = reinterpret_cast<RawWavDataMap&>(loadedSamples);
        
//         if (!loadRawWavData(noteToWavPath, rawMap)) {
//             std::cerr << "Failed to load raw WAV data for Sampler Mode." << std::endl;
//             return false;
//         }
        
//         // No need to clear loadedSamples here since loadRawWavData clears the map passed by reference.
        
//         std::cout << "Loaded " << loadedSamples.size() << " raw samples into memory." << std::endl;
//         return loadedSamples.size() > 0;
//     }
//     #elif USE_SYNTHESIS_ENGINE == 4
//     {
//         std::cout << "--- MAXIMILIAN SYNTHESIS MODE ACTIVE ---\n";
//         return true; // <-- FIX: Tell GameEngine it successfully initialized!
//     }
//     #endif
// }


// --- In GameEngine.cpp (Add this new private member function) ---

// --- In GameEngine.cpp: GameEngine::preCalculateContext() ---
void GameEngine::preCalculateContext(std::vector<NoteEvent>& timeline) {
    if (timeline.empty()) {
        return;
    }

    // Iterate through all events that can possibly provide a context (i up to size-2)
    for (size_t i = 0; i < timeline.size(); ++i) {
        
        // 1. Skip Note OFFs (they don't trigger context for the *next* note)
        if (!timeline[i].isNoteOn) {
            timeline[i].timeToNextEvent = std::nullopt; // Ensure no context is passed
            continue;
        }

        // 2. Find the next non-simultaneous event
        size_t j = i + 1;
        while (j < timeline.size() && timeline[j].startTimeSec <= timeline[i].startTimeSec) {
            // This loop skips over all events that start at the exact same time, 
            // finding the true *next* moment in time.
            j++; 
        }
        
        // 3. Calculate and Store Context (if a non-simultaneous event exists)
        if (j < timeline.size()) {
            double next_event_time = timeline[j].startTimeSec;
            double current_event_time = timeline[i].startTimeSec;
            double time_diff = next_event_time - current_event_time;
            
            // Should always be > 0.0 due to the inner loop condition, but check defensively.
            if (time_diff > 0.0) {
                timeline[i].timeToNextEvent = time_diff;
            } else {
                timeline[i].timeToNextEvent = std::nullopt;
            }
        } else {
            // Last event (or last group of simultaneous events)
            timeline[i].timeToNextEvent = std::nullopt;
        }
    }
    
    #if AUDIO_DEBUG_LOGGING
    std::cout << "GE_PRECALC: Calculated ZC context for " << timeline.size() << " timeline events." << std::endl;
    #endif
}

// Note: Assumes NoteEvent struct has: std::string noteName; double startTimeSec; double durationSec; bool isNoteOn;
// If 'isNoteOn' is missing, add it to GameEngine.h now!

void GameEngine::buildTimeline(std::vector<NoteEvent>& timeline) {
    timeline.clear();
    timeline.reserve(currentScore.size() * 2); // Instantly allocate exact memory needed!
    
    // 1. Generate the combined ON/OFF events
    for (const auto& event : currentScore) {
        timeline.push_back({event.noteName, event.startTimeSec, event.durationSec, true, std::nullopt, event.hand}); 
        timeline.push_back({event.noteName, event.startTimeSec + event.durationSec, 0.0, false, std::nullopt, event.hand}); 
    }

    // 2. Sort the timeline by time
    // This allows simultaneous notes (chords) to be triggered in the same loop iteration.
    std::sort(timeline.begin(), timeline.end(), [](const NoteEvent& a, const NoteEvent& b) {
        if (a.startTimeSec != b.startTimeSec) {
            return a.startTimeSec < b.startTimeSec;
        }
        // Secondary sort: prioritize Note ON events over Note OFF events at the exact same time
        return a.isNoteOn > b.isNoteOn; 
    });
}





// UserInputFeedback GameEngine::processUserNote(const std::string& noteName, bool isDown) {
//     UserInputFeedback feedback = {noteName, isDown};
//     std::string sampleKey = noteName; 
    
//     // 1. Update User Note State & UI
//     userNoteState[noteName] = isDown; 
//     if (isDown) {
//         if (onUiNoteOn) onUiNoteOn(noteName);
//     } else {
//         if (onUiNoteOff) onUiNoteOff(noteName);
//     }

//     // 2. Audio Generation
//     if (this->api != nullptr && !m_isMuted.load(std::memory_order_relaxed)) {
//         if (isDown) {
//             bool isFreePlayMode = (currentMode.load(std::memory_order_relaxed) == GameMode::FREE_PLAY_CALLABLE || 
//                                    currentMode.load(std::memory_order_relaxed) == GameMode::FREE_PLAY_EKEYBOARD_INPUT ||
//                                    currentMode.load(std::memory_order_relaxed) == GameMode::FREE_PLAY_MIDI_INPUT);

//             if (isFreePlayMode) {
//                 this->api->noteOn(sampleKey, std::nullopt);
//                 feedback.isCorrectTargetNote = true; 
//             }
//         } else { 
//             // --- GHOST NOTE INTERCEPTOR ---
//             if (m_isUnmuting.load(std::memory_order_relaxed)) {
//                 auto it = std::find(m_ghostNotes.begin(), m_ghostNotes.end(), sampleKey);
//                 if (it != m_ghostNotes.end()) {
//                     // This is a ghost note! Delete it and SKIP the API call.
//                     m_ghostNotes.erase(it);
//                     if (m_ghostNotes.empty()) m_isUnmuting.store(false); // All ghosts cleared!
//                     return feedback; 
//                 }
//             }
//             // Normal Note Off
//             this->api->noteOff(sampleKey);
//         }
//     }

//     return feedback;
// }

UserInputFeedback GameEngine::processUserNote(const std::string& noteName, bool isDown) {
    UserInputFeedback feedback = {noteName, isDown};
    
    // If we are strictly in PC Only mode, completely ignore user input!
    if (currentSequencerMode.load(std::memory_order_relaxed) == SequencerMode::COMPUTER_ONLY) {
        return feedback; 
    }

    userNoteState[noteName] = isDown; 
    
    // Let the central thread-safe router handle the actual hardware/UI!
    changeVoiceState(noteName, false, isDown, std::nullopt);
    
    feedback.isCorrectTargetNote = true; 
    return feedback;
}


// --- ADDITION: Sequencer Loop for Mode 4 ---

// --- ADDITION: SEH Wrapper for Dangerous API Calls ---

// This function must use the /EHs or /EHa compiler flag, but we rely on the
// C-style SEH to catch the severe memory exception.
bool GameEngine::safeApiNoteOn(const std::string& noteName, std::optional<double> timeToNextNote) {
    if (m_isMuted.load(std::memory_order_relaxed) || !this->api) return true;

    // We already have a C++ try/catch in PortAudioAPI::noteOn.
    // This SEH block is to catch the low-level memory error.
    
    __try {
        if (this->api) {
            this->api->noteOn(noteName, timeToNextNote);
            return true;
        }
    } 
    __except (EXCEPTION_EXECUTE_HANDLER) {
        // This confirms a fatal memory error happened in the noteOn chain (VoiceManager)
        std::cerr << "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!" << std::endl;
        std::cerr << "[SEH_CRASH_CATCH] FATAL MEMORY ERROR (Access Violation/SEGFault) on noteOn: '" 
                  << noteName << "'." << std::endl;
        std::cerr << "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!" << std::endl;
        return false;
    }
    return false;
}

void GameEngine::sequencerLoop() {
    
    // Check if score is empty before building timeline
    if (currentScore.empty()) {
        isSequencePlaying.store(false);
        std::cout << "Sequencer finished. Score is empty." << std::endl;
        return;
    }

    // 1. Build and sort the master timeline (ON and OFF events)
    std::vector<NoteEvent> timeline;
    // NOTE: Ensure GameEngine::buildTimeline() is defined correctly!
    buildTimeline(timeline);
    // --- NEW STEP: PRE-CALCULATE CONTEXT ---
    preCalculateContext(timeline); 
    // --- END NEW STEP ---
    
    // startTime = std::chrono::high_resolution_clock::now();
    // size_t timelineIndex = 0;
    double startOffset = m_pauseTimeSec.load(std::memory_order_relaxed);
    size_t timelineIndex = 0;
    
    // FAST-FORWARD: If resuming, skip events that already happened
    while (timelineIndex < timeline.size() && timeline[timelineIndex].startTimeSec < startOffset) {
        timelineIndex++;
    }

    // TIME SHIFT: Push physical start time into the past so elapsed time seamlessly continues
    long long offset_us = (long long)(startOffset * 1000000.0);
    startTime = std::chrono::high_resolution_clock::now() - std::chrono::microseconds(offset_us);


    
    // Define constant durations (using direct type construction to be explicit)
    const std::chrono::microseconds MIN_SLEEP_DURATION(1000);   // 1ms
    const std::chrono::microseconds MAX_SLEEP_DURATION(50000);   // 50ms (for throttling)
    
    while (isSequencePlaying.load(std::memory_order_relaxed) && timelineIndex < timeline.size()) {
        
        // --- PAUSE HANDLING ---
        // if (isPaused.load(std::memory_order_relaxed)) { 
        //     auto pause_start = std::chrono::high_resolution_clock::now();
        //     while(isPaused.load(std::memory_order_relaxed)) {
        //         // Use the explicit duration constant
        //         std::this_thread::sleep_for(MIN_SLEEP_DURATION); 
        //     }
        //     startTime += (std::chrono::high_resolution_clock::now() - pause_start);
        //     continue; 
        // }
        // --- PAUSE HANDLING (Kill Thread & Save State) ---
        if (isPaused.load(std::memory_order_relaxed) || !isSequencePlaying.load(std::memory_order_relaxed)) { 
            
            // 1. Calculate exactly where we are right now
            auto currentTime = std::chrono::high_resolution_clock::now();
            std::chrono::microseconds elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(currentTime - startTime); 
            double elapsedSec = elapsed_us.count() / 1000000.0;
            
            // 2. Save the exact time if we are pausing (don't save if just stopping)
            if (isPaused.load(std::memory_order_relaxed)) {
                m_pauseTimeSec.store(elapsedSec, std::memory_order_relaxed);
            }

            // 3. Scan the history to find which notes are currently ON and haven't been turned OFF yet
            std::vector<std::string> activeToFlush;
            for(size_t i = 0; i < timelineIndex; i++) {
                if(timeline[i].isNoteOn) {
                    bool turnedOff = false;
                    for(size_t j = i + 1; j < timelineIndex; j++) {
                        if(!timeline[j].isNoteOn && timeline[j].noteName == timeline[i].noteName) {
                            turnedOff = true; 
                            break;
                        }
                    }
                    if(!turnedOff) activeToFlush.push_back(timeline[i].noteName);
                }
            }

            // // 4. Force NoteOff on those specific active notes so they don't drone
            // for (const auto& note : activeToFlush) {
            //     if (this->api && !m_isMuted.load(std::memory_order_relaxed)) this->api->noteOff(note);
            //     if (onUiNoteOff) onUiNoteOff(note);
            // }
            // 4. Force NoteOff on those specific active notes so they don't drone
            for (const auto& note : activeToFlush) {
                changeVoiceState(note, true, false, std::nullopt); // Safely forces the PC off!
            }

            // 5. Kill the thread
            std::cout << "Sequencer thread killed cleanly at: " << elapsedSec << "s" << std::endl;
            return; 
        }

        const auto& event = timeline[timelineIndex];
        
        // 2. Calculate Elapsed Time (high precision)
        auto currentTime = std::chrono::high_resolution_clock::now();
        std::chrono::microseconds elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
            currentTime - startTime
        ); 
        
        double elapsedSec = elapsed_us.count() / 1000000.0;

        // 3. Trigger Condition: Time for the next event?
        // if (elapsedSec >= event.startTimeSec) {
            
        //     // --- Mode 4: COMPUTER_ONLY Execution ---
        //     if (currentMode.load(std::memory_order_relaxed) == GameMode::COMPUTER_ONLY) {
                
        //         if (event.isNoteOn) {
        //             if (onUiNoteOn) onUiNoteOn(event.noteName);
        //             // --- CRITICAL: ZC CONTEXT CALCULATION ---
        //             // --- REPLACEMENT: READ PRE-CALCULATED CONTEXT ---
        //             std::optional<double> timeToNextNote = event.timeToNextEvent; 
        //             // --- END REPLACEMENT ---
        //             // New API call: Pass the time context for Zero-Crossing

        //             // this->api->noteOn(event.noteName, timeToNextNote); // <-- MODIFIED
        //             bool success = safeApiNoteOn(event.noteName, timeToNextNote);
        //             if (!success) {
        //                 std::cerr << "SequencerLoop: Aborting due to fatal error on noteOn." << std::endl;
        //                 isSequencePlaying.store(false);
        //                 break;
        //             }




        //         } else {
        //             // Note Offs do not need ZC context
        //             if (onUiNoteOff) onUiNoteOff(event.noteName); // <-- Callback
        //             // this->api->noteOff(event.noteName);
        //             if (this->api && !m_isMuted.load(std::memory_order_relaxed)) {
        //                 this->api->noteOff(event.noteName);
        //             }
        //         }
        //     } 
            
        //     timelineIndex++;
            
        //     // CRITICAL: Immediately loop back to check for simultaneous notes (chords)
        //     continue; 
        // }
        // 3. Trigger Condition: Time for the next event?
        // if (elapsedSec >= event.startTimeSec) {
            
        //     // The sequencer thread ONLY runs if the mode is PC_ONLY or JAM.
        //     // So we ALWAYS execute this event if we hit this line!
            
        //     // if (event.isNoteOn) {
        //     //     std::optional<double> timeToNextNote = event.timeToNextEvent; 
        //     //     bool success = changeVoiceState(event.noteName, true, true, timeToNextNote);
        //     //     if (!success) {
        //     //         std::cerr << "SequencerLoop: Aborting due to fatal error on noteOn." << std::endl;
        //     //         isSequencePlaying.store(false);
        //     //         break;
        //     //     }
        //     // } else {
        //     //     changeVoiceState(event.noteName, true, false, std::nullopt);
        //     // }
        //     if (event.isNoteOn) {
        //         std::optional<double> timeToNextNote = event.timeToNextEvent; 
        //         auto mode = currentSequencerMode.load(std::memory_order_relaxed);
                
        //         // ==========================================================
        //         // FAST PATH: 0 Lag for standard modes (Skips training math)
        //         // ==========================================================
        //         if (mode == SequencerMode::COMPUTER_ONLY || mode == SequencerMode::COMPUTER_AND_USER_JAM) {
        //             if (!changeVoiceState(event.noteName, true, true, timeToNextNote)) {
        //                 isSequencePlaying.store(false); break;
        //             }
        //         } 
        //         // ==========================================================
        //         // TRAIN MODES: Fallback Logic
        //         // ==========================================================
        //         else {
        //             bool shouldPcPlay = true;
                    
        //             if (mode == SequencerMode::TRAIN_ALL) {
        //                 shouldPcPlay = !userNoteState[event.noteName]; // Play if user missed
        //             } 
        //             else if (mode == SequencerMode::TRAIN_LEFT) { 
        //                 // User trains LEFT hand. PC auto-plays RIGHT hand.
        //                 if (event.hand == NoteHand::LEFT) shouldPcPlay = !userNoteState[event.noteName]; 
        //                 else shouldPcPlay = true; 
        //             } 
        //             else if (mode == SequencerMode::TRAIN_RIGHT) { 
        //                 // User trains RIGHT hand. PC auto-plays LEFT hand.
        //                 if (event.hand == NoteHand::RIGHT) shouldPcPlay = !userNoteState[event.noteName]; 
        //                 else shouldPcPlay = true; 
        //             }

        //             if (shouldPcPlay) {
        //                 if (!changeVoiceState(event.noteName, true, true, timeToNextNote)) {
        //                     isSequencePlaying.store(false); break;
        //                 }
        //             }
        //         }
        //     } else {
        //         changeVoiceState(event.noteName, true, false, std::nullopt);
        //     }
            
        //     timelineIndex++;
        //     continue; 
        // }
        

        // 3. Trigger Condition: Time for the next event?
        if (elapsedSec >= event.startTimeSec) {
            
            auto mode = currentSequencerMode.load(std::memory_order_relaxed);
            
            // ==========================================================
            // FAST PATH: 0 Lag for standard modes
            // ==========================================================
            if (mode == SequencerMode::COMPUTER_ONLY || mode == SequencerMode::COMPUTER_AND_USER_JAM) {
                if (event.isNoteOn) {
                    // NO nullopt needed! It defaults automatically.
                    if (!changeVoiceState(event.noteName, true, true, event.timeToNextEvent)) {
                        isSequencePlaying.store(false); break;
                    }
                } else {
                    changeVoiceState(event.noteName, true, false, std::nullopt);
                }
            }
            // ==========================================================
            // TRAIN MODES: Strict Hand Separation (No Fallback!)
            // ==========================================================
            else {
                bool shouldPcPlay = true;
                
                // The PC always handles the pedals so the user doesn't have to worry about them!
                if (event.noteName == "sustain" || event.noteName == "soft" || event.noteName == "sostenuto") {
                    shouldPcPlay = true; 
                } 
                else if (mode == SequencerMode::TRAIN_ALL) {
                    shouldPcPlay = false; // PC plays absolutely nothing
                } 
                else if (mode == SequencerMode::TRAIN_LEFT) { 
                    // User trains Left, so the PC stays completely silent for the Left hand
                    if (event.hand == NoteHand::LEFT) shouldPcPlay = false; 
                } 
                else if (mode == SequencerMode::TRAIN_RIGHT) { 
                    // User trains Right, so the PC stays completely silent for the Right hand
                    if (event.hand == NoteHand::RIGHT) shouldPcPlay = false; 
                }

                // ONLY send commands if the PC is assigned to play this hand
                // ONLY send commands if the PC is assigned to play this hand
                if (shouldPcPlay) {
                    if (event.isNoteOn) {
                        if (!changeVoiceState(event.noteName, true, true, event.timeToNextEvent, event.hand.value_or(NoteHand::UNKNOWN))) {
                            isSequencePlaying.store(false); break;
                        }
                    } else {
                        changeVoiceState(event.noteName, true, false, std::nullopt, event.hand.value_or(NoteHand::UNKNOWN));
                    }
                }
            }
            
            timelineIndex++;
            continue; 
        }
        
        // 4. Smart Sleep: Calculate time until the next event
        
        // Calculate the required wait time as a duration object
        long long event_start_us_ll = (long long)(event.startTimeSec * 1000000.0);
        
        // The time we need to wait until the event is reached (as a duration object)
        std::chrono::microseconds event_start_duration{event_start_us_ll};

        // 4b. Perform the subtraction and assign the result
        std::chrono::microseconds required_wait_duration = event_start_duration - elapsed_us;
                
        // Get the count of microseconds in the required duration
        long long required_wait_us = required_wait_duration.count();
        
        if (required_wait_us > MAX_SLEEP_DURATION.count()) {
            // Wait time is very long (> 50ms). Clamp it to MAX_SLEEP_DURATION (50ms)
            std::this_thread::sleep_for(MAX_SLEEP_DURATION);
            
        } else if (required_wait_us > MIN_SLEEP_DURATION.count()) {
             // Wait time is between 1ms and 50ms. Sleep for the calculated amount.
             std::this_thread::sleep_for(required_wait_duration);
            
        } else if (required_wait_us > 0) {
            // Wait time is between 0 and 1ms. Enforce the minimum 1ms sleep.
            std::this_thread::sleep_for(MIN_SLEEP_DURATION); 
            
        } else {
            // std::this_thread::yield(); // <-- NEW: Yield to allow audio thread to catch up
            // If behind schedule (wait_us <= 0), do not sleep, loop immediately.
            const std::chrono::microseconds BEHIND_SCHEDULE_SLEEP(100); 
            std::this_thread::sleep_for(BEHIND_SCHEDULE_SLEEP);
        }
    }
    
    isSequencePlaying.store(false);
    std::cout << "Sequencer finished. Timeline processed: " << timeline.size() << " events." << std::endl;
}


// =========================================================================
// MIDI INPUT IMPLEMENTATION
// =========================================================================

// GameEngine.cpp
std::vector<std::string> GameEngine::getAvailableMidiPorts() {
    return MidiInputHandler::getAvailablePorts();
}


