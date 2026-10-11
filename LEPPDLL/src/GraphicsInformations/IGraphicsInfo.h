// IGraphicsInfo.h
// The "mother" interface every GraphicsInfo implementation (NoteEventsTap,
// WaveformTap, GuitarStringsTap) inherits. Owns the cache AND the graphics
// thread: start(queue) spawns a worker that pops TapRecords pushed by
// GraphicsWireTap and calls onRecord() -- the ONE thing an implementation
// overrides. onRecord() reads whichever TapRecord slots make sense for the
// engine it's bound to, builds its own small payload, and calls publish(),
// which stamps timing/size and pushes into the cache (see
// GraphicsCache.h). Nothing here knows about IMusicEngine at all -- that
// knowledge lives only in GraphicsWireTap.h.
//
// This object (and its thread) only exists while GRAPHICSINFO is on --
// ControlPanel constructs it (via gi::makeTap()) when the control panel's
// On checkbox goes true with a real implementation selected, and destroys
// it (joining the thread) the moment it goes off. Off costs nothing.
#pragma once
#include "GraphicsCache.h"
#include "TapRecord.h"
#include "SpscQueue.h"
#include <atomic>
#include <chrono>
#include <thread>

class IGraphicsInfo {
public:
    virtual ~IGraphicsInfo() {
        m_alive.store(false, std::memory_order_release);
        if (m_thread.joinable()) m_thread.join();
    }

    // Panel calls this once, right after construction, to hand over the
    // queue GraphicsWireTap is pushing into and start the worker.
    void start(SpscQueue<TapRecord, 512>* q) {
        m_queue = q;
        m_thread = std::thread([this]{ run(); });
    }

    // ── Cache surface -- panel + DLL export use these. ─────────────────────
    void setMaxKB(uint32_t kb)   { m_cache.setMaxKB(kb); }
    void setMaxSeconds(float s)  { m_cache.setMaxSeconds(s); }
    const GraphicsCache::Blob* readSince(uint64_t s) const { return m_cache.readSince(s); }
    uint64_t lastSeq() const     { return m_cache.lastSeq(); }
    void clearCache()            { m_cache.clear(); }

protected:
    // THE one method implementations override. Runs on the graphics thread
    // (never the audio/note thread). Reads whichever TapRecord positions
    // are meaningful for the engine this implementation is bound to; a
    // record shaped for a different engine should just fail this
    // implementation's own guard (e.g. "s0 empty -> not a note call") and
    // be silently ignored -- never throw, never assume a shape that isn't
    // there.
    virtual void onRecord(const TapRecord& r) = 0;

    struct Data { const void* ptr = nullptr; size_t size = 0; };
    void publish(const Data& d) { if (d.ptr && d.size) m_cache.push(d.ptr, d.size); }

private:
    void run() {
        TapRecord r;
        while (m_alive.load(std::memory_order_acquire)) {
            if (!m_queue || !m_queue->pop(r)) {
                std::this_thread::sleep_for(std::chrono::microseconds(200));
                continue;
            }
            onRecord(r);
        }
    }
    GraphicsCache               m_cache;
    SpscQueue<TapRecord, 512>*  m_queue = nullptr;
    std::thread                 m_thread;
    std::atomic<bool>           m_alive{true};
};
