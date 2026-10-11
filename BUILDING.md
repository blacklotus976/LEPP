# Building LEPP

## Requirements
- Windows 10/11 x64
- Visual Studio 2022 with **Desktop development with C++** (MSVC v143)
- [vcpkg](https://github.com/microsoft/vcpkg) with: `portaudio fftw3 nlohmann-json imgui[glfw-binding,opengl3-binding] glfw3 vst3sdk`
- Qt 6.10 `msvc2022_64`, needed **only** for LEPP Control's QML game (set its path in `LEPP_CONTROL/CMakeLists.txt`)

## One command
```bat
build_engine.bat
```
This configures with the vcpkg toolchain, builds everything, and copies the runtime DLLs and `config.json`/`apiconfig.json` into `build\Release\`.

## Manually
```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

| Target | Output | What it is |
|---|---|---|
| `lepp` | `lepp.dll` | **the engine**: every component, the real-time core, `lepp::Runtime`, registry, plugin loader, C ABI (`lepp_sdk.h`). No Qt. |
| `lepp_core_objs` | *(object library)* | engine sources compiled once, linked into `lepp.dll` and the legacy DLL |
| `AudioEngineCore` | `AudioEngineCore.dll` | legacy DLL for `LEPP_Demos` only (engine objects + the old GameEngine) |
| `lepp_plugin_sdk` | *(interface)* | link this to build your own component DLL |
| `lepp_example_sine` | `lepp_example_sine.dll` | example third-party component DLL |
| `LEPP_ControlPanel` | `LEPP_ControlPanel.exe` | the reference app |
| `LEPP_Demos` | `LEPP_Demos.exe` | legacy demo harness |
| `ab_render` | `ab_render.exe` | regression + speed + stress harness |

## Layout
```
AUDIO_ENGINE_CPP/
├─ LEPPDLL/          lepp.dll (src/, SDK layer in src/sdk/, examples/)
├─ LEPP_CONTROL/     LEPP Control + LEPPF game
│  └─ legacy_demos/  LEPP_Demos + its legacy AudioEngineCore.dll
├─ tests/            ab_render.cpp
├─ config.json       paths (samples, apiconfig.json, recordings)
└─ build_engine.bat
```

## Configuration
- `config.json`: install root and paths. It's loaded into the engine DLL by `LoadConfiguration()` / `lepp_load_configuration()`.
- `LEPPDLL/src/apiconfig.json`: default parameters per component (buffer sizes, SF2 path...).
- `lepp_control.json` (next to the exe, created on first run): the folder `lepp.dll` is loaded from, plus your named component DLLs.

## Verify
```bat
build\Release\ab_render.exe out 7        :: renders every engine/effect, prints hashes + timings
build\Release\ab_render.exe --stress     :: threading, hot-swap, VST3, plugin DLLs, games, GraphicsInfo, raw notes
python tests\fuzz_c_abi.py --dll build\Release\lepp.dll --seeds 30 --ops 300 --minimize
```
`fuzz_c_abi.py` drives `lepp.dll` through its **plain-C ABI** from Python (ctypes), the way an app in another language does. It runs random operations in random order: every slot swapped, junk and NULL arguments, notes fired mid-swap, several runtimes, games, GraphicsInfo, recording, and missing component DLLs. Add `--audio-devices` to also swap WASAPI/ASIO. Each seed runs in its own process, so crashes and hangs can't hide. The API's promises are checked on every call, and `--minimize` shrinks any failure to a minimal reproduction.
