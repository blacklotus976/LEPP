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
