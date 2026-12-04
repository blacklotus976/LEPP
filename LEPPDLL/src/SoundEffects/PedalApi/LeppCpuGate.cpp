// LeppCpuGate.cpp -- lepp_pedals.dll: the front door, built WITHOUT AVX (plain SSE2, runs on every 64-bit CPU).
// It checks the CPU once and loads one of two builds of the same pedal code from its own folder:
//   lepp_pedcore_avx2.dll  AVX2 + FMA (Intel Haswell 2013+, AMD Excavator 2015+, every Ryzen): the fast one
//   lepp_pedcore_x64.dll   no AVX at all (SimdCompat.h stands in for the intrinsics): any 64-bit CPU
// Nothing AVX runs before the check. If the chosen core is missing, the other is NOT tried blindly: the AVX2 core
// is only ever loaded on a CPU that can run it.
#include <cstdint>
#include <cstdlib>
#include <cstring>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>
#endif
#include "LeppPedal.h"
#include "../LeppCpu.h"

namespace {
bool cpuHasAvx2Fma() { return leppcpu::hasAvx2Fma(); }   // LeppCpu.h

struct Core { LeppPedalCountFn count = nullptr; LeppPedalInfoFn info = nullptr; LeppPedalFuncsFn funcs = nullptr; };

const Core& core() {
    static const Core c = [] {
        Core k;
#if defined(_WIN32)
        HMODULE self = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&core, &self);
        char path[MAX_PATH] = {}; const DWORD n = GetModuleFileNameA(self, path, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) return k;
        char* slash = std::strrchr(path, '\\'); if (!slash) return k;
        const char* name = cpuHasAvx2Fma() ? "lepp_pedcore_avx2.dll" : "lepp_pedcore_x64.dll";
        if ((size_t)(slash + 1 - path) + std::strlen(name) + 1 > sizeof path) return k;
        std::strcpy(slash + 1, name);
        HMODULE h = LoadLibraryExA(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);   // by full path: never a same-named DLL from elsewhere
        if (!h) return k;
        k.count = (LeppPedalCountFn)GetProcAddress(h, "lepp_pedal_count");
        k.info = (LeppPedalInfoFn)GetProcAddress(h, "lepp_pedal_info");
        k.funcs = (LeppPedalFuncsFn)GetProcAddress(h, "lepp_pedal_funcs");
        if (!k.count || !k.info || !k.funcs) k = Core{};
#endif
        return k;
    }();
    return c;
}
} // namespace

extern "C" __declspec(dllexport) int32_t lepp_pedal_count(void) { return core().count ? core().count() : 0; }
extern "C" __declspec(dllexport) const LeppPedalInfo* lepp_pedal_info(int32_t i) { return core().info ? core().info(i) : nullptr; }
extern "C" __declspec(dllexport) const LeppPedalFuncs* lepp_pedal_funcs(int32_t i) { return core().funcs ? core().funcs(i) : nullptr; }
// which core is running, for tests and the about box: 2 = AVX2, 1 = plain x64, 0 = none loaded
extern "C" __declspec(dllexport) int32_t lepp_pedal_core(void) { return !core().count ? 0 : (cpuHasAvx2Fma() ? 2 : 1); }
