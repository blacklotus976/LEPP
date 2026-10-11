@echo off
REM Builds LEPPF (the QML piano visualizer) as a standalone LEPP component DLL:
REM   LEPPF_GAME\build\Release\leppf_game.dll  (+ qml\, Qt runtime, WebEngine)
REM It compiles against an existing AUDIO_ENGINE_CPP build (lepp.dll's CMake
REM package in <engine build>\lepp-sdk\). Build the engine first.
REM
REM   LEPP_BUILD_DIR   engine build folder   (default: ..\build_new)
REM   VCPKG_TOOLCHAIN  vcpkg toolchain file  (default: ..\vcpkg\...)
REM   QT_ROOT          Qt 6 msvc2022_64 kit  (default: C:\Qt\6.10.1\msvc2022_64)
setlocal
cd /d "%~dp0"
if not defined LEPP_BUILD_DIR  set "LEPP_BUILD_DIR=%~dp0..\build_new"
if not defined VCPKG_TOOLCHAIN set "VCPKG_TOOLCHAIN=%~dp0..\vcpkg\scripts\buildsystems\vcpkg.cmake"
if not defined QT_ROOT         set "QT_ROOT=C:/Qt/6.10.1/msvc2022_64"
set "CXX="
set "CC="

if not exist "%LEPP_BUILD_DIR%\lepp-sdk\Release\leppConfig.cmake" (
    echo [FATAL ERROR] lepp.dll package not found in "%LEPP_BUILD_DIR%\lepp-sdk\Release".
    echo               Build the engine first ^(..\build_engine.bat^) or set LEPP_BUILD_DIR.
    exit /b 1
)

echo.
echo --- 1. Configuring LEPPF_GAME ---
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -T "version=14.44" ^
    -DCMAKE_TOOLCHAIN_FILE="%VCPKG_TOOLCHAIN%" ^
    -DLEPP_BUILD_DIR="%LEPP_BUILD_DIR%" ^
    -DQT_ROOT="%QT_ROOT%"
if errorlevel 1 ( echo [FATAL ERROR] CMake config failed. & exit /b 1 )

echo.
echo --- 2. Building leppf_game.dll (+ deploying qml and the Qt runtime) ---
cmake --build build --config Release -- /m
if errorlevel 1 ( echo [FATAL ERROR] Build failed. & exit /b 1 )

echo.
echo ========================================================
if exist "build\Release\leppf_game.dll" (
    echo [READY] %~dp0build\Release\leppf_game.dll
    echo In LEPP Control: GAME -^> Browse DLL... -^> pick this file, name it once.
) else (
    echo [FAILED] leppf_game.dll was not produced.
)
echo ========================================================
endlocal
