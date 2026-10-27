@echo off
REM Builds everything into build\Release: lepp.dll (the engine), LEPP Control,
REM the example component DLL, the test harness, and the legacy demos.
REM vcpkg is expected next to this script (vcpkg\); override VCPKG_TOOLCHAIN
REM before running to use another install.
if not defined VCPKG_TOOLCHAIN set "VCPKG_TOOLCHAIN=%~dp0vcpkg\scripts\buildsystems\vcpkg.cmake"
set "BUILD_DIR=build"

REM This machine has multiple MSVC toolsets installed and two of them
REM (14.40.33807, 14.42.34433) have a broken/empty lib\x64 (missing
REM MSVCRTD.lib), which the VS-generator's default toolset selection can
REM pick and fail to link. -T version=14.44 pins the one complete toolset.
set "CXX="
set "CC="

cd /d "%~dp0"

REM cmake is not on PATH outside a "Developer Command Prompt": fall back to
REM the copy Visual Studio 2022 ships (any edition).
where cmake >nul 2>nul
if %ERRORLEVEL% NEQ 0 (
    for %%E in (Community Professional Enterprise BuildTools) do (
        if exist "C:\Program Files\Microsoft Visual Studio\2022\%%E\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" (
            set "PATH=C:\Program Files\Microsoft Visual Studio\2022\%%E\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"
        )
    )
)
where cmake >nul 2>nul
if %ERRORLEVEL% NEQ 0 ( echo [FATAL ERROR] cmake not found. Install CMake or Visual Studio 2022's "C++ CMake tools". & goto :eof )

echo.
echo --- 1. Cleaning previous build directory (%BUILD_DIR%) ---
if exist %BUILD_DIR% ( rd /s /q %BUILD_DIR% )
mkdir %BUILD_DIR%
cd %BUILD_DIR%

echo.
echo --- 2. Running CMake Configuration ---
cmake .. -G "Visual Studio 17 2022" -A x64 -T "version=14.44" -DCMAKE_TOOLCHAIN_FILE="%VCPKG_TOOLCHAIN%"
IF %ERRORLEVEL% NEQ 0 ( echo [FATAL ERROR] CMake config failed. & goto :eof )

echo.
echo --- 3. Building everything (lepp.dll, LEPP Control, examples, tests, legacy demos) ---
cmake --build . --config Release -- /m
IF %ERRORLEVEL% NEQ 0 ( echo [FATAL ERROR] Build failed. & cd .. & goto :eof )

cd ..

echo.
echo --- 4. Deploying Dependencies (DLLs) to Release folder ---
set "VCPKG_BIN=vcpkg\installed\x64-windows\bin"

if exist "%VCPKG_BIN%\portaudio.dll" copy /Y "%VCPKG_BIN%\portaudio.dll" "build\Release\"
if exist "%VCPKG_BIN%\fftw3.dll" copy /Y "%VCPKG_BIN%\fftw3.dll" "build\Release\"
if exist "%VCPKG_BIN%\fftw3f.dll" copy /Y "%VCPKG_BIN%\fftw3f.dll" "build\Release\"
if exist "%VCPKG_BIN%\glfw3.dll" copy /Y "%VCPKG_BIN%\glfw3.dll" "build\Release\"
if exist "%VCPKG_BIN%\raylib.dll" copy /Y "%VCPKG_BIN%\raylib.dll" "build\Release\"

if exist "config.json" copy /Y "config.json" "build\Release\"
if exist "LEPPDLL\src\apiconfig.json" copy /Y "LEPPDLL\src\apiconfig.json" "build\Release\"

echo.
echo --- 5. Deploying Microsoft VC++ Runtime DLLs (App-Local) ---
set "MSVC_REDIST_DIR=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Redist\MSVC\v143\x64\Microsoft.VC143.CRT"

if exist "%MSVC_REDIST_DIR%" (
    copy /Y "%MSVC_REDIST_DIR%\msvcp140*.dll" "build\Release\"
    copy /Y "%MSVC_REDIST_DIR%\vcruntime140*.dll" "build\Release\"
    copy /Y "%MSVC_REDIST_DIR%\concrt140.dll" "build\Release\"
    echo [SUCCESS] Copied Microsoft Runtime DLLs.
) else (
    echo [WARNING] Could not find MSVC Redist folder.
)

echo.
echo ========================================================
echo STATUS SUMMARY:
echo ========================================================

if exist "build\Release\lepp.dll" (
    echo 0. Engine DLL:                 [READY] build\Release\lepp.dll
) else (
    echo 0. Engine DLL:                 [FAILED]
)

if exist "build\Release\LEPP_ControlPanel.exe" (
    echo 1. LEPP Control:               [READY] build\Release\LEPP_ControlPanel.exe
) else (
    echo 1. LEPP Control:               [FAILED]
)

if exist "build\Release\lepp_example_sine.dll" (
    echo 2. Example component DLL:      [READY] build\Release\lepp_example_sine.dll
) else (
    echo 2. Example component DLL:      [FAILED]
)

if exist "build\Release\LEPP_Demos.exe" (
    echo 3. Legacy demos:               [READY] build\Release\LEPP_Demos.exe
) else (
    echo 3. Legacy demos:               [FAILED]
)

echo --------------------------------------------------------
