// AmpTube.h -- a real triode gain stage as the amp's waveshaper, instead of tanh.
// The static transfer curve of a 12AX7 stage with its plate load, solved once at start-up from the Koren model:
//   Koren 2003, "Improved vacuum tube models for SPICE simulations":  E1 = (Ep / kp) ln(1 + exp(kp (1/mu + Eg / sqrt(kvb + Ep^2)))),  Ip = E1^Ex / kg   (12AX7: mu 100,
//   Ex 1.4, kg 1060, kp 600, kvb 300), a plate resistor Rp = 100 k from B+ = 250 V, the cathode bias (1.5 k, bypassed) and the grid current of the Dempwolf / Zoelzer
//   style (Ig = (ln(1 + exp(Cg Vgk)) / Cg)^1.3 / Rgk) through the 68 k grid stopper, which is what clamps a driven grid.
// For each input voltage the plate voltage is found by bisection on  Vp = B+ - Rp Ip(Vgk, Vp).  The curve is turned into a table of y(u), scaled so that its slope
// at rest is 1 (a stage gain of 1: the amp's own gain knobs come before it) and saturation sits near |u| = 1 like the tanh it replaces; its antiderivative F(u) is
// tabulated too, so the stage can be first-order antiderivative-antialiased (Parker, Zavalishin & Le Bivic 2016; Bilbao et al. 2017).
// What it does that tanh cannot: it is lopsided. The grid side clamps hard (grid current), the cutoff side rounds off slowly: even harmonics, "tube" compression and
// the sag of a stage that is driven into its own bias.
#pragma once
#include <cmath>
#include <vector>
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>

struct TriodeCurve {
    static constexpr int N = 8192; static constexpr double R = 12.0;   // table over u in [-R, R]
    std::vector<double> T, F, F2; double gain0 = 0, plateRest = 0, satHigh = 0, satLow = 0;   // gain0: the stage's real small-signal gain (about 62)
    // (2026-12-15) PRE TUBE: the preamp triode's type, Koren's published fits (2003): 0 12AX7 (every preset so far), 1 12AT7, 2 12AU7, 3 ECC88/6DJ8.
    // Each has its own gain (mu), knee and current: with the table normalised to a slope of 1, what changes is where and how each side clips.
    struct Koren { double mu, ex, kg, kp, kvb; };
    static const Koren& law(int t) { static const Koren K[4] = { { 100.0, 1.4, 1060.0, 600.0, 300.0 }, { 60.0, 1.35, 460.0, 300.0, 300.0 },
                                                                 { 21.5, 1.3, 1180.0, 84.0, 300.0 }, { 28.0, 1.3, 330.0, 320.0, 300.0 } };
                                     return K[t < 0 ? 0 : (t > 3 ? 3 : t)]; }
    int type = 0;   // (2026-12-15) PRE TUBE (0: the 12AX7 through the original static koren / plate / build below, bit for bit)
    static double koren(double vgk, double vp) {
        const double mu = 100.0, ex = 1.4, kg = 1060.0, kp = 600.0, kvb = 300.0;
        const double arg = kp * (1.0 / mu + vgk / std::sqrt(kvb + vp * vp));
        const double e1 = vp / kp * (arg > 30.0 ? arg : std::log1p(std::exp(arg)));
        return e1 > 0 ? std::pow(e1, ex) / kg : 0.0;
    }
    static double gridCurrent(double vgk) { const double cg = 13.0, rgk = 3000.0; const double a = cg * vgk, l = a > 30.0 ? a / cg : std::log1p(std::exp(a)) / cg; return std::pow(l, 1.3) / rgk; }
    static double plate(double vgk, double Bp, double Rp) {   // the plate voltage on the load line
        double lo = 0.5, hi = Bp; for (int i = 0; i < 64; ++i) { const double m = 0.5 * (lo + hi); (m - Bp + Rp * koren(vgk, m)) > 0 ? hi = m : lo = m; } return 0.5 * (lo + hi); }
    // the other tube types: the same law with law(type)'s constants (separate functions, so the 12AX7's compile exactly as before under /fp:fast)
    double korenT(double vgk, double vp) const {
        const Koren& L = law(type); const double mu = L.mu, ex = L.ex, kg = L.kg, kp = L.kp, kvb = L.kvb;
        const double arg = kp * (1.0 / mu + vgk / std::sqrt(kvb + vp * vp));
        const double e1 = vp / kp * (arg > 30.0 ? arg : std::log1p(std::exp(arg)));
        return e1 > 0 ? std::pow(e1, ex) / kg : 0.0;
    }
    double plateT(double vgk, double Bp, double Rp) const {
        double lo = 0.5, hi = Bp; for (int i = 0; i < 64; ++i) { const double m = 0.5 * (lo + hi); (m - Bp + Rp * korenT(vgk, m)) > 0 ? hi = m : lo = m; } return 0.5 * (lo + hi); }
    // The stage's operating point (TRIODE B+ / PLATE R / CATHODE R): 250 V, 100 k, 1.5 k is the stock 12AX7 stage every preset used so far.
    // Another point moves where the stage rests on its curve, so the two sides clip differently: the 2nd / 3rd / higher harmonic balance near
    // breakup changes, while the small-signal slope stays 1 (the table is normalised), so the amp's gain structure does not move.
    void build(double Bp = 250.0, double Rp = 100e3, double Rk = 1500.0) {
        const double Rs = 68e3;
        double vk = 1.5; for (int i = 0; i < 40; ++i) { const double vp = plate(-vk, Bp, Rp); vk = Rk * koren(-vk, vp); }   // the bias point: cathode volts from its own current
        auto vpOf = [&](double vin) {   // the grid sees vin - vk through the stopper: Vgk + Rs Ig(Vgk) = vin - vk
            double lo = -50.0, hi = 50.0; const double target = vin - vk; for (int i = 0; i < 60; ++i) { const double m = 0.5 * (lo + hi); (m + Rs * gridCurrent(m) - target) > 0 ? hi = m : lo = m; }
            return plate(0.5 * (lo + hi), Bp, Rp); };
        plateRest = vpOf(0.0); const double h = 1e-3; gain0 = -(vpOf(h) - vpOf(-h)) / (2 * h);
        const double kk = 3.6;   // input volts per unit of u: puts saturation near |u| = 1
        T.assign((size_t)N + 1, 0.0); F.assign((size_t)N + 1, 0.0);
        for (int i = 0; i <= N; ++i) { const double u = -R + 2.0 * R * i / N; T[(size_t)i] = (plateRest - vpOf(u * kk)) / (gain0 * kk); }
        double acc = 0; F[0] = 0; for (int i = 1; i <= N; ++i) { acc += 0.5 * (T[(size_t)i] + T[(size_t)i - 1]) * (2.0 * R / N); F[(size_t)i] = acc; }
        // the second antiderivative, exactly integrating the F that integral() returns (linear between the points): F2 over a cell is
        // F2[i] + F[i] h t + (F[i+1] - F[i]) h t^2 / 2 (t in [0, 1], h the cell width), so second-order ADAA sees one smooth consistent curve
        F2.assign((size_t)N + 1, 0.0); { const double hh = 2.0 * R / N; for (int i = 1; i <= N; ++i) F2[(size_t)i] = F2[(size_t)i - 1] + 0.5 * (F[(size_t)i] + F[(size_t)i - 1]) * hh; }
        satHigh = T[(size_t)N]; satLow = T[0];
    }
    // build() for PRE TUBE 12AT7 / 12AU7 / ECC88 (type set first)
    __declspec(noinline) void buildT(double Bp, double Rp, double Rk) {
        const double Rs = 68e3;
        double vk = 1.5; for (int i = 0; i < 40; ++i) { const double vp = plateT(-vk, Bp, Rp); vk = Rk * korenT(-vk, vp); }   // the bias point: cathode volts from its own current
        auto vpOf = [&](double vin) {   // the grid sees vin - vk through the stopper: Vgk + Rs Ig(Vgk) = vin - vk
            double lo = -50.0, hi = 50.0; const double target = vin - vk; for (int i = 0; i < 60; ++i) { const double m = 0.5 * (lo + hi); (m + Rs * gridCurrent(m) - target) > 0 ? hi = m : lo = m; }
            return plateT(0.5 * (lo + hi), Bp, Rp); };
        plateRest = vpOf(0.0); const double h = 1e-3; gain0 = -(vpOf(h) - vpOf(-h)) / (2 * h);
        const double kk = 3.6;   // input volts per unit of u: puts saturation near |u| = 1
        T.assign((size_t)N + 1, 0.0); F.assign((size_t)N + 1, 0.0);
        for (int i = 0; i <= N; ++i) { const double u = -R + 2.0 * R * i / N; T[(size_t)i] = (plateRest - vpOf(u * kk)) / (gain0 * kk); }
        double acc = 0; F[0] = 0; for (int i = 1; i <= N; ++i) { acc += 0.5 * (T[(size_t)i] + T[(size_t)i - 1]) * (2.0 * R / N); F[(size_t)i] = acc; }
        // the second antiderivative, exactly integrating the F that integral() returns (linear between the points): F2 over a cell is
        // F2[i] + F[i] h t + (F[i+1] - F[i]) h t^2 / 2 (t in [0, 1], h the cell width), so second-order ADAA sees one smooth consistent curve
        F2.assign((size_t)N + 1, 0.0); { const double hh = 2.0 * R / N; for (int i = 1; i <= N; ++i) F2[(size_t)i] = F2[(size_t)i - 1] + 0.5 * (F[(size_t)i] + F[(size_t)i - 1]) * hh; }
        satHigh = T[(size_t)N]; satLow = T[0];
    }
    inline double at(double u) const { const double p = (std::clamp(u, -R, R) + R) * (N / (2.0 * R)); const int i = std::min(N - 1, (int)p); const double f = p - i; return T[(size_t)i] * (1 - f) + T[(size_t)i + 1] * f; }
    inline double integral(double u) const {   // beyond the table the curve is flat: extend the antiderivative with that constant
        if (u > R) return F[(size_t)N] + T[(size_t)N] * (u - R); if (u < -R) return F[0] + T[0] * (u + R);
        const double p = (u + R) * (N / (2.0 * R)); const int i = std::min(N - 1, (int)p); const double f = p - i; return F[(size_t)i] * (1 - f) + F[(size_t)i + 1] * f; }
    inline double integral2(double u) const {   // beyond the table F is linear, so F2 is a parabola
        const double hh = 2.0 * R / N;
        if (u > R) { const double e = u - R; return F2[(size_t)N] + F[(size_t)N] * e + 0.5 * T[(size_t)N] * e * e; }
        if (u < -R) { const double e = u + R; return F2[0] + F[0] * e + 0.5 * T[0] * e * e; }
        const double p = (u + R) * (N / (2.0 * R)); const int i = std::min(N - 1, (int)p); const double t = p - i;
        return F2[(size_t)i] + hh * t * (F[(size_t)i] + 0.5 * t * (F[(size_t)i + 1] - F[(size_t)i])); }
    // the soft-clip stage's curve (tanh) in the same tables, for second-order ADAA (its second antiderivative has no cheap closed form)
    static const TriodeCurve& tanhCurve() { static const TriodeCurve c = [] { TriodeCurve t; t.T.assign((size_t)N + 1, 0.0); t.F.assign((size_t)N + 1, 0.0); t.F2.assign((size_t)N + 1, 0.0);
            const double hh = 2.0 * R / N;
            for (int i = 0; i <= N; ++i) t.T[(size_t)i] = std::tanh(-R + hh * i);
            for (int i = 1; i <= N; ++i) t.F[(size_t)i] = t.F[(size_t)i - 1] + 0.5 * (t.T[(size_t)i] + t.T[(size_t)i - 1]) * hh;
            for (int i = 1; i <= N; ++i) t.F2[(size_t)i] = t.F2[(size_t)i - 1] + 0.5 * (t.F[(size_t)i] + t.F[(size_t)i - 1]) * hh;
            t.satHigh = 1.0; t.satLow = -1.0; return t; }(); return c; }
    // a curve for another operating point, built once per point and kept (the stock point is the shared one, so old presets are bit-identical)
    static const TriodeCurve& forPoint(double Bp, double RpK, double RkK, int tube = 0) {
        if (Bp == 250.0 && RpK == 100.0 && RkK == 1.5 && tube == 0) return shared();
        static std::mutex mu; static std::map<std::tuple<double, double, double, int>, std::unique_ptr<TriodeCurve>> cache;
        std::lock_guard<std::mutex> lk(mu); auto& e = cache[std::make_tuple(Bp, RpK, RkK, tube)];
        if (!e) { e = std::make_unique<TriodeCurve>(); e->type = tube; if (tube == 0) e->build(Bp, RpK * 1e3, RkK * 1e3); else e->buildT(Bp, RpK * 1e3, RkK * 1e3); }
        return *e; }
    static const TriodeCurve& shared() { static const TriodeCurve c = [] { TriodeCurve t; t.build(); return t; }(); return t_ref(c); }
private:
    static const TriodeCurve& t_ref(const TriodeCurve& c) { return c; }
};

// one stage's antiderivative-antialiased evaluation
struct TubeAdaa {
    double x1 = 0, F1 = 0;
    int order = 1;                          // 1: first-order ADAA; 2: second-order (Bilbao, Esqueda, Parker & Valimaki 2017): far fewer aliases, so the
    double x2 = 0, G1 = 0, D1 = 0;          //    oversampling can be halved. Its states: the sample before last, F2 of the last, the last divided difference
    void resetAt(const TriodeCurve& c, double u) { x1 = x2 = u; F1 = c.integral(u); G1 = c.integral2(u); D1 = F1; }
    inline double operator()(const TriodeCurve& c, double u) {
        if (order == 2) return second(c, u);
        const double d = u - x1, Fu = c.integral(u);
        const double y = std::fabs(d) < 1e-5 ? c.at(0.5 * (u + x1)) : (Fu - F1) / d;
        x1 = u; F1 = Fu; return y;
    }
    // second order: y = 2 / (x0 - x2) * (D(x0, x1) - D(x1, x2)),  D(a, b) = (F2(a) - F2(b)) / (a - b)  (D(a, a) = F(a));
    // near-equal points fall back as in the paper (the mean of x0 and x2 against x1, then the curve itself)
    inline double second(const TriodeCurve& c, double u) {
        constexpr double eps = 1e-4;
        const double G0 = c.integral2(u), d01 = u - x1;
        const double D0 = std::fabs(d01) < eps ? c.integral(0.5 * (u + x1)) : (G0 - G1) / d01;
        const double d02 = u - x2; double y;
        if (std::fabs(d02) >= eps) y = 2.0 * (D0 - D1) / d02;
        else {
            const double xb = 0.5 * (u + x2), dl = xb - x1;
            y = std::fabs(dl) < eps ? c.at(0.5 * (xb + x1)) : 2.0 / dl * (c.integral(xb) + (G1 - c.integral2(xb)) / dl);
        }
        x2 = x1; x1 = u; G1 = G0; D1 = D0;   // (F1 is refreshed by resetAt when the order changes)
        return y;
    }
};

