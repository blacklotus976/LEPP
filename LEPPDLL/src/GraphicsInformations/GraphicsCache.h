// GraphicsCache.h
// A standalone byte-blob ring cache: push(bytes), readSince(seq). Evicts the
// oldest entry whenever EITHER budget is exceeded -- total size (setMaxKB)
// or age (setMaxSeconds) -- whichever trips first. Owned by one
// IGraphicsInfo; never touched directly by the real-time audio/note thread
// (only that IGraphicsInfo's own worker thread calls push(), from
// onRecord()). Reads (readSince/lastSeq) are safe from any thread (UI,
// DLL-exported reader, etc.) -- guarded by the same mutex.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

class GraphicsCache {
public:
    GraphicsCache() : m_slots(kRingSlots) {}
    ~GraphicsCache() = default;
    GraphicsCache(const GraphicsCache&) = delete;
    GraphicsCache& operator=(const GraphicsCache&) = delete;

    void setMaxSeconds(float s) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_maxSeconds = (s < 0.5f) ? 0.5f : (s > 60.0f ? 60.0f : s);
    }
    void setMaxKB(uint32_t kb) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_maxKb = (kb < 16) ? 16 : (kb > 32768 ? 32768 : kb);
    }

    void push(const void* data, size_t size) {
        if (!data || size == 0 || size > kSlotBytes) return;
        // try_lock, not a blocking lock: this runs on the graphics worker
        // thread, never the real-time audio thread, but a reader (UI/DLL)
        // holding the lock for a readSince() copy should never stall a
        // push -- losing one sample here is harmless, blocking wouldn't be.
        std::unique_lock<std::mutex> lk(m_mutex, std::try_to_lock);
        if (!lk.owns_lock()) return;

        if (m_count == kRingSlots) { m_readIdx = (m_readIdx + 1) % kRingSlots; --m_count; }

        Slot& s = m_slots[m_writeIdx];
        s.seq   = ++m_counter;
        s.tsUs  = std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
        s.bytes = static_cast<uint32_t>(size);
        std::memcpy(s.payload, data, size);
        m_writeIdx = (m_writeIdx + 1) % kRingSlots;
        ++m_count;

        size_t   maxSlots = (static_cast<size_t>(m_maxKb) * 1024) / sizeof(Slot);
        if (maxSlots == 0) maxSlots = 1;
        uint64_t maxAgeUs = static_cast<uint64_t>(m_maxSeconds * 1'000'000.0f);
        while (m_count > 0) {
            const Slot& old = m_slots[m_readIdx];
            if (m_count <= maxSlots && (s.tsUs - old.tsUs) <= maxAgeUs) break;
            m_readIdx = (m_readIdx + 1) % kRingSlots;
            --m_count;
        }
    }

    struct Blob {
        const void* data               = nullptr;
        size_t      totalBytes         = 0;
        size_t      entryCount         = 0;
        uint64_t    oldestAvailableSeq = 0;
        uint64_t    newestSeq          = 0;
        uint64_t    requestedSinceSeq  = 0;
    };
    // Returns entries with seq > sinceSeq, packed as [seq:8][tsUs:8][bytes:4][payload...] each.
    // nullptr only if data==nullptr AND totalBytes==0 is meaningful to the
    // caller -- but this ALWAYS returns a valid Blob* (thread_local storage);
    // an empty cache just yields data=nullptr/totalBytes=0/entryCount=0. The
    // "return null" contract lives at the IGraphicsInfo/DLL layer (nullptr
    // there means "not on" or "no impl"), not here.
    const Blob* readSince(uint64_t sinceSeq) const {
        std::lock_guard<std::mutex> lk(m_mutex);
        thread_local std::vector<uint8_t> scratch;
        thread_local Blob blob;
        scratch.clear();
        size_t hits = 0;
        uint64_t oldest = (m_count > 0) ? m_slots[m_readIdx].seq : 0;
        for (size_t i = 0; i < m_count; ++i) {
            const Slot& s = m_slots[(m_readIdx + i) % kRingSlots];
            if (s.seq <= sinceSeq) continue;
            auto ap = [&](const void* p, size_t n) {
                scratch.insert(scratch.end(),
                    static_cast<const uint8_t*>(p),
                    static_cast<const uint8_t*>(p) + n);
            };
            ap(&s.seq, 8); ap(&s.tsUs, 8); ap(&s.bytes, 4);
            ap(s.payload, s.bytes);
            ++hits;
        }
        blob.data = scratch.empty() ? nullptr : scratch.data();
        blob.totalBytes = scratch.size();
        blob.entryCount = hits;
        blob.oldestAvailableSeq = oldest;
        blob.newestSeq = m_counter;
        blob.requestedSinceSeq = sinceSeq;
        return &blob;
    }
    uint64_t lastSeq() const { std::lock_guard<std::mutex> lk(m_mutex); return m_counter; }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_readIdx = m_writeIdx = m_count = 0;
    }

private:
    static constexpr size_t kSlotBytes = 512;
    static constexpr size_t kRingSlots = 4096;
    struct Slot {
        uint64_t seq   = 0;
        uint64_t tsUs  = 0;
        uint32_t bytes = 0;
        uint8_t  payload[kSlotBytes];
    };
    mutable std::mutex m_mutex;
    std::vector<Slot>  m_slots;
    size_t   m_readIdx = 0, m_writeIdx = 0, m_count = 0;
    uint64_t m_counter = 0;
    uint32_t m_maxKb = 512;
    float    m_maxSeconds = 8.0f;
};
