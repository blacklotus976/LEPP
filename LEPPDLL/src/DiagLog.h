// DiagLog.h
// Minimal shared append-only diagnostic logger for tracking down the guitar
// capture -> amp noise issue with real evidence instead of guesswork. Cheap
// enough to call a few times a second (opens/appends/closes the file each
// call) — never called per-sample, only from the periodic diagnostic blocks
// in GuitarInputCaptureMode::onCapture() and AmpEffect::process().
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fstream>
#include <mutex>
#include <string>
#include <chrono>

inline std::string diagLogPath() {
    char path[MAX_PATH]; GetTempPathA(MAX_PATH, path);
    return std::string(path) + "LEPP_diag_log.txt";
}

inline void diagLog(const std::string& tag, const std::string& msg) {
    static std::mutex m;
    std::lock_guard<std::mutex> lk(m);
    std::ofstream o(diagLogPath(), std::ios::app);
    if (!o.is_open()) return;
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    o << ms << " [" << tag << "] " << msg << "\n";
}
