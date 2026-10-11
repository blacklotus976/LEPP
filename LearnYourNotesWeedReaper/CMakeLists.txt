# LearnYourNotesWeedReaper/CMakeLists.txt
# Builds weedreaper_game.dll: a LEPP component DLL (game + two GraphicsInfo
# implementations) drawn with raylib instead of Dear ImGui.
cmake_minimum_required(VERSION 3.21)
project(LearnYourNotesWeedReaper CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)
add_compile_definitions(NOMINMAX)
if (MSVC)
    add_compile_options(
        $<$<CONFIG:Release>:/O2>
        $<$<CONFIG:Release>:/fp:fast>
        $<$<CONFIG:Release>:/arch:AVX2>
        /EHa /utf-8)
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/$<CONFIG>)

# ── The LEPP engine SDK (same as the other game DLLs) ────────────────────
set(LEPP_BUILD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../build_new" CACHE PATH
    "Build folder of AUDIO_ENGINE_CPP (contains lepp-sdk/<Config>/leppConfig.cmake)")
find_package(lepp CONFIG REQUIRED PATHS "${LEPP_BUILD_DIR}/lepp-sdk/Release" NO_DEFAULT_PATH)

# ── Dependencies from the shared vcpkg install (no manifest: classic mode) ──
find_package(raylib CONFIG REQUIRED)
find_package(PortAudio CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

set(WR_LOGIC_SOURCES src/Theory.cpp src/PolyPitch.cpp src/GameLogic.cpp)

add_library(weedreaper_game SHARED
    src/PluginExport.cpp
    src/WeedReaperGame.cpp
    src/WeedReaperUi.cpp
    src/GameAudio.cpp
    ${WR_LOGIC_SOURCES}
)
target_include_directories(weedreaper_game PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
# raylib first: it exports names (CloseWindow, ShowCursor...) that user32 also has;
# the link order decides which one the game gets.
target_link_libraries(weedreaper_game PRIVATE
    raylib
    lepp::lepp
    portaudio
    nlohmann_json::nlohmann_json
)

# raylib.dll next to the game (the loader searches the DLL's own folder)
add_custom_command(TARGET weedreaper_game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:raylib>" "$<TARGET_FILE_DIR:weedreaper_game>/"
    COMMENT "Copying raylib.dll next to weedreaper_game.dll")

# the rendered reaper textures, next to the DLL (assets/reaper.png, assets/hand.png)
add_custom_command(TARGET weedreaper_game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:weedreaper_game>/assets"
    COMMENT "Copying the reaper renders next to weedreaper_game.dll")

# ── headless unit tests (rules + detector): no LEPP, no raylib ───────────
add_executable(weedreaper_selftest tests/selftest.cpp ${WR_LOGIC_SOURCES})
target_include_directories(weedreaper_selftest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/tests)
