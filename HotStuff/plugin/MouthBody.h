// MouthBody.h -- the PHYSICAL mouth (assets/mouth.hsb, built by
// tools/assets/build_body.py from Google GNM Head v3).
//
//   * Skull: upper teeth, upper gums, palate -- fixed.
//   * Jaw: lower teeth, lower gums, floor of the mouth -- one rigid bone that
//     rotates about the temporomandibular hinge.
//   * Face tissue (lips, cheeks, chin) and the tongue -- volumetric soft
//     bodies (tetrahedra), simulated with XPBD: stable neo-Hookean tissue
//     (keeps its shape and its volume), attached to bone where real tissue
//     is, moved ONLY by muscles:
//       - sheet / ring muscles inside the tissue contract along their fibres
//         (active strain: orbicularis oris, the tongue's intrinsic muscles);
//       - line muscles pull from a bone origin to an insertion (zygomaticus,
//         risorius, levators, depressors, mentalis, genioglossus, ...).
//     Contact: tissue never enters teeth / gums / the mouth lining (signed
//     distance fields per bone) and the lips and tongue push on each other.
//   * What you see (GNM's lips, lining, tongue surfaces) is embedded in the
//     tissue and follows it.
// Units: cm, mouth centre = origin, x right, y up, z toward the viewer.
#pragma once
#include <algorithm>
#include <string>
#include <cstdint>
#include <array>
#include <vector>
#include "hotstuff/Geometry.h"

namespace hotstuff_ui {

// The 3D view's expression: the upper lip lifted to show the teeth and a touch of smile, the
// look of the reference photos. It gives way when the lips must close or round: M, B, P, a kiss.
inline hotstuff::Pose viewExpression(hotstuff::Pose p, float amount = 1.f) {
    const float closing = std::clamp((p[hotstuff::LIP_LOWER] - 0.25f) / 0.45f, 0.f, 1.f);
    const float round_ = std::clamp(p[hotstuff::LIP_ROUND], 0.f, 1.f), protrude = std::clamp(p[hotstuff::LIP_PROTRUDE] - 0.6f, 0.f, 0.4f) / 0.4f;
    const float k = amount * (1.f - closing) * (1.f - round_ * protrude);
    p[hotstuff::LIP_UPPER] = std::max(p[hotstuff::LIP_UPPER], 0.55f * k);
    p[hotstuff::LIP_SPREAD] = std::min(1.f, p[hotstuff::LIP_SPREAD] + 0.2f * k * (1.f - round_));
    return p;
}

struct BodyPart {
    std::string name;
    int material = 0;                 // 0 lips/skin, 1 teeth, 2 tongue, 3 face mask (depth only), 4 lining, 5 gums
    int body = -1;                    // soft body it is embedded in (-1: on bone only)
    int nc = 0, nf = 0;
    std::vector<float> Pc;            // control vertices at rest (3*nc)
    std::vector<int> idx;             // 8 hex nodes per control vertex (-1 = on bone)
    std::vector<float> w;             // trilinear weights
    std::vector<float> wj;            // jaw weight for vertices on bone
    std::vector<int> rowp, col; std::vector<float> val;   // Loop subdivision (nf x nc)
    std::vector<int> tris;
    std::vector<float> lipness, edgeDist, restF;           // per rendered vertex
    std::vector<float> pos, nrm;      // posed, rendered (3*nf)
    std::vector<float> ctl;           // posed control vertices (3*nc)
    std::vector<int> nbrp, nbr;       // control-vertex neighbours (from the subdivision rows; built on first use)
    std::vector<float> dA, dB;        // scratch: displacement smoothing
    std::vector<int> vfp, vf;         // faces around each surface vertex
    std::vector<float> fn;            // scratch: face normals
};

class MouthBody {
public:
    bool load(const std::string& path);
    bool loaded() const { return !m_parts.empty(); }
    const std::string& error() const { return m_error; }
    // Advance the physics by dt seconds toward the given (anatomy-limited) pose.
    void step(const hotstuff::Pose& p, float dt);
    // Real-time budget: at most this many XPBD substeps per step (the viewer
    // lowers it when the CPU cannot keep up, so tissue time = wall time).
    int  maxSubsteps = 1 << 20;
    int  lastSubsteps() const { return m_lastSub; }
    // Settle: run until still (for tests / first frame).
    void settle(const hotstuff::Pose& p, float seconds = 0.6f) { for (int i = 0; i < (int)(seconds * 120); ++i) step(p, 1.f / 120.f); }
    const std::vector<BodyPart>& parts() const { return m_parts; }
    void updateSurfaces();            // embed -> subdivide -> normals (step() calls it)

    // ── Diagnostics (tools/body_check) ─────────────────────────────────────
    struct Stats {
        float maxPenTeeth = 0;        // deepest tissue node inside teeth/gums beyond its rest (cm)
        float maxPenLining = 0;       // tongue inside the mouth lining beyond rest (cm)
        float maxPenLips = 0;         // upper-vs-lower lip / tongue-vs-lip overlap (cm)
        float volFace = 1, volTongue = 1;   // total volume / rest
        float minJ = 1, maxJ = 1;     // per-tet volume ratio extremes
        int inverted = 0;             // tets turned inside out
        float maxSpeed = 0;           // cm/s (settled ~0)
        float rmsSpeed = 0;           // cm/s over all free nodes (whole-body wobble)
        int penTeethBody = -1, penTeethField = -1; float penTeethAt[3] = {};   // deepest point into teeth/gums: body, field (0 skull, 1 jaw), rest position
        float lipGap = 0;             // cm, opening at the centre (tissue)
        float worstJ = 1; int worstBody = -1; float worstAt[3] = {};   // most compressed tet (rest position)
        std::vector<std::array<float, 4>> invAt; std::vector<std::string> invPins;   // every inverted tet: rest centroid + body (diagnostics)
    };
    Stats stats() const;
    float jawAngle() const { return m_jawAngle; }
    const float* hinge() const { return m_hinge; }
    // Baked pose space (tools/bake_poses): real-time shapes from offline physics.
    bool loadBake(const std::string& path);
    bool baked() const { return !m_bake.empty(); }
    void applyBaked(const hotstuff::Pose& p);
    // Pose-space correction (Lewis, Cordner & Fong 2000): the exact simulated shape at the
    // poses that matter. Muscles don't add up: the sum of each control's own change can be far
    // from the real mouth (a lower lip dragged into a V). What the sum got wrong at those
    // poses is stored and spread by radial basis weights, so the blend is exact there.
    bool loadCorrections(const std::string& path);
    void writeCorrection(std::ofstream& out, const hotstuff::Pose& p, const std::vector<std::vector<float>>& exactCtl);   // bake tool
    size_t correctionCount() const { return m_psdPoses.size(); }
    bool useCorrections = true;
    // The coarse physics teeth and gums are not drawn when the sculpted ones are: don't pose them.
    bool hideCoarseTeeth = false;
    // Blended shapes keep out of the bones (teeth, gums, jaw, palate): on by default.
    bool resolveBakedContacts = true;
    float lastBlendMs = 0, lastResolveMs = 0, lastFinishMs = 0;
    long lastBakedPushes = 0, lastBakedDeep = 0; float lastBakedDepth = 0.f;
    void resolveBaked();
    void scanBones();       // measure only: lastBakedDeep, lastBakedDepth
    // Point probes on the rendered lips (rest-space selection, posed position).
    bool probe(const char* what, float out[3]) const;
    float lastStepMs() const { return m_lastMs; }
    float lastSubstepsMs() const { return m_lastSubMs; }      // time in the substeps only
    float lastMuscleMs() const { return m_lastMuscleMs; }
    float lastSurfaceMs() const { return m_lastSurfMs; }
    // Mesh and parallel-work summary per soft body (nodes, tets, colours, sizes).
    std::string meshSummary() const;
    // Debug: dump soft-body nodes (rest x y z, posed x y z, pinned, jaw weight).
    void dumpNodes(int body, const char* path) const;

private:
    int m_lastSub = 0;
    float m_lastSubMs = 0.f, m_lastMuscleMs = 0.f, m_lastSurfMs = 0.f;
    struct Soft {
        int n = 0, nt = 0;
        std::vector<float> X, x, xp, v, invM, wj, restPhiS, restPhiJ, restPhiLs, restPhiLj;
        std::vector<int> pin, tets;
        std::vector<float> Dminv, vol;
        std::vector<std::vector<int>> colors;     // tet colours (parallel Gauss-Seidel)
        std::vector<std::vector<int>> cellColors; // hex-cell colours (volume constraint)
        std::vector<float> cellVol;
        std::vector<float> DminvAct;              // with muscle active strain
        std::vector<float> quat;                  // per-tet rotation (warm start)
        float lo[3] = {}, h = 0.2f;
    };
    struct Active { std::string name; int body; float k; std::vector<int> tet; std::vector<float> w, fib, bulge; };
    struct Line { std::string name; int body, bone; float k; float o[3]; std::vector<int> node; std::vector<float> w, wn, L0; };
    static float maxForce(const std::string& nm);
    static float maxStrain(const std::string& nm, float dflt);
    struct Grid { float lo[3] = {}, h = 0.1f; int d[3] = {}; std::vector<float> hardS, linS, hardJ, linJ; };

    void substep(float h);
    void smoothDisplacement(BodyPart& p);
    void finishSurface(BodyPart& p);
    void boneXf(float wj, const float* X, float* out) const;   // rest point -> posed, given jaw weight
    float sdf(const std::vector<float>& g, const float* p, float* grad) const;
    void applyMuscles(const hotstuff::Pose& p, float dt);
    void contacts(float h);
    struct CP { int body = 0, group = 0; int n[8] = {}; float w[8] = {}; float X[3] = {}; float rest[4] = {}; };
    void buildContacts();
    void cpPos(const CP& c, float* o) const;
    void cpPush(const CP& c, const float* n, float C, float extraDen, float* lamOut);
    std::vector<CP> m_cp;
    // Most control vertices do not move for most controls: only those that do are stored.
    struct Sparse { std::vector<int> at; std::vector<float> xyz; };
    static Sparse sparsify(const std::vector<float>& d);
    static void addSparse(std::vector<float>& c, const Sparse& s, float w) {
        const int* at = s.at.data(); const float* v = s.xyz.data(); float* o = c.data();
        for (size_t k = 0, n = s.at.size(); k < n; ++k, v += 3) { float* q = o + at[k]; q[0] += w * v[0]; q[1] += w * v[1]; q[2] += w * v[2]; }
    }
    struct BakeArt { int art = 0; std::vector<float> vals; std::vector<std::vector<Sparse>> d; };   // d[sample][part] = control offsets
    std::vector<BakeArt> m_bake;
    std::vector<std::vector<float>> m_bakeRest;
    std::vector<std::vector<float>> m_bakeLim;           // per part, 4 per control vertex: how close each field may come
    void buildBakeLimits();
    std::vector<hotstuff::Pose> m_psdPoses;
    std::vector<std::vector<Sparse>> m_psd;             // [sample][part]
    std::vector<float> m_psdInv;                        // inverse of the kernel matrix
    std::vector<float> m_psdPhi, m_psdW;
    void applyCorrections(const hotstuff::Pose& p);
    // Soft against soft in the blended mouth: the lips give way around the tongue.
    void resolveTongueLips();
    void fineTongueLips();      // last word, on the drawn surfaces
    void buildSoftContact();
    int m_iTongue = -1, m_iLips = -1;
    std::vector<int> m_tongueFine;          // tongue control vertex -> nearest surface vertex (for its normal)
    std::vector<int> m_softHead, m_softNext;
    std::vector<float> m_softPush;
    hotstuff::Pose m_bakeBase{};
    struct BakePair { int a = 0, b = 0; std::vector<float> va, vb; std::vector<std::vector<Sparse>> c; };   // c[ia*nb+ib][part]
    std::vector<BakePair> m_bakePairs;
    struct Zip { int a, b; float rest; };
    std::vector<Zip> m_zip;           // commissure pairs (upper/lower lip near each corner)
    std::vector<float> m_cpPos;
    std::vector<uint8_t> m_cpHit;     // contacts: which fields each point may touch this pass
    std::vector<int> m_hHead, m_hNext;
    int actIndex(const char* nm) const;
    int lineIndex(const char* nm) const;

    std::vector<Soft> m_soft;
    std::vector<Active> m_act;
    std::vector<Line> m_line;
    std::vector<float> m_actA, m_lineA;            // current activations
    std::vector<int> m_surfFace, m_grpFace, m_surfTongue;
    Grid m_grid;
    float m_hinge[3] = {0, 1.2f, -9.5f};
    float m_jawAngle = 0, m_jawTarget = 0;
    float m_cjPrev = 1, m_sjPrev = 0;   // jaw rotation at the start of the current substep (sweep contact test)
    float m_floorOff[3] = {}, m_hyoidOff[3] = {};   // tongue base attachments (jaw frame)
    float m_cj = 1, m_sj = 0;
    std::vector<BodyPart> m_parts;
    std::string m_error;
    float m_lastMs = 0;
};

} // namespace hotstuff_ui
