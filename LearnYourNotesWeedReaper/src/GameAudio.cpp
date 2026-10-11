// GameAudio.cpp
#include "GameAudio.h"
#include <portaudio.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace wr {

static constexpr float kTwoPi = 6.28318530717959f;

static int paCb(const void*, void*, unsigned long, const PaStreamCallbackTimeInfo*, PaStreamCallbackFlags, void*);

GameAudio::GameAudio() {}
GameAudio::~GameAudio() { close(); }

double GameAudio::steadyNow() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool GameAudio::open() {
    if (stream_) return true;
    if (const char* s = std::getenv("WEEDREAPER_SILENT")) { if (*s && *s != '0') vol_ = 0.0f; }   // dev/test: run without making noise
    if (Pa_Initialize() != paNoError) { err_ = "PortAudio could not start"; return false; }
    paInit_ = true;

    // Prefer WASAPI (shared): low latency without taking the device exclusively.
    PaDeviceIndex dev = paNoDevice;
    const PaHostApiIndex hi = Pa_HostApiTypeIdToHostApiIndex(paWASAPI);
    if (hi >= 0) { if (const PaHostApiInfo* h = Pa_GetHostApiInfo(hi)) dev = h->defaultOutputDevice; }
    if (dev == paNoDevice) dev = Pa_GetDefaultOutputDevice();
    if (dev == paNoDevice) { err_ = "no audio output device"; close(); return false; }
    const PaDeviceInfo* di = Pa_GetDeviceInfo(dev);
    if (!di) { err_ = "no audio device info"; close(); return false; }

    fs_ = di->defaultSampleRate > 8000 ? di->defaultSampleRate : 48000.0;
    PaStreamParameters sp{};
    sp.device = dev; sp.channelCount = 2; sp.sampleFormat = paFloat32;
    sp.suggestedLatency = di->defaultLowOutputLatency;
    sp.hostApiSpecificStreamInfo = nullptr;
    PaStream* s = nullptr;
    PaError e = Pa_OpenStream(&s, nullptr, &sp, fs_, 256, paClipOff, &paCb, this);
    if (e != paNoError) { err_ = std::string("could not open the audio output: ") + Pa_GetErrorText(e); close(); return false; }
    if ((e = Pa_StartStream(s)) != paNoError) { err_ = std::string("could not start the audio output: ") + Pa_GetErrorText(e); Pa_CloseStream(s); close(); return false; }
    stream_ = s;
    if (const PaStreamInfo* si = Pa_GetStreamInfo(s)) outLat_ = si->outputLatency;
    err_.clear();
    return true;
}

void GameAudio::close() {
    if (stream_) { Pa_StopStream((PaStream*)stream_); Pa_CloseStream((PaStream*)stream_); stream_ = nullptr; }
    if (paInit_) { Pa_Terminate(); paInit_ = false; }
}

void GameAudio::push(const Msg& m) {
    const uint32_t w = w_.load(std::memory_order_relaxed);
    const uint32_t r = r_.load(std::memory_order_acquire);
    if (w - r >= (uint32_t)kRing) return;                          // full: drop (never block the caller)
    ring_[w % kRing] = m;
    w_.store(w + 1, std::memory_order_release);
}

void GameAudio::metronomeStart(double bpm, double startAtSteady) { Msg m; m.cmd = Cmd::MetroStart; m.a = bpm; m.b = startAtSteady; push(m); }
void GameAudio::metronomeStop()      { Msg m; m.cmd = Cmd::MetroStop; push(m); }
void GameAudio::setAudible(bool a)   { Msg m; m.cmd = Cmd::Audible; m.i = a ? 1 : 0; push(m); }
void GameAudio::setVolume(float v)   { Msg m; m.cmd = Cmd::Volume; m.a = v; push(m); }
void GameAudio::pluck(int midi, float vel, double dur, double delay) { Msg m; m.cmd = Cmd::Pluck; m.i = midi; m.a = vel; m.b = dur; m.c = delay; push(m); }
void GameAudio::tick(bool accent)    { Msg m; m.cmd = Cmd::Blip; m.i = accent ? 1 : 0; push(m); }
void GameAudio::chime()              { Msg m; m.cmd = Cmd::Chime; push(m); }
void GameAudio::buzz()               { Msg m; m.cmd = Cmd::Buzz; push(m); }

static int paCb(const void*, void* out, unsigned long frames, const PaStreamCallbackTimeInfo* timeInfo,
                PaStreamCallbackFlags, void* user) {
    return static_cast<GameAudio*>(user)->render(static_cast<float*>(out), frames, timeInfo);
}

void GameAudio::startOneShot(float f0, float f1, float sec, float gain, float delaySec, int shape) {
    for (auto& s : shots_) if (!s.active) {
        s.active = true; s.f0 = f0; s.f1 = f1; s.phase = 0; s.gain = gain; s.shape = shape;
        s.len = std::max(1, (int)(sec * fs_)); s.age = 0; s.delay = (int)(delaySec * fs_);
        return;
    }
}

void GameAudio::startPluck(int midi, float vel, double dur, double delay) {
    Pluck* v = nullptr;
    for (auto& p : plucks_) if (!p.active) { v = &p; break; }
    if (!v) { v = &plucks_[0]; for (auto& p : plucks_) if (p.samplesLeft < v->samplesLeft) v = &p; }   // steal the oldest
    const float f = 440.0f * std::pow(2.0f, (float)(midi - 69) / 12.0f);
    int n = (int)std::lround(fs_ / f);
    n = std::clamp(n, 8, 4095);
    v->n = n; v->pos = 0; v->lp = 0; v->active = true; v->released = false;
    v->gain = 0.34f * std::clamp(vel, 0.0f, 1.0f);
    v->decay = 0.9972f - 0.00004f * std::min(60.0f, (float)(midi - 40));     // high strings die faster
    v->samplesLeft = (int)(dur * fs_) + (int)(delay * fs_);
    v->delayLeft = (int)(delay * fs_);
    for (int i = 0; i < n; ++i) {                                              // pick: noise burst, smoothed a little
        rng_ = rng_ * 1664525u + 1013904223u;
        const float x = ((rng_ >> 8) * (1.0f / 8388608.0f)) - 1.0f;
        v->buf[i] = x;
    }
    for (int i = 1; i < n; ++i) v->buf[i] = 0.55f * v->buf[i] + 0.45f * v->buf[i - 1];
}

int GameAudio::render(float* out, unsigned long frames, const void* timeInfoV) {
    const PaStreamCallbackTimeInfo* ti = static_cast<const PaStreamCallbackTimeInfo*>(timeInfoV);
    // steady-clock <-> stream-clock offset, smoothed
    const double nowS = steadyNow();
    const double off = nowS - ti->currentTime;
    if (!clockInit_) { clockOff_ = off; clockInit_ = true; } else clockOff_ = clockOff_ * 0.95 + off * 0.05;
    const double dac0 = (ti->outputBufferDacTime > 0) ? ti->outputBufferDacTime : ti->currentTime + outLat_;

    // control messages
    for (uint32_t r = r_.load(std::memory_order_relaxed); r != w_.load(std::memory_order_acquire); ++r) {
        const Msg& m = ring_[r % kRing];
        switch (m.cmd) {
            case Cmd::MetroStart: metroOn_ = true; metroPeriod_ = 60.0 / std::max(20.0, m.a); nextBeat_ = m.b; beatNo_ = 0; break;
            case Cmd::MetroStop:  metroOn_ = false; break;
            case Cmd::Audible:    audible_ = m.i != 0; break;
            case Cmd::Volume:     vol_ = (float)std::clamp(m.a, 0.0, 1.0); break;
            case Cmd::Pluck:      startPluck(m.i, (float)m.a, m.b, m.c); break;
            case Cmd::Blip:       startOneShot(m.i ? 1320.f : 880.f, m.i ? 1320.f : 880.f, 0.07f, 0.16f, 0, 0); break;
            case Cmd::Chime:      startOneShot(784.f, 784.f, 0.40f, 0.20f, 0.00f, 1);
                                  startOneShot(988.f, 988.f, 0.40f, 0.20f, 0.07f, 1);
                                  startOneShot(1319.f, 1319.f, 0.55f, 0.22f, 0.14f, 1); break;
            case Cmd::Buzz:       startOneShot(118.f, 82.f, 0.32f, 0.22f, 0, 2); break;
        }
        r_.store(r + 1, std::memory_order_release);
    }

    const double dt = 1.0 / fs_;
    for (unsigned long i = 0; i < frames; ++i) {
        float s = 0.0f;

        // ── metronome click, fired on the frame whose HEARD time reaches the beat ──
        if (metroOn_) {
            const double t = clockOff_ + dac0 + (double)i * dt;
            if (t >= nextBeat_) {
                if (t - nextBeat_ > metroPeriod_) nextBeat_ += std::floor((t - nextBeat_) / metroPeriod_) * metroPeriod_;   // far behind: skip ahead on the grid
                if (audible_) {
                    const bool accent = (beatNo_ % 4) == 0;
                    clickEnv_ = accent ? 1.0f : 0.8f; clickPhase_ = 0; clickFreq_ = accent ? 3400.f : 2500.f;
                }
                nextBeat_ += metroPeriod_; ++beatNo_;
            }
        }
        if (clickEnv_ > 0.0005f) {
            rng_ = rng_ * 1664525u + 1013904223u;
            const float n = ((rng_ >> 8) * (1.0f / 8388608.0f)) - 1.0f;
            s += (std::sin(clickPhase_) * 0.8f + n * 0.2f) * clickEnv_ * 0.30f;
            clickPhase_ += kTwoPi * clickFreq_ / (float)fs_;
            if (clickPhase_ > kTwoPi) clickPhase_ -= kTwoPi;
            clickEnv_ *= std::exp(-1.0f / (0.004f * (float)fs_));
        }

        // ── plucked strings ──
        for (auto& p : plucks_) {
            if (!p.active) continue;
            if (p.delayLeft > 0) { --p.delayLeft; continue; }
            const float y = p.buf[p.pos];
            const int nx = (p.pos + 1 == p.n) ? 0 : p.pos + 1;
            const float dec = p.released ? 0.93f : p.decay;
            p.buf[p.pos] = 0.5f * (p.buf[p.pos] + p.buf[nx]) * dec;
            p.pos = nx;
            p.lp += 0.55f * (y - p.lp);
            s += p.lp * p.gain;
            if (--p.samplesLeft <= 0) p.released = true;
            if (p.released && std::fabs(p.lp) < 1e-4f && std::fabs(y) < 1e-4f) p.active = false;
        }

        // ── one-shot cues ──
        for (auto& o : shots_) {
            if (!o.active) continue;
            if (o.delay > 0) { --o.delay; continue; }
            const float u = (float)o.age / (float)o.len;
            const float f = o.f0 + (o.f1 - o.f0) * u;
            float env = (o.age < (int)(o.attack * (float)fs_)) ? (float)o.age / (o.attack * (float)fs_) : std::exp(-4.5f * u);
            float v;
            if (o.shape == 2) v = (o.phase < 3.14159f ? 1.f : -1.f) * 0.6f + std::sin(o.phase) * 0.4f;     // buzz
            else if (o.shape == 1) v = std::sin(o.phase) + 0.25f * std::sin(2 * o.phase);                   // chime
            else v = std::sin(o.phase);
            s += v * env * o.gain;
            o.phase += kTwoPi * f / (float)fs_;
            if (o.phase > kTwoPi) o.phase -= kTwoPi;
            if (++o.age >= o.len) o.active = false;
        }

        s = std::tanh(s * vol_ * 1.2f);                                // gentle limiter
        out[2 * i] = s; out[2 * i + 1] = s;
    }
    return paContinue;
}

} // namespace wr
