# LEPPDLL/CMakeLists.txt
# The engine, as ONE product DLL: lepp.dll = every component + the real-time
# core + lepp::Runtime + the component registry / plugin loader + the plain-C
# ABI (lepp_sdk.h). No Qt, no app code -- LEPP_CONTROL/ is built on top of it
# exactly like any other host would be.
#
# The engine sources compile ONCE into the lepp_core_objs object library; the
# legacy AudioEngineCore.dll (LEPP_CONTROL/legacy_demos, LEPP_Demos only)
# links the same objects plus the old GameEngine -- nothing is built twice.



# --- VST3 SDK (Steinberg, GPL-3.0-only via this vcpkg port — see the
#     pre-launch licensing TODO in [[lepp_daw_control_panel_plan]]) ---
# No CMake package config is installed by this port; link the static libs
# and include the SDK root directly.
set(VST3SDK_ROOT "${CMAKE_SOURCE_DIR}/vcpkg/installed/x64-windows")
set(VST3SDK_INCLUDE_DIR "${VST3SDK_ROOT}/include/vst3sdk")
set(VST3SDK_LIB_DIR "${VST3SDK_ROOT}/lib/vst3sdk")

# --- 1. Engine objects (compiled once, linked into lepp.dll and the legacy DLL) ---
add_library(lepp_core_objs OBJECT
    # --- Core headers/sources (root of src/) ---
    src/Config.h
    src/ENGINES_PARAMS.h
    src/EngineConfigDefines.cpp
    src/MaxiFactory.h
    src/MaxiFactory.cpp
    src/AudioAnalysis.cpp
    src/ConfigLoader.cpp
    src/CoreSynthesisBridge.h
    src/CoreSynthesisBridge.cpp
    src/ComponentLifetime.h
    src/ComponentLifetime.cpp


    # --- GraphicsInformations: wire-taps a running IMusicEngine for IGame
    #     visualizers, with ZERO edits to the wrapped engines. GraphicsWireTap
    #     (only file that knows IMusicEngine) forwards every call immediately
    #     and pushes a copy onto a queue a chosen IGraphicsInfo implementation
    #     drains on its own graphics thread. See GraphicsInformations.h. ---
    src/GraphicsInformations/TapRecord.h
    src/GraphicsInformations/SpscQueue.h
    src/GraphicsInformations/GraphicsCache.h
    src/GraphicsInformations/GraphicsPayloads.h
    src/GraphicsInformations/IGraphicsInfo.h
    src/GraphicsInformations/GraphicsWireTap.h
    src/GraphicsInformations/NoteEventsTap.h
    src/GraphicsInformations/WaveformTap.h
    src/GraphicsInformations/GuitarStringsTap.h
    src/GraphicsInformations/GraphicsInformations.h
    src/GraphicsInformations/GraphicsInformations.cpp

    # --- VST3 host adapters. Same DLL-only rule as ComponentRegistry above.
    #     VST3Browse.cpp is deliberately its own translation unit (never
    #     #include MaxiEngine.h/maximilian.h in it) — see its header comment
    #     for the byte-ambiguity landmine that caused. ---
    src/VST3Host/VST3Common.h
    src/VST3Host/VST3EditorWindow.h
    src/VST3Host/VST3Loader.h
    src/VST3Host/VST3Loader.cpp
    src/VST3Host/VST3Plugin.h
    src/VST3Host/VST3Plugin.cpp
    src/VST3Host/VST3InstrumentEngine.h
    src/VST3Host/VST3InstrumentEngine.cpp
    src/VST3Host/VST3EffectAdapter.h
    src/VST3Host/VST3EffectAdapter.cpp
    # src/VST3Host/VST3NoteTranslationLayer.h
    src/VST3Host/VST3Browse.h
    src/VST3Host/VST3Browse.cpp
    # module_win32.cpp: the vcpkg vst3sdk port ships every hosting header but
    # omits this one platform .cpp from its installed include tree (an
    # apparent gap in the port — Module::create()'s actual Windows
    # implementation lives only here). Same file, same license, pulled
    # straight from vcpkg's own cached source checkout rather than the
    # installed tree, since that's the only copy available.
    src/VST3Host/vendor/module_win32.cpp

    # --- IGames (see [[lepp_daw_control_panel_plan]] for the 4-game plan;
    #     this is the first one's foundation pass) ---
    src/IGames/GMInstrumentNames.h
    src/IGames/MidiUtilizationGame.h
    src/IGames/MidiUtilizationGame.cpp
    src/IGames/MidiEditor/MidiEditorGame.h
    src/IGames/MidiEditor/MidiEditorGame.cpp
    src/IGames/DJMode/DJModeGame.h
    src/IGames/DJMode/DJModeGame.cpp
    src/IGames/DJMode/SystemAudioCapture.h
    src/IGames/DJMode/SystemAudioCapture.cpp
    src/IGames/GuitarVisualizer/GuitarVisualizerGame.h
    src/IGames/GuitarVisualizer/GuitarVisualizerGame.cpp

    src/DiagLog.h
    src/GuitarProtocol.h
    src/GuitarScopePanel.h
    src/ImGuiPanel.h
    src/ImGuiAmpWidgets.h
    src/Win32Panel.h
    src/LiveAudioBus.h
    src/LiveClockBridge.h
    src/PickupModel.h
    src/PitchDetector.h
    src/dr_wav.h

    # --- Interfaces ---
    src/Interfaces/IAudioAPI.h
    src/Interfaces/IChannel.h
    src/Interfaces/IInputHandler.h
    src/Interfaces/IMusicEngine.h
    src/Interfaces/ISoundEffect.h
    src/Interfaces/IVisualizable.h
    src/Interfaces/ITranslationLayer.h
    src/Interfaces/IGame.h
    src/Interfaces/IResourceReporter.h

    # --- Audio APIs ---
    src/AudioAPIs/PortAudio/PortAudioAPI.h
    src/AudioAPIs/PortAudio/PortAudioAPI.cpp
    src/AudioAPIs/Wasapi/WasapiAPI.h
    src/AudioAPIs/Wasapi/WasapiAPI.cpp
    src/AudioAPIs/Asio/AsioAPI.h
    src/AudioAPIs/Asio/AsioShared.h
    src/AudioAPIs/Asio/AsioAPI.cpp

    # --- Music Engines ---
    src/Engines/LEPPEW/VoiceManager.h
    src/Engines/Maxi/MaxiEngine.h
    src/Engines/Maxi/maximilian.h
    src/Engines/Maxi/maximilian.cpp
    src/Engines/SoundFont/SoundFontEngine.h
    src/Engines/SoundFont/tsf.h
    src/Engines/SoundFont/tsf_impl.cpp
    src/Engines/GuitarSimulation/GuitarStringEngine.h
    src/Engines/GuitarSimulation/GuitarStringEngine.cpp
    src/Engines/GuitarSimulation/HeadlessFloydModel.h
    src/Engines/GuitarSimulation/HeadlessFloydModel.cpp
    src/Engines/DrumEngine/DrumEngine.h
    src/Engines/TestTone/TestToneEngine.h
    src/Engines/TestTone/TestToneEngine.cpp
    src/Engines/DrumEngine/DrumEngine.cpp
    src/Engines/Identity/IdentityForwardEngine.h
    src/Engines/Identity/IdentityForwardEngine.cpp

    # --- Recording: looper, pedal, session takes ---
    src/Recording/PedalCaptureDevice.h
    src/Recording/PedalCaptureDevice.cpp
    src/Recording/Footswitch.h
    src/Recording/Footswitch.cpp
    src/Recording/Looper.h
    src/Recording/Studio.h
    src/Recording/MidiDeck.h
    src/Recording/MidiDeck.cpp
    src/Recording/CardInput.h
    src/Recording/CardInput.cpp
    src/Recording/AudioFile.h
    src/Recording/AudioFile.cpp
    src/Recording/Looper.cpp

    # --- Sound-effect chain (ISoundEffect) ---
    src/SoundEffects/AmpDsp.h
    src/SoundEffects/AntiAlias.h
    src/SoundEffects/GuitarAmp/AmpEffect.h
    src/SoundEffects/GuitarAmp/AmpEffect.cpp
    src/SoundEffects/Water/WaterEffect.h
    src/SoundEffects/Water/WaterEffect.cpp
    src/SoundEffects/CabinetEffect.h
    src/SoundEffects/CabinetEffect.cpp
    src/SoundEffects/Eq/EqEffect.h
    src/SoundEffects/Eq/EqEffect.cpp
    src/SoundEffects/FxUi/FxUiShared.h
    src/SoundEffects/FxUi/FxUiHost.h
    src/SoundEffects/FxUi/FxUiHost.cpp

    # --- Input Handlers ---
    src/Inputs/KEYBOARD/NativeKeyboardInputHandler.h
    src/Inputs/KEYBOARD/NativeKeyboardInputHandler.cpp
    src/Inputs/MIDI/MidiInputHandlerLight.h
    src/Inputs/MIDI/MidiInputHandlerLight.cpp
    src/Inputs/MIDI/RtMidi.h
    src/Inputs/MIDI/RtMidi.cpp
    src/Inputs/FRETBOARD/GuitarFretboardInputHandler.h
    src/Inputs/FRETBOARD/GuitarFretboardInputHandler.cpp
    src/Inputs/FRETBOARD/GuitarLivePlay.h
    src/Inputs/FRETBOARD/GuitarLivePlay.cpp
    src/Inputs/SOUNDCARD/GuitarInputCaptureMode.h
    src/Inputs/SOUNDCARD/GuitarInputCaptureMode.cpp
    src/Inputs/SOUNDCARD/AsioGuitarInput.h
    src/Inputs/SOUNDCARD/AsioGuitarInput.cpp
    src/Inputs/SYSCAPTURE/WasapiInputCaptureMode.h
    src/Inputs/SYSCAPTURE/WasapiInputCaptureMode.cpp

    # --- Craig Sapp's Midifile Library ---
    "src/RESEARCH PART/midifile/src/MidiFile.cpp"
    "src/RESEARCH PART/midifile/src/MidiEvent.cpp"
    "src/RESEARCH PART/midifile/src/MidiEventList.cpp"
    "src/RESEARCH PART/midifile/src/MidiMessage.cpp"
    "src/RESEARCH PART/midifile/src/Binasc.cpp"
    "src/RESEARCH PART/midifile/src/Options.cpp"

    # --- Steinberg ASIO SDK ---
    src/AudioAPIs/Asio/ASIO/common/asio.cpp
    src/AudioAPIs/Asio/ASIO/host/asiodrivers.cpp
    src/AudioAPIs/Asio/ASIO/host/pc/asiolist.cpp



    # --- Translation layers (header-only) ---
    src/TranslationLayers/NoteLayer.h
    src/TranslationLayers/MidiEventToVoiceManagerLayer.h
    src/TranslationLayers/MidiEventToSoundFontLayer.h
    src/TranslationLayers/VST3NoteTranslationLayer.h
)



# --- FIX: Force Steinberg ASIO SDK to compile with ANSI strings instead of UNICODE ---
set_source_files_properties(
    src/AudioAPIs/Asio/ASIO/common/asio.cpp
    src/AudioAPIs/Asio/ASIO/host/asiodrivers.cpp
    src/AudioAPIs/Asio/ASIO/host/pc/asiolist.cpp
    PROPERTIES COMPILE_FLAGS "/UUNICODE /U_UNICODE"
)


# --- Tell RtMidi to use the Windows Multimedia API ---
# LEPP_BUILDING_CORE: these objects DEFINE the runtime parameters (dllexport,
# see ENGINES_PARAMS.h). PRIVATE -- every DLL that links the objects sets it too.
target_compile_definitions(lepp_core_objs PRIVATE __WINDOWS_MM__ LEPP_BUILDING_CORE)


# fftw3/fftw3f import libs live outside vcpkg's lib dir in this layout;
# attached to the target (not a directory-scoped link_directories()) so every
# DLL that links these objects -- in any folder -- finds them.
target_link_directories(lepp_core_objs PUBLIC "${CMAKE_SOURCE_DIR}/vcpkg/packages/fftw3_x64-windows/lib")
target_link_libraries(lepp_core_objs PUBLIC
    portaudio
    fftw3f
    fftw3
    nlohmann_json::nlohmann_json
    ole32
    winmm
    imgui::imgui
    glfw
    OpenGL::GL
    # (No Qt: the QML game LEPPF is its own project, ../LEPPF_GAME.)
    # vcpkg ships separate Release (lib/vst3sdk) and Debug (debug/lib/vst3sdk)
    # builds of these static libs, each linked against a different CRT
    # (/MD vs /MDd). Picking the Release ones unconditionally caused
    # LNK2038 _ITERATOR_DEBUG_LEVEL/RuntimeLibrary mismatches whenever this
    # target built as Debug — generator expressions pick the matching set.
    "$<$<CONFIG:Debug>:${VST3SDK_ROOT}/debug/lib/vst3sdk/sdk_hosting.lib>"
    "$<$<CONFIG:Debug>:${VST3SDK_ROOT}/debug/lib/vst3sdk/sdk_common.lib>"
    "$<$<CONFIG:Debug>:${VST3SDK_ROOT}/debug/lib/vst3sdk/sdk.lib>"
    "$<$<CONFIG:Debug>:${VST3SDK_ROOT}/debug/lib/vst3sdk/pluginterfaces.lib>"
    "$<$<CONFIG:Debug>:${VST3SDK_ROOT}/debug/lib/vst3sdk/base.lib>"
    "$<$<NOT:$<CONFIG:Debug>>:${VST3SDK_LIB_DIR}/sdk_hosting.lib>"
    "$<$<NOT:$<CONFIG:Debug>>:${VST3SDK_LIB_DIR}/sdk_common.lib>"
    "$<$<NOT:$<CONFIG:Debug>>:${VST3SDK_LIB_DIR}/sdk.lib>"
    "$<$<NOT:$<CONFIG:Debug>>:${VST3SDK_LIB_DIR}/pluginterfaces.lib>"
    "$<$<NOT:$<CONFIG:Debug>>:${VST3SDK_LIB_DIR}/base.lib>"
    shlwapi
    shell32
)

# Every reorganized subfolder that engine/input/effect/API sources live in.
# Files include each other by bare filename (e.g. "PortAudioAPI.h"), so every
# directory that contains a header some other file reaches for must be listed
# here — this is the actual fix for the post-reorg build breakage.
target_include_directories(lepp_core_objs PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Interfaces
    ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioAPIs/PortAudio
    ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioAPIs/Wasapi
    ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioAPIs/Asio
    ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioAPIs/Asio/ASIO/common
    ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioAPIs/Asio/ASIO/host
    ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioAPIs/Asio/ASIO/host/pc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Engines/LEPPEW
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Engines/LeppewThroughFT
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Engines/Maxi
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Engines/SoundFont
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Engines/GuitarSimulation
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Engines/DrumEngine
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Engines/Identity
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Recording
    ${CMAKE_CURRENT_SOURCE_DIR}/src/SoundEffects
    ${CMAKE_CURRENT_SOURCE_DIR}/src/SoundEffects/GuitarAmp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/SoundEffects/Water
    ${CMAKE_CURRENT_SOURCE_DIR}/src/SoundEffects/Eq
    ${CMAKE_CURRENT_SOURCE_DIR}/src/SoundEffects/FxUi
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Inputs/KEYBOARD
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Inputs/MIDI
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Inputs/FRETBOARD
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Inputs/SOUNDCARD
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Inputs/SYSCAPTURE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/IGames
    ${CMAKE_CURRENT_SOURCE_DIR}/src/IGames/MidiEditor
    ${CMAKE_CURRENT_SOURCE_DIR}/src/IGames/DJMode
    ${CMAKE_CURRENT_SOURCE_DIR}/src/IGames/GuitarVisualizer
    ${CMAKE_CURRENT_SOURCE_DIR}/src/GraphicsInformations
    ${CMAKE_CURRENT_SOURCE_DIR}/src/TranslationLayers
    ${CMAKE_CURRENT_SOURCE_DIR}/src/VST3Host
    ${VST3SDK_INCLUDE_DIR}
    ${VST3SDK_INCLUDE_DIR}/public.sdk/source/vst/hosting
    "${CMAKE_CURRENT_SOURCE_DIR}/src/RESEARCH PART/midifile/include"
)

# ==============================================================================
# --- 2. lepp.dll: THE product DLL -- the engine objects + the SDK layer.
# ==============================================================================
set(LEPP_SDK_SOURCES
    # lepp::Runtime: the hot-swappable slots (API / engine / input / layer /
    # game) + GraphicsInfo wiring.
    src/sdk/Runtime.h
    src/sdk/Runtime.cpp
    # Name -> factory registry, and the built-in components registered into it.
    src/sdk/ComponentRegistry.h
    src/sdk/ComponentRegistry.cpp
    src/sdk/RegisterComponents.cpp
    # The plain-C ABI (the public API of this DLL).
    src/sdk/lepp_sdk.h
    src/sdk/lepp_sdk.cpp
    src/sdk/lepp_sdk_internal.h
    src/sdk/lepp_sdk_ext.cpp
    src/sdk/lepp_sdk_devices.cpp
    src/sdk/lepp_sdk_studio.cpp
    # Component-DLL loading (lepp_plugin.h ABI).
    src/sdk/lepp_plugin.h
    src/sdk/PluginLoader.h
    src/sdk/PluginLoader.cpp
)
list(TRANSFORM LEPP_SDK_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
set(LEPP_SDK_SOURCES ${LEPP_SDK_SOURCES} PARENT_SCOPE)   # reused by the static test build (ab_render)
add_library(lepp SHARED ${LEPP_SDK_SOURCES})
# PRIVATE: the objects and their third-party libs (PortAudio, FFTW, VST3 SDK,
# ...) go INTO lepp.dll; consumers get only the headers (below), never the
# engine's own dependencies.
target_link_libraries(lepp PRIVATE lepp_core_objs)
# ...except the UI stack: the interface headers (IVisualizable/ImGuiPanel)
# carry inline ImGui/GLFW/OpenGL screen code, so every user of the headers
# links these too.
target_link_libraries(lepp PUBLIC imgui::imgui glfw OpenGL::GL)
target_include_directories(lepp PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/sdk
    $<TARGET_PROPERTY:lepp_core_objs,INTERFACE_INCLUDE_DIRECTORIES>)
# LEPP_SDK_BUILD: lepp_sdk.h's functions are exported (dllimport for users).
target_compile_definitions(lepp PRIVATE __WINDOWS_MM__ LEPP_BUILDING_CORE LEPP_SDK_BUILD)
# EXPORTS: only what is explicitly marked -- the plain-C API (lepp_sdk.h),
# the component-DLL ABI (lepp_plugin.h) and the two screen-frame functions
# component DLLs' screens call (ComponentLifetime.h). No C++ symbol leaves
# lepp.dll; every host, LEPP Control included, uses the C API.


# ==============================================================================
# --- 5. Example third-party component DLL (lepp_plugin.h ABI). Links only the
#     lepp.dll's import lib + headers -- exactly what an outside author uses.
# ==============================================================================
# Everything a component DLL needs, as one target: the interfaces + engine
# import lib + the UI stack the IVisualizable screens are built on.
add_library(lepp_plugin_sdk INTERFACE)
target_link_libraries(lepp_plugin_sdk INTERFACE lepp imgui::imgui glfw OpenGL::GL)

add_library(lepp_example_sine SHARED examples/sine_plugin/SinePlugin.cpp)
target_link_libraries(lepp_example_sine PRIVATE lepp_plugin_sdk)

# ==============================================================================
# --- 5b. lepp_fxui.exe: effect screens (amp, EQ) drawn with raylib. A separate
#     process per open screen -- raylib allows one window per process and must
#     not share one with the host's GLFW. lepp.dll starts it from its own folder
#     and talks to it over shared memory (src/SoundEffects/FxUi/FxUiShared.h).
#     lepp.dll does NOT link raylib.
# ==============================================================================
find_package(raylib CONFIG REQUIRED)
add_executable(lepp_fxui WIN32 tools/fxui/FxUiMain.cpp tools/fxui/FxUiShm.cpp)
target_include_directories(lepp_fxui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/SoundEffects/FxUi)
target_link_libraries(lepp_fxui PRIVATE raylib)
# WIN32 subsystem, but keep a plain main() entry point.
set_target_properties(lepp_fxui PROPERTIES LINK_FLAGS "/ENTRY:mainCRTStartup")
add_dependencies(lepp lepp_fxui)

# ==============================================================================
# --- 5c. lepp_midieditor.exe: the MIDI editor, drawn with raylib, one process per
#     open editor for the same reason as lepp_fxui. It owns the song and plays it
#     on its own timing thread; notes reach the engines over shared memory
#     (src/IGames/MidiEditor/MidiEdShared.h). midied_test checks the song core and
#     the Two Homes maths with no graphics.
# ==============================================================================
add_library(midied_core STATIC tools/midieditor/Doc.cpp tools/midieditor/Render.cpp)
target_include_directories(midied_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/Engines/SoundFont)
target_include_directories(midied_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/midieditor
    ${CMAKE_CURRENT_SOURCE_DIR}/src/IGames
    ${CMAKE_CURRENT_SOURCE_DIR}/src/IGames/MidiEditor)
target_link_libraries(midied_core PUBLIC nlohmann_json::nlohmann_json)
add_executable(midied_test tools/midieditor/CoreTest.cpp)
target_link_libraries(midied_test PRIVATE midied_core)
add_executable(lepp_midieditor WIN32
    tools/midieditor/Main.cpp tools/midieditor/Ui.cpp tools/midieditor/Timeline.cpp tools/midieditor/Channels.cpp
    tools/midieditor/Cube.cpp tools/midieditor/Paper.cpp tools/midieditor/Analysis.cpp tools/midieditor/Player.cpp tools/midieditor/Os.cpp)
target_link_libraries(lepp_midieditor PRIVATE midied_core raylib)
set_target_properties(lepp_midieditor PROPERTIES LINK_FLAGS "/ENTRY:mainCRTStartup")
add_dependencies(lepp lepp_midieditor)


# ==============================================================================
# --- 6. Package for projects built OUTSIDE this tree (e.g. LEPPF_GAME/):
#     find_package(lepp CONFIG PATHS <this build>/lepp-sdk/<Config>) gives an
#     imported lepp::lepp target -- headers, lepp.lib, and the UI deps the
#     interface headers need. Generated at build time with real paths.
# ==============================================================================
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/lepp-sdk/$<CONFIG>/leppConfig.cmake" CONTENT
"# Generated by LEPPDLL/CMakeLists.txt -- do not edit.
include(CMakeFindDependencyMacro)
# Engine source tree -- for projects that also want the bundled third-party
# sources (e.g. Craig Sapp's midifile), which lepp.dll does NOT export.
set(LEPP_SOURCE_DIR \"${CMAKE_CURRENT_SOURCE_DIR}\")
find_dependency(imgui CONFIG)
find_dependency(glfw3 CONFIG)
find_dependency(OpenGL)
if(NOT TARGET lepp::lepp)
  add_library(lepp::lepp SHARED IMPORTED)
  set_target_properties(lepp::lepp PROPERTIES
    IMPORTED_LOCATION \"$<TARGET_FILE:lepp>\"
    IMPORTED_IMPLIB \"$<TARGET_LINKER_FILE:lepp>\"
    INTERFACE_INCLUDE_DIRECTORIES \"$<TARGET_PROPERTY:lepp,INTERFACE_INCLUDE_DIRECTORIES>\"
    INTERFACE_LINK_LIBRARIES \"imgui::imgui;glfw;OpenGL::GL\")
endif()
")
