# TheoryPracticeGame/CMakeLists.txt
cmake_minimum_required(VERSION 3.21)
project(TheoryPracticeGame CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)
add_compile_definitions(NOMINMAX)
if (MSVC)
    add_compile_options(
        $<$<CONFIG:Release>:/O2>
        $<$<CONFIG:Release>:/fp:fast>
        /EHa)
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/$<CONFIG>)

# ── The LEPP engine SDK ──────────────────────────────────────────────────
set(LEPP_BUILD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../build_new" CACHE PATH
    "Build folder of AUDIO_ENGINE_CPP (contains lepp-sdk/<Config>/leppConfig.cmake)")
find_package(lepp CONFIG REQUIRED PATHS "${LEPP_BUILD_DIR}/lepp-sdk/Release" NO_DEFAULT_PATH)

# ── Dependencies (via vcpkg manifest) ────────────────────────────────────
find_package(unofficial-sqlite3 CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_library(theory_practice SHARED
    src/PluginExport.cpp
    src/TheoryDatabase.cpp
    src/TheoryPracticeGame.cpp
)

target_include_directories(theory_practice PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_link_libraries(theory_practice PRIVATE
    lepp::lepp
    unofficial::sqlite3::sqlite3
    nlohmann_json::nlohmann_json
)

# Copy the DB next to the DLL so the plugin can find it automatically.
add_custom_command(TARGET theory_practice POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/theory_practice.db"
        "$<TARGET_FILE_DIR:theory_practice>/theory_practice.db"
    COMMENT "Copying theory_practice.db next to theory_practice.dll"
)