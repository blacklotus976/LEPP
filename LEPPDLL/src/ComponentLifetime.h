// ComponentLifetime.h
// One lock that makes component swaps safe against component SCREENS. It is a
// UI-side lock only: the audio thread never touches it.
//
// Every IVisualizable screen (ImGuiPanel) draws on its own thread, and a
// screen may read other components each frame -- e.g. the MIDI Editor asks
// the active engine for its channel names/presets. A swap on another thread
// used to destroy that engine while a frame was using it (use-after-free).
//
//  - Screens: every ImGuiPanel frame is bracketed by
//    lepp_screen_frame_try_begin() / lepp_screen_frame_end() -- never
//    blocking: while a swap is in progress the frame is simply skipped.
//  - Swaps: lepp::Runtime holds LeppScreensPaused from "detach old" through
//    "destroy old" to "repoint games", so no frame sees a half-swapped state.
//
// The frame functions are plain C exports of the engine DLL, so screens
// compiled into component DLLs (plugins) use the SAME lock.
#pragma once
#include <mutex>

#if defined(_WIN32)
  #if defined(LEPP_BUILDING_CORE)
    #define LEPP_LIFETIME_API __declspec(dllexport)
  #else
    #define LEPP_LIFETIME_API __declspec(dllimport)
  #endif
#else
  #define LEPP_LIFETIME_API
#endif

extern "C" {
// 1 = the frame may run (call lepp_screen_frame_end() after it), 0 = skip it.
LEPP_LIFETIME_API int  lepp_screen_frame_try_begin(void);
LEPP_LIFETIME_API void lepp_screen_frame_end(void);
}

// Engine-internal (not exported). Recursive: a swap may call another swap
// (setGame -> setMusicEngine).
std::recursive_mutex& leppComponentLifetimeMutex();

// RAII: "pause every component screen while I change what they point at".
struct LeppScreensPaused {
    std::unique_lock<std::recursive_mutex> lock{leppComponentLifetimeMutex()};
};
