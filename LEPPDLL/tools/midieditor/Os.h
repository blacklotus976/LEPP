// Os.h -- the Windows things the editor needs, kept apart from raylib (<windows.h>
// and raylib.h both define Rectangle, DrawText, CloseWindow...).
#pragma once
#include <vector>
#include "MidiEdShared.h"
#include <string>
#include <vector>

namespace os {
medlink::Shared* openLink(const char* name);
void notifyLink(medlink::Shared* s);          // wake the host: notes are waiting
bool parentAlive(unsigned long pid);
void highResTimer(bool on);
void raiseThreadPriority();
void sleepMs(int ms);
bool writeMp3(const std::string& path, const std::vector<short>& stereoPcm, int rate, std::string& err);   // the encoder built into Windows
void revealFile(const std::string& path);   // Explorer, with the file selected
void openDocument(const std::string& path);
std::string openFile(const char* filter, const char* title);    // UTF-8 path, "" = cancelled
std::string saveFile(const std::string& suggested, const char* filter, const char* defExt, const char* title);
bool fileExists(const std::string& path);
void removeFile(const std::string& path);
long long fileTime(const std::string& path);
int monitorWorkWidth();
} // namespace os
