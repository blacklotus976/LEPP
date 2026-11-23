// AudioFile.cpp -- see AudioFile.h.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "AudioFile.h"
#include "LookaheadLimiter.h"
#include "../LiveClockBridge.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")

namespace lepp_rec {

bool writeMp3File(const std::string& path, const std::vector<float>& stereo, int rate, std::string& err) {
    err = "Windows could not encode the MP3.";
    std::vector<int16_t> pcm(stereo.size());
    for (size_t i = 0; i < stereo.size(); ++i) pcm[i] = (int16_t)std::lround(std::clamp(stereo[i], -1.0f, 1.0f) * 32767.0f);
    const int wn = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    std::wstring wpath((size_t)std::max(0, wn - 1), L'\0');
    if (wn > 1) MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wpath.data(), wn);

    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(MFStartup(MF_VERSION))) { if (SUCCEEDED(co)) CoUninitialize(); return false; }
    IMFSinkWriter* w = nullptr; IMFMediaType* out = nullptr; IMFMediaType* in = nullptr;
    bool ok = false;
    DWORD stream = 0;
    do {
        if (FAILED(MFCreateSinkWriterFromURL(wpath.c_str(), nullptr, nullptr, &w))) { err = "Could not write the file. Is it open in another program?"; break; }
        if (FAILED(MFCreateMediaType(&out))) break;
        out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); out->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_MP3);
        out->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2); out->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32)rate);
        out->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 320000 / 8);
        if (FAILED(w->AddStream(out, &stream))) break;
        if (FAILED(MFCreateMediaType(&in))) break;
        in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); in->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        in->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2); in->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32)rate);
        in->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16); in->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        in->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32)rate * 4);
        if (FAILED(w->SetInputMediaType(stream, in, nullptr))) break;
        if (FAILED(w->BeginWriting())) break;
        const size_t chunk = (size_t)rate * 2;
        bool fine = true;
        for (size_t at = 0; at < pcm.size() && fine; at += chunk) {
            const size_t n = std::min(chunk, pcm.size() - at);
            IMFMediaBuffer* buf = nullptr; IMFSample* s = nullptr; BYTE* data = nullptr;
            fine = SUCCEEDED(MFCreateMemoryBuffer((DWORD)(n * 2), &buf)) && SUCCEEDED(buf->Lock(&data, nullptr, nullptr));
            if (fine) { memcpy(data, pcm.data() + at, n * 2); buf->Unlock(); buf->SetCurrentLength((DWORD)(n * 2)); fine = SUCCEEDED(MFCreateSample(&s)); }
            if (fine) {
                s->AddBuffer(buf);
                s->SetSampleTime((LONGLONG)(at / 2) * 10000000LL / rate);
                s->SetSampleDuration((LONGLONG)(n / 2) * 10000000LL / rate);
                fine = SUCCEEDED(w->WriteSample(stream, s));
            }
            if (s) s->Release();
            if (buf) buf->Release();
        }
        if (!fine || FAILED(w->Finalize())) break;
        ok = true; err.clear();
    } while (false);
    if (in) in->Release();
    if (out) out->Release();
    if (w) w->Release();
    MFShutdown();
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}

// The same look-ahead limiter as the speakers, on a whole file: its 1.5 ms
// delay is taken back out, so the file stays in time.
float limitLikeSpeakers(std::vector<float>& s, int rate) {
    LookaheadLimiter lim;
    lim.init(rate);
    const size_t L = (size_t)lim.latency(), frames = s.size() / 2;
    s.resize(s.size() + 2 * L, 0.0f);                 // flush the last L samples out
    const float lowest = lim.process(s.data(), frames + L);
    s.erase(s.begin(), s.begin() + (std::ptrdiff_t)(2 * L));
    s.resize(2 * frames);
    return lowest;
}

std::vector<float> resampleStereo(const std::vector<float>& in, int from, int to) {
    if (from == to || from <= 0 || to <= 0) return in;
    // The engine's own converter (LiveClockBridge, best quality: 24 zero
    // crossings, measured -90..-147 dB): AVX, a minute of 192 kHz in well under
    // a second. Its fixed delay (half the filter) is removed, so the file stays
    // exactly in time. (The old per-sample Kaiser recomputation took minutes.)
    const size_t frames = in.size() / 2;
    const size_t outFrames = (size_t)((double)frames * to / from);
    constexpr size_t kChunk = 4096;
    LiveClockBridge bl, br;
    bl.configure(from, to, 24, kChunk, false); br.configure(from, to, 24, kChunk, false);
    bl.alignToFirstSample(); br.alignToFirstSample();   // output 0 = input sample 0: the file stays exactly in time
    const size_t drop = 0;
    const size_t pad = (size_t)bl.taps() + 16;
    std::vector<float> L(kChunk), R(kChunk), oL(bl.maxOut(kChunk) + 16), oR(oL.size());
    std::vector<float> out(outFrames * 2, 0.0f);
    size_t made = 0, written = 0;
    for (size_t at = 0; at < frames + pad && written < outFrames; at += kChunk) {
        const size_t n = std::min(kChunk, frames + pad - at);
        for (size_t i = 0; i < n; ++i) { const size_t f = at + i; L[i] = f < frames ? in[2 * f] : 0.0f; R[i] = f < frames ? in[2 * f + 1] : 0.0f; }
        const size_t gl = bl.process(L.data(), n, oL.data()), gr = br.process(R.data(), n, oR.data());
        const size_t g = std::min(gl, gr);
        for (size_t i = 0; i < g; ++i, ++made) {
            if (made < drop) continue;
            if (written >= outFrames) break;
            out[2 * written] = oL[i]; out[2 * written + 1] = oR[i]; ++written;
        }
    }
    return out;
}

} // namespace lepp_rec
