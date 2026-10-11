// src/GameEngine.h
#pragma once


// ======== INCLUDE AUDIO APIS HERE ========
#include "IAudioAPI.h"
#include "PortAudioAPI.h" // We instantiate this specific implementation
// #include "PortAudioAPI_Legacy.h" // We instantiate this specific implementation
#include "AsioAPI.h"
#include "WasapiAPI.h"
// =========================================


#include <memory>
#include <map>
#include <string>
#include <thread>
#include <chrono>
#include <atomic>
#include <mutex>
#include <iostream>
#include "Config.h"
#include <functional>
#include "MidiFile.h"
#include "RtMidi.h"
using namespace smf;


// ======== INCLUDE MUSIC ENGINES HERE ========
#include "VoiceManager.h"
// #include "LEPPEW_Legacy.h"
// #include "SynthesizableNote.h"
#include "MaxiEngine.h"
#include "SoundFontEngine.h"
// #include "ExperimentalMathEngine.h"
#include "GuitarStringEngine.h"
#include "DrumEngine.h"
#include "IdentityForwardEngine.h"
// #include "EMA.h"
// =========================================


// ------- INCLUDE INPUT HANDLERS HERE ------
#include "IInputHandler.h"
#include "NativeKeyboardInputHandler.h"
#include "MidiInputHandlerLight.h"
#include "GuitarFretboardInputHandler.h"
#include "GuitarInputCaptureMode.h"
#include "WasapiInputCaptureMode.h"   // native WASAPI capture (no PortAudio)
// =========================================



#include "DJMode.h" // Include the DJModeHandler definition


// Game Modes
// enum class GameMode {
//     FREE_PLAY_CALLABLE,             // Mode 1: Mouse/API calls only
//     FREE_PLAY_EKEYBOARD_INPUT,      // Mode 2: Keyboard input only
//     FREE_PLAY_MIDI_INPUT,           // Mode 3: MIDI device input only
//     COMPUTER_ONLY,                  // Mode 4: PC plays score
//     COMPUTER_USER_SYNC_NOT_MIDI,    // Mode 5: PC & User play, PC yields to User
//     USER_PRACTISE_KEYBOARD_MOUSE    // Mode 6: Guided play, correct note required to advance
// };


enum class SequencerMode {
    FREE_PLAY,
    COMPUTER_ONLY,
    COMPUTER_AND_USER_JAM,
    TRAIN_ALL,   // User trains all, PC covers misses
    TRAIN_LEFT,  // User trains left, PC auto-plays right + covers left misses
    TRAIN_RIGHT,  // User trains right, PC auto-plays left + covers right misses
    DJ_MODE
};
// --- NEW ENUM FOR HANDS ---
enum class NoteHand { LEFT, RIGHT, BOTH, UNKNOWN };


struct VoiceHoldState {
    int pcCount = 0;
    int userCount = 0;
    bool isActive() const { return pcCount > 0 || userCount > 0; }
};

// Note Event Structure
struct NoteEvent {
    std::string noteName; 
    double startTimeSec;  
    double durationSec;   
    bool isNoteOn = true;
    // --- NEW FIELD FOR PRE-CALCULATED ZC CONTEXT ---
    std::optional<double> timeToNextEvent = std::nullopt; // Initialize to nullopt
    std::optional<NoteHand> hand = NoteHand::UNKNOWN; // For future hand-specific features
};

// Structure for User Input Feedback (for QML animation and game state)
struct UserInputFeedback {
    std::string noteName;
    bool isPressed; // For animation
    bool isCorrectTargetNote = false;
    bool isWrongNote = false;
    bool didNoteAdvance = false;
};

// // New Public Functions for Score Management and Game State
// void loadScore(const std::vector<NoteEvent>& score);
// void startGame(GameMode mode);
// void pauseGame();
// void resumeGame();

// // Mode 1, 5, 6: New NoteOn/Off interface for mouse/API calls (returns feedback)
// UserInputFeedback noteOn(const std::string& noteName);
// UserInputFeedback noteOff(const std::string& noteName);

// // Internal helper for all input modes
// UserInputFeedback processUserNote(const std::string& noteName, bool isDown);


class GameEngine  {
    
public:
    static GameEngine& instance();
    ~GameEngine();
    // ---> NEW: Pure C++ Callbacks <---
    std::function<void(std::string, std::optional<NoteHand>)> onUiNoteOn;
    std::function<void(std::string)> onUiNoteOff;
    // Lifecycle
    // bool init(const std::string& api_name, const std::string& samples_folder, const std::map<std::string, std::string>& keyboard_map, int device_id = -1, int buffer_size = -1);
    // Lifecycle
    // Lifecycle
    // bool init(const std::string& api_name, 
    //           const std::string& samples_folder, 
    //           const std::map<std::string, std::string>& keyboard_map, 
    //           const std::map<std::string, std::string>& user_api_overrides = {}); // <-- The runtime dictionary
    bool init(const std::string& api_name, 
          const std::string& music_engine_name, // NEW PARAMETER
          const std::string& input_mode_name,
          const std::string& samples_folder, 
          const std::map<std::string, std::string>& user_api_overrides = {},
          const std::map<std::string, std::string>& user_music_overrides = {},
          const std::map<std::string, std::string>& user_input_overrides = {}, 
          const std::string& apiconfig_location = ""); // NEW PARAMETER
    void shutdown();

    IMusicEngine* getActiveEngine() const { return m_activeEngine; }


    bool changeInputMode(const std::string& name,
                     const std::map<std::string, std::string>& params);


    std::string getInputHandlerInfoJson() const;
    
    // Tier 1 Audio Control (Pass-through)
    void playNote(const std::string& note_name, std::optional<double> timeToNextNote = std::nullopt);
    void stopNote(const std::string& note_name);
    void setPlaybackState(bool is_playing);

    // Game Control
    // void loadScore(const std::vector<NoteEvent>& score);
    void startGame(); //GameMode mode);
    // Mode Routers
    void setSequencerMode(SequencerMode mode);

    // Unified Note State Router
    // Unified Note State Router
    bool changeVoiceState(const std::string& noteName, bool isPC, bool isDown, std::optional<double> timeToNextNote, std::optional<NoteHand> hand = std::nullopt);

    void pauseGame();
    void resumeGame();
    void stopGame();
    void removeHandSplitting();
    // State Checkers
    bool isGamePlaying() const { return isSequencePlaying.load(std::memory_order_relaxed); }
    bool isGamePaused() const { return isPaused.load(std::memory_order_relaxed); }


    // --- NEW: Time and Score Exposure for Visualizers ---
    const std::vector<NoteEvent>& getScore() const { return currentScore; }
    
    double getPlayheadTime() const {
        // If the game is stopped OR paused, return the frozen time!
        if (!isSequencePlaying.load(std::memory_order_relaxed) || isPaused.load(std::memory_order_relaxed)) {
            return m_pauseTimeSec.load(std::memory_order_relaxed);
        }
        auto now = std::chrono::high_resolution_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - startTime);
        return (elapsed.count() / 1000000.0);
    }


    // Mode 1, 5, 6: New NoteOn/Off interface for mouse/API calls
    UserInputFeedback noteOn(const std::string& noteName);
    UserInputFeedback noteOff(const std::string& noteName);
    // --- 1. Mute & RAM Management ---
    void setDeepMute(bool mute);
    bool isMuted() const { return m_isMuted.load(); }



    void loadScore(const std::vector<NoteEvent>& score);
    double loadScoreFromFile(const std::string& filepath); // <--- ADD THIS LINE
    // --- NEW: Two-Step Parsing Pipeline ---
    
    
    std::string midiToNoteName(int midiNote) {
        const char* pitches[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        int octave = (midiNote / 12) - 1;
        return "note_" + std::string(pitches[midiNote % 12]) + std::to_string(octave);
    }

    std::string peekScoreTracks(const std::string& filepath);
    double loadScoreFromTracks(const std::string& filepath, const std::vector<int>& selectedTrackIds);
    void transposeScore(int semitones);

    void applyTempo(double oldSpeedMultiplier, double newSpeedMultiplier);

    // --- RECORDING ---
    void startRecording();
    void stopRecording();
    bool isRecording() const { return m_isRecording.load(); }
    void writeBufferToWav(const float* buffer, size_t frameCount); // MUST be called from your Audio Callback!
    static std::vector<std::string> getAvailableMidiPorts();

        // DJ Mode control
    void enableDJMode();     // called when switching to DJ mode (sets up handler)
    void disableDJMode();    // called when leaving DJ mode
    void djStartPlayback();  // start capture processing (play)
    void djStopPlayback();   // pause capture processing (pause)
    bool isDJModeActive() const { return m_djHandler && m_djHandler->isProcessing(); }
    DJModeHandler* getDJHandler() { return m_djHandler.get(); }


    // --- IVisualizable UI control (new) ---
    void showEngineUI() { if (m_activeEngine) m_activeEngine->showUI(); }
    void hideEngineUI() { if (m_activeEngine) m_activeEngine->hideUI(); }
    void toggleEngineUI() { if (m_activeEngine) m_activeEngine->toggleUI(); }
    bool isEngineUIVisible() const { return m_activeEngine ? m_activeEngine->isUIVisible() : false; }


private:
    GameEngine() = default;
    GameEngine(const GameEngine&) = delete;
    GameEngine& operator=(const GameEngine&) = delete;
    



    IMusicEngine* m_activeEngine = nullptr;   // raw pointer, not owning
    std::unique_ptr<DJModeHandler> m_djHandler;

    std::unique_ptr<IInputHandler> inputHandler;
    
    // Core Members
    std::unique_ptr<IAudioAPI> api; 
    // SampleDataMap loadedSamples; 
    // Null handler that does nothing – used when no physical input is active.
    class NullInputHandler : public IInputHandler {
    public:
        bool init(const std::map<std::string, std::string>&) override { return true; }
        void start() override {}
        void stop() override {}
        void setNoteOnCallback(std::function<void(int, bool, int)>) override {}
        void setBlocked(bool) override {}
        void shutdown() override {}
        std::any passInfo() const override { return {}; }
    };

// #if USE_SYNTHESIS_ENGINE == 3
//     // REQUIRED FOR USE_SYNTHESIS_ENGINE == 3 to hold raw data referenced by NoteInstanceConfig
//     RawWavDataMap rawWavData; // <<< THIS LINE IS THE FIX
// #endif

    // Sequencer Members

    // std::atomic<GameMode> currentMode{GameMode::FREE_PLAY_CALLABLE}; 
    // Decoupled States
    std::atomic<SequencerMode> currentSequencerMode{SequencerMode::FREE_PLAY};
    
    // Thread-Safe Voice Router
    std::map<std::string, VoiceHoldState> activeVoiceStates;
    std::mutex voiceStateMutex;
    std::atomic<bool> isSequencePlaying{false};
    std::atomic<bool> isPaused{false};
    std::thread sequencerThread;
    std::chrono::high_resolution_clock::time_point startTime;
    std::vector<NoteEvent> currentScore;
    size_t currentSequenceIndex = 0;
    
    // State maps for synchronization
    std::map<std::string, bool> userNoteState; // Tracks user's currently pressed notes
    std::map<std::string, bool> targetNoteState; // Tracks the note the PC is waiting for
    
    // Thread Management
    std::atomic<double> m_pauseTimeSec{0.0};
    
    // Internal Core Logic
    UserInputFeedback processUserNote(const std::string& noteName, bool isDown);
    void sequencerLoop(); 
    bool safeApiNoteOn(const std::string& noteName, std::optional<double> timeToNextNote) ;

    // bool loadSamplesFromFolder(const std::string& folder_path);
    void buildTimeline(std::vector<NoteEvent>& timeline);
    void preCalculateContext(std::vector<NoteEvent>& timeline);

    // State storage for Deep Unmute
    std::string m_api_name;
    std::string m_music_engine_name;
    std::string m_samples_folder;
    std::string m_apiconfig_location;
    std::map<std::string, std::string> m_final_api_params;
    std::map<std::string, std::string> m_final_music_params;
    std::vector<std::string> m_ghostNotes;
    std::atomic<bool> m_isUnmuting{false};
    std::map<std::string, std::string> m_api_overrides;
    std::map<std::string, std::string> m_music_overrides;
    std::atomic<bool> m_isMuted{false};

    std::atomic<bool> m_isRecording{false};
    drwav m_wavWriter;
    std::mutex m_recordMutex;
    std::string m_currentRecordingPath;
    std::chrono::high_resolution_clock::time_point m_recordingStartTime;


    void applyHandSplitting();
    

    std::mutex m_noteRecordMutex;
    std::map<std::string, double> m_activeRecordedNotes;
    std::vector<NoteEvent> m_recordedScore;
    std::string m_currentTextRecordingPath; // <--- ADD THIS

    // Internal Core Logic
    void logNoteRecording(const std::string& noteName, bool isDown); // <--- ADD THIS
    void flushTextRecording(); // <--- ADD THIS
    
    

};




