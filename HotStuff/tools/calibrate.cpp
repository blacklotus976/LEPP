// calibrate: physics search that places each vowel pose so the default female
// body's tube resonances land on the Hillenbrand (1995) female means.
// Nelder-Mead over the vowel's free articulators, starting from the
// hand-placed phonetic guess, with a small pull back toward that guess so
// the result stays an anatomically sensible pose. Prints table rows to paste
// into core/src/Phonemes.cpp. Nothing here is learned from audio.
#include "hotstuff/Tract.h"
#include "hotstuff/Geometry.h"
#include "hotstuff/Analysis.h"
#include "hotstuff/Phonemes.h"
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <functional>
#include <string>
using namespace hotstuff;

static const char* kMap[][2] = {{"IY","i"},{"IH","I"},{"EY","e"},{"EH","E"},{"AE","ae"},{"AA","a"},
    {"AO","O"},{"OW","o"},{"UH","U"},{"UW","u"},{"AH","V"},{"ER","er"}};
static const int kFree[] = {JAW, TB_X, TB_Y, LIP_ROUND, LIP_SPREAD, LIP_PROTRUDE, TIP_UP, TIP_FWD};

int main(int argc, char** argv) {
    Mode mode = (argc > 1 && argv[1][0] == 'A') ? Mode::A_Mouth : Mode::B_FullTract;
    // "wide": free all 8 articulators for every vowel, a weaker pull toward the
    // starting pose, and restarts -- for re-placing the table after the tube
    // physics changed (the starting poses were tuned to the old tube).
    const bool wide = argc > 2 && std::string(argv[2]) == "wide";
    const double pull = wide ? 0.01 : 0.04;
    // "only=XX": calibrate one vowel. "maxjaw=v": an anatomical ceiling on the
    // jaw (a search free to open it found /i/ with the jaw wide open -- right
    // formants, wrong mouth, and the jaw experiment test rightly failed it).
    std::string only; double maxJaw = 9.0; bool noTip = false; double tbxMin = -9.0;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a.rfind("only=", 0) == 0) only = a.substr(5);
        if (a.rfind("maxjaw=", 0) == 0) maxJaw = std::stod(a.substr(7));
        if (a == "notip") noTip = true;
        if (a.rfind("tbxmin=", 0) == 0) tbxMin = std::stod(a.substr(7));   // front vowels: the tongue body stays forward     // tongue tip stays where the start pose has it
    }
    // "len=14.0": body length; "accurate": exact length + piriform pockets on.
    double bodyLen = 0, pharynxFrac = 0; bool accurate = false;
    for (int i = 2; i < argc; ++i) { std::string a = argv[i];
        if (a.rfind("len=", 0) == 0) bodyLen = std::stod(a.substr(4));
        if (a == "accurate") accurate = true;
        if (a.rfind("pf=", 0) == 0) pharynxFrac = std::stod(a.substr(3)); }
    Body body; Geometry geo;
    if (bodyLen > 0) body.lengthCm = (float)bodyLen;
    if (pharynxFrac > 0) body.pharynxFraction = (float)pharynxFrac;
    TractConfig cfg; cfg.lengthCm = body.lengthCm; cfg.oralStartFraction = body.pharynxFraction;
    if (accurate) { cfg.fractionalLength = true; cfg.piriform = true; }
    Tract t; t.configure(cfg);
    for (auto& m : kMap) {
        if (!only.empty() && only != m[0]) continue;
        // Front vowels are closed-jaw vowels: never let the search open the jaw
        // to fake their formants (the jaw-opening experiment test catches that).
        const std::string vname = m[0];
        const double jawCap = (wide && (vname == "IY" || vname == "IH" || vname == "EY")) ? std::min(maxJaw, 0.4) : maxJaw;
        const PhonemeDef* ph = findPhoneme(m[0]);
        const VowelRef* ref = findVowelRef(m[1]);
        Pose p0 = ph->pose;
        int nf = (!noTip && (wide || std::string(m[0]) == "ER")) ? 8 : 6;
        auto cost = [&](const std::vector<double>& x) {
            Pose p = p0;
            double pen = 0;
            for (int i = 0; i < nf; ++i) {
                int a = kFree[i];
                double v = std::clamp(x[i], a == TB_X ? std::max(tbxMin, (double)artMin(a)) : (double)artMin(a), a == JAW ? std::min(jawCap, (double)artMax(a)) : (double)artMax(a));
                pen += (x[i] - v) * (x[i] - v) * 100;
                p[a] = (float)v;
                pen += pull * (v - p0[a]) * (v - p0[a]);
            }
            MouthShape ms; geo.compute(p, body, t.sections(), (float)t.dx(), ms);
            auto f = mode == Mode::A_Mouth ? envelopeFormants(cfg, mode, ms.area, ms.velumArea) : tractFormants(cfg, mode, ms.area, ms.velumArea, 3);
            if (f.size() < 3) return 1e3 + pen;
            double d1 = hzToBark(f[0]) - hzToBark(ref->f1), d2 = hzToBark(f[1]) - hzToBark(ref->f2), d3 = hzToBark(f[2]) - hzToBark(ref->f3);
            // Perceptual margin: the vowel must be heard as itself (Bark-nearest
            // reference), by at least 0.4 Bark over any other vowel.
            double dT = 0, dO = 1e9;
            for (auto& r : hillenbrandFemale()) {
                double e1 = hzToBark(f[0]) - hzToBark(r.f1), e2 = hzToBark(f[1]) - hzToBark(r.f2), e3 = hzToBark(f[2]) - hzToBark(r.f3);
                double d = std::sqrt(e1 * e1 + e2 * e2 + 0.3 * e3 * e3);
                if (&r == ref) dT = d; else dO = std::min(dO, d);
            }
            double margin = std::max(0.0, dT - dO + 0.4);
            return d1 * d1 * 2 + d2 * d2 + 0.4 * d3 * d3 + 8 * margin * margin + pen;
        };
        // Nelder-Mead
        int n = nf;
        std::vector<std::vector<double>> s(n + 1, std::vector<double>(n));
        for (int i = 0; i < n; ++i) s[0][i] = p0[kFree[i]];
        std::vector<double> fv(n + 1);
        for (int restart = 0; restart < (wide ? 4 : 1); ++restart) {
        if (restart > 0) { int b0 = int(std::min_element(fv.begin(), fv.end()) - fv.begin()); s[0] = s[b0]; }
        const double step = restart == 0 ? 0.25 : (restart % 2 ? 0.5 : -0.35);
        for (int k = 1; k <= n; ++k) { s[k] = s[0]; s[k][k - 1] += step; }
        for (int k = 0; k <= n; ++k) fv[k] = cost(s[k]);
        for (int it = 0; it < (wide ? 700 : 400); ++it) {
            std::vector<int> idx(n + 1); for (int k = 0; k <= n; ++k) idx[k] = k;
            std::sort(idx.begin(), idx.end(), [&](int a, int b) { return fv[a] < fv[b]; });
            auto S = s; auto F = fv; for (int k = 0; k <= n; ++k) { s[k] = S[idx[k]]; fv[k] = F[idx[k]]; }
            std::vector<double> c(n, 0); for (int k = 0; k < n; ++k) for (int i = 0; i < n; ++i) c[i] += s[k][i] / n;
            auto lerp = [&](double a) { std::vector<double> r(n); for (int i = 0; i < n; ++i) r[i] = c[i] + a * (s[n][i] - c[i]); return r; };
            auto xr = lerp(-1); double fr = cost(xr);
            if (fr < fv[0]) { auto xe = lerp(-2); double fe = cost(xe); if (fe < fr) { s[n] = xe; fv[n] = fe; } else { s[n] = xr; fv[n] = fr; } }
            else if (fr < fv[n - 1]) { s[n] = xr; fv[n] = fr; }
            else { auto xc = lerp(0.5); double fc = cost(xc);
                   if (fc < fv[n]) { s[n] = xc; fv[n] = fc; }
                   else for (int k = 1; k <= n; ++k) { for (int i = 0; i < n; ++i) s[k][i] = s[0][i] + 0.5 * (s[k][i] - s[0][i]); fv[k] = cost(s[k]); } }
        }
        }
        int b = int(std::min_element(fv.begin(), fv.end()) - fv.begin());
        Pose p = p0; for (int i = 0; i < nf; ++i) p[kFree[i]] = (float)std::clamp(s[b][i], kFree[i] == TB_X ? std::max(tbxMin, (double)artMin(TB_X)) : (double)artMin(kFree[i]), kFree[i] == JAW ? std::min(jawCap, (double)artMax(JAW)) : (double)artMax(kFree[i]));
        MouthShape ms; geo.compute(p, body, t.sections(), (float)t.dx(), ms);
        auto f = mode == Mode::A_Mouth ? envelopeFormants(cfg, mode, ms.area, ms.velumArea) : tractFormants(cfg, mode, ms.area, ms.velumArea, 3);
        if (f.size() < 3) f.resize(3, 0.f);
        auto v = classifyVowel(f[0], f[1], f[2]);
        std::fprintf(stderr, "%-3s target %4.0f %4.0f %4.0f  got %4.0f %4.0f %4.0f  -> /%s/ %s\n", m[0], ref->f1, ref->f2, ref->f3, f[0], f[1], f.size() > 2 ? f[2] : 0, v->sym, v == ref ? "ok" : "MISS");
        const bool a_ = mode == Mode::A_Mouth;
        std::printf(a_ ? "    {\"%s\", Pose{" : "    {\"%s\", PKind::Vowel, POSE(", m[0]);
        for (int a = 0; a < ART_COUNT; ++a) std::printf("%s%.3ff", a ? ", " : "", p[a]);
        std::printf(a_ ? "}},\n" : "), ALL, true, nullptr, -1, 0, 0, 0},\n");
    }
}
