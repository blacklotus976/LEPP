@echo off
REM Headless unit tests for Theory / PolyPitch / GameLogic (no LEPP, no raylib).
setlocal
cd /d "%~dp0"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -vcvars_ver=14.44 >nul
taskkill /f /im selftest.exe >nul 2>&1
if not exist out mkdir out
cl /nologo /std:c++20 /O2 /EHsc /fp:fast /W3 /I..\src selftest.cpp ..\src\Theory.cpp ..\src\PolyPitch.cpp ..\src\GameLogic.cpp /Fo:out\ /Fe:out\selftest.exe
if errorlevel 1 exit /b 1
out\selftest.exe
endlocal
