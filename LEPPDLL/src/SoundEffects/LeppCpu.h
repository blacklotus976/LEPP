// LeppCpu.h -- which build of the DSP this CPU can run. Include ONLY in files built for plain x64 (/arch:SSE2): the
// front doors lepp_pedals.dll and lepp_amp.dll. A file built for AVX2 may use AVX before it ever gets here.
#pragma once
#include <cstdlib>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace leppcpu {
// AVX2 + FMA, and the OS saves the 256-bit registers. (BMI1/2 come with AVX2 on every CPU that has it.)
// Test hook: LEPP_CPU_PRETEND_OLD=1 makes this machine look like one without AVX2.
inline bool detectAvx2Fma() {
    if (const char* e = std::getenv("LEPP_CPU_PRETEND_OLD")) if (e[0] == '1') return false;
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int r[4] = {};
    __cpuid(r, 0); if (r[0] < 7) return false;
    __cpuid(r, 1);
    const bool osxsave = (r[2] & (1 << 27)) != 0, avx = (r[2] & (1 << 28)) != 0, fma = (r[2] & (1 << 12)) != 0;
    if (!osxsave || !avx || !fma) return false;
    if ((_xgetbv(0) & 6) != 6) return false;
    __cpuidex(r, 7, 0);
    return (r[1] & (1 << 5)) != 0;
#else
    return false;
#endif
}
inline bool hasAvx2Fma() { static const bool ok = detectAvx2Fma(); return ok; }
} // namespace leppcpu
