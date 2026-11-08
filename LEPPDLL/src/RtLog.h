// RtLog.h
// Messages from the audio thread. Console writes can block for as long as the
// console likes (selecting text in its window pauses them), so code that can
// run inside a render posts here instead: a fixed ring, no lock, no allocation.
// A normal thread prints them (rtlog::drain, from Runtime::flushPendingDestroy).
// If nobody drains in time the newest message is dropped and only counted.
#pragma once
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iostream>

namespace rtlog {

constexpr int kSlots = 64;
struct Slot { std::atomic<bool> full{false}; char text[160]; };
inline Slot g_slots[kSlots];
inline std::atomic<unsigned> g_write{0};
inline std::atomic<unsigned> g_dropped{0};

// Any thread, never blocks. `arg` is optional text appended to `what`.
inline void post(const char* what, const char* arg = nullptr) {
    Slot& s = g_slots[g_write.fetch_add(1, std::memory_order_relaxed) % kSlots];
    if (s.full.load(std::memory_order_acquire)) { g_dropped.fetch_add(1, std::memory_order_relaxed); return; }
    snprintf(s.text, sizeof(s.text), "%s%s", what, arg ? arg : "");
    s.full.store(true, std::memory_order_release);
}

// Normal thread only.
inline void drain() {
    for (Slot& s : g_slots) {
        if (!s.full.load(std::memory_order_acquire)) continue;
        std::cerr << s.text << std::endl;
        s.full.store(false, std::memory_order_release);
    }
    if (const unsigned d = g_dropped.exchange(0, std::memory_order_relaxed))
        std::cerr << "[rtlog] " << d << " more audio-thread message(s) dropped" << std::endl;
}

} // namespace rtlog
