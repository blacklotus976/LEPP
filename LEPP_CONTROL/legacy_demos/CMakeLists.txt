# LEPP_CONTROL/legacy_demos/CMakeLists.txt
# The original demo app (LEPP_Demos.exe = GameEngine + ImGui VisualTest) and
# the legacy AudioEngineCore.dll it loads. Kept working, kept separate: the
# product is lepp.dll (LEPPDLL/) + LEPP Control. This DLL links the SAME
# engine objects as lepp.dll plus the old GameEngine and its C exports.
add_library(AudioEngineCore SHARED
    LegacyDemoEngine/GameEngine.h
    LegacyDemoEngine/GameEngine.cpp
    LegacyDemoEngine/DJMode.h
    LegacyDemoEngine/LegacyExports.cpp
    LegacyDemoEngine/AudioEngineCore.h
)
target_link_libraries(AudioEngineCore PRIVATE lepp_core_objs)
target_include_directories(AudioEngineCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/LegacyDemoEngine
    $<TARGET_PROPERTY:lepp_core_objs,INTERFACE_INCLUDE_DIRECTORIES>)
target_compile_definitions(AudioEngineCore PRIVATE __WINDOWS_MM__ LEPP_BUILDING_CORE)
set_target_properties(AudioEngineCore PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

# ==============================================================================
# --- 2. Demo executable: current GameEngine + ImGui VisualTest, unchanged
#     behaviourally. Kept alive as a separate build so existing demos still
#     work while the new control-panel app (added later) is built alongside it.
# ==============================================================================
add_executable(LEPP_Demos
    VisualTest.cpp
)

target_link_libraries(LEPP_Demos PRIVATE
    portaudio
    AudioEngineCore
    imgui::imgui
    glfw
    OpenGL::GL
)

target_include_directories(LEPP_Demos PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# The legacy demo reads a few config globals straight from its DLL.
target_compile_definitions(LEPP_Demos PRIVATE LEPP_IMPORT_CORE_DATA)

# Auto-copy runtime DLLs + config next to LEPP_Demos.exe after each build
add_custom_command(TARGET LEPP_Demos POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:glfw>
        "$<TARGET_FILE_DIR:LEPP_Demos>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/LEPPDLL/src/apiconfig.json"
        "$<TARGET_FILE_DIR:LEPP_Demos>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/config.json"
        "$<TARGET_FILE_DIR:LEPP_Demos>"
)

