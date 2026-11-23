// WinOs.h -- the few Win32 things LEPP Studio needs (file dialogs, the
// Recycle Bin, locating lepp.dll). Kept apart from raylib: <windows.h> and
// raylib.h both define Rectangle, DrawText, CloseWindow... and cannot meet in
// one translation unit.
#pragma once
#include <string>
#include <vector>

namespace os {
std::string exeDir();
// Loads lepp.dll (delay-loaded) from the folder saved in lepp_control.json,
// asking the user to point at it if it moved. false = the user gave up.
bool ensureEngineDll(const std::string& exeDir);
std::string openFile(const char* filter, const char* title);   // filter: "WAV audio (*.wav)\0*.wav\0"
std::string saveFile(const std::string& suggested, const char* filter, const char* defExt, const char* title);
std::string pickFolder(const char* title);
void openInExplorer(const std::string& path);
bool recycle(const std::vector<std::string>& paths);           // to the Recycle Bin (recoverable)
bool fileExists(const std::string& path);
std::string timestamp();                                       // YYYYmmdd_HHMMSS
size_t processMemoryBytes();

// The Memory page: one snapshot of the computer and of LEPP (cheap; sampled once a second).
struct MemStats {
    unsigned long long sysTotal = 0, sysUsed = 0;        // physical RAM of the computer
    unsigned long long lepWorking = 0, lepPrivate = 0;   // this process: in RAM now / committed by it
    unsigned long long lepPeak = 0;                      // the most it has ever had in RAM
    unsigned long long screensWorking = 0; int screens = 0;   // lepp_fxui.exe screens it started
    unsigned long long gpuUsed = 0, gpuBudget = 0;       // this process's graphics memory on the main adapter
    unsigned long long gpuShared = 0;                    // ...and in shared (system) memory
    double cpuPercent = 0;                               // the whole process, % of the whole computer
    int cores = 1;
    unsigned handles = 0, threads = 0;
    std::string gpuName;
};
MemStats sampleMemory();

// LEPP is built for AVX2 (Intel Haswell 2013+, AMD Ryzen / Excavator 2015+).
// On an older processor this shows a clear message instead of a silent crash.
bool cpuSupported();
void fatalBox(const char* message);   // a plain Windows message box
} // namespace os
