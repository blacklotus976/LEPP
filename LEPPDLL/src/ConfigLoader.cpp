#include "ConfigLoader.h"
#include "ENGINES_PARAMS.h" // <<< Required to access all constants and externs
#include <fstream>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <limits>
#include <nlohmann/json.hpp> 
using json = nlohmann::json;

std::string ResolvePath(const std::string& inputPath) {
    if (inputPath.empty()) return INSTALLATION_ROOT;
    
    // Check if it's already an absolute path (Starts with "C:\" or "/")
    if (inputPath.find(":") != std::string::npos || inputPath.front() == '/' || inputPath.front() == '\\') {
        return inputPath;
    }
    
    // Otherwise, append it to the root
    return INSTALLATION_ROOT + inputPath;
}


/**
 * @brief Utility to safely read a new value from the user.
 * (KEPT FOR getNewValueFromUser)
 */
template <typename T>
bool getNewValueFromUser(const std::string& prompt, T& value) {
    std::cout << prompt;
    T newValue;
    if (!(std::cin >> newValue)) {
        std::cout << "Invalid input. Keeping the original value." << std::endl;
        std::cin.clear();
        std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        return false;
    }
    std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    value = newValue;
    return true;
}


bool LoadConfiguration(const std::string& configFilePath) {
    // ... (File opening and error handling remains the same) ...

    std::ifstream file(configFilePath);
    if (!file.is_open()) {
        std::cerr << "Warning: Could not open config file at: " << configFilePath 
                  << ". Using internal default settings." << std::endl;
        return false; 
    }
    
    bool loadSuccessful = false;

    try {
        json j;
        file >> j;
        
        // --- Paths ---
        // --- Paths ---
        if (j.contains("paths")) {
            // LOAD THE ROOT FIRST
            INSTALLATION_ROOT = j["paths"].value("installation_root", INSTALLATION_ROOT);
            // A relative root ("." = the folder config.json is in) makes the
            // project portable: clone it anywhere, on any PC, and it finds its files.
            {
                const bool absolute = INSTALLATION_ROOT.find(':') != std::string::npos ||
                                      (!INSTALLATION_ROOT.empty() && (INSTALLATION_ROOT[0] == '/' || INSTALLATION_ROOT[0] == '\\'));
                if (!absolute) {
                    std::string dir = configFilePath;
                    const size_t cut = dir.find_last_of("/\\");
                    dir = cut == std::string::npos ? std::string(".") : dir.substr(0, cut);
                    // The build copies config.json next to the exe (build\Release\...), where the
                    // sound files are not: walk up to the folder that really holds LEPPDLL\.
                    if (INSTALLATION_ROOT.empty() || INSTALLATION_ROOT == ".") {
                        std::error_code ec;
                        std::filesystem::path p = std::filesystem::absolute(dir, ec);
                        for (int up = 0; up < 5 && !ec; ++up, p = p.parent_path()) {
                            if (std::filesystem::exists(p / "LEPPDLL" / "src" / "apiconfig.json", ec)) { dir = p.string(); break; }
                            if (p == p.parent_path()) break;
                        }
                    }
                    INSTALLATION_ROOT = (INSTALLATION_ROOT.empty() || INSTALLATION_ROOT == ".") ? dir : dir + "\\" + INSTALLATION_ROOT;
                }
                if (!INSTALLATION_ROOT.empty() && INSTALLATION_ROOT.back() != '\\' && INSTALLATION_ROOT.back() != '/') INSTALLATION_ROOT += "\\";
            }

            // RESOLVE ALL OTHERS AUTOMATICALLY
            SAMPLES_PATH = ResolvePath(j["paths"].value("samples_path", "real_samples_wav"));
            SCORE_FOLDER_PREFIX = ResolvePath(j["paths"].value("score_folder_prefix", "AUDIO_ENGINE_CPP\\LEPPDLL\\src\\"));
            API_CONFIG_PATH = ResolvePath(j["paths"].value("apiconfig_location", "AUDIO_ENGINE_CPP\\LEPPDLL\\src\\apiconfig.json"));
            FOLDER_OPEN_PREFIX = ResolvePath(j["paths"].value("folder_open_prefix", ""));
            MXL_PARSER_EXE_PATH = ResolvePath(j["paths"].value("mxl_parser_exe_path", "AUDIO_ENGINE_CPP\\LEPPDLL\\src\\python_mxl_parser\\mxl_parser.exe"));
            RECORDING_STORING_FOLDER = ResolvePath(j["paths"].value("recording_storing_folder", "AUDIO_ENGINE_CPP\\recordings\\"));
            NOTES_RECORDING_STORING_FOLDER = ResolvePath(j["paths"].value("notes_recording_storing_folder", "AUDIO_ENGINE_CPP\\notes_recordings\\"));
        }

        // --- Audio Settings ---
        if (j.contains("audio_settings")) {
            // SAMPLE_RATE is now CONSTEXPR; do not load from JSON.
            DEFAULT_BUFFER_SIZE_FRAMES = j["audio_settings"].value("default_buffer_size_frames", DEFAULT_BUFFER_SIZE_FRAMES);
        }

        // --- Tuning ---
        if (j.contains("note_tuning")) {
            TUNING_ADSR_ATTACK_TIME_SEC = j["note_tuning"].value("adsr_attack_time_sec", TUNING_ADSR_ATTACK_TIME_SEC);
            TUNING_ADSR_DECAY_TIME_SEC = j["note_tuning"].value("adsr_decay_time_sec", TUNING_ADSR_DECAY_TIME_SEC);
            TUNING_ADSR_SUSTAIN_LEVEL = j["note_tuning"].value("adsr_sustain_level", TUNING_ADSR_SUSTAIN_LEVEL);
            TUNING_ADSR_RELEASE_TIME_SEC = j["note_tuning"].value("adsr_release_time_sec", TUNING_ADSR_RELEASE_TIME_SEC);
            TUNING_HOT_RETRIGGER_THRESHOLD_SEC = j["note_tuning"].value("hot_retrigger_threshold_sec", TUNING_HOT_RETRIGGER_THRESHOLD_SEC);
            TUNING_SMOOTHER_FADE_SAMPLES = j["note_tuning"].value("smoother_fade_samples", TUNING_SMOOTHER_FADE_SAMPLES); 
            F_MIN = j["note_tuning"].value("f_min", F_MIN);
            F_MAX = j["note_tuning"].value("f_max", F_MAX);
        }
        
        // --- Analysis ---
        // MAX_HARMONICS, ANALYSIS_POINTS are CONSTEXPR; do not load from JSON.
        

        loadSuccessful = true;

    } catch (const json::exception& e) {
        std::cerr << "JSON Parsing Error. Using default settings. Error: " << e.what() << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "Configuration Loading Error. Using default settings. Error: " << e.what() << std::endl;
    }

    
    if (loadSuccessful) {
        std::cout << "Configuration successfully loaded from JSON." << std::endl;
    }
    return loadSuccessful;
}

// NOTE: InteractiveConfigurationTool will be MODIFIED in main_test.cpp
// to show all values, but only allow editing of dynamic ones.
// We will replace this function's contents in the next step.
std::string LeppRecordingFolder() { return RECORDING_STORING_FOLDER; }
