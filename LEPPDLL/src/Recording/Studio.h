// Studio.h
// The pieces the bridge borrows to behave like a small tracking studio:
//
//   GroupMix   : one mixer strip per ENGINE GROUP (the main engine is group 0,
//                every extra engine group has its own). Gain, pan, mute, solo,
//                peak meters, and the group's own stem writer for takes.
//   StemWriter : real-time-safe WAV writer (lock-free ring on the audio
//                thread, file I/O on its own thread) -- one per group stem.
//   Metronome  : click added AFTER the recording tap: you hear it, the take
//                does not contain it. Anchored to a frame, so a count-in lands
//                the take exactly on a downbeat.
//   TakePlayer : plays a finished take back through the output (after the
//                recording tap too), for auditioning takes.
//
// All of these are OWNED by the Runtime (they survive audio-API swaps) and only
// borrowed by the bridge, the same way the looper is. Every field the audio
// thread reads is atomic; nothing here allocates or locks on the audio thread.
#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "dr_wav.h"
#include "WavFormat.h"

namespace lepp_rec {

// ─────────────────────────────────────────────────────────────────────────────
class StemWriter {
public:
    StemWriter() = default;
    ~StemWriter() { stop(); }
    StemWriter(const StemWriter&) = delete;
    StemWriter& operator=(const StemWriter&) = delete;

    // UI/runtime thread. False if the file cannot be created.
    bool start(const std::string& path, SampleFormat fmt, int sampleRate) {
        stop();
        if (m_ring.empty()) m_ring.assign(kCapacity, 0.0f);
        drwav_data_format f = makeDrwavFormat(fmt, 2, sampleRate);
        if (!drwav_init_file_write(&m_wav, path.c_str(), &f, nullptr)) return false;
        m_conv.setFormat(fmt);
        m_path = path;
        m_write.store(0); m_read.store(0); m_dropped.store(0); m_frames.store(0);
        m_running.store(true, std::memory_order_release);
        m_thread = std::thread(&StemWriter::loop, this);
        m_active.store(true, std::memory_order_release);
        return true;
    }

    // Caller must make sure no audio block is still inside push() (the bridge
    // takes its engine mutex once before calling this). Flushes the tail.
    void stop() {
        if (!m_thread.joinable()) return;
        m_active.store(false, std::memory_order_release);
        m_running.store(false, std::memory_order_release);
        m_thread.join();
        drwav_uninit(&m_wav);
    }

    bool active() const { return m_active.load(std::memory_order_acquire); }
    const std::string& path() const { return m_path; }
    uint64_t frames() const { return m_frames.load(std::memory_order_relaxed); }

    // Audio thread: non-blocking; drops (and counts) if the writer is >10 s behind.
    void push(const float* interleaved, size_t frames) {
        if (!active() || frames == 0) return;
        const size_t n = frames * 2, cap = m_ring.size();
        const size_t w = m_write.load(std::memory_order_relaxed);
        if (n > cap - (w - m_read.load(std::memory_order_acquire))) { m_dropped.fetch_add(n); return; }
        for (size_t i = 0; i < n; ++i) m_ring[(w + i) & (cap - 1)] = interleaved[i];
        m_write.store(w + n, std::memory_order_release);
    }

private:
    static constexpr size_t kCapacity = 1u << 20;   // ~10 s of stereo at 48 kHz
    void loop() {
        std::vector<float> scratch;
        const size_t cap = m_ring.size();
        while (true) {
            const size_t w = m_write.load(std::memory_order_acquire);
            const size_t r = m_read.load(std::memory_order_relaxed);
            const size_t avail = w - r;
            if (avail == 0) {
                if (!m_running.load(std::memory_order_acquire)) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
                continue;
            }
            scratch.resize(avail);
            for (size_t i = 0; i < avail; ++i) scratch[i] = m_ring[(r + i) & (cap - 1)];
            m_read.store(r + avail, std::memory_order_release);
            m_frames.fetch_add(m_conv.write(&m_wav, scratch.data(), avail / 2, 2));
        }
    }

    std::vector<float> m_ring;
    std::atomic<size_t> m_write{0}, m_read{0};
    std::atomic<uint64_t> m_dropped{0}, m_frames{0};
    std::atomic<bool> m_running{false}, m_active{false};
    std::thread m_thread;
    drwav m_wav{};
    WavConverter m_conv;
    std::string m_path;
};

// ─────────────────────────────────────────────────────────────────────────────
struct GroupMix {
    std::atomic<float> gain{1.0f};      // linear, 0..2
    std::atomic<float> pan{0.0f};       // -1 (left) .. +1 (right)
    std::atomic<bool>  mute{false};
    std::atomic<bool>  solo{false};
    std::atomic<float> peakL{0.0f}, peakR{0.0f};   // post-fader, decays in the UI
    std::string name;                   // for stem file names ("guitar", "piano")
    StemWriter stem;                    // pre-fader, post-effects: the group's own track

    // Audio thread. `audible` = not muted and not silenced by another solo.
    void applyFader(float* buf, size_t frames, bool audible) {
        if (!audible) { std::memset(buf, 0, frames * 2 * sizeof(float)); return; }
        const float g = gain.load(std::memory_order_relaxed);
        const float p = std::clamp(pan.load(std::memory_order_relaxed), -1.0f, 1.0f);
        // Constant-power pan law, normalised so centre == unity.
        const float a = (p + 1.0f) * 0.78539816f;              // 0 .. pi/2
        const float gl = g * std::cos(a) * 1.41421356f, gr = g * std::sin(a) * 1.41421356f;
        float pl = 0.0f, pr = 0.0f;
        for (size_t i = 0; i < frames; ++i) {
            buf[2 * i]     *= gl; buf[2 * i + 1] *= gr;
            pl = std::max(pl, std::fabs(buf[2 * i])); pr = std::max(pr, std::fabs(buf[2 * i + 1]));
        }
        if (pl > peakL.load(std::memory_order_relaxed)) peakL.store(pl, std::memory_order_relaxed);
        if (pr > peakR.load(std::memory_order_relaxed)) peakR.store(pr, std::memory_order_relaxed);
    }
    // UI thread: read-and-decay so the meter falls back smoothly.
    float takePeak(int ch) {
        auto& a = ch == 0 ? peakL : peakR;
        const float v = a.load(std::memory_order_relaxed);
        a.store(v * 0.85f, std::memory_order_relaxed);
        return v;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
class Metronome {
public:
    std::atomic<bool>  enabled{false};
    std::atomic<float> bpm{100.0f};
    std::atomic<int>   beatsPerBar{4};
    std::atomic<float> gain{0.5f};
    std::atomic<long long> anchorFrame{0};   // a downbeat (beat 0 of a bar)
    std::atomic<int>   lastBeat{-1};          // beat-in-bar of the last block, -1 = off

    double framesPerBeat(int sr) const {
        return (double)sr * 60.0 / std::clamp((double)bpm.load(std::memory_order_relaxed), 20.0, 400.0);
    }

    // Audio thread: ADD the click to `buf` (stereo interleaved).
    void process(float* buf, size_t frames, long long blockStart, int sr) {
        const bool on = enabled.load(std::memory_order_relaxed);
        if (!on || sr <= 0) { lastBeat.store(-1, std::memory_order_relaxed); return; }
        const double fpb = framesPerBeat(sr);
        const int bpb = std::max(1, beatsPerBar.load(std::memory_order_relaxed));
        const long long anchor = anchorFrame.load(std::memory_order_relaxed);
        const float g = gain.load(std::memory_order_relaxed);
        const double clickLen = 0.035 * sr;
        for (size_t i = 0; i < frames; ++i) {
            const double t = (double)(blockStart + (long long)i - anchor);
            if (t < 0) continue;
            const long long beat = (long long)std::floor(t / fpb);
            const double inBeat = t - (double)beat * fpb;
            if (inBeat >= clickLen) continue;
            const bool down = (beat % bpb) == 0;
            const double f = down ? 1760.0 : 1180.0;
            const double env = std::exp(-inBeat / (0.006 * sr));
            const float s = (float)(std::sin(6.283185307 * f * inBeat / sr) * env) * g * (down ? 1.0f : 0.7f);
            buf[2 * i] += s; buf[2 * i + 1] += s;
        }
        const double tEnd = (double)(blockStart + (long long)frames - anchor);
        lastBeat.store(tEnd < 0 ? -1 : (int)((long long)std::floor(tEnd / fpb) % bpb), std::memory_order_relaxed);
    }
};

// ─────────────────────────────────────────────────────────────────────────────
class TakePlayer {
public:
    // UI thread: load a WAV (any format dr_wav reads) as stereo float.
    // Resamples by nearest-rate linear interpolation if it was made at another rate.
    bool load(const std::string& path, int outRate, std::string& err) {
        unsigned int ch = 0, sr = 0; drwav_uint64 n = 0;
        float* data = drwav_open_file_and_read_pcm_frames_f32(path.c_str(), &ch, &sr, &n, nullptr);
        if (!data) { err = "Could not read " + path; return false; }
        auto buf = std::make_shared<std::vector<float>>();
        const double ratio = (outRate > 0 && sr > 0) ? (double)sr / outRate : 1.0;
        const size_t outN = (size_t)((double)n / ratio);
        buf->resize(outN * 2);
        for (size_t i = 0; i < outN; ++i) {
            const double x = i * ratio; const size_t a = (size_t)x; const size_t b = std::min<size_t>(a + 1, (size_t)n - 1);
            const float fr = (float)(x - a);
            for (int c = 0; c < 2; ++c) {
                const unsigned cc = ch > 1 ? (unsigned)c : 0u;
                (*buf)[2 * i + c] = data[a * ch + cc] * (1 - fr) + data[b * ch + cc] * fr;
            }
        }
        drwav_free(data, nullptr);
        stop();
        std::lock_guard<std::mutex> lk(m_swap);
        m_retired.reset();            // freed HERE, never on the audio thread
        m_pending = std::move(buf);
        m_path = path;
        return true;
    }
    void play()  { m_pos.store(0); m_playing.store(true); }
    void stop()  { m_playing.store(false); }
    bool playing() const { return m_playing.load(); }
    long long position() const { return m_pos.load(); }
    long long length() const { std::lock_guard<std::mutex> lk(m_swap); auto b = m_pending ? m_pending : m_active; return b ? (long long)b->size() / 2 : 0; }
    void seek(long long f) { m_pos.store(std::max<long long>(0, f)); }
    std::string path() const { std::lock_guard<std::mutex> lk(m_swap); return m_path; }
    std::atomic<float> gain{1.0f};

    // Audio thread. try_lock only: a load in progress just skips one block.
    void process(float* buf, size_t frames) {
        if (m_swap.try_lock()) {
            if (m_pending) { m_retired = std::move(m_active); m_active = std::move(m_pending); }
            m_swap.unlock();
        }
        if (!m_playing.load(std::memory_order_relaxed) || !m_active) return;
        const auto& d = *m_active;
        const long long len = (long long)d.size() / 2;
        long long p = m_pos.load(std::memory_order_relaxed);
        const float g = gain.load(std::memory_order_relaxed);
        for (size_t i = 0; i < frames && p < len; ++i, ++p) {
            buf[2 * i] += d[2 * p] * g; buf[2 * i + 1] += d[2 * p + 1] * g;
        }
        m_pos.store(p, std::memory_order_relaxed);
        if (p >= len) m_playing.store(false, std::memory_order_relaxed);
    }

private:
    mutable std::mutex m_swap;
    std::shared_ptr<std::vector<float>> m_pending, m_active, m_retired;   // retired freed by the next load (UI thread)
    std::atomic<long long> m_pos{0};
    std::atomic<bool> m_playing{false};
    std::string m_path;
};

} // namespace lepp_rec
