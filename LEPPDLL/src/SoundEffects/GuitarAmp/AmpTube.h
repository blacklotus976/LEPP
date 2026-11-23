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

struct TriodeCurve {
    static constexpr int N = 8192; static constexpr double R = 12.0;   // table over u in [-R, R]
    std::vector<double> T, F; double gain0 = 0, plateRest = 0, satHigh = 0, satLow = 0;   // gain0: the stage's real small-signal gain (about 62)
    static double koren(double vgk, double vp) {
        const double mu = 100.0, ex = 1.4, kg = 1060.0, kp = 600.0, kvb = 300.0;
        const double arg = kp * (1.0 / mu + vgk / std::sqrt(kvb + vp * vp));
        const double e1 = vp / kp * (arg > 30.0 ? arg : std::log1p(std::exp(arg)));
        return e1 > 0 ? std::pow(e1, ex) / kg : 0.0;
    }
    static double gridCurrent(double vgk) { const double cg = 13.0, rgk = 3000.0; const double a = cg * vgk, l = a > 30.0 ? a / cg : std::log1p(std::exp(a)) / cg; return std::pow(l, 1.3) / rgk; }
    static double plate(double vgk, double Bp, double Rp) {   // the plate voltage on the load line
        double lo = 0.5, hi = Bp; for (int i = 0; i < 64; ++i) { const double m = 0.5 * (lo + hi); (m - Bp + Rp * koren(vgk, m)) > 0 ? hi = m : lo = m; } return 0.5 * (lo + hi); }
    void build() {
        const double Bp = 250.0, Rp = 100e3, Rk = 1500.0, Rs = 68e3;
        double vk = 1.5; for (int i = 0; i < 40; ++i) { const double vp = plate(-vk, Bp, Rp); vk = Rk * koren(-vk, vp); }   // the bias point: cathode volts from its own current
        auto vpOf = [&](double vin) {   // the grid sees vin - vk through the stopper: Vgk + Rs Ig(Vgk) = vin - vk
            double lo = -50.0, hi = 50.0; const double target = vin - vk; for (int i = 0; i < 60; ++i) { const double m = 0.5 * (lo + hi); (m + Rs * gridCurrent(m) - target) > 0 ? hi = m : lo = m; }
            return plate(0.5 * (lo + hi), Bp, Rp); };
        plateRest = vpOf(0.0); const double h = 1e-3; gain0 = -(vpOf(h) - vpOf(-h)) / (2 * h);
        const double kk = 3.6;   // input volts per unit of u: puts saturation near |u| = 1
        T.assign((size_t)N + 1, 0.0); F.assign((size_t)N + 1, 0.0);
        for (int i = 0; i <= N; ++i) { const double u = -R + 2.0 * R * i / N; T[(size_t)i] = (plateRest - vpOf(u * kk)) / (gain0 * kk); }
        double acc = 0; F[0] = 0; for (int i = 1; i <= N; ++i) { acc += 0.5 * (T[(size_t)i] + T[(size_t)i - 1]) * (2.0 * R / N); F[(size_t)i] = acc; }
        satHigh = T[(size_t)N]; satLow = T[0];
    }
    inline double at(double u) const { const double p = (std::clamp(u, -R, R) + R) * (N / (2.0 * R)); const int i = std::min(N - 1, (int)p); const double f = p - i; return T[(size_t)i] * (1 - f) + T[(size_t)i + 1] * f; }
    inline double integral(double u) const {   // beyond the table the curve is flat: extend the antiderivative with that constant
        if (u > R) return F[(size_t)N] + T[(size_t)N] * (u - R); if (u < -R) return F[0] + T[0] * (u + R);
        const double p = (u + R) * (N / (2.0 * R)); const int i = std::min(N - 1, (int)p); const double f = p - i; return F[(size_t)i] * (1 - f) + F[(size_t)i + 1] * f; }
    static const TriodeCurve& shared() { static const TriodeCurve c = [] { TriodeCurve t; t.build(); return t; }(); return t_ref(c); }
private:
    static const TriodeCurve& t_ref(const TriodeCurve& c) { return c; }
};

// one stage's antiderivative-antialiased evaluation
struct TubeAdaa {
    double x1 = 0, F1 = 0;
    void resetAt(const TriodeCurve& c, double u) { x1 = u; F1 = c.integral(u); }
    inline double operator()(const TriodeCurve& c, double u) {
        const double d = u - x1, Fu = c.integral(u);
        const double y = std::fabs(d) < 1e-5 ? c.at(0.5 * (u + x1)) : (Fu - F1) / d;
        x1 = u; F1 = Fu; return y;
    }
};
