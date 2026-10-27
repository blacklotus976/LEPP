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
    std::vector<NoteEvent> notes;
    std::atomic<bool> finished{false};

    float sample(size_t frame, int ch) const {      // caller: finished, or holds m
        return chunks[frame / kChunkFrames][(frame % kChunkFrames) * 2 + (size_t)ch];
    }
    size_t bytes() const { return chunks.size() * kChunkFrames * 2 * sizeof(float); }

    void append(const float* in, size_t n) {         // collector thread
        std::lock_guard<std::mutex> lk(m);
        for (size_t i = 0; i < n; ++i) {
            const size_t c = frames / kChunkFrames, o = frames % kChunkFrames;
            if (c >= chunks.size()) chunks.emplace_back(kChunkFrames * 2, 0.0f);
            const float L = in[2 * i], R = in[2 * i + 1];
            chunks[c][o * 2] = L; chunks[c][o * 2 + 1] = R;
            const size_t pk = frames / kPeakFrames;
            const float lo = std::min(L, R), hi = std::max(L, R);
            if (pk >= pkMin.size()) { pkMin.push_back(lo); pkMax.push_back(hi); }
            else { pkMin[pk] = std::min(pkMin[pk], lo); pkMax[pk] = std::max(pkMax[pk], hi); }
            ++frames;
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
                for (size_t p = p0; p < std::max(p1, p0 + 1) && p < pkMin.size(); ++p) { lo = std::min(lo, pkMin[p]); hi = std::max(hi, pkMax[p]); }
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
        m_pushed.store(0); m_dropped.store(0);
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
        if (t) t->finished.store(true, std::memory_order_release);
        return t;
    }
    bool active() const { return m_active.load(std::memory_order_acquire); }
    std::shared_ptr<Track> track() const { return m_track; }   // live (UI: waveform while recording)
    uint64_t dropped() const { return m_dropped.load(); }

    void push(const float* interleaved, size_t frames) {      // audio thread
        if (!active() || frames == 0) return;
        const size_t n = frames * 2, cap = m_ring.size();
        const size_t w = m_write.load(std::memory_order_relaxed);
        if (n > cap - (w - m_read.load(std::memory_order_acquire))) { m_dropped.fetch_add(n); return; }
        for (size_t i = 0; i < n; ++i) m_ring[(w + i) & (cap - 1)] = interleaved[i];
        m_write.store(w + n, std::memory_order_release);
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
// TakeRecorder: the RAM take in progress. The bridge captures the mix into
// `mix` (and each group into its GroupMix::ram) from `armFrame` on; Runtime
// starts/stops it and turns the frozen tracks into a take.
struct TakeRecorder {
    std::atomic<bool> active{false};
    std::atomic<long long> armFrame{-1};   // first output frame of the take (-1 = next block)
    RamCapture mix;
};

// ─────────────────────────────────────────────────────────────────────────────
// TakePlayer: plays the ARRANGEMENT -- clips (finished tracks) placed on one
// timeline. Each clip has its own start (offset, frames, may be negative =
// starts cut), loop, mute and gain; all are atomics, so dragging a clip or
// flipping its loop never rebuilds anything and never touches the audio
// thread's lock. Only adding/removing clips swaps the list (try_lock).
// Two places in the chain:
//   intoRecording = false : after every recording tap -- you hear it, a new
//                           take does not contain it ("record alone");
//   intoRecording = true  : before the mix is captured -- the new take's mix
//                           contains it ("record with base"). Group tracks
//                           never contain it either way.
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
    void play()                   { m_startAt.store(-1); m_pos.store(0); m_playing.store(true); }
    void startAt(long long frame) { m_pos.store(0); m_startAt.store(frame); m_playing.store(true); }
    void stop()                   { m_playing.store(false); }
    bool playing() const          { return m_playing.load(); }
    bool hasTracks() const {
        std::lock_guard<std::mutex> lk(m_swap);
        auto p = m_pending ? m_pending : m_active;
        if (!p) return false;
        for (auto& c : *p) if (!c->muted.load()) return true;
        return false;
    }
    long long position() const    { return m_pos.load(); }
    // End of the last non-looping clip (looping clips count once).
    long long length() const {
        std::lock_guard<std::mutex> lk(m_swap);
        auto p = m_pending ? m_pending : m_active;
        long long len = 0;
        if (p) for (auto& c : *p) len = std::max<long long>(len, c->offset.load() + (long long)c->track->frames);
        return len;
    }
    void seek(long long f) { m_pos.store(std::max<long long>(0, f)); }
    std::atomic<float> gain{1.0f};
    std::atomic<bool> intoRecording{false};

    // Audio thread.
    void process(float* buf, size_t frames, long long blockStart) {
        if (m_swap.try_lock()) {
            if (m_pending) { m_retired = std::move(m_active); m_active = std::move(m_pending); }
            m_swap.unlock();
        }
        if (!m_playing.load(std::memory_order_relaxed) || !m_active || m_active->empty()) return;
        size_t first = 0;
        const long long at = m_startAt.load(std::memory_order_relaxed);
        if (at >= 0) {
            if (blockStart + (long long)frames <= at) return;          // not yet (count-in)
            first = (size_t)std::max<long long>(0, at - blockStart);
            m_startAt.store(-1, std::memory_order_relaxed);
        }
        const long long p = m_pos.load(std::memory_order_relaxed);   // timeline frame at buf[first]
        const long long n = (long long)(frames - first);
        const float master = gain.load(std::memory_order_relaxed);
        long long end = 0;
        bool anyLoop = false;
        for (const auto& c : *m_active) {
            const long long len = (long long)c->track->frames, off = c->offset.load(std::memory_order_relaxed);
            const bool loop = c->loop.load(std::memory_order_relaxed);
            anyLoop = anyLoop || (loop && !c->muted.load(std::memory_order_relaxed));
            end = std::max(end, off + len);
            if (c->muted.load(std::memory_order_relaxed) || len <= 0) continue;
            const float g = c->gain.load(std::memory_order_relaxed) * master;
            const Track& t = *c->track;
            long long local = p - off;                               // clip frame at buf[first]
            size_t i = first;
            if (local < 0) {                                          // clip starts later in (or after) this block
                if (-local >= n) continue;
                i += (size_t)(-local); local = 0;
            }
            if (loop) local %= len;
            else if (local >= len) continue;
            for (; i < frames; ++i) {
                buf[2 * i]     += t.sample((size_t)local, 0) * g;
                buf[2 * i + 1] += t.sample((size_t)local, 1) * g;
                if (++local >= len) { if (!loop) break; local = 0; }
            }
        }
        m_pos.store(p + n, std::memory_order_relaxed);
        if (!anyLoop && p + n >= end) m_playing.store(false, std::memory_order_relaxed);
    }

private:
    mutable std::mutex m_swap;
    std::shared_ptr<Clips> m_pending, m_active, m_retired;
    std::atomic<long long> m_pos{0}, m_startAt{-1};
    std::atomic<bool> m_playing{false};
};

} // namespace lepp_rec
