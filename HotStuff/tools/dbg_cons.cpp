// hotstuff_dbg_cons: each consonant held, its level and hiss band against a
// held AH, plus the voicing the engine reports. Dev aid for "the consonants
// are lost".
#include "Reel.h"
#include <cmath>
#include <cstdio>
using namespace hotstuff; using namespace hotstuff_reel;

static void bands(const std::vector<float>& y, size_t a, size_t n, double& tot, double& hi) {
    // total power, and power above 3 kHz (first difference x2 ~ +6 dB/oct is too crude: use a 4th-order-ish
    // high-pass made of two 2-pole sections at 3 kHz).
    tot = 0; hi = 0;
    const double w = PI2 * 3000.0 / FS, k = std::tan(w / 2), q = 0.7071;
    const double norm = 1 / (1 + k / q + k * k), b0 = norm, b1 = -2 * norm, b2 = norm, a1 = 2 * (k * k - 1) * norm, a2 = (1 - k / q + k * k) * norm;
    double s1[2] = {0, 0}, s2[2] = {0, 0};
    for (size_t i = a; i < a + n && i < y.size(); ++i) {
        const double x = y[i];
        tot += x * x;
        double v = b0 * x + s1[0]; s1[0] = b1 * x - a1 * v + s1[1]; s1[1] = b2 * x - a2 * v;
        double u = b0 * v + s2[0]; s2[0] = b1 * v - a1 * u + s2[1]; s2[1] = b2 * v - a2 * u;
        hi += u * u;
    }
}

int main(int argc, char** argv) {
    const double f0 = argc > 1 ? std::atof(argv[1]) : 440.0;
    std::shared_ptr<const VoiceProfile> voice; if (argc > 2) voice = loadVoiceProfile(argv[2]);
    for (Mode m : { Mode::A_Mouth, Mode::B_FullTract }) {
        if (voice && m == Mode::A_Mouth) continue;
        double refT = 0, refH = 0;
        std::printf("%s (note %.0f Hz)\n", m == Mode::A_Mouth ? "throat OFF (A)" : "throat ON (B)", f0);
        for (const char* ph : { "AA", "IY", "UW", "S", "SH", "F", "TH", "HH", "Z", "V", "M", "N", "L" }) {
            Scenario s; s.name = ph; s.seconds = 1.f; s.say = std::string("[") + ph + ":4]";
            if (voice) s.tweak = [&](Settings& st) { st.voice = voice; st.body = voice->body; st.glottis = true; st.character = 1.f; st.topHz = 12000.f; st.wet = 1.f; };
            auto in = guitarNote(1.0, f0);
            float voicing = 0.f; int nv = 0;
            auto y = render(s, m, in, [&](float t, const Engine& e) { if (t > 0.35f && t < 0.65f) { voicing += e.view().voicing; ++nv; } });
            double T, H; bands(y, (size_t)(0.35 * FS), (size_t)(0.3 * FS), T, H);
            if (!std::strcmp(ph, "AA")) { refT = T; refH = H; }
            std::printf("  %-3s level %6.1f dB   >3k %6.1f dB (vs AH's >3k %6.1f)   voicing %.2f\n", ph,
                        10 * std::log10(T / refT + 1e-12), 10 * std::log10(H / refT + 1e-12), 10 * std::log10(H / refH + 1e-12), nv ? voicing / nv : 0.f);
        }
    }
}
