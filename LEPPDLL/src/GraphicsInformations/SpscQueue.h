// SpscQueue.h
// Lock-free single-producer/single-consumer ring queue. Producer is
// GraphicsWireTap (runs on the real-time audio/note thread -- push() must
// never block); consumer is IGraphicsInfo's own worker thread. If push()
// fails (ring full -- the graphics thread fell behind), the record is just
// dropped; the tap never blocks and audio is never affected.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>

template<typename T, size_t N>
class SpscQueue {
    static_assert((N & (N - 1)) == 0, "N must be a power of two");
public:
    bool push(const T& x) {
        size_t w = m_write.load(std::memory_order_relaxed);
        size_t r = m_read.load(std::memory_order_acquire);
        if (w - r >= N) return false; // full -- drop, never block the caller
        m_buf[w & (N - 1)] = x;
        m_write.store(w + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& out) {
        size_t w = m_write.load(std::memory_order_acquire);
        size_t r = m_read.load(std::memory_order_relaxed);
        if (w == r) return false;
        out = m_buf[r & (N - 1)];
        m_read.store(r + 1, std::memory_order_release);
        return true;
    }
private:
    std::array<T, N>    m_buf{};
    std::atomic<size_t> m_write{0};
    std::atomic<size_t> m_read{0};
};
