#pragma once
#include <string>
#include <map>
#include <vector>
#include "ENGINES_PARAMS.h" // To get the extern declarations

/**
 * @brief Loads the configuration from JSON and initializes the extern variables in ENGINES_PARAMS.h.
 * @param configFilePath The path to the JSON configuration file.
 * @return True if configuration was loaded successfully, false otherwise.
 */
bool LoadConfiguration(const std::string& configFilePath);

/**
 * @brief Allows interactive modification of tuning parameters.
 * @return True if user chose to proceed with the modified settings, false to exit.
 */
bool InteractiveConfigurationTool();
/**
 * @brief Where recordings (WAV + note-event TXT) are written. A function, not
 * the RECORDING_STORING_FOLDER global itself, so hosts that delay-load the
 * engine DLL (LEPP Control) never import a data symbol from it.
 */
std::string LeppRecordingFolder();
