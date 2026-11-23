// lepp_sdk.h
// Step 7 of the DAW/SDK reorg: the plain-C ABI over lepp::Runtime. This is
// the ONLY header an external SDK consumer needs -- it has no struct
// definitions beyond the opaque LeppRuntime handle, and every function
// param/return is a C primitive (int/size_t/const char*/const void*), so it
// links against any language/compiler, not just this codebase's own C++.
//
// Two callers, two paths (see IMusicEngine.h/ITranslationLayer.h/
// IInputHandler.h's own comments on this):
//   - Internal callers (this binary's own inputs/layers/games) use
//     lepp::Runtime's real C++ API directly (Runtime.h) -- typed params,
//     zero overhead, never touches this file.
//   - External callers (a different binary/process/language) use ONLY what's
//     declared here. lepp_note_on/off take an opaque `const void*` because
//     an external caller can't know this engine's real C++ types; whichever
//     engine is active casts it to whatever struct it declares support for
//     (see IMusicEngine::isRawAware()/noteOnRaw()).
//
// Every function is a thin, same-thread forward into the one lepp::Runtime
// instance `rt` names -- no parsing, no rules, no buffering beyond what
// Runtime/IAudioAPI already do. WINDOWS_EXPORT_ALL_SYMBOLS (lepp_sdk's own
// CMakeLists) exports every symbol in this DLL automatically; no .def file.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Exported while building lepp.dll (LEPP_SDK_BUILD), imported by everyone
// who includes this header to use it.
#if defined(_WIN32)
  #if defined(LEPP_SDK_BUILD)
    #define LEPP_SDK_API __declspec(dllexport)
  #else
    #define LEPP_SDK_API __declspec(dllimport)
  #endif
#else
  #define LEPP_SDK_API __attribute__((visibility("default")))
#endif

typedef struct LeppRuntime LeppRuntime;

// ── Lifecycle ────────────────────────────────────────────────────────────
LEPP_SDK_API LeppRuntime* lepp_runtime_create(void);
LEPP_SDK_API void         lepp_runtime_destroy(LeppRuntime* rt);
// Actually destroys whatever a slot setter below just swapped out. Same
// "call once per frame/tick, never from inside a callback" rule
// lepp::Runtime::flushPendingDestroy()'s own comment documents.
LEPP_SDK_API void         lepp_runtime_flush_pending_destroy(LeppRuntime* rt);

// Non-empty after any function below returns failure (0/nullptr); empty
// otherwise. Valid until the next call on this `rt`. Never null.
LEPP_SDK_API const char* lepp_last_error(LeppRuntime* rt);

// ── Discovery -- the same name lists ComponentRegistry feeds ControlPanel's
//    own dropdowns, so an external caller can offer identical choices. ────
LEPP_SDK_API size_t      lepp_music_engine_count(void);
LEPP_SDK_API const char* lepp_music_engine_name(size_t index);
LEPP_SDK_API size_t      lepp_audio_api_count(void);
LEPP_SDK_API const char* lepp_audio_api_name(size_t index);
LEPP_SDK_API size_t      lepp_input_mode_count(void);
LEPP_SDK_API const char* lepp_input_mode_name(size_t index);
LEPP_SDK_API size_t      lepp_sound_effect_count(void);
LEPP_SDK_API const char* lepp_sound_effect_name(size_t index);
LEPP_SDK_API size_t      lepp_translation_layer_count(void);
LEPP_SDK_API const char* lepp_translation_layer_name(size_t index);

// ── Slot setters. Return 1 on success (slot now holds the new object), 0 on
//    rejection (slot UNTOUCHED, still whatever it was before -- call
//    lepp_last_error() for why). Exactly lepp::Runtime::setXxx()'s own
//    contract, just with std::string collapsed to a bool + out-of-band
//    error string. ───────────────────────────────────────────────────────
LEPP_SDK_API int lepp_set_audio_api(LeppRuntime* rt, const char* name);
LEPP_SDK_API int lepp_set_audio_api_sample_rate(LeppRuntime* rt, int sampleRate);   // 8000..384000 Hz
// Output device picker (WASAPI): like Windows' own sound output menu.
// "default" follows the device selected in Windows, live (unplugging headphones
// moves to the speakers and back). A name is kept until it is unplugged, and
// LEPP returns to it when it comes back.
LEPP_SDK_API int         lepp_output_device_count(void);              // refreshes the list
LEPP_SDK_API const char* lepp_output_device_name(int index);
LEPP_SDK_API int         lepp_set_output_device(LeppRuntime* rt, const char* nameOrDefault);
LEPP_SDK_API const char* lepp_output_device(LeppRuntime* rt);         // "default" or the chosen name
LEPP_SDK_API int lepp_set_music_engine(LeppRuntime* rt, const char* name);
LEPP_SDK_API int lepp_set_input(LeppRuntime* rt, const char* name);
LEPP_SDK_API int lepp_set_translation_layer(LeppRuntime* rt, const char* name);

// ── Slot queries ─────────────────────────────────────────────────────────
LEPP_SDK_API const char* lepp_current_audio_api(LeppRuntime* rt);
LEPP_SDK_API const char* lepp_current_music_engine(LeppRuntime* rt);
LEPP_SDK_API int         lepp_current_music_engine_is_vst3(LeppRuntime* rt);
LEPP_SDK_API int         lepp_get_sample_rate(LeppRuntime* rt);
// Audio thread health. Load: render time / block length, 1.0 = out of time;
// peak is since the last call. overruns: late or too-slow blocks (dropouts).
// lockMisses: blocks silenced because a UI edit held the engine lock.
// limiterDb: deepest master limiter reduction since the last call (0 = none).
LEPP_SDK_API void        lepp_audio_stats(LeppRuntime* rt, float* loadAvg, float* loadPeak, unsigned long long* overruns,
                                          unsigned long long* lockMisses, float* limiterDb);
// Whether the CURRENTLY ACTIVE engine accepts the raw event path below
// (IMusicEngine::isRawAware()) -- an external caller should check this
// before relying on lepp_note_on/off actually doing anything.
LEPP_SDK_API int         lepp_engine_is_raw_aware(LeppRuntime* rt);

// ── Mute / recording ─────────────────────────────────────────────────────
LEPP_SDK_API void lepp_set_muted(LeppRuntime* rt, int muted);
LEPP_SDK_API int  lepp_is_muted(LeppRuntime* rt);
LEPP_SDK_API int  lepp_start_recording(LeppRuntime* rt);
// Session WAV in a chosen sample format. 64-bit float is the largest
// format a WAV can hold; the engine itself runs in 32-bit float.
typedef enum LeppSampleFormat {
    LEPP_PCM16 = 0, LEPP_PCM24 = 1, LEPP_PCM32 = 2, LEPP_FLOAT32 = 3, LEPP_FLOAT64 = 4
} LeppSampleFormat;
LEPP_SDK_API int  lepp_start_recording_format(LeppRuntime* rt, int format);
LEPP_SDK_API void lepp_stop_recording(LeppRuntime* rt);
LEPP_SDK_API int  lepp_is_recording(LeppRuntime* rt);

// ── GraphicsInfo ─────────────────────────────────────────────────────────
// Setting the impl name or the enabled flag does NOT re-wrap the engine by
// itself (same as ControlPanel's own GRAPHICSINFO row) -- it takes effect
// the next time lepp_set_music_engine()/lepp_set_audio_api() rebuilds the
// engine. Call lepp_set_music_engine(rt, lepp_current_music_engine(rt)) to
// re-wrap in place without actually changing engines, exactly what
// ControlPanel's own "On" checkbox handler does.
LEPP_SDK_API void        lepp_set_graphics_info_enabled(LeppRuntime* rt, int enabled);
LEPP_SDK_API int         lepp_graphics_info_enabled(LeppRuntime* rt);
LEPP_SDK_API void        lepp_set_graphics_info_impl(LeppRuntime* rt, const char* name);
LEPP_SDK_API const char* lepp_graphics_info_impl(LeppRuntime* rt);
LEPP_SDK_API void        lepp_set_graphics_max_kb(LeppRuntime* rt, int kb);
LEPP_SDK_API int         lepp_graphics_max_kb(LeppRuntime* rt);
LEPP_SDK_API void        lepp_set_graphics_max_seconds(LeppRuntime* rt, float seconds);
LEPP_SDK_API float       lepp_graphics_max_seconds(LeppRuntime* rt);
// Applies graphicsMaxKb/graphicsMaxSeconds to the CURRENTLY ACTIVE
// GraphicsInfo worker in place (no engine rebuild) -- mirrors
// lepp::Runtime::applyGraphicsBudgets().
LEPP_SDK_API void        lepp_apply_graphics_budgets(LeppRuntime* rt);

// Every GraphicsInfo implementation name (built-ins + DLL-provided ones),
// for lepp_set_graphics_info_impl().
LEPP_SDK_API size_t      lepp_graphics_info_impl_count(void);
LEPP_SDK_API const char* lepp_graphics_info_impl_name(size_t index);

// ── Games (IGame) ────────────────────────────────────────────────────────
// A game is created from its name (built-in or DLL-provided), wired to the
// pipeline (its notes go through the translation layer to the engine), the
// active engine and the GraphicsInfo cache -- kept current across every
// swap -- and its screen is shown. "None" closes it. Same 1/0 +
// lepp_last_error() contract as the slot setters. Call lepp_game_tick()
// once per frame from the thread that owns your UI.
LEPP_SDK_API size_t      lepp_game_count(void);
LEPP_SDK_API const char* lepp_game_name(size_t index);
LEPP_SDK_API int         lepp_set_game(LeppRuntime* rt, const char* name);
LEPP_SDK_API const char* lepp_current_game(LeppRuntime* rt);
LEPP_SDK_API void        lepp_game_tick(LeppRuntime* rt);
// The runtime that is hosting the current game (the one lepp_set_game() last
// started a game on), or NULL. A game that is a component DLL uses this to
// reach the pipeline it runs in -- e.g. to pick the GraphicsInfo
// implementation that feeds it. Call the setters from the host's UI thread
// (inside the game's tick()), like the host's own UI does.
LEPP_SDK_API LeppRuntime* lepp_game_host(void);
// Name of the selected INPUT MODE ("" or "None" when no input is on).
LEPP_SDK_API const char* lepp_current_input(LeppRuntime* rt);

// ── Event plane (external/SDK callers only -- see this file's own top
//    comment) ────────────────────────────────────────────────────────────
// Synchronous: the payload is handed to the active engine before the call
// returns (serialized with the audio thread, after any queued notes), so it
// only has to live for the call and MAY contain pointers.
LEPP_SDK_API void lepp_note_on (LeppRuntime* rt, const void* anything);
LEPP_SDK_API void lepp_note_off(LeppRuntime* rt, const void* anything);
// Non-blocking: `size` bytes are COPIED and delivered at the top of the next
// audio block -- never waits on the audio thread. Only for self-contained
// payloads (no pointers into your memory). Returns 0 if not taken (muted, no
// engine, or the engine isn't raw-aware).
LEPP_SDK_API int  lepp_note_on_copy (LeppRuntime* rt, const void* data, size_t size);
LEPP_SDK_API int  lepp_note_off_copy(LeppRuntime* rt, const void* data, size_t size);

// ── Audio plane ──────────────────────────────────────────────────────────
// LiveAudioBus is the SAME single global producer/consumer ring buffer
// GuitarInputCaptureMode (producer) and IdentityForwardEngine (consumer)
// already use in-process -- `rt` is accepted for API symmetry/future
// per-runtime buses but the bus itself is process-global today, exactly as
// LiveAudioBus::instance()'s own header documents.
LEPP_SDK_API void   lepp_bus_push(LeppRuntime* rt, const float* data, size_t n);
LEPP_SDK_API size_t lepp_bus_pull(LeppRuntime* rt, float* out, size_t n);
// Copies the newest `n` samples the bus holds WITHOUT consuming them (the
// audio path is untouched). For displays and analysers: a GraphicsInfo
// implementation can read the live guitar signal here off the audio thread.
// Returns the number of samples copied (0 if the bus is empty/unconfigured).
LEPP_SDK_API size_t lepp_bus_peek(LeppRuntime* rt, float* out, size_t n);

// ── Configuration ────────────────────────────────────────────────────────
// Loads config.json (paths: samples, apiconfig.json, recordings...) into the
// engine DLL's runtime parameters. Call once before creating runtimes if the
// defaults don't match the install. 1 = loaded, 0 = not found/invalid.
LEPP_SDK_API int lepp_load_configuration(const char* configJsonPath);

// ── Component DLLs (see lepp_plugin.h) ───────────────────────────────────
// Registers component `componentName` (kind = LeppComponentKind) exported by
// the DLL at `dllPath` under `displayName`; it then appears in the discovery
// lists above and is selectable with the slot setters like any built-in.
// Lazy: the DLL loads when the component is first selected -- if it has moved
// by then, that setter fails and lepp_last_error() says why. 1 = registered.
LEPP_SDK_API int  lepp_register_plugin(LeppRuntime* rt, int kind, const char* displayName,
                                       const char* dllPath, const char* componentName);
LEPP_SDK_API void lepp_unregister_plugin(int kind, const char* displayName);

// Opens a component DLL and lists what it offers (any kind). Returns the
// component count, or -1 if it's not a LEPP component DLL (reason in
// lepp_plugin_probe_error()). Results stay valid until the next probe.
LEPP_SDK_API int         lepp_plugin_probe(const char* dllPath);
LEPP_SDK_API int         lepp_plugin_probe_kind(int index);     // LeppComponentKind
LEPP_SDK_API const char* lepp_plugin_probe_name(int index);
LEPP_SDK_API const char* lepp_plugin_probe_error(void);
// Non-empty (once) if the last selection of `displayName` failed because its
// DLL/component could not be loaded (moved, deleted...). Valid until the next call.
LEPP_SDK_API const char* lepp_plugin_take_load_error(int kind, const char* displayName);

// ── Notes by name ────────────────────────────────────────────────────────
// "C4" / "note_C#4" style names through the active translation layer to the
// engine, exactly like a key press. velocity 0..127.
LEPP_SDK_API void lepp_note_named(LeppRuntime* rt, const char* name, int isOn, int velocity127, int channel);

// ── Component screens ────────────────────────────────────────────────────
// Every component may have its own window (IVisualizable). action:
// LEPP_UI_HIDE / LEPP_UI_SHOW / LEPP_UI_TOGGLE / LEPP_UI_QUERY. Returns 1 if the
// window is visible afterwards, 0 if not, -1 if the slot is empty.
enum { LEPP_SLOT_INPUT = 1, LEPP_SLOT_LAYER = 2, LEPP_SLOT_AUDIO_API = 3, LEPP_SLOT_ENGINE = 4, LEPP_SLOT_GAME = 5 };
enum { LEPP_UI_HIDE = 0, LEPP_UI_SHOW = 1, LEPP_UI_TOGGLE = 2, LEPP_UI_QUERY = 3 };
LEPP_SDK_API int lepp_component_ui(LeppRuntime* rt, int slot, int action);
LEPP_SDK_API int lepp_component_has_ui(LeppRuntime* rt, int slot);   // 1 if the slot's component can show a screen

// ── Engine channels / resources ──────────────────────────────────────────
LEPP_SDK_API int       lepp_engine_channel_count(LeppRuntime* rt);          // 0 if no engine
LEPP_SDK_API void      lepp_engine_set_channel_muted(LeppRuntime* rt, int channel, int muted);
LEPP_SDK_API long long lepp_engine_memory_bytes(LeppRuntime* rt);           // -1 if the engine doesn't report
// Loads a VST3 instrument as the engine, by its class name (see lepp_vst3_scan).
LEPP_SDK_API int       lepp_set_music_engine_vst3(LeppRuntime* rt, const char* vst3Path, const char* className);
// Re-applies the GraphicsInfo selection/on-off to the current engine (VST3 too).
LEPP_SDK_API int       lepp_reapply_graphics(LeppRuntime* rt);

// ── Effect chain (owned by the runtime: survives audio-API swaps) ────────
// Returns a stable effect id (> 0), or 0 on failure (lepp_last_error()).
LEPP_SDK_API int lepp_effect_add(LeppRuntime* rt, const char* effectName);
LEPP_SDK_API int lepp_effect_add_vst3(LeppRuntime* rt, const char* vst3Path, const char* className);
LEPP_SDK_API int lepp_effect_remove(LeppRuntime* rt, int effectId);
LEPP_SDK_API int lepp_effect_ui(LeppRuntime* rt, int effectId, int action);  // like lepp_component_ui

// ── VST3 discovery ───────────────────────────────────────────────────────
// Scans a .vst3 bundle/file. kind: 1 = instruments, 2 = effects. Returns the
// number of matching classes, or -1 (reason in lepp_vst3_scan_error()).
LEPP_SDK_API int         lepp_vst3_scan(const char* vst3Path, int kind);
LEPP_SDK_API const char* lepp_vst3_class_name(int index);
LEPP_SDK_API const char* lepp_vst3_scan_error(void);

// ── GraphicsInfo cache, read from any language ───────────────────────────
// The active GraphicsInfo implementation's cache: entries newer than
// `sinceSeq` as one packed blob ([u64 seq][u64 timestamp_us][u32 bytes][payload]...).
// Returns 1 and fills `out` (valid until the next read), 0 if GraphicsInfo is off.
typedef struct LeppGraphicsBlob {
    const void* data;
    size_t      totalBytes;
    size_t      entryCount;
    uint64_t    oldestAvailableSeq;
    uint64_t    newestSeq;
    uint64_t    requestedSinceSeq;
} LeppGraphicsBlob;
LEPP_SDK_API int      lepp_graphics_read(LeppRuntime* rt, uint64_t sinceSeq, LeppGraphicsBlob* out);
LEPP_SDK_API uint64_t lepp_graphics_last_seq(LeppRuntime* rt);

// ── Recording location ───────────────────────────────────────────────────
LEPP_SDK_API const char* lepp_recording_folder(void);

// ── Loop pedal (a footswitch on an audio input) ──────────────────────────
// Devices are capture endpoints: open one, run calibration (press the pedal
// when asked), then every press increments lepp_pedal_press_count().
LEPP_SDK_API int         lepp_pedal_device_count(void);            // refreshes the list
LEPP_SDK_API const char* lepp_pedal_device_name(int index);
LEPP_SDK_API int         lepp_pedal_open(LeppRuntime* rt, int deviceIndex);
LEPP_SDK_API int         lepp_pedal_is_open(LeppRuntime* rt);
LEPP_SDK_API void        lepp_pedal_begin_calibration(LeppRuntime* rt);
LEPP_SDK_API int         lepp_pedal_is_calibrated(LeppRuntime* rt);
LEPP_SDK_API const char* lepp_pedal_instruction(LeppRuntime* rt);
LEPP_SDK_API float       lepp_pedal_level(LeppRuntime* rt);
LEPP_SDK_API float       lepp_pedal_threshold(LeppRuntime* rt);
LEPP_SDK_API uint64_t    lepp_pedal_press_count(LeppRuntime* rt);
// 1: every press goes straight to lepp_looper_press(), stamped with the
// capture time of the press itself (no UI polling in between).
LEPP_SDK_API void        lepp_pedal_drive_looper(LeppRuntime* rt, int on);

// ── Looper ───────────────────────────────────────────────────────────────
// Works with every engine: it records what you play (after the effect
// chain) and plays the loop on top. One-button cycle, like a hardware
// looper: empty -> record -> play -> overdub -> play -> ...
// Every press is placed on the frame you HEARD when pressing.
typedef enum LeppLooperState {
    LEPP_LOOPER_EMPTY = 0, LEPP_LOOPER_RECORDING = 1, LEPP_LOOPER_PLAYING = 2,
    LEPP_LOOPER_OVERDUBBING = 3, LEPP_LOOPER_STOPPED = 4
} LeppLooperState;
LEPP_SDK_API void      lepp_looper_press(LeppRuntime* rt);
LEPP_SDK_API void      lepp_looper_stop(LeppRuntime* rt);          // stop / play from the top
LEPP_SDK_API void      lepp_looper_undo(LeppRuntime* rt);
LEPP_SDK_API void      lepp_looper_redo(LeppRuntime* rt);
LEPP_SDK_API void      lepp_looper_clear(LeppRuntime* rt);
LEPP_SDK_API int       lepp_looper_state(LeppRuntime* rt);         // LeppLooperState
LEPP_SDK_API long long lepp_looper_length(LeppRuntime* rt);        // frames, 0 = no loop yet
LEPP_SDK_API long long lepp_looper_position(LeppRuntime* rt);      // frames into the loop (or recorded so far)
LEPP_SDK_API int       lepp_looper_layers(LeppRuntime* rt);        // audible layers (1 = base take)
LEPP_SDK_API int       lepp_looper_redo_count(LeppRuntime* rt);
LEPP_SDK_API void      lepp_looper_set_gain(LeppRuntime* rt, float gain);
LEPP_SDK_API float     lepp_looper_gain(LeppRuntime* rt);
// Output latency (frames) subtracted when placing a press; -1 = one audio block.
LEPP_SDK_API void      lepp_looper_set_latency(LeppRuntime* rt, int frames);
// Waveform: `buckets` min/max pairs of one layer over [start, end) frames,
// read from the peak pyramid. Returns the number of buckets written.
LEPP_SDK_API int       lepp_looper_peaks(LeppRuntime* rt, int layer, long long start, long long end,
                                         int buckets, float* outMin, float* outMax);
// Writes the loop (all audible layers) to `path`. format: LeppSampleFormat.
LEPP_SDK_API int       lepp_looper_export(LeppRuntime* rt, const char* path, int format);

// ── Engine groups ────────────────────────────────────────────────────────
// Several engines playing at once, e.g. the guitar (main engine, group 0)
// with a piano behind it. Each extra group has its own engine, its own input
// (an input can feed only ONE group), its own effect chain and its own mixer
// strip. Group 0 is always the main engine/input selected above.
LEPP_SDK_API int         lepp_group_add(LeppRuntime* rt, const char* engineName, const char* inputName); // id > 0, or 0
LEPP_SDK_API int         lepp_group_remove(LeppRuntime* rt, int groupId);
LEPP_SDK_API int         lepp_group_count(LeppRuntime* rt);                 // extra groups (not counting group 0)
LEPP_SDK_API int         lepp_group_id(LeppRuntime* rt, int index);         // id of the index-th extra group
LEPP_SDK_API int         lepp_group_set_engine(LeppRuntime* rt, int groupId, const char* engineName);
LEPP_SDK_API int         lepp_group_set_input(LeppRuntime* rt, int groupId, const char* inputName); // "None" = no input
LEPP_SDK_API const char* lepp_group_engine(LeppRuntime* rt, int groupId);   // valid until the next call
LEPP_SDK_API const char* lepp_group_input(LeppRuntime* rt, int groupId);
LEPP_SDK_API int         lepp_group_input_owner(LeppRuntime* rt, const char* inputName); // group using it, -1 = free
// Mixer strip (groupId 0 = the main engine). gain: linear 0..2, pan: -1..1.
LEPP_SDK_API void        lepp_group_set_gain(LeppRuntime* rt, int groupId, float gain);
LEPP_SDK_API float       lepp_group_gain(LeppRuntime* rt, int groupId);
LEPP_SDK_API void        lepp_group_set_pan(LeppRuntime* rt, int groupId, float pan);
LEPP_SDK_API float       lepp_group_pan(LeppRuntime* rt, int groupId);
LEPP_SDK_API void        lepp_group_set_mute(LeppRuntime* rt, int groupId, int muted);
LEPP_SDK_API int         lepp_group_mute(LeppRuntime* rt, int groupId);
LEPP_SDK_API void        lepp_group_set_solo(LeppRuntime* rt, int groupId, int solo);
LEPP_SDK_API int         lepp_group_solo(LeppRuntime* rt, int groupId);
LEPP_SDK_API float       lepp_group_peak(LeppRuntime* rt, int groupId, int channel);  // 0 = L, 1 = R; decays per read
// The group engine's own channels (sub-channels), shown under the group.
LEPP_SDK_API int         lepp_group_channel_count(LeppRuntime* rt, int groupId);
LEPP_SDK_API void        lepp_group_set_channel_muted(LeppRuntime* rt, int groupId, int channel, int muted);
LEPP_SDK_API int         lepp_group_engine_ui(LeppRuntime* rt, int groupId, int action);  // like lepp_component_ui
LEPP_SDK_API int         lepp_group_input_ui(LeppRuntime* rt, int groupId, int action);
// Translation layer between a group's input and its engine ("None" = off).
LEPP_SDK_API int         lepp_group_set_layer(LeppRuntime* rt, int groupId, const char* layerName);
LEPP_SDK_API const char* lepp_group_layer(LeppRuntime* rt, int groupId);
LEPP_SDK_API int         lepp_group_layer_ui(LeppRuntime* rt, int groupId, int action);
// GraphicsInfo taps one group's engine at a time; picking a group moves it there.
LEPP_SDK_API int         lepp_set_graphics_group(LeppRuntime* rt, int groupId);
LEPP_SDK_API int         lepp_graphics_group(LeppRuntime* rt);
// Per-channel effects: an effect on ONE channel of a group's engine, run on
// that channel alone before the channels are summed. 1 if the engine can
// split its channels (e.g. SoundFontEngine); otherwise such effects are idle.
LEPP_SDK_API int         lepp_group_can_split_channels(LeppRuntime* rt, int groupId);
LEPP_SDK_API int         lepp_effect_add_to_channel(LeppRuntime* rt, int groupId, int channel, const char* effectName);
LEPP_SDK_API int         lepp_effect_add_vst3_to_channel(LeppRuntime* rt, int groupId, int channel, const char* vst3Path, const char* className);
// Effects into a group's own chain (groupId 0 = same as lepp_effect_add).
LEPP_SDK_API int         lepp_effect_add_to_group(LeppRuntime* rt, int groupId, const char* effectName);
LEPP_SDK_API int         lepp_effect_add_vst3_to_group(LeppRuntime* rt, int groupId, const char* vst3Path, const char* className);

// ── Metronome ────────────────────────────────────────────────────────────
// Heard on the output, never recorded (added after the recording tap).
LEPP_SDK_API void  lepp_metronome_set_enabled(LeppRuntime* rt, int on);
LEPP_SDK_API int   lepp_metronome_enabled(LeppRuntime* rt);
LEPP_SDK_API void  lepp_metronome_set_bpm(LeppRuntime* rt, float bpm);              // 20..400
LEPP_SDK_API float lepp_metronome_bpm(LeppRuntime* rt);
LEPP_SDK_API void  lepp_metronome_set_beats_per_bar(LeppRuntime* rt, int beats);    // 1..16
LEPP_SDK_API int   lepp_metronome_beats_per_bar(LeppRuntime* rt);
LEPP_SDK_API void  lepp_metronome_set_gain(LeppRuntime* rt, float gain);            // 0..1
LEPP_SDK_API float lepp_metronome_gain(LeppRuntime* rt);
LEPP_SDK_API int   lepp_metronome_beat(LeppRuntime* rt);                            // beat in bar now, -1 = off
LEPP_SDK_API void  lepp_metronome_set_accents(LeppRuntime* rt, unsigned int mask);  // bit k = beat k accented (bit 0 = beat 1)
LEPP_SDK_API unsigned int lepp_metronome_accents(LeppRuntime* rt);

// ── Takes (kept in RAM) ──────────────────────────────────────────────────
// A take captures EVERY active stream into memory: track 0 is the "Mix"
// (everything heard except the click), then one track per engine group
// (stems = 1: every group; 0: only group 1) with that group's note log.
// Nothing is written to disk until lepp_take_save_track / lepp_take_mixdown.
// countInBars > 0 counts in on the metronome; the take starts on the downbeat.
// overdub: 0 = no playback; 1 = play the tracks picked with
// lepp_take_select_playback from the downbeat but record ALONE; 2 = play
// them and record WITH them (they are in the new take's Mix track).
LEPP_SDK_API int         lepp_take_start(LeppRuntime* rt, int format, int countInBars, int stems);
LEPP_SDK_API int         lepp_take_start_overdub(LeppRuntime* rt, int countInBars, int stems, int overdub);
LEPP_SDK_API void        lepp_take_stop(LeppRuntime* rt);                    // = lepp_stop_recording
LEPP_SDK_API long long   lepp_take_frames_until_start(LeppRuntime* rt);      // > 0 while counting in
LEPP_SDK_API const char* lepp_take_last_stamp(LeppRuntime* rt);              // "YYYYmmdd_HHMMSS" of the last take
LEPP_SDK_API int         lepp_take_count(LeppRuntime* rt);                   // newest first
LEPP_SDK_API int         lepp_take_id(LeppRuntime* rt, int index);
LEPP_SDK_API const char* lepp_take_stamp(LeppRuntime* rt, int takeId);
LEPP_SDK_API const char* lepp_take_info(LeppRuntime* rt, int takeId);        // how it was made
LEPP_SDK_API int         lepp_take_delete(LeppRuntime* rt, int takeId);      // frees its RAM
// The take editor: read samples (interleaved stereo), add edited audio as a new
// RAM take (returns its id), or replace a track with edited audio.
LEPP_SDK_API long long   lepp_take_track_read(LeppRuntime* rt, int takeId, int track, long long start, long long frames, float* stereoOut);
LEPP_SDK_API int         lepp_take_track_rate(LeppRuntime* rt, int takeId, int track);
LEPP_SDK_API void        lepp_store_set_rate(LeppRuntime* rt, int hz);                  // STORE converts to this rate (0 = as recorded)
LEPP_SDK_API int         lepp_live_input_rate(LeppRuntime* rt);                         // the live guitar input's rate (0 = none / same callback)
LEPP_SDK_API int         lepp_take_add_audio(LeppRuntime* rt, const char* name, int rate, const float* stereo, long long frames);
LEPP_SDK_API int         lepp_take_replace_track(LeppRuntime* rt, int takeId, int track, const float* stereo, long long frames);
LEPP_SDK_API long long   lepp_take_memory_bytes(LeppRuntime* rt);            // all takes
LEPP_SDK_API int         lepp_take_track_count(LeppRuntime* rt, int takeId);
LEPP_SDK_API const char* lepp_take_track_name(LeppRuntime* rt, int takeId, int track);
LEPP_SDK_API long long   lepp_take_track_frames(LeppRuntime* rt, int takeId, int track);  // grows while recording
LEPP_SDK_API int         lepp_take_track_notes(LeppRuntime* rt, int takeId, int track);   // logged note events
LEPP_SDK_API int         lepp_take_track_peaks(LeppRuntime* rt, int takeId, int track, long long start, long long end,
                                               int buckets, float* outMin, float* outMax);
// One track -> WAV (+ a .txt log beside it: what, how, and its notes).
LEPP_SDK_API int         lepp_take_save_track(LeppRuntime* rt, int takeId, int track, const char* path, int format);
// Several tracks (any takes) summed, aligned at their starts -> one WAV (+ .txt).
LEPP_SDK_API int         lepp_take_mixdown(LeppRuntime* rt, const int* takeIds, const int* tracks, int count,
                                           const char* path, int format);
// Same, each track starting at its own offset (frames; negative cuts the head).
LEPP_SDK_API int         lepp_take_mixdown_at(LeppRuntime* rt, const int* takeIds, const int* tracks, const long long* offsets,
                                              int count, const char* path, int format);
// The file a loaded track came from ("" for a recorded one).
LEPP_SDK_API const char* lepp_take_track_source(LeppRuntime* rt, int takeId, int track);
// ── Arrangement: clips on one timeline (what plays under an overdub) ─────
// A clip = a finished track (of any take, or a loaded WAV) at an offset
// (frames on the timeline), with loop / mute / gain. Changing a clip is
// lock-free: drag it as often as you like while it plays.
LEPP_SDK_API int         lepp_arr_add_track(LeppRuntime* rt, int takeId, int track);   // clip id, 0 = failed
LEPP_SDK_API int         lepp_arr_import_wav(LeppRuntime* rt, const char* wavPath);    // loads into RAM: a take + a clip
LEPP_SDK_API int         lepp_arr_remove(LeppRuntime* rt, int clipId);
LEPP_SDK_API int         lepp_arr_count(LeppRuntime* rt);
LEPP_SDK_API int         lepp_arr_clip_id(LeppRuntime* rt, int index);
LEPP_SDK_API int         lepp_arr_clip_take(LeppRuntime* rt, int clipId);
LEPP_SDK_API int         lepp_arr_clip_track(LeppRuntime* rt, int clipId);
LEPP_SDK_API const char* lepp_arr_clip_name(LeppRuntime* rt, int clipId);
LEPP_SDK_API long long   lepp_arr_clip_frames(LeppRuntime* rt, int clipId);
LEPP_SDK_API void        lepp_arr_set_offset(LeppRuntime* rt, int clipId, long long frame);
LEPP_SDK_API long long   lepp_arr_offset(LeppRuntime* rt, int clipId);
LEPP_SDK_API void        lepp_arr_set_loop(LeppRuntime* rt, int clipId, int on);
LEPP_SDK_API int         lepp_arr_loop(LeppRuntime* rt, int clipId);
LEPP_SDK_API void        lepp_arr_set_muted(LeppRuntime* rt, int clipId, int on);
LEPP_SDK_API int         lepp_arr_muted(LeppRuntime* rt, int clipId);
LEPP_SDK_API void        lepp_arr_set_gain(LeppRuntime* rt, int clipId, float gain);   // 0..2
LEPP_SDK_API float       lepp_arr_gain(LeppRuntime* rt, int clipId);
LEPP_SDK_API void        lepp_arr_play_from(LeppRuntime* rt, long long frame);           // the whole list from this timeline frame
LEPP_SDK_API void        lepp_arr_toggle_clip(LeppRuntime* rt, int clipId);             // that clip alone: play / pause / resume
LEPP_SDK_API int         lepp_arr_solo_clip(LeppRuntime* rt);                           // the clip playing alone, 0 = the whole list
LEPP_SDK_API void        lepp_arr_play(LeppRuntime* rt);                                // from timeline 0
// Sound card as a recording source. Open it and every take gets its own card track.
LEPP_SDK_API int         lepp_card_device_count(LeppRuntime* rt);
LEPP_SDK_API void        lepp_card_refresh(LeppRuntime* rt);                            // a card was plugged in or out
LEPP_SDK_API const char* lepp_card_device_name(LeppRuntime* rt, int index);
LEPP_SDK_API int         lepp_card_open(LeppRuntime* rt, int index);                    // -1 = closed
LEPP_SDK_API const char* lepp_card_current(LeppRuntime* rt);                            // "" = closed
LEPP_SDK_API void        lepp_card_set_gain(LeppRuntime* rt, float gain);               // 0..4
LEPP_SDK_API float       lepp_card_gain(LeppRuntime* rt);
LEPP_SDK_API void        lepp_card_set_monitor(LeppRuntime* rt, int on);
LEPP_SDK_API int         lepp_card_monitor(LeppRuntime* rt);
LEPP_SDK_API float       lepp_card_peak(LeppRuntime* rt, int channel);
LEPP_SDK_API void        lepp_card_set_latency_ms(LeppRuntime* rt, float ms);           // how late the input arrives
LEPP_SDK_API float       lepp_card_latency_ms(LeppRuntime* rt);
LEPP_SDK_API int         lepp_card_raw(LeppRuntime* rt);                                // 1 = no Windows processing on it
LEPP_SDK_API long long   lepp_card_lost(LeppRuntime* rt);
LEPP_SDK_API long long   lepp_card_underruns(LeppRuntime* rt);
LEPP_SDK_API int         lepp_card_set_rate(LeppRuntime* rt, int hz);                   // the rate the card records at (0 = the output's); reopens it
LEPP_SDK_API int         lepp_card_rate(LeppRuntime* rt);                               // what was asked (0 = the output's)
LEPP_SDK_API int         lepp_card_capture_rate(LeppRuntime* rt);                       // what the card actually records at
LEPP_SDK_API int         lepp_card_exclusive(LeppRuntime* rt);
LEPP_SDK_API int         lepp_card_set_format(LeppRuntime* rt, int fmt);                // 0 auto, 1 f32, 2 i32, 3 i24-in-32, 4 i24, 5 i16; reopens
LEPP_SDK_API int         lepp_card_format(LeppRuntime* rt);
LEPP_SDK_API int         lepp_card_opened_bits(LeppRuntime* rt);                        // what the card really delivers (+ float flag via lepp_card_opened_float)
LEPP_SDK_API int         lepp_card_opened_float(LeppRuntime* rt);                          // 1 = LEPP owns the input at its own rate                          // gaps: the card fell behind
LEPP_SDK_API float       lepp_card_drift_ppm(LeppRuntime* rt);                          // clock difference being corrected
LEPP_SDK_API float       lepp_card_buffer_ms(LeppRuntime* rt);                          // the safety margin in hand
LEPP_SDK_API void        lepp_metronome_set_in_take(LeppRuntime* rt, int on);           // the click stays in the take's Mix
LEPP_SDK_API int         lepp_metronome_in_take(LeppRuntime* rt);
// A clip's own effects; clip 0 = the card's. Use lepp_effect_ui / lepp_effect_remove on the ids.
LEPP_SDK_API int         lepp_fx_slot_add(LeppRuntime* rt, int clip, const char* name);
LEPP_SDK_API int         lepp_fx_slot_add_vst3(LeppRuntime* rt, int clip, const char* path, const char* cls);
LEPP_SDK_API int         lepp_fx_slot_count(LeppRuntime* rt, int clip);
LEPP_SDK_API int         lepp_fx_slot_id(LeppRuntime* rt, int clip, int index);
LEPP_SDK_API const char* lepp_fx_slot_name(LeppRuntime* rt, int effectId);
// Clips: played into the take, or only heard, while recording (overdub mode 3).
LEPP_SDK_API void        lepp_arr_set_into_take(LeppRuntime* rt, int clip, int on);
LEPP_SDK_API int         lepp_arr_into_take(LeppRuntime* rt, int clip);
LEPP_SDK_API long long   lepp_arr_trim_in(LeppRuntime* rt, int clip);
LEPP_SDK_API int         lepp_arr_split(LeppRuntime* rt, int clip, long long clipFrame);
LEPP_SDK_API int         lepp_arr_crop(LeppRuntime* rt, int clip, long long fromFrame, long long toFrame);
LEPP_SDK_API int         lepp_arr_cut(LeppRuntime* rt, int clip, long long fromFrame, long long toFrame);
LEPP_SDK_API int         lepp_arr_merge(LeppRuntime* rt, const int* clips, int count);
LEPP_SDK_API int         lepp_arr_merge_keep(LeppRuntime* rt, const int* clips, int count);    // same, but the originals stay
// clips NULL/0 = every clip not muted. format 0..4 = WAV, 5 = MP3. rate 0 = as recorded. Runs on its own thread.
LEPP_SDK_API int         lepp_arr_export(LeppRuntime* rt, const int* clips, int count, const char* path, int rate, int format);
LEPP_SDK_API int         lepp_arr_export_state(LeppRuntime* rt);                        // 0 idle, 1 running, 2 finished, -1 failed
LEPP_SDK_API const char* lepp_arr_export_message(LeppRuntime* rt);
// The MIDI deck on an engine's screen. Group 0 = the main engine.
LEPP_SDK_API int         lepp_deck_load(LeppRuntime* rt, int group, const char* path);
LEPP_SDK_API void        lepp_deck_play(LeppRuntime* rt, int group);
LEPP_SDK_API void        lepp_deck_stop(LeppRuntime* rt, int group);
LEPP_SDK_API int         lepp_deck_playing(LeppRuntime* rt, int group);
// Playback of chosen tracks (summed); lepp_take_play_* below control it.
LEPP_SDK_API int         lepp_take_select_playback(LeppRuntime* rt, const int* takeIds, const int* tracks, int count);
LEPP_SDK_API void        lepp_take_play_selected(LeppRuntime* rt);
// Audition a WAV from disk through the output (not recorded).
LEPP_SDK_API int         lepp_take_play(LeppRuntime* rt, const char* wavPath);
LEPP_SDK_API void        lepp_take_play_stop(LeppRuntime* rt);
LEPP_SDK_API int         lepp_take_playing(LeppRuntime* rt);
LEPP_SDK_API long long   lepp_take_play_position(LeppRuntime* rt);           // frames
LEPP_SDK_API long long   lepp_take_play_length(LeppRuntime* rt);
LEPP_SDK_API void        lepp_take_play_seek(LeppRuntime* rt, long long frame);

// lepp.dll also exports lepp_plugin.h's five lepp_plugin_* functions for
// all built-in components -- the main DLL is itself a loadable component DLL.

#ifdef __cplusplus
} // extern "C"
#endif
