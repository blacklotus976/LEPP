// AsioShared.h
// Pieces both ASIO users share: the output API (AsioAPI) and the guitar input
// mode (AsioGuitarInput).
//   - sample-format conversion between ASIO channel buffers and float
//   - ownership of THE driver: the Steinberg host library drives one ASIO
//     driver per process (global state in asio.cpp / asiodrivers.cpp), so only
//     one of the two may hold it at a time.
#pragma once
#ifndef WINDOWS
#define WINDOWS 1
#endif
#ifndef IEEE754_64FLOAT
#define IEEE754_64FLOAT 1
#endif
#include "ASIO/common/asio.h"
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace AsioShared {

// 0 = free, 1 = AsioAPI (output), 2 = AsioGuitarInput
inline std::atomic<int>& driverOwner() { static std::atomic<int> owner{0}; return owner; }
inline bool claimDriver(int who) { int expected = 0; return driverOwner().compare_exchange_strong(expected, who); }
inline void releaseDriver(int who) { int expected = who; driverOwner().compare_exchange_strong(expected, 0); }

// One ASIO channel buffer -> float.
inline void toFloat(const void* src, long type, float* dst, long n) {
    switch (type) {
    case ASIOSTFloat32LSB: std::memcpy(dst, src, n * sizeof(float)); break;
    case ASIOSTInt32LSB:   { const int32_t* p = (const int32_t*)src; for (long i = 0; i < n; ++i) dst[i] = p[i] * (1.0f / 2147483648.0f); } break;
    case ASIOSTInt32LSB24: { const int32_t* p = (const int32_t*)src; for (long i = 0; i < n; ++i) dst[i] = p[i] * (1.0f / 8388608.0f); } break;
    case ASIOSTInt24LSB:   { const uint8_t* b = (const uint8_t*)src;
                             for (long i = 0; i < n; ++i) { int32_t v = (int32_t)((uint32_t)b[3*i] << 8 | (uint32_t)b[3*i+1] << 16 | (uint32_t)b[3*i+2] << 24) >> 8; dst[i] = v * (1.0f / 8388608.0f); } } break;
    case ASIOSTInt16LSB:   { const int16_t* p = (const int16_t*)src; for (long i = 0; i < n; ++i) dst[i] = p[i] * (1.0f / 32768.0f); } break;
    default:               std::memset(dst, 0, n * sizeof(float)); break;
    }
}

// Interleaved stereo float (channel c) -> one ASIO channel buffer.
inline void fromStereo(const float* st, int c, long type, void* dst, long n) {
    auto q = [](float s) { return std::clamp(s, -1.0f, 1.0f); };
    switch (type) {
    case ASIOSTFloat32LSB: { float* d = (float*)dst; for (long i = 0; i < n; ++i) d[i] = st[2*i+c]; } break;
    case ASIOSTInt32LSB:   { int32_t* d = (int32_t*)dst; for (long i = 0; i < n; ++i) d[i] = (int32_t)std::llrint((double)q(st[2*i+c]) * 2147483647.0); } break;
    case ASIOSTInt32LSB24: { int32_t* d = (int32_t*)dst; for (long i = 0; i < n; ++i) d[i] = (int32_t)std::lrintf(q(st[2*i+c]) * 8388607.0f); } break;
    case ASIOSTInt24LSB:   { uint8_t* d = (uint8_t*)dst; for (long i = 0; i < n; ++i) { int32_t v = (int32_t)std::lrintf(q(st[2*i+c]) * 8388607.0f); d[3*i] = (uint8_t)v; d[3*i+1] = (uint8_t)(v >> 8); d[3*i+2] = (uint8_t)(v >> 16); } } break;
    case ASIOSTInt16LSB:   { int16_t* d = (int16_t*)dst; for (long i = 0; i < n; ++i) d[i] = (int16_t)std::lrintf(q(st[2*i+c]) * 32767.0f); } break;
    default:               std::memset(dst, 0, n * 4); break;
    }
}

// Host side of the driver's capability questions (shared answer).
inline long hostMessage(long selector, long value) {
    switch (selector) {
    case kAsioSelectorSupported:
        return (value == kAsioResetRequest || value == kAsioEngineVersion || value == kAsioResyncRequest ||
                value == kAsioLatenciesChanged || value == kAsioSupportsTimeInfo) ? 1L : 0L;
    case kAsioEngineVersion:    return 2L;
    case kAsioSupportsTimeInfo: return 1L;
    case kAsioResetRequest:     return 1L;
    case kAsioResyncRequest:    return 1L;
    case kAsioLatenciesChanged: return 1L;
    default:                    return 0L;
    }
}

} // namespace AsioShared
