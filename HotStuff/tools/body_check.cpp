// body_check: put the physical mouth (assets/mouth.hsb) through every shape
// and MEASURE it -- penetration, volume, inverted tissue, landmark motion vs
// real anatomical ranges, cost per frame. Optional: dump posed meshes (.obj).
//   body_check <mouth.hsb> [objdir]
#include "../plugin/MouthBody.h"
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <string>

using namespace hotstuff;
using namespace hotstuff_ui;

// Same path as the plugin: the requested shape goes through the anatomy limits.
static Pose make(std::initializer_list<std::pair<Art, float>> kv) { Pose p{}; for (auto& [a, v] : kv) p[a] = v; return applyAnatomy(p, Body{}); }

static void dumpObj(const MouthBody& b, const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "w"); if (!f) return;
    int base = 1;
    for (const auto& p : b.parts()) {
        if (p.material == 3) continue;
        std::fprintf(f, "o %s\n", p.name.c_str());
        for (int i = 0; i < p.nf; ++i) std::fprintf(f, "v %.4f %.4f %.4f\n", p.pos[3 * i], p.pos[3 * i + 1], p.pos[3 * i + 2]);
        for (size_t t = 0; t < p.tris.size(); t += 3) std::fprintf(f, "f %d %d %d\n", base + p.tris[t], base + p.tris[t + 1], base + p.tris[t + 2]);
        base += p.nf;
    }
    std::fclose(f);
}

int main(int argc, char** argv) {
    MouthBody body;
    if (!body.load(argc > 1 ? argv[1] : "assets/mouth.hsb")) { std::printf("load failed: %s\n", body.error().c_str()); return 1; }
    const std::string objdir = argc > 2 ? argv[2] : "";
    const char* L[] = {"upper", "lower", "upper_edge", "lower_edge", "corner_l", "corner_r", "tip", "incisor_lo", "incisor_up"};
    float rest[9][3];
    body.settle(Pose{}, 0.5f);
    for (int i = 0; i < 9; ++i) body.probe(L[i], rest[i]);
    auto S0 = body.stats();
    std::printf("%s", body.meshSummary().c_str());
    std::printf("rest: vol face %.4f tongue %.4f, J [%.3f %.3f], inverted %d, speed %.2f cm/s, teeth pen %.3f\n",
                S0.volFace, S0.volTongue, S0.minJ, S0.maxJ, S0.inverted, S0.maxSpeed, S0.maxPenTeeth);

    struct Case { const char* name; Pose p; const char* expect; };
    Case cases[] = {
        {"AA (jaw open)", make({{JAW, 1.f}}), "incisors apart ~2 cm; lower lip follows the jaw; upper lip stays"},
        {"OO (round)", make({{LIP_ROUND, 1.f}, {LIP_PROTRUDE, 0.6f}, {JAW, 0.25f}}), "corners in ~0.6-0.9 cm each, lips forward ~0.4-0.7 cm"},
        {"EE (spread)", make({{LIP_SPREAD, 1.f}, {JAW, 0.2f}}), "corners out ~0.5-0.8 cm and back"},
        {"protrude", make({{LIP_PROTRUDE, 1.f}}), "lips forward ~0.5 cm"},
        {"upper raise", make({{LIP_UPPER, 1.f}, {JAW, 0.3f}}), "upper lip up ~0.3-0.5 cm"},
        {"lower drop", make({{LIP_LOWER, -1.f}, {JAW, 0.3f}}), "lower lip down ~0.4-0.6 cm"},
        {"F (lower lip up)", make({{LIP_LOWER, 1.f}, {JAW, 0.15f}}), "lower lip up toward the upper teeth"},
        {"tongue out", make({{TIP_OUT, 1.f}, {JAW, 0.45f}}), "tip ~1.5-2.5 cm past the lips"},
        {"tongue out left", make({{TIP_OUT, 1.f}, {TIP_LAT, -1.f}, {JAW, 0.45f}}), "tip swings left"},
        {"tongue out right", make({{TIP_OUT, 1.f}, {TIP_LAT, 1.f}, {JAW, 0.45f}}), "tip swings right"},
        {"tip up (L/T)", make({{TIP_UP, 1.f}, {JAW, 0.3f}}), "tip rises to the ridge"},
        {"body high (EE/K)", make({{TB_Y, 1.5f}, {JAW, 0.3f}}), "dorsum up"},
        {"body low/back (AA)", make({{TB_Y, -1.5f}, {TB_X, -1.f}, {JAW, 1.f}}), "dorsum down/back"},
    };
    int fails = 0;
    for (auto& c : cases) {
        body.settle(Pose{}, 0.4f);
        static const float settleS = std::getenv("HS_SETTLE") ? (float)std::atof(std::getenv("HS_SETTLE")) : 0.5f;
        body.settle(c.p, settleS);
        float q[9][3];
        for (int i = 0; i < 9; ++i) body.probe(L[i], q[i]);
        auto S = body.stats();
        auto dv = [&](int i) { return std::string(); };
        (void)dv;
        std::printf("\n%-20s (%s)\n", c.name, c.expect);
        std::printf("  upper lip  d=(%+.2f %+.2f %+.2f)   lower lip d=(%+.2f %+.2f %+.2f)\n",
                    q[0][0] - rest[0][0], q[0][1] - rest[0][1], q[0][2] - rest[0][2], q[1][0] - rest[1][0], q[1][1] - rest[1][1], q[1][2] - rest[1][2]);
        std::printf("  corner L   d=(%+.2f %+.2f %+.2f)   corner R  d=(%+.2f %+.2f %+.2f)\n",
                    q[4][0] - rest[4][0], q[4][1] - rest[4][1], q[4][2] - rest[4][2], q[5][0] - rest[5][0], q[5][1] - rest[5][1], q[5][2] - rest[5][2]);
        std::printf("  lip gap %.2f cm (rest %.2f)   incisor gap %.2f cm   tongue tip (%+.2f %+.2f %+.2f), %.2f cm past the lower lip\n",
                    S.lipGap, S0.lipGap, q[8][1] - q[7][1], q[6][0], q[6][1], q[6][2], q[6][2] - q[1][2]);
        std::printf("  vol face %.4f tongue %.4f  J [%.3f %.3f] inverted %d  pen teeth %.3f lining %.3f soft %.3f  speed %.2f  %.1f ms/frame\n",
                    S.volFace, S.volTongue, S.minJ, S.maxJ, S.inverted, S.maxPenTeeth, S.maxPenLining, S.maxPenLips, S.maxSpeed, body.lastStepMs() * 0.5f);
        if (S.inverted) std::printf("  most compressed tet: J %.2f in %s at rest (%.2f %.2f %.2f)\n", S.worstJ, S.worstBody == 1 ? "tongue" : "face", S.worstAt[0], S.worstAt[1], S.worstAt[2]);
        if (std::getenv("HS_INVLIST")) for (size_t k = 0; k < S.invAt.size(); ++k) { const auto& c = S.invAt[k]; std::printf("    inv %s %.2f %.2f %.2f %s\n", c[3] > 0.5f ? "tongue" : "face", c[0], c[1], c[2], S.invPins[k].c_str()); }
        bool ok = S.inverted == 0 && S.maxPenTeeth < 0.05f && std::fabs(S.volFace - 1) < 0.02f && std::fabs(S.volTongue - 1) < 0.03f;
        if (!ok) { ++fails; std::printf("  ** FAIL (inverted / penetration / volume)\n"); }
        if (std::getenv("HS_DUMP")) { std::string fn = std::string(std::getenv("HS_DUMP")) + "_" + std::string(c.name).substr(0, 2) + ".txt"; body.dumpNodes(0, fn.c_str()); body.dumpNodes(1, (fn + ".tongue").c_str()); }
        if (!objdir.empty()) {
            std::string fn = objdir + "/" + std::string(c.name).substr(0, std::string(c.name).find(' ')) + ".obj";
            dumpObj(body, fn);
        }
    }
    // Rough real-time stress: a fast random walk over every control.
    double worst = 0; unsigned r = 1;
    Pose p{};
    for (int f = 0; f < 600; ++f) {
        if (f % 6 == 0) for (int a = 0; a < (int)VELUM; ++a) { r = r * 1664525u + 1013904223u; p[(Art)a] = ((r >> 8) % 1000) / 1000.f * (a == TIP_LAT || a == LIP_UPPER || a == LIP_LOWER ? 2.f : 1.f) - (a == TIP_LAT || a == LIP_UPPER || a == LIP_LOWER ? 1.f : 0.f); }
        body.step(p, 1.f / 60.f);
        worst = std::max(worst, (double)body.lastStepMs());
    }
    auto S = body.stats();
    std::printf("\nstress (10 s of random fast shapes): inverted %d, J [%.3f %.3f], worst frame %.1f ms\n", S.inverted, S.minJ, S.maxJ, worst);
    std::printf("%s\n", fails ? "SOME SHAPES FAILED" : "all shapes: no inverted tissue, no penetration, volume kept");
    return fails ? 1 : 0;
}
