// WavFormat.h
// Sample formats a take can be written in, and the float -> file conversion.
// Conversion always happens on a writer thread, never on the audio thread:
// the engine works in 32-bit float, and every format here is made from that.
//
//   PCM16, PCM24, PCM32 : integer, TPDF-dithered when reducing below 32 bits
//                         (dither turns the quantisation error into a flat,
//                         signal-independent noise floor instead of distortion)
//   Float32             : bit-exact copy of the engine's samples
//   Float64             : 32-bit float samples widened exactly (no rounding).
//                         Gains nothing in accuracy over Float32 (the source is
//                         already float32), but some tools ask for it.
#pragma once
#include <cstdint>
#include <cstring>
#include <cmath>
#include <vector>
#include <algorithm>
#include "dr_wav.h"

namespace lepp_rec {

enum class SampleFormat : int { PCM16 = 0, PCM24 = 1, PCM32 = 2, Float32 = 3, Float64 = 4 };

inline int bitsOf(SampleFormat f) {
    switch (f) {
        case SampleFormat::PCM16:   return 16;
        case SampleFormat::PCM24:   return 24;
        case SampleFormat::PCM32:   return 32;
        case SampleFormat::Float32: return 32;
        case SampleFormat::Float64: return 64;
    }
    return 32;
}
inline bool isFloat(SampleFormat f) { return f == SampleFormat::Float32 || f == SampleFormat::Float64; }
inline const char* formatName(SampleFormat f) {
    switch (f) {
        case SampleFormat::PCM16:   return "16-bit PCM";
        case SampleFormat::PCM24:   return "24-bit PCM";
        case SampleFormat::PCM32:   return "32-bit PCM";
        case SampleFormat::Float32: return "32-bit float";
        case SampleFormat::Float64: return "64-bit float";
    }
    return "?";
}

inline drwav_data_format makeDrwavFormat(SampleFormat f, int channels, int sampleRate) {
    drwav_data_format fmt{};
    fmt.container     = drwav_container_riff;
    fmt.format        = isFloat(f) ? DR_WAVE_FORMAT_IEEE_FLOAT : DR_WAVE_FORMAT_PCM;
    fmt.channels      = (drwav_uint32)channels;
    fmt.sampleRate    = (drwav_uint32)sampleRate;
    fmt.bitsPerSample = (drwav_uint32)bitsOf(f);
    return fmt;
}

// Converts and writes interleaved float samples. `scratch` is the writer
// thread's reusable byte buffer (grows once, then reused). Returns frames written.
class WavConverter {
public:
    explicit WavConverter(SampleFormat f = SampleFormat::Float32) : m_fmt(f) {}
    void setFormat(SampleFormat f) { m_fmt = f; }
    SampleFormat format() const { return m_fmt; }

    uint64_t write(drwav* w, const float* src, size_t frames, int channels) {
        const size_t n = frames * (size_t)channels;
        if (m_fmt == SampleFormat::Float32) return drwav_write_pcm_frames(w, frames, src);
        const size_t bps = (size_t)bitsOf(m_fmt) / 8;
        m_bytes.resize(n * bps);
        uint8_t* out = m_bytes.data();
        switch (m_fmt) {
            case SampleFormat::Float64:
                for (size_t i = 0; i < n; ++i) { const double d = src[i]; std::memcpy(out + i * 8, &d, 8); }
                break;
            case SampleFormat::PCM16:
                for (size_t i = 0; i < n; ++i) {
                    const int32_t v = quantize(src[i], 32767.0);
                    const int16_t s = (int16_t)v; std::memcpy(out + i * 2, &s, 2);
                }
                break;
            case SampleFormat::PCM24:
                for (size_t i = 0; i < n; ++i) {
                    const int32_t v = quantize(src[i], 8388607.0);
                    out[i * 3 + 0] = (uint8_t)(v & 0xFF);
                    out[i * 3 + 1] = (uint8_t)((v >> 8) & 0xFF);
                    out[i * 3 + 2] = (uint8_t)((v >> 16) & 0xFF);
                }
                break;
            case SampleFormat::PCM32:
                for (size_t i = 0; i < n; ++i) {
                    // 32-bit integer has more resolution than float32's 24-bit
                    // mantissa: no dither needed, just round and clamp.
                    const double x = std::clamp((double)src[i], -1.0, 1.0) * 2147483647.0;
                    const int32_t s = (int32_t)std::lround(x); std::memcpy(out + i * 4, &s, 4);
                }
                break;
            default: break;
        }
        return drwav_write_raw(w, m_bytes.size(), out) / (bps * (size_t)channels);
    }

private:
    // TPDF dither: sum of two independent uniform [-0.5, 0.5) LSB values.
    int32_t quantize(float x, double full) {
        const double d = (uniform() + uniform());
        const double v = std::clamp((double)x, -1.0, 1.0) * full + d;
        return (int32_t)std::clamp(std::floor(v + 0.5), -full - 1.0, full);
    }
    double uniform() {
        m_rng ^= m_rng << 13; m_rng ^= m_rng >> 7; m_rng ^= m_rng << 17;
        return (double)(m_rng >> 11) * (1.0 / 9007199254740992.0) - 0.5;
    }
    SampleFormat m_fmt;
    std::vector<uint8_t> m_bytes;
    uint64_t m_rng = 0x9E3779B97F4A7C15ull;
};

} // namespace lepp_rec
