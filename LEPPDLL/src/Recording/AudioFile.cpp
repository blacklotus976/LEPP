// AudioFile.cpp -- see AudioFile.h.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "AudioFile.h"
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

float limitLikeSpeakers(std::vector<float>& s, int rate) {
    constexpr float kCeiling = 0.98f;
    const float rel = 1.0f - std::exp(-1.0f / (0.080f * (float)std::max(1, rate)));
    float g = 1.0f, lowest = 1.0f;
    for (size_t i = 0; i + 1 < s.size(); i += 2) {
        float l = s[i], r = s[i + 1];
        if (!std::isfinite(l)) l = 0.0f;
        if (!std::isfinite(r)) r = 0.0f;
        const float peak = std::max(std::fabs(l), std::fabs(r));
        const float want = peak > kCeiling ? kCeiling / peak : 1.0f;
        g = want < g ? want : g + (want - g) * rel;
        if (g > 0.99999f) g = 1.0f;
        s[i] = l * g; s[i + 1] = r * g;
        lowest = std::min(lowest, g);
    }
    return lowest;
}

std::vector<float> resampleStereo(const std::vector<float>& in, int from, int to) {
    if (from == to || from <= 0 || to <= 0) return in;
    const size_t frames = in.size() / 2;
    const size_t outFrames = (size_t)((double)frames * to / from);
    std::vector<float> out(outFrames * 2);
    // Kaiser-windowed sinc, cut just under the lower Nyquist so nothing folds back.
    const double ratio = (double)to / from, cutoff = std::min(1.0, ratio) * 0.97;
    const int half = (int)std::ceil(32.0 / std::min(1.0, cutoff));
    const auto bessel = [](double x) { double s = 1, t = 1; for (int k = 1; k < 24; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; } return s; };
    const double beta = 9.0, denom = bessel(beta), pi = 3.14159265358979323846;
    for (size_t o = 0; o < outFrames; ++o) {
        const double pos = (double)o / ratio;
        const long long c = (long long)std::floor(pos);
        double l = 0, r = 0;
        for (long long i = c - half + 1; i <= c + half; ++i) {
            if (i < 0 || i >= (long long)frames) continue;
            const double d = pos - (double)i, a = d * cutoff;
            const double sinc = std::fabs(a) < 1e-9 ? 1.0 : std::sin(pi * a) / (pi * a);
            const double u = d / half, w = std::fabs(u) >= 1.0 ? 0.0 : bessel(beta * std::sqrt(1.0 - u * u)) / denom;
            const double k = sinc * w * cutoff;
            l += in[(size_t)i * 2] * k; r += in[(size_t)i * 2 + 1] * k;
        }
        out[o * 2] = (float)l; out[o * 2 + 1] = (float)r;
    }
    return out;
}

} // namespace lepp_rec
