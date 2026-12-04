// Dual.h -- forward-mode automatic differentiation: a number that carries its derivatives along.
//
// Dual<N> holds a value v and N derivatives d[i] = d v / d knob_i. Every operation applies the chain rule, so running the amp's
// own DSP code on Dual<N> instead of float gives the output samples AND d(output)/d(every knob) in one pass: the exact gradient of
// the code we ship (no nudging each knob and rendering twice). The fitter turns d(output)/d(knob) into d(loss)/d(knob).
//
// Rules the templated DSP must keep:
//  * a comparison or a branch looks at the value only (operator< etc. compare v): a clamp or an if passes the derivative of the side taken;
//  * a table lookup interpolated linearly gives the table's slope (the derivative of the interpolation), see lerpTable;
//  * N is fixed at compile time (the knob count of a fit); the d[] loops are plain arrays the compiler vectorises (AVX2 where built).
#pragma once
#include <algorithm>
#include <cmath>
#include <type_traits>

namespace ad {

template <int N, class R = double>
struct Dual {
    R v = 0; R d[N] = {};
    Dual() = default;
    Dual(R x) : v(x) {}                                         // a constant: no derivative
    template <class S, class = std::enable_if_t<std::is_arithmetic_v<S> && !std::is_same_v<S, R>>> Dual(S x) : v((R)x) {}
    static Dual var(R x, int i) { Dual a(x); a.d[i] = 1; return a; }   // knob i itself
    explicit operator R() const { return v; }
    template <class S, class = std::enable_if_t<std::is_arithmetic_v<S> && !std::is_same_v<S, R>>> explicit operator S() const { return (S)v; }

    Dual& operator+=(const Dual& b) { v += b.v; for (int i = 0; i < N; ++i) d[i] += b.d[i]; return *this; }
    Dual& operator-=(const Dual& b) { v -= b.v; for (int i = 0; i < N; ++i) d[i] -= b.d[i]; return *this; }
    Dual& operator*=(const Dual& b) { for (int i = 0; i < N; ++i) d[i] = d[i] * b.v + v * b.d[i]; v *= b.v; return *this; }
    Dual& operator/=(const Dual& b) { const R r = 1 / b.v, q = v * r; for (int i = 0; i < N; ++i) d[i] = (d[i] - q * b.d[i]) * r; v = q; return *this; }
    Dual operator-() const { Dual a; a.v = -v; for (int i = 0; i < N; ++i) a.d[i] = -d[i]; return a; }
    Dual operator+() const { return *this; }
};

template <class T> struct is_dual : std::false_type {};
template <int N, class R> struct is_dual<Dual<N, R>> : std::true_type {};
template <class T> inline constexpr bool is_dual_v = is_dual<T>::value;

#define AD_BIN(op, opeq) \
    template <int N, class R> inline Dual<N, R> operator op(Dual<N, R> a, const Dual<N, R>& b) { a opeq b; return a; } \
    template <int N, class R, class S, class = std::enable_if_t<std::is_arithmetic_v<S>>> inline Dual<N, R> operator op(Dual<N, R> a, S b) { a opeq Dual<N, R>((R)b); return a; } \
    template <int N, class R, class S, class = std::enable_if_t<std::is_arithmetic_v<S>>> inline Dual<N, R> operator op(S a, const Dual<N, R>& b) { Dual<N, R> r((R)a); r opeq b; return r; }
AD_BIN(+, +=) AD_BIN(-, -=) AD_BIN(*, *=) AD_BIN(/, /=)
#undef AD_BIN

#define AD_CMP(op) \
    template <int N, class R> inline bool operator op(const Dual<N, R>& a, const Dual<N, R>& b) { return a.v op b.v; } \
    template <int N, class R, class S, class = std::enable_if_t<std::is_arithmetic_v<S>>> inline bool operator op(const Dual<N, R>& a, S b) { return a.v op (R)b; } \
    template <int N, class R, class S, class = std::enable_if_t<std::is_arithmetic_v<S>>> inline bool operator op(S a, const Dual<N, R>& b) { return (R)a op b.v; }
AD_CMP(<) AD_CMP(>) AD_CMP(<=) AD_CMP(>=) AD_CMP(==) AD_CMP(!=)
#undef AD_CMP

// f(a) with f'(a) given: the chain rule
template <int N, class R> inline Dual<N, R> chain(const Dual<N, R>& a, R f, R df) { Dual<N, R> r; r.v = f; for (int i = 0; i < N; ++i) r.d[i] = df * a.d[i]; return r; }

template <int N, class R> inline Dual<N, R> exp(const Dual<N, R>& a) { const R e = std::exp(a.v); return chain(a, e, e); }
template <int N, class R> inline Dual<N, R> log(const Dual<N, R>& a) { return chain(a, std::log(a.v), 1 / a.v); }
template <int N, class R> inline Dual<N, R> log10(const Dual<N, R>& a) { return chain(a, std::log10(a.v), (R)0.4342944819032518 / a.v); }
template <int N, class R> inline Dual<N, R> log1p(const Dual<N, R>& a) { return chain(a, std::log1p(a.v), 1 / (1 + a.v)); }
template <int N, class R> inline Dual<N, R> sqrt(const Dual<N, R>& a) { const R s = std::sqrt(a.v); return chain(a, s, s > 0 ? (R)0.5 / s : (R)0); }
template <int N, class R> inline Dual<N, R> sin(const Dual<N, R>& a) { return chain(a, std::sin(a.v), std::cos(a.v)); }
template <int N, class R> inline Dual<N, R> cos(const Dual<N, R>& a) { return chain(a, std::cos(a.v), -std::sin(a.v)); }
template <int N, class R> inline Dual<N, R> tan(const Dual<N, R>& a) { const R t = std::tan(a.v); return chain(a, t, 1 + t * t); }
template <int N, class R> inline Dual<N, R> tanh(const Dual<N, R>& a) { const R t = std::tanh(a.v); return chain(a, t, 1 - t * t); }
template <int N, class R> inline Dual<N, R> atan(const Dual<N, R>& a) { return chain(a, std::atan(a.v), 1 / (1 + a.v * a.v)); }
template <int N, class R> inline Dual<N, R> fabs(const Dual<N, R>& a) { return a.v < 0 ? -a : a; }
template <int N, class R> inline Dual<N, R> abs(const Dual<N, R>& a) { return fabs(a); }
template <int N, class R> inline Dual<N, R> pow(const Dual<N, R>& a, R e) { const R p = std::pow(a.v, e); return chain(a, p, a.v != 0 ? e * p / a.v : (e == 1 ? (R)1 : (R)0)); }
template <int N, class R> inline Dual<N, R> pow(const Dual<N, R>& a, const Dual<N, R>& e) {   // a^e = exp(e log a)
    const R p = std::pow(a.v, e.v); Dual<N, R> r; r.v = p; const R da = a.v != 0 ? e.v * p / a.v : 0, de = a.v > 0 ? p * std::log(a.v) : 0;
    for (int i = 0; i < N; ++i) r.d[i] = da * a.d[i] + de * e.d[i]; return r; }
template <int N, class R, class S, class = std::enable_if_t<std::is_arithmetic_v<S>>> inline Dual<N, R> pow(S a, const Dual<N, R>& e) { return pow(Dual<N, R>((R)a), e); }
template <int N, class R, class S, class = std::enable_if_t<std::is_arithmetic_v<S>>> inline Dual<N, R> pow(const Dual<N, R>& a, S e) { return pow(a, (R)e); }
template <int N, class R> inline Dual<N, R> min(const Dual<N, R>& a, const Dual<N, R>& b) { return b.v < a.v ? b : a; }
template <int N, class R> inline Dual<N, R> max(const Dual<N, R>& a, const Dual<N, R>& b) { return a.v < b.v ? b : a; }
template <int N, class R> inline Dual<N, R> clamp(const Dual<N, R>& x, const Dual<N, R>& lo, const Dual<N, R>& hi) { return x.v < lo.v ? lo : (hi.v < x.v ? hi : x); }

// value-only views for code that needs a plain number (a table index, a loop count, a branch)
template <class T> inline auto val(const T& x) { if constexpr (is_dual_v<T>) return x.v; else return x; }

} // namespace ad

// The DSP is written against these: for float / double they are the std functions (the shipped amp compiles exactly as before),
// for a Dual the overloads above (found by argument-dependent lookup).
namespace adm {
using std::exp; using std::log; using std::log10; using std::log1p; using std::sqrt; using std::sin; using std::cos; using std::tan; using std::tanh; using std::atan;
using std::fabs; using std::abs; using std::pow; using std::min; using std::max; using std::clamp;
using ad::exp; using ad::log; using ad::log10; using ad::log1p; using ad::sqrt; using ad::sin; using ad::cos; using ad::tan; using ad::tanh; using ad::atan;
using ad::fabs; using ad::abs; using ad::pow; using ad::min; using ad::max; using ad::clamp;
}
