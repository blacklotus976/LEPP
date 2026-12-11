# AUDIO_ENGINE_CPP/CMakeLists.txt -- LEPP: engine DLL + Control Panel
cmake_minimum_required(VERSION 3.10)
project(AudioEngineCore CXX)
# add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX)
add_compile_definitions(NOMINMAX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)

# Every target -- regardless of which CMakeLists.txt (top-level or a
# subdirectory's, e.g. src/sdk/) defines it -- lands its .exe/.dll/.lib in
# the SAME shared build/<Config>/ folder. Without this, CMake's default for
# a Visual Studio generator mirrors the SOURCE tree under the build tree
# (a target from src/sdk/CMakeLists.txt would default to
# build/src/sdk/<Config>/), which breaks Windows DLL loading the moment two
# targets that need to find each other at runtime (e.g. LEPP_ControlPanel.exe
# needing lepp_sdk.dll) live in different output folders. Must be set before
# any target is defined; every add_subdirectory() added by the ongoing SDK
# reorg inherits this automatically.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/$<CONFIG>)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/$<CONFIG>)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/$<CONFIG>)

# ── Speed: in Release, let MSVC auto-vectorise the hot DSP/matrix loops with AVX2
#    and use fast float math. This is the cheapest real "AVX" win — the EMA
#    matrix-exponential inner loops and the per-sample synthesis vectorise well.
#    (AVX2 = Haswell/2013+; dial back to /arch:AVX if you hit an illegal-instruction
#    crash on a very old CPU.)
if (MSVC)
    add_compile_options(
        $<$<CONFIG:Release>:/O2>
        $<$<CONFIG:Release>:/arch:AVX2>
        $<$<CONFIG:Release>:/fp:fast>
        /EHa)
endif()



# Find PortAudio installed via vcpkg
find_package(PortAudio CONFIG REQUIRED)
find_package(FFTW3 REQUIRED)
if (FFTW3_FOUND)
    message(STATUS "FFTW3 Found: ${FFTW3_LIBRARIES}")
else()
    message(FATAL_ERROR "FFTW3 not found. Please install the library.")
endif()

# --- nlohmann/json ---
find_package(nlohmann_json CONFIG REQUIRED)

# AmpEffect.cpp's amp panel renders with Dear ImGui + GLFW + OpenGL3
# (see ImGuiPanel.h / ImGuiAmpWidgets.h) instead of raw GDI, so AudioEngineCore
# itself needs these — they used to only be linked into VisualTest.exe, which
# is fine for VisualTest's own ImGui usage but leaves every symbol AmpEffect.obj
# needs unresolved when linking the DLL itself.
find_package(imgui CONFIG REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_package(OpenGL REQUIRED)

# ==============================================================================
# LEPPDLL      -> AudioEngineCore.dll + lepp_sdk.dll (+ example component DLL)
# LEPP_CONTROL -> LEPP_ControlPanel.exe (+ LEPPF game, LEPP_Demos.exe)
# ==============================================================================
add_subdirectory(LEPPDLL)
add_subdirectory(LEPP_CONTROL)

# ==============================================================================
# --- 4. ab_render: offline A/B audio regression + speed harness (tests/).
# ==============================================================================
add_executable(ab_render
    tests/ab_render.cpp
)
# The harness tests engine INTERNALS (C++ Runtime, registry, bridge...), which
# lepp.dll deliberately does not export -- so it compiles the engine in
# statically: same objects, same code, no DLL boundary.
target_sources(ab_render PRIVATE ${LEPP_SDK_SOURCES})
target_link_libraries(ab_render PRIVATE lepp_core_objs)
target_include_directories(ab_render PRIVATE ${CMAKE_SOURCE_DIR}/LEPPDLL/src/sdk)
target_compile_definitions(ab_render PRIVATE __WINDOWS_MM__ LEPP_BUILDING_CORE)

add_dependencies(ab_render lepp_example_sine)

# --- amp_bench: the guitar amp's latency, CPU and health at every sample rate.
add_executable(amp_bench tests/amp_bench.cpp)
target_sources(amp_bench PRIVATE ${LEPP_SDK_SOURCES})
target_link_libraries(amp_bench PRIVATE lepp_core_objs)
target_include_directories(amp_bench PRIVATE ${CMAKE_SOURCE_DIR}/LEPPDLL/src ${CMAKE_SOURCE_DIR}/LEPPDLL/src/sdk)
target_compile_definitions(amp_bench PRIVATE __WINDOWS_MM__ LEPP_BUILDING_CORE _USE_MATH_DEFINES)

# --- pedal_audit: every pedal's CPU and its maths against the textbook (tests/pedal_audit.cpp).
add_executable(pedal_audit tests/pedal_audit_v2.cpp)
target_sources(pedal_audit PRIVATE ${LEPP_SDK_SOURCES})
target_link_libraries(pedal_audit PRIVATE lepp_core_objs)
target_include_directories(pedal_audit PRIVATE ${CMAKE_SOURCE_DIR}/LEPPDLL/src ${CMAKE_SOURCE_DIR}/LEPPDLL/src/sdk)
target_compile_definitions(pedal_audit PRIVATE __WINDOWS_MM__ LEPP_BUILDING_CORE _USE_MATH_DEFINES)

# --- guitar_model_test: the headless Floyd guitar model on its own, measured from its audio.
add_executable(guitar_model_test tests/guitar_model_test.cpp LEPPDLL/src/Engines/GuitarSimulation/HeadlessFloydModel.cpp)
target_include_directories(guitar_model_test PRIVATE ${CMAKE_SOURCE_DIR}/LEPPDLL/src/Engines/GuitarSimulation)

# --- guitar_screen_test: GuitarStringEngine's 3D screen, driven through its own commands.
add_executable(guitar_screen_test tests/guitar_screen_test.cpp)
target_link_libraries(guitar_screen_test PRIVATE lepp_core_objs)
target_compile_definitions(guitar_screen_test PRIVATE __WINDOWS_MM__ LEPP_BUILDING_CORE)

# --- guitar_live_test: the fretboard input's live keyboard driving GuitarStringEngine.
add_executable(guitar_live_test tests/guitar_live_test.cpp)
target_link_libraries(guitar_live_test PRIVATE lepp_core_objs)
target_compile_definitions(guitar_live_test PRIVATE __WINDOWS_MM__ LEPP_BUILDING_CORE)

# --- recording_tests: looper, WAV formats, amp aliasing (tests/recording_tests.cpp)
add_executable(recording_tests tests/recording_tests.cpp)
target_link_libraries(recording_tests PRIVATE lepp_core_objs)
target_compile_definitions(recording_tests PRIVATE __WINDOWS_MM__ LEPP_BUILDING_CORE)
# The studio checks build mixers and take recorders on the stack (each holds a 160 KB note ring): 8 MB of it.
target_link_options(recording_tests PRIVATE /STACK:8388608)

# ── The LEPP icon (assets/branding): on the exe files, the windows and the taskbar ──
foreach(app LEPP_Studio LEPP_ControlPanel lepp_fxui lepp_midieditor)
    if(TARGET ${app})
        target_sources(${app} PRIVATE ${CMAKE_SOURCE_DIR}/assets/branding/lepp_icon.rc)
    endif()
endforeach()

# --- tuner_nsynth: the tuner against real guitar notes of known pitch (NSynth, not shipped: pass its folder)
add_executable(tuner_nsynth tests/tuner_nsynth.cpp)
target_include_directories(tuner_nsynth PRIVATE ${CMAKE_SOURCE_DIR}/LEPPDLL/src/SoundEffects ${CMAKE_SOURCE_DIR}/LEPPDLL/src ${CMAKE_SOURCE_DIR}/LEPPDLL/src/SoundEffects/GuitarAmp)
target_compile_definitions(tuner_nsynth PRIVATE _USE_MATH_DEFINES)

# --- lepp_pedals.dll: EVERY pedal (49), behind the plain C interface of LeppPedal.h. The amp (AmpEffect) has no pedal code
#     of its own any more: it loads lepp_pedals*.dll from its own folder at start. The amp and the cabinet stay in the amp.
#     pedal_dll_bench: each pedal through the DLL against the same code built in (identical? slower?).
# lepp_pedals.dll is only the front door (LeppCpuGate.cpp, plain SSE2 code that runs on any x64 CPU). It checks the CPU and
# loads one of two builds of the SAME pedal code from its folder: lepp_pedcore_avx2.dll (AVX2 + FMA: Intel 2013+, AMD 2015+)
# or lepp_pedcore_x64.dll (no AVX at all: any 64-bit CPU; SimdCompat.h stands in for the intrinsics). Two DLLs, not two
# files in one, so the linker can never mix an AVX2 copy of an inline function into the plain build.
set(LEPP_PEDAL_INC ${CMAKE_SOURCE_DIR}/LEPPDLL/src ${CMAKE_SOURCE_DIR}/LEPPDLL/src/SoundEffects ${CMAKE_SOURCE_DIR}/LEPPDLL/src/SoundEffects/GuitarAmp)
foreach(core avx2 x64)
    add_library(lepp_pedcore_${core} SHARED LEPPDLL/src/SoundEffects/PedalApi/LeppPedalsBuiltin.cpp
        # the RPM pedal's gas: a foot switch on the sound card's Line In, found by itself
        LEPPDLL/src/Recording/Footswitch.cpp LEPPDLL/src/Recording/PedalCaptureDevice.cpp)
    target_link_libraries(lepp_pedcore_${core} PRIVATE ole32)
    target_include_directories(lepp_pedcore_${core} PRIVATE ${LEPP_PEDAL_INC})
    target_compile_definitions(lepp_pedcore_${core} PRIVATE _USE_MATH_DEFINES)
endforeach()
add_library(lepp_pedals SHARED LEPPDLL/src/SoundEffects/PedalApi/LeppCpuGate.cpp)
target_include_directories(lepp_pedals PRIVATE ${LEPP_PEDAL_INC})
target_compile_definitions(lepp_pedals PRIVATE _CRT_SECURE_NO_WARNINGS)
if (MSVC)   # the last /arch wins: these two must never contain an AVX instruction
    target_compile_options(lepp_pedcore_x64 PRIVATE /arch:SSE2)
    target_link_options(lepp_pedcore_x64 PRIVATE /MAP)   # tests/tools/isa_scan_map.sh names every non-SSE2 instruction by function
    target_compile_options(lepp_pedals PRIVATE /arch:SSE2)
endif()
add_dependencies(lepp_pedals lepp_pedcore_avx2 lepp_pedcore_x64)
add_executable(pedal_dll_bench tests/pedal_dll_bench.cpp
    LEPPDLL/src/Recording/Footswitch.cpp LEPPDLL/src/Recording/PedalCaptureDevice.cpp)   # the built-in RPM pedal reads the foot switch too
target_link_libraries(pedal_dll_bench PRIVATE ole32)
target_include_directories(pedal_dll_bench PRIVATE ${CMAKE_SOURCE_DIR}/LEPPDLL/src ${CMAKE_SOURCE_DIR}/LEPPDLL/src/SoundEffects ${CMAKE_SOURCE_DIR}/LEPPDLL/src/SoundEffects/GuitarAmp)
target_compile_definitions(pedal_dll_bench PRIVATE _USE_MATH_DEFINES)
add_dependencies(pedal_dll_bench lepp_pedals)
# whatever runs the amp needs the pedals next to it
foreach(t lepp amp_bench pedal_audit recording_tests)
    if(TARGET ${t})
        add_dependencies(${t} lepp_pedals)
    endif()
endforeach()

# --- undertone_bench: can an undertone pedal (phase division per band) handle everything a guitar does? (tests/undertone_bench.cpp)
add_executable(undertone_bench tests/undertone_bench.cpp)
target_include_directories(undertone_bench PRIVATE ${CMAKE_SOURCE_DIR}/LEPPDLL/src ${CMAKE_SOURCE_DIR}/LEPPDLL/src/SoundEffects ${CMAKE_SOURCE_DIR}/LEPPDLL/src/SoundEffects/GuitarAmp)
target_compile_definitions(undertone_bench PRIVATE _USE_MATH_DEFINES)

# --- pa_micro: the physical power amp alone, timed (tests/pa_micro.cpp); compiles in seconds
add_executable(pa_micro tests/pa_micro.cpp)
target_include_directories(pa_micro PRIVATE ${CMAKE_SOURCE_DIR}/LEPPDLL/src ${CMAKE_SOURCE_DIR}/LEPPDLL/src/sdk)
target_compile_definitions(pa_micro PRIVATE _USE_MATH_DEFINES)
add_executable(muff_micro tests/muff_micro.cpp)
target_include_directories(muff_micro PRIVATE ${CMAKE_SOURCE_DIR}/LEPPDLL/src)

# --- the amp behind LeppAmp.h, built for each CPU: lepp_ampcore_avx2.dll (AVX2 + FMA) and lepp_ampcore_x64.dll (any x64),
#     and the front door lepp_amp.dll (plain SSE2) that checks the CPU and loads the best one. The VST3 calls only lepp_amp.dll.
set(LEPP_AMP_INC ${CMAKE_SOURCE_DIR}/LEPPDLL/src ${CMAKE_SOURCE_DIR}/LEPPDLL/src/Interfaces ${CMAKE_SOURCE_DIR}/LEPPDLL/src/SoundEffects
    ${CMAKE_SOURCE_DIR}/LEPPDLL/src/SoundEffects/GuitarAmp ${CMAKE_SOURCE_DIR}/LEPPDLL/src/SoundEffects/FxUi)
foreach(core avx2 x64)
    add_library(lepp_ampcore_${core} SHARED LEPPDLL/src/SoundEffects/GuitarAmp/AmpApi/LeppAmpCore.cpp LEPPDLL/src/SoundEffects/GuitarAmp/AmpApi/AmpCoreStubs.cpp
        LEPPDLL/src/SoundEffects/GuitarAmp/AmpEffect.cpp LEPPDLL/src/SoundEffects/CabinetEffect.cpp LEPPDLL/src/SoundEffects/FxUi/FxUiHost.cpp)
    target_include_directories(lepp_ampcore_${core} PRIVATE ${LEPP_AMP_INC})
    target_compile_definitions(lepp_ampcore_${core} PRIVATE _USE_MATH_DEFINES NOMINMAX LEPP_BUILDING_CORE)
    target_link_directories(lepp_ampcore_${core} PRIVATE "${CMAKE_SOURCE_DIR}/vcpkg/packages/fftw3_x64-windows/lib")
    target_link_libraries(lepp_ampcore_${core} PRIVATE imgui::imgui fftw3f opengl32)
endforeach()
add_library(lepp_amp SHARED LEPPDLL/src/SoundEffects/GuitarAmp/AmpApi/LeppAmpGate.cpp)
target_include_directories(lepp_amp PRIVATE ${LEPP_AMP_INC})
target_compile_definitions(lepp_amp PRIVATE _CRT_SECURE_NO_WARNINGS)
if (MSVC)   # the last /arch wins: the plain core and the front door never contain an AVX instruction
    target_compile_options(lepp_ampcore_x64 PRIVATE /arch:SSE2)
    target_compile_options(lepp_amp PRIVATE /arch:SSE2)
    target_link_options(lepp_ampcore_x64 PRIVATE /MAP)
endif()
add_dependencies(lepp_amp lepp_ampcore_avx2 lepp_ampcore_x64 lepp_pedals)
# the fitted speaker and mic voicings (data/voicings) go beside the amp's modules, where loadFittedVoicings reads them
add_custom_command(TARGET lepp_amp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/data/voicings/speakers" "$<TARGET_FILE_DIR:lepp_amp>/speakers"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/data/voicings/mics" "$<TARGET_FILE_DIR:lepp_amp>/mics")
# --- amp_core_check: the amp through lepp_amp.dll on this CPU (AVX2) and pretending an old one (LEPP_CPU_PRETEND_OLD=1):
#     same sound? what does each cost? (tests/amp_core_check.cpp). Plain x64 itself, like any host must be.
add_executable(amp_core_check tests/amp_core_check.cpp)
target_include_directories(amp_core_check PRIVATE ${LEPP_AMP_INC})
add_dependencies(amp_core_check lepp_amp)
if (MSVC)
    target_compile_options(amp_core_check PRIVATE /arch:SSE2)
endif()

# --- footswitch_probe: live check of the RPM pedal's gas (a foot switch on Line In)
add_executable(footswitch_probe tests/footswitch_probe.cpp LEPPDLL/src/Recording/Footswitch.cpp LEPPDLL/src/Recording/PedalCaptureDevice.cpp)
target_include_directories(footswitch_probe PRIVATE ${LEPP_PEDAL_INC} LEPPDLL/src/Recording LEPPDLL/src/SoundEffects/GuitarAmp)
target_compile_definitions(footswitch_probe PRIVATE _USE_MATH_DEFINES)
target_link_libraries(footswitch_probe PRIVATE ole32)
