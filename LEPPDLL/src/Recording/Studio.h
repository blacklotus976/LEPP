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
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "dr_wav.h"
#include "WavFormat.h"
#include "ISoundEffect.h"

namespace lepp_rec {

class CardInput;

// ─────────────────────────────────────────────────────────────────────────────
// An effect chain the audio thread only reads. The UI swaps in a new list; the
// old one is freed on the UI thread, never on the audio thread.
class FxChain {
public:
    using List = std::vector<std::shared_ptr<ISoundEffect>>;
    void set(List list) {
        auto p = std::make_shared<List>(std::move(list));
        std::lock_guard<std::mutex> lk(m_m);
        m_retired.reset();
        m_pending = std::move(p);
        m_empty.store(m_pending->empty());
    }
    bool empty() const { return m_empty.load(std::memory_order_relaxed); }
    void process(float* buf, size_t frames) {   // audio thread
        if (m_m.try_lock()) {
            if (m_pending) { m_retired = std::move(m_active); m_active = std::move(m_pending); }
            m_m.unlock();
        }
        if (!m_active) return;
        if (m_reset.exchange(false, std::memory_order_relaxed)) for (auto& f : *m_active) f->reset();
        for (auto& f : *m_active) f->process(buf, frames);
    }
    void requestReset() { m_reset.store(true, std::memory_order_relaxed); }
private:
    std::mutex m_m;
    std::shared_ptr<List> m_pending, m_active, m_retired;
    std::atomic<bool> m_empty{true}, m_reset{false};
};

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
        m_write.store(0); m_read.store(0); m_dropped.store(0); m_frames.store(0); m_gap = 0;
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
        const size_t room = cap - (w - m_read.load(std::memory_order_acquire));
        // Over-full: the block is lost but its length is not. Silence fills the
        // gap as soon as there is room, so this track never slips out of time.
        if (n > room) { m_dropped.fetch_add(n); m_gap += n; return; }
        const size_t z = std::min(m_gap, room - n);
        for (size_t i = 0; i < z; ++i) m_ring[(w + i) & (cap - 1)] = 0.0f;
        m_gap -= z;
        for (size_t i = 0; i < n; ++i) m_ring[(w + z + i) & (cap - 1)] = interleaved[i];
        m_write.store(w + z + n, std::memory_order_release);
    }
    uint64_t dropped() const { return m_dropped.load(); }
    size_t m_gap = 0;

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
// Track: one captured stream of a take, held in RAM (stereo float).
// Written by a RamCapture's collector thread while the take records, then
// frozen: once `finished` is set nothing changes, so playback reads it from the
// audio thread with no lock. The UI reads it (waveform, save) under `m`.
struct NoteEvent { long long frame; bool down; char name[24]; };

struct Track {
    static constexpr size_t kChunkFrames = 1u << 16;   // storage grows in 64k-frame chunks (no big reallocations)
    static constexpr size_t kPeakFrames  = 256;        // one min/max pair per 256 frames, for the waveform
    std::string name;                                  // "Mix", "Group 2: SoundFontEngine <- MIDI", ...
    std::string sourcePath;                            // set for a WAV loaded from disk (never overwritten by "save as new")
    int sampleRate = 48000;
    mutable std::mutex m;
    std::vector<std::vector<float>> chunks;
    size_t frames = 0;
    std::vector<float> pkMin, pkMax;
    static constexpr size_t kCoarse = 64;              // a second summary: one pair per 64 fine ones
    std::vector<float> coarseMin, coarseMax;           // long takes draw from this, in the same time at any length
    std::atomic<bool> outOfMemory{false};
    std::vector<NoteEvent> notes;
    std::atomic<bool> finished{false};

    float sample(size_t frame, int ch) const {      // caller: finished, or holds m
        const auto& c = chunks[frame / kChunkFrames];
        return c.empty() ? 0.0f : c[(frame % kChunkFrames) * 2 + (size_t)ch];   // empty = a silent chunk
    }
    size_t bytes() const {
        size_t b = (pkMin.size() + pkMax.size() + coarseMin.size() + coarseMax.size()) * sizeof(float);
        for (const auto& c : chunks) if (!c.empty()) b += c.size() * sizeof(float);
        return b;
    }
    void dropIfSilent(size_t c) {
        auto& v = chunks[c];
        if (!v.empty() && std::all_of(v.begin(), v.end(), [](float x) { return x == 0.0f; })) std::vector<float>().swap(v);
    }
    // Stopped takes only: what arrived `n` frames late moves back into time. The length stays.
    // Places where the sound sat FLAT at a high level for 4+ samples: clipped
    // before it got here (the sound card's converter, or 16/24-bit). A wave
    // that is only over 1.0 in float is not counted: it is not damaged.
    size_t flatTops() const {
        size_t runs = 0;
        for (int ch = 0; ch < 2; ++ch) {
            int len = 0; float prev = 0.0f;
            for (size_t f = 0; f < frames; ++f) {
                const float x = sample(f, ch);
                const bool flat = std::fabs(x) >= 0.98f && std::fabs(x - prev) < 1e-6f;
                len = flat ? len + 1 : 0;
                if (len == 3) ++runs;   // 4 equal samples in a row
                prev = x;
            }
        }
        return runs;
    }
    void moveEarlier(size_t n) {
        std::lock_guard<std::mutex> lk(m);
        if (n == 0 || frames == 0) return;
        std::vector<std::vector<float>> old = std::move(chunks);
        const size_t total = frames;
        chunks.clear(); pkMin.clear(); pkMax.clear(); coarseMin.clear(); coarseMax.clear(); frames = 0;
        const auto get = [&](size_t f, int ch) { const auto& c = old[f / kChunkFrames]; return c.empty() ? 0.0f : c[(f % kChunkFrames) * 2 + (size_t)ch]; };
        float buf[2048];
        for (size_t f = 0; f < total;) {
            const size_t k = std::min<size_t>(1024, total - f);
            for (size_t i = 0; i < k; ++i) {
                const size_t src = f + i + n;
                buf[2 * i] = src < total ? get(src, 0) : 0.0f; buf[2 * i + 1] = src < total ? get(src, 1) : 0.0f;
            }
            appendLocked(buf, k);
            f += k;
        }
    }
    // Stopped takes only: adds another track into this one, sample for sample.
    void addFrom(const Track& o) {
        std::lock_guard<std::mutex> lk(m);
        // In place, chunk by chunk: a silent source chunk costs nothing.
        for (size_t c = 0; c < chunks.size() && c < o.chunks.size(); ++c) {
            if (o.chunks[c].empty()) continue;
            if (chunks[c].empty()) { chunks[c] = o.chunks[c]; }
            else for (size_t i = 0; i < chunks[c].size(); ++i) chunks[c][i] += o.chunks[c][i];
        }
        // Only the summaries left to redo.
        std::fill(pkMin.begin(), pkMin.end(), 1e9f); std::fill(pkMax.begin(), pkMax.end(), -1e9f);
        std::fill(coarseMin.begin(), coarseMin.end(), 1e9f); std::fill(coarseMax.begin(), coarseMax.end(), -1e9f);
        for (size_t f = 0; f < frames; ++f) {
            const auto& ch = chunks[f / kChunkFrames];
            const size_t pk = f / kPeakFrames, ck = pk / kCoarse, oo = (f % kChunkFrames) * 2;
            const float a = ch.empty() ? 0.0f : ch[oo], b = ch.empty() ? 0.0f : ch[oo + 1];
            const float lo = std::min(a, b), hi = std::max(a, b);
            pkMin[pk] = std::min(pkMin[pk], lo); pkMax[pk] = std::max(pkMax[pk], hi);
            coarseMin[ck] = std::min(coarseMin[ck], lo); coarseMax[ck] = std::max(coarseMax[ck], hi);
        }
    }
    void append(const float* in, size_t n) {         // collector thread
        std::lock_guard<std::mutex> lk(m);
        appendLocked(in, n);
    }
    void appendLocked(const float* in, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            const size_t c = frames / kChunkFrames, o = frames % kChunkFrames;
            if (c >= chunks.size()) {
                // Out of RAM ends the take here; everything before it is kept.
                try { chunks.emplace_back(kChunkFrames * 2, 0.0f); }
                catch (const std::bad_alloc&) { outOfMemory.store(true); return; }
            }
            const float L = in[2 * i], R = in[2 * i + 1];
            chunks[c][o * 2] = L; chunks[c][o * 2 + 1] = R;
            const size_t pk = frames / kPeakFrames;
            const float lo = std::min(L, R), hi = std::max(L, R);
            if (pk >= pkMin.size()) { pkMin.push_back(lo); pkMax.push_back(hi); }
            else { pkMin[pk] = std::min(pkMin[pk], lo); pkMax[pk] = std::max(pkMax[pk], hi); }
            const size_t ck = pk / kCoarse;
            if (ck >= coarseMin.size()) { coarseMin.push_back(lo); coarseMax.push_back(hi); }
            else { coarseMin[ck] = std::min(coarseMin[ck], lo); coarseMax[ck] = std::max(coarseMax[ck], hi); }
            ++frames;
            if (frames % kChunkFrames == 0) dropIfSilent(c);
        }
    }

    // UI: `buckets` min/max pairs over [start, end) frames. Returns buckets written.
    int peaks(long long start, long long end, int buckets, float* outMin, float* outMax) const {
        std::lock_guard<std::mutex> lk(m);
        if (buckets <= 0 || end <= start) return 0;
        const double span = (double)(end - start) / buckets;
        for (int b = 0; b < buckets; ++b) {
            const long long f0 = start + (long long)(b * span), f1 = std::max(f0 + 1, start + (long long)((b + 1) * span));
            float lo = 0.0f, hi = 0.0f;
            if (f0 < (long long)frames) {
                const size_t p0 = (size_t)f0 / kPeakFrames, p1 = std::min(pkMin.size(), (size_t)(f1 + kPeakFrames - 1) / kPeakFrames);
                lo = 1e9f; hi = -1e9f;
                const size_t last = std::min(std::max(p1, p0 + 1), pkMin.size());
                for (size_t p = p0; p < last;) {
                    if (p % kCoarse == 0 && p + kCoarse <= last && p / kCoarse < coarseMin.size()) {   // a whole coarse step fits
                        lo = std::min(lo, coarseMin[p / kCoarse]); hi = std::max(hi, coarseMax[p / kCoarse]);
                        p += kCoarse;
                    } else { lo = std::min(lo, pkMin[p]); hi = std::max(hi, pkMax[p]); ++p; }
                }
                if (lo > hi) lo = hi = 0.0f;
            }
            outMin[b] = lo; outMax[b] = hi;
        }
        return buckets;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// RamCapture: the audio thread pushes a stream (and its note events) into
// lock-free rings; a collector thread moves them into a Track. Nothing on the
// audio thread allocates or locks.
class RamCapture {
public:
    RamCapture() = default;
    ~RamCapture() { stop(); }
    RamCapture(const RamCapture&) = delete;
    RamCapture& operator=(const RamCapture&) = delete;

    void start(const std::string& name, int sampleRate) {
        stop();
        if (m_ring.empty()) m_ring.assign(kCapacity, 0.0f);
        m_track = std::make_shared<Track>();
        m_track->name = name;
        m_track->sampleRate = sampleRate;
        m_write.store(0); m_read.store(0); m_noteW.store(0); m_noteR.store(0);
        m_pushed.store(0); m_dropped.store(0); m_gap = 0;
        m_running.store(true, std::memory_order_release);
        m_thread = std::thread(&RamCapture::loop, this);
        m_active.store(true, std::memory_order_release);
    }
    // The caller makes sure no audio block is still inside push()/pushNote().
    std::shared_ptr<Track> stop() {
        if (!m_thread.joinable()) return nullptr;
        m_active.store(false, std::memory_order_release);
        m_running.store(false, std::memory_order_release);
        m_thread.join();
        auto t = std::move(m_track);
        std::vector<float>().swap(m_ring);    // 4 MB per stream, only while recording
        if (t) {
            { std::lock_guard<std::mutex> lk(t->m); if (t->frames % Track::kChunkFrames && !t->chunks.empty()) t->dropIfSilent(t->chunks.size() - 1); }
            t->finished.store(true, std::memory_order_release);
        }
        return t;
    }
    bool active() const { return m_active.load(std::memory_order_acquire); }
    std::shared_ptr<Track> track() const { return m_track; }   // live (UI: waveform while recording)
    uint64_t dropped() const { return m_dropped.load(); }

    void push(const float* interleaved, size_t frames) {      // audio thread
        if (!active() || frames == 0) return;
        const size_t n = frames * 2, cap = m_ring.size();
        const size_t w = m_write.load(std::memory_order_relaxed);
        const size_t room = cap - (w - m_read.load(std::memory_order_acquire));
        if (n > room) { m_dropped.fetch_add(n); m_gap += n; return; }   // silence fills it later, see StemWriter::push
        const size_t z = std::min(m_gap, room - n);
        for (size_t i = 0; i < z; ++i) m_ring[(w + i) & (cap - 1)] = 0.0f;
        m_gap -= z;
        for (size_t i = 0; i < n; ++i) m_ring[(w + z + i) & (cap - 1)] = interleaved[i];
        m_write.store(w + z + n, std::memory_order_release);
        m_pushed.fetch_add(frames, std::memory_order_relaxed);
    }
    // Audio thread: a note applied now, stamped at the next frame of this stream.
    // Notes before the stream's first frame (a count-in) are not logged.
    void pushNote(const std::string& name, bool down) {
        if (!active() || m_pushed.load(std::memory_order_relaxed) == 0) return;
        const size_t w = m_noteW.load(std::memory_order_relaxed);
        if (w - m_noteR.load(std::memory_order_acquire) >= kNotes) return;
        NoteEvent& e = m_notes[w & (kNotes - 1)];
        e.frame = (long long)m_pushed.load(std::memory_order_relaxed);
        e.down = down;
        const size_t k = std::min(name.size(), sizeof(e.name) - 1);
        std::memcpy(e.name, name.data(), k); e.name[k] = '\0';
        m_noteW.store(w + 1, std::memory_order_release);
    }

private:
    static constexpr size_t kCapacity = 1u << 20;
    static constexpr size_t kNotes = 4096;
    void drainNotes() {
        size_t r = m_noteR.load(std::memory_order_relaxed);
        const size_t w = m_noteW.load(std::memory_order_acquire);
        if (r == w) return;
        std::lock_guard<std::mutex> lk(m_track->m);
        for (; r != w; ++r) m_track->notes.push_back(m_notes[r & (kNotes - 1)]);
        m_noteR.store(r, std::memory_order_release);
    }
    void loop() {
        std::vector<float> scratch;
        const size_t cap = m_ring.size();
        while (true) {
            drainNotes();
            const size_t w = m_write.load(std::memory_order_acquire);
            const size_t r = m_read.load(std::memory_order_relaxed);
            const size_t avail = w - r;
            if (avail == 0) {
                if (!m_running.load(std::memory_order_acquire)) { drainNotes(); break; }
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
                continue;
            }
            scratch.resize(avail);
            for (size_t i = 0; i < avail; ++i) scratch[i] = m_ring[(r + i) & (cap - 1)];
            m_read.store(r + avail, std::memory_order_release);
            m_track->append(scratch.data(), avail / 2);
        }
    }
    std::vector<float> m_ring;
    std::array<NoteEvent, kNotes> m_notes{};
    std::atomic<size_t> m_write{0}, m_read{0}, m_noteW{0}, m_noteR{0};
    size_t m_gap = 0;
    std::atomic<uint64_t> m_pushed{0}, m_dropped{0};
    std::atomic<bool> m_running{false}, m_active{false};
    std::thread m_thread;
    std::shared_ptr<Track> m_track;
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
    RamCapture ram;                     // the same, into RAM, for an in-memory take (+ its notes)

    // Audio thread. `audible` = not muted and not silenced by another solo.
    void applyFader(float* buf, size_t frames, bool audible) {
        const float g = audible ? gain.load(std::memory_order_relaxed) : 0.0f;
        const float p = std::clamp(pan.load(std::memory_order_relaxed), -1.0f, 1.0f);
        // Constant-power pan law, normalised so centre == unity.
        const float a = (p + 1.0f) * 0.78539816f;              // 0 .. pi/2
        // centre is exactly unity (cos(pi/4) * sqrt(2) in float is not quite 1)
        const float gl = p == 0.0f ? g : g * std::cos(a) * 1.41421356f, gr = p == 0.0f ? g : g * std::sin(a) * 1.41421356f;
        if (gl == 0.0f && gr == 0.0f && m_gl == 0.0f && m_gr == 0.0f) { std::memset(buf, 0, frames * 2 * sizeof(float)); return; }
        // Every change (fader, pan, mute, solo) glides over about 5 ms, never a step.
        float pl = 0.0f, pr = 0.0f;
        for (size_t i = 0; i < frames; ++i) {
            // a step too small for float to take would stall short of the target (1.000012 for ever): land on it
            const float sl = (gl - m_gl) * 0.005f, sr2 = (gr - m_gr) * 0.005f;
            m_gl = (std::fabs(gl - m_gl) < 1e-5f || m_gl + sl == m_gl) ? gl : m_gl + sl;
            m_gr = (std::fabs(gr - m_gr) < 1e-5f || m_gr + sr2 == m_gr) ? gr : m_gr + sr2;
            buf[2 * i]     *= m_gl; buf[2 * i + 1] *= m_gr;
            pl = std::max(pl, std::fabs(buf[2 * i])); pr = std::max(pr, std::fabs(buf[2 * i + 1]));
        }
        if (pl > peakL.load(std::memory_order_relaxed)) peakL.store(pl, std::memory_order_relaxed);
        if (pr > peakR.load(std::memory_order_relaxed)) peakR.store(pr, std::memory_order_relaxed);
    }
    float m_gl = 1.0f, m_gr = 1.0f;     // audio thread: the gains actually applied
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
    std::atomic<uint32_t> accents{1u};       // bit k = beat k of the bar is accented (high click). Default: beat 1
    std::atomic<float> gain{0.5f};
    std::atomic<long long> anchorFrame{0};   // a downbeat (beat 0 of a bar)
    std::atomic<int>   lastBeat{-1};          // beat-in-bar of the last block, -1 = off
    std::atomic<bool>  intoTake{false};       // the click goes into the take's Mix too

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
            const bool down = ((accents.load(std::memory_order_relaxed) >> (beat % bpb)) & 1u) != 0;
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
// TakeRecorder: the RAM take in progress. The bridge captures the mix into
// `mix` (and each group into its GroupMix::ram) from `armFrame` on; Runtime
// starts/stops it and turns the frozen tracks into a take.
struct TakeRecorder {
    std::atomic<bool> active{false};
    std::atomic<long long> armFrame{-1};   // first output frame of the take (-1 = next block)
    RamCapture mix;
    RamCapture cardTrack;                  // the sound card alone
    std::atomic<CardInput*> card{nullptr}; // owned by the Runtime
};

// ─────────────────────────────────────────────────────────────────────────────
// TakePlayer: plays the ARRANGEMENT -- clips (finished tracks) placed on one
// timeline. Each clip has its own start (offset, frames, may be negative =
// starts cut), loop, mute and gain; all are atomics, so dragging a clip or
// flipping its loop never rebuilds anything and never touches the audio
// thread's lock. Only adding/removing clips swaps the list (try_lock).
// Each clip plays at one of two places in the chain (see intoMode):
//   after every recording tap -- you hear it, a new take does not contain it;
//   before the mix is captured -- the new take's Mix contains it. Group tracks
//   never contain it either way.
// startAt(frame) puts timeline 0 exactly on an output frame (a take's
// armed downbeat), so a new take recorded meanwhile lines up at offset 0.
struct Clip {
    int id = 0;
    int takeId = 0, trackIndex = 0;          // where it came from
    std::shared_ptr<Track> track;
    std::atomic<long long> offset{0};        // timeline frame where the clip starts
    std::atomic<bool> loop{false};           // repeats from its start for ever
    std::atomic<bool> muted{false};
    std::atomic<float> gain{1.0f};
    std::atomic<bool> intoTake{false};       // played into a new take's Mix, not only heard
    std::atomic<long long> trimIn{0};        // first frame of the track that is used
    std::atomic<long long> trimLen{-1};      // how many, -1 = to the end
    FxChain fx;                              // its own effects, on playback and on export
    long long length() const {
        const long long total = (long long)track->frames, in = trimIn.load(std::memory_order_relaxed), l = trimLen.load(std::memory_order_relaxed);
        return std::max<long long>(0, l < 0 ? total - in : std::min(l, total - in));
    }
    bool trimmed() const { return trimIn.load(std::memory_order_relaxed) > 0 || trimLen.load(std::memory_order_relaxed) >= 0; }
    long long tailFrames() const { return fx.empty() ? 0 : (long long)track->sampleRate * 3; }   // an echo rings on after the clip
};

// UI thread: a WAV from disk as a finished track (resampled to outRate if needed).
inline std::shared_ptr<Track> loadWavTrack(const std::string& path, int outRate, std::string& err) {
    unsigned int ch = 0, sr = 0; drwav_uint64 n = 0;
    float* data = drwav_open_file_and_read_pcm_frames_f32(path.c_str(), &ch, &sr, &n, nullptr);
    if (!data || n == 0 || ch == 0) { if (data) drwav_free(data, nullptr); err = "Could not read " + path; return nullptr; }
    auto t = std::make_shared<Track>();
    t->name = path;
    t->sampleRate = outRate > 0 ? outRate : (int)sr;
    const double ratio = (outRate > 0 && sr > 0) ? (double)sr / outRate : 1.0;
    const size_t outN = std::max<size_t>(1, (size_t)((double)n / ratio));
    std::vector<float> buf(outN * 2);
    for (size_t i = 0; i < outN; ++i) {
        const double x = i * ratio;
        const size_t a = std::min<size_t>((size_t)x, (size_t)n - 1), b = std::min<size_t>(a + 1, (size_t)n - 1);
        const float fr = (float)(x - (double)a);
        for (int c = 0; c < 2; ++c) {
            const unsigned cc = ch > 1 ? (unsigned)c : 0u;
            buf[2 * i + c] = data[a * ch + cc] * (1 - fr) + data[b * ch + cc] * fr;
        }
    }
    drwav_free(data, nullptr);
    t->append(buf.data(), outN);
    t->finished.store(true);
    return t;
}

class TakePlayer {
public:
    using Clips = std::vector<std::shared_ptr<Clip>>;
    using Tracks = std::vector<std::shared_ptr<Track>>;

    // UI thread. Clips whose track is not finished are skipped.
    void setClips(Clips c) {
        c.erase(std::remove_if(c.begin(), c.end(), [](const std::shared_ptr<Clip>& x) {
            return !x || !x->track || !x->track->finished.load() || x->track->frames == 0; }), c.end());
        auto p = std::make_shared<Clips>(std::move(c));
        std::lock_guard<std::mutex> lk(m_swap);
        m_retired.reset();            // freed HERE, never on the audio thread
        m_pending = std::move(p);
    }
    // Plain list of tracks, all at offset 0, no loop (auditioning).
    void setTracks(const Tracks& t) {
        Clips c;
        for (auto& tr : t) { auto k = std::make_shared<Clip>(); k->track = tr; c.push_back(k); }
        setClips(std::move(c));
    }
    bool loadFile(const std::string& path, int outRate, std::string& err) {
        auto t = loadWavTrack(path, outRate, err);
        if (!t) return false;
        setTracks({t});
        return true;
    }
    void play()                   { resetFx(); m_startAt.store(-1); m_pos.store(0); m_ramp.store(kRamp); m_playing.store(true); }   // from the start: no fade (keeps the first attack)
    void startAt(long long frame) { resetFx(); m_pos.store(0); m_startAt.store(frame); m_playing.store(true); }
    void stop()                   { m_playing.store(false); }
    void playFrom(long long f)    { resetFx(); m_startAt.store(-1); m_pos.store(std::max<long long>(0, f)); m_ramp.store(f > 0 ? 0 : kRamp); m_playing.store(true); }   // mid-way: a 2 ms fade-in
    void resume()                 { m_startAt.store(-1); m_playing.store(true); }   // pause = stop(); the position stays
    std::atomic<int> soloClip{0};   // not recording: only this clip plays (its MUTE ignored: you asked for it). 0 = the whole list
    bool playing() const          { return m_playing.load(); }
    bool hasTracks() const {
        std::lock_guard<std::mutex> lk(m_swap);
        auto p = m_pending ? m_pending : m_active;
        if (!p) return false;
        for (auto& c : *p) if (!c->muted.load() || c->intoTake.load()) return true;   // muted but REC: still written
        return false;
    }
    long long position() const    { return m_pos.load(); }
    // End of the last non-looping clip (looping clips count once).
    long long length() const {
        std::lock_guard<std::mutex> lk(m_swap);
        auto p = m_pending ? m_pending : m_active;
        long long len = 0;
        if (p) for (auto& c : *p) len = std::max<long long>(len, c->offset.load() + c->length());
        return len;
    }
    void seek(long long f) { resetFx(); m_pos.store(std::max<long long>(0, f)); m_ramp.store(0); }   // a jump fades in over 2 ms (no click)
    std::atomic<float> gain{1.0f};
    // Into a take's Mix: 0 none, 1 every clip, 2 the clips ticked "record".
    std::atomic<int> intoMode{0};

    // Audio thread, once per block, in this order: begin, mix(into the take), [capture], mix(heard only), end.
    void begin(size_t frames, long long blockStart) {
        m_blockLive = false;
        if (m_swap.try_lock()) {
            if (m_pending) { m_retired = std::move(m_active); m_active = std::move(m_pending); }
            m_swap.unlock();
        }
        if (!m_playing.load(std::memory_order_relaxed) || !m_active || m_active->empty()) return;
        m_first = 0;
        const long long at = m_startAt.load(std::memory_order_relaxed);
        if (at >= 0) {
            if (blockStart + (long long)frames <= at) return;          // not yet (count-in)
            m_first = (size_t)std::max<long long>(0, at - blockStart);
            m_startAt.store(-1, std::memory_order_relaxed);
        }
        m_blockLive = true;
    }
    void mix(float* buf, size_t frames, bool intoTakePart) {
        if (!m_blockLive) return;
        const int mode = intoMode.load(std::memory_order_relaxed);
        const long long p = m_pos.load(std::memory_order_relaxed);   // timeline frame at buf[m_first]
        const long long n = (long long)(frames - m_first);
        const float master = gain.load(std::memory_order_relaxed);
        const int solo = soloClip.load(std::memory_order_relaxed);
        const long long rampAt = m_ramp.load(std::memory_order_relaxed);
        // MUTE only silences the speakers: a muted clip with REC on was added for the
        // take to capture, and is taken back out here, after the capture.
        if (!intoTakePart && m_undoUsed) {
            for (size_t i = 0; i < frames * 2; ++i) buf[i] -= m_undo[i];
            m_undoUsed = false;
        }
        for (const auto& c : *m_active) {
            if (solo != 0 && c->id != solo) continue;
            const bool in = mode == 1 || (mode == 2 && c->intoTake.load(std::memory_order_relaxed));
            if (in != intoTakePart) continue;
            const bool mutedNow = c->muted.load(std::memory_order_relaxed) && solo == 0;
            const bool undo = mutedNow && intoTakePart && frames <= kUndoFrames;
            if (mutedNow && !undo) continue;
            if (undo && !m_undoUsed) { std::fill(m_undo.begin(), m_undo.begin() + (std::ptrdiff_t)(frames * 2), 0.0f); m_undoUsed = true; }
            const long long len = c->length(), off = c->offset.load(std::memory_order_relaxed);
            if (len <= 0) continue;
            const bool loop = c->loop.load(std::memory_order_relaxed);
            const float g = c->gain.load(std::memory_order_relaxed) * master;
            const long long tail = loop ? 0 : c->tailFrames();
            long long local = p - off;                               // clip frame at buf[m_first]
            size_t i = m_first;
            if (local < 0) {                                          // clip starts later in (or after) this block
                if (-local >= n) continue;
                i += (size_t)(-local); local = 0;
            }
            if (loop) local %= len;
            else if (local >= len + tail) continue;
            const Track& t = *c->track;
            const long long in0 = c->trimIn.load(std::memory_order_relaxed);
            const bool edges = c->trimmed();
            const bool hasFx = !c->fx.empty();
            while (i < frames) {
                const size_t k = std::min<size_t>(frames - i, kChunk);
                for (size_t j = 0; j < k; ++j) {
                    float l = 0.0f, r = 0.0f;
                    if (local < len) {
                        const float e = edges ? edgeGain(local, len) : 1.0f;
                        l = t.sample((size_t)(in0 + local), 0) * e;
                        r = t.sample((size_t)(in0 + local), 1) * e;
                    }
                    m_scratch[2 * j] = l; m_scratch[2 * j + 1] = r;
                    if (++local >= len && loop) local = 0;
                }
                if (hasFx) c->fx.process(m_scratch, k);
                if (rampAt < kRamp)   // just after a start or a jump: fade in (sample index relative to the jump)
                    for (size_t j = 0; j < k; ++j) { const long long q = rampAt + (long long)(i + j - m_first); if (q < kRamp) { const float r = (float)std::max<long long>(q, 0) / (float)kRamp; m_scratch[2 * j] *= r; m_scratch[2 * j + 1] *= r; } }
                for (size_t j = 0; j < k; ++j) { buf[2 * (i + j)] += m_scratch[2 * j] * g; buf[2 * (i + j) + 1] += m_scratch[2 * j + 1] * g; }
                if (undo) for (size_t j = 0; j < k; ++j) { m_undo[2 * (i + j)] += m_scratch[2 * j] * g; m_undo[2 * (i + j) + 1] += m_scratch[2 * j + 1] * g; }
                i += k;
                if (!loop && local >= len + tail) break;
            }
        }
    }
    void end(size_t frames) {
        if (!m_blockLive) return;
        const long long p = m_pos.load(std::memory_order_relaxed), n = (long long)(frames - m_first);
        long long last = 0;
        bool anyLoop = false;
        const int solo = soloClip.load(std::memory_order_relaxed);
        const bool writing = intoMode.load(std::memory_order_relaxed) != 0;
        for (const auto& c : *m_active) {
            if (solo != 0 && c->id != solo) continue;
            anyLoop = anyLoop || (c->loop.load(std::memory_order_relaxed) && (solo != 0 || !c->muted.load(std::memory_order_relaxed) || (writing && c->intoTake.load(std::memory_order_relaxed))));
            last = std::max(last, c->offset.load(std::memory_order_relaxed) + c->length() + c->tailFrames());
        }
        m_pos.store(p + n, std::memory_order_relaxed);
        { const long long r = m_ramp.load(std::memory_order_relaxed); if (r < kRamp) m_ramp.store(r + n, std::memory_order_relaxed); }
        if (!anyLoop && p + n >= last) m_playing.store(false, std::memory_order_relaxed);
    }
    static float edgeGain(long long local, long long len) {   // a cut never clicks
        const long long k = std::min(local, len - 1 - local);
        return k >= kEdge ? 1.0f : (float)(k + 1) / (float)(kEdge + 1);
    }

private:
    static constexpr size_t kChunk = 1024;
    static constexpr long long kEdge = 96;
    static constexpr long long kRamp = 96;              // 2 ms at 48 kHz: the fade-in after a start or a jump
    std::atomic<long long> m_ramp{ kRamp };
    static constexpr size_t kUndoFrames = 32768;
    std::vector<float> m_undo = std::vector<float>(kUndoFrames * 2, 0.0f);
    bool m_undoUsed = false;
    void resetFx() {
        std::lock_guard<std::mutex> lk(m_swap);
        auto p = m_pending ? m_pending : m_active;
        if (p) for (auto& c : *p) c->fx.requestReset();
    }
    float m_scratch[kChunk * 2];
    size_t m_first = 0;
    bool m_blockLive = false;
    mutable std::mutex m_swap;
    std::shared_ptr<Clips> m_pending, m_active, m_retired;
    std::atomic<long long> m_pos{0}, m_startAt{-1};
    std::atomic<bool> m_playing{false};
};

} // namespace lepp_rec
