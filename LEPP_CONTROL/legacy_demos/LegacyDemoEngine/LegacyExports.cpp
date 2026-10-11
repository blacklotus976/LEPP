// LegacyExports.cpp
// The original GameEngine-based C exports (InitializeEngine, NoteOn, ...),
// split out of AudioEngineCore.cpp: they belong ONLY to the legacy
// AudioEngineCore.dll that LEPP_Demos uses. The product DLL (lepp.dll)
// does not contain GameEngine -- its API is lepp_sdk.h.
#include "AudioEngineCore.h"
#include "GameEngine.h"
#include <nlohmann/json.hpp>
#include <map>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>

using json = nlohmann::json;

static std::string last_peek_result;
static std::string last_pass_info;

// Helper to convert a JSON string back into a std::map<std::string, std::string>
std::map<std::string, std::string> parseMap(const char* json_str) {
    std::map<std::string, std::string> result;
    if (!json_str || std::string(json_str).empty()) return result;

    try {
        json j = json::parse(json_str);
        for (auto& el : j.items()) {
            result[el.key()] = el.value().is_string() ? el.value().get<std::string>() : el.value().dump();
        }
    } catch (...) { /* Ignore parse errors */ }

    return result;
}

extern "C" {

DLL_EXPORT bool InitializeEngine(
    const char* api_name,
    const char* music_engine,
    const char* input_mode_name,
    const char* samples_folder,
    const char* json_api_overrides,
    const char* json_music_overrides,
    const char* json_input_overrides,
    const char* apiconfig_location)
{
    std::string api_str    = api_name ? api_name : "";
    std::string music_str  = music_engine ? music_engine : "";
    std::string input_str  = input_mode_name ? input_mode_name : "";
    std::string folder_str = samples_folder ? samples_folder : "";
    std::string apiconf_str = apiconfig_location ? apiconfig_location : "";

    auto apiOverrides   = parseMap(json_api_overrides);
    auto musicOverrides = parseMap(json_music_overrides);
    auto inputOverrides = parseMap(json_input_overrides);

    return GameEngine::instance().init(
        api_str, music_str, input_str, folder_str,
        apiOverrides, musicOverrides, inputOverrides, apiconf_str);
}

DLL_EXPORT void ShutdownEngine() { GameEngine::instance().shutdown(); }

DLL_EXPORT void NoteOn(const char* note_name) {
    if (note_name) GameEngine::instance().noteOn(note_name);
}
DLL_EXPORT void NoteOff(const char* note_name) {
    if (note_name) GameEngine::instance().noteOff(note_name);
}
DLL_EXPORT void SetPlaybackState(bool is_playing) {
    GameEngine::instance().setPlaybackState(is_playing);
}

// --- Input mode switching ---
DLL_EXPORT bool ChangeInputMode(const char* modeName, const char* paramsJson) {
    if (!modeName) return false;
    auto params = parseMap(paramsJson);
    return GameEngine::instance().changeInputMode(modeName, params);
}

DLL_EXPORT const char* PassInfo() {
    last_pass_info = GameEngine::instance().getInputHandlerInfoJson();
    return last_pass_info.c_str();
}

// --- Score loading ---
DLL_EXPORT double LoadScoreFromFile(const char* filepath) {
    if (!filepath) return -1.0;
    return GameEngine::instance().loadScoreFromFile(filepath);
}

DLL_EXPORT const char* PeekScoreTracks(const char* filepath) {
    if (!filepath) return "[]";
    last_peek_result = GameEngine::instance().peekScoreTracks(filepath);
    return last_peek_result.c_str();
}

DLL_EXPORT double LoadScoreFromTracks(const char* filepath, const char* selected_tracks_json) {
    if (!filepath || !selected_tracks_json) return -1.0;
    std::vector<int> trackIds;
    try {
        json j = json::parse(selected_tracks_json);
        for (int id : j) trackIds.push_back(id);
    } catch (...) { return -1.0; }
    return GameEngine::instance().loadScoreFromTracks(filepath, trackIds);
}

DLL_EXPORT void TransposeScore(int semitones) {
    GameEngine::instance().transposeScore(semitones);
}

// --- Sequencer & game mode ---
DLL_EXPORT void SetSequencerMode(int seq_mode) {
    GameEngine::instance().setSequencerMode(static_cast<SequencerMode>(seq_mode));
}
DLL_EXPORT void StartGame()  { GameEngine::instance().startGame(); }
DLL_EXPORT void PauseGame()  { GameEngine::instance().pauseGame(); }
DLL_EXPORT void ResumeGame() { GameEngine::instance().resumeGame(); }
DLL_EXPORT void StopGame()   { GameEngine::instance().stopGame(); }
DLL_EXPORT bool IsGamePlaying() { return GameEngine::instance().isGamePlaying(); }
DLL_EXPORT bool IsGamePaused()  { return GameEngine::instance().isGamePaused(); }

// --- Mute ---
DLL_EXPORT void SetDeepMute(bool mute) {
    GameEngine::instance().setDeepMute(mute);
}

// (If you later add IsMuted to the header, uncomment the next line)
DLL_EXPORT bool IsMuted() { return GameEngine::instance().isMuted(); }



DLL_EXPORT void ReopenEngineUI() {
    GameEngine::instance().toggleEngineUI();  // if visible, hides; if hidden, shows
}

} // extern "C"
