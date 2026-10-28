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
} // namespace os
