// AmpStack.h -- the interacting passive tone stack of the Fender / Marshall / Vox family: bass, middle and treble are three pots in ONE network,
// so each knob changes what the other two do (the famous mid scoop of a Fender at noon, the way a Marshall's treble and bass fight).
// David T. Yeh and Julius O. Smith III, "Discretization of the '59 Fender Bassman Tone Stack", DAFx-06 (Montreal 2006): the network is solved
// symbolically into H(s) = (B1 s + B2 s^2 + B3 s^3) / (1 + A1 s + A2 s^2 + A3 s^3), each coefficient a polynomial in the three pot positions
// (l = bass, m = middle, t = treble, 0..1) and the seven parts R1..R4, C1..C3. The expressions below are that paper's; the parts are the published
// values of the real amps (as tabulated in the open-source CAPS tone stack plugin that follows the paper). The discrete filter is the bilinear
// transform s = c (1 - z^-1)/(1 + z^-1), c = 2 fs, computed here by polynomial arithmetic and run in double (transposed direct form II).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

struct FmvStack {
    struct Parts { double R1, R2, R3, R4, C1, C2, C3; const char* name; };
    // R1 = treble pot, R2 = bass pot, R3 = middle pot, R4 = the slope resistor; C1 treble cap, C2 bass cap, C3 middle cap
    static const Parts* parts(int& count) {
        static const Parts P[] = {
            { 250e3, 1e6,   25e3,  56e3,  250e-12, 20e-9,  20e-9,  "59 Fender Bassman 5F6-A" },
            { 250e3, 250e3, 10e3,  100e3, 120e-12, 100e-9, 47e-9,  "69 Fender Twin Reverb" },
            { 250e3, 1e6,   25e3,  47e3,  600e-12, 20e-9,  20e-9,  "Mesa Dual Rectifier" },
            { 1e6,   1e6,   10e3,  100e3, 50e-12,  22e-9,  22e-9,  "Vox AC-30 (approximate: its R3 is fixed)" },
            { 220e3, 1e6,   22e3,  33e3,  470e-12, 22e-9,  22e-9,  "Marshall JCM-800 2203" },
            { 250e3, 250e3, 4.8e3, 100e3, 250e-12, 100e-9, 47e-9,  "64 Fender Princeton" },
            { 250e3, 250e3, 6.8e3, 100e3, 250e-12, 100e-9, 47e-9,  "65 Fender Deluxe Reverb (AB763: no MIDDLE pot, a fixed 6.8k: the mid is always full)" },
            // (2026-12-15) three more of the same network (the CAPS plugin's table and the Mark's published layout): new STACK MODEL options, old ones unchanged
            { 500e3, 1e6,   25e3,  47e3,  150e-12, 22e-9,  22e-9,  "Hughes & Kettner Tube 20" },
            { 250e3, 1e6,   25e3,  33e3,  500e-12, 22e-9,  22e-9,  "Jet City Jet 50 (the Soldano family)" },
            { 250e3, 250e3, 10e3,  100e3, 750e-12, 100e-9, 47e-9,  "Mesa/Boogie Mark (approximate: Fender values, the Mark's big treble cap)" },
        };
        count = (int)(sizeof P / sizeof P[0]); return P;
    }
    // the intermediate sums of the paper (functions of the parts only)
    double b1t, b1m, b1l, b1d, b2t, b2m2, b2m, b2l, b2lm, b2d, b3lm, b3m2, b3m, b3t, b3tm, b3tl, a1d, a1m, a1l, a2m, a2lm, a2m2, a2l, a2d, a3lm, a3m2, a3m, a3l, a3d;
    double nb[4] = {}, da[4] = {}, z[3] = {};   // digital numerator, denominator (a0 = 1 after scaling), filter state
    double gainFix = 1.0;                      // fixed insertion-loss compensation of the chosen amp (see setModel)
    int model = 0;
    double scale[4] = { 1, 1, 1, 1 };   // the parts' fitted multipliers: C1 (treble cap), C2 (bass cap), C3 (middle cap), R4 (slope resistor)
    // (2026-12-15) STACK MORPH: the parts slide (on a log scale, so every value between is a real part) from this circuit to a second one
    // (STACK TO): a continuous path between two amps' voicings, like Blackstar's ISF between its US and UK stacks. 0: this circuit exactly.
    int model2 = 0; double morph = 0.0;
    void setParts(const Parts& p) {
        const double R1 = p.R1, R2 = p.R2, R3 = p.R3, R4 = p.R4, C1 = p.C1, C2 = p.C2, C3 = p.C3;
        b1t = C1 * R1;  b1m = C3 * R3;  b1l = C1 * R2 + C2 * R2;  b1d = C1 * R3 + C2 * R3;
        b2t = C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4;
        b2m2 = -(C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3);
        b2m = C1 * C3 * R1 * R3 + C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3;
        b2l = C1 * C2 * R1 * R2 + C1 * C2 * R2 * R4 + C1 * C3 * R2 * R4;
        b2lm = C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3;
        b2d = C1 * C2 * R1 * R3 + C1 * C2 * R3 * R4 + C1 * C3 * R3 * R4;
        b3lm = C1 * C2 * C3 * R1 * R2 * R3 + C1 * C2 * C3 * R2 * R3 * R4;
        b3m2 = -(C1 * C2 * C3 * R1 * R3 * R3 + C1 * C2 * C3 * R3 * R3 * R4);
        b3m = C1 * C2 * C3 * R1 * R3 * R3 + C1 * C2 * C3 * R3 * R3 * R4;
        b3t = C1 * C2 * C3 * R1 * R3 * R4;  b3tm = -b3t;  b3tl = C1 * C2 * C3 * R1 * R2 * R4;
        a1d = C1 * R1 + C1 * R3 + C2 * R3 + C2 * R4 + C3 * R4;  a1m = C3 * R3;  a1l = C1 * R2 + C2 * R2;
        a2m = C1 * C3 * R1 * R3 - C2 * C3 * R3 * R4 + C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3;
        a2lm = C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3;
        a2m2 = -(C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3);
        a2l = C1 * C2 * R2 * R4 + C1 * C2 * R1 * R2 + C1 * C3 * R2 * R4 + C2 * C3 * R2 * R4;
        a2d = C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4 + C1 * C2 * R3 * R4 + C1 * C2 * R1 * R3 + C1 * C3 * R3 * R4 + C2 * C3 * R3 * R4;
        a3lm = C1 * C2 * C3 * R1 * R2 * R3 + C1 * C2 * C3 * R2 * R3 * R4;
        a3m2 = -(C1 * C2 * C3 * R1 * R3 * R3 + C1 * C2 * C3 * R3 * R3 * R4);
        a3m = C1 * C2 * C3 * R3 * R3 * R4 + C1 * C2 * C3 * R1 * R3 * R3 - C1 * C2 * C3 * R1 * R3 * R4;
        a3l = C1 * C2 * C3 * R1 * R2 * R4;  a3d = C1 * C2 * C3 * R1 * R3 * R4;
    }
    // the analogue coefficients for pot positions l (bass), m (middle, already tapered), t (treble)
    void analog(double l, double m, double t, double B[3], double A[3]) const {
        A[0] = a1d + m * a1m + l * a1l;
        A[1] = m * a2m + l * m * a2lm + m * m * a2m2 + l * a2l + a2d;
        A[2] = l * m * a3lm + m * m * a3m2 + m * a3m + l * a3l + a3d;
        B[0] = t * b1t + m * b1m + l * b1l + b1d;
        B[1] = t * b2t + m * m * b2m2 + m * b2m + l * b2l + l * m * b2lm + b2d;
        B[2] = l * m * b3lm + m * m * b3m2 + m * b3m + t * b3t + t * m * b3tm + t * l * b3tl;
    }
    static double midTaper(double m01) { return std::clamp(m01, 0.0, 1.0); }   // the three pots are linear in the paper (l, m, t in 0..1); a log-tapered middle (as one open-source plugin uses) left the lower half of the knob doing nothing
    std::complex<double> analogResponse(double f, double bass01, double mid01, double treb01) const {
        double B[3], A[3]; analog(bass01, midTaper(mid01), treb01, B, A);
        const std::complex<double> s(0.0, 2.0 * 3.14159265358979323846 * f);
        return (B[0] * s + B[1] * s * s + B[2] * s * s * s) / (1.0 + A[0] * s + A[1] * s * s + A[2] * s * s * s);
    }
    void setModel(int index, double fs) {   // the amp to model. The stack loses ~20 dB (the next stage makes it up in the real amp); the level is set so that the
        // noon setting averages 0 dB over 100 Hz .. 5 kHz (log-spaced): the shape of the stack stays, the amp's loudness does not depend on which amp it is.
        int n; const Parts* P = parts(n); model = index < 0 ? 0 : (index >= n ? n - 1 : index);
        Parts q = P[model]; q.C1 *= scale[0]; q.C2 *= scale[1]; q.C3 *= scale[2]; q.R4 *= scale[3]; setParts(q);   // a fitted amp: its own stack from the captures
        gainFix = 1.0; design(fs, 0.5, 0.5, 0.5);
        double acc = 0; const int K = 48; for (int k = 0; k < K; ++k) acc += std::log(std::max(1e-12, std::abs(response(100.0 * std::pow(50.0, (double)k / (K - 1)), fs))));
        gainFix = std::exp(-acc / K); design(fs, 0.5, 0.5, 0.5);
    }
    // (2026-12-15) STACK MORPH: setModel with the parts moved geometrically toward P[model2] (every value between is a real part). A twin of
    // setModel, called instead of it only when MORPH is above 0, so setModel itself compiles exactly as before (/fp:fast: old stacks bit-identical).
    __declspec(noinline) void setModelMorphed(int index, double fs) {
        int n; const Parts* P = parts(n); model = index < 0 ? 0 : (index >= n ? n - 1 : index);
        Parts q = P[model]; const Parts& b = P[model2 < 0 ? 0 : (model2 >= n ? n - 1 : model2)]; const double m = std::min(1.0, morph);
        auto g = [m](double x, double y) { return x * std::pow(y / x, m); };
        q.R1 = g(q.R1, b.R1); q.R2 = g(q.R2, b.R2); q.R3 = g(q.R3, b.R3); q.R4 = g(q.R4, b.R4); q.C1 = g(q.C1, b.C1); q.C2 = g(q.C2, b.C2); q.C3 = g(q.C3, b.C3);
        q.C1 *= scale[0]; q.C2 *= scale[1]; q.C3 *= scale[2]; q.R4 *= scale[3]; setParts(q);
        gainFix = 1.0; design(fs, 0.5, 0.5, 0.5);
        double acc = 0; const int K = 48; for (int k = 0; k < K; ++k) acc += std::log(std::max(1e-12, std::abs(response(100.0 * std::pow(50.0, (double)k / (K - 1)), fs))));
        gainFix = std::exp(-acc / K); design(fs, 0.5, 0.5, 0.5);
    }
    // Bilinear transform by polynomial arithmetic in q = z^-1. num(s) = B1 s + B2 s^2 + B3 s^3, den(s) = 1 + A1 s + A2 s^2 + A3 s^3, s = c (1 - q)/(1 + q);
    // everything times (1 + q)^3.
    void design(double fs, double bass01, double mid01, double treb01) {
        double B[3], A[3]; analog(bass01, midTaper(mid01), treb01, B, A);
        const double c = 2.0 * fs;
        // s^k (1+q)^3 = c^k (1-q)^k (1+q)^(3-k):
        const double s1[4] = { 1, 1, -1, -1 };      // (1 - q)(1 + q)^2 = 1 + q - q^2 - q^3
        const double s2[4] = { 1, -1, -1, 1 };      // (1 - q)^2 (1 + q) = 1 - q - q^2 + q^3
        const double s3[4] = { 1, -3, 3, -1 };      // (1 - q)^3
        const double s0[4] = { 1, 3, 3, 1 };        // (1 + q)^3
        double num[4], den[4];
        for (int i = 0; i < 4; ++i) {
            num[i] = B[0] * c * s1[i] + B[1] * c * c * s2[i] + B[2] * c * c * c * s3[i];
            den[i] = s0[i] + A[0] * c * s1[i] + A[1] * c * c * s2[i] + A[2] * c * c * c * s3[i];
        }
        const double inv = 1.0 / den[0];
        for (int i = 0; i < 4; ++i) { nb[i] = num[i] * inv * gainFix; da[i] = den[i] * inv; }
    }
    void reset() { z[0] = z[1] = z[2] = 0; }
    inline double process(double x) {   // transposed direct form II
        const double y = nb[0] * x + z[0];
        z[0] = nb[1] * x - da[1] * y + z[1];
        z[1] = nb[2] * x - da[2] * y + z[2];
        z[2] = nb[3] * x - da[3] * y;
        return y;
    }
    std::complex<double> response(double f, double fs) const {
        const double w = 2.0 * 3.14159265358979323846 * f / fs; const std::complex<double> q = std::polar(1.0, -w);
        return (nb[0] + nb[1] * q + nb[2] * q * q + nb[3] * q * q * q) / (1.0 + da[1] * q + da[2] * q * q + da[3] * q * q * q);
    }
};
