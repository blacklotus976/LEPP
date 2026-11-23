// AmpCircuit.h -- one small circuit solver for the guitar pedals that are circuits (germanium fuzz and booster, Big Muff, ...): the nodal DK method (Yeh, Abel & Smith 2010;
// Holters & Zoelzer 2011, whose wah is in AmpPedals2.h), written once.
//
//   * The netlist is resistors, capacitors (each a trapezoidal companion: conductance G = 2C/T and a history current h that is the whole state), Ebers-Moll transistors and diodes.
//     Nodes are numbered 1..N for the unknowns; 0 is ground; kIn is the audio input source (volts), kVcc the supply (any sign: a positive-ground pedal has Vcc = -9).
//   * The nonlinear devices enter only through their PORTS: a transistor junction (base-emitter; base-collector too unless forwardOnly), a diode, an anti-parallel diode pair
//     (one port, I = 2 Is sinh(v/nVt)). Everything linear is eliminated once, at start-up and whenever a knob moves, into small matrices: with the port voltages v and
//     currents i(v),
//         v = p - K i,     p = Pu u + Pc + Ph h,        (K is ports x ports)
//     so each sample solves a system the size of the NUMBER OF PORTS (4 for a two-transistor fuzz, 6 for the Big Muff), not of the circuit.
//   * That system is solved by Newton's method from the linear extrapolation of the previous samples' port voltages, with SPICE's junction limiting (pnjlim: a forward step of
//     the exponential is taken in its logarithm, so it can never overshoot), stopping as soon as a step moves every port by less than `tol` volts, and at most `iters` steps: a
//     bounded cost (2 to 3 steps on average). The audit compares it with the same solve run to convergence.
//   * The DC operating point is found once at start-up by the full nodal Newton method with the supply ramped up in steps (the only place this solver iterates freely), and
//     the capacitors start charged to it.
// A knob (a potentiometer) changes the matrices: build() rebuilds them (a 24x24 inverse and a few products: some 100 microseconds, only when the knob moves).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#include <immintrin.h>

namespace pedals {

// e^x to 2e-13 relative (x <= 80): range reduction by ln 2 (two-part constant), a degree-11 polynomial on [-0.35, 0.35], the power of two by its bits.
static inline double fexp(double x) {
    x = x < -700.0 ? -700.0 : (x > 80.0 ? 80.0 : x);
    const double kf = std::floor(x * 1.4426950408889634 + 0.5), r = (x - kf * 0.693145751953125) - kf * 1.42860682030941723212e-6;
    double p = 1.0 / 39916800.0; p = p * r + 1.0 / 3628800.0; p = p * r + 1.0 / 362880.0; p = p * r + 1.0 / 40320.0; p = p * r + 1.0 / 5040.0; p = p * r + 1.0 / 720.0; p = p * r + 1.0 / 120.0; p = p * r + 1.0 / 24.0; p = p * r + 1.0 / 6.0; p = p * r + 0.5; p = p * r + 1.0; p = p * r + 1.0;
    const long long e = (long long)((int)kf + 1023) << 52; double sc; std::memcpy(&sc, &e, 8); return p * sc;
}

// four at a time (AVX2/FMA): the same reduction, a degree-9 polynomial (7e-12 relative)
static inline __m256d fexp4(__m256d x) {
    x = _mm256_min_pd(_mm256_max_pd(x, _mm256_set1_pd(-700.0)), _mm256_set1_pd(80.0));
    const __m256d kf = _mm256_floor_pd(_mm256_fmadd_pd(x, _mm256_set1_pd(1.4426950408889634), _mm256_set1_pd(0.5)));
    __m256d r = _mm256_fnmadd_pd(kf, _mm256_set1_pd(0.693145751953125), x); r = _mm256_fnmadd_pd(kf, _mm256_set1_pd(1.42860682030941723212e-6), r);
    __m256d p = _mm256_set1_pd(1.0 / 362880.0);
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 40320.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 5040.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 720.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 120.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 24.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 6.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(0.5)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0)); p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0));
    const __m128i ki = _mm256_cvtpd_epi32(kf); const __m256i e = _mm256_slli_epi64(_mm256_cvtepi32_epi64(_mm_add_epi32(ki, _mm_set1_epi32(1023))), 52);
    return _mm256_mul_pd(p, _mm256_castsi256_pd(e));
}

struct NlDk {
    static constexpr int NU = 24, NS = 16, NP = 16;   // most unknown nodes, capacitors, ports
    static constexpr int GND = 0, kIn = -1, kVcc = -2;
    struct Res { int a, b; double g; };
    struct Cap { int a, b; double C; };
    struct Bjt { int b, c, e; double s, Is, bF, bR, Nf, Nr; bool fwd; };   // s = +1 NPN, -1 PNP
    struct Dio { int a, k; double Is, N; bool pair; };                     // anode, cathode; pair = anti-parallel pair
    std::vector<Res> res; std::vector<Cap> cap; std::vector<Bjt> bjt; std::vector<Dio> dio;
    int nU = 0, out = 1; double Vcc = 9.0, Vt = 25.5e-3, T = 1.0 / 48000.0;
    int nS = 0, nP = 0; int iters = 16; double tol = 3e-5, pred = 1.0;

    void clear() { res.clear(); cap.clear(); bjt.clear(); dio.clear(); }
    void resistor(int a, int b, double R) { res.push_back({ a, b, 1.0 / std::max(R, 1e-3) }); }
    void capacitor(int a, int b, double C) { cap.push_back({ a, b, C }); }
    // forwardOnly: the base-collector junction is left out (valid while it stays reverse-biased: the transistor never saturates); half the ports, a third of the cost
    void transistor(int b, int c, int e, bool pnp, double Is, double bF, double bR, double Nf, double Nr, bool forwardOnly = false) { bjt.push_back({ b, c, e, pnp ? -1.0 : 1.0, Is, bF, bR, Nf, Nr, forwardOnly }); }
    void diode(int a, int k, double Is, double N) { dio.push_back({ a, k, Is, N, false }); }
    void diodePair(int a, int k, double Is, double N) { dio.push_back({ a, k, Is, N, true }); }   // two diodes in anti-parallel between a and k

    // ---- ports: v = sgn (V[p] - V[n]); the current i(v) is injected into up to three nodes with coefficients c[]
    struct Port { int kind; double Is, N; int p, n; double sgn; int nd[3]; double c[3]; };
    Port port[NP]; double Isat[NP] = {}, invNVt[NP] = {}, vcrit[NP] = {}, nvtA[NP] = {}, pairMask[NP] = {}; int kind[NP] = {};
    // ---- the precomputed system
    double Pu[NP] = {}, Pc[NP] = {}, Ph[NP][NS] = {}, K[NP][NP] = {};
    double Xh[NS][NS] = {}, Xu[NS] = {}, Xc[NS] = {}, Xi[NS][NP] = {}, Oh[NS] = {}, Ou = 0, Oc = 0, Oi[NP] = {}, G[NS] = {};
    double PhT[NS][NP] = {}, XhT[NS][NS] = {}, XiT[NP][NS] = {};   // the same matrices transposed: the per-sample products run down columns, four lanes at a time
    double h[NS] = {}, vPrev[NP] = {}, vPrev2[NP] = {}, vOld[NP] = {};
    long long nIter = 0, nTick = 0, hist[65] = {};   // Newton steps used per sample: the histogram   // statistics: Newton steps taken, samples processed
    std::vector<double> dc; double dcResidual = 0;

    static void invert(int n, const double* a, double* r) {   // Gauss-Jordan with partial pivoting; a and r are n x n row-major
        double m[NU][2 * NU]; for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) { m[i][j] = a[i * n + j]; m[i][n + j] = i == j ? 1.0 : 0.0; }
        for (int c = 0; c < n; ++c) { int p = c; for (int q = c + 1; q < n; ++q) if (std::fabs(m[q][c]) > std::fabs(m[p][c])) p = q;
            if (p != c) for (int j = 0; j < 2 * n; ++j) std::swap(m[p][j], m[c][j]);
            const double d = 1.0 / m[c][c]; for (int j = 0; j < 2 * n; ++j) m[c][j] *= d;
            for (int q = 0; q < n; ++q) if (q != c) { const double f = m[q][c]; if (f != 0.0) for (int j = 0; j < 2 * n; ++j) m[q][j] -= f * m[c][j]; } }
        for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) r[i * n + j] = m[i][n + j];
    }
    struct Row { double phi[NU]; double u, c; };
    static void addNode(Row& r, int nd, double k, double Vcc) { if (nd > 0) r.phi[nd - 1] += k; else if (nd == kIn) r.u += k; else if (nd == kVcc) r.c += k * Vcc; }

    void makePorts() {
        nP = 0;
        for (const Bjt& t : bjt) {
            Port q = {}; q.kind = 0; q.Is = t.Is; q.N = t.Nf; q.p = t.b; q.n = t.e; q.sgn = t.s; q.nd[0] = t.b; q.nd[1] = t.c; q.nd[2] = t.e;   // base-emitter
            q.c[0] = t.s / t.bF; q.c[1] = t.s; q.c[2] = -(q.c[0] + q.c[1]); port[nP++] = q;
            if (!t.fwd) { Port r = {}; r.kind = 0; r.Is = t.Is; r.N = t.Nr; r.p = t.b; r.n = t.c; r.sgn = t.s; r.nd[0] = t.b; r.nd[1] = t.c; r.nd[2] = t.e;   // base-collector
                r.c[0] = t.s / t.bR; r.c[1] = -t.s * (1.0 + 1.0 / t.bR); r.c[2] = -(r.c[0] + r.c[1]); port[nP++] = r; }
        }
        for (const Dio& d : dio) { Port q = {}; q.kind = d.pair ? 1 : 0; q.Is = d.Is; q.N = d.N; q.p = d.a; q.n = d.k; q.sgn = 1.0; q.nd[0] = d.a; q.nd[1] = d.k; q.nd[2] = GND - 100; q.c[0] = 1.0; q.c[1] = -1.0; q.c[2] = 0.0; port[nP++] = q; }
        for (int j = 0; j < NP; ++j) { Isat[j] = 0.0; invNVt[j] = 1.0; vcrit[j] = 1e9; kind[j] = 0; pairMask[j] = 0.0; nvtA[j] = 1.0; }
        for (int j = 0; j < nP; ++j) { kind[j] = port[j].kind; nvtA[j] = port[j].N * Vt; pairMask[j] = port[j].kind == 1 ? -1.0 : 0.0; /* all bits set */ Isat[j] = port[j].Is; invNVt[j] = 1.0 / (port[j].N * Vt); const double nvt = port[j].N * Vt; vcrit[j] = nvt * std::log(nvt / (1.41421356 * port[j].Is)); }
    }
    inline void evalPorts(const double* v, double* i, double* di) const {   // currents and slopes of every port (arrays padded to NP: the padding has Is = 0)
        for (int j = 0; j < nP; j += 4) {
            const __m256d vv = _mm256_loadu_pd(v + j), inv = _mm256_loadu_pd(invNVt + j), is = _mm256_loadu_pd(Isat + j), mk = _mm256_loadu_pd(pairMask + j);
            const __m256d x = _mm256_mul_pd(vv, inv), ax = _mm256_andnot_pd(_mm256_set1_pd(-0.0), x);
            const __m256d arg = _mm256_min_pd(_mm256_blendv_pd(x, ax, mk), _mm256_set1_pd(60.0)), a = fexp4(arg), ia = _mm256_div_pd(_mm256_set1_pd(1.0), a), one = _mm256_set1_pd(1.0);
            const __m256d i0 = _mm256_mul_pd(is, _mm256_sub_pd(a, one)), d0 = _mm256_mul_pd(_mm256_mul_pd(is, inv), a);
            const __m256d neg = _mm256_cmp_pd(x, _mm256_setzero_pd(), _CMP_LT_OQ), sh = _mm256_blendv_pd(_mm256_sub_pd(a, ia), _mm256_sub_pd(ia, a), neg);
            const __m256d i1 = _mm256_mul_pd(is, sh), d1 = _mm256_mul_pd(_mm256_mul_pd(is, inv), _mm256_add_pd(a, ia));
            _mm256_storeu_pd(i + j, _mm256_blendv_pd(i0, i1, mk)); _mm256_storeu_pd(di + j, _mm256_blendv_pd(d0, d1, mk));
        }
    }
    void build(double Ts) {
        T = Ts; nS = (int)cap.size(); makePorts();
        const int N = nU; double Y[NU * NU] = {}; double BuIn[NU] = {}, BvCC[NU] = {}; double Bh[NU][NS] = {};
        auto stamp = [&](int a, int b, double g) {
            if (a > 0) { Y[(a - 1) * N + (a - 1)] += g; if (b == kIn) BuIn[a - 1] += g; else if (b == kVcc) BvCC[a - 1] += g; else if (b > 0) Y[(a - 1) * N + (b - 1)] -= g; }
            if (b > 0) { Y[(b - 1) * N + (b - 1)] += g; if (a == kIn) BuIn[b - 1] += g; else if (a == kVcc) BvCC[b - 1] += g; else if (a > 0) Y[(b - 1) * N + (a - 1)] -= g; } };
        for (const Res& r : res) stamp(r.a, r.b, r.g);
        for (int k = 0; k < nS; ++k) { G[k] = 2.0 * cap[(size_t)k].C / T; stamp(cap[(size_t)k].a, cap[(size_t)k].b, G[k]); if (cap[(size_t)k].a > 0) Bh[cap[(size_t)k].a - 1][k] = -1.0; if (cap[(size_t)k].b > 0) Bh[cap[(size_t)k].b - 1][k] = +1.0; }
        double Yi[NU * NU]; invert(N, Y, Yi);
        double Tn[NU][NP] = {}; Row Mv[NP] = {};
        for (int j = 0; j < nP; ++j) { const Port& q = port[j]; for (int a = 0; a < 3; ++a) if (q.nd[a] > 0) Tn[q.nd[a] - 1][j] += q.c[a]; addNode(Mv[j], q.p, q.sgn, Vcc); addNode(Mv[j], q.n, -q.sgn, Vcc); }
        double MY[NP][NU] = {}; for (int j = 0; j < nP; ++j) for (int c = 0; c < N; ++c) { double sum = 0; for (int k = 0; k < N; ++k) sum += Mv[j].phi[k] * Yi[k * N + c]; MY[j][c] = sum; }
        for (int j = 0; j < nP; ++j) { double pu = Mv[j].u, pc = Mv[j].c; for (int k = 0; k < N; ++k) { pu += MY[j][k] * BuIn[k]; pc += MY[j][k] * BvCC[k] * Vcc; }
            Pu[j] = pu; Pc[j] = pc; for (int e = 0; e < nS; ++e) { double s2 = 0; for (int k = 0; k < N; ++k) s2 += MY[j][k] * Bh[k][e]; Ph[j][e] = s2; }
            for (int c = 0; c < nP; ++c) { double s2 = 0; for (int k = 0; k < N; ++k) s2 += MY[j][k] * Tn[k][c]; K[j][c] = s2; } }
        // capacitor voltages and the output as functions of (h, u, i): phi = Yi (rhs - Tn i), so the port currents enter with a minus
        auto readout = [&](const Row& r, double* xh, double& xu, double& xc, double* xi) {
            double row[NU] = {}; for (int c = 0; c < N; ++c) { double sum = 0; for (int k = 0; k < N; ++k) sum += r.phi[k] * Yi[k * N + c]; row[c] = sum; }
            xu = r.u; xc = r.c; for (int k = 0; k < N; ++k) { xu += row[k] * BuIn[k]; xc += row[k] * BvCC[k] * Vcc; }
            for (int e = 0; e < nS; ++e) { double s2 = 0; for (int k = 0; k < N; ++k) s2 += row[k] * Bh[k][e]; xh[e] = s2; }
            for (int c = 0; c < nP; ++c) { double s2 = 0; for (int k = 0; k < N; ++k) s2 += row[k] * Tn[k][c]; xi[c] = -s2; } };
        for (int k = 0; k < nS; ++k) { Row r = {}; addNode(r, cap[(size_t)k].a, 1.0, Vcc); addNode(r, cap[(size_t)k].b, -1.0, Vcc); readout(r, Xh[k], Xu[k], Xc[k], Xi[k]); }
        { Row r = {}; addNode(r, out, 1.0, Vcc); readout(r, Oh, Ou, Oc, Oi); }
        for (int e = 0; e < NS; ++e) { for (int j = 0; j < NP; ++j) PhT[e][j] = Ph[j][e]; for (int k = 0; k < NS; ++k) XhT[e][k] = Xh[k][e]; }
        for (int j = 0; j < NP; ++j) for (int k = 0; k < NS; ++k) XiT[j][k] = Xi[k][j];
    }

    // ---- DC operating point: the full nodal system with the capacitors open. Newton's method to convergence, with the supply ramped up in 24 steps (source stepping) so that
    // the exponentials are never started far from their solution; start-up only.
    bool dcSolve() {
        const int N = nU; double Y[NU * NU] = {}, g0[NU] = {};   // g0: conductance from each node to kVcc (the rhs is g0 * Vcc)
        auto stamp = [&](int a, int b, double g) {
            if (a > 0) { Y[(a - 1) * N + (a - 1)] += g; if (b == kVcc) g0[a - 1] += g; else if (b > 0) Y[(a - 1) * N + (b - 1)] -= g; }
            if (b > 0) { Y[(b - 1) * N + (b - 1)] += g; if (a == kVcc) g0[b - 1] += g; else if (a > 0) Y[(b - 1) * N + (a - 1)] -= g; } };
        for (const Res& r : res) stamp(r.a, r.b, r.g);
        for (int k = 0; k < N; ++k) Y[k * N + k] += 1e-9;   // gmin: a node with no DC path stays defined
        double phi[NU] = {}; double vc = 0.0;
        auto nv = [&](int nd, const double* f) { return nd > 0 ? f[nd - 1] : (nd == kVcc ? vc : 0.0); };
        auto portV = [&](const Port& q, const double* f) { return q.sgn * (nv(q.p, f) - nv(q.n, f)); };
        auto portI = [&](const Port& q, double v) { const double x = v / (q.N * Vt);
            if (q.kind == 0) return q.Is * (std::exp(std::min(x, 80.0)) - 1.0);
            return q.Is * (std::exp(std::min(x, 80.0)) - std::exp(std::min(-x, 80.0))); };
        auto residual = [&](const double* f, double* F) {
            for (int a = 0; a < N; ++a) { double s = -g0[a] * vc; for (int b = 0; b < N; ++b) s += Y[a * N + b] * f[b]; F[a] = s; }
            for (int j = 0; j < nP; ++j) { const Port& q = port[j]; const double i = portI(q, portV(q, f)); for (int a = 0; a < 3; ++a) if (q.nd[a] > 0) F[q.nd[a] - 1] += q.c[a] * i; } };
        auto norm = [&](const double* F) { double m = 0; for (int a = 0; a < N; ++a) m = std::max(m, std::fabs(F[a])); return m; };
        double F[NU], nrm = 1.0; const int steps = 24;
        for (int st = 1; st <= steps; ++st) {
            vc = Vcc * (double)st / steps;
            for (int it = 0; it < 200; ++it) {
                residual(phi, F); nrm = norm(F); if (nrm < 1e-13) break;
                double J[NU * NU]; for (int b = 0; b < N; ++b) { double f2[NU]; std::memcpy(f2, phi, sizeof(double) * N); const double d = 1e-7; f2[b] += d; double F2[NU]; residual(f2, F2); for (int a = 0; a < N; ++a) J[a * N + b] = (F2[a] - F[a]) / d; }
                double Ji[NU * NU]; invert(N, J, Ji); double dphi[NU]; for (int a = 0; a < N; ++a) { double sm = 0; for (int b = 0; b < N; ++b) sm += Ji[a * N + b] * F[b]; dphi[a] = sm; }
                double mx = 0; for (int a = 0; a < N; ++a) mx = std::max(mx, std::fabs(dphi[a])); const double sc = mx > 0.3 ? 0.3 / mx : 1.0;
                double lam = sc; bool moved = false; for (int ls = 0; ls < 30; ++ls) { double f2[NU]; for (int a = 0; a < N; ++a) f2[a] = phi[a] - lam * dphi[a]; double F2[NU]; residual(f2, F2); if (norm(F2) < nrm) { std::memcpy(phi, f2, sizeof(double) * N); moved = true; break; } lam *= 0.5; }
                if (!moved) break;
            }
        }
        residual(phi, F); nrm = norm(F);
        // the states: a capacitor at DC carries no current: i = G v + h = 0
        for (int k = 0; k < nS; ++k) h[k] = -G[k] * (nv(cap[(size_t)k].a, phi) - nv(cap[(size_t)k].b, phi));
        for (int j = 0; j < nP; ++j) vPrev[j] = vPrev2[j] = portV(port[j], phi);
        dc.assign(phi, phi + N); dcResidual = nrm; return nrm < 1e-9;
    }

    // ---- one sample: u in volts, the output node's voltage in volts
    inline double tick(double u) {
        double p[NP], v[NP] = {}, i[NP] = {}, di[NP] = {};
        for (int j = 0; j < NP; ++j) p[j] = Pu[j] * u + Pc[j];
        for (int e = 0; e < NS; ++e) { const double he = h[e]; for (int j = 0; j < NP; ++j) p[j] += PhT[e][j] * he; }
        for (int j = 0; j < nP; ++j) v[j] = limit(j, vPrev[j] + pred * (vPrev[j] - vPrev2[j]), vPrev[j]);   // start: linear extrapolation (limited the same way)
        double last = 1.0; int used = 0; for (; used < iters && last >= tol; ++used) { ++nIter; last = newton(v, p, i, di); }
        ++hist[used > 64 ? 64 : used];
        ++nTick;
        if (last < 1e-4) { for (int j = 0; j < nP; ++j) i[j] += di[j] * (v[j] - vOld[j]); }   // converged: the current at the final voltage by the slope (the error is second order in a step under 1e-4 V)
        else evalPorts(v, i, di);
        double xv[NS]; for (int k = 0; k < NS; ++k) xv[k] = Xu[k] * u + Xc[k];
        for (int e = 0; e < NS; ++e) { const double he = h[e]; for (int k = 0; k < NS; ++k) xv[k] += XhT[e][k] * he; }
        for (int j = 0; j < nP; ++j) { const double ij = i[j]; for (int k = 0; k < NS; ++k) xv[k] += XiT[j][k] * ij; }
        double vo = Ou * u + Oc; for (int e = 0; e < NS; ++e) vo += Oh[e] * h[e]; for (int j = 0; j < nP; ++j) vo += Oi[j] * i[j];
        for (int k = 0; k < NS; ++k) { const double nh = -h[k] - 2.0 * G[k] * xv[k]; h[k] = std::fabs(nh) < 1e-30 ? 0.0 : nh; }
        for (int j = 0; j < nP; ++j) { vPrev2[j] = vPrev[j]; vPrev[j] = v[j]; }
        return vo;
    }
    // one Newton step on F(v) = v + K i(v) - p; returns the largest port-voltage change
    inline double newton(double* v, const double* p, double* i, double* di) {
        for (int j = 0; j < nP; ++j) vOld[j] = v[j];
        evalPorts(v, i, di);
        double A[NP][NP + 1]; for (int r = 0; r < nP; ++r) { double f = v[r] - p[r]; for (int c = 0; c < nP; ++c) { f += K[r][c] * i[c]; A[r][c] = K[r][c] * di[c] + (r == c ? 1.0 : 0.0); } A[r][nP] = -f; }
        double rd[NP];   // A = I + K D is diagonally dominant for these circuits (K D has a small norm against the junction conductances): no row exchange, the pivots are checked
        for (int c = 0; c < nP; ++c) { if (std::fabs(A[c][c]) < 1e-14) A[c][c] = 1e-14; const double d = 1.0 / A[c][c]; rd[c] = d; for (int r = c + 1; r < nP; ++r) { const double m = A[r][c] * d; for (int k = c + 1; k <= nP; ++k) A[r][k] -= m * A[c][k]; } }
        double dv[NP]; for (int r = nP - 1; r >= 0; --r) { double s = A[r][nP]; for (int c = r + 1; c < nP; ++c) s -= A[r][c] * dv[c]; dv[r] = s * rd[r]; }
        double mx = 0; for (int j = 0; j < nP; ++j) { const double vn = limit(j, v[j] + dv[j], v[j]); mx = std::max(mx, std::fabs(vn - v[j])); v[j] = vn; }
        return mx;
    }
    // SPICE's junction limiting (pnjlim): a forward step of the exponential is taken in its logarithm; a symmetric (pair) port is limited the same way on both sides
    static inline double pnj(double vn, double vo, double nvt, double vc) {
        if (vn > vc && std::fabs(vn - vo) > 2.0 * nvt) { if (vo > 0.0) { const double arg = 1.0 + (vn - vo) / nvt; vn = arg > 0.0 ? vo + nvt * std::log(arg) : vc; } else vn = nvt * std::log(vn / nvt); }
        return vn;
    }
    inline double limit(int j, double vn, double vo) const {
        const double vc = vcrit[j];
        if (kind[j] == 0) return vn > vc ? pnj(vn, vo, nvtA[j], vc) : vn;
        return vn > vc ? pnj(vn, vo, nvtA[j], vc) : (vn < -vc ? -pnj(-vn, -vo, nvtA[j], vc) : vn);
    }
};

} // namespace pedals
