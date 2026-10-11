@echo off
setlocal
cd /d "%~dp0"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -vcvars_ver=14.44 >nul 2>&1
if not exist out mkdir out
taskkill /f /im debug_detect.exe >nul 2>&1
cl /nologo /std:c++20 /O2 /EHsc /fp:fast /W3 /DWR_DEBUG_DETECT /I..\src debug_detect.cpp ..\src\Theory.cpp ..\src\PolyPitch.cpp /Fo:out\ /Fe:out\debug_detect.exe
endlocal
