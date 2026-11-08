// Tonal.h -- the Two Homes maths in C++ (header only, no graphics, no audio).
// A port of TWO_HOMES_HANDOFF/twohomes.py: every formula of THEORY_ONLY.md is one
// short function here. midied_test checks it against the same worked values as
// the Python self-test.
//
// Pitch classes: C = 0 ... B = 11. A chord is a set of pitch classes held in a
// 12-bit mask: no octaves, no inversions, no order.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace tonal {

using Mask = uint16_t;
inline int countBits(Mask m) { int n = 0; for (int p = 0; p < 12; ++p) n += (m >> p) & 1; return n; }

enum ScaleType { Maj, Min, HM, MM, PD, Hun, Phr, Dor, Mix, kScaleTypes };
inline const char* scaleTypeName(int t) {
    static const char* n[kScaleTypes] = { "maj", "min", "hm", "mm", "pd", "hun", "phr", "dor", "mix" };
    return n[std::clamp(t, 0, (int)kScaleTypes - 1)];
}
inline const char* scaleTypeLong(int t) {
    static const char* n[kScaleTypes] = { "major", "natural minor", "harmonic minor", "melodic minor", "phrygian dominant",
                                          "hungarian minor", "phrygian", "dorian", "mixolydian" };
    return n[std::clamp(t, 0, (int)kScaleTypes - 1)];
}
inline const std::array<int, 7>& scaleSteps(int t) {
    static const std::array<int, 7> s[kScaleTypes] = {
        {0, 2, 4, 5, 7, 9, 11}, {0, 2, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 8, 11}, {0, 2, 3, 5, 7, 9, 11},
        {0, 1, 4, 5, 7, 8, 10}, {0, 2, 3, 6, 7, 8, 11}, {0, 1, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 9, 10}, {0, 2, 4, 5, 7, 9, 10} };
    return s[std::clamp(t, 0, (int)kScaleTypes - 1)];
}
inline const char* pcName(int pc) {
    static const char* n[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return n[((pc % 12) + 12) % 12];
}

struct Scale {
    int root = 0, type = Maj;
    int degree(int i) const { return (root + scaleSteps(type)[(size_t)(((i % 7) + 7) % 7)]) % 12; }
    Mask mask() const { Mask m = 0; for (int s : scaleSteps(type)) m |= (Mask)(1u << ((root + s) % 12)); return m; }
    Mask triad(int i) const { return (Mask)((1u << degree(i)) | (1u << degree(i + 2)) | (1u << degree(i + 4))); }
    bool contains(int pc) const { return (mask() >> (((pc % 12) + 12) % 12)) & 1; }
    std::string name() const { return std::string(pcName(root)) + scaleTypeName(type); }
    bool operator==(const Scale& o) const { return root == o.root && type == o.type; }
    bool operator!=(const Scale& o) const { return !(*this == o); }
};

// ── Tension ──────────────────────────────────────────────────────────────────
// Rank vector. Scale view (clocks): root 5, fifth 4, third 3, other scale notes 2,
// outside 1. Home view (pull between homes): root 5, fifth 4, third 3, the rest 1.
using Profile = std::array<double, 12>;
inline Profile makeProfile(const Scale& s, bool homeView) {
    Profile k; k.fill(1.0);
    if (!homeView) for (int p = 0; p < 12; ++p) if (s.contains(p)) k[(size_t)p] = 2.0;
    k[(size_t)s.degree(2)] = 3.0; k[(size_t)s.degree(4)] = 4.0; k[(size_t)s.degree(0)] = 5.0;
    return k;
}
// d = sqrt(2 - 2r), r = Pearson correlation of the 0/1 chord vector with the ranks.
inline double rawDistance(Mask pcs, const Profile& k) {
    const double xm = countBits(pcs) / 12.0;
    double km = 0; for (double v : k) km += v; km /= 12.0;
    double sxy = 0, sxx = 0, syy = 0;
    for (int p = 0; p < 12; ++p) {
        const double x = ((pcs >> p) & 1) - xm, y = k[(size_t)p] - km;
        sxy += x * y; sxx += x * x; syy += y * y;
    }
    const double r = (sxx > 0 && syy > 0) ? sxy / std::sqrt(sxx * syy) : 0.0;
    return std::sqrt(std::max(0.0, 2.0 - 2.0 * r));
}
// T(c) = d(c) - min d over all sets with as many notes, so the best of each size scores 0.
struct Tension {
    Profile k{};
    std::array<double, 13> lo{}, hi{};
    Tension() = default;
    explicit Tension(const Profile& p) : k(p) {
        lo.fill(1e9); hi.fill(-1e9);
        for (int m = 1; m < 4095; ++m) {
            const int n = countBits((Mask)m); const double d = rawDistance((Mask)m, k);
            lo[(size_t)n] = std::min(lo[(size_t)n], d); hi[(size_t)n] = std::max(hi[(size_t)n], d);
        }
    }
    double operator()(Mask pcs) const {
        const int n = countBits(pcs);
        if (n <= 0 || n >= 12) return 0.0;
        return rawDistance(pcs, k) - lo[(size_t)n];
    }
};

// ── N homes: P, H, M, U ──────────────────────────────────────────────────────
struct Home { Scale scale; double feeling = 0.0; };
struct Params { double s = 0.15, lambda = 1.0, tau = 1.0 / 1.3862943611198906; };   // tau = 1/ln 4

struct Emotion { std::vector<double> T, P; double H = 0, M = 0, Ut = 0, U = 0; };

struct Homes {
    std::vector<Home> homes;
    std::vector<Tension> tensions;
    Params par;
    Homes() = default;
    Homes(std::vector<Home> h, Params p = {}) : homes(std::move(h)), par(p) {
        // One home has nothing to be pulled between: P is always 100%. So it reads the scale
        // view instead (THEORY 7), and the ear's memory follows the tension itself.
        const bool single = homes.size() == 1;
        if (single) homes[0].feeling = 1.0;
        for (const Home& x : homes) tensions.emplace_back(makeProfile(x.scale, !single));
    }
    int size() const { return (int)homes.size(); }
    Emotion describe(Mask pcs, const std::vector<double>* w = nullptr) const {
        Emotion e; const size_t n = homes.size();
        e.T.resize(n); e.P.resize(n);
        if (n == 1) { e.T[0] = tensions[0](pcs); e.P[0] = e.M = e.Ut = e.U = e.T[0]; return e; }
        double z = 0;
        for (size_t k = 0; k < n; ++k) {
            e.T[k] = tensions[k](pcs);
            e.P[k] = (w ? (*w)[k] : 1.0) * std::exp(-e.T[k] / par.s);
            z += e.P[k];
        }
        if (z <= 0) z = 1;
        for (size_t k = 0; k < n; ++k) {
            e.P[k] /= z;
            e.M += e.P[k] * homes[k].feeling;
            e.Ut += e.P[k] * e.T[k];
            if (e.P[k] > 0) e.H -= e.P[k] * std::log(e.P[k]);
        }
        e.H = n > 1 ? e.H / std::log((double)n) : 0.0;
        e.U = e.Ut + par.lambda * e.H;
        return e;
    }
};

// ── The ear's memory, an exact leaky integral: b <- P + (b - P) e^(-dt/tau) ─────
struct Felt { Emotion e; double S = 0, Mf = 0, speed = 0, dt = 0; std::vector<double> b; };
inline std::vector<Felt> listen(const Homes& h, const std::vector<Mask>& chords, const std::vector<double>& dts) {
    std::vector<Felt> out; out.reserve(chords.size());
    std::vector<double> b;
    for (size_t i = 0; i < chords.size(); ++i) {
        Felt f; f.e = h.describe(chords[i]); f.dt = dts[i];
        if (b.empty()) b = f.e.P;
        double old = 0;
        for (size_t k = 0; k < b.size(); ++k) { f.S += 0.5 * std::fabs(f.e.P[k] - b[k]); old += b[k] * h.homes[k].feeling; }
        const double keep = std::exp(-dts[i] / h.par.tau);
        for (size_t k = 0; k < b.size(); ++k) { b[k] = f.e.P[k] + (b[k] - f.e.P[k]) * keep; f.Mf += b[k] * h.homes[k].feeling; }
        f.speed = dts[i] > 0 ? std::fabs(f.Mf - old) / dts[i] : 0.0;
        f.b = b;
        out.push_back(std::move(f));
    }
    return out;
}

// A home that emerges by being rested on. tau_h, tau_r and start weights are chosen by hand.
struct LivingHomes {
    const Homes* h = nullptr; std::vector<double> w, b; double tauH = 25.0, tauR = 1.0;
    Felt step(Mask pcs, double dt) {
        Felt f; f.dt = dt; f.e = h->describe(pcs, &w);
        const Emotion raw = h->describe(pcs);
        if (b.empty()) b = f.e.P;
        for (size_t k = 0; k < b.size(); ++k) f.S += 0.5 * std::fabs(f.e.P[k] - b[k]);
        const double keep = std::exp(-dt / h->par.tau);
        for (size_t k = 0; k < b.size(); ++k) { b[k] = f.e.P[k] + (b[k] - f.e.P[k]) * keep; f.Mf += b[k] * h->homes[k].feeling; }
        const double rest = 1.0 - std::exp(-dt / tauR), kk = std::exp(-dt / tauH);
        for (size_t k = 0; k < w.size(); ++k) w[k] = w[k] * kk + (1.0 - kk) * raw.P[k] * rest * 3.0;
        f.b = b;
        return f;
    }
};

// ── Composing backwards from a drawn felt mood ───────────────────────────────
// Beam search over J = sum (Mf - M*)^2 + repeat penalty, as compose() in twohomes.py.
// background: notes other channels hold at each step, sounding with whatever is chosen.
// b0: the ear's belief on arriving; empty means the first chord is simply believed.
struct Composed { std::vector<int> picks; double cost = 0; };
inline Composed compose(const Homes& h, const std::vector<Mask>& vocab, const std::vector<double>& targetM, const std::vector<double>& dts,
                        const std::vector<Mask>* background = nullptr, const std::vector<double>* b0 = nullptr, double repeat = 0.15, int beam = 600) {
    struct Link { int parent, pick; };
    struct State { double cost; int link; std::vector<double> b; };
    struct Cand { double cost; int state, pick; };
    std::vector<int> cacheIndex(4096, -1);
    std::vector<Emotion> cache;
    const auto emotion = [&](Mask m) -> const Emotion& {
        if (cacheIndex[m] < 0) { cacheIndex[m] = (int)cache.size(); cache.push_back(h.describe(m)); }
        return cache[(size_t)cacheIndex[m]];
    };
    std::vector<Link> links;
    std::vector<State> states;
    states.push_back({ 0.0, -1, b0 ? *b0 : std::vector<double>() });
    std::vector<Cand> cands;
    for (size_t step = 0; step < targetM.size(); ++step) {
        const double keep = std::exp(-dts[step] / h.par.tau);
        const Mask bg = background ? (*background)[step] : (Mask)0;
        cands.clear();
        for (int si = 0; si < (int)states.size(); ++si) {
            const State& st = states[(size_t)si];
            const int lastPick = st.link >= 0 ? links[(size_t)st.link].pick : -1;
            for (int v = 0; v < (int)vocab.size(); ++v) {
                const Emotion& e = emotion((Mask)(vocab[(size_t)v] | bg));
                double Mf = 0;
                for (size_t k = 0; k < e.P.size(); ++k) {
                    const double b = st.b.empty() ? e.P[k] : st.b[k];
                    Mf += (e.P[k] + (b - e.P[k]) * keep) * h.homes[k].feeling;
                }
                const double d = Mf - targetM[step];
                cands.push_back({ st.cost + d * d + (lastPick == v ? repeat : 0.0), si, v });
            }
        }
        const size_t n = std::min(cands.size(), (size_t)beam);
        std::partial_sort(cands.begin(), cands.begin() + (std::ptrdiff_t)n, cands.end(), [](const Cand& a, const Cand& b) { return a.cost < b.cost; });
        std::vector<State> next; next.reserve(n);
        for (size_t c = 0; c < n; ++c) {
            const Cand& cd = cands[c]; const State& st = states[(size_t)cd.state];
            const Emotion& e = emotion((Mask)(vocab[(size_t)cd.pick] | bg));
            State ns; ns.cost = cd.cost; ns.b.resize(e.P.size());
            for (size_t k = 0; k < e.P.size(); ++k) { const double b = st.b.empty() ? e.P[k] : st.b[k]; ns.b[k] = e.P[k] + (b - e.P[k]) * keep; }
            links.push_back({ st.link, cd.pick }); ns.link = (int)links.size() - 1;
            next.push_back(std::move(ns));
        }
        states = std::move(next);
    }
    Composed out;
    if (states.empty()) return out;
    out.cost = states[0].cost;
    for (int l = states[0].link; l >= 0; l = links[(size_t)l].parent) out.picks.push_back(links[(size_t)l].pick);
    std::reverse(out.picks.begin(), out.picks.end());
    return out;
}

// Step 2 of composing backwards: the order stays, the durations move, because stretching a
// chord moves felt mood through e^(-dt/tau). times: n+1 chord edges in seconds, first and
// last fixed. Each edge is tried a quantum or two either way and kept if J falls.
inline double feltError(const std::vector<Emotion>& em, const std::vector<double>& times, const std::vector<Home>& homes, double tau,
                        const std::function<double(double)>& target, const std::vector<double>* b0) {
    std::vector<double> b; if (b0) b = *b0;
    double J = 0;
    for (size_t i = 0; i < em.size(); ++i) {
        if (b.empty()) b = em[i].P;
        const double keep = std::exp(-(times[i + 1] - times[i]) / tau);
        double Mf = 0;
        for (size_t k = 0; k < b.size(); ++k) { b[k] = em[i].P[k] + (b[k] - em[i].P[k]) * keep; Mf += b[k] * homes[k].feeling; }
        const double d = Mf - target((times[i] + times[i + 1]) * 0.5);
        J += d * d;
    }
    return J;
}
inline double stretchDurations(const Homes& h, const std::vector<Mask>& chords, std::vector<double>& times, const std::function<double(double)>& target,
                               const std::vector<double>* b0, double quantum, int passes = 3) {
    std::vector<Emotion> em; for (Mask m : chords) em.push_back(h.describe(m));
    double best = feltError(em, times, h.homes, h.par.tau, target, b0);
    for (int pass = 0; pass < passes; ++pass) {
        bool moved = false;
        for (size_t i = 1; i + 1 < times.size(); ++i) {
            const double was = times[i]; double keepAt = was;
            for (double d : { -2.0, -1.0, 1.0, 2.0 }) {
                const double t = was + d * quantum;
                if (t < times[i - 1] + quantum - 1e-9 || t > times[i + 1] - quantum + 1e-9) continue;
                times[i] = t;
                const double J = feltError(em, times, h.homes, h.par.tau, target, b0);
                if (J < best - 1e-12) { best = J; keepAt = t; moved = true; }
            }
            times[i] = keepAt;
        }
        if (!moved) break;
    }
    return best;
}

// The same degree, in the same octave of the scale, in another scale. Paper shows the same
// marks afterwards; the MIDI moves. An outside note keeps its distance from the degree below it.
inline int moveToScale(int pitch, const Scale& from, const Scale& to) {
    const int rel = ((pitch - from.root) % 12 + 12) % 12;
    const auto& a = scaleSteps(from.type); const auto& b = scaleSteps(to.type);
    int d = 0; for (int i = 0; i < 7; ++i) if (a[(size_t)i] <= rel) d = i;
    int shift = ((to.root - from.root) % 12 + 12) % 12; if (shift > 6) shift -= 12;
    return pitch - rel + shift + b[(size_t)d] + (rel - a[(size_t)d]);
}

inline int hitsPerBar(double U) { return 1 << std::clamp((int)std::lround((U - 0.85) / 0.38), 0, 3); }

// ── One-scale analysis: the tension clock (scale view) ───────────────────────
inline double clockAngle(int degree, bool isMinor) {   // degrees, 0 = up: i at 0, I opposite it
    return std::fmod(degree * 180.0 / 7.0 + (isMinor ? 0.0 : 180.0), 360.0);
}
struct PlainRoman { std::string label; Mask pcs; int degree; bool minor; };
inline std::vector<PlainRoman> plainRomans(const Scale& s) {
    static const char* up[7] = { "I", "II", "III", "IV", "V", "VI", "VII" };
    static const char* lo[7] = { "i", "ii", "iii", "iv", "v", "vi", "vii" };
    std::vector<PlainRoman> out;
    for (int i = 0; i < 7; ++i) {
        const int r = s.degree(i);
        out.push_back({ lo[i], (Mask)((1u << r) | (1u << ((r + 3) % 12)) | (1u << ((r + 7) % 12))), i, true });
        out.push_back({ up[i], (Mask)((1u << r) | (1u << ((r + 4) % 12)) | (1u << ((r + 7) % 12))), i, false });
    }
    return out;
}
struct ClockRings { double a = 0, b = 9, c = 0; };   // home-chord only / first outside note / scale only
inline ClockRings clockRings(const Scale& s, int size = 3) {
    const Tension T(makeProfile(s, false));
    const Mask home = s.triad(0), scale = s.mask();
    ClockRings r;
    for (int m = 1; m < 4095; ++m) {
        if (countBits((Mask)m) != size) continue;
        const double t = T((Mask)m);
        if ((m & ~home) == 0) r.a = std::max(r.a, t);
        if ((m & ~scale) == 0) r.c = std::max(r.c, t); else r.b = std::min(r.b, t);
    }
    return r;
}

// ── The two-home map ─────────────────────────────────────────────────────────
struct MapXY { double x, y; };
inline MapXY mapXY(double Ta, double Tb, bool isMajor, double D = 0.736, double ra = 0.0, double rb = 0.07) {
    const double da = Ta + ra, db = Tb + rb, x = (da * da - db * db + D * D) / (2 * D);
    const double y = std::sqrt(std::max(0.0, da * da - x * x));
    return { x, isMajor ? -y : y };
}

// ── Naming ───────────────────────────────────────────────────────────────────
// A pitch class as a scale degree: "3", "b7", "#5".
inline std::string degreeLabel(int pc, const Scale& s) {
    pc = ((pc % 12) + 12) % 12;
    for (int i = 0; i < 7; ++i) if (s.degree(i) == pc) return std::to_string(i + 1);
    // Outside the scale: the usual name counted from the tonic (b2 b3 #4 b6 b7), written
    // against that degree of this scale. So C in D major and in D harmonic minor is b7.
    static const int usual[12] = { 0, 1, 1, 2, 2, 3, 3, 4, 5, 5, 6, 6 };
    const int d = usual[((pc - s.root) % 12 + 12) % 12];
    const int diff = ((pc - s.degree(d) + 18) % 12) - 6;
    if (diff == 1) return "#" + std::to_string(d + 1);
    if (diff == -1) return "b" + std::to_string(d + 1);
    if (diff == 2) return "##" + std::to_string(d + 1);
    if (diff == -2) return "bb" + std::to_string(d + 1);
    return "?";
}
// A chord tone outside the scale, written against the degree it stands on:
// III of G# harmonic minor has F# as its fifth, on degree 7: b7.
inline std::string chordToneLabel(int pc, int degreeIndex, const Scale& s) {
    const int diff = ((pc - s.degree(degreeIndex) + 18) % 12) - 6;
    const std::string n = std::to_string(((degreeIndex % 7) + 7) % 7 + 1);
    return diff == 0 ? n : diff == 1 ? "#" + n : diff == -1 ? "b" + n : diff == 2 ? "##" + n : diff == -2 ? "bb" + n : degreeLabel(pc, s);
}
// Strict romans of the scale: a plain roman is 3 notes, outside notes in brackets
// ("v(b7)"), anything else is the closest plain roman plus changes ("VI + #4").
inline std::string romanOf(Mask pcs, const Scale& s, int bassPc = -1) {
    const int n = countBits(pcs);
    if (n == 0) return "";
    if (n == 1) { for (int p = 0; p < 12; ++p) if ((pcs >> p) & 1) return degreeLabel(p, s); }
    const std::vector<PlainRoman> plain = plainRomans(s);
    const Mask scale = s.mask();
    const PlainRoman* best = nullptr; int bestScore = -1000;
    for (const PlainRoman& r : plain) {
        const int common = countBits((Mask)(pcs & r.pcs));
        const int outside = countBits((Mask)(r.pcs & ~scale));
        int score = common * 10 - outside * 2;
        if (bassPc >= 0 && s.degree(r.degree) == bassPc) score += 3;
        if (score > bestScore) { bestScore = score; best = &r; }
    }
    if (!best || countBits((Mask)(pcs & best->pcs)) < 2) {
        std::string out;
        for (int p = 0; p < 12; ++p) if ((pcs >> p) & 1) { if (!out.empty()) out += " "; out += degreeLabel(p, s); }
        return "[" + out + "]";
    }
    std::string out = best->label;
    // Which third/fifth this triad really has, as written against the scale.
    if (n == 3 && pcs == best->pcs) {
        std::string bracket;
        const int root3 = s.degree(best->degree);
        const int tones[3] = { root3, (root3 + (best->minor ? 3 : 4)) % 12, (root3 + 7) % 12 };
        for (int t = 0; t < 3; ++t)
            if (!((scale >> tones[t]) & 1)) { if (!bracket.empty()) bracket += ","; bracket += chordToneLabel(tones[t], best->degree + 2 * t, s); }
        return bracket.empty() ? out : out + "(" + bracket + ")";
    }
    const int root = s.degree(best->degree), third = (root + (best->minor ? 3 : 4)) % 12, fifth = (root + 7) % 12;
    if (!((pcs >> root) & 1)) out += "no1";
    if (!((pcs >> third) & 1)) out += "no3";
    if (!((pcs >> fifth) & 1)) out += "no5";
    for (int p = 0; p < 12; ++p)
        if (((pcs >> p) & 1) && !((best->pcs >> p) & 1)) out += " + " + degreeLabel(p, s);
    return out;
}
inline bool hasMajorThird(Mask pcs, int root) { return (pcs >> ((root + 4) % 12)) & 1; }

} // namespace tonal
