#include "hotstuff/Analysis.h"
#include <algorithm>
#include <cmath>
#include <complex>

namespace hotstuff {

static std::vector<double> powerSpectrum(const float* x, size_t n, size_t& N);

namespace {
constexpr double PI = 3.14159265358979323846;
using cd = std::complex<double>;

void fft(std::vector<cd>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        double ang = -2 * PI / (double)len;
        cd wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            cd w(1);
            for (size_t j = 0; j < len / 2; ++j) {
                cd u = a[i + j], v = a[i + j + len / 2] * w;
                a[i + j] = u + v; a[i + j + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

// Peaks of a dB curve sampled on a uniform grid (step hz/bin), above minHz.
std::vector<float> pickPeaks(const std::vector<double>& db, double hzPerBin, double minHz, double maxHz, int maxN) {
    std::vector<float> out;
    for (size_t i = 2; i + 2 < db.size() && (int)out.size() < maxN; ++i) {
        double f = i * hzPerBin;
        if (f < minHz) continue;
        if (f > maxHz) break;
        if (db[i] > db[i - 1] && db[i] >= db[i + 1]) {
            // parabolic interpolation
            double a = db[i - 1], b = db[i], c = db[i + 1];
            double den = a - 2 * b + c;
            double off = std::fabs(den) > 1e-12 ? 0.5 * (a - c) / den : 0.0;
            out.push_back((float)((i + off) * hzPerBin));
        }
    }
    return out;
}

// Hillenbrand et al. (1995) Table V, adult females, steady-state means (Hz).
const std::vector<VowelRef> kHill = {
    {"i",  "heed",  437, 2761, 3372},
    {"I",  "hid",   483, 2365, 3053},
    {"e",  "hayed", 536, 2530, 3047},
    {"E",  "head",  731, 2058, 2979},
    {"ae", "had",   669, 2349, 2972},
    {"a",  "hod",   936, 1551, 2815},
    {"O",  "hawed", 781, 1136, 2824},
    {"o",  "hoed",  555, 1035, 2828},
    {"U",  "hood",  519, 1225, 2827},
    {"u",  "who'd", 459, 1105, 2735},
    {"V",  "hud",   753, 1426, 2933},
    {"er", "heard", 523, 1588, 1929},
};
} // namespace

const std::vector<VowelRef>& hillenbrandFemale() { return kHill; }
const VowelRef* findVowelRef(const std::string& sym) {
    for (auto& v : kHill) if (sym == v.sym) return &v;
    return nullptr;
}

double hzToBark(double f) { return 26.81 * f / (1960.0 + f) - 0.53; }

std::vector<float> tractResponseDb(const TractConfig& cfg, Mode mode, const std::vector<float>& areas,
                                   float velumArea, const std::vector<float>& freqsHz) {
    Tract t; t.configure(cfg); t.setMode(mode);
    t.setTargets(areas.data(), velumArea, 1);
    Tract::Drive d;
    d.source = 1.f; t.step(d);              // ramp completes on this first step
    t.reset();
    const size_t N = 1 << 15;
    std::vector<double> h(N);
    for (size_t i = 0; i < N; ++i) { d.source = (i == 0) ? 1.f : 0.f; h[i] = t.step(d); }
    const double stepRate = cfg.sampleRate * cfg.oversample;
    std::vector<float> out;
    for (float f : freqsHz) {
        cd acc(0);
        double w = -2 * PI * f / stepRate;
        for (size_t i = 0; i < N; ++i) acc += h[i] * cd(std::cos(w * i), std::sin(w * i));
        out.push_back((float)(20 * std::log10(std::abs(acc) + 1e-12)));
    }
    return out;
}

std::vector<float> tractFormants(const TractConfig& cfg, Mode mode, const std::vector<float>& areas,
                                 float velumArea, int maxFormants) {
    Tract t; t.configure(cfg); t.setMode(mode);
    t.setTargets(areas.data(), velumArea, 1);
    Tract::Drive d;
    t.step(d);
    t.reset();
    const size_t N = 1 << 15;
    std::vector<cd> h(N);
    for (size_t i = 0; i < N; ++i) { d.source = (i == 0) ? 1.f : 0.f; h[i] = t.step(d); }
    fft(h);
    const double stepRate = cfg.sampleRate * cfg.oversample;
    std::vector<double> db(N / 2);
    for (size_t i = 0; i < N / 2; ++i) db[i] = 20 * std::log10(std::abs(h[i]) + 1e-15);
    return pickPeaks(db, stepRate / N, 120.0, 5500.0, maxFormants);
}

std::vector<float> lpcFormants(const float* x, size_t n, double fs, int order, int maxFormants) {
    if (order <= 0) order = std::min(40, (int)(2 + fs / 1000.0));
    // Pre-emphasis + Hann window.
    std::vector<double> s(n);
    for (size_t i = 0; i < n; ++i) {
        double pe = x[i] - (i ? 0.97 * x[i - 1] : 0.0);
        s[i] = pe * (0.5 - 0.5 * std::cos(2 * PI * i / (n - 1)));
    }
    std::vector<double> r(order + 1, 0.0);
    for (int k = 0; k <= order; ++k)
        for (size_t i = k; i < n; ++i) r[k] += s[i] * s[i - k];
    if (r[0] <= 0) return {};
    r[0] *= 1.0 + 1e-9;
    // Levinson-Durbin.
    std::vector<double> a(order + 1, 0.0), tmp(order + 1);
    a[0] = 1; double e = r[0];
    for (int i = 1; i <= order; ++i) {
        double acc = r[i];
        for (int j = 1; j < i; ++j) acc += a[j] * r[i - j];
        double k = -acc / e;
        tmp = a;
        for (int j = 1; j < i; ++j) a[j] = tmp[j] + k * tmp[i - j];
        a[i] = k;
        e *= (1 - k * k);
        if (e <= 0) break;
    }
    // Envelope 1/|A(e^jw)| on a fine grid, then peaks.
    const int M = 4096;
    std::vector<double> db(M);
    for (int m = 0; m < M; ++m) {
        double w = PI * m / M;
        cd acc(0);
        for (int j = 0; j <= order; ++j) acc += a[j] * cd(std::cos(w * j), -std::sin(w * j));
        db[m] = -20 * std::log10(std::abs(acc) + 1e-15);
    }
    return pickPeaks(db, fs / 2 / M, 150.0, 5500.0, maxFormants);
}

std::vector<float> harmonicFormants(const float* out, const float* in, size_t n, double fs, double f0, int maxFormants) {
    size_t N; auto po = powerSpectrum(out, n, N); auto pi = powerSpectrum(in, n, N);
    const int K = (int)(std::min(5000.0, fs / 2) / f0);
    std::vector<double> g(K + 1, -200.0);
    for (int k = 1; k <= K; ++k) {
        size_t b = (size_t)std::lround(k * f0 * N / fs);
        double eo = 0, ei = 0;
        for (size_t j = (b > 3 ? b - 3 : 0); j <= b + 3 && j < po.size(); ++j) { eo += po[j]; ei += pi[j]; }
        g[k] = 10 * std::log10((eo + 1e-30) / (ei + 1e-30));
    }
    // Interpolate onto a fine grid (log-gain, linear in Hz) and smooth ~1 harmonic.
    const double step = 10.0;
    std::vector<double> db((size_t)(K * f0 / step) + 1);
    for (size_t i = 0; i < db.size(); ++i) {
        double h = i * step / f0;
        int k0 = std::max(1, (int)std::floor(h)), k1 = std::min(K, k0 + 1);
        double u = std::clamp(h - k0, 0.0, 1.0);
        db[i] = g[k0] * (1 - u) + g[k1] * u;
    }
    std::vector<double> sm(db.size());
    const int w = (int)(f0 / step);
    for (size_t i = 0; i < db.size(); ++i) {
        double acc = 0; int c = 0;
        for (int j = -w; j <= w; ++j) { long q = (long)i + j; if (q >= 0 && q < (long)db.size()) { acc += db[q]; ++c; } }
        sm[i] = acc / c;
    }
    return pickPeaks(sm, step, 180.0, 5000.0, maxFormants);
}

std::vector<float> envelopeFormants(const TractConfig& cfg, Mode mode, const std::vector<float>& areas,
                                    float velumArea, double f0, int maxFormants, float radiation) {
    Tract t; t.configure(cfg); t.setMode(mode);
    t.setTargets(areas.data(), velumArea, 1);
    Tract::Drive d; t.step(d); t.reset();
    const size_t N = 1 << 15;
    std::vector<cd> h(N);
    for (size_t i = 0; i < N; ++i) { d.source = (i == 0) ? 1.f : 0.f; h[i] = t.step(d); }
    fft(h);
    const double stepRate = cfg.sampleRate * cfg.oversample;
    const int K = (int)(5000.0 / f0);
    std::vector<double> g(K + 1);
    for (int k = 1; k <= K; ++k) {
        // Lip radiation exactly as the engine applies it (leaky differentiator at the audio rate).
        double w = 2 * PI * k * f0 / cfg.sampleRate;
        double rad = std::abs(cd(1.0) - 0.97 * radiation * cd(std::cos(w), -std::sin(w)));
        g[k] = 20 * std::log10(std::abs(h[(size_t)std::lround(k * f0 * N / stepRate)]) * rad + 1e-15);
    }
    const double step = 10.0;
    std::vector<double> db((size_t)(K * f0 / step) + 1), sm(db.size());
    for (size_t i = 0; i < db.size(); ++i) {
        double hh = i * step / f0; int k0 = std::max(1, (int)std::floor(hh)), k1 = std::min(K, k0 + 1);
        double u = std::clamp(hh - k0, 0.0, 1.0); db[i] = g[k0] * (1 - u) + g[k1] * u;
    }
    const int w = (int)(f0 / step);
    for (size_t i = 0; i < db.size(); ++i) {
        double acc = 0; int c = 0;
        for (int j = -w; j <= w; ++j) { long q = (long)i + j; if (q >= 0 && q < (long)db.size()) { acc += db[q]; ++c; } }
        sm[i] = acc / c;
    }
    return pickPeaks(sm, step, 180.0, 5000.0, maxFormants);
}

const VowelRef* classifyVowel(float f1, float f2, float f3, double* distOut) {
    const VowelRef* best = nullptr; double bd = 1e9;
    for (auto& v : kHill) {
        double d1 = hzToBark(f1) - hzToBark(v.f1), d2 = hzToBark(f2) - hzToBark(v.f2);
        double d3 = (f3 > 0) ? hzToBark(f3) - hzToBark(v.f3) : 0.0;
        double d = std::sqrt(d1 * d1 + d2 * d2 + 0.3 * d3 * d3);
        if (d < bd) { bd = d; best = &v; }
    }
    if (distOut) *distOut = bd;
    return best;
}

double rmsDb(const float* x, size_t n) {
    double acc = 0; for (size_t i = 0; i < n; ++i) acc += (double)x[i] * x[i];
    return 10 * std::log10(acc / std::max<size_t>(n, 1) + 1e-20);
}

static std::vector<double> powerSpectrum(const float* x, size_t n, size_t& N) {
    N = 1; while (N < n) N <<= 1;
    std::vector<cd> a(N);
    for (size_t i = 0; i < n; ++i) a[i] = x[i] * (0.5 - 0.5 * std::cos(2 * PI * i / std::max<size_t>(n - 1, 1)));
    fft(a);
    std::vector<double> p(N / 2);
    for (size_t i = 0; i < N / 2; ++i) p[i] = std::norm(a[i]);
    return p;
}

double spectralCentroid(const float* x, size_t n, double fs) {
    size_t N; auto p = powerSpectrum(x, n, N);
    double num = 0, den = 0;
    for (size_t i = 0; i < p.size(); ++i) { num += i * fs / N * p[i]; den += p[i]; }
    return den > 0 ? num / den : 0;
}

double bandEnergyDb(const float* x, size_t n, double fs, double lo, double hi) {
    size_t N; auto p = powerSpectrum(x, n, N);
    double acc = 0;
    for (size_t i = 0; i < p.size(); ++i) { double f = i * fs / N; if (f >= lo && f < hi) acc += p[i]; }
    return 10 * std::log10(acc + 1e-20);
}

} // namespace hotstuff
