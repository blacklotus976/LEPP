#include "Looper.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace lepp_rec {

namespace {
int64_t qpcNow() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
inline float fadeIn(long long i, long long n) {          // raised cosine 0 -> 1
    return 0.5f - 0.5f * std::cos(3.14159265358979f * ((float)i + 0.5f) / (float)n);
}
inline long long wrap(long long x, long long n) { const long long r = x % n; return r < 0 ? r + n : r; }
}

Looper::Looper() {
    LARGE_INTEGER f; QueryPerformanceFrequency(&f); m_qpcFreq = f.QuadPart;
    for (auto& l : m_layers) l.chunks = std::make_unique<float*[]>(kMaxChunks);   // nullptr-initialised
    m_preroll = std::make_unique<float[]>((size_t)(2 * kPrerollFrames));
    ensureChunks(m_layers[0], 4, false);   // a record press can start instantly
    m_worker = std::thread(&Looper::workerLoop, this);
}

Looper::~Looper() {
    m_workerRun.store(false, std::memory_order_release);
    if (m_worker.joinable()) m_worker.join();
    for (auto& l : m_layers) freeChunksFrom(l, 0);
}

// ── control ────────────────────────────────────────────────────────────────
void Looper::post(CmdType t, int64_t qpc) {
    std::lock_guard<std::mutex> lk(m_cmdMutex);
    const size_t w = m_cmdW.load(std::memory_order_relaxed);
    if (w - m_cmdR.load(std::memory_order_acquire) >= kCmdCap) return;   // 256 unprocessed presses: drop
    m_cmds[w % kCmdCap] = Cmd{ t, qpc ? qpc : qpcNow() };
    m_cmdW.store(w + 1, std::memory_order_release);
}
void Looper::press(int64_t qpc) { post(CmdType::Press, qpc); }
void Looper::stop(int64_t qpc)  { post(CmdType::Stop, qpc); }
void Looper::undo()             { post(CmdType::Undo, 0); }
void Looper::redo()             { post(CmdType::Redo, 0); }
void Looper::clear()            { post(CmdType::Clear, 0); }

// ── audio thread ───────────────────────────────────────────────────────────
inline float* Looper::frameAt(const Layer& l, long long f) const {
    const long long c = f >> kChunkShift;
    if (f < 0 || c >= l.nChunks.load(std::memory_order_acquire)) return nullptr;
    return l.chunks[(size_t)c] + 2 * (f & (kChunkFrames - 1));
}

long long Looper::mapQpcToFrame(int64_t qpc, long long frameStart, int sr) const {
    // Render clock from the previous block: frame = prevFrame + elapsed * sr.
    // Rendering runs ahead of the speaker by the output latency, and the press
    // was made against what was audible, so subtract that latency.
    long long f = frameStart;
    if (m_prevQpc != 0) f = m_prevFrame + (long long)((double)(qpc - m_prevQpc) * sr / (double)m_qpcFreq);
    const int ovr = m_latencyOverride.load(std::memory_order_relaxed);
    f -= (ovr >= 0) ? ovr : m_lastBlock;
    const long long oldest = frameStart - (kPrerollFrames - 2 * (long long)std::max(m_lastBlock, 1));
    return std::clamp(f, std::max(oldest, 0LL), frameStart);
}

// Copies pre-roll [fromAbs, toAbs) into `dst` starting at dstIndex (sum or replace).
void Looper::retroCopy(Layer& dst, long long dstIndex, long long fromAbs, long long toAbs, bool sum, float gain) {
    for (long long f = fromAbs; f < toAbs; ++f, ++dstIndex) {
        const long long idx = dstIndex;
        float* d = frameAt(dst, m_len > 0 && sum ? wrap(idx, m_len) : idx);
        if (!d) { m_dropped.fetch_add(1, std::memory_order_relaxed); continue; }
        const float* s = &m_preroll[(size_t)(2 * (f & (kPrerollFrames - 1)))];
        if (sum) { d[0] += s[0] * gain; d[1] += s[1] * gain; }
        else     { d[0] = s[0];         d[1] = s[1]; }
    }
}

void Looper::applyCommand(const Cmd& c, long long frameStart, int sr) {
    switch (c.type) {
    case CmdType::Press: {
        const long long t = mapQpcToFrame(c.qpc, frameStart, sr);
        if (m_state == State::Empty) {
            // Retroactive start: the loop begins on the frame you pressed.
            m_recStart = t;
            m_layers[0].written.store(0, std::memory_order_relaxed);
            m_layers[0].peaksDone.store(0, std::memory_order_relaxed);
            retroCopy(m_layers[0], 0, t, frameStart, false, 1.0f);
            m_layers[0].written.store(frameStart - t, std::memory_order_release);
            m_state = State::Recording;
        } else if (m_state == State::Recording) {
            const long long len = t - m_recStart;
            if (len < sr / 20) { m_state = State::Empty; break; }        // < 50 ms: a double-tap, discard
            m_len = len;
            m_origin = m_recStart;
            m_xfade = std::min<long long>((long long)(0.005 * sr), m_len / 4);
            m_tailEnd = m_len + m_xfade;                                   // keep recording the seam tail
            m_active = m_total = 1;
            // The first pass starts at t; the seam (needs the tail past L) is
            // crossfaded from the first real wrap on. Before it, the tail IS
            // what you are still playing live, so blending it in would double you.
            m_seamFrom = m_recStart + 2 * m_len;
            m_fadeInLeft = m_xfade;                                        // the take starts mid-sound: fade it in
            m_state = State::Playing;
            m_loopLenShared.store(m_len, std::memory_order_release);
        } else if (m_state == State::Playing) {
            m_pendingDub = true;                                           // starts once the spare layer is ready
        } else if (m_state == State::Overdubbing) {
            m_state = State::Playing;                                      // punch out (gain ramps down)
            m_pendingDub = false;
        } else if (m_state == State::Stopped) {
            m_origin = frameStart;                                         // from the top
            m_seamFrom = m_origin + m_len;
            m_fadeInLeft = m_xfade;
            m_state = State::Playing;
        }
        break;
    }
    case CmdType::Stop:
        if (m_state == State::Playing || m_state == State::Overdubbing) { m_state = State::Stopped; m_pendingDub = false; }
        else if (m_state == State::Stopped) { m_origin = frameStart; m_seamFrom = m_origin + m_len; m_fadeInLeft = m_xfade; m_state = State::Playing; }
        else if (m_state == State::Recording) { m_state = State::Empty; }   // abandon an unfinished first take
        break;
    case CmdType::Undo:
        if (m_state != State::Overdubbing && m_dubGain <= 0.0f && m_active > 1) --m_active;
        break;
    case CmdType::Redo:
        if (m_state != State::Overdubbing && m_dubGain <= 0.0f && m_active < m_total) ++m_active;
        break;
    case CmdType::Clear:
        m_state = State::Empty; m_len = 0; m_active = m_total = 0; m_dubLayer = -1;
        m_dubGain = 0.0f; m_pendingDub = false;
        m_loopLenShared.store(0, std::memory_order_release);
        m_spareReady.store(false, std::memory_order_release);
        m_clearGen.fetch_add(1, std::memory_order_acq_rel);
        break;
    }
}

void Looper::process(float* io, size_t frames, long long frameStart, int sr) {
    // A new audio API (swap, device change) starts its own frame counter at 0:
    // rebase every absolute position so the loop carries on where it was.
    if (m_prevQpc != 0 && frameStart != m_prevFrame) {
        const long long d = frameStart - m_prevFrame;
        m_recStart += d; m_origin += d; m_seamFrom += d;
        m_prevQpc = 0;                       // the clock model restarts too
    }
    // A loop is a count of frames AT a rate: at another rate it would play at
    // the wrong pitch and tempo. A rate change clears it.
    if (sr != m_sr.load(std::memory_order_relaxed) && m_state != State::Empty) {
        applyCommand(Cmd{ CmdType::Clear, 0 }, frameStart, sr);
    }
    m_sr.store(sr, std::memory_order_relaxed);
    m_lastBlock = (int)frames;

    // Pre-roll: always keep the last ~2.7 s of what was played, by abs frame.
    for (size_t i = 0; i < frames; ++i) {
        float* p = &m_preroll[(size_t)(2 * ((frameStart + (long long)i) & (kPrerollFrames - 1)))];
        p[0] = io[2 * i]; p[1] = io[2 * i + 1];
    }

    // Commands, in order.
    size_t r = m_cmdR.load(std::memory_order_relaxed);
    const size_t w = m_cmdW.load(std::memory_order_acquire);
    for (; r != w; ++r) applyCommand(m_cmds[r % kCmdCap], frameStart, sr);
    m_cmdR.store(r, std::memory_order_release);

    // A pending overdub starts as soon as the worker has its layer ready.
    if (m_pendingDub && m_active < m_total) {               // overdub after undo: drop the redo layers
        m_total = m_active;                                  // (the worker re-prepares a spare above them)
        m_spareReady.store(false, std::memory_order_release);
    }
    if (m_pendingDub && m_state == State::Playing && m_spareReady.load(std::memory_order_acquire)) {
        const int idx = m_spareIdx.load(std::memory_order_acquire);
        if (idx == m_total && idx < kMaxLayers) {
            m_spareReady.store(false, std::memory_order_release);
            m_total = m_active = idx + 1;
            m_dubLayer = idx;
            m_state = State::Overdubbing;
            m_pendingDub = false;
        } else {
            m_spareReady.store(false, std::memory_order_release);   // stale spare: ask for a new one
        }
    }

    Layer& base = m_layers[0];
    const float gain = m_loopGain.load(std::memory_order_relaxed);
    const bool looping = (m_state == State::Playing || m_state == State::Overdubbing) && m_len > 0;
    const float dubStep = m_xfade > 0 ? 1.0f / (float)m_xfade : 1.0f;
    long long written = base.written.load(std::memory_order_relaxed);
    int dubWroteLayer = -1;

    for (size_t i = 0; i < frames; ++i) {
        const long long f = frameStart + (long long)i;
        const float inL = io[2 * i], inR = io[2 * i + 1];

        // 1. Base layer: the first take, then its seam tail.
        // Indexed by absolute frame, so a dropped write never shifts later ones.
        const long long bi = f - m_recStart;
        if (bi >= 0 && (m_state == State::Recording || (m_len > 0 && bi < m_tailEnd))) {
            if (float* d = frameAt(base, bi)) { d[0] = inL; d[1] = inR; }
            else m_dropped.fetch_add(1, std::memory_order_relaxed);
            written = std::max(written, bi + 1);
        }

        if (!looping && m_dubGain <= 0.0f) continue;

        // 2. Playback (read before the overdub write, or you'd hear yourself twice).
        const long long p = wrap(f - m_origin, m_len);
        float outL = 0.0f, outR = 0.0f;
        if (looping) {
            if (const float* b = frameAt(base, p)) {
                float bl = b[0], br = b[1];
                if (f >= m_seamFrom && p < m_xfade) {
                    // Seam: blend the recorded continuation past the loop end
                    // (base[L + p]) into the loop start, so the wrap is seamless.
                    if (const float* t = frameAt(base, m_len + p)) {
                        const float g = fadeIn(p, m_xfade);
                        bl = bl * g + t[0] * (1.0f - g);
                        br = br * g + t[1] * (1.0f - g);
                    }
                }
                outL += bl; outR += br;
            }
            for (int l = 1; l < m_active; ++l) {
                if (const float* d = frameAt(m_layers[(size_t)l], p)) { outL += d[0]; outR += d[1]; }
            }
            float g = gain;
            if (m_fadeInLeft > 0) { g *= fadeIn(m_xfade - m_fadeInLeft, std::max<long long>(m_xfade, 1)); --m_fadeInLeft; }
            io[2 * i]     = inL + outL * g;
            io[2 * i + 1] = inR + outR * g;
        }

        // 3. Overdub: sum what you play into the layer, with a punch in/out ramp.
        if (m_dubLayer >= 0) {
            const float target = (m_state == State::Overdubbing) ? 1.0f : 0.0f;
            if (m_dubGain < target) m_dubGain = std::min(target, m_dubGain + dubStep);
            else if (m_dubGain > target) m_dubGain = std::max(target, m_dubGain - dubStep);
            if (m_dubGain > 0.0f) {
                if (float* d = frameAt(m_layers[(size_t)m_dubLayer], p)) { d[0] += inL * m_dubGain; d[1] += inR * m_dubGain; dubWroteLayer = m_dubLayer; }
                else m_dropped.fetch_add(1, std::memory_order_relaxed);
            } else if (m_state != State::Overdubbing) {
                m_dubLayer = -1;                                   // fully punched out
            }
        }
    }
    base.written.store(written, std::memory_order_release);
    if (dubWroteLayer > 0) m_layers[(size_t)dubWroteLayer].dirty.store(true, std::memory_order_release);

    // Publish for the UI and the worker.
    m_prevQpc = qpcNow();
    m_prevFrame = frameStart + (long long)frames;
    m_posShared.store(m_len > 0 ? wrap(m_prevFrame - m_origin, m_len) : written, std::memory_order_relaxed);
    m_activeShared.store(m_active, std::memory_order_release);
    m_totalShared.store(m_total, std::memory_order_release);
    m_stateShared.store((int)m_state, std::memory_order_release);
}

// ── worker thread ──────────────────────────────────────────────────────────
bool Looper::ensureChunks(Layer& l, int count, bool zero) {
    count = std::min(count, kMaxChunks);
    int n = l.nChunks.load(std::memory_order_relaxed);
    for (; n < count; ++n) {
        float* c = l.chunks[(size_t)n];
        if (!c) {
            c = static_cast<float*>(std::calloc(kChunkFloats, sizeof(float)));
            if (!c) return false;
            l.chunks[(size_t)n] = c;
        } else if (zero) {
            std::memset(c, 0, kChunkFloats * sizeof(float));
        }
        l.nChunks.store(n + 1, std::memory_order_release);    // publish after the pointer is set
    }
    return true;
}

void Looper::freeChunksFrom(Layer& l, int first) {
    const int n = l.nChunks.load(std::memory_order_relaxed);
    if (first < n) l.nChunks.store(first, std::memory_order_release);
    for (int i = first; i < kMaxChunks && l.chunks[(size_t)i]; ++i) {
        std::free(l.chunks[(size_t)i]);
        l.chunks[(size_t)i] = nullptr;
    }
}

void Looper::buildPeaks(Layer& l, long long from, long long to) {
    // Level 0: min/max of the mono mix per kPeak0 frames; level 1 per kPeak1.
    from = (from / kPeak1) * kPeak1;
    for (long long g = from; g < to; g += kPeak0) {
        const long long c = g >> kChunkShift;
        if (c >= l.nChunks.load(std::memory_order_acquire)) return;
        float* chunk = l.chunks[(size_t)c];
        const long long off = g & (kChunkFrames - 1);
        float mn = 0.0f, mx = 0.0f;
        const long long end = std::min<long long>(kPeak0, to - g);
        for (long long k = 0; k < end; ++k) {
            const float* s = chunk + 2 * (off + k);
            const float m = 0.5f * (s[0] + s[1]);
            mn = std::min(mn, m); mx = std::max(mx, m);
        }
        float* p0 = chunk + 2 * kChunkFrames + 2 * (size_t)(off / kPeak0);
        std::atomic_ref<float>(p0[0]).store(mn, std::memory_order_relaxed);
        std::atomic_ref<float>(p0[1]).store(mx, std::memory_order_relaxed);
        if (((g + kPeak0) % kPeak1) == 0 || g + kPeak0 >= to) {          // close a level-1 group
            const size_t i1 = (size_t)(off / kPeak1);
            float* q0 = chunk + 2 * kChunkFrames + 2 * kPeak0PerChunk;
            float m1 = 0.0f, x1 = 0.0f;
            const float* src = chunk + 2 * kChunkFrames + 2 * (i1 * (kPeak1 / kPeak0));
            for (int k = 0; k < kPeak1 / kPeak0; ++k) { m1 = std::min(m1, src[2 * k]); x1 = std::max(x1, src[2 * k + 1]); }
            std::atomic_ref<float>(q0[2 * i1]).store(m1, std::memory_order_relaxed);
            std::atomic_ref<float>(q0[2 * i1 + 1]).store(x1, std::memory_order_relaxed);
        }
    }
}

void Looper::workerLoop() {
    constexpr int kAheadChunks = 4;                    // ~2.7 s of headroom at 48 kHz
    uint32_t seenClear = m_clearGen.load(std::memory_order_acquire);
    int64_t lastDubPeaks = 0;
    while (m_workerRun.load(std::memory_order_acquire)) {
        const State st = state();
        Layer& base = m_layers[0];

        // After a clear: release overdub memory, keep a small base reserve.
        const uint32_t gen = m_clearGen.load(std::memory_order_acquire);
        if (gen != seenClear && st == State::Empty) {
            seenClear = gen;
            for (int l = 1; l < kMaxLayers; ++l) freeChunksFrom(m_layers[(size_t)l], 0);
            freeChunksFrom(base, kAheadChunks);
            m_spareIdx.store(-1, std::memory_order_release);
        }

        // Base layer: stay ahead of the write position.
        const long long written = base.written.load(std::memory_order_acquire);
        ensureChunks(base, (int)(written >> kChunkShift) + 1 + kAheadChunks, false);

        // Base peaks, as frames arrive.
        const long long done = base.peaksDone.load(std::memory_order_relaxed);
        const long long ready = (written / kPeak0) * kPeak0;
        if (ready > done) { buildPeaks(base, done, ready); base.peaksDone.store(ready, std::memory_order_release); }

        // Spare overdub layer: allocated and zeroed for one loop length.
        const long long L = loopLength();
        if (L > 0 && !m_spareReady.load(std::memory_order_acquire)) {
            // Always ABOVE every existing layer, redo ones included: a layer
            // you can still redo is never zeroed under you.
            const int idx = m_totalShared.load(std::memory_order_acquire);
            if (idx > 0 && idx < kMaxLayers && (st == State::Playing || st == State::Stopped)) {
                Layer& s = m_layers[(size_t)idx];
                const int need = (int)((L + kChunkFrames - 1) >> kChunkShift);
                s.nChunks.store(0, std::memory_order_release);                 // re-zero recycled memory
                if (ensureChunks(s, need, true)) {
                    s.dirty.store(true, std::memory_order_relaxed);
                    m_spareIdx.store(idx, std::memory_order_release);
                    m_spareReady.store(true, std::memory_order_release);
                }
            }
        }

        // Overdub layer peaks, at most 4x per second.
        const int64_t now = GetTickCount64();
        if (now - lastDubPeaks > 250 && L > 0) {
            lastDubPeaks = now;
            for (int l = 1; l < kMaxLayers; ++l)
                if (m_layers[(size_t)l].dirty.exchange(false, std::memory_order_acq_rel)) buildPeaks(m_layers[(size_t)l], 0, L);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

// ── UI side ────────────────────────────────────────────────────────────────
int Looper::peaks(int layer, long long startFrame, long long endFrame, int buckets,
                  float* outMin, float* outMax) const {
    if (layer < 0 || layer >= kMaxLayers || buckets <= 0 || endFrame <= startFrame) return 0;
    const Layer& l = m_layers[(size_t)layer];
    const long long limit = (layer == 0) ? l.peaksDone.load(std::memory_order_acquire)
                                         : (long long)l.nChunks.load(std::memory_order_acquire) << kChunkShift;
    const double per = (double)(endFrame - startFrame) / buckets;
    const bool useL1 = per >= kPeak1;                    // the pyramid: coarse level when zoomed out
    const long long step = useL1 ? kPeak1 : kPeak0;
    for (int b = 0; b < buckets; ++b) {
        long long a = startFrame + (long long)(b * per), e = startFrame + (long long)((b + 1) * per);
        a = (a / step) * step;
        float mn = 0.0f, mx = 0.0f;
        for (long long g = a; g < std::max(e, a + step) && g < limit; g += step) {
            const long long c = g >> kChunkShift;
            if (c >= l.nChunks.load(std::memory_order_acquire)) break;
            const float* chunk = l.chunks[(size_t)c];
            const long long off = g & (kChunkFrames - 1);
            const float* p = useL1 ? chunk + 2 * kChunkFrames + 2 * kPeak0PerChunk + 2 * (size_t)(off / kPeak1)
                                   : chunk + 2 * kChunkFrames + 2 * (size_t)(off / kPeak0);
            mn = std::min(mn, std::atomic_ref<const float>(p[0]).load(std::memory_order_relaxed));
            mx = std::max(mx, std::atomic_ref<const float>(p[1]).load(std::memory_order_relaxed));
        }
        outMin[b] = mn; outMax[b] = mx;
    }
    return buckets;
}

bool Looper::exportLoop(const std::string& path, SampleFormat fmt) const {
    const long long L = loopLength();
    const int active = layerCount();
    if (L <= 0 || active <= 0) return false;
    const long long xf = std::min<long long>((long long)(0.005 * sampleRate()), L / 4);
    drwav wav;
    drwav_data_format df = makeDrwavFormat(fmt, 2, sampleRate());
    if (!drwav_init_file_write(&wav, path.c_str(), &df, nullptr)) return false;
    WavConverter conv(fmt);
    std::vector<float> buf(2 * 8192);
    for (long long f0 = 0; f0 < L; f0 += 8192) {
        const long long n = std::min<long long>(8192, L - f0);
        for (long long k = 0; k < n; ++k) {
            const long long p = f0 + k;
            float sl = 0.0f, sr = 0.0f;
            if (const float* b = frameAt(m_layers[0], p)) {
                sl = b[0]; sr = b[1];
                if (p < xf) if (const float* t = frameAt(m_layers[0], L + p)) {     // same seam as playback
                    const float g = fadeIn(p, xf);
                    sl = sl * g + t[0] * (1.0f - g); sr = sr * g + t[1] * (1.0f - g);
                }
            }
            for (int l = 1; l < active; ++l)
                if (const float* d = frameAt(m_layers[(size_t)l], p)) { sl += d[0]; sr += d[1]; }
            buf[(size_t)(2 * k)] = sl; buf[(size_t)(2 * k + 1)] = sr;
        }
        conv.write(&wav, buf.data(), (size_t)n, 2);
    }
    drwav_uninit(&wav);
    return true;
}

} // namespace lepp_rec
