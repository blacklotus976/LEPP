# LEPP_CONTROL/CMakeLists.txt
# LEPP Control Panel -- the reference host built on lepp.dll -- plus the
# legacy LEPP_Demos harness (legacy_demos/). No Qt here: the QML game (LEPPF)
# is its own project (../LEPPF_GAME) and is loaded at runtime as a component
# DLL through GAME -> "Browse DLL...".

add_subdirectory(legacy_demos)

# ==============================================================================
# --- LEPP Control Panel: owns its slots through lepp::Runtime / lepp.dll.
# ==============================================================================
add_executable(LEPP_ControlPanel
    src/ControlPanelMain.cpp
    src/ControlPanel/ControlPanel.h
    src/ControlPanel/ControlPanel.cpp
    src/ControlPanel/ControlPanelRecorder.cpp
    src/ControlPanel/ControlPanelGroups.cpp
    src/ControlPanel/ControlConfig.h
)

target_link_libraries(LEPP_ControlPanel PRIVATE
    lepp
    imgui::imgui
    glfw
    OpenGL::GL
    nlohmann_json::nlohmann_json
    comdlg32
    delayimp
)
# lepp.dll is DELAY-loaded: the exe starts without it, and ControlPanelMain.cpp
# loads it from the folder saved in lepp_control.json (asking the user to
# point at lepp.dll if it moved) before any engine code runs. Requires that
# the exe imports no DATA symbols from it.
target_link_options(LEPP_ControlPanel PRIVATE /DELAYLOAD:lepp.dll)

target_include_directories(LEPP_ControlPanel PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ControlPanel
)

# Auto-copy runtime DLLs + config next to LEPP_ControlPanel.exe after each build
add_custom_command(TARGET LEPP_ControlPanel POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:glfw>
        "$<TARGET_FILE_DIR:LEPP_ControlPanel>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/LEPPDLL/src/apiconfig.json"
        "$<TARGET_FILE_DIR:LEPP_ControlPanel>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/config.json"
        "$<TARGET_FILE_DIR:LEPP_ControlPanel>"
)

# ==============================================================================
# --- LEPP Studio: the same control panel rewritten on raylib (LEPP_Studio.exe).
#     Built on lepp.dll's C API only, like LEPP_ControlPanel; both ship.
# ==============================================================================
find_package(raylib CONFIG REQUIRED)
add_executable(LEPP_Studio
    src/Studio/StudioMain.cpp
    src/Studio/StudioApp.h
    src/Studio/StudioApp.cpp
    src/Studio/Ui.h
    src/Studio/Ui.cpp
    src/Studio/WinOs.h
    src/Studio/WinOs.cpp
)
target_link_libraries(LEPP_Studio PRIVATE lepp raylib nlohmann_json::nlohmann_json comdlg32 shell32 ole32 psapi delayimp)
target_link_options(LEPP_Studio PRIVATE /DELAYLOAD:lepp.dll)
# The window and UI need no AVX, and main() + the static initialisers run BEFORE the CPU check: built for plain x64
# (SSE2), so an old CPU gets the "needs AVX2" message instead of a crash. lepp.dll (AVX2) loads only after the check.
if (MSVC)
    target_compile_options(LEPP_Studio PRIVATE /arch:SSE2)
endif()
target_include_directories(LEPP_Studio PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Studio
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ControlPanel)

# --- lepp_soak.exe: the overnight hardware test (see tests/SOAK_TEST.md).
add_executable(lepp_soak src/Soak/SoakMain.cpp)
target_link_libraries(lepp_soak PRIVATE lepp)
