// lepp_plugin.h
// The component-DLL ABI: how ANY dll hands LEPP new swappable components
// (music engines, audio APIs, input handlers, sound effects, translation
// layers) at runtime -- no rebuild of LEPP, no registration code in LEPP.
//
// Discovery is plain C (so a host can list a DLL's components without
// knowing anything else about it). Creation returns the component as its
// LEPP interface pointer (IMusicEngine*, IAudioAPI*, IInputHandler*,
// ISoundEffect*, ITranslationLayer*, IGame*, IGraphicsInfo*) -- that is the contract every built-in
// component already implements, which is what keeps each engine free to
// define its own signatures/payloads behind it. Build plugins with the same
// compiler family (MSVC x64) and link AudioEngineCore.lib; the host takes
// ownership (every LEPP interface has a virtual destructor, so `delete`
// runs inside the plugin's own code and heap).
//
// lepp.dll itself exports this ABI for all of LEPP's built-in
// components, so the main DLL is loadable exactly like a third-party one.
#pragma once
#include <stddef.h>

#define LEPP_PLUGIN_ABI_VERSION 1

enum LeppComponentKind {
    LEPP_KIND_MUSIC_ENGINE      = 1,
    LEPP_KIND_AUDIO_API         = 2,
    LEPP_KIND_INPUT_HANDLER     = 3,
    LEPP_KIND_SOUND_EFFECT      = 4,
    LEPP_KIND_TRANSLATION_LAYER = 5,
    LEPP_KIND_GAME              = 6,   // IGame: a screen + rules that plays through the pipeline
    LEPP_KIND_GRAPHICS_INFO     = 7    // IGraphicsInfo: turns tapped notes/audio into a visual cache
};

#if defined(_WIN32)
  #define LEPP_PLUGIN_EXPORT __declspec(dllexport)
#else
  #define LEPP_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

// The five functions a component DLL exports (C linkage, exact names):
//   int         lepp_plugin_abi_version(void);          -> LEPP_PLUGIN_ABI_VERSION
//   size_t      lepp_plugin_component_count(void);
//   int         lepp_plugin_component_kind(size_t i);   -> a LeppComponentKind
//   const char* lepp_plugin_component_name(size_t i);   -> stable, unique per kind
//   void*       lepp_plugin_create(size_t i);           -> new component as its LEPP
//                                                          interface pointer, or NULL
typedef int         (*lepp_plugin_abi_version_fn)(void);
typedef size_t      (*lepp_plugin_component_count_fn)(void);
typedef int         (*lepp_plugin_component_kind_fn)(size_t);
typedef const char* (*lepp_plugin_component_name_fn)(size_t);
typedef void*       (*lepp_plugin_create_fn)(size_t);

#ifdef __cplusplus
// ── C++ helper for plugin authors ──────────────────────────────────────────
//   #include "lepp_plugin.h"
//   #include "IMusicEngine.h"
//   class MySynth : public IMusicEngine { ... };
//   LEPP_PLUGIN_EXPORTS(
//       LEPP_MUSIC_ENGINE("My Synth", MySynth),
//       LEPP_SOUND_EFFECT("My Delay", MyDelay))
// The static_cast to the interface matters (multiple inheritance): the host
// casts the void* straight back to that interface.
namespace lepp_plugin_detail {
struct Entry { int kind; const char* name; void* (*create)(); };
}
#define LEPP_MUSIC_ENGINE(name, T)      lepp_plugin_detail::Entry{LEPP_KIND_MUSIC_ENGINE,      name, []() -> void* { return static_cast<IMusicEngine*>(new T()); }}
#define LEPP_AUDIO_API(name, T)         lepp_plugin_detail::Entry{LEPP_KIND_AUDIO_API,         name, []() -> void* { return static_cast<IAudioAPI*>(new T()); }}
#define LEPP_INPUT_HANDLER(name, T)     lepp_plugin_detail::Entry{LEPP_KIND_INPUT_HANDLER,     name, []() -> void* { return static_cast<IInputHandler*>(new T()); }}
#define LEPP_SOUND_EFFECT(name, T)      lepp_plugin_detail::Entry{LEPP_KIND_SOUND_EFFECT,      name, []() -> void* { return static_cast<ISoundEffect*>(new T()); }}
#define LEPP_TRANSLATION_LAYER(name, T) lepp_plugin_detail::Entry{LEPP_KIND_TRANSLATION_LAYER, name, []() -> void* { return static_cast<ITranslationLayer*>(new T()); }}
#define LEPP_GAME(name, T)              lepp_plugin_detail::Entry{LEPP_KIND_GAME,              name, []() -> void* { return static_cast<IGame*>(new T()); }}
#define LEPP_GRAPHICS_INFO(name, T)     lepp_plugin_detail::Entry{LEPP_KIND_GRAPHICS_INFO,     name, []() -> void* { return static_cast<IGraphicsInfo*>(new T()); }}
#define LEPP_PLUGIN_EXPORTS(...)                                                              \
    static const lepp_plugin_detail::Entry lepp_plugin_entries_[] = { __VA_ARGS__ };          \
    extern "C" LEPP_PLUGIN_EXPORT int lepp_plugin_abi_version(void) { return LEPP_PLUGIN_ABI_VERSION; } \
    extern "C" LEPP_PLUGIN_EXPORT size_t lepp_plugin_component_count(void) {                  \
        return sizeof(lepp_plugin_entries_) / sizeof(lepp_plugin_entries_[0]); }              \
    extern "C" LEPP_PLUGIN_EXPORT int lepp_plugin_component_kind(size_t i) {                  \
        return i < lepp_plugin_component_count() ? lepp_plugin_entries_[i].kind : 0; }        \
    extern "C" LEPP_PLUGIN_EXPORT const char* lepp_plugin_component_name(size_t i) {          \
        return i < lepp_plugin_component_count() ? lepp_plugin_entries_[i].name : ""; }       \
    extern "C" LEPP_PLUGIN_EXPORT void* lepp_plugin_create(size_t i) {                        \
        return i < lepp_plugin_component_count() ? lepp_plugin_entries_[i].create() : nullptr; }
#endif
