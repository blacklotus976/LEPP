#include "hotstuff/Phonemes.h"
#include <string>

namespace hotstuff {

namespace {
constexpr uint32_t ALL = (1u << ART_COUNT) - 1;
constexpr uint32_t B(int a) { return 1u << a; }
constexpr uint32_t LIPS = B(LIP_ROUND) | B(LIP_SPREAD) | B(LIP_PROTRUDE) | B(LIP_UPPER) | B(LIP_LOWER);
constexpr uint32_t TIP  = B(TIP_UP) | B(TIP_FWD) | B(TIP_OUT) | B(TIP_LAT);
constexpr uint32_t BODY = B(TB_X) | B(TB_Y);

//                 jaw   tb_x   tb_y  tip_up tip_fwd tip_out tip_lat round spread prot  lipU  lipL  velum
#define POSE(...) Pose{__VA_ARGS__}

std::vector<PhonemeDef> makeTable() {
    std::vector<PhonemeDef> t = {
    // ── Vowels (all articulators; velum closed). Calibrated: tools/calibrate ──
    {"IY", PKind::Vowel, POSE(0.150f, 0.600f, 1.500f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, 1.000f, 0.000f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},   // hand-placed: F2 ceiling, see README
    {"IH", PKind::Vowel, POSE(0.488f, 0.621f, 1.378f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, 0.422f, 0.001f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},
    {"EY", PKind::Vowel, POSE(0.752f, 0.374f, 1.500f, 0.000f, 0.000f, 0.000f, 0.000f, 0.098f, 1.000f, 0.337f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},
    {"EH", PKind::Vowel, POSE(0.936f, 0.459f, 0.834f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, 0.310f, 0.000f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},
    {"AE", PKind::Vowel, POSE(1.000f, 0.354f, 1.292f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, 0.942f, 0.065f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},
    {"AA", PKind::Vowel, POSE(1.000f, -0.022f, -0.546f, 0.000f, 0.000f, 0.000f, 0.000f, 0.006f, 1.000f, 0.338f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},
    {"AO", PKind::Vowel, POSE(0.960f, -0.403f, -1.234f, 0.000f, 0.000f, 0.000f, 0.000f, 0.357f, 0.124f, 0.284f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},
    {"OW", PKind::Vowel, POSE(0.632f, -0.734f, -1.176f, 0.000f, 0.000f, 0.000f, 0.000f, 0.974f, 0.000f, 0.542f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},
    {"UH", PKind::Vowel, POSE(0.295f, -0.638f, 1.008f, 0.000f, 0.000f, 0.000f, 0.000f, 0.976f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},
    {"UW", PKind::Vowel, POSE(0.313f, -0.880f, 1.168f, 0.000f, 0.000f, 0.000f, 0.000f, 0.950f, 0.028f, 0.972f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},
    {"AH", PKind::Vowel, POSE(0.706f, -0.242f, -0.533f, 0.000f, 0.000f, 0.000f, 0.000f, 0.561f, 0.000f, 0.290f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},
    {"ER", PKind::Vowel, POSE(0.155f, -0.707f, 0.586f, 1.200f, -1.000f, 0.000f, 0.000f, 0.670f, 0.271f, 0.408f, 0.000f, 0.000f, 0.000f), ALL, true, nullptr, -1, 0, 0, 0},

    // ── Stops: full closure at the place, release burst; voiceless -> aspiration ──
    {"P", PKind::Stop, POSE(0.12f,0,0,0,0,0,0,0,0,0,0,1.0f,0), B(JAW)|LIPS, false, "lips", 0.0f, 0, 1.0f, 45},
    {"B", PKind::Stop, POSE(0.12f,0,0,0,0,0,0,0,0,0,0,1.0f,0), B(JAW)|LIPS, true,  "lips", 0.0f, 0, 0.6f, 0},
    {"T", PKind::Stop, POSE(0.15f,0,0,1.0f,0.2f,0,0,0,0,0,0,0,0), B(JAW)|TIP, false, "ridge", 0.0f, 0, 1.0f, 55},
    {"D", PKind::Stop, POSE(0.15f,0,0,1.0f,0.2f,0,0,0,0,0,0,0,0), B(JAW)|TIP, true,  "ridge", 0.0f, 0, 0.6f, 0},
    {"K", PKind::Stop, POSE(0.20f,-0.4f,1.4f,0,0,0,0,0,0,0,0,0,0), B(JAW)|BODY, false, "velar", 0.0f, 0, 1.0f, 65},
    {"G", PKind::Stop, POSE(0.20f,-0.4f,1.4f,0,0,0,0,0,0,0,0,0,0), B(JAW)|BODY, true,  "velar", 0.0f, 0, 0.6f, 0},

    // ── Nasals: oral closure + open velum ──
    {"M",  PKind::Nasal, POSE(0.12f,0,0,0,0,0,0,0,0,0,0,1.0f,1.0f), B(JAW)|LIPS|B(VELUM), true, "lips",  0.0f, 0, 0, 0},
    {"N",  PKind::Nasal, POSE(0.15f,0,0,1.0f,0.2f,0,0,0,0,0,0,0,1.0f), B(JAW)|TIP|B(VELUM), true, "ridge", 0.0f, 0, 0, 0},
    {"NG", PKind::Nasal, POSE(0.20f,-0.4f,1.4f,0,0,0,0,0,0,0,0,0,1.0f), B(JAW)|BODY|B(VELUM), true, "velar", 0.0f, 0, 0, 0},

    // ── Fricatives: narrow channel -> turbulence ──
    {"F",  PKind::Fricative, POSE(0.10f,0,0,0,0,0,0,0,0,0,0.2f,0.75f,0), B(JAW)|LIPS, false, "lips", 0.06f, 1.0f, 0, 0},
    {"V",  PKind::Fricative, POSE(0.10f,0,0,0,0,0,0,0,0,0,0.2f,0.75f,0), B(JAW)|LIPS, true,  "lips", 0.08f, 0.5f, 0, 0},
    {"TH", PKind::Fricative, POSE(0.15f,0,0,0.3f,1.0f,0.25f,0,0,0,0,0,0,0), B(JAW)|TIP, false, "teeth", 0.10f, 0.8f, 0, 0},
    {"DH", PKind::Fricative, POSE(0.15f,0,0,0.3f,1.0f,0.25f,0,0,0,0,0,0,0), B(JAW)|TIP, true,  "teeth", 0.12f, 0.4f, 0, 0},
    {"S",  PKind::Fricative, POSE(0.08f,0,0,0.85f,0.6f,0,0,0,0.4f,0,0,0,0), B(JAW)|TIP|B(LIP_SPREAD), false, "ridge", 0.05f, 1.3f, 0, 0},
    {"Z",  PKind::Fricative, POSE(0.08f,0,0,0.85f,0.6f,0,0,0,0.4f,0,0,0,0), B(JAW)|TIP|B(LIP_SPREAD), true,  "ridge", 0.06f, 0.6f, 0, 0},
    {"SH", PKind::Fricative, POSE(0.10f,0.2f,0.5f,0.7f,-0.3f,0,0,0.85f,0,0.9f,0,0,0), B(JAW)|TIP|BODY|LIPS, false, "postalv", 0.10f, 1.2f, 0, 0},
    {"ZH", PKind::Fricative, POSE(0.10f,0.2f,0.5f,0.7f,-0.3f,0,0,0.85f,0,0.9f,0,0,0), B(JAW)|TIP|BODY|LIPS, true,  "postalv", 0.12f, 0.6f, 0, 0},
    {"HH", PKind::Aspirate, POSE(0,0,0,0,0,0,0,0,0,0,0,0,0), 0, false, "glottis", -1, 0, 0, 0},

    // ── Approximants ──
    {"L",  PKind::Approximant, POSE(0.20f,0,0,1.0f,0.2f,0,0,0,0,0,0,0,0), B(JAW)|TIP, true, "ridge", 0.35f, 0, 0, 0},
    // Alveolar trill (rolled r): the tip, held lightly at the ridge, is pushed
    // off by the air and snaps back (Bernoulli) ~27 times a second -- the
    // tube opens and closes at the ridge (Barry 1997: 25-30 Hz; Sole 2002).
    {"RR", PKind::Trill, POSE(0.22f,0,0,0.9f,0.25f,0,0,0,0,0,0,0,0), B(JAW)|TIP, true, "ridge", 0.35f, 0, 0, 0},
    {"R",  PKind::Approximant, POSE(0.20f,-0.2f,0.3f,0.6f,-1.0f,0,0,0.4f,0,0.3f,0,0,0), B(JAW)|TIP|BODY|LIPS, true, "postalv", 0.40f, 0, 0, 0},
    {"W",  PKind::Approximant, POSE(0.12f,-0.7f,1.0f,0,0,0,0,1.0f,0,1.0f,0,0,0), B(JAW)|BODY|LIPS, true, "lips", 0.15f, 0, 0, 0},
    {"Y",  PKind::Approximant, POSE(0.10f,1.0f,1.25f,0,0,0,0,0,0.4f,0,0,0,0), B(JAW)|BODY|B(LIP_SPREAD), true, "palate", 0.15f, 0, 0, 0},

    // ── Silence: mouth closed, nothing sounds ──
    {"_",  PKind::Silence, POSE(0.05f,0,0,0,0,0,0,0,0,0,0,0.6f,0), B(JAW)|LIPS, false, "lips", 0.0f, 0, 0, 0},
    };
    return t;
}
} // namespace

std::vector<PhonemeDef>& phonemeTableMutable() { static std::vector<PhonemeDef> t = makeTable(); return t; }
const std::vector<PhonemeDef>& phonemeTable() { return phonemeTableMutable(); }

namespace {
struct ModeARow { const char* sym; Pose pose; };
// Calibrated by tools/calibrate A (same search, source at the back of the mouth).
const ModeARow kModeA[] = {
#include "ModeAPoses.inc"
};
} // namespace

const Pose* modeAPose(int idx) {
    auto& t = phonemeTable();
    if (idx < 0 || idx >= (int)t.size()) return nullptr;
    for (auto& r : kModeA) if (r.sym && std::string(r.sym) == t[idx].sym) return &r.pose;
    return nullptr;
}
const Pose& poseFor(int idx, bool modeA) {
    if (modeA) if (const Pose* p = modeAPose(idx)) return *p;
    return phonemeTable()[idx].pose;
}

int phonemeIndex(const std::string& sym) {
    auto& t = phonemeTable();
    for (size_t i = 0; i < t.size(); ++i) if (sym == t[i].sym) return (int)i;
    return -1;
}
const PhonemeDef* findPhoneme(const std::string& sym) {
    int i = phonemeIndex(sym);
    return i < 0 ? nullptr : &phonemeTable()[i];
}

} // namespace hotstuff
