@echo off
REM Builds weedreaper_game.dll -- Learn Your Notes WeedReaper, a LEPP game component.
setlocal
cd /d "%~dp0"
if not defined LEPP_BUILD_DIR  set "LEPP_BUILD_DIR=%~dp0..\build_new"
if not defined VCPKG_TOOLCHAIN set "VCPKG_TOOLCHAIN=%~dp0..\vcpkg\scripts\buildsystems\vcpkg.cmake"
set "CXX="
set "CC="

REM cmake / cl on the PATH? (a plain cmd window doesn't have them)
where cmake >nul 2>&1 || call "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -vcvars_ver=14.44 >nul 2>&1

if not exist "%LEPP_BUILD_DIR%\lepp-sdk\Release\leppConfig.cmake" (
    echo [FATAL] lepp.dll package not found in "%LEPP_BUILD_DIR%\lepp-sdk\Release".
    echo         Build the engine first ^(..\build_engine.bat^) or set LEPP_BUILD_DIR.
    exit /b 1
)

echo.
echo --- 1. Configuring LearnYourNotesWeedReaper ---
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -T "version=14.44" ^
    -DCMAKE_TOOLCHAIN_FILE="%VCPKG_TOOLCHAIN%" ^
    -DLEPP_BUILD_DIR="%LEPP_BUILD_DIR%"
if errorlevel 1 ( echo [FATAL] CMake config failed. & exit /b 1 )

echo.
echo --- 2. Building weedreaper_game.dll ---
cmake --build build --config Release -- /m
if errorlevel 1 ( echo [FATAL] Build failed. & exit /b 1 )

echo.
echo ========================================================
if exist "build\Release\weedreaper_game.dll" (
    echo [READY] %~dp0build\Release\weedreaper_game.dll
    echo In LEPP Control: GAME -^> Browse DLL... -^> pick this file.
) else (
    echo [FAILED] weedreaper_game.dll not produced.
)
echo ========================================================
endlocal
