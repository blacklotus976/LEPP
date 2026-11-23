// hotstuff_dbg_overlap: does any part enter another? Runs poses through the baked mouth and
// reports, per part and per bone field, control vertices inside a bone, deepest point, and
// surface-against-surface overlaps (tongue/lips, upper/lower lip). Also times one update.
//   hotstuff_dbg_overlap mouth.hsb mouth.hsk
#include "../plugin/MouthBody.h"
#include "hotstuff/Phonemes.h"
#include <chrono>
#include <cstdio>
#include <map>
#include <random>
#include <unordered_map>
using namespace hotstuff; using namespace hotstuff_ui;

struct Hash {
    float h; std::unordered_map<long long, std::vector<int>> m;
    static long long key(int x, int y, int z) { return ((long long)(x + 512) << 40) | ((long long)(y + 512) << 20) | (long long)(z + 512); }
    void build(const std::vector<float>& P, float cell) { h = cell; m.clear(); for (size_t i = 0; i + 2 < P.size(); i += 3) m[key((int)std::floor(P[i] / h), (int)std::floor(P[i + 1] / h), (int)std::floor(P[i + 2] / h))].push_back((int)i / 3); }
};
// Real crossing: an edge of one surface's triangle passing through a triangle of the other.
static bool segTri(const float* a, const float* b, const float* p0, const float* p1, const float* p2) {
    float e1[3], e2[3], d[3], h[3], t0[3], q[3];
    for (int k = 0; k < 3; ++k) { e1[k] = p1[k] - p0[k]; e2[k] = p2[k] - p0[k]; d[k] = b[k] - a[k]; t0[k] = a[k] - p0[k]; }
    h[0] = d[1] * e2[2] - d[2] * e2[1]; h[1] = d[2] * e2[0] - d[0] * e2[2]; h[2] = d[0] * e2[1] - d[1] * e2[0];
    const float det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
    if (std::fabs(det) < 1e-12f) return false;
    const float f = 1.f / det, u = f * (t0[0] * h[0] + t0[1] * h[1] + t0[2] * h[2]);
    if (u < 0.f || u > 1.f) return false;
    q[0] = t0[1] * e1[2] - t0[2] * e1[1]; q[1] = t0[2] * e1[0] - t0[0] * e1[2]; q[2] = t0[0] * e1[1] - t0[1] * e1[0];
    const float v = f * (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]);
    if (v < 0.f || u + v > 1.f) return false;
    const float t = f * (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]);
    return t >= 0.f && t <= 1.f;
}
static float g_cen[3], g_front; static long g_n;
static long crossings(const BodyPart& A, const BodyPart& B) {
    g_cen[0] = g_cen[1] = g_cen[2] = 0; g_front = -1e9f; g_n = 0;
    const float H = 0.2f; std::unordered_map<long long, std::vector<int>> grid;
    auto cellOf = [&](const float* p, int* c) { for (int k = 0; k < 3; ++k) c[k] = (int)std::floor(p[k] / H); };
    for (size_t t = 0; t + 2 < B.tris.size(); t += 3) {
        float cen[3] = {0, 0, 0}; for (int k = 0; k < 3; ++k) for (int a = 0; a < 3; ++a) cen[a] += B.pos[3 * (size_t)B.tris[t + k] + a] / 3.f;
        int c[3]; cellOf(cen, c); grid[Hash::key(c[0], c[1], c[2])].push_back((int)t);
    }
    long n = 0;
    for (size_t t = 0; t + 2 < A.tris.size(); t += 3) {
        const float* a[3] = {&A.pos[3 * (size_t)A.tris[t]], &A.pos[3 * (size_t)A.tris[t + 1]], &A.pos[3 * (size_t)A.tris[t + 2]]};
        float cen[3] = {0, 0, 0}; for (int k = 0; k < 3; ++k) for (int q = 0; q < 3; ++q) cen[q] += a[k][q] / 3.f;
        int c[3]; cellOf(cen, c); bool hit = false;
        for (int x = c[0] - 1; x <= c[0] + 1 && !hit; ++x) for (int y = c[1] - 1; y <= c[1] + 1 && !hit; ++y) for (int z = c[2] - 1; z <= c[2] + 1 && !hit; ++z) {
            auto it = grid.find(Hash::key(x, y, z)); if (it == grid.end()) continue;
            for (int bt : it->second) {
                const float* p0 = &B.pos[3 * (size_t)B.tris[bt]]; const float* p1 = &B.pos[3 * (size_t)B.tris[bt + 1]]; const float* p2 = &B.pos[3 * (size_t)B.tris[bt + 2]];
                if (segTri(a[0], a[1], p0, p1, p2) || segTri(a[1], a[2], p0, p1, p2) || segTri(a[2], a[0], p0, p1, p2)) { hit = true; break; }
            }
        }
        n += hit;
        if (hit) { ++g_n; for (int q = 0; q < 3; ++q) g_cen[q] += cen[q]; g_front = std::max(g_front, cen[2]); }
    }
    return n;
}
// Upper lip below lower lip at the same x, on the front of the mouth: how far (cm).
static float lipOverlap(const BodyPart& L) {
    const int bins = 24; static std::vector<int> side; static float mid[24];
    if (side.empty()) {       // who is upper and who is lower, from the rest shape: the middle of each column
        float lo[24], hi[24]; for (int i = 0; i < bins; ++i) { lo[i] = 1e9f; hi[i] = -1e9f; }
        auto binOf = [&](float x) { return (int)((x + 3.f) / 6.f * bins); };
        for (int i = 0; i < L.nf; ++i) { if (L.lipness.empty() || L.lipness[(size_t)i] < 0.5f || L.restF[3 * (size_t)i + 2] < -0.6f) continue; const int b = binOf(L.restF[3 * (size_t)i]); if (b < 0 || b >= bins) continue; lo[b] = std::min(lo[b], L.restF[3 * (size_t)i + 1]); hi[b] = std::max(hi[b], L.restF[3 * (size_t)i + 1]); }
        for (int i = 0; i < bins; ++i) mid[i] = 0.5f * (lo[i] + hi[i]);
        side.assign((size_t)L.nf, -1);
        for (int i = 0; i < L.nf; ++i) { if (L.lipness.empty() || L.lipness[(size_t)i] < 0.5f || L.restF[3 * (size_t)i + 2] < -0.6f) continue; const int b = binOf(L.restF[3 * (size_t)i]); if (b < 0 || b >= bins) continue; side[(size_t)i] = L.restF[3 * (size_t)i + 1] > mid[b] ? 1 : 0; }
    }
    float lowUp[24], highLo[24]; for (int i = 0; i < bins; ++i) { lowUp[i] = 1e9f; highLo[i] = -1e9f; }
    for (int i = 0; i < L.nf; ++i) {
        if (side[(size_t)i] < 0) continue;
        const int b = (int)((L.pos[3 * (size_t)i] + 3.f) / 6.f * bins); if (b < 0 || b >= bins) continue;
        if (side[(size_t)i]) lowUp[b] = std::min(lowUp[b], L.pos[3 * (size_t)i + 1]); else highLo[b] = std::max(highLo[b], L.pos[3 * (size_t)i + 1]);
    }
    float o = 0; for (int i = 4; i < bins - 4; ++i) if (lowUp[i] < 1e8f && highLo[i] > -1e8f) o = std::max(o, highLo[i] - lowUp[i]);
    return o;
}
int main(int argc, char** argv) {
    MouthBody b;
    if (argc < 3 || !b.load(argv[1]) || !b.loadBake(argv[2])) { std::printf("usage: dbg_overlap mouth.hsb mouth.hsk\n"); return 1; }
    b.hideCoarseTeeth = true;
    if (argc > 4 && !b.loadCorrections(argv[4])) std::printf("no corrections loaded\n");
    std::mt19937 r(7); std::uniform_real_distribution<float> u(0.f, 1.f);
    std::vector<std::pair<std::string, std::vector<Pose>>> sets;
    {   // what the sound engine really asks for
        std::vector<Pose> v; for (auto& ph : phonemeTable()) v.push_back(applyAnatomy(ph.pose, Body{}));
        for (float lat : {-1.f, -.5f, 0.f, .5f, 1.f}) for (float up : {-1.f, 0.f, 1.f}) { Pose p{}; p[JAW] = .45f; p[TIP_OUT] = 1.f; p[LIP_LOWER] = -.4f; p[TIP_LAT] = lat; p[TIP_UP] = up; v.push_back(applyAnatomy(p, Body{})); }
        sets.push_back({"speech + tongue effects", v});
        std::vector<Pose> w;
        for (int i = 0; i < 400; ++i) { Pose p{}; for (int a = 0; a < ART_COUNT; ++a) if (a != VELUM) p[a] = artMin(a) + (artMax(a) - artMin(a)) * u(r); w.push_back(applyAnatomy(p, Body{})); }
        sets.push_back({"random extreme", w});
    }
    const auto& parts = b.parts();
    int iTongue = -1, iWall = -1; std::vector<int> iLips;
    for (size_t i = 0; i < parts.size(); ++i) { std::printf("part %zu %-14s material %d: %d control, %d surface\n", i, parts[i].name.c_str(), parts[i].material, parts[i].nc, parts[i].nf); if (parts[i].material == 2) iTongue = (int)i; if (parts[i].material == 0) iLips.push_back((int)i); if (parts[i].material == 4) iWall = (int)i; }
    if (argc > 3 && std::string(argv[3]) == "where") {     // where: per pose of the speech set, contact pass on
        b.resolveBakedContacts = true; int k = 0;
        for (const Pose& p : sets[0].second) {
            b.applyBaked(p); const long c = crossings(parts[(size_t)iTongue], parts[(size_t)iLips.at(0)]);
            if (c) std::printf("pose %d %s: %ld crossings around x %.2f y %.2f z %.2f (frontmost z %.2f) tip_out %.2f tip_up %.2f tip_lat %.2f jaw %.2f\n", k, k < (int)phonemeTable().size() ? phonemeTable()[(size_t)k].sym : "tongue", c, g_cen[0] / g_n, g_cen[1] / g_n, g_cen[2] / g_n, g_front, p[TIP_OUT], p[TIP_UP], p[TIP_LAT], p[JAW]);
            ++k;
        }
        return 0;
    }
    for (auto& set : sets) {
        for (int mode = 0; mode < 2; ++mode) {
            b.resolveBakedContacts = mode == 1;
            long inBone = 0, tongueLip = 0, wall = 0; float lipOver = 0; float deepBone = 0; double blend = 0, res = 0, fin = 0; long posesHit = 0;
            for (const Pose& p : set.second) {
                b.applyBaked(p); blend += b.lastBlendMs; res += b.lastResolveMs; fin += b.lastFinishMs;
                b.scanBones(); inBone += b.lastBakedDeep; deepBone = std::max(deepBone, b.lastBakedDepth);
                long c = 0;
                for (int l : iLips) if (iTongue >= 0) c += crossings(parts[(size_t)iTongue], parts[(size_t)l]);
                if (iWall >= 0 && iTongue >= 0) wall += crossings(parts[(size_t)iTongue], parts[(size_t)iWall]);
                lipOver = std::max(lipOver, lipOverlap(parts[iLips.at(0)]));
                tongueLip += c; posesHit += (c > 0 || b.lastBakedDeep > 0);
            }
            const double n = (double)set.second.size();
            std::printf("%-26s %s: inside bone %ld (deepest %.2f mm), tongue crossing lips %ld, tongue crossing wall %ld, upper lip through lower %.1f mm, poses with any %ld of %.0f | blend %.2f resolve %.2f surfaces %.2f ms\n", set.first.c_str(), mode ? "contact pass ON " : "contact pass OFF", inBone, deepBone * 10, tongueLip, wall, lipOver * 10, posesHit, n, blend / n, res / n, fin / n);
        }
    }
}
