#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
    #define DLL_EXPORT __declspec(dllexport)
#else
    #define DLL_EXPORT
#endif

extern "C" {
    // 1. LIFECYCLE
    DLL_EXPORT bool InitializeEngine(
        const char* api_name,
        const char* music_engine,
        const char* input_mode_name,
        const char* samples_folder,
        const char* json_api_overrides,
        const char* json_music_overrides,
        const char* json_input_overrides,  
        const char* apiconfig_location
    );

    DLL_EXPORT void ShutdownEngine();

    // 2. AUDIO CONTROL
    DLL_EXPORT void NoteOn(const char* note_name);
    DLL_EXPORT void NoteOff(const char* note_name);
    DLL_EXPORT void SetPlaybackState(bool is_playing);

    // 3. INPUT MODE SWITCHING (replaces old keyboard start/stop and SetInputMode)
    DLL_EXPORT bool ChangeInputMode(const char* modeName, const char* paramsJson);
    DLL_EXPORT const char* PassInfo();                // returns handler info JSON

    // 4. GAME MODES & SEQUENCER
    DLL_EXPORT double LoadScoreFromFile(const char* filepath);
    DLL_EXPORT const char* PeekScoreTracks(const char* filepath);
    DLL_EXPORT double LoadScoreFromTracks(const char* filepath, const char* selected_tracks_json);
    DLL_EXPORT void TransposeScore(int semitones);


    DLL_EXPORT void SetSequencerMode(int seq_mode);
    DLL_EXPORT void StartGame();
    DLL_EXPORT void PauseGame();
    DLL_EXPORT void ResumeGame();

    // --- NEW: Playback Control & State ---
    DLL_EXPORT void StopGame();
    DLL_EXPORT bool IsGamePlaying();
    DLL_EXPORT bool IsGamePaused();

    // --- NEW: Mute & RAM Management ---
    DLL_EXPORT void SetDeepMute(bool mute);
    DLL_EXPORT bool IsMuted();


    // --- UI control (IVisualizable) ---
    DLL_EXPORT void ReopenEngineUI();   // toggles or shows the engine's configuration screen


}
