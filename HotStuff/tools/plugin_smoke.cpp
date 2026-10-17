// plugin_smoke: load hotstuff.dll exactly like LEPP's PluginLoader does
// (LoadLibrary + the five C exports), create the effect, run audio through it.
#include "lepp_plugin.h"
#include "ISoundEffect.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <vector>
int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "hotstuff.dll";
    HMODULE h = LoadLibraryA(path);
    if (!h) { std::printf("FAIL LoadLibrary(%s) err %lu\n", path, GetLastError()); return 1; }
    auto abi = (lepp_plugin_abi_version_fn)GetProcAddress(h, "lepp_plugin_abi_version");
    auto cnt = (lepp_plugin_component_count_fn)GetProcAddress(h, "lepp_plugin_component_count");
    auto kind = (lepp_plugin_component_kind_fn)GetProcAddress(h, "lepp_plugin_component_kind");
    auto name = (lepp_plugin_component_name_fn)GetProcAddress(h, "lepp_plugin_component_name");
    auto create = (lepp_plugin_create_fn)GetProcAddress(h, "lepp_plugin_create");
    if (!abi || !cnt || !kind || !name || !create) { std::printf("FAIL missing exports\n"); return 1; }
    std::printf("abi %d, %zu component(s)\n", abi(), cnt());
    for (size_t i = 0; i < cnt(); ++i) std::printf("  [%zu] kind %d '%s'\n", i, kind(i), name(i));
    if (abi() != LEPP_PLUGIN_ABI_VERSION || kind(0) != LEPP_KIND_SOUND_EFFECT) { std::printf("FAIL abi/kind\n"); return 1; }
    ISoundEffect* fx = static_cast<ISoundEffect*>(create(0));
    if (!fx || !fx->init({{"mode", "B"}}, 48000)) { std::printf("FAIL create/init\n"); return 1; }
    std::printf("effect '%s' initialised\n", fx->name());
    const size_t F = 256; std::vector<float> buf(2 * F);
    double phase = 0, eIn = 0, eOut = 0;
    for (int blk = 0; blk < 48000 * 2 / (int)F; ++blk) {
        for (size_t i = 0; i < F; ++i) { float s = (float)(0.3 * (2 * (phase - std::floor(phase)) - 1)); phase += 110.0 / 48000; buf[2 * i] = buf[2 * i + 1] = s; eIn += s * s; }
        if (blk == 20) { INPUT in[2] = {}; (void)in; }
        fx->process(buf.data(), F);
        for (float v : buf) { if (!std::isfinite(v)) { std::printf("FAIL non-finite\n"); return 1; } eOut += v * v / 2; }
    }
    std::printf("2 s processed (dry passthrough until the pedal): in %.1f dB, out %.1f dB\n", 10 * std::log10(eIn), 10 * std::log10(eOut));
    delete fx;
    std::printf("OK\n");
    return 0;
}
