<div align="center">

# LEPP

**A modular real-time audio engine for Windows — one DLL, a plain-C API, and every part swappable while it plays.**

![Windows](https://img.shields.io/badge/platform-Windows%2010%2F11-0078D6)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C)
![C ABI](https://img.shields.io/badge/API-plain%20C%20ABI-555)
![VST3](https://img.shields.io/badge/hosts-VST3-8A2BE2)
![Version](https://img.shields.io/badge/version-0.1-orange)

<!-- ▶ Demo video: replace with the YouTube/MP4 link -->
**[▶ Watch the 3-minute demo](#)** · **[Use it as a library](#-use-it-as-a-library-the-c-abi)** · **[Run LEPP Control](#-lepp-control--the-living-example)**

</div>

---

## What it is

LEPP is an audio engine you **embed**. Drop `lepp.dll` into a C#, Python, Rust, Unity or C++ project and you get:

- low-latency output (WASAPI exclusive with MMCSS "Pro Audio", ASIO, PortAudio),
- instruments (sampler, SoundFont, physical-model guitar and drums, VST3),
- live input (computer keyboard, MIDI, guitar through your sound card),
- an effect chain,
- a lock-free visual feed for games.

Every one of those is a **slot you can replace at runtime**, with a built-in component, a VST3, or **your own DLL**. You never have to stop the stream.

**LEPP Control** ships next to it. It's a full desktop app built only on that DLL, and it's the living example of how to use it.

> **Who it's for:** tool builders who need an embeddable engine with a stable C ABI · game developers who want note-reactive visuals without writing DSP · anyone who wants to plug their own synth/effect into a working host in an afternoon.
>
> **What it isn't (yet):** a DAW. There is no timeline or multitrack arrangement — see the [roadmap](#-version-0--roadmap).

---

## 🎸 LEPP Amp: the guitar rig

An amp head, a physical cabinet and 58 pedals, modelled from circuit equations and the papers behind them (no neural networks).
**[Read the LEPP Amp README →](LEPPDLL/src/SoundEffects/GuitarAmp/README.md)** · 📖 **[User manual](docs/manual/LEPP_Manual.html)**

![LEPP Amp](docs/img/readme/head.png)

---

## Quickstart

```bat
git clone https://github.com/<you>/LEPP
cd LEPP\AUDIO_ENGINE_CPP
build_engine.bat
build\Release\LEPP_ControlPanel.exe
```

Try this first:
1. Open **IMUSICENGINE**, then pick **SoundFontEngine**. The engine swaps while the stream keeps running.
2. Open **INPUT MODE**, then **NativeKeyboardHook**, and play on your computer keyboard.
3. Open **IMUSICENGINE**, then **Browse DLL…**, and choose `lepp_example_sine.dll`. Name it once and it's in your dropdown for good.

Requirements: Windows 10/11 x64, Visual Studio 2022 (v143), vcpkg, Qt 6.10 msvc2022_64 (for LEPP Control's QML game only; the engine DLL needs no Qt). See [BUILDING.md](BUILDING.md).

---

## Architecture — the pipeline

```mermaid
flowchart LR
    IN["IInputHandler<br/><sub>keyboard · MIDI · fretboard · guitar capture</sub>"]
    TL["ITranslationLayer<br/><sub>reshape events for the engine</sub>"]
    ENG["IMusicEngine<br/><sub>LEPPEW · SoundFont · Guitar · Drums · VST3 · your DLL</sub>"]
    FX["ISoundEffect chain<br/><sub>amp · water · VST3 · your DLL</sub>"]
    API["IAudioAPI<br/><sub>WASAPI · ASIO · PortAudio</sub>"]
    OUT(("🔊"))
    GI["GraphicsInfo wire-tap<br/><sub>lock-free cache</sub>"]
    GAME["IGame / visualizers"]

    IN --> TL --> ENG --> FX --> API --> OUT
    ENG -. "copy of notes + audio" .-> GI --> GAME
    GAME -- "NoteSink (plays like a key press)" --> TL
```

Every box is an **interface** with a dropdown in LEPP Control, and every box can be replaced **while audio is playing**:

- **Input → Translation layer → Engine.** Engines are free to speak their own language: a sampler wants note names, the guitar model wants string/fret events, an amp wants raw audio. The translation layer reshapes events in between, and an engine that gets something it can't use rejects it cleanly.
- **Effects** run in series, one stage after another. Each stage can have parallel slots.
- **GraphicsInfo** is an optional tap. It copies notes and audio into a lock-free cache on its own thread, so games and visualizers can read what's playing without touching the audio thread.

### One DLL, two ways in

```mermaid
flowchart TB
    subgraph host["Your app (any language)"]
        C["C calls: lepp_*"]
    end
    subgraph ctl["LEPP Control (C++)"]
        R["lepp::Runtime (typed C++)"]
    end
    subgraph dll["lepp.dll"]
        SDK["C ABI · Runtime · registry · plugin loader"]
        CORE["every component · real-time bridge · no Qt"]
        SDK --> CORE
    end
    PLUG["your_component.dll<br/><sub>lepp_plugin.h</sub>"]
    C --> SDK
    R --> SDK
    SDK -. "LoadLibrary on first use" .-> PLUG
```

`lepp.dll` is the whole engine in one file. Apps in other languages use the plain-C `lepp_*` functions, and C++ hosts like LEPP Control can also use the typed `lepp::Runtime` API directly. The old demo app (`LEPP_Demos`) keeps its own legacy `AudioEngineCore.dll`, built from the same engine sources.

---

## 🧩 Use it as a library — the C ABI

**53 functions. Only C types in the signatures, no exceptions across the boundary. Every setter fails cleanly: if it's rejected, the previous component keeps playing and `lepp_last_error()` tells you why.**

```c
#include "lepp_sdk.h"

LeppRuntime* rt = lepp_runtime_create();
lepp_load_configuration("config.json");

lepp_set_audio_api(rt, "WASAPI_Exclusive");
lepp_set_music_engine(rt, "SoundFontEngine");
if (!lepp_set_input(rt, "MIDI"))
    printf("input rejected: %s\n", lepp_last_error(rt));   // old input keeps running

lepp_start_recording(rt);        // WAV + note log, written off the audio thread
/* ... play ... */
lepp_stop_recording(rt);
lepp_runtime_destroy(rt);
```

| Group | Functions |
|---|---|
| Lifecycle | `lepp_runtime_create` · `_destroy` · `_flush_pending_destroy` · `lepp_last_error` |
| Configuration | `lepp_load_configuration` |
| Discovery | `lepp_{music_engine, audio_api, input_mode, sound_effect, translation_layer}_{count, name}` |
| Slot setters | `lepp_set_audio_api` · `_audio_api_sample_rate` · `_music_engine` · `_input` · `_translation_layer` |
| Slot queries | `lepp_current_audio_api` · `_music_engine` · `_music_engine_is_vst3` · `lepp_get_sample_rate` · `lepp_engine_is_raw_aware` |
| Mute / record | `lepp_set_muted` · `lepp_is_muted` · `lepp_start_recording` · `lepp_stop_recording` · `lepp_is_recording` |
| GraphicsInfo | enable · choose the implementation (`lepp_graphics_info_impl_count/name`) · memory/time budgets · apply live (11 functions) |
| Games | `lepp_game_count` · `lepp_game_name` · `lepp_set_game` · `lepp_current_game` · `lepp_game_tick` |
| Event plane | `lepp_note_on/off(rt, const void*)`: synchronous, and the payload may hold pointers · `lepp_note_on/off_copy(rt, data, size)`: copied and never blocks, for self-contained payloads |
| Audio plane | `lepp_bus_push` · `lepp_bus_pull` — the live-input ring the guitar capture uses |
| Component DLLs | `lepp_register_plugin` · `lepp_unregister_plugin` |

**Why `const void*` for notes?** Engines aren't all the same shape. A sampler, a string model and a VST3 instrument each accept their own event type. The event plane passes any payload through, and the engine (or the translation layer) accepts it or says "this isn't for me". Check `lepp_engine_is_raw_aware()` first.

- `lepp_note_on` is **synchronous**. It is serialized with the audio thread and runs after any queued notes, so the payload only has to live for the call and may contain pointers.
- `lepp_note_on_copy` **copies** the bytes into the lock-free note queue and returns immediately, without ever waiting on the audio thread. Use it for plain structs.

---

## 🔌 Bring your own component — `lepp_plugin.h`

Any DLL that exports five C functions becomes a LEPP component. That covers every kind: **engine, audio API, input, effect, translation layer, game and GraphicsInfo**. It shows up in the discovery lists and dropdowns, and you select it like a built-in:

```cpp
#include "lepp_plugin.h"
#include "IMusicEngine.h"

class MySynth : public IMusicEngine { /* noteOn / noteOff / renderBuffer ... */ };
class MyDelay : public ISoundEffect { /* process(float* stereo, size_t frames) */ };
class MyGame  : public IGame        { /* tick() + a note sink into the pipeline */ };
class MyViz   : public IGraphicsInfo { /* onRecord(tapped notes/audio) -> publish() */ };

LEPP_PLUGIN_EXPORTS(
    LEPP_MUSIC_ENGINE("My Synth", MySynth),
    LEPP_SOUND_EFFECT("My Delay", MyDelay),
    LEPP_GAME("My Game", MyGame),
    LEPP_GRAPHICS_INFO("My Visual Cache", MyViz))
```

```cmake
add_library(my_synth SHARED MySynth.cpp)
target_link_libraries(my_synth PRIVATE lepp_plugin_sdk)   # interfaces + lepp.dll import lib
```

- **Loaded lazily.** The DLL only loads when its component is first selected. If the file has moved, the call fails with a clear reason instead of crashing.
- **The main DLL uses the same mechanism.** `lepp.dll` exports this ABI for all 28 of its built-in components. A built-in engine loaded that way produces **bit-identical** audio to the native path (tested).
- **Complete example:** [`LEPPDLL/examples/sine_plugin`](LEPPDLL/examples/sine_plugin/SinePlugin.cpp) has a polyphonic sine engine (raw-note aware), a tremolo effect, an arpeggiator game with its own screen, and a peak-meter GraphicsInfo.

---

## The interfaces — and what ships with them

| Interface | Contract | Ships with |
|---|---|---|
| `IAudioAPI` | Owns the stream; the shared real-time bridge renders into it | **WASAPI** (exclusive + MMCSS, shared fallback) · **ASIO** · **PortAudio** |
| `IMusicEngine` | `noteOn/noteOff` (typed, or an opaque payload) → `renderBuffer` | **LEPPEW** (AVX SoA sampler) · **SoundFont** (SF2) · **GuitarString** (waveguide) · **Drum** (modal) · **Maximilian** · **IdentityForward** (live input + loop) · **any VST3 instrument** |
| `IInputHandler` | Produces note/audio events on its own thread | Global keyboard hook · MIDI · QWERTY-as-fretboard · guitar via sound card (PortAudio or native WASAPI) · None |
| `ITranslationLayer` | Reshapes an event between input and engine | None · Keyboard/MIDI → LEPPEW · Keyboard/MIDI → SoundFont · VST3 Note Router |
| `ISoundEffect` | In-place processing of the stereo block | **Amp** (2× oversampled, NFB, sag) · **Water** · **any VST3 effect** |
| `IVisualizable` | Any component can open its own screen | Amp, engines, inputs, the VST3 editor windows |
| `IChannel` | Per-channel preset / volume / mute | SoundFont (16 channels), VST3, all engines |
| `IGraphicsInfo` | Visual cache fed by the wire-tap (a DLL implementation works with **any** engine) | Note events · Waveform · Guitar strings · *your DLL* |
| `IGame` | Screen + rules, wired to a note sink (plays like a key press), the active engine and the GraphicsInfo cache, with a per-frame `tick()` | MIDI Editor · DJ Mode · Guitar Visualizer · *LEPPF (QML, separate repo)* · *your DLL* |
| `IResourceReporter` | An engine reports its own memory | shown live in LEPP Control |

---

## 🎛 LEPP Control — the living example

LEPP Control is a desktop app built **only** on the DLL. Every dropdown is a slot setter and every "SHOW" button is `IVisualizable`, so reading it shows you how to use the engine correctly.

- **Hot-swap every slot:** input, translation layer, GraphicsInfo, sound API, engine and game.
- **Games follow the engine:** a running game is rewired automatically on every engine or sound-API swap.
- **Browse VST3…** loads VST3 instruments and effects, with their own editor windows.
- **Browse DLL…** in every dropdown (engine, input, layer, sound API, effects, GAME and GRAPHICSINFO): pick your component DLL and **name it once**. It's saved to `lepp_control.json` and listed by that name on every launch. If the DLL has moved, you're told and the entry is removed.
- **Finds its engine:** at startup it loads `lepp.dll` from the folder it remembers. If it has moved, it asks you to point to it.
- **Effect chain:** stages in series, parallel slots per stage.
- **Recording:** WAV plus a note-event log, written by a separate thread.
- **Loop pedal:** a footswitch on a 3.5 mm jack.
- **Live memory tile:** process memory, plus each engine's own figure.

> 🎨 **LEPPF**: the QML piano visualizer with **live shader code generation**. A `.qsb` file plus a params object becomes an animated `ShaderEffect` at runtime, with no rebuild. It lives in its own repo: **[LEPPF →](#)**

---

## ⚡ Performance & engineering

Measured with the repo's offline harness (`tests/ab_render.cpp`), which runs the real pipeline without a device:

| | |
|---|---|
| **Audio thread never waits on the UI** | Note events go through a ring buffer the audio thread drains at the start of each block. 100,000 notes from 4 threads: none lost, none duplicated. |
| **Engine swap without a dropout** | The new engine loads (SoundFont files, VST3 modules) with no lock held. The audio thread only waits for a pointer swap. 15 live swaps while rendering: 14 M blocks rendered, no crash. |
| **Denormal protection everywhere** | Flush-to-zero is set around every render, so decaying reverb, string and IIR tails don't spike the CPU. Only values below 1e-38 are affected, far below a 24-bit converter's smallest step. |
| **No allocation on the audio path** | The recording ring, the VST3 event list and the command slots are all allocated up front. |
| **VST3 safe at any block size** | Oversized host blocks are split to the plugin's declared maximum. Tested with Surge XT, Surge XT Effects, GK Amplification, MixChecker, Prism and NeuralNote. |
| **Regression-locked** | Every engine and effect is rendered sample-by-sample against a reference: 0 differing samples, speed within ±0.5%. |
| **WASAPI exclusive** | Asks for the device's minimum period, re-aligns the buffer, and falls back to shared mode automatically. |

---

## License

LEPP is **free and open source for non-commercial use**. **Products that sell or embed LEPP need a commercial license**; contact `<email>`.

> ⚠️ VST3 hosting uses Steinberg's VST3 SDK, which this build takes from vcpkg under **GPL-3.0**. If you distribute a closed-source product that includes the VST3 host, you need Steinberg's proprietary VST3 license. <!-- TODO(owner): pick the final license text -->

Built on: PortAudio · RtMidi · TinySoundFont · Maximilian · dr_wav · Craig Sapp's midifile · nlohmann/json · Dear ImGui · GLFW · FFTW · Steinberg ASIO & VST3 SDKs · Qt 6 (LEPP Control only).

---

## 🗺 Version 0 — roadmap

**Working today:** everything above.

**Next:**
- [ ] **Loop pedal into LEPP Control**, so it works with every engine, not just IdentityForward
- [ ] **Session file**: save and restore all slots, the effect chain and parameters
- [ ] **Shared transport**: tempo, playhead and loop region
- [ ] **Track stack**: N engines, each with its own effect chain (a "combine engines per channel" engine)
- [ ] **Plugin delay compensation** for latency-reporting VST3s
- [ ] True channel-isolated parallel effects (`IMusicEngine::renderChannel`)
- [ ] MIDI Editor and Guitar Visualizer polish
- [ ] LEPPF: pass an interface object between skins and plugins instead of live item references
- [ ] Explicit C++ exports (`LEPP_API`) so `lepp.dll` stops exporting every internal symbol
- [ ] Linux (ALSA/JACK) · CI · published binaries

---

<div align="center"><sub>Made in Athens.</sub></div>
