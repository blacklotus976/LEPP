#include "MouthBody.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <unordered_map>

using namespace hotstuff;

namespace hotstuff_ui {

namespace {
constexpr float kPi = 3.14159265f;
// Tissue (cgs: g, cm, s). Soft facial tissue / muscle at rest: shear modulus
// ~10 kPa (1e5 g cm^-1 s^-2), nearly incompressible (Poisson ~0.49).
constexpr float kMu = 8.0e4f, kLambda = 40.f * kMu, kRho = 1.05f;
constexpr float kDamp = 14.f;            // 1/s: tissue is heavily damped
constexpr float kVmax = 60.f;            // cm/s: tissue speed limit (real articulators < ~30 cm/s)
constexpr int kVolPasses = 4;            // incompressibility passes per substep (see the solver loop)
constexpr int kSub = 15;                 // XPBD "small steps" per 1/60 s: 10 left up to 67 inverted tets
                                         // in body_check; 15 cuts most (it runs on its own thread, so the UI does not pay)
constexpr float kLineK = 3.0e4f;         // line-muscle stiffness scale (g/s^2 per unit insertion weight)
constexpr float kMargin = 0.04f;         // contact skin (cm)
constexpr float kContactR = 0.17f;       // node-node contact radius (cm)
constexpr float kTau = 0.012f;           // muscle activation time constant (s)
constexpr float kAnchorK = 2000.f;       // loose sublingual tissue: g/s^2 per node (~1 cm slide under ~1 N)

inline float det3(const float* m) {
    return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
}
inline void mul3(const float* a, const float* b, float* o) {        // row-major
    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) o[3 * r + c] = a[3 * r] * b[c] + a[3 * r + 1] * b[3 + c] + a[3 * r + 2] * b[6 + c];
}
inline bool inv3(const float* m, float* o) {
    float d = det3(m);
    if (std::fabs(d) < 1e-12f) return false;
    float id = 1.f / d;
    o[0] = (m[4] * m[8] - m[5] * m[7]) * id; o[1] = (m[2] * m[7] - m[1] * m[8]) * id; o[2] = (m[1] * m[5] - m[2] * m[4]) * id;
    o[3] = (m[5] * m[6] - m[3] * m[8]) * id; o[4] = (m[0] * m[8] - m[2] * m[6]) * id; o[5] = (m[2] * m[3] - m[0] * m[5]) * id;
    o[6] = (m[3] * m[7] - m[4] * m[6]) * id; o[7] = (m[1] * m[6] - m[0] * m[7]) * id; o[8] = (m[0] * m[4] - m[1] * m[3]) * id;
    return true;
}
template <class T> bool rd(std::ifstream& f, T* p, size_t n) { f.read((char*)p, sizeof(T) * n); return (bool)f; }
template <class T> T rd1(std::ifstream& f) { T v{}; f.read((char*)&v, sizeof(T)); return v; }

// Rotation part of F (Mueller et al. 2016, "A Robust Method to Extract the
// Rotational Part of Deformations"), warm-started from last step's quaternion.
inline void quatToMat(const float* q, float* R) {      // q = (x,y,z,w), R row-major
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    R[0] = 1 - 2 * (y * y + z * z); R[1] = 2 * (x * y - z * w);     R[2] = 2 * (x * z + y * w);
    R[3] = 2 * (x * y + z * w);     R[4] = 1 - 2 * (x * x + z * z); R[5] = 2 * (y * z - x * w);
    R[6] = 2 * (x * z - y * w);     R[7] = 2 * (y * z + x * w);     R[8] = 1 - 2 * (x * x + y * y);
}
inline void extractRotation(const float* F, float* q, int iters) {
    for (int it = 0; it < iters; ++it) {
        float R[9]; quatToMat(q, R);
        float om[3] = {0, 0, 0}, dd = 0;
        for (int c = 0; c < 3; ++c) {
            const float r[3] = {R[c], R[3 + c], R[6 + c]}, a[3] = {F[c], F[3 + c], F[6 + c]};
            om[0] += r[1] * a[2] - r[2] * a[1]; om[1] += r[2] * a[0] - r[0] * a[2]; om[2] += r[0] * a[1] - r[1] * a[0];
            dd += r[0] * a[0] + r[1] * a[1] + r[2] * a[2];
        }
        const float s = 1.f / (std::fabs(dd) + 1e-9f);
        om[0] *= s; om[1] *= s; om[2] *= s;
        const float w = std::sqrt(om[0] * om[0] + om[1] * om[1] + om[2] * om[2]);
        if (w < 1e-9f) break;
        // small-angle step (warm-started every substep, so w is small)
        const float dq[4] = {0.5f * om[0], 0.5f * om[1], 0.5f * om[2], 1.f};
        const float n[4] = {dq[3] * q[0] + dq[0] * q[3] + dq[1] * q[2] - dq[2] * q[1],
                            dq[3] * q[1] - dq[0] * q[2] + dq[1] * q[3] + dq[2] * q[0],
                            dq[3] * q[2] + dq[0] * q[1] - dq[1] * q[0] + dq[2] * q[3],
                            dq[3] * q[3] - dq[0] * q[0] - dq[1] * q[1] - dq[2] * q[2]};
        const float l = 1.f / std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] + n[3] * n[3]);
        for (int k = 0; k < 4; ++k) q[k] = n[k] * l;
    }
}

// Shape of one tetrahedron: co-rotational, C = |F - R| (R = the nearest
// PROPER rotation), so a squashed or inside-out tet is driven back to its
// (muscle-shaped) rest shape. Volume is held per cell (projectCellVolume).
inline void projectTet(float* x, const float* invM, const int* t, const float* M, float vol, float h2, float* q) {
    float* p[4] = {x + 3 * t[0], x + 3 * t[1], x + 3 * t[2], x + 3 * t[3]};
    const float w[4] = {invM[t[0]], invM[t[1]], invM[t[2]], invM[t[3]]};
    if (w[0] + w[1] + w[2] + w[3] == 0.f) return;
    float Ds[9];
    for (int a = 0; a < 3; ++a) for (int c = 0; c < 3; ++c) Ds[3 * a + c] = p[c + 1][a] - p[0][a];
    float F[9]; mul3(Ds, M, F);
    extractRotation(F, q, 2);
    float R[9]; quatToMat(q, R);
    float P[9], C2 = 0;
    for (int i = 0; i < 9; ++i) { P[i] = F[i] - R[i]; C2 += P[i] * P[i]; }
    const float C = std::sqrt(C2);
    if (C < 1e-7f) return;
    for (float& v : P) v /= C;
    const float alpha = 1.f / (2.f * kMu * vol);
    float G[3][3];
    for (int a = 0; a < 3; ++a) for (int c = 0; c < 3; ++c) G[c][a] = P[3 * a] * M[3 * c] + P[3 * a + 1] * M[3 * c + 1] + P[3 * a + 2] * M[3 * c + 2];
    const float g0[3] = {-(G[0][0] + G[1][0] + G[2][0]), -(G[0][1] + G[1][1] + G[2][1]), -(G[0][2] + G[1][2] + G[2][2])};
    float den = w[0] * (g0[0] * g0[0] + g0[1] * g0[1] + g0[2] * g0[2]);
    for (int c = 0; c < 3; ++c) den += w[c + 1] * (G[c][0] * G[c][0] + G[c][1] * G[c][1] + G[c][2] * G[c][2]);
    den += alpha / h2;
    if (den < 1e-12f) return;
    const float dl = -C / den;
    for (int a = 0; a < 3; ++a) p[0][a] += w[0] * dl * g0[a];
    for (int c = 0; c < 3; ++c) for (int a = 0; a < 3; ++a) p[c + 1][a] += w[c + 1] * dl * G[c][a];
}

// Volume per hex CELL (its 6 tets together): one incompressibility constraint
// per cell instead of per tet -- the mixed formulation that avoids volumetric
// locking of linear tets (tissue stays incompressible but can flow).
inline void projectCellVolume(float* x, const float* invM, const int* t6, float V0, float h2) {
    // gradient of the cell volume w.r.t. each of its (up to 8) distinct nodes
    int nodes[8]; float g[8][3]; int nn = 0;
    float V = 0.f;
    auto slot = [&](int id) { for (int k = 0; k < nn; ++k) if (nodes[k] == id) return k; nodes[nn] = id; g[nn][0] = g[nn][1] = g[nn][2] = 0.f; return nn++; };
    for (int q = 0; q < 6; ++q) {
        const int* t = t6 + 4 * q;
        const float* p0 = x + 3 * t[0]; const float* p1 = x + 3 * t[1]; const float* p2 = x + 3 * t[2]; const float* p3 = x + 3 * t[3];
        const float a[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
        const float b[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
        const float c[3] = {p3[0] - p0[0], p3[1] - p0[1], p3[2] - p0[2]};
        const float bc[3] = {b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0]};
        const float ca[3] = {c[1] * a[2] - c[2] * a[1], c[2] * a[0] - c[0] * a[2], c[0] * a[1] - c[1] * a[0]};
        const float ab[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        V += (a[0] * bc[0] + a[1] * bc[1] + a[2] * bc[2]) / 6.f;
        const int s0 = slot(t[0]), s1 = slot(t[1]), s2 = slot(t[2]), s3 = slot(t[3]);
        for (int k = 0; k < 3; ++k) {
            g[s1][k] += bc[k] / 6.f; g[s2][k] += ca[k] / 6.f; g[s3][k] += ab[k] / 6.f;
            g[s0][k] -= (bc[k] + ca[k] + ab[k]) / 6.f;
        }
    }
    const float C = V - V0;
    float den = 0.f;
    for (int k = 0; k < nn; ++k) den += invM[nodes[k]] * (g[k][0] * g[k][0] + g[k][1] * g[k][1] + g[k][2] * g[k][2]);
    den += (V0 / kLambda) / h2;
    if (den < 1e-14f) return;
    const float dl = -C / den;
    for (int k = 0; k < nn; ++k) {
        const float w = invM[nodes[k]] * dl; float* p = x + 3 * nodes[k];
        p[0] += w * g[k][0]; p[1] += w * g[k][1]; p[2] += w * g[k][2];
    }
}
} // namespace

bool MouthBody::load(const std::string& path) {
    m_soft.clear(); m_act.clear(); m_line.clear(); m_parts.clear(); m_error.clear();
    std::ifstream f(path, std::ios::binary);
    if (!f) { m_error = "cannot open " + path; return false; }
    char magic[4]; f.read(magic, 4);
    if (std::memcmp(magic, "HSB1", 4) != 0) { m_error = "not a HotStuff body file"; return false; }
    rd(f, m_hinge, 3);
    const int nb = rd1<int32_t>(f);
    m_soft.resize(nb);
    for (Soft& s : m_soft) {
        s.n = rd1<int32_t>(f); s.nt = rd1<int32_t>(f);
        s.X.resize(3 * s.n); rd(f, s.X.data(), s.X.size());
        s.pin.resize(s.n); rd(f, s.pin.data(), s.n);
        s.wj.resize(s.n); rd(f, s.wj.data(), s.n);
        s.tets.resize(4 * s.nt); rd(f, s.tets.data(), s.tets.size());
        rd(f, s.lo, 3); s.h = rd1<float>(f);
    }
    const int na = rd1<int32_t>(f);
    for (int i = 0; i < na; ++i) {
        Active a; char nm[17] = {}; f.read(nm, 16); a.name = nm;
        a.body = rd1<int32_t>(f); a.k = rd1<float>(f); int c = rd1<int32_t>(f);
        a.tet.resize(c); a.w.resize(c); a.fib.resize(3 * c); a.bulge.resize(3 * c);
        rd(f, a.tet.data(), c); rd(f, a.w.data(), c); rd(f, a.fib.data(), 3 * c); rd(f, a.bulge.data(), 3 * c);
        a.k = maxStrain(a.name, a.k);
        m_act.push_back(std::move(a));
    }
    const int nl = rd1<int32_t>(f);
    for (int i = 0; i < nl; ++i) {
        Line L; char nm[17] = {}; f.read(nm, 16); L.name = nm;
        L.body = rd1<int32_t>(f); L.bone = rd1<int32_t>(f); L.k = rd1<float>(f); rd(f, L.o, 3);
        int c = rd1<int32_t>(f); L.node.resize(c); L.w.resize(c); rd(f, L.node.data(), c); rd(f, L.w.data(), c);
        m_line.push_back(std::move(L));
    }
    int nsf = rd1<int32_t>(f), nst = rd1<int32_t>(f);
    m_surfFace.resize(nsf); m_grpFace.resize(nsf); m_surfTongue.resize(nst);
    rd(f, m_surfFace.data(), nsf); rd(f, m_grpFace.data(), nsf); rd(f, m_surfTongue.data(), nst);
    rd(f, m_grid.lo, 3); m_grid.h = rd1<float>(f); rd(f, m_grid.d, 3);
    const size_t ng = (size_t)m_grid.d[0] * m_grid.d[1] * m_grid.d[2];
    for (auto* g : {&m_grid.hardS, &m_grid.linS, &m_grid.hardJ, &m_grid.linJ}) { g->resize(ng); rd(f, g->data(), ng); }
    const int np = rd1<int32_t>(f);
    for (int i = 0; i < np && f; ++i) {
        BodyPart p; char nm[33] = {}; f.read(nm, 32); p.name = nm;
        int nt; p.material = rd1<int32_t>(f); p.nc = rd1<int32_t>(f); p.nf = rd1<int32_t>(f); nt = rd1<int32_t>(f);
        p.Pc.resize(3 * p.nc); rd(f, p.Pc.data(), p.Pc.size());
        p.idx.resize(8 * p.nc); rd(f, p.idx.data(), p.idx.size());
        p.w.resize(8 * p.nc); rd(f, p.w.data(), p.w.size());
        p.wj.resize(p.nc); rd(f, p.wj.data(), p.nc);
        int nnz = rd1<int32_t>(f);
        p.rowp.resize(p.nf + 1); p.col.resize(nnz); p.val.resize(nnz);
        rd(f, p.rowp.data(), p.rowp.size()); rd(f, p.col.data(), nnz); rd(f, p.val.data(), nnz);
        p.tris.resize(3 * nt); rd(f, p.tris.data(), p.tris.size());
        p.lipness.resize(p.nf); rd(f, p.lipness.data(), p.nf);
        p.edgeDist.resize(p.nf); rd(f, p.edgeDist.data(), p.nf);
        p.body = p.name == "tongue" ? 1 : (std::any_of(p.idx.begin(), p.idx.end(), [](int v) { return v >= 0; }) ? 0 : -1);
        p.ctl = p.Pc; p.pos.assign(3 * p.nf, 0.f); p.nrm.assign(3 * p.nf, 0.f);
        // Rest rendered positions.
        p.restF.assign(3 * p.nf, 0.f);
        for (int r = 0; r < p.nf; ++r)
            for (int k = p.rowp[r]; k < p.rowp[r + 1]; ++k)
                for (int a = 0; a < 3; ++a) p.restF[3 * r + a] += p.val[k] * p.Pc[3 * p.col[k] + a];
        m_parts.push_back(std::move(p));
    }
    if (!f) { m_error = "truncated body file"; m_parts.clear(); return false; }

    // Per soft body: rest matrices, masses, colours, rest contact distances.
    for (Soft& s : m_soft) {
        s.x = s.X; s.xp = s.X; s.v.assign(3 * s.n, 0.f);
        s.Dminv.resize(9 * s.nt); s.vol.resize(s.nt); s.DminvAct.resize(9 * s.nt);
        std::vector<float> mass(s.n, 0.f);
        for (int t = 0; t < s.nt; ++t) {
            const int* q = &s.tets[4 * t];
            float Dm[9];
            for (int a = 0; a < 3; ++a) for (int c = 0; c < 3; ++c) Dm[3 * a + c] = s.X[3 * q[c + 1] + a] - s.X[3 * q[0] + a];
            s.vol[t] = std::fabs(det3(Dm)) / 6.f;
            inv3(Dm, &s.Dminv[9 * t]);
            for (int k = 0; k < 4; ++k) mass[q[k]] += kRho * s.vol[t] / 4.f;
        }
        s.DminvAct = s.Dminv;
        s.quat.assign(4 * (size_t)s.nt, 0.f); for (int t = 0; t < s.nt; ++t) s.quat[4 * t + 3] = 1.f;
        // Tongue: the floor of the mouth under it is LOOSE tissue (sublingual
        // space + genioglossus), not bone -- the body slides forward over it.
        // Those nodes become soft anchors (pin = 2); the root stays on the hyoid.
        if (&s == &m_soft.back() && m_soft.size() > 1)
            for (int i = 0; i < s.n; ++i) if (s.pin[i] == 1 && s.wj[i] > 0.9f) s.pin[i] = 2;
        // Face: no bone moves "half with the jaw" -- tissue pinned to a blend of
        // skull and jaw (cheeks at the bite line) is soft tissue stretched
        // between the two: a soft anchor, not a hard pin.
        if (&s == &m_soft.front())
            for (int i = 0; i < s.n; ++i) if (s.pin[i] == 1 && s.wj[i] > 0.05f && s.wj[i] < 0.95f) s.pin[i] = 2;
        s.invM.resize(s.n);
        for (int i = 0; i < s.n; ++i) s.invM[i] = (s.pin[i] == 1 || mass[i] <= 0.f) ? 0.f : 1.f / mass[i];
        // Greedy colouring: no two tets of one colour share a node.
        std::vector<uint64_t> used(s.n, 0);
        std::vector<int> col(s.nt, 0);
        int ncol = 0;
        for (int t = 0; t < s.nt; ++t) {
            uint64_t m = 0; for (int k = 0; k < 4; ++k) m |= used[s.tets[4 * t + k]];
            int c = 0; while (c < 63 && (m >> c & 1)) ++c;
            col[t] = c; ncol = std::max(ncol, c + 1);
            for (int k = 0; k < 4; ++k) used[s.tets[4 * t + k]] |= 1ull << c;
        }
        if (std::getenv("HS_DBG")) std::fprintf(stderr, "body: %d nodes %d tets %d colours\n", s.n, s.nt, ncol);
        {   // cells (6 tets each) coloured by their nodes, for the volume constraint
            const int ncell = s.nt / 6;
            std::vector<uint64_t> usedC(s.n, 0);
            int nc2 = 0; std::vector<int> cc(ncell);
            for (int c = 0; c < ncell; ++c) {
                uint64_t m = 0; for (int k = 0; k < 24; ++k) m |= usedC[s.tets[24 * c + k]];
                int q = 0; while (q < 63 && (m >> q & 1)) ++q;
                cc[c] = q; nc2 = std::max(nc2, q + 1);
                for (int k = 0; k < 24; ++k) usedC[s.tets[24 * c + k]] |= 1ull << q;
            }
            s.cellColors.assign(nc2, {});
            for (int c = 0; c < ncell; ++c) {
                bool free = false; for (int k = 0; k < 24; ++k) free |= s.invM[s.tets[24 * c + k]] > 0.f;
                if (free) s.cellColors[cc[c]].push_back(c);
            }
            s.cellVol.assign(ncell, 0.f);
            for (int t = 0; t < 6 * ncell; ++t) s.cellVol[t / 6] += s.vol[t];
        }
        s.colors.assign(ncol, {});
        for (int t = 0; t < s.nt; ++t) {
            bool free = false; for (int k = 0; k < 4; ++k) free |= s.invM[s.tets[4 * t + k]] > 0.f;
            if (free) s.colors[col[t]].push_back(t);                  // all-bone tets never move
        }
        // Rest contact distances (never pushed beyond where rest already is).
        s.restPhiS.resize(s.n); s.restPhiJ.resize(s.n); s.restPhiLs.resize(s.n); s.restPhiLj.resize(s.n);
        for (int i = 0; i < s.n; ++i) {
            s.restPhiS[i] = sdf(m_grid.hardS, &s.X[3 * i], nullptr);
            s.restPhiJ[i] = sdf(m_grid.hardJ, &s.X[3 * i], nullptr);
            s.restPhiLs[i] = sdf(m_grid.linS, &s.X[3 * i], nullptr);
            s.restPhiLj[i] = sdf(m_grid.linJ, &s.X[3 * i], nullptr);
            // Tissue that sits INSIDE a bone (teeth sockets / alveolar bone under
            // the gums) is attached to that bone.
            // Inside the gum / bone (beyond the crowns' height) = bone; a node that
            // only overlaps a tooth crown a little stays soft (lip on the teeth).
            const bool crownZone = std::fabs(s.X[3 * i + 1] + 0.1f) < 0.9f;
            // Anatomy: the upper teeth/gums never reach below the bite (~-0.1 cm),
            // the lower ones never above it -- a field that says otherwise is wrong.
            const float yy = s.X[3 * i + 1];
            // (GNM: upper incisor edge y -0.08, labial face z -0.87; lower edge
            // y -0.10, labial face z -1.10.) Nothing in front of the teeth is bone.
            const float zz = s.X[3 * i + 2];
            const bool inUpper = yy > -0.10f && zz < -0.80f && s.restPhiS[i] < (crownZone ? -0.12f : 0.f);
            const bool inLower = yy < -0.05f && zz < -1.00f && s.restPhiJ[i] < (crownZone ? -0.12f : 0.f);
            if (!s.pin[i] && (inUpper || inLower)) {
                s.pin[i] = 1; s.invM[i] = 0.f;
                s.wj[i] = inLower && (!inUpper || s.restPhiJ[i] < s.restPhiS[i]) ? 1.f : 0.f;
                if (std::getenv("HS_DBG") && ((s.wj[i] == 0.f && s.X[3 * i + 1] < -0.3f) || (s.wj[i] == 1.f && s.X[3 * i + 1] > 0.1f)))
                    std::fprintf(stderr, "suspicious bone pin: %s at (%.2f %.2f %.2f) phiS %.2f phiJ %.2f\n", s.wj[i] == 0.f ? "SKULL" : "JAW", s.X[3 * i], s.X[3 * i + 1], s.X[3 * i + 2], s.restPhiS[i], s.restPhiJ[i]);
            }
        }
    }
    for (Line& L : m_line) {
        const Soft& s = m_soft[L.body];
        // Force shared by tissue mass (a body force over the insertion): every
        // part of the insertion accelerates alike, light edge nodes are not flung.
        float sw = 0; for (size_t k = 0; k < L.w.size(); ++k) sw += s.invM[L.node[k]] > 0.f ? L.w[k] / s.invM[L.node[k]] : 0.f;
        L.wn.resize(L.w.size());
        for (size_t k = 0; k < L.w.size(); ++k) L.wn[k] = s.invM[L.node[k]] > 0.f ? L.w[k] / s.invM[L.node[k]] / std::max(sw, 1e-9f) : 0.f;
        L.k = maxForce(L.name);
        L.L0.resize(L.node.size());
        for (size_t k = 0; k < L.node.size(); ++k) {
            const float* p = &s.X[3 * L.node[k]];
            L.L0[k] = std::sqrt((p[0] - L.o[0]) * (p[0] - L.o[0]) + (p[1] - L.o[1]) * (p[1] - L.o[1]) + (p[2] - L.o[2]) * (p[2] - L.o[2]));
        }
    }
    buildContacts();
    m_actA.assign(m_act.size(), 0.f);
    m_lineA.assign(m_line.size(), 0.f);
    m_jawAngle = 0; m_cj = 1; m_sj = 0;
    updateSurfaces();
    return true;
}

// Maximum active contraction of each in-tissue muscle (fraction of length).
// Tongue: transverse + vertical squeeze give ~1.45x protrusion (measured
// human range 1.3-1.6x); lip sphincter ~35%.
float MouthBody::maxStrain(const std::string& nm, float dflt) {
    if (nm == "OO") return 0.33f;     // ~30% circumferential shortening at full pucker
    if (nm == "POUT") return 0.30f;
    if (nm == "SL" || nm == "IL") return 0.30f;
    if (nm == "TRANS") return 0.60f;     // core weight ~0.5 -> ~27% squeeze
    if (nm == "VERT") return 0.50f;
    if (nm == "LONG_L" || nm == "LONG_R") return 0.30f;
    return dflt;
}

// Maximum force of each line muscle (dyn = 1e-5 N). Facial muscles: ~0.5-3 N.
float MouthBody::maxForce(const std::string& nm) {
    auto is = [&](const char* p) { return nm.rfind(p, 0) == 0; };
    if (is("ZYG")) return 8.0e4f;   // was 2.4e4: corners moved only ~1.7 mm; a big smile pulls them 5-10 mm out and up
    if (is("RIS")) return 6.5e4f;   // was 2.0e4 (see ZYG)
    if (is("BUC")) return 4.0e4f;
    if (is("LAO")) return 3.0e4f;
    if (is("DAO")) return 4.0e4f;
    if (is("LLS")) return 4.0e4f;   // was 1.8e4 (lifted the lip only ~2.5 mm); 6e4 lifted it past the gums at full raise
    if (is("DLI")) return 1.5e4f;
    if (is("MENT")) return 1.2e5f;
    if (is("GGP")) return 1.0e4f;   // was 4e4: it crushed the tongue's underside against the root (52 inverted); protrusion comes from TRANS/VERT anyway
    if (is("GGA")) return 8.0e4f;
    if (is("SG")) return 4.0e4f;
    if (is("HG")) return 3.0e4f;
    if (is("PG")) return 5.0e4f;
    return 4.0e4f;
}

int MouthBody::actIndex(const char* nm) const { for (size_t i = 0; i < m_act.size(); ++i) if (m_act[i].name == nm) return (int)i; return -1; }
int MouthBody::lineIndex(const char* nm) const { for (size_t i = 0; i < m_line.size(); ++i) if (m_line[i].name == nm) return (int)i; return -1; }

void MouthBody::boneXf(float wj, const float* X, float* out) const {
    if (wj <= 0.f) { out[0] = X[0]; out[1] = X[1]; out[2] = X[2]; return; }
    const float y = X[1] - m_hinge[1], z = X[2] - m_hinge[2];
    const float ry = m_hinge[1] + y * m_cj - z * m_sj, rz = m_hinge[2] + y * m_sj + z * m_cj;
    out[0] = X[0];
    out[1] = X[1] + wj * (ry - X[1]);
    out[2] = X[2] + wj * (rz - X[2]);
}

// Trilinear sample of a field on the collision grid (+ gradient if asked).
float MouthBody::sdf(const std::vector<float>& g, const float* p, float* grad) const {
    const Grid& G = m_grid;
    float u[3]; int i0[3];
    for (int a = 0; a < 3; ++a) {
        u[a] = (p[a] - G.lo[a]) / G.h;
        if (u[a] < 0.f || u[a] > (float)(G.d[a] - 1) - 1e-3f) { if (grad) grad[0] = grad[1] = grad[2] = 0.f; return 9.f; }
        i0[a] = std::min((int)u[a], G.d[a] - 2); u[a] -= (float)i0[a];
    }
    auto at = [&](int i, int j, int k) { return g[((size_t)(i0[0] + i) * G.d[1] + (i0[1] + j)) * G.d[2] + (i0[2] + k)]; };
    float c[2][2][2];
    for (int i = 0; i < 2; ++i) for (int j = 0; j < 2; ++j) for (int k = 0; k < 2; ++k) c[i][j][k] = at(i, j, k);
    auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
    float v = lerp(lerp(lerp(c[0][0][0], c[0][0][1], u[2]), lerp(c[0][1][0], c[0][1][1], u[2]), u[1]),
                   lerp(lerp(c[1][0][0], c[1][0][1], u[2]), lerp(c[1][1][0], c[1][1][1], u[2]), u[1]), u[0]);
    if (grad) {
        grad[0] = (lerp(lerp(c[1][0][0], c[1][0][1], u[2]), lerp(c[1][1][0], c[1][1][1], u[2]), u[1]) -
                   lerp(lerp(c[0][0][0], c[0][0][1], u[2]), lerp(c[0][1][0], c[0][1][1], u[2]), u[1])) / G.h;
        grad[1] = (lerp(lerp(c[0][1][0], c[0][1][1], u[2]), lerp(c[1][1][0], c[1][1][1], u[2]), u[0]) -
                   lerp(lerp(c[0][0][0], c[0][0][1], u[2]), lerp(c[1][0][0], c[1][0][1], u[2]), u[0])) / G.h;
        grad[2] = (lerp(lerp(c[0][0][1], c[0][1][1], u[1]), lerp(c[1][0][1], c[1][1][1], u[1]), u[0]) -
                   lerp(lerp(c[0][0][0], c[0][1][0], u[1]), lerp(c[1][0][0], c[1][1][0], u[1]), u[0])) / G.h;
    }
    return v;
}

// Pose (articulator targets, already anatomy-limited) -> muscle activations.
void MouthBody::applyMuscles(const Pose& p, float dt) {
    auto c01 = [](float v) { return std::clamp(v, 0.f, 1.f); };
    std::vector<float> tA(m_act.size(), 0.f), tL(m_line.size(), 0.f);
    auto A = [&](const char* nm, float v) { int i = actIndex(nm); if (i >= 0) tA[i] = c01(tA[i] + v); };
    auto L = [&](const char* nm, float v) { int i = lineIndex(nm); if (i >= 0) tL[i] = c01(tL[i] + v); };
    auto LB = [&](const char* nm, float v) { std::string s(nm); L((s + "_L").c_str(), v); L((s + "_R").c_str(), v); };
    const float round_ = c01(p[LIP_ROUND]), spread = c01(p[LIP_SPREAD]), prot = c01(p[LIP_PROTRUDE]);
    const float up = p[LIP_UPPER], lo = p[LIP_LOWER];
    // Lips.
    A("OO", 0.9f * round_ + 0.3f * prot);
    A("POUT", prot + 0.4f * round_);
    LB("ZYG", 0.7f * spread); LB("RIS", 0.9f * spread); LB("LAO", 0.3f * spread); LB("BUC", 0.25f * spread + 0.2f * round_ * 0.f);
    LB("LLS", std::max(0.f, up));
    LB("DLI", std::max(0.f, -lo));
    L("MENT", std::max(0.f, lo));
    A("OO", 0.3f * std::max(0.f, lo));                  // lower lip pressed up (F/V): mentalis + orbicularis
    // A smile stretches the orbicularis ring along the lips; lips keep their
    // volume, so they get THINNER. Negative activation = passive elongation
    // along the fibres (only when the ring is not contracting for rounding).
    if (const int oo = actIndex("OO"); oo >= 0 && tA[oo] < 1e-3f) tA[oo] = -0.55f * spread * (1.f - round_);
    // Tongue (a muscular hydrostat: squeezing it across makes it longer).
    const float out = c01(p[TIP_OUT]), tip = std::clamp(p[TIP_UP], -1.f, 1.2f), lat = std::clamp(p[TIP_LAT], -1.f, 1.f);
    const float by = std::clamp(p[TB_Y], -1.5f, 1.5f) / 1.5f, bx = std::clamp(p[TB_X], -1.5f, 1.5f) / 1.5f;
    A("TRANS", 0.9f * out + 0.3f * std::max(0.f, by));
    A("VERT", 0.7f * out);
    L("GGP", out + 0.6f * std::max(0.f, bx) + 0.2f * std::max(0.f, p[TIP_FWD]));
    A("SL", std::max(0.f, tip));
    A("IL", std::max(0.f, -tip));
    L("GGA", 0.5f * std::max(0.f, -tip));
    A("LONG_L", std::max(0.f, -lat) * (0.5f + 0.5f * out));
    A("LONG_R", std::max(0.f, lat) * (0.5f + 0.5f * out));
    LB("SG", 0.5f * std::max(0.f, by) + 0.6f * std::max(0.f, -bx));
    LB("PG", 0.6f * std::max(0.f, by));
    LB("HG", std::max(0.f, -by));
    if (const char* only = std::getenv("HS_ONLY")) {           // debug: one muscle alone, fully on
        std::fill(tA.begin(), tA.end(), 0.f); std::fill(tL.begin(), tL.end(), 0.f);
        if (actIndex(only) >= 0) tA[actIndex(only)] = 1.f;
        if (lineIndex(only) >= 0) tL[lineIndex(only)] = 1.f;
    }
    // Floor of the mouth / hyoid (cm, in the jaw's frame): mylohyoid lifts the
    // floor up to ~0.6 cm, the suprahyoids bring the hyoid ~0.7 cm forward.
    {
        const float mh = c01(0.9f * out + 0.5f * std::max(0.f, by)), hy = c01(out + 0.4f * std::max(0.f, bx));
        const float k2 = 1.f - std::exp(-dt / 0.05f);
        const float tf[3] = {0.f, 0.60f * mh, 0.45f * hy}, th[3] = {0.f, 0.f, 0.f};
        for (int a = 0; a < 3; ++a) { m_floorOff[a] += (tf[a] - m_floorOff[a]) * k2; m_hyoidOff[a] += (th[a] - m_hyoidOff[a]) * k2; }
    }
    // First-order activation dynamics (muscle twitch).
    const float k = 1.f - std::exp(-dt / kTau);
    for (size_t i = 0; i < tA.size(); ++i) m_actA[i] += (tA[i] - m_actA[i]) * k;
    for (size_t i = 0; i < tL.size(); ++i) m_lineA[i] += (tL[i] - m_lineA[i]) * k;
    // Active strain -> each tet's (muscle-contracted) rest shape. Several
    // muscles in one tet COMPOSE (product of their stretch tensors).
    for (Soft& s : m_soft) s.DminvAct = s.Dminv;
    std::vector<std::vector<float>> acc(m_soft.size());
    std::vector<std::vector<char>> any(m_soft.size());
    for (size_t b = 0; b < m_soft.size(); ++b) { acc[b].assign(9 * (size_t)m_soft[b].nt, 0.f); any[b].assign(m_soft[b].nt, 0); }
    for (size_t m = 0; m < m_act.size(); ++m) {
        const float a = m_actA[m];
        if (std::fabs(a) < 1e-4f) continue;                  // < 0: passively stretched along the fibres (thins across)
        const Active& M = m_act[m];
        for (size_t q = 0; q < M.tet.size(); ++q) {
            const float s = 1.f - M.k * a * M.w[q];            // stretch along the fibre (<1)
            const float* f = &M.fib[3 * q]; const float* bl = &M.bulge[3 * q];
            const bool iso = bl[0] * bl[0] + bl[1] * bl[1] + bl[2] * bl[2] < 0.5f;
            // Inverse stretch tensor of this muscle: fibre 1/s; bulge s (or transverse sqrt(s)).
            float Bi[9];
            const float cf = 1.f / s - 1.f, ct = std::sqrt(s) - 1.f, cb = s - 1.f;
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) {
                float v = (r == c ? 1.f : 0.f) + cf * f[r] * f[c];
                if (iso) v += ct * ((r == c ? 1.f : 0.f) - f[r] * f[c]);
                else v += cb * bl[r] * bl[c];
                Bi[3 * r + c] = v;
            }
            float* Ai = &acc[M.body][9 * (size_t)M.tet[q]];
            if (!any[M.body][M.tet[q]]) { std::memcpy(Ai, Bi, sizeof Bi); any[M.body][M.tet[q]] = 1; }
            else { float t[9]; mul3(Ai, Bi, t); std::memcpy(Ai, t, sizeof t); }
        }
    }
    for (size_t b = 0; b < m_soft.size(); ++b) {
        Soft& s = m_soft[b];
        for (int t = 0; t < s.nt; ++t) {
            if (!any[b][t]) continue;
            float* Ai = &acc[b][9 * (size_t)t];
            const float d = det3(Ai);
            if (d <= 1e-3f) continue;
            const float n = 1.f / std::cbrt(d);                 // volume-preserving
            for (int i = 0; i < 9; ++i) Ai[i] *= n;
            mul3(&s.Dminv[9 * t], Ai, &s.DminvAct[9 * t]);
        }
    }
}

// Where the lips meet at rest (cm, measured on GNM): splits upper / lower lip.
static float slitY(float x) {
    static const float X[] = {0.f, 0.8f, 1.6f, 2.0f, 2.3f, 2.6f, 9.f}, Y[] = {0.06f, 0.07f, 0.015f, -0.05f, -0.10f, -0.10f, -0.10f};
    x = std::fabs(x);
    for (int i = 0; i < 6; ++i) if (x <= X[i + 1]) { const float t = (x - X[i]) / (X[i + 1] - X[i]); return Y[i] + t * (Y[i + 1] - Y[i]); }
    return -0.10f;
}

// Contact runs on the REAL surface (GNM's lips, lining, tongue -- embedded in
// the tissue), not on the voxel nodes: a surface point p = sum w_k x_k; its
// correction goes back to the nodes through the same weights.
void MouthBody::buildContacts() {
    m_cp.clear();
    for (const BodyPart& p : m_parts) {
        const bool lips = p.name == "lips" || p.name == "mouth_wall", tongue = p.name == "tongue";
        if (!lips && !tongue) continue;
        for (int i = 0; i < p.nc; ++i) {
            if (p.idx[8 * i] < 0) continue;
            CP c; c.body = tongue ? 1 : 0;
            for (int k = 0; k < 8; ++k) { c.n[k] = p.idx[8 * i + k]; c.w[k] = p.w[8 * i + k]; }
            for (int a = 0; a < 3; ++a) c.X[a] = p.Pc[3 * i + a];
            // Only the front of the mouth can touch something (lips, tongue tip, teeth).
            // Upper or lower lip = the tissue the point RIDES (GNM's lower lip pokes
            // slightly above the seam, so its own height would mislabel it).
            if (tongue) c.group = 2;
            else {
                const Soft& sb = m_soft[0];
                float up = 0.f;
                for (int k = 0; k < 8; ++k) { const float* Xn = &sb.X[3 * c.n[k]]; if (Xn[1] > slitY(Xn[0])) up += std::fabs(c.w[k]); }
                float tot = 0.f; for (int k = 0; k < 8; ++k) tot += std::fabs(c.w[k]);
                c.group = up >= 0.5f * tot ? 0 : 1;
            }
            c.rest[0] = sdf(m_grid.hardS, c.X, nullptr);
            c.rest[1] = sdf(m_grid.hardJ, c.X, nullptr);
            c.rest[2] = sdf(m_grid.linS, c.X, nullptr);
            c.rest[3] = sdf(m_grid.linJ, c.X, nullptr);
            m_cp.push_back(c);
        }
    }
    // Commissure "zipper": near each mouth corner, upper-lip points are tied to
    // the lower-lip points facing them (rest distance < 3.5 mm, |x| > 1.6 cm).
    // The corner is anchored by the modiolus: in a smile it moves back and up
    // but stays closed -- the lips must not unzip to show the gums and cheeks.
    m_zip.clear();
    for (size_t a = 0; a < m_cp.size(); ++a) {
        const CP& A = m_cp[a];
        if (A.group != 0 || std::fabs(A.X[0]) < 1.6f) continue;
        int best = -1; float bd = 0.35f;
        for (size_t b = 0; b < m_cp.size(); ++b) {
            const CP& B = m_cp[b];
            if (B.group != 1 || B.X[0] * A.X[0] < 0.f) continue;
            const float d = std::sqrt((A.X[0] - B.X[0]) * (A.X[0] - B.X[0]) + (A.X[1] - B.X[1]) * (A.X[1] - B.X[1]) + (A.X[2] - B.X[2]) * (A.X[2] - B.X[2]));
            if (d < bd) { bd = d; best = (int)b; }
        }
        if (best >= 0) m_zip.push_back({(int)a, best, bd});
    }
}

void MouthBody::cpPos(const CP& c, float* o) const {
    const Soft& s = m_soft[c.body];
    o[0] = o[1] = o[2] = 0.f;
    for (int k = 0; k < 8; ++k) { const float* x = &s.x[3 * c.n[k]]; o[0] += c.w[k] * x[0]; o[1] += c.w[k] * x[1]; o[2] += c.w[k] * x[2]; }
}

// Move a surface point by d (a unilateral constraint along unit n with
// violation C<0): nodes move by invM_k w_k * lambda * n.
void MouthBody::cpPush(const CP& c, const float* n, float C, float extraDen, float* lamOut) {
    Soft& s = m_soft[c.body];
    float den = extraDen;
    for (int k = 0; k < 8; ++k) den += c.w[k] * c.w[k] * s.invM[c.n[k]];
    if (den < 1e-12f) { if (lamOut) *lamOut = 0.f; return; }
    const float dl = -C / den;
    if (lamOut) { *lamOut = dl; return; }
    for (int k = 0; k < 8; ++k) {
        const float f = s.invM[c.n[k]] * c.w[k] * dl;
        float* x = &s.x[3 * c.n[k]];
        x[0] += f * n[0]; x[1] += f * n[1]; x[2] += f * n[2];
    }
}

void MouthBody::contacts(float /*h*/) {
    static const bool noSdf = std::getenv("HS_NOSDF") != nullptr, noSoft = std::getenv("HS_NOSOFT") != nullptr;
    // 0) Commissure zipper (see buildContacts): the outermost pairs stay closed;
    //    further in, the lips may part a little more as the jaw opens.
    {
        const float jawFrac = std::clamp(m_jawAngle / (0.62f * 22.f * kPi / 180.f), 0.f, 1.f);
        for (const Zip& z : m_zip) {
            const CP& A = m_cp[z.a]; const CP& B = m_cp[z.b];
            float pa[3], pb[3]; cpPos(A, pa); cpPos(B, pb);
            const float d[3] = {pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]};
            const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            // 0 at 1.6 cm .. 1 by 2.3 cm: the corner closes where the visible teeth
            // end (the cheek lies on the back teeth), so a smile never shows the
            // inside of the cheeks.
            const float corner = std::clamp((std::fabs(A.X[0]) - 1.6f) / 0.7f, 0.f, 1.f);
            const float maxL = z.rest + 0.03f + jawFrac * (0.08f + 0.6f * (1.f - corner));
            if (l <= maxL || l < 1e-6f) continue;
            const float n[3] = {d[0] / l, d[1] / l, d[2] / l}, nm[3] = {-n[0], -n[1], -n[2]};
            const float half = 0.5f * (l - maxL);
            cpPush(A, n, -half, 0.f, nullptr);
            cpPush(B, nm, -half, 0.f, nullptr);
        }
    }
    // 1) Bone: teeth / gums (everything), mouth lining (tongue). Never deeper than at rest.
    if (!noSdf) for (size_t ci = 0; ci < m_cp.size(); ++ci) {
        const CP& c = m_cp[ci];
        const int nf = c.body == 1 ? 4 : 2;
        for (int fld = 0; fld < nf; ++fld) {
            const bool jaw = fld == 1 || fld == 3;
            const std::vector<float>& G = fld == 0 ? m_grid.hardS : fld == 1 ? m_grid.hardJ : fld == 2 ? m_grid.linS : m_grid.linJ;
            const float lim = std::min(c.rest[fld], kMargin);
            float x[3]; cpPos(c, x);
            float q[3] = {x[0], x[1], x[2]};
            if (jaw) {                                         // into the jaw's rest frame
                const float y = x[1] - m_hinge[1], z = x[2] - m_hinge[2];
                q[1] = m_hinge[1] + y * m_cj + z * m_sj; q[2] = m_hinge[2] - y * m_sj + z * m_cj;
            }
            float gr[3];
            const float phi = sdf(G, q, gr);
            if (phi >= lim) continue;
            // Sweep test: teeth are thin, and a point that crossed one in a single
            // substep would be pushed out of the FAR side by the gradient (it would
            // pass through). If it was outside at the start of the substep, find
            // where its path entered the surface and stop it there: a clash.
            if (phi < lim - 0.03f) {
                const Soft& sb = m_soft[c.body];
                float xp[3] = {0, 0, 0};
                for (int k = 0; k < 8; ++k) for (int a = 0; a < 3; ++a) xp[a] += c.w[k] * sb.xp[3 * c.n[k] + a];
                float qp[3] = {xp[0], xp[1], xp[2]};
                if (jaw) { const float y = xp[1] - m_hinge[1], z = xp[2] - m_hinge[2]; qp[1] = m_hinge[1] + y * m_cjPrev + z * m_sjPrev; qp[2] = m_hinge[2] - y * m_sjPrev + z * m_cjPrev; }
                if (sdf(G, qp, nullptr) >= lim - 0.01f) {
                    float lo = 0.f, hi = 1.f;                  // bisection on the path (in the bone's own frame)
                    for (int it = 0; it < 8; ++it) {
                        const float t = 0.5f * (lo + hi);
                        const float qt[3] = {qp[0] + t * (q[0] - qp[0]), qp[1] + t * (q[1] - qp[1]), qp[2] + t * (q[2] - qp[2])};
                        (sdf(G, qt, nullptr) >= lim ? lo : hi) = t;
                    }
                    const float back[3] = {xp[0] + lo * (x[0] - xp[0]) - x[0], xp[1] + lo * (x[1] - xp[1]) - x[1], xp[2] + lo * (x[2] - xp[2]) - x[2]};
                    const float bl = std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
                    if (bl > 1e-6f) { const float dir[3] = {back[0] / bl, back[1] / bl, back[2] / bl}; cpPush(c, dir, -bl, 0.f, nullptr); continue; }
                }
            }
            const float gl = std::sqrt(gr[0] * gr[0] + gr[1] * gr[1] + gr[2] * gr[2]);
            if (gl < 1e-6f) continue;
            for (float& v : gr) v /= gl;
            if (jaw) { const float gy = gr[1], gz = gr[2]; gr[1] = gy * m_cj - gz * m_sj; gr[2] = gy * m_sj + gz * m_cj; }
            cpPush(c, gr, phi - lim, 0.f, nullptr);
        }
    }
    if (noSoft) return;
    // 2) Soft-soft: upper lip vs lower lip, tongue vs lips. Points never get
    //    closer than kContactR (or than they were at rest, if closer).
    const float cs = kContactR;
    m_cpPos.resize(3 * m_cp.size());
    for (size_t i = 0; i < m_cp.size(); ++i) cpPos(m_cp[i], &m_cpPos[3 * i]);
    // Fixed-size spatial hash (head/next arrays): no allocation per substep.
    constexpr int kHB = 8192;
    m_hHead.assign(kHB, -1); m_hNext.assign(m_cp.size(), -1);
    auto cell = [&](float v) { return (int64_t)std::floor(v / cs); };
    auto hk = [](int64_t i, int64_t j, int64_t k) { return (int)((uint64_t)((i * 73856093) ^ (j * 19349663) ^ (k * 83492791)) & (kHB - 1)); };
    for (size_t i = 0; i < m_cp.size(); ++i)
        if (m_cp[i].group != 0) { const int b = hk(cell(m_cpPos[3 * i]), cell(m_cpPos[3 * i + 1]), cell(m_cpPos[3 * i + 2])); m_hNext[i] = m_hHead[b]; m_hHead[b] = (int)i; }
    for (size_t a = 0; a < m_cp.size(); ++a) {
        const CP& A = m_cp[a];
        if (A.group == 1) continue;                            // queries come from upper lip and tongue
        const float* pa = &m_cpPos[3 * a];
        const int64_t i0 = cell(pa[0]), j0 = cell(pa[1]), k0 = cell(pa[2]);
        for (int64_t di = -1; di <= 1; ++di) for (int64_t dj = -1; dj <= 1; ++dj) for (int64_t dk = -1; dk <= 1; ++dk) {
            for (int bi = m_hHead[hk(i0 + di, j0 + dj, k0 + dk)]; bi >= 0; bi = m_hNext[bi]) {
                const CP& B = m_cp[bi];
                if (B.group == A.group || (A.group == 2 && B.group == 2)) continue;
                if (A.group == 0 && B.group != 1) continue;     // upper lip only vs lower lip
                float pA[3], pB[3]; cpPos(A, pA); cpPos(B, pB);
                float d[3] = {pB[0] - pA[0], pB[1] - pA[1], pB[2] - pA[2]};
                const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                const float r0 = std::sqrt((B.X[0] - A.X[0]) * (B.X[0] - A.X[0]) + (B.X[1] - A.X[1]) * (B.X[1] - A.X[1]) + (B.X[2] - A.X[2]) * (B.X[2] - A.X[2]));
                const float minD = std::min(cs, 0.9f * r0);
                if (l >= minD || l < 1e-7f) continue;
                const float n[3] = {d[0] / l, d[1] / l, d[2] / l}, nm[3] = {-n[0], -n[1], -n[2]};
                // Shared lambda: denominators of both sides.
                float denA = 0, denB = 0;
                for (int k = 0; k < 8; ++k) { denA += A.w[k] * A.w[k] * m_soft[A.body].invM[A.n[k]]; denB += B.w[k] * B.w[k] * m_soft[B.body].invM[B.n[k]]; }
                if (denA + denB < 1e-12f) continue;
                const float C = l - minD;                       // < 0
                const float lam = -C / (denA + denB);
                for (int k = 0; k < 8; ++k) {
                    float fa = m_soft[A.body].invM[A.n[k]] * A.w[k] * lam, fb = m_soft[B.body].invM[B.n[k]] * B.w[k] * lam;
                    float* xa = &m_soft[A.body].x[3 * A.n[k]]; float* xb = &m_soft[B.body].x[3 * B.n[k]];
                    for (int q = 0; q < 3; ++q) { xa[q] += fa * nm[q]; xb[q] += fb * n[q]; }
                }
            }
        }
    }
}

static double g_prof[6] = {};
static int g_profN = 0;
void MouthBody::substep(float h) {
    using clk = std::chrono::steady_clock;
    auto T0 = clk::now();
    const float h2 = h * h;
    const float damp = std::exp(-h * kDamp);
    for (Soft& s : m_soft) {
        s.xp = s.x;
        for (int i = 0; i < s.n; ++i) {
            if (s.pin[i] == 1) {
                boneXf(s.wj[i], &s.X[3 * i], &s.x[3 * i]);
                if (&s == &m_soft.back() && m_soft.size() > 1) {
                    // Tongue base: the floor of the mouth (mylohyoid) lifts and the
                    // hyoid (root) slides forward when the tongue protrudes / rises.
                    const float* o = m_floorOff;                    // floor + hyoid move together
                    s.x[3 * i] += o[0]; s.x[3 * i + 1] += o[1] * m_cj + o[2] * -m_sj; s.x[3 * i + 2] += o[1] * m_sj + o[2] * m_cj;
                }
                continue;
            }
            // Speed limit: real lips and tongue move at most ~20-30 cm/s; capping
            // tissue at kVmax keeps every substep's travel far below a tooth's
            // thickness, so nothing can tunnel through the teeth or gums in a
            // fast move -- it clashes with them instead.
            float* v = &s.v[3 * i];
            for (int a = 0; a < 3; ++a) v[a] *= damp;
            const float sp2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
            if (sp2 > kVmax * kVmax) { const float k = kVmax / std::sqrt(sp2); v[0] *= k; v[1] *= k; v[2] *= k; }
            for (int a = 0; a < 3; ++a) s.x[3 * i + a] += h * v[a];
        }
    }
    auto T1 = clk::now();
    static const bool noT = std::getenv("HS_NOTET") != nullptr;
    // Tissue: every tetrahedron keeps its (muscle-shaped) rest shape, every
    // cell its volume. Colours = no shared nodes -> parallel Gauss-Seidel.
    for (Soft& s : m_soft) {
        if (noT) break;
        float* X = s.x.data(); const float* iM = s.invM.data();
        // Big colours: one parallel loop each (a barrier between colours is
        // what keeps Gauss-Seidel correct). Small colours (a handful of tets)
        // are not worth a barrier each: they run back to back on one thread,
        // all inside one `single` -- one barrier for all of them. Any colour
        // order is valid; only two colours may never run at the same time.
        constexpr int kSmallColour = 256;
        #pragma omp parallel
        {
            for (const auto& cl : s.colors) {
                const int nc = (int)cl.size();
                if (nc < kSmallColour) continue;
                #pragma omp for schedule(static)
                for (int q = 0; q < nc; ++q) {
                    const int t = cl[q];
                    projectTet(X, iM, &s.tets[4 * t], &s.DminvAct[9 * t], s.vol[t], h2, &s.quat[4 * t]);
                }
            }
            #pragma omp single
            for (const auto& cl : s.colors) {
                if ((int)cl.size() >= kSmallColour) continue;
                for (const int t : cl)
                    projectTet(X, iM, &s.tets[4 * t], &s.DminvAct[9 * t], s.vol[t], h2, &s.quat[4 * t]);
            }
            // One volume pass per substep left the face 2-6% too big with the
            // jaw open (the cells could not catch up with the tets); four
            // passes hold it within 2%. Stiffer lambda alone did nothing.
            for (int it = 0; it < kVolPasses; ++it)
            for (const auto& cl : s.cellColors) {
                const int nc = (int)cl.size();
                #pragma omp for schedule(static)
                for (int q = 0; q < nc; ++q) {
                    const int c = cl[q];
                    projectCellVolume(X, iM, &s.tets[24 * c], s.cellVol[c], h2);
                }
            }
        }
    }
    auto T2 = clk::now();
    // Line muscles are FORCE generators: the muscle's tension (activation x
    // its maximum force) is shared over its insertion and pulls toward the
    // bone origin; the tissue's stiffness decides how far it moves.
    static const bool noL = std::getenv("HS_NOLINE") != nullptr;
    for (size_t m = 0; m < (noL ? 0 : m_line.size()); ++m) {
        const Line& L = m_line[m];
        const float a = m_lineA[m];
        if (a < 1e-4f) continue;
        Soft& s = m_soft[L.body];
        float o[3]; boneXf(L.bone ? 1.f : 0.f, L.o, o);
        const float Fm = a * L.k;                               // dyn
        for (size_t k = 0; k < L.node.size(); ++k) {
            const int i = L.node[k];
            if (s.invM[i] == 0.f) continue;
            float* x = &s.x[3 * i];
            float d[3] = {o[0] - x[0], o[1] - x[1], o[2] - x[2]};
            const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (l < 1e-4f) continue;
            const float c = h2 * s.invM[i] * Fm * L.wn[k] / l;  // x += h^2 f / m
            for (int q = 0; q < 3; ++q) x[q] += c * d[q];
        }
    }
    // Soft anchors (loose tissue to bone): compliant zero-length springs.
    for (Soft& s : m_soft) {
        const bool tg = &s == &m_soft.back() && m_soft.size() > 1;
        for (int i = 0; i < s.n; ++i) {
            if (s.pin[i] != 2) continue;
            float tgt[3]; boneXf(s.wj[i], &s.X[3 * i], tgt);
            if (tg) { const float* o = m_floorOff; tgt[1] += o[1] * m_cj - o[2] * m_sj; tgt[2] += o[1] * m_sj + o[2] * m_cj; }
            float* x = &s.x[3 * i];
            const float d[3] = {x[0] - tgt[0], x[1] - tgt[1], x[2] - tgt[2]};
            const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (l < 1e-6f) continue;
            const float alpha = 1.f / kAnchorK;
            const float dl = -l / (s.invM[i] + alpha / h2);
            for (int a = 0; a < 3; ++a) x[a] += s.invM[i] * dl * d[a] / l;
        }
    }
    auto T3 = clk::now();
    static const bool noC = std::getenv("HS_NOCONTACT") != nullptr;
    if (!noC) contacts(h);
    auto T4 = clk::now();
    for (Soft& s : m_soft)
        for (int i = 0; i < 3 * s.n; ++i) s.v[i] = (s.x[i] - s.xp[i]) / h;
    auto T5 = clk::now();
    static const bool prof = std::getenv("HS_PROF") != nullptr;
    if (prof) {
        auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        g_prof[0] += ms(T0, T1); g_prof[1] += ms(T1, T2); g_prof[2] += ms(T2, T3); g_prof[3] += ms(T3, T4); g_prof[4] += ms(T4, T5);
        if (++g_profN % 3000 == 0) std::fprintf(stderr, "per substep (ms): predict %.3f  tissue %.3f  line %.3f  contact %.3f  vel %.3f%c",
            g_prof[0] / g_profN, g_prof[1] / g_profN, g_prof[2] / g_profN, g_prof[3] / g_profN, g_prof[4] / g_profN, 10);
    }
}

std::string MouthBody::meshSummary() const {
    std::string r;
    for (const Soft& s : m_soft) {
        size_t mn = (size_t)-1, mx = 0, tot = 0;
        for (const auto& c : s.colors) { mn = std::min(mn, c.size()); mx = std::max(mx, c.size()); tot += c.size(); }
        size_t cmn = (size_t)-1, cmx = 0;
        for (const auto& c : s.cellColors) { cmn = std::min(cmn, c.size()); cmx = std::max(cmx, c.size()); }
        char b[256];
        std::snprintf(b, sizeof b, "nodes %d tets %d (free %zu) colours %zu [%zu..%zu]  cells colours %zu [%zu..%zu]\n",
                      s.n, s.nt, tot, s.colors.size(), mn, mx, s.cellColors.size(), cmn, cmx);
        r += b;
    }
    return r;
}

void MouthBody::step(const Pose& p, float dt) {
    if (!loaded()) return;
    const auto t0 = std::chrono::steady_clock::now();
    dt = std::clamp(dt, 1e-4f, 1.f / 20.f);
    applyMuscles(p, dt);
    const auto t1 = std::chrono::steady_clock::now();
    // Jaw: same full range as the asset always had (22 deg hinge, sim 0..0.62).
    const float target = std::clamp(p[JAW], 0.f, 1.f) * 0.62f * 22.f * kPi / 180.f;
    // The substep size stays fixed (that is what keeps XPBD stable); when the
    // real-time budget is short, fewer of them run. Muscles and jaw still
    // follow the full dt, so the shape keeps time with the sound and only the
    // tissue's settling wobble is shortened.
    const int nFull = std::max(1, (int)std::ceil(dt * 60.f * kSub));
    const float h = dt / nFull;
    const int n = std::clamp(nFull, 1, std::max(1, maxSubsteps));
    m_lastSub = n;
    const float a0 = m_jawAngle;
    for (int i = 0; i < n; ++i) {
        m_cjPrev = std::cos(m_jawAngle); m_sjPrev = std::sin(m_jawAngle);
        m_jawAngle = a0 + (target - a0) * (float)(i + 1) / n;
        m_cj = std::cos(m_jawAngle); m_sj = std::sin(m_jawAngle);
        substep(h);
    }
    const auto t2 = std::chrono::steady_clock::now();
    updateSurfaces();
    const auto t3 = std::chrono::steady_clock::now();
    auto ms = [](auto a, auto b) { return std::chrono::duration<float, std::milli>(b - a).count(); };
    m_lastMs = ms(t0, t3);
    m_lastSubMs = ms(t1, t2);                          // the substeps alone (what the real-time budget scales)
    m_lastMuscleMs = ms(t0, t1); m_lastSurfMs = ms(t2, t3);
}

void MouthBody::smoothDisplacement(BodyPart& p) {
    if (p.nbrp.empty()) {                       // neighbours: control vertices that share a subdivision row
        std::vector<std::vector<int>> nb(p.nc);
        for (int r = 0; r < p.nf; ++r)
            for (int a = p.rowp[r]; a < p.rowp[r + 1]; ++a)
                for (int b = p.rowp[r]; b < p.rowp[r + 1]; ++b)
                    if (a != b) nb[p.col[a]].push_back(p.col[b]);
        p.nbrp.assign(p.nc + 1, 0);
        for (int i = 0; i < p.nc; ++i) {
            std::sort(nb[i].begin(), nb[i].end()); nb[i].erase(std::unique(nb[i].begin(), nb[i].end()), nb[i].end());
            p.nbrp[i + 1] = p.nbrp[i] + (int)nb[i].size();
        }
        p.nbr.reserve(p.nbrp[p.nc]);
        for (int i = 0; i < p.nc; ++i) p.nbr.insert(p.nbr.end(), nb[i].begin(), nb[i].end());
    }
    p.dA.resize(3 * (size_t)p.nc); p.dB.resize(3 * (size_t)p.nc);
    for (int i = 0; i < 3 * p.nc; ++i) p.dA[i] = p.ctl[i] - p.Pc[i];
    for (int it = 0; it < 3; ++it) {
        for (int i = 0; i < p.nc; ++i) {
            float* o = &p.dB[3 * i]; const float* d = &p.dA[3 * i];
            const int b0 = p.nbrp[i], b1 = p.nbrp[i + 1];
            if (p.idx[8 * i] < 0 || b1 == b0) { o[0] = d[0]; o[1] = d[1]; o[2] = d[2]; continue; }   // on bone: exact
            float m[3] = {0, 0, 0};
            for (int k = b0; k < b1; ++k) { const float* e = &p.dA[3 * p.nbr[k]]; m[0] += e[0]; m[1] += e[1]; m[2] += e[2]; }
            const float inv = 1.f / (float)(b1 - b0);
            for (int c = 0; c < 3; ++c) o[c] = 0.5f * d[c] + 0.5f * m[c] * inv;
        }
        p.dA.swap(p.dB);
    }
    for (int i = 0; i < 3 * p.nc; ++i) p.ctl[i] = p.Pc[i] + p.dA[i];
}

void MouthBody::updateSurfaces() {
    for (BodyPart& p : m_parts) {
        const bool rigid = p.body < 0;
        const bool skull = rigid && std::all_of(p.wj.begin(), p.wj.end(), [](float w) { return w <= 0.f; });
        if (skull && p.nrm[0] + p.nrm[1] + p.nrm[2] != 0.f) continue;     // never moves
        const Soft* s = p.body >= 0 && p.body < (int)m_soft.size() ? &m_soft[p.body] : nullptr;
        for (int i = 0; i < p.nc; ++i) {
            float* o = &p.ctl[3 * i];
            if (s && p.idx[8 * i] >= 0) {
                o[0] = o[1] = o[2] = 0.f;
                for (int k = 0; k < 8; ++k) {
                    const float w = p.w[8 * i + k]; const float* x = &s->x[3 * p.idx[8 * i + k]];
                    o[0] += w * x[0]; o[1] += w * x[1]; o[2] += w * x[2];
                }
            } else {
                boneXf(p.wj[i], &p.Pc[3 * i], o);
            }
        }
        // The control vertices sit inside 2 mm tissue cells with trilinear
        // weights: smooth inside a cell, kinked at its faces. Under compression
        // those kinks showed as ripples running across the lips (the "fluid"
        // look). Smooth the DISPLACEMENT (not the shape) over the surface's own
        // neighbours: cell-scale kinks go, the rest shape and its detail stay.
        if (s && p.nc > 0) smoothDisplacement(p);
        finishSurface(p);
    }
}

// Control vertices -> rendered surface (Loop subdivision matrix) + normals.
void MouthBody::finishSurface(BodyPart& p) {
    const int nt = (int)p.tris.size() / 3;
    if (p.vfp.empty()) {                         // once: which faces touch each vertex
        p.vfp.assign((size_t)p.nf + 1, 0);
        for (int v : p.tris) ++p.vfp[(size_t)v + 1];
        for (int i = 0; i < p.nf; ++i) p.vfp[(size_t)i + 1] += p.vfp[(size_t)i];
        p.vf.resize(p.tris.size());
        std::vector<int> at(p.vfp.begin(), p.vfp.end() - 1);
        for (int t = 0; t < nt; ++t) for (int k = 0; k < 3; ++k) p.vf[(size_t)at[(size_t)p.tris[3 * (size_t)t + k]]++] = t;
        p.fn.resize(3 * (size_t)nt);
    }
    const bool big = p.nf > 4000;
    const float* C = p.ctl.data(); const float* val = p.val.data(); const int* col = p.col.data(); const int* rowp = p.rowp.data(); float* P = p.pos.data();
#pragma omp parallel if (big)
    {
#pragma omp for schedule(static)
        for (int r = 0; r < p.nf; ++r) {
            float x = 0.f, y = 0.f, z = 0.f;
            for (int k = rowp[r]; k < rowp[r + 1]; ++k) { const float v = val[k]; const float* c = C + 3 * (size_t)col[k]; x += v * c[0]; y += v * c[1]; z += v * c[2]; }
            float* o = P + 3 * (size_t)r; o[0] = x; o[1] = y; o[2] = z;
        }
#pragma omp for schedule(static)
        for (int t = 0; t < nt; ++t) {
            const int* f = &p.tris[3 * (size_t)t];
            const float* A = P + 3 * (size_t)f[0]; const float* B = P + 3 * (size_t)f[1]; const float* D = P + 3 * (size_t)f[2];
            const float ux = B[0] - A[0], uy = B[1] - A[1], uz = B[2] - A[2], vx = D[0] - A[0], vy = D[1] - A[1], vz = D[2] - A[2];
            float* n = &p.fn[3 * (size_t)t]; n[0] = uy * vz - uz * vy; n[1] = uz * vx - ux * vz; n[2] = ux * vy - uy * vx;
        }
#pragma omp for schedule(static)
        for (int i = 0; i < p.nf; ++i) {
            float x = 0.f, y = 0.f, z = 0.f;
            for (int k = p.vfp[(size_t)i]; k < p.vfp[(size_t)i + 1]; ++k) { const float* n = &p.fn[3 * (size_t)p.vf[(size_t)k]]; x += n[0]; y += n[1]; z += n[2]; }
            const float l = std::sqrt(x * x + y * y + z * z); float* q = &p.nrm[3 * (size_t)i];
            if (l > 1e-12f) { q[0] = x / l; q[1] = y / l; q[2] = z / l; } else { q[0] = q[1] = 0.f; q[2] = 1.f; }
        }
    }
}

MouthBody::Stats MouthBody::stats() const {
    Stats st;
    double sumV2 = 0; long nFree = 0;
    for (size_t b = 0; b < m_soft.size(); ++b) {
        const Soft& s = m_soft[b];
        double V = 0, V0 = 0;
        for (int t = 0; t < s.nt; ++t) {
            const int* q = &s.tets[4 * t];
            // Tets whose 4 nodes are all on bone are bone (moved by the skeleton), not tissue.
            if (s.pin[q[0]] == 1 && s.pin[q[1]] == 1 && s.pin[q[2]] == 1 && s.pin[q[3]] == 1) continue;
            float Ds[9];
            for (int a = 0; a < 3; ++a) for (int c = 0; c < 3; ++c) Ds[3 * a + c] = s.x[3 * q[c + 1] + a] - s.x[3 * q[0] + a];
            const float v = det3(Ds) / 6.f;
            const float J = v / s.vol[t];
            st.minJ = std::min(st.minJ, J); st.maxJ = std::max(st.maxJ, J);
            if (J <= 0.f) {
                ++st.inverted;
                std::array<float, 4> c{0, 0, 0, (float)b};
                for (int a = 0; a < 3; ++a) c[a] = 0.25f * (s.X[3 * q[0] + a] + s.X[3 * q[1] + a] + s.X[3 * q[2] + a] + s.X[3 * q[3] + a]);
                st.invAt.push_back(c);
                char pb[96]; std::snprintf(pb, sizeof pb, "pins %d%d%d%d wj %.2f %.2f %.2f %.2f", s.pin[q[0]], s.pin[q[1]], s.pin[q[2]], s.pin[q[3]], s.wj[q[0]], s.wj[q[1]], s.wj[q[2]], s.wj[q[3]]);
                st.invPins.push_back(pb);
            }
            if (J < st.worstJ) { st.worstJ = J; st.worstBody = (int)b; for (int a = 0; a < 3; ++a) st.worstAt[a] = 0.25f * (s.X[3 * q[0] + a] + s.X[3 * q[1] + a] + s.X[3 * q[2] + a] + s.X[3 * q[3] + a]); }
            V += v; V0 += s.vol[t];
        }
        (b == 0 ? st.volFace : st.volTongue) = (float)(V / V0);
        for (int i = 0; i < s.n; ++i) {
            if (s.invM[i] == 0.f) continue;
            const float sp = std::sqrt(s.v[3 * i] * s.v[3 * i] + s.v[3 * i + 1] * s.v[3 * i + 1] + s.v[3 * i + 2] * s.v[3 * i + 2]);
            st.maxSpeed = std::max(st.maxSpeed, sp);
            sumV2 += (double)sp * sp; ++nFree;
        }
    }
    // Penetration of the REAL surfaces (contact points) into bone / lining / each other.
    std::vector<float> P(3 * m_cp.size());
    for (size_t i = 0; i < m_cp.size(); ++i) cpPos(m_cp[i], &P[3 * i]);
    for (size_t i = 0; i < m_cp.size(); ++i) {
        const CP& c = m_cp[i];
        const float* x = &P[3 * i];
        const float y = x[1] - m_hinge[1], z = x[2] - m_hinge[2];
        const float qj[3] = {x[0], m_hinge[1] + y * m_cj + z * m_sj, m_hinge[2] - y * m_sj + z * m_cj};
        for (int fld = 0; fld < 2; ++fld) {
            const float pen = std::min(c.rest[fld], kMargin) - sdf(fld == 0 ? m_grid.hardS : m_grid.hardJ, fld == 0 ? x : qj, nullptr);
            if (pen > st.maxPenTeeth) { st.maxPenTeeth = pen; st.penTeethBody = c.body; st.penTeethField = fld; for (int a = 0; a < 3; ++a) st.penTeethAt[a] = c.X[a]; }
        }
        if (c.body == 1) {
            st.maxPenLining = std::max(st.maxPenLining, std::min(c.rest[2], kMargin) - sdf(m_grid.linS, x, nullptr));
            st.maxPenLining = std::max(st.maxPenLining, std::min(c.rest[3], kMargin) - sdf(m_grid.linJ, qj, nullptr));
        }
    }
    for (size_t a = 0; a < m_cp.size(); ++a) {
        const CP& A = m_cp[a];
        if (A.group == 1) continue;
        for (size_t b = 0; b < m_cp.size(); ++b) {
            const CP& B = m_cp[b];
            if (B.group == A.group || B.group == 2 || (A.group == 0 && B.group != 1)) continue;
            float l = 0, r0 = 0;
            for (int q = 0; q < 3; ++q) { l += (P[3 * b + q] - P[3 * a + q]) * (P[3 * b + q] - P[3 * a + q]); r0 += (B.X[q] - A.X[q]) * (B.X[q] - A.X[q]); }
            st.maxPenLips = std::max(st.maxPenLips, std::min(kContactR, 0.9f * std::sqrt(r0)) - std::sqrt(l));
        }
    }
    st.rmsSpeed = nFree ? (float)std::sqrt(sumV2 / nFree) : 0.f;
    st.maxPenLips = std::max(0.f, st.maxPenLips);
    st.maxPenTeeth = std::max(0.f, st.maxPenTeeth);
    st.maxPenLining = std::max(0.f, st.maxPenLining);
    // Opening at the middle of the mouth: lowest upper-lip surface vs highest lower-lip surface (front).
    float uMin = 1e9f, lMax = -1e9f;
    for (size_t i = 0; i < m_cp.size(); ++i) {
        const CP& c = m_cp[i];
        if (c.group == 2 || std::fabs(c.X[0]) > 0.3f || c.X[2] < -0.6f) continue;
        if (c.group == 0) uMin = std::min(uMin, P[3 * i + 1]); else lMax = std::max(lMax, P[3 * i + 1]);
    }
    st.lipGap = uMin - lMax;
    return st;
}

void MouthBody::dumpNodes(int body, const char* path) const {
    if (body < 0 || body >= (int)m_soft.size()) return;
    const Soft& s = m_soft[body];
    FILE* f = std::fopen(path, "w"); if (!f) return;
    for (int i = 0; i < s.n; ++i)
        std::fprintf(f, "%.4f %.4f %.4f %.4f %.4f %.4f %d %.2f%c", s.X[3 * i], s.X[3 * i + 1], s.X[3 * i + 2], s.x[3 * i], s.x[3 * i + 1], s.x[3 * i + 2], s.pin[i], s.wj[i], 10);
    std::fclose(f);
}

bool MouthBody::probe(const char* what, float out[3]) const {
    std::string w(what);
    const char* partName = w == "tip" ? "tongue" : w == "incisor_lo" ? "teeth_bottom" : w == "incisor_up" ? "teeth_top" : "lips";
    const BodyPart* P = nullptr;
    for (const auto& p : m_parts) if (p.name == partName) P = &p;
    if (!P) return false;
    int best = -1; float bv = -1e9f;
    for (int i = 0; i < P->nf; ++i) {
        const float* r = &P->restF[3 * i];
        float score;
        if (w == "tip") score = (r[1] > -0.9f && std::fabs(r[0]) < 0.5f) ? r[2] : -1e9f;   // front of the tip, midline
        else if (w == "incisor_lo") score = std::fabs(r[0]) < 0.4f ? r[1] : -1e9f;
        else if (w == "incisor_up") score = std::fabs(r[0]) < 0.4f ? -r[1] : -1e9f;
        else {
            if (P->lipness[i] < 0.5f) continue;
            if (w == "upper") score = std::fabs(r[0]) < 0.25f && r[1] > 0.05f ? r[2] : -1e9f;           // front of the upper lip
            else if (w == "lower") score = std::fabs(r[0]) < 0.25f && r[1] < 0.0f ? r[2] : -1e9f;
            else if (w == "upper_edge") score = std::fabs(r[0]) < 0.25f && r[1] > 0.06f ? -r[1] : -1e9f; // lowest point of upper lip
            else if (w == "lower_edge") score = std::fabs(r[0]) < 0.25f && r[1] < 0.06f ? r[1] : -1e9f;
            else if (w == "corner_l") score = -r[0];
            else if (w == "corner_r") score = r[0];
            else return false;
        }
        if (score > bv) { bv = score; best = i; }
    }
    if (best < 0) return false;
    out[0] = P->pos[3 * best]; out[1] = P->pos[3 * best + 1]; out[2] = P->pos[3 * best + 2];
    return true;
}

// ── Baked pose space ─────────────────────────────────────────────────────
// The full tissue solve is ~15x too slow to run live on a laptop next to the
// audio and UI, so the animation lagged far behind the sound. tools/bake_poses
// runs the accurate simulation offline, settling each control alone at several
// levels; here the stored control-vertex offsets are blended by the current
// pose (piecewise linear per control). Microseconds per frame, no lag.
// Distance between poses, per control normalised by its range: lips and jaw decide the look.
static float poseKernel(const Pose& a, const Pose& b) {
    float d = 0.f;
    for (int k = 0; k < hotstuff::ART_COUNT; ++k) { const float r = (a[k] - b[k]) / std::max(artMax(k) - artMin(k), 1e-3f); d += r * r; }
    constexpr float kWidth = 0.28f;                     // a shape's influence: a quarter of the range or so
    return std::exp(-d / (kWidth * kWidth));
}

void MouthBody::writeCorrection(std::ofstream& out, const Pose& p, const std::vector<std::vector<float>>& exactCtl) {
    // Whatever the blend gives without any correction, against the simulation.
    const bool was = useCorrections, wasC = resolveBakedContacts; useCorrections = false; resolveBakedContacts = false;
    applyBaked(p);
    useCorrections = was; resolveBakedContacts = wasC;
    out.write((const char*)p.data(), sizeof(float) * hotstuff::ART_COUNT);
    for (size_t i = 0; i < m_parts.size(); ++i) {
        std::vector<float> d(m_parts[i].ctl.size());
        for (size_t j = 0; j < d.size(); ++j) d[j] = exactCtl[i][j] - m_parts[i].ctl[j];
        out.write((const char*)d.data(), d.size() * sizeof(float));
    }
}

bool MouthBody::loadCorrections(const std::string& path) {
    m_psdPoses.clear(); m_psd.clear(); m_psdInv.clear();
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    char magic[4]; f.read(magic, 4);
    if (std::memcmp(magic, "HSP1", 4) != 0) return false;
    const int n = rd1<int32_t>(f);
    for (int s = 0; s < n && f; ++s) {
        Pose p{}; rd(f, p.data(), hotstuff::ART_COUNT);
        std::vector<Sparse> one(m_parts.size());
        for (size_t i = 0; i < m_parts.size(); ++i) { std::vector<float> d(m_parts[i].ctl.size()); rd(f, d.data(), d.size()); one[i] = sparsify(d); }
        m_psdPoses.push_back(p); m_psd.push_back(std::move(one));
    }
    if (!f || m_psdPoses.empty()) { m_psdPoses.clear(); m_psd.clear(); return false; }
    // Exact at every sample: invert the kernel matrix (Gauss-Jordan; a small matrix, once).
    const int N = (int)m_psdPoses.size();
    std::vector<double> A((size_t)N * 2 * N, 0.0);
    for (int a = 0; a < N; ++a) {
        for (int b = 0; b < N; ++b) A[(size_t)a * 2 * N + b] = poseKernel(m_psdPoses[(size_t)a], m_psdPoses[(size_t)b]) + (a == b ? 1e-3 : 0.0);
        A[(size_t)a * 2 * N + N + a] = 1.0;
    }
    for (int c = 0; c < N; ++c) {
        int piv = c; for (int r = c + 1; r < N; ++r) if (std::fabs(A[(size_t)r * 2 * N + c]) > std::fabs(A[(size_t)piv * 2 * N + c])) piv = r;
        if (piv != c) for (int k = 0; k < 2 * N; ++k) std::swap(A[(size_t)piv * 2 * N + k], A[(size_t)c * 2 * N + k]);
        const double d = A[(size_t)c * 2 * N + c]; if (std::fabs(d) < 1e-12) { m_psdPoses.clear(); m_psd.clear(); return false; }
        for (int k = 0; k < 2 * N; ++k) A[(size_t)c * 2 * N + k] /= d;
        for (int r = 0; r < N; ++r) if (r != c) { const double m = A[(size_t)r * 2 * N + c]; if (m != 0.0) for (int k = 0; k < 2 * N; ++k) A[(size_t)r * 2 * N + k] -= m * A[(size_t)c * 2 * N + k]; }
    }
    m_psdInv.resize((size_t)N * N);
    for (int a = 0; a < N; ++a) for (int b = 0; b < N; ++b) m_psdInv[(size_t)a * N + b] = (float)A[(size_t)a * 2 * N + N + b];
    m_psdPhi.resize((size_t)N); m_psdW.resize((size_t)N);
    return true;
}

void MouthBody::applyCorrections(const Pose& p) {
    const int N = (int)m_psdPoses.size();
    for (int a = 0; a < N; ++a) m_psdPhi[(size_t)a] = poseKernel(p, m_psdPoses[(size_t)a]);
    for (int a = 0; a < N; ++a) { float w = 0.f; const float* row = &m_psdInv[(size_t)a * N]; for (int b = 0; b < N; ++b) w += row[b] * m_psdPhi[(size_t)b]; m_psdW[(size_t)a] = w; }
    for (int a = 0; a < N; ++a) {
        const float w = m_psdW[(size_t)a]; if (std::fabs(w) < 0.01f) continue;
        for (size_t i = 0; i < m_parts.size(); ++i) {
            if (hideCoarseTeeth && (m_parts[i].material == 1 || m_parts[i].material == 5)) continue;
            addSparse(m_parts[i].ctl, m_psd[(size_t)a][i], w);
        }
    }
}

MouthBody::Sparse MouthBody::sparsify(const std::vector<float>& d) {
    constexpr float kMove = 2e-4f;       // 2 microns: nothing you could see
    Sparse s;
    for (size_t j = 0; j + 2 < d.size(); j += 3)
        if (std::fabs(d[j]) > kMove || std::fabs(d[j + 1]) > kMove || std::fabs(d[j + 2]) > kMove) { s.at.push_back((int)j); s.xyz.insert(s.xyz.end(), {d[j], d[j + 1], d[j + 2]}); }
    return s;
}

bool MouthBody::loadBake(const std::string& path) {
    m_bake.clear(); m_bakeRest.clear();
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    char magic[4]; f.read(magic, 4);
    if (std::memcmp(magic, "HSK3", 4) != 0) return false;
    rd(f, m_bakeBase.data(), hotstuff::ART_COUNT);   // the pose the samples were baked around
    const int np = rd1<int32_t>(f);
    if (np != (int)m_parts.size()) return false;
    std::vector<int> nc(np);
    for (int i = 0; i < np; ++i) { nc[i] = rd1<int32_t>(f); if (nc[i] != m_parts[i].nc) return false; }
    m_bakeRest.resize(np);
    for (int i = 0; i < np; ++i) { m_bakeRest[i].resize(3 * (size_t)nc[i]); rd(f, m_bakeRest[i].data(), m_bakeRest[i].size()); }
    const int na = rd1<int32_t>(f);
    for (int a = 0; a < na && f; ++a) {
        BakeArt B; B.art = rd1<int32_t>(f);
        const int ns = rd1<int32_t>(f);
        B.vals.resize(ns); rd(f, B.vals.data(), ns);
        B.d.resize(ns);
        for (int k = 0; k < ns; ++k) {
            B.d[k].resize(np);
            for (int i = 0; i < np; ++i) { std::vector<float> full(3 * (size_t)nc[i]); rd(f, full.data(), full.size()); B.d[k][i] = sparsify(full); }
        }
        m_bake.push_back(std::move(B));
    }
    // Jaw correctives (pairs): C[ia][ib] per part.
    m_bakePairs.clear();
    const int npairs = rd1<int32_t>(f);
    for (int q = 0; q < npairs && f; ++q) {
        BakePair P; P.a = rd1<int32_t>(f); P.b = rd1<int32_t>(f);
        const int na2 = rd1<int32_t>(f); P.va.resize(na2); rd(f, P.va.data(), na2);
        const int nb2 = rd1<int32_t>(f); P.vb.resize(nb2); rd(f, P.vb.data(), nb2);
        P.c.resize((size_t)na2 * nb2);
        for (auto& cell : P.c) {
            cell.resize(np);
            for (int i = 0; i < np; ++i) { std::vector<float> full(3 * (size_t)nc[i]); rd(f, full.data(), full.size()); cell[i] = sparsify(full); }
        }
        m_bakePairs.push_back(std::move(P));
    }
    if (!f) { m_bake.clear(); m_bakeRest.clear(); m_bakePairs.clear(); return false; }
    return true;
}

// Interpolation weights of x among baked sample values (relative to the
// baseline b, where the offset is 0): up to two (sample index, weight).
static int bakeWeights(const std::vector<float>& vals, float b, float x, int idx[2], float w[2]) {
    const float r = x - b;
    if (std::fabs(r) < 1e-5f) return 0;
    int lo = -1, hi = -1;
    for (int k = 0; k < (int)vals.size(); ++k) {
        const float v = vals[k] - b;
        if (v * r <= 0.f) continue;
        if (std::fabs(v) <= std::fabs(r)) { if (lo < 0 || std::fabs(v) > std::fabs(vals[lo] - b)) lo = k; }
        else { if (hi < 0 || std::fabs(v) < std::fabs(vals[hi] - b)) hi = k; }
    }
    int n = 0;
    if (hi < 0) { if (lo >= 0) { idx[n] = lo; w[n++] = 1.f; } return n; }
    const float v0 = lo < 0 ? 0.f : vals[lo] - b, v1 = vals[hi] - b;
    const float t = (r - v0) / (v1 - v0);
    if (lo >= 0) { idx[n] = lo; w[n++] = 1.f - t; }
    idx[n] = hi; w[n++] = t;
    return n;
}

void MouthBody::applyBaked(const Pose& p) {
    if (m_bake.empty()) return;
    using bclk = std::chrono::steady_clock;
    const auto tb0 = bclk::now();
    m_jawAngle = std::clamp(p[JAW], 0.f, 1.f) * 0.62f * 22.f * kPi / 180.f;
    m_cj = std::cos(m_jawAngle); m_sj = std::sin(m_jawAngle);
    for (size_t i = 0; i < m_parts.size(); ++i) m_parts[i].ctl = m_bakeRest[i];
    for (const BakeArt& B : m_bake) {
        // Offsets are relative to the baseline pose: at x == base the offset is 0.
        const float b = m_bakeBase[B.art];
        const float x = p[B.art] - b;
        if (std::fabs(x) < 1e-5f) continue;
        // Find the bracketing samples on x's side of the baseline and
        // interpolate; clamp beyond the last one.
        int lo = -1, hi = -1;
        for (int k = 0; k < (int)B.vals.size(); ++k) {
            const float v = B.vals[k] - b;
            if (v * x <= 0.f) continue;                                // other side of the baseline
            if (std::fabs(v) <= std::fabs(x)) { if (lo < 0 || std::fabs(v) > std::fabs(B.vals[lo] - b)) lo = k; }
            else { if (hi < 0 || std::fabs(v) < std::fabs(B.vals[hi] - b)) hi = k; }
        }
        if (lo < 0 && hi < 0) continue;
        float wl = 0.f, wh = 0.f;
        if (hi < 0) wl = 1.f;                                           // past the last sample: hold it
        else {
            const float v0 = lo < 0 ? 0.f : B.vals[lo] - b, v1 = B.vals[hi] - b;
            const float t = (x - v0) / (v1 - v0);
            wl = lo < 0 ? 0.f : 1.f - t; wh = t;
        }
        for (size_t i = 0; i < m_parts.size(); ++i) {
            if (hideCoarseTeeth && (m_parts[i].material == 1 || m_parts[i].material == 5)) continue;
            if (lo >= 0 && wl != 0.f) addSparse(m_parts[i].ctl, B.d[lo][i], wl);
            if (hi >= 0 && wh != 0.f) addSparse(m_parts[i].ctl, B.d[hi][i], wh);
        }
    }
    // Jaw correctives, bilinear.
    for (const BakePair& P : m_bakePairs) {
        int ia[2], ib[2]; float wa[2], wb[2];
        const int na = bakeWeights(P.va, m_bakeBase[P.a], p[P.a], ia, wa);
        const int nb = bakeWeights(P.vb, m_bakeBase[P.b], p[P.b], ib, wb);
        for (int u = 0; u < na; ++u) for (int v = 0; v < nb; ++v) {
            const float wt = wa[u] * wb[v];
            if (wt == 0.f) continue;
            const auto& cell = P.c[(size_t)ia[u] * P.vb.size() + ib[v]];
            for (size_t i = 0; i < m_parts.size(); ++i) {
                if (hideCoarseTeeth && (m_parts[i].material == 1 || m_parts[i].material == 5)) continue;
                addSparse(m_parts[i].ctl, cell[i], wt);
            }
        }
    }
    if (useCorrections && !m_psdPoses.empty()) applyCorrections(p);
    const auto tb1 = bclk::now();
    if (resolveBakedContacts) { resolveTongueLips(); resolveBaked(); }
    const auto tb2 = bclk::now();
    for (BodyPart& bp : m_parts) if (!(hideCoarseTeeth && (bp.material == 1 || bp.material == 5))) finishSurface(bp);
    if (resolveBakedContacts) fineTongueLips();
    const auto tb3 = bclk::now();
    lastBlendMs = std::chrono::duration<float, std::milli>(tb1 - tb0).count();
    lastResolveMs = std::chrono::duration<float, std::milli>(tb2 - tb1).count();
    lastFinishMs = std::chrono::duration<float, std::milli>(tb3 - tb2).count();
}

// How close each control vertex of the tongue and lips may come to each bone
// field: the contact skin, or its distance in the baseline shape where the
// tissue is attached (lips rest on the gums; never push those off).
void MouthBody::buildBakeLimits() {
    m_bakeLim.assign(m_parts.size(), {});
    for (size_t i = 0; i < m_parts.size(); ++i) {
        const BodyPart& bp = m_parts[i];
        if (bp.material != 2 && bp.material != 0) continue;
        const size_t n = m_bakeRest[i].size() / 3;
        m_bakeLim[i].resize(n * 4);
        for (size_t v = 0; v < n; ++v) {
            const float* q = &m_bakeRest[i][3 * v];
            m_bakeLim[i][4 * v + 0] = std::min(sdf(m_grid.hardS, q, nullptr), kMargin);
            m_bakeLim[i][4 * v + 1] = std::min(sdf(m_grid.hardJ, q, nullptr), kMargin);
            m_bakeLim[i][4 * v + 2] = std::min(sdf(m_grid.linS, q, nullptr), kMargin);
            m_bakeLim[i][4 * v + 3] = std::min(sdf(m_grid.linJ, q, nullptr), kMargin);
        }
    }
}

// The blend is a sum of shapes, and a sum can enter a bone the simulation never
// entered. Project what went in back out, as the solver's contacts do.
void MouthBody::buildSoftContact() {
    for (size_t i = 0; i < m_parts.size(); ++i) {
        if (m_parts[i].material == 2) m_iTongue = (int)i;
        if (m_parts[i].material == 0) m_iLips = (int)i;
    }
    if (m_iTongue < 0 || m_iLips < 0) return;
    BodyPart& T = m_parts[(size_t)m_iTongue];
    m_tongueFine.assign((size_t)T.nc, 0);
    for (int r = 0; r < T.nf; ++r)              // the surface vertex a control vertex weighs most on
        for (int k = T.rowp[r]; k < T.rowp[r + 1]; ++k) {
            const int c = T.col[k];
            if (T.val[k] > T.val[(size_t)0] * 0.f) {
                float best = 1e9f; (void)best;
                const float* a = &T.Pc[3 * (size_t)c]; const float* cur = &T.restF[3 * (size_t)m_tongueFine[(size_t)c]]; const float* nw = &T.restF[3 * (size_t)r];
                const float d0 = (a[0] - cur[0]) * (a[0] - cur[0]) + (a[1] - cur[1]) * (a[1] - cur[1]) + (a[2] - cur[2]) * (a[2] - cur[2]);
                const float d1 = (a[0] - nw[0]) * (a[0] - nw[0]) + (a[1] - nw[1]) * (a[1] - nw[1]) + (a[2] - nw[2]) * (a[2] - nw[2]);
                if (d1 < d0) m_tongueFine[(size_t)c] = r;
            }
        }
    BodyPart& L = m_parts[(size_t)m_iLips];
    const Pose none{}; (void)none;
    smoothDisplacement(L);                      // builds the neighbour lists on first use
    m_softPush.assign(L.ctl.size(), 0.f);
}

void MouthBody::resolveTongueLips() {
    if (m_iTongue < 0 && m_iLips < 0) buildSoftContact();
    if (m_iTongue < 0 || m_iLips < 0 || m_tongueFine.empty()) return;
    BodyPart& T = m_parts[(size_t)m_iTongue]; BodyPart& L = m_parts[(size_t)m_iLips];
    if (T.nrm.empty() || L.nbrp.empty()) return;
    constexpr float kCell = 0.4f, kX0 = -4.8f, kY0 = -4.8f, kZ0 = -3.2f, kSkin = 0.03f;
    constexpr int nx = 24, ny = 24, nz = 16;
    auto cell = [&](const float* p, int* c) { c[0] = (int)((p[0] - kX0) / kCell); c[1] = (int)((p[1] - kY0) / kCell); c[2] = (int)((p[2] - kZ0) / kCell); return c[0] >= 0 && c[1] >= 0 && c[2] >= 0 && c[0] < nx && c[1] < ny && c[2] < nz; };
    m_softHead.assign((size_t)nx * ny * nz, -1); m_softNext.assign((size_t)T.nc, -1);
    bool any = false; int c[3];
    for (int i = 0; i < T.nc; ++i) {
        const float* p = &T.ctl[3 * (size_t)i];
        if (p[2] < kZ0 || !cell(p, c)) continue;
        const int h = (c[0] * ny + c[1]) * nz + c[2]; m_softNext[(size_t)i] = m_softHead[(size_t)h]; m_softHead[(size_t)h] = i; any = true;
    }
    if (!any) return;
    std::fill(m_softPush.begin(), m_softPush.end(), 0.f);
    bool pushed = false;
    for (int v = 0; v < L.nc; ++v) {
        const float* p = &L.ctl[3 * (size_t)v];
        if (L.idx[8 * (size_t)v] < 0 || !cell(p, c)) continue;   // on bone: stays
        int best = -1; float bd = 0.36f;
        for (int x = std::max(c[0] - 1, 0); x <= std::min(c[0] + 1, nx - 1); ++x) for (int y = std::max(c[1] - 1, 0); y <= std::min(c[1] + 1, ny - 1); ++y) for (int z = std::max(c[2] - 1, 0); z <= std::min(c[2] + 1, nz - 1); ++z)
            for (int i = m_softHead[(size_t)(x * ny + y) * nz + z]; i >= 0; i = m_softNext[(size_t)i]) {
                const float* t = &T.ctl[3 * (size_t)i];
                const float d = (p[0] - t[0]) * (p[0] - t[0]) + (p[1] - t[1]) * (p[1] - t[1]) + (p[2] - t[2]) * (p[2] - t[2]);
                if (d < bd) { bd = d; best = i; }
            }
        if (best < 0) continue;
        const float* t = &T.ctl[3 * (size_t)best]; const float* n = &T.nrm[3 * (size_t)m_tongueFine[(size_t)best]];
        const float s = (p[0] - t[0]) * n[0] + (p[1] - t[1]) * n[1] + (p[2] - t[2]) * n[2];
        if (s >= kSkin) continue;
        const float d = kSkin - s; float* q = &m_softPush[3 * (size_t)v];
        q[0] += d * n[0]; q[1] += d * n[1]; q[2] += d * n[2]; pushed = true;
    }
    if (!pushed) return;
    // Tissue carries a push to its neighbours: no dents.
    for (int it = 0; it < 2; ++it) {
        L.dB.resize(m_softPush.size());
        for (int i = 0; i < L.nc; ++i) {
            const int b0 = L.nbrp[(size_t)i], b1 = L.nbrp[(size_t)i + 1]; const float* d = &m_softPush[3 * (size_t)i]; float* o = &L.dB[3 * (size_t)i];
            float m[3] = {0, 0, 0};
            for (int k = b0; k < b1; ++k) { const float* e = &m_softPush[3 * (size_t)L.nbr[(size_t)k]]; m[0] += e[0]; m[1] += e[1]; m[2] += e[2]; }
            const float inv = b1 > b0 ? 1.f / (float)(b1 - b0) : 0.f;
            for (int a = 0; a < 3; ++a) { const float blur = 0.6f * d[a] + 0.4f * m[a] * inv; o[a] = std::fabs(d[a]) > std::fabs(blur) ? d[a] : blur; }   // never less than the push itself
        }
        m_softPush.swap(L.dB);
    }
    for (int i = 0; i < L.nc; ++i) if (L.idx[8 * (size_t)i] >= 0) for (int a = 0; a < 3; ++a) L.ctl[3 * (size_t)i + a] += m_softPush[3 * (size_t)i + a];
}

void MouthBody::fineTongueLips() {
    if (m_iTongue < 0 || m_iLips < 0) return;
    const BodyPart& T = m_parts[(size_t)m_iTongue]; BodyPart& L = m_parts[(size_t)m_iLips];
    // Only where the tongue reaches the lips at all.
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    constexpr float kFrontZ = -2.5f;
    for (int i = 0; i < T.nf; ++i) {
        const float* p = &T.pos[3 * (size_t)i];
        if (p[2] < kFrontZ) continue;
        for (int a = 0; a < 3; ++a) { lo[a] = std::min(lo[a], p[a]); hi[a] = std::max(hi[a], p[a]); }
    }
    if (lo[0] > hi[0]) return;
    constexpr float kCell = 0.12f, kSkin = 0.012f;
    const int nx = std::min(96, (int)((hi[0] - lo[0]) / kCell) + 3), ny = std::min(96, (int)((hi[1] - lo[1]) / kCell) + 3), nz = std::min(64, (int)((hi[2] - lo[2]) / kCell) + 3);
    auto at = [&](const float* p, int* c) {
        c[0] = (int)((p[0] - lo[0]) / kCell) + 1; c[1] = (int)((p[1] - lo[1]) / kCell) + 1; c[2] = (int)((p[2] - lo[2]) / kCell) + 1;
        return c[0] >= 1 && c[1] >= 1 && c[2] >= 1 && c[0] < nx - 1 && c[1] < ny - 1 && c[2] < nz - 1;
    };
    m_softHead.assign((size_t)nx * ny * nz, -1); m_softNext.assign((size_t)T.nf, -1);
    int c[3];
    for (int i = 0; i < T.nf; ++i) {
        const float* p = &T.pos[3 * (size_t)i];
        if (p[2] < kFrontZ || !at(p, c)) continue;
        const size_t h = ((size_t)c[0] * ny + c[1]) * nz + c[2]; m_softNext[(size_t)i] = m_softHead[h]; m_softHead[h] = i;
    }
    for (int v = 0; v < L.nf; ++v) {
        float* p = &L.pos[3 * (size_t)v];
        if (!at(p, c)) continue;
        int best = -1; float bd = 4 * kCell * kCell;
        for (int x = c[0] - 1; x <= c[0] + 1; ++x) for (int y = c[1] - 1; y <= c[1] + 1; ++y) for (int z = c[2] - 1; z <= c[2] + 1; ++z)
            for (int i = m_softHead[((size_t)x * ny + y) * nz + z]; i >= 0; i = m_softNext[(size_t)i]) {
                const float* t = &T.pos[3 * (size_t)i];
                const float d = (p[0] - t[0]) * (p[0] - t[0]) + (p[1] - t[1]) * (p[1] - t[1]) + (p[2] - t[2]) * (p[2] - t[2]);
                if (d < bd) { bd = d; best = i; }
            }
        if (best < 0) continue;
        const float* t = &T.pos[3 * (size_t)best]; const float* n = &T.nrm[3 * (size_t)best];
        const float s = (p[0] - t[0]) * n[0] + (p[1] - t[1]) * n[1] + (p[2] - t[2]) * n[2];
        if (s < kSkin) for (int a = 0; a < 3; ++a) p[a] += (kSkin - s) * n[a];
    }
}

void MouthBody::scanBones() {
    lastBakedDeep = 0; lastBakedDepth = 0.f;
    if (m_bakeLim.empty()) buildBakeLimits();
    const float hy = m_hinge[1], hz = m_hinge[2];
    for (size_t i = 0; i < m_parts.size(); ++i) {
        if (m_bakeLim[i].empty()) continue;
        const BodyPart& bp = m_parts[i];
        const int nf = bp.material == 2 ? 4 : 2;
        for (size_t v = 0, n = bp.ctl.size() / 3; v < n; ++v) {
            const float* x = &bp.ctl[3 * v];
            float worst = 0.f;
            for (int fld = 0; fld < nf; ++fld) {
                const bool jaw = fld == 1 || fld == 3;
                const std::vector<float>& G = fld == 0 ? m_grid.hardS : fld == 1 ? m_grid.hardJ : fld == 2 ? m_grid.linS : m_grid.linJ;
                float q[3] = {x[0], x[1], x[2]};
                if (jaw) { const float y = x[1] - hy, z = x[2] - hz; q[1] = hy + y * m_cj + z * m_sj; q[2] = hz - y * m_sj + z * m_cj; }
                worst = std::max(worst, m_bakeLim[i][4 * v + fld] - sdf(G, q, nullptr));
            }
            if (worst > 0.05f) { ++lastBakedDeep; lastBakedDepth = std::max(lastBakedDepth, worst); }
        }
    }
}

void MouthBody::resolveBaked() {
    if (m_bakeLim.empty()) buildBakeLimits();
    long pushes = 0; lastBakedDeep = 0; lastBakedDepth = 0.f;
    // Fields can disagree (out of the teeth, into the gums): a few rounds settle it.
    for (int round = 0; round < 4; ++round) {
    const long before = pushes;
    const float hy = m_hinge[1], hz = m_hinge[2];
    for (size_t i = 0; i < m_parts.size(); ++i) {
        if (m_bakeLim[i].empty()) continue;
        BodyPart& bp = m_parts[i];
        const int nf = bp.material == 2 ? 4 : 2;      // the tongue also keeps inside the lining (floor, palate)
        const size_t n = bp.ctl.size() / 3;
        for (size_t v = 0; v < n; ++v) {
            float* x = &bp.ctl[3 * v];
            for (int fld = 0; fld < nf; ++fld) {
                const bool jaw = fld == 1 || fld == 3;
                const std::vector<float>& G = fld == 0 ? m_grid.hardS : fld == 1 ? m_grid.hardJ : fld == 2 ? m_grid.linS : m_grid.linJ;
                const float lim = m_bakeLim[i][4 * v + fld];
                float q[3] = {x[0], x[1], x[2]};
                if (jaw) { const float y = x[1] - hy, z = x[2] - hz; q[1] = hy + y * m_cj + z * m_sj; q[2] = hz - y * m_sj + z * m_cj; }
                if (sdf(G, q, nullptr) >= lim) continue;
                float g[3];
                const float phi = sdf(G, q, g);
                const float gl = std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
                if (gl < 1e-5f) continue;
                if (lim - phi > 0.05f) ++lastBakedDeep;
                lastBakedDepth = std::max(lastBakedDepth, lim - phi);
                const float d = (lim - phi) / gl;
                float wg[3] = {g[0], g[1], g[2]};
                if (jaw) { wg[1] = g[1] * m_cj - g[2] * m_sj; wg[2] = g[1] * m_sj + g[2] * m_cj; }
                x[0] += d * wg[0] / gl; x[1] += d * wg[1] / gl; x[2] += d * wg[2] / gl;
                ++pushes;
            }
        }
    }
    if (pushes == before) break;
    }
    lastBakedPushes = pushes;
}

} // namespace hotstuff_ui
