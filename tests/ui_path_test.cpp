// ui_path_test.cpp -- every pedal, switched on and turned THROUGH THE SCREEN'S PATH (AmpEffect::uiChange, the function FxUiHost calls
// when a control moves on the screen), with no window. For each pedal: does switching it on change the sound; does each of its knobs,
// moved to its far end, change it. A pedal or knob that changes nothing here is what a player hears as "it does nothing".
//   ui_path_test            -> one line per pedal; "RESULT: ok" or the count of silent switches
#include "SoundEffects/GuitarAmp/AmpEffect.h"
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <vector>

static std::vector<float> guitar(double sr) {   // four plucked notes (Karplus-Strong), then a second of silence
    std::vector<float> x; std::mt19937 rng(1); std::uniform_real_distribution<float> U(-1.f, 1.f);
    for (double f : { 82.41, 146.8, 246.9, 329.6 }) {
        const int L = (int)(sr / f), n = (int)(sr * 0.5); std::vector<float> b((size_t)L); for (auto& v : b) v = U(rng); float p = 0;
        for (int i = 0; i < n; ++i) { const int j = i % L; const float y = b[(size_t)j]; b[(size_t)j] = 0.497f * (y + p); p = y; x.push_back(0.25f * y * std::exp(-i / (0.4f * (float)sr))); }
    }
    x.resize(x.size() + (size_t)sr, 0.0f); return x;
}
static std::vector<float> render(AmpEffect& a, const std::vector<float>& x) {
    std::vector<float> st(x.size() * 2), out; const size_t B = 256;
    for (size_t i = 0; i < x.size(); ++i) st[2 * i] = st[2 * i + 1] = x[i];
    for (size_t at = 0; at + B <= x.size(); at += B) a.process(st.data() + 2 * at, B);
    for (size_t i = 0; i < x.size(); ++i) out.push_back(st[2 * i]);
    return out;
}
static double diffDb(const std::vector<float>& a, const std::vector<float>& b) {
    double e = 0, r = 1e-20; for (size_t i = 0; i < a.size(); ++i) { const double d = a[i] - b[i]; e += d * d; r += (double)b[i] * b[i]; }
    return 10 * std::log10(e / r + 1e-30);
}

int main() {
    _putenv_s("LEPP_NO_AUDIO_IN", "1");   // tests never open the sound card's input (the RPM pedal's foot switch)
    const double sr = 48000; const auto x = guitar(sr);
    AmpEffect probe; probe.init(std::map<std::string, std::string>{}, sr);
    const auto params = probe.uiParams();
    std::vector<std::string> switches; for (const auto& p : params) { const std::string n = p.name; if (n.size() > 7 && n.compare(n.size() - 7, 7, "_bypass") == 0 && n != "amp_bypass" && n.rfind("preamp", 0) && n.rfind("power", 0) && n.rfind("eq_", 0) && n.rfind("bright", 0) && n.rfind("ampstage", 0)) switches.push_back(n); }
    AmpEffect dry; dry.init(std::map<std::string, std::string>{}, sr); const auto base = render(dry, x);
    int silent = 0;
    for (const auto& sw : switches) {
        AmpEffect a; a.init(std::map<std::string, std::string>{}, sr);
        const int i = a.uiIndexOf(sw); if (i < 0) continue;
        a.uiChange(i, 1.0f); a.serviceTick(); const auto on = render(a, x);
        const double d = diffDb(on, base);
        const std::string pre = sw.substr(0, sw.size() - 7) + "_";
        std::string dead;
        for (const auto& p : params) {
            const std::string n = p.name; if (n.rfind(pre, 0) != 0 || n == sw || n.find("_ext") != std::string::npos) continue;   // _ext: a real audio input (never opened by a test)
            AmpEffect b; b.init(std::map<std::string, std::string>{}, sr); b.uiChange(b.uiIndexOf(sw), 1.0f); b.serviceTick();
            const int k = b.uiIndexOf(n); const float cur = p.iptr ? (float)*p.iptr : (p.ptr ? *p.ptr : 0.f);
            b.uiChange(k, std::fabs(p.hi - cur) >= std::fabs(cur - p.lo) ? p.hi : p.lo); b.serviceTick();
            if (diffDb(render(b, x), on) < -100) dead += n + " ";
        }
        const bool gen = sw == "engine_bypass" || sw == "rain_bypass" || sw == "drums_bypass";
        const bool nothing = d < -60 && sw != "tuner_bypass" && sw != "loop_bypass" && sw != "rpm_bypass" && sw != "ngate_bypass";   // these act on nothing a clean pluck has (tuning, a recording, partners, hiss)
        silent += nothing;
        std::printf("%-16s on: %7.1f dB%s%s   knobs that change nothing: %s\n", sw.c_str(), d, nothing ? "  <-- DOES NOTHING" : "", gen ? " (generator)" : "", dead.empty() ? "-" : dead.c_str());
    }
    std::printf("RESULT: %s\n", silent ? (std::to_string(silent) + " pedal(s) do nothing when switched on from the screen").c_str() : "ok");
    return silent ? 1 : 0;
}
