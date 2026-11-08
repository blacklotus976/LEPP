// bake_poses: run the accurate soft-tissue simulation offline and store the
// settled shape of every visible surface for each control at several levels,
// so the plugin can show the mouth in real time by blending them
// (MouthBody::applyBaked). The live solver is ~15x too slow on a laptop.
//
//   bake_poses <mouth.hsb> <out.hsk> [settle_seconds=1.0]
//
// Each sample is one control set alone (after the anatomy limits, as the
// engine sends it). Where the anatomy also moves another control (tongue out
// opens the jaw), the shape of those other controls alone is subtracted, so
// blending at runtime never counts the jaw twice.
#include "../plugin/MouthBody.h"
#include "hotstuff/Phonemes.h"
#include "hotstuff/VoiceProfile.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <vector>

using namespace hotstuff;
using namespace hotstuff_ui;

using Ctl = std::vector<std::vector<float>>;     // per part: control vertices xyz

static Pose g_base{};                              // the baseline every sample starts from

static Ctl shapeOf(MouthBody& body, const Pose& p, float seconds) {
    body.settle(g_base, 0.4f);                     // every sample starts from the baseline
    body.settle(p, seconds);
    Ctl c;
    for (const BodyPart& bp : body.parts()) c.push_back(bp.ctl);
    return c;
}

static Ctl minus(const Ctl& a, const Ctl& b) {
    Ctl d = a;
    for (size_t i = 0; i < d.size(); ++i) for (size_t j = 0; j < d[i].size(); ++j) d[i][j] -= b[i][j];
    return d;
}

// bake_poses <mouth.hsb> --correct <mouth.hsk> <voice> <out.hsp> [settle_seconds]
// The exact shape at the poses a voice and the effects really use, against the blend.
static Pose withExpression(Pose p) { return viewExpression(p); }
static int bakeCorrections(int argc, char** argv) {
    if (argc < 6) { std::printf("usage: bake_poses <mouth.hsb> --correct <mouth.hsk> <voice> <out.hsp> [settle_seconds] [poses_from poses_to]\n"); return 2; }
    const float sec = argc > 6 ? (float)std::atof(argv[6]) : 1.0f;
    MouthBody body;
    if (!body.load(argv[1]) || !body.loadBake(argv[3])) { std::printf("load failed\n"); return 1; }
    std::string err; auto voice = loadVoiceProfile(argv[4], &err);
    if (!voice) { std::printf("%s\n", err.c_str()); return 1; }
    Pose base{}; base[LIP_UPPER] = 0.55f; base[LIP_SPREAD] = 0.2f;
    std::vector<std::pair<std::string, Pose>> poses;
    auto add = [&](const std::string& n, Pose p) { poses.push_back({n, applyAnatomy(withExpression(p), Body{})}); };
    const auto& tab = phonemeTable();
    Pose ah = base; if (auto idx = phonemeIndex("AH"); voice->find(idx)) ah = *voice->find(idx);
    for (int i = 0; i < (int)tab.size(); ++i) {
        if (tab[(size_t)i].kind == PKind::Vowel) { if (const Pose* v = voice->find(i)) add(tab[(size_t)i].sym, *v); add(std::string(tab[(size_t)i].sym) + "_table", tab[(size_t)i].pose); continue; }
        Pose p = ah; for (int a = 0; a < ART_COUNT; ++a) if (tab[(size_t)i].mask & (1u << a)) p[a] = tab[(size_t)i].pose[a];
        add(tab[(size_t)i].sym, p);
    }
    Pose q = base; add("expression", q);
    q = Pose{}; q[LIP_ROUND] = 1; q[LIP_PROTRUDE] = 1; q[JAW] = .1f; add("kiss", q);
    q = Pose{}; q[LIP_ROUND] = .6f; q[LIP_PROTRUDE] = .5f; q[JAW] = .3f; add("wo", q);
    q = Pose{}; q[LIP_LOWER] = .8f; q[JAW] = .05f; add("closed", q);
    q = Pose{}; q[LIP_SPREAD] = 1; q[LIP_UPPER] = 1; q[JAW] = .1f; add("smile", q);
    q = Pose{}; q[LIP_SPREAD] = 1; q[LIP_UPPER] = 1; q[JAW] = .6f; add("big smile open", q);
    q = Pose{}; q[JAW] = 1; add("wide open", q);
    q = Pose{}; q[JAW] = .5f; add("half open", q);
    q = Pose{}; q[JAW] = .6f; q[LIP_ROUND] = .5f; add("oh", q);
    // Poses recorded from running speech (tools/pose_clusters.py): where the mouth really goes.
    if (argc > 7) { std::ifstream pf(argv[7]); Pose x{}; int k = 0; while (true) { for (int a = 0; a < ART_COUNT; ++a) pf >> x[a]; if (!pf) break; add("speech " + std::to_string(++k), x); } }
    // The bare table vowels are close to the voice's own: not needed twice.
    poses.erase(std::remove_if(poses.begin(), poses.end(), [](const auto& e) { return e.first.size() > 6 && e.first.rfind("_table") != std::string::npos; }), poses.end());
    std::ofstream out(argv[5], std::ios::binary);
    out.write("HSP1", 4); const int32_t n = (int32_t)poses.size(); out.write((const char*)&n, 4);
    std::vector<double> before;
    for (size_t k = 0; k < poses.size(); ++k) {
        const Pose& p = poses[k].second;
        body.settle(g_base = base, 0.4f);
        body.settle(p, sec);
        std::vector<std::vector<float>> exact; for (const BodyPart& bp : body.parts()) exact.push_back(bp.ctl);
        // how wrong the plain sum was, on the lips and tongue
        body.useCorrections = false; const bool c0 = body.resolveBakedContacts; body.resolveBakedContacts = false; body.applyBaked(p); body.resolveBakedContacts = c0; body.useCorrections = true;
        double worst = 0, sum = 0; long cnt = 0;
        for (size_t i = 0; i < body.parts().size(); ++i) {
            const BodyPart& bp = body.parts()[i]; if (bp.material != 0 && bp.material != 2) continue;
            for (size_t j = 0; j + 2 < bp.ctl.size(); j += 3) { const double dx = exact[i][j] - bp.ctl[j], dy = exact[i][j + 1] - bp.ctl[j + 1], dz = exact[i][j + 2] - bp.ctl[j + 2], e = std::sqrt(dx * dx + dy * dy + dz * dz); worst = std::max(worst, e); sum += e; ++cnt; }
        }
        std::printf("[%2zu/%zu] %-16s blend off by %.2f mm on average, %.1f mm at worst\n", k + 1, poses.size(), poses[k].first.c_str(), 10 * sum / std::max(1L, cnt), 10 * worst);
        std::fflush(stdout);
        body.writeCorrection(out, p, exact);
        out.flush();
    }
    std::printf("wrote %s\n", argv[5]);
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 2 && !std::strcmp(argv[2], "--correct")) return bakeCorrections(argc, argv);
    if (argc < 3) { std::printf("usage: bake_poses <mouth.hsb> <out.hsk> [settle_seconds]\n"); return 2; }
    const float sec = argc > 3 ? (float)std::atof(argv[3]) : 1.0f;
    MouthBody body;
    if (!body.load(argv[1])) { std::printf("load failed: %s\n", body.error().c_str()); return 1; }
    // Baseline = the expression the 3D view adds (Mouth3D: upper lip lifted
    // 0.55, a touch of smile 0.2). Baking AROUND it makes the combinations
    // seen in speech accurate: raising the upper lip also drops the lower lip
    // in the physics, and added on top of the jaw that was counted twice.
    g_base[LIP_UPPER] = 0.55f; g_base[LIP_SPREAD] = 0.2f;
    const Ctl rest = shapeOf(body, g_base, sec);

    // Levels per control (both sides of 0 where the control has them).
    struct Plan { Art a; std::vector<float> vals; };
    const std::vector<Plan> plans = {
        {JAW,          {0.25f, 0.5f, 0.75f, 1.0f}},
        {LIP_ROUND,    {0.33f, 0.66f, 1.0f}},
        {LIP_SPREAD,   {0.0f, 0.6f, 1.0f}},
        {LIP_PROTRUDE, {0.5f, 1.0f}},
        {LIP_UPPER,    {-1.0f, -0.5f, 0.0f, 1.0f}},
        {LIP_LOWER,    {-1.0f, -0.5f, 0.5f, 1.0f}},
        {TB_X,         {-1.5f, -0.75f, 0.75f, 1.5f}},
        {TB_Y,         {-1.5f, -0.75f, 0.75f, 1.5f}},
        {TIP_UP,       {-1.0f, -0.5f, 0.5f, 1.0f}},
        {TIP_FWD,      {0.5f, 1.0f}},
        {TIP_OUT,      {0.33f, 0.66f, 1.0f}},
        {TIP_LAT,      {-1.0f, -0.5f, 0.5f, 1.0f}},
    };

    std::ofstream f(argv[2], std::ios::binary);
    if (!f) { std::printf("cannot write %s\n", argv[2]); return 1; }
    auto w32 = [&](int32_t v) { f.write((const char*)&v, 4); };
    f.write("HSK3", 4);
    f.write((const char*)g_base.data(), sizeof(float) * ART_COUNT);
    w32((int32_t)rest.size());
    for (const auto& c : rest) w32((int32_t)(c.size() / 3));
    for (const auto& c : rest) f.write((const char*)c.data(), c.size() * 4);
    w32((int32_t)plans.size());
    int done = 0, total = 0; for (const auto& pl : plans) total += (int)pl.vals.size();
    std::map<int, std::vector<Ctl>> single;           // art -> per sample: the settled shape (absolute)
    for (const Plan& pl : plans) {
        w32((int32_t)pl.a); w32((int32_t)pl.vals.size());
        f.write((const char*)pl.vals.data(), pl.vals.size() * 4);
        for (float v : pl.vals) {
            Pose raw = g_base; raw[pl.a] = v;
            const Pose p = applyAnatomy(raw, Body{});
            const Ctl shape = shapeOf(body, p, sec);
            Ctl d = minus(shape, rest);
            // Anatomy coupling: subtract what the OTHER controls do on their own
            // (relative to the baseline).
            Pose others = p; others[pl.a] = g_base[pl.a];
            bool coupled = false; for (int k = 0; k < ART_COUNT; ++k) coupled |= std::fabs(others[k] - g_base[k]) > 1e-4f;
            if (coupled) d = minus(d, minus(shapeOf(body, others, sec), rest));
            // The pair correctives below need this control's OWN shape: with the
            // coupled jaw left in, tongue-out x jaw took the jaw away twice and
            // the blended mouth shut over a protruded tongue.
            Ctl own = d;
            for (size_t i = 0; i < own.size(); ++i) for (size_t j = 0; j < own[i].size(); ++j) own[i][j] += rest[i][j];
            single[pl.a].push_back(own);
            for (const auto& c : d) f.write((const char*)c.data(), c.size() * 4);
            std::printf("[%2d/%d] %-12s %+5.2f%s\n", ++done, total, artName(pl.a), v, coupled ? "  (coupled: others subtracted)" : "");
            std::fflush(stdout);
        }
    }
    // Correctives for controls that interact: C(A,B) = S(A,B) - S(A) - S(B) + S(base),
    // added at runtime with bilinear weights.
    //  * the jaw with every other control: the lips ride over the teeth (contact)
    //    -- not the sum of the two alone; the jaw is in nearly every speech shape;
    //  * tongue out with sideways / up-down: the sideways and up-down shapes were
    //    baked with the tongue inside the mouth; stuck out, it is the protruded
    //    part that swings (lelele, blblbl).
    struct Pair { Art a; std::vector<float> la; Art b; };
    std::vector<Pair> pairs;
    for (const Plan& pl : plans) if (pl.a != JAW) pairs.push_back({JAW, {0.5f, 1.0f}, pl.a});
    pairs.push_back({TIP_OUT, {0.66f, 1.0f}, TIP_LAT});
    pairs.push_back({TIP_OUT, {0.66f, 1.0f}, TIP_UP});
    auto planOf = [&](Art x) -> const Plan* { for (const Plan& pl : plans) if (pl.a == x) return &pl; return nullptr; };
    w32((int32_t)pairs.size());
    int pdone = 0, ptotal = 0; for (auto& pr : pairs) ptotal += (int)(pr.la.size() * planOf(pr.b)->vals.size());
    for (const Pair& pr : pairs) {
        const Plan* pa = planOf(pr.a); const Plan* pb = planOf(pr.b);
        w32((int32_t)pr.a); w32((int32_t)pr.b);
        w32((int32_t)pr.la.size()); f.write((const char*)pr.la.data(), pr.la.size() * 4);
        w32((int32_t)pb->vals.size()); f.write((const char*)pb->vals.data(), pb->vals.size() * 4);
        for (float av : pr.la) {
            size_t ai = 0; for (size_t k = 0; k < pa->vals.size(); ++k) if (pa->vals[k] == av) ai = k;
            (void)ai;
            for (size_t vi = 0; vi < pb->vals.size(); ++vi) {
                Pose raw = g_base; raw[pr.a] = av; raw[pr.b] = pb->vals[vi];
                const Pose pAB = applyAnatomy(raw, Body{});
                // Everything but B as the anatomy leaves it (A plus whatever B
                // dragged along: the jaw, the lower lip) -- those are blended from
                // their own shapes at runtime, so the corrective holds only the
                // interaction.
                Pose o = pAB; o[pr.b] = g_base[pr.b];
                const Ctl sAB = shapeOf(body, pAB, sec);
                Ctl c = minus(minus(sAB, shapeOf(body, o, sec)), minus(single[pr.b][vi], rest));
                for (const auto& part : c) f.write((const char*)part.data(), part.size() * 4);
                std::printf("[pair %2d/%d] %s %.2f x %-12s %+5.2f\n", ++pdone, ptotal, artName(pr.a), av, artName(pr.b), pb->vals[vi]);
                std::fflush(stdout);
            }
        }
    }
    std::printf("wrote %s\n", argv[2]);
    return 0;
}
