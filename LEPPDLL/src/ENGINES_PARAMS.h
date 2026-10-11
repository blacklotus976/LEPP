#pragma once
#include <string>
#include <map> 
#include <vector> 
#include <cstddef> // For size_t



// ----------------------------------------------------------------------
// 1. HARDCODED ENGINE PARAMETERS (REQUIRES RECOMPILE/RESTART TO CHANGE)
//    These MUST be used for std::array sizing in all headers.
// ----------------------------------------------------------------------

// Audio Settings (Fixed for Array Sizing / Max Limits)
constexpr int MAX_POLYPHONY = 64;           // Used for all fixed-size arrays (e.g., std::array<Note, 64>)
constexpr int SAMPLE_RATE = 44100; //48000
constexpr bool ANTIJITTERSNOTE = false;
// Analysis (Fixed Array Sizing)
constexpr int MAX_HARMONICS = 64;
constexpr int ANALYSIS_POINTS = 2048;

// Dependent Calculation (Fixed)
constexpr size_t TUNING_ZC_SEARCH_SAMPLES = (size_t)(0.010f * SAMPLE_RATE); 


// ONE copy of every runtime parameter lives in the engine DLL (defined in
// EngineConfigDefines.cpp, set by LoadConfiguration() / lepp_load_configuration()).
// lepp.dll does NOT export them -- its only exports are the C API; code
// outside the DLL reads/sets configuration through that API. The legacy
// AudioEngineCore.dll exports them for LEPP_Demos, which builds with
// LEPP_IMPORT_CORE_DATA.
#if defined(_WIN32) && defined(LEPP_IMPORT_CORE_DATA)
  #define LEPP_CORE_DATA __declspec(dllimport)
#else
  #define LEPP_CORE_DATA
#endif

// ----------------------------------------------------------------------
// 2. RUNTIME CHANGEABLE PARAMETERS (LOADED FROM JSON / MUTABLE IN SESSION)
//    These are extern declarations; their definitions are in ConfigLoader.cpp.
// ----------------------------------------------------------------------

// Paths
// Add this line inside the "Paths" section (around line 30)
extern LEPP_CORE_DATA std::string INSTALLATION_ROOT;
extern LEPP_CORE_DATA std::string SAMPLES_PATH; 
extern LEPP_CORE_DATA std::string SCORE_FOLDER_PREFIX; 
extern LEPP_CORE_DATA std::string API_CONFIG_PATH;
extern LEPP_CORE_DATA std::string FOLDER_OPEN_PREFIX;
extern LEPP_CORE_DATA std::string MXL_PARSER_EXE_PATH;
extern LEPP_CORE_DATA std::string RECORDING_STORING_FOLDER;
extern LEPP_CORE_DATA std::string NOTES_RECORDING_STORING_FOLDER;


// Audio Settings (Dynamic - Requires Restart of Audio Stream)
// This is used for initializing PortAudio and is now runtime-configurable.
extern LEPP_CORE_DATA int DEFAULT_BUFFER_SIZE_FRAMES; 

// Tuning (ADSR and Logic - Can be changed mid-session)
extern LEPP_CORE_DATA float TUNING_ADSR_ATTACK_TIME_SEC;
extern LEPP_CORE_DATA float TUNING_ADSR_DECAY_TIME_SEC;
extern LEPP_CORE_DATA float TUNING_ADSR_SUSTAIN_LEVEL;
extern LEPP_CORE_DATA float TUNING_ADSR_RELEASE_TIME_SEC;
extern LEPP_CORE_DATA double TUNING_HOT_RETRIGGER_THRESHOLD_SEC; 
extern LEPP_CORE_DATA size_t TUNING_SMOOTHER_FADE_SAMPLES;

extern LEPP_CORE_DATA float F_MIN;
extern LEPP_CORE_DATA float F_MAX; 

// --- In ENGINES_PARAMS.h ---
extern LEPP_CORE_DATA float LOW_NOTE_GAIN_MAX;        // Max boost for deepest notes (~3.5dB)
extern LEPP_CORE_DATA float LOW_NOTE_FREQ_THRESHOLD; // Notes below this Hz get a boost



// ----------------------------------------------------------------------
// STATIC DEFINITIONS
// ----------------------------------------------------------------------

#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

#define AUDIO_DEBUG_LOGGING 0