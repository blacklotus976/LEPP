// LeppAmpCore.cpp -- the amp (AmpEffect) behind LeppAmp.h. Built twice: lepp_ampcore_avx2.dll and lepp_ampcore_x64.dll
// (CMakeLists.txt); lepp_amp.dll (LeppAmpGate.cpp) loads the one this CPU can run.
#define LEPP_AMP_EXPORTING
#include "LeppAmp.h"
#include "../AmpEffect.h"
#include <cstring>
#include <map>
#include <new>
#include <string>

#define LEPP_AMP_EXPORT extern "C" LEPP_AMP_DECL

struct LeppAmp { AmpEffect fx; };

namespace {
std::map<std::string, std::string> parse(const char* s) {   // "k=v;k=v" (spaces around keys and values trimmed)
    std::map<std::string, std::string> m; if (!s) return m;
    auto trim = [](std::string t) { const size_t a = t.find_first_not_of(" \t\r\n"), b = t.find_last_not_of(" \t\r\n"); return a == std::string::npos ? std::string() : t.substr(a, b - a + 1); };
    std::string all(s); size_t at = 0;
    while (at <= all.size()) {
        size_t e = all.find(';', at); if (e == std::string::npos) e = all.size();
        const std::string kv = all.substr(at, e - at); const size_t eq = kv.find('=');
        if (eq != std::string::npos) { const std::string k = trim(kv.substr(0, eq)); if (!k.empty()) m[k] = trim(kv.substr(eq + 1)); }
        at = e + 1;
    }
    return m;
}
} // namespace

LEPP_AMP_EXPORT int32_t lepp_amp_version(void) { return LEPP_AMP_API_VERSION; }
LEPP_AMP_EXPORT LeppAmp* lepp_amp_create(const char* settings, int32_t sampleRate) {
    if (sampleRate < 8000 || sampleRate > 768000) return nullptr;
    try { LeppAmp* a = new LeppAmp(); if (!a->fx.init(parse(settings), sampleRate)) { delete a; return nullptr; } return a; }
    catch (...) { return nullptr; }
}
LEPP_AMP_EXPORT int32_t lepp_amp_apply(LeppAmp* a, const char* settings) {
    if (!a) return 0;
    try { a->fx.applySettings(parse(settings)); return 1; } catch (...) { return 0; }
}
LEPP_AMP_EXPORT void lepp_amp_process(LeppAmp* a, float* stereo, int32_t frames) { if (a && stereo && frames > 0) a->fx.process(stereo, (size_t)frames); }
LEPP_AMP_EXPORT void lepp_amp_reset(LeppAmp* a) { if (a) try { a->fx.reset(); } catch (...) {} }
LEPP_AMP_EXPORT int32_t lepp_amp_settings(LeppAmp* a, char* out, int32_t cap) {
    if (!a) return 0;
    try {
        std::string s; for (const auto& kv : a->fx.currentSettings()) { s += kv.first; s += '='; s += kv.second; s += ';'; }
        if (out && cap > 0) { const size_t n = std::min((size_t)cap - 1, s.size()); std::memcpy(out, s.data(), n); out[n] = 0; }
        return (int32_t)s.size() + 1;
    } catch (...) { return 0; }
}
LEPP_AMP_EXPORT void lepp_amp_destroy(LeppAmp* a) { try { delete a; } catch (...) {} }
