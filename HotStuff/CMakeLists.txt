# HotStuff -- a physical mouth for the guitar (LEPP sound-effect component DLL)
cmake_minimum_required(VERSION 3.21)
project(HotStuff CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)
add_compile_definitions(NOMINMAX _USE_MATH_DEFINES)
if (MSVC)
    # Same flags as the LEPP engine: AVX2 + fast float in Release.
    add_compile_options($<$<CONFIG:Release>:/O2> $<$<CONFIG:Release>:/arch:AVX2> $<$<CONFIG:Release>:/fp:fast> /EHa /W3 /utf-8)
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/$<CONFIG>)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/$<CONFIG>)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/$<CONFIG>)

# ── 1. The physics core: pure C++, no dependencies ───────────────────────────
file(GLOB HOTSTUFF_CORE_SRC CONFIGURE_DEPENDS core/src/*.cpp core/include/hotstuff/*.h)
add_library(hotstuff_core STATIC ${HOTSTUFF_CORE_SRC})
target_include_directories(hotstuff_core PUBLIC core/include)

# ── 2. Tests + tools (no LEPP needed) ────────────────────────────────────────
add_executable(hotstuff_tests tests/test_main.cpp)
target_link_libraries(hotstuff_tests PRIVATE hotstuff_core)
target_compile_definitions(hotstuff_tests PRIVATE HOTSTUFF_EVENTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/events")
add_executable(hotstuff_probe tools/probe.cpp)
add_executable(hotstuff_calibrate tools/calibrate.cpp)
target_link_libraries(hotstuff_calibrate PRIVATE hotstuff_core)
target_link_libraries(hotstuff_probe PRIVATE hotstuff_core)
if (EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tools/render.cpp)
    add_executable(hotstuff_render tools/render.cpp)
    target_link_libraries(hotstuff_render PRIVATE hotstuff_core)
endif()

# ── 3. The LEPP component DLL ────────────────────────────────────────────────
option(HOTSTUFF_BUILD_PLUGIN "Build hotstuff.dll for LEPP" ON)
set(LEPP_BUILD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../build_new" CACHE PATH
    "AUDIO_ENGINE_CPP build folder (contains lepp-sdk/<Config>/leppConfig.cmake)")
if (HOTSTUFF_BUILD_PLUGIN)
    find_package(lepp CONFIG REQUIRED PATHS "${LEPP_BUILD_DIR}/lepp-sdk/Release" NO_DEFAULT_PATH)
    add_library(hotstuff SHARED plugin/HotStuffPlugin.cpp plugin/MouthView.h plugin/MouthView.cpp plugin/Mouth3D.h plugin/Mouth3D.cpp plugin/MouthBody.h plugin/MouthBody.cpp)
    target_link_libraries(hotstuff PRIVATE hotstuff_core lepp::lepp)
    find_package(OpenMP)
    if (OpenMP_CXX_FOUND)
        target_link_libraries(hotstuff PRIVATE OpenMP::OpenMP_CXX)
    endif()
    add_executable(hotstuff_plugin_smoke tools/plugin_smoke.cpp)
    target_link_libraries(hotstuff_plugin_smoke PRIVATE lepp::lepp)
    add_executable(hotstuff_ui_preview tools/ui_preview.cpp)
    target_link_libraries(hotstuff_ui_preview PRIVATE lepp::lepp)
    # Example events ship next to the DLL.
    add_custom_command(TARGET hotstuff POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/events" "$<TARGET_FILE_DIR:hotstuff>/hotstuff_events"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:hotstuff>/hotstuff_assets")
endif()

enable_testing()
add_test(NAME hotstuff_tests COMMAND hotstuff_tests)
add_executable(hs_dbg tools/dbg_modea.cpp plugin/MouthAsset.cpp)
target_link_libraries(hs_dbg PRIVATE hotstuff_core)
# The physical mouth: soft-tissue solver check (no GL needed).
find_package(OpenMP)
add_executable(body_check tools/body_check.cpp plugin/MouthBody.cpp)
target_link_libraries(body_check PRIVATE hotstuff_core)
if (OpenMP_CXX_FOUND)
    target_link_libraries(body_check PRIVATE OpenMP::OpenMP_CXX)
endif()
