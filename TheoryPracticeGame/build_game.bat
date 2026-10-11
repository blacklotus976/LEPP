@echo off
REM Builds theory_practice.dll as a standalone LEPP component.
setlocal
cd /d "%~dp0"
if not defined LEPP_BUILD_DIR  set "LEPP_BUILD_DIR=%~dp0..\build_new"
if not defined VCPKG_TOOLCHAIN set "VCPKG_TOOLCHAIN=%~dp0..\vcpkg\scripts\buildsystems\vcpkg.cmake"
set "CXX="
set "CC="

if not exist "%LEPP_BUILD_DIR%\lepp-sdk\Release\leppConfig.cmake" (
    echo [FATAL] lepp.dll package not found in "%LEPP_BUILD_DIR%\lepp-sdk\Release".
    echo         Build the engine first ^(..\build_engine.bat^) or set LEPP_BUILD_DIR.
    exit /b 1
)

echo.
echo --- 1. Configuring TheoryPracticeGame ---
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -T "version=14.44" ^
    -DCMAKE_TOOLCHAIN_FILE="%VCPKG_TOOLCHAIN%" ^
    -DLEPP_BUILD_DIR="%LEPP_BUILD_DIR%"
if errorlevel 1 ( echo [FATAL] CMake config failed. & exit /b 1 )

echo.
echo --- 2. Building theory_practice.dll ---
cmake --build build --config Release -- /m
if errorlevel 1 ( echo [FATAL] Build failed. & exit /b 1 )

echo.
echo ========================================================
if exist "build\Release\theory_practice.dll" (
    echo [READY] %~dp0build\Release\theory_practice.dll
    echo In LEPP Control: GAME -^> Browse DLL... -^> pick this file.
) else (
    echo [FAILED] theory_practice.dll not produced.
)
echo ========================================================
endlocal