// hotstuff_voicefit: what the tube really does, and how close it gets to a voice.
//   hotstuff_voicefit report                 default mouth vs. the Hillenbrand woman, formants and bandwidths
//   hotstuff_voicefit means <h95.csv> <out>  fit the mean man, woman, boy, girl
//   hotstuff_voicefit talkers <h95.csv> <out> [every]  fit each real talker (every Nth)
// Fits the anatomy (length, pharynx share, mouth width, palate, tongue) and one
// mouth shape per vowel to the talker's own F1 F2 F3. Physics on: Flanagan lips.
#include "VoiceFit.h"
#include "hotstuff/Phonemes.h"
#include "hotstuff/VoiceProfile.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#ifdef _OPENMP
#include <omp.h>
#endif
using namespace hotstuff; using namespace hotstuff_fit;

static const char* kVowels[12] = {"IY", "IH", "EY", "EH", "AE", "AA", "AO", "OW", "UH", "UW", "AH", "ER"};
static const char* kSampa[12]  = {"i", "I", "e", "E", "{", "A", "O", "o", "U", "u", "V", "3'"};
struct Voice { std::string id, type; float F[12][3] = {}; float f0 = 0; int n = 0; };

static TractConfig physicalConfig() { TractConfig c; c.lipRadiationModel = true; c.glottalReflection = 0.9; return c; }   // folds shut most of the time: a nearly closed end

static std::vector<Voice> loadCsv(const std::string& path, std::map<std::string, Voice>* meansOut) {
    std::ifstream f(path); std::string line; std::getline(f, line);
    std::map<std::string, Voice> by; std::map<std::string, std::array<std::array<double, 4>, 12>> sum;
    while (std::getline(f, line)) {
        std::stringstream ss(line); std::string c[8]; for (auto& x : c) std::getline(ss, x, ',');
        auto un = [](std::string s) { s.erase(std::remove(s.begin(), s.end(), '"'), s.end()); return s; };
        const std::string type = un(c[0]), spk = un(c[1]), vow = un(c[2]);
        int v = -1; for (int k = 0; k < 12; ++k) if (vow == kSampa[k]) v = k;
        if (v < 0) continue;
        Voice& V = by[spk]; V.id = spk; V.type = type;
        V.F[v][0] = std::stof(c[5]); V.F[v][1] = std::stof(c[6]); V.F[v][2] = std::stof(c[7]); V.f0 += std::stof(c[4]); ++V.n;
        auto& S = sum[type][v]; S[0] += V.F[v][0]; S[1] += V.F[v][1]; S[2] += V.F[v][2]; S[3] += 1;
    }
    std::vector<Voice> out;
    for (auto& kv : by) { kv.second.f0 /= std::max(1, kv.second.n); out.push_back(kv.second); }
    if (meansOut) for (auto& kv : sum) {
        Voice M; M.id = kv.first; M.type = kv.first; M.n = 12;
        for (int v = 0; v < 12; ++v) for (int k = 0; k < 3; ++k) M.F[v][k] = (float)(kv.second[v][k] / std::max(1.0, kv.second[v][3]));
        (*meansOut)[kv.first] = M;
    }
    return out;
}

static const int kArts[] = {JAW, TB_X, TB_Y, TIP_UP, TIP_FWD, LIP_ROUND, LIP_SPREAD, LIP_PROTRUDE, LIP_UPPER, LIP_LOWER};
// How far a vowel shape may leave its natural form, per articulator.
static double poseCost(const Pose& p, const Pose& p0) {
    double r = 0; for (int a : kArts) r += (p[a] - p0[a]) * (p[a] - p0[a]);
    return 0.25 * r;
}
struct Fitted { Pose pose{}; double err = 1e9; Meas m; };
static Fitted fitVowel(TubeMeter& tm, const Body& b, const float* tgt, const Pose& p0, const Pose& start, double step0, std::mt19937& rng, int restarts) {
    Fitted best; double bestC = 1e18;
    std::uniform_real_distribution<float> u(-1.f, 1.f);
    for (int r = 0; r <= restarts; ++r) {
        Pose p = start;
        if (r > 0) for (int a : kArts) p[a] = std::clamp(p[a] + 0.5f * u(rng), artMin(a), artMax(a));
        Meas m = tm.measure(p, b); double e = formantError(m, tgt), c = e + bandwidthCost(m) + poseCost(p, p0);
        for (double st = step0; st > 0.012; st *= 0.5) {
            bool moved = true; int guard = 0;
            while (moved && guard++ < 6) {
                moved = false;
                for (int a : kArts) for (float sg : {1.f, -1.f}) {
                    Pose q = p; q[a] = std::clamp(q[a] + sg * (float)st, artMin(a), artMax(a));
                    if (q[a] == p[a]) continue;
                    const Meas mq = tm.measure(q, b); const double eq = formantError(mq, tgt), cq = eq + bandwidthCost(mq) + poseCost(q, p0);
                    if (cq < c - 1e-3) { c = cq; e = eq; p = q; m = mq; moved = true; }
                }
            }
        }
        if (c < bestC || r == 0) { bestC = c; best.pose = p; best.err = e; best.m = m; }
    }
    return best;
}
struct Profile { Body body; Pose pose[12]; double err[12] = {}; double mean = 1e9, worst = 0; Meas m[12]; };

static std::vector<TubeMeter> g_tm;
static Profile evalBody(const Body& b, const Voice& v, const Profile* warm, double step0, int restarts, unsigned seed) {
    Profile P; P.body = b; double tot = 0, worst = 0;
#pragma omp parallel for schedule(dynamic) reduction(+:tot)
    for (int i = 0; i < 12; ++i) {
#ifdef _OPENMP
        TubeMeter& tm = g_tm[(size_t)omp_get_thread_num()];
#else
        TubeMeter& tm = g_tm[0];
#endif
        std::mt19937 rng(seed + (unsigned)i);
        const Pose& p0 = findPhoneme(kVowels[i])->pose;
        if (v.F[i][0] <= 0.f) { P.pose[i] = warm ? warm->pose[i] : p0; P.err[i] = 0; continue; }   // not measured in this voice
        const Fitted f = fitVowel(tm, b, v.F[i], p0, warm ? warm->pose[i] : p0, step0, rng, restarts);
        P.pose[i] = f.pose; P.err[i] = f.err; P.m[i] = f.m; tot += f.err;
    }
    for (int i = 0; i < 12; ++i) worst = std::max(worst, P.err[i]);
    int nv = 0; for (int i = 0; i < 12; ++i) nv += v.F[i][0] > 0.f;
    P.mean = tot / std::max(1, nv); P.worst = worst;
    return P;
}
static Profile fitVoice(const Voice& v, bool thorough) {
    // Start length from the voice's own formants against the adult-female means.
    static const float womanF3 = 2900.f; double f3 = 0; int nf3 = 0; for (int i = 0; i < 12; ++i) if (v.F[i][2] > 0.f) { f3 += v.F[i][2]; ++nf3; } f3 /= std::max(1, nf3);
    Body b; b.lengthCm = std::clamp((float)(14.0 * womanF3 / f3), 10.f, 20.f);
    Profile best = evalBody(b, v, nullptr, 0.2, thorough ? 2 : 0, 1);
    if (thorough) {      // several starting anatomies: a single start can settle in a poor one
        const float L0 = b.lengthCm;
        for (float dL : {-1.5f, -0.75f, 0.75f, 1.5f}) for (float pf : {0.5f, 0.55f, 0.62f}) {
            Body c = b; c.lengthCm = std::clamp(L0 + dL, 10.f, 20.f); c.pharynxFraction = pf;
            Profile t = evalBody(c, v, nullptr, 0.2, 1, 11);
            if (t.mean < best.mean) best = t;
        }
    }
    // Coordinate search on the anatomy, warm-started.
    struct Dim { float Body::* f; float lo, hi, step; };
    const Dim dims[] = {{&Body::lengthCm, 10.f, 20.f, 0.5f}, {&Body::pharynxFraction, .4f, .72f, .05f}, {&Body::mouthWidth, .7f, 1.5f, .1f}, {&Body::palateHeight, .75f, 1.3f, .08f}, {&Body::tongueSize, .85f, 1.15f, .05f}, {&Body::lipWidth, .8f, 1.25f, .1f}};
    for (int pass = 0; pass < (thorough ? 3 : 2); ++pass)
        for (const Dim& d : dims)
            for (float sg : {1.f, -1.f}) {
                for (int k = 0; k < 4; ++k) {
                    Body c = best.body; c.*d.f = std::clamp(c.*d.f + sg * d.step / (float)(pass + 1), d.lo, d.hi);
                    if (c.*d.f == best.body.*d.f) break;
                    Profile t = evalBody(c, v, &best, 0.05, 0, 2 + pass);
                    if (t.mean < best.mean - 0.01) best = t; else break;
                }
            }
    // Final polish with restarts from the best anatomy.
    Profile fin = evalBody(best.body, v, &best, 0.1, thorough ? 3 : 1, 77);
    return fin.mean < best.mean ? fin : best;
}
static void writeProfile(const std::string& path, const Voice& v, const Profile& P) {
    std::ofstream o(path);
    o << "# HotStuff voice profile: fitted by hotstuff_voicefit\nvoice " << v.id << "\nerror " << P.mean << "\n";
    o << "body length " << P.body.lengthCm << " pharynx " << P.body.pharynxFraction << " mouth " << P.body.mouthWidth << " palate " << P.body.palateHeight << " tongue " << P.body.tongueSize << " lips " << P.body.lipWidth << "\n";
    for (int i = 0; i < 12; ++i) { o << "pose " << kVowels[i]; for (int a = 0; a < ART_COUNT; ++a) o << " " << P.pose[i][a]; o << "\n"; }
}
static void printProfile(const Voice& v, const Profile& P) {
    std::printf("%s: %.2f%% mean formant error (%.1f%% accurate), worst vowel %.1f%%. Body len %.2f pharynx %.2f mouth %.2f palate %.2f tongue %.2f lips %.2f\n", v.id.c_str(), P.mean, 100 - P.mean, P.worst, P.body.lengthCm, P.body.pharynxFraction, P.body.mouthWidth, P.body.palateHeight, P.body.tongueSize, P.body.lipWidth);
    for (int i = 0; i < 12; ++i)
        std::printf("   %-3s got %5.0f %5.0f %5.0f  want %5.0f %5.0f %5.0f  err %4.1f  B %3.0f %3.0f %3.0f %3.0f\n", kVowels[i], P.m[i].F[0], P.m[i].F[1], P.m[i].F[2], v.F[i][0], v.F[i][1], v.F[i][2], P.err[i], P.m[i].B[0], P.m[i].B[1], P.m[i].B[2], P.m[i].B[3]);
}
int main(int argc, char** argv) {
    const std::string cmd = argc > 1 ? argv[1] : "report";
#ifdef _OPENMP
    g_tm.resize((size_t)omp_get_max_threads());
#else
    g_tm.resize(1);
#endif
    for (auto& t : g_tm) t.base = physicalConfig();
    if (cmd == "report" && argc > 2) {
        std::map<std::string, Voice> means; loadCsv(argv[2], &means);
        TractConfig c; Body b; TubeMeter tm; tm.base = c; Voice& w = means["w"]; double tot = 0;
        for (int i = 0; i < 12; ++i) { const Meas m = tm.measure(findPhoneme(kVowels[i])->pose, b); const double e = formantError(m, w.F[i]); tot += e; std::printf("%-3s %5.0f %5.0f %5.0f want %5.0f %5.0f %5.0f err %4.1f  B %3.0f %3.0f %3.0f %3.0f\n", kVowels[i], m.F[0], m.F[1], m.F[2], w.F[i][0], w.F[i][1], w.F[i][2], e, m.B[0], m.B[1], m.B[2], m.B[3]); }
        std::printf("default mouth against the mean woman: %.1f%%\n", tot / 12);
    } else if (cmd == "means") {
        std::map<std::string, Voice> means; loadCsv(argv[2], &means);
        for (auto& kv : means) {
            auto t0 = std::chrono::steady_clock::now();
            const Profile P = fitVoice(kv.second, true); printProfile(kv.second, P);
            std::printf("   (%.0f s)\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); std::fflush(stdout);
            writeProfile(std::string(argv[3]) + "/mean_" + kv.first + ".voice", kv.second, P);
        }
    } else if (cmd == "one") {            // one <csv> <out.voice>: every row is this voice
        std::vector<Voice> vs = loadCsv(argv[2], nullptr);
        const Profile P = fitVoice(vs[0], true); printProfile(vs[0], P); writeProfile(argv[3], vs[0], P);
    } else if (cmd == "codebook") {       // codebook <voice> <out.bin> [count]: mouth shapes near the fitted vowels -> formants
        std::string err; auto prof = loadVoiceProfile(argv[2], &err);
        if (!prof) { std::printf("%s\n", err.c_str()); return 1; }
        const int N = argc > 4 ? std::atoi(argv[4]) : 30000;
        std::vector<std::array<float, 3 + ART_COUNT>> rows((size_t)N); std::vector<char> ok((size_t)N, 0);
        std::vector<Pose> vp; for (auto& kv : prof->poses) vp.push_back(kv.second);
#pragma omp parallel for schedule(dynamic, 64)
        for (int i = 0; i < N; ++i) {
#ifdef _OPENMP
            TubeMeter& tm = g_tm[(size_t)omp_get_thread_num()];
#else
            TubeMeter& tm = g_tm[0];
#endif
            std::mt19937 rng((unsigned)i * 2654435761u + 5); std::gamma_distribution<float> g(0.3f, 1.f); std::normal_distribution<float> n(0.f, 0.10f);
            Pose p{}; float sum = 0.f; std::vector<float> w(vp.size());
            for (auto& x : w) { x = g(rng); sum += x; }
            for (size_t k = 0; k < vp.size(); ++k) for (int a = 0; a < ART_COUNT; ++a) p[a] += w[k] / std::max(sum, 1e-6f) * vp[k][a];
            for (int a : kArts) p[a] = std::clamp(p[a] + n(rng), artMin(a), artMax(a));
            const Meas m = tm.measure(p, prof->body);
            if (m.n < 3 || m.B[0] > 400 || m.B[1] > 450 || m.B[2] > 500) continue;
            auto& r = rows[(size_t)i]; r[0] = m.F[0]; r[1] = m.F[1]; r[2] = m.F[2]; for (int a = 0; a < ART_COUNT; ++a) r[3 + (size_t)a] = p[a];
            ok[(size_t)i] = 1;
        }
        std::ofstream o(argv[3], std::ios::binary); int kept = 0;
        for (int i = 0; i < N; ++i) if (ok[(size_t)i]) { o.write((const char*)rows[(size_t)i].data(), sizeof(rows[0])); ++kept; }
        std::printf("codebook: %d shapes kept of %d\n", kept, N);
    } else if (cmd == "talkers") {
        std::vector<Voice> vs = loadCsv(argv[2], nullptr); const int every = argc > 4 ? std::atoi(argv[4]) : 1;
        std::ofstream sum(std::string(argv[3]) + "/talkers.csv");
        sum << "id,type,f0,mean_err,worst,length,pharynx,mouth,palate,tongue,lips\n";
        for (size_t i = 0; i < vs.size(); i += (size_t)every) {
            if (argc > 5 && (std::string(",") + argv[5] + ",").find("," + vs[i].id + ",") == std::string::npos) continue;
            const Profile P = fitVoice(vs[i], argc > 5);
            sum << vs[i].id << "," << vs[i].type << "," << vs[i].f0 << "," << P.mean << "," << P.worst << "," << P.body.lengthCm << "," << P.body.pharynxFraction << "," << P.body.mouthWidth << "," << P.body.palateHeight << "," << P.body.tongueSize << "," << P.body.lipWidth << "\n"; sum.flush();
            std::printf("talker %s (%s, f0 %.0f): %.2f%%, worst vowel %.1f%%, length %.1f\n", vs[i].id.c_str(), vs[i].type.c_str(), vs[i].f0, P.mean, P.worst, P.body.lengthCm); std::fflush(stdout);
        }
    }
}
