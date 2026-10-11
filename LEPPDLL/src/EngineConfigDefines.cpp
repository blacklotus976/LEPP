#include "ENGINES_PARAMS.h"
#include <string>
#include <map> 


// ----------------------------------------------------------------------
// ODR DEFINITIONS with SAFE DEFAULTS (These values are used if JSON fails)
// ----------------------------------------------------------------------

// Paths

// --- 1. SET YOUR GLOBAL ROOT HERE ---
std::string INSTALLATION_ROOT = "C:\\Users\\james\\PycharmProjects\\LEPP\\";

// --- 2. SET ALL OTHERS RELATIVE TO THE ROOT ---
std::string SAMPLES_PATH = INSTALLATION_ROOT + "real_samples_wav";
std::string SCORE_FOLDER_PREFIX = INSTALLATION_ROOT + "AUDIO_ENGINE_CPP\\LEPPDLL\\src\\"; 
std::string API_CONFIG_PATH = INSTALLATION_ROOT + "AUDIO_ENGINE_CPP\\LEPPDLL\\src\\apiconfig.json";
std::string FOLDER_OPEN_PREFIX = INSTALLATION_ROOT;
std::string MXL_PARSER_EXE_PATH = INSTALLATION_ROOT + "AUDIO_ENGINE_CPP\\LEPPDLL\\src\\python_mxl_parser\\mxl_parser.exe";
std::string RECORDING_STORING_FOLDER = INSTALLATION_ROOT + "AUDIO_ENGINE_CPP\\recordings\\";
std::string NOTES_RECORDING_STORING_FOLDER = INSTALLATION_ROOT + "AUDIO_ENGINE_CPP\\notes_recordings\\";// Audio Settings (These are NOW EXTERN in ENGINES_PARAMS.h)
// Note: SAMPLE_RATE, MAX_POLYPHONY, MAX_HARMONICS, ANALYSIS_POINTS are now CONSTEXPR.
int DEFAULT_BUFFER_SIZE_FRAMES = 2048; // EXTERN

// Tuning (All are EXTERN)
float TUNING_ADSR_ATTACK_TIME_SEC = 0.010f;
float TUNING_ADSR_DECAY_TIME_SEC = 0.010f;
float TUNING_ADSR_SUSTAIN_LEVEL = 1.0f;
float TUNING_ADSR_RELEASE_TIME_SEC = 0.200f;
double TUNING_HOT_RETRIGGER_THRESHOLD_SEC = 0.300; 
size_t TUNING_SMOOTHER_FADE_SAMPLES = 256;



float F_MIN = 50.0f;
float F_MAX = 1000.0f; 
// --- In ENGINES_PARAMS.h ---
float LOW_NOTE_GAIN_MAX = 1.5f;        // Max boost for deepest notes (~3.5dB)
float LOW_NOTE_FREQ_THRESHOLD = 150.0f; // Notes below this Hz get a boost
// ----------------------------------------------------------------------

