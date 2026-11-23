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
