// LeppAmpGate.cpp -- lepp_amp.dll: the amp's front door, built WITHOUT AVX (plain SSE2, runs on every 64-bit CPU).
// Checks the CPU once and loads lepp_ampcore_avx2.dll (AVX2 + FMA) or lepp_ampcore_x64.dll (any x64) from its own folder,
// by full path. The AVX2 core is only ever loaded on a CPU that can run it; if the chosen core is missing, nothing loads
// and lepp_amp_create returns NULL (the host shows "amp not available" instead of crashing).
#define LEPP_AMP_EXPORTING
#include "LeppAmp.h"
#include "../../LeppCpu.h"
#include <cstring>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#define LEPP_AMP_EXPORT extern "C" LEPP_AMP_DECL

namespace {
struct Core {
    LeppAmpVersionFn version = nullptr; LeppAmpCreateFn create = nullptr; LeppAmpApplyFn apply = nullptr; LeppAmpProcessFn process = nullptr;
    LeppAmpResetFn reset = nullptr; LeppAmpSettingsFn settings = nullptr; LeppAmpDestroyFn destroy = nullptr; int kind = 0;
};
const Core& core() {
    static const Core c = [] {
        Core k;
        HMODULE self = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&core, &self);
        char path[MAX_PATH] = {}; const DWORD n = GetModuleFileNameA(self, path, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) return k;
        char* slash = std::strrchr(path, '\\'); if (!slash) return k;
        const bool avx2 = leppcpu::hasAvx2Fma();
        const char* name = avx2 ? "lepp_ampcore_avx2.dll" : "lepp_ampcore_x64.dll";
        if ((size_t)(slash + 1 - path) + std::strlen(name) + 1 > sizeof path) return k;
        std::strcpy(slash + 1, name);
        HMODULE h = LoadLibraryExA(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!h) return k;
        k.version = (LeppAmpVersionFn)GetProcAddress(h, "lepp_amp_version");
        k.create = (LeppAmpCreateFn)GetProcAddress(h, "lepp_amp_create");
        k.apply = (LeppAmpApplyFn)GetProcAddress(h, "lepp_amp_apply");
        k.process = (LeppAmpProcessFn)GetProcAddress(h, "lepp_amp_process");
        k.reset = (LeppAmpResetFn)GetProcAddress(h, "lepp_amp_reset");
        k.settings = (LeppAmpSettingsFn)GetProcAddress(h, "lepp_amp_settings");
        k.destroy = (LeppAmpDestroyFn)GetProcAddress(h, "lepp_amp_destroy");
        if (!k.version || !k.create || !k.apply || !k.process || !k.reset || !k.settings || !k.destroy || k.version() != LEPP_AMP_API_VERSION) return Core{};
        k.kind = avx2 ? 2 : 1;
        return k;
    }();
    return c;
}
} // namespace

LEPP_AMP_EXPORT int32_t lepp_amp_version(void) { return LEPP_AMP_API_VERSION; }
LEPP_AMP_EXPORT int32_t lepp_amp_core(void) { return core().kind; }
LEPP_AMP_EXPORT LeppAmp* lepp_amp_create(const char* s, int32_t sr) { return core().create ? core().create(s, sr) : nullptr; }
LEPP_AMP_EXPORT int32_t lepp_amp_apply(LeppAmp* a, const char* s) { return core().apply ? core().apply(a, s) : 0; }
LEPP_AMP_EXPORT void lepp_amp_process(LeppAmp* a, float* x, int32_t n) { if (core().process) core().process(a, x, n); }
LEPP_AMP_EXPORT void lepp_amp_reset(LeppAmp* a) { if (core().reset) core().reset(a); }
LEPP_AMP_EXPORT int32_t lepp_amp_settings(LeppAmp* a, char* o, int32_t c) { return core().settings ? core().settings(a, o, c) : 0; }
LEPP_AMP_EXPORT void lepp_amp_destroy(LeppAmp* a) { if (core().destroy) core().destroy(a); }
