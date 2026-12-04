// dual_test.cpp -- Dual.h's derivatives against central differences on a chain like the amp's (filters, tanh, pow, clamp, tables).
#include "../../LEPPDLL/src/SoundEffects/Dual.h"
#include <cstdio>
using namespace adm;
template <class T> T f(T a, T b) {   // a one-pole + soft clip + pow, 64 samples, knobs a (gain) and b (corner)
    T z = 0, out = 0; const T k = 1.0 - exp(-2.0 * 3.14159 * (100.0 + 900.0 * b) / 48000.0);
    for (int n = 0; n < 64; ++n) { const double x = std::sin(0.3 * n); z += k * (a * x - z); T y = tanh(z * 3.0); y = clamp(y, T(-0.8), T(0.8)); out += pow(fabs(y) + 0.1, 1.5) * (n % 3 ? 1.0 : -1.0); }
    return out;
}
int main() {
    using D = ad::Dual<2>; const double a = 0.7, b = 0.3, h = 1e-6;
    D r = f<D>(D::var(a, 0), D::var(b, 1));
    const double ga = (f<double>(a + h, b) - f<double>(a - h, b)) / (2 * h), gb = (f<double>(a, b + h) - f<double>(a, b - h)) / (2 * h);
    std::printf("value %.9f vs %.9f\nd/da %.9f vs %.9f\nd/db %.9f vs %.9f\n", r.v, f<double>(a, b), r.d[0], ga, r.d[1], gb);
    const bool ok = std::fabs(r.d[0] - ga) < 1e-5 * (1 + std::fabs(ga)) && std::fabs(r.d[1] - gb) < 1e-5 * (1 + std::fabs(gb)) && r.v == f<double>(a, b);
    std::printf(ok ? "PASS\n" : "FAIL\n"); return ok ? 0 : 1;
}
