// undertone_bench: can an UNDERTONE pedal (one octave below, by phase division of an analytic signal per band) handle everything
// a guitar does? Synthetic guitar playing (exactly known pitches), the prototype and today's OCTAVE flip-flop divider side by side.
//
// The metric ("clean"): of everything the effect outputs, how much lies where the undertone should be: within +-3 % of a whole
// multiple of (each sounding note's pitch / 2), measured in 85 ms windows (FFT, Hann), the note pitches known at each moment.
// 0 dB junk would be as loud as the wanted sound; -20 dB junk is 1 % of the energy (hard to hear under the dry guitar); -30 dB clean.
//
// Usage: undertone_bench [sr]
#include "SoundEffects/GuitarAmp/AmpXmas.h"
#include <chrono>
#include <cstdlib>
#include <complex>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace {
constexpr double PI = 3.141592653589793;

// ── a guitar note: harmonics with string-like decay, optional pitch curve ──
struct Note { double t0, dur, f0; std::function<double(double)> bend; double amp = 0.3, decay = 2.5, bright = 1.0; bool harmonicOnly = false; };
struct Take { std::string name; std::vector<Note> notes; double len; double drive = 0; double noise = 0; double palm = 0; };

std::vector<float> render(const Take& tk, double sr, std::vector<std::vector<std::pair<double, double>>>& pitchAt, int hop) {
    const size_t N = (size_t)(tk.len * sr); std::vector<double> y(N, 0.0);
    pitchAt.assign(N / hop + 1, {});
    for (const Note& n : tk.notes) {
        double ph = 0; const size_t a = (size_t)(n.t0 * sr), b = std::min(N, (size_t)((n.t0 + n.dur) * sr));
        for (size_t i = a; i < b; ++i) {
            const double t = (i - a) / sr, f = n.f0 * (n.bend ? n.bend(t) : 1.0);
            ph += 2 * PI * f / sr;
            const double env = n.amp * std::exp(-t * (n.decay + tk.palm * 25.0)) * std::min(1.0, t * 2000.0) * std::min(1.0, (n.t0 + n.dur - i / sr) * 200.0);
            double v = 0;
            for (int k = 1; k <= 12; ++k) {
                if (n.harmonicOnly && (k % 2)) continue;   // a 12th-fret natural harmonic: only the even partials ring
                if (f * k > sr * 0.45) break;
                const double ak = std::pow((double)k, -1.1 * n.bright) * std::exp(-t * k * (0.6 + tk.palm * 6.0));
                v += ak * std::sin(k * ph * (1.0 + 0.0004 * k * k / 12.0));   // a touch of string stiffness (inharmonicity)
            }
            y[i] += env * v;
            if ((i % hop) == 0) pitchAt[i / hop].push_back({ f, env });
        }
    }
    std::mt19937 rng(7); std::normal_distribution<double> nd(0, 1);
    for (size_t i = 0; i < N; ++i) {
        if (tk.noise > 0) y[i] += tk.noise * nd(rng) * std::exp(-std::fmod(i / sr, 0.25) * 30.0);   // pick scratch at every 1/4 s
        if (tk.drive > 0) y[i] = std::tanh(tk.drive * y[i]) / std::tanh(tk.drive * 0.5);
    }
    std::vector<float> out(N); for (size_t i = 0; i < N; ++i) out[i] = (float)y[i];
    return out;
}

// ── the prototype: a band bank, a Hilbert pair per band, the phase halved with the branch tracked, the loudness kept ──
struct Undertone {
    struct Band { double b0, b1, b2, a1, a2; double z[2][2] = {}; pedals::Hilbert hb; std::complex<double> prev{ 1, 0 }; };
    std::vector<Band> bands; double sr;
    void init(double s, double lo = 55.0, double hi = 7000.0, double perOct = std::getenv("UT_BANDS") ? std::atof(std::getenv("UT_BANDS")) : 6.0) {
        sr = s; bands.clear();
        const bool tilt = std::getenv("UT_TILT") != nullptr;   // wide bands low (fast for chugs), narrow high (clean chords)
        for (double f = lo; f < hi; f *= std::pow(2.0, 1.0 / (tilt ? 4.0 + 16.0 * std::log2(f / lo) / std::log2(hi / lo) : perOct))) {
            const double po = tilt ? 4.0 + 16.0 * std::log2(f / lo) / std::log2(hi / lo) : perOct;
            Band b; const double Q = 1.0 / (std::pow(2.0, 0.5 / po) - std::pow(2.0, -0.5 / po)), w = 2 * PI * f / s, al = std::sin(w) / (2 * Q), a0 = 1 + al;
            b.b0 = al / a0; b.b1 = 0; b.b2 = -al / a0; b.a1 = -2 * std::cos(w) / a0; b.a2 = (1 - al) / a0; b.hb.init(s); bands.push_back(b);
        }
    }
    float tick(float x) {
        double sum = 0;
        for (Band& b : bands) {
            double v = x;
            for (int st = 0; st < 2; ++st) { const double y = b.b0 * v + b.z[st][0]; b.z[st][0] = b.b1 * v - b.a1 * y + b.z[st][1]; b.z[st][1] = b.b2 * v - b.a2 * y; v = y; }   // the band, two stages
            float re, im; b.hb.process((float)v, re, im);
            const std::complex<double> z(re, im); const double A = std::abs(z);
            if (A < 1e-9) { continue; }
            std::complex<double> w = std::sqrt(z / A);                      // the phase halved (unit length)
            if (std::real(w * std::conj(b.prev)) < 0) w = -w;                // of the two halves, the one that continues from the last sample
            b.prev = w; sum += A * std::real(w);                             // the loudness is the band's own: it breathes with the string
        }
        return (float)sum;
    }
};

// ── how much of the output lies on the undertone's partials ──
double junkDb(const std::vector<float>& y, double sr, const std::vector<std::vector<std::pair<double, double>>>& pitchAt, int hop, double& wantedDb, bool moving = false) {
    const int W = moving ? 2048 : 16384; double good = 0, all = 0;   // 2.9 Hz a bin at 48 kHz: the undertone's partials of low E (41 Hz apart) are resolved
    std::vector<std::complex<double>> F(W);
    for (size_t s0 = (size_t)(0.05 * sr); s0 + W < y.size(); s0 += W / 2) {
        for (int i = 0; i < W; ++i) F[(size_t)i] = y[s0 + i] * (0.5 - 0.5 * std::cos(2 * PI * i / W));
        // FFT
        for (size_t i = 1, j = 0; i < (size_t)W; ++i) { size_t bit = W >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap(F[i], F[j]); }
        for (size_t len = 2; len <= (size_t)W; len <<= 1) { const auto wl = std::polar(1.0, -2 * PI / len); for (size_t i = 0; i < (size_t)W; i += len) { std::complex<double> w(1); for (size_t j = 0; j < len / 2; ++j) { auto u = F[i + j], v = F[i + j + len / 2] * w; F[i + j] = u + v; F[i + j + len / 2] = u - v; w *= wl; } } }
        const auto& notes = pitchAt[std::min(pitchAt.size() - 1, (s0 + W / 2) / hop)];
        for (int k = 2; k < W / 2; ++k) {
            const double f = k * sr / W, e = std::norm(F[(size_t)k]); all += e;
            bool on = false;
            for (const auto& nf : notes) { if (nf.second < 1e-4) continue; const double u = nf.first * 0.5, m = std::round(f / u); if (m >= 1 && std::fabs(f - m * u) < std::max((moving ? 0.035 : 0.012) * m * u, 2.2 * sr / W)) { on = true; break; } }
            if (on) good += e;
        }
    }
    wantedDb = 10 * std::log10((good + 1e-30) / (all + 1e-30));
    return 10 * std::log10(std::max(1e-12, all - good) / (all + 1e-30));
}
// the timbre: the k-th partial of the undertone (k f/2) against the k-th partial of the input (k f), k = 1..6, after the first 0.2 s;
// a natural octave-down keeps the guitar's own balance, so these match. Returns the rms of the dB differences (their common offset removed).
double goertzel(const std::vector<float>& y, double sr, double f, size_t a, size_t b) { double re = 0, im = 0; for (size_t i = a; i < b; ++i) { const double w = 0.5 - 0.5 * std::cos(2 * PI * (i - a) / (b - a)); re += w * y[i] * std::cos(2 * PI * f * i / sr); im += w * y[i] * std::sin(2 * PI * f * i / sr); } return std::sqrt(re * re + im * im); }
double timbreDb(const std::vector<float>& x, const std::vector<float>& y, double sr, double f0) {
    const size_t a = (size_t)(0.2 * sr), b = std::min(x.size(), (size_t)(1.2 * sr)); double d[6], mean = 0;
    for (int k = 1; k <= 6; ++k) { d[k - 1] = 20 * std::log10((goertzel(y, sr, k * f0 * 0.5, a, b) + 1e-12) / (goertzel(x, sr, k * f0, a, b) + 1e-12)); mean += d[k - 1] / 6; }
    double e = 0; for (double v : d) e += (v - mean) * (v - mean); return std::sqrt(e / 6);
}
} // namespace

int main(int argc, char** argv) {
    const double sr = argc > 1 ? std::atof(argv[1]) : 48000.0; const int hop = 64;
    const double E2 = 82.41, A2 = 110.0, D3 = 146.83, G3 = 196.0, B3 = 246.94, E4 = 329.63;
    auto vib = [](double depthSemis, double hz) { return [=](double t) { return std::pow(2.0, depthSemis / 12.0 * std::sin(2 * PI * hz * t) * std::min(1.0, t * 3)); }; };
    auto bendUp = [](double semis, double dur) { return [=](double t) { return std::pow(2.0, semis / 12.0 * std::min(1.0, t / dur)); }; };
    auto slide = [](double semis, double dur) { return [=](double t) { return std::pow(2.0, semis / 12.0 * std::min(1.0, t / dur)); }; };
    std::vector<Take> takes;
    takes.push_back({ "single note A2", { { 0.0, 1.5, A2 } }, 1.5 });
    takes.push_back({ "single note high E4 (12th fret)", { { 0.0, 1.5, E4 } }, 1.5 });
    takes.push_back({ "low E2, open string", { { 0.0, 1.5, E2 } }, 1.5 });
    takes.push_back({ "bend: a whole step up", { { 0.0, 1.5, B3, bendUp(2.0, 0.3) } }, 1.5 });
    takes.push_back({ "wide vibrato (0.5 st, 6 Hz)", { { 0.0, 1.5, G3, vib(0.5, 6.0) } }, 1.5 });
    takes.push_back({ "slide up 5 semitones", { { 0.0, 1.5, A2, slide(5.0, 0.4) } }, 1.5 });
    { Take t{ "fast run: 16ths at 160 bpm", {}, 1.6 }; const double sc[8] = { A2, 123.47, 130.81, D3, 164.81, 174.61, G3, 220.0 }; for (int i = 0; i < 17; ++i) t.notes.push_back({ i * 0.09375, 0.09375, sc[i % 8], nullptr, 0.3, 4.0 }); takes.push_back(t); }
    takes.push_back({ "palm-muted chugs on E2", { { 0.0, 0.18, E2 }, { 0.25, 0.18, E2 }, { 0.5, 0.18, E2 }, { 0.75, 0.18, E2 }, { 1.0, 0.18, E2 } }, 1.3, 0, 0, 1.0 });
    takes.push_back({ "natural harmonic (12th fret, D string)", { { 0.0, 1.5, D3, nullptr, 0.3, 1.5, 1.0, true } }, 1.5 });
    takes.push_back({ "power chord E5 (E2 + B2)", { { 0.0, 1.5, E2 }, { 0.0, 1.5, 123.47 } }, 1.5 });
    takes.push_back({ "power chord E5, heavy distortion", { { 0.0, 1.5, E2 }, { 0.0, 1.5, 123.47 } }, 1.5, 8.0 });
    takes.push_back({ "open E major chord (6 strings)", { { 0.0, 2.0, E2 }, { 0.01, 2.0, 123.47 }, { 0.02, 2.0, 164.81 }, { 0.03, 2.0, 207.65 }, { 0.04, 2.0, B3 }, { 0.05, 2.0, E4 } }, 2.0 });
    takes.push_back({ "A minor barre, high voicing", { { 0.0, 2.0, A2 }, { 0.01, 2.0, 164.81 }, { 0.02, 2.0, 220.0 }, { 0.03, 2.0, 261.63 }, { 0.04, 2.0, E4 } }, 2.0 });
    takes.push_back({ "jazz chord Cmaj7 (close voicing)", { { 0.0, 2.0, 130.81 }, { 0.01, 2.0, 164.81 }, { 0.02, 2.0, 196.0 }, { 0.03, 2.0, 246.94 } }, 2.0 });
    takes.push_back({ "single note, heavy distortion", { { 0.0, 1.5, A2 } }, 1.5, 10.0 });
    takes.push_back({ "single note with pick scratch", { { 0.0, 1.5, D3 } }, 1.5, 0.0, 0.05 });

    std::printf("UNDERTONE prototype (one octave down: the phase halved per band, 1/6-octave bands 55 Hz .. 7 kHz) against today's OCTAVE -1 divider, %.0f Hz\n", sr);
    std::printf("junk = what lies OFF the undertone's partials, against all it outputs (lower is cleaner; -20 dB = 1 %%)\n\n");
    std::printf("%-40s  %14s  %14s\n", "playing", "phase division", "flip-flop -1");
    double sumU = 0, sumF = 0;
    for (const Take& tk : takes) {
        std::vector<std::vector<std::pair<double, double>>> pitch; const auto x = render(tk, sr, pitch, hop);
        std::vector<float> yu(x.size());
        if (std::getenv("UT_PROTO")) { Undertone u; u.init(sr); for (size_t i = 0; i < x.size(); ++i) yu[i] = u.tick(x[i]); }
        else {   // the real pedal: it ADDS the undertone to the guitar; the undertone alone is what it added
            pedals::Undertone u; u.init(sr); u.on = 1; u.add = 0; u.level = 1; u.envelope = 0; if (std::getenv("UT_TONE")) u.tone = (float)std::atof(std::getenv("UT_TONE"));
            std::vector<float> st(x.size() * 2); for (size_t i = 0; i < x.size(); ++i) st[2 * i] = st[2 * i + 1] = x[i];
            for (size_t at = 0; at < x.size(); at += 256) u.process(st.data() + 2 * at, std::min<size_t>(256, x.size() - at));
            for (size_t i = 0; i < x.size(); ++i) yu[i] = st[2 * i] - x[i];
        }
        pedals::Octave o; o.init(sr); o.on = 1; o.down = 1.0f; o.dry = 0.0f; o.up = 0.0f; o.down2 = 0.0f;
        std::vector<float> st(x.size() * 2); for (size_t i = 0; i < x.size(); ++i) st[2 * i] = st[2 * i + 1] = x[i];
        for (size_t at = 0; at < x.size(); at += 256) o.process(st.data() + 2 * at, std::min<size_t>(256, x.size() - at));
        std::vector<float> yf(x.size()); for (size_t i = 0; i < x.size(); ++i) yf[i] = st[2 * i];
        bool moving = false; for (const Note& nn : tk.notes) moving = moving || (bool)nn.bend || nn.dur < 0.3;   // moving pitch or short notes: the short window
        double wU, wF; const double jU = junkDb(yu, sr, pitch, hop, wU, moving), jF = junkDb(yf, sr, pitch, hop, wF, moving);
        sumU += jU; sumF += jF;
        double eHi = 0, eAll = 0; { pedals::Bq hp; hp.highPass(sr, 1200.0, 0.707); for (size_t i = 0; i < yu.size(); ++i) { const double h = hp.process(yu[i]); eHi += h * h; eAll += (double)yu[i] * yu[i]; } }
        std::printf("%-40s  %+11.1f dB  %+11.1f dB  hi %+5.1f", tk.name.c_str(), jU, jF, 10 * std::log10(eHi / (eAll + 1e-30) + 1e-12));
        if (tk.notes.size() == 1 && !moving && !tk.notes[0].harmonicOnly) std::printf("     timbre off by %4.1f dB  vs  %4.1f dB", timbreDb(x, yu, sr, tk.notes[0].f0), timbreDb(x, yf, sr, tk.notes[0].f0));
        std::printf("\n");
    }
    std::printf("\n%-40s  %+11.1f dB  %+11.1f dB\n", "average", sumU / takes.size(), sumF / takes.size());
    // the level: a slow glide over the whole neck (E2 .. E5): does the undertone's level stay put, or do bands cancel?
    for (int add = 1; add <= 4; ++add) {
        pedals::Undertone u; u.init(sr); u.on = 1; u.add = (float)(add - 1); u.level = 1; u.envelope = 0; u.tone = 12000;
        const size_t N = (size_t)(sr * 6); std::vector<float> st(N * 2); double ph = 0;
        for (size_t i = 0; i < N; ++i) { const double f = 82.41 * std::pow(8.0, (double)i / N); ph += 2 * PI * f / sr; st[2 * i] = st[2 * i + 1] = (float)(0.3 * std::sin(ph)); }
        std::vector<float> dry(st); for (size_t at = 0; at < N; at += 256) u.process(st.data() + 2 * at, std::min<size_t>(256, N - at));
        double lo = 1e9, hi = -1e9; const size_t W = (size_t)(sr * 0.05);
        for (size_t s0 = (size_t)(sr * 0.3); s0 + W < N; s0 += W) { double e = 0; for (size_t i = s0; i < s0 + W; ++i) { const double d = st[2 * i] - dry[2 * i]; e += d * d; } const double db = 10 * std::log10(e / W + 1e-20); lo = std::min(lo, db); hi = std::max(hi, db); }
        std::printf("glide E2..E5, ADD %d: the undertones' level stays within %.1f dB (lowest %.1f, highest %.1f dB, the input is at -13.5 dB)\n", add, hi - lo, lo, hi);
    }
    for (int add = 1; add <= 4; add += 3) {   // the real pedal's speed
        pedals::Undertone u; u.init(sr); u.on = 1; u.add = (float)(add - 1); u.level = 1; const size_t N = (size_t)sr * 4; std::vector<float> st(512, 0.1f);
        const auto t0 = std::chrono::steady_clock::now(); for (size_t at = 0; at < N; at += 256) { for (auto& v : st) v = 0.1f; u.process(st.data(), 256); }
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("UNDERTONE pedal, ADD %d, %d bands: %.2f %% of one core at %.0f Hz\n", add, u.nb, secs / 4.0 * 100, sr);
    }

    // the cost: the Hilbert pair alone, and the whole prototype
    {
        pedals::Hilbert h; h.init(sr); const int N = (int)sr * 4; float re, im, acc = 0;
        auto t0 = std::chrono::steady_clock::now(); for (int i = 0; i < N; ++i) { h.process((float)((i * 7919) % 1000) * 1e-3f, re, im); acc += re + im; }
        const double hs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        Undertone u; u.init(sr); t0 = std::chrono::steady_clock::now(); for (int i = 0; i < N; ++i) acc += u.tick((float)((i * 7919) % 1000) * 1e-3f);
        const double us = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("\nHilbert pair at %.0f Hz: %d + %d sections, %.1f ns a sample = %.3f %% of one core\n", sr, h.n, h.nB, hs / N * 1e9, hs / 4.0 * 100);
        std::printf("UNDERTONE prototype, %zu bands (each a band filter + a Hilbert pair): %.0f ns a sample = %.1f %% of one core (not optimised: double precision, one band at a time)%s\n",
                    u.bands.size(), us / N * 1e9, us / 4.0 * 100, acc == 12345.f ? " " : "");
    }
    return 0;
}
