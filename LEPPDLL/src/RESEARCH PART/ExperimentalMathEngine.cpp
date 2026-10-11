//TODO SYnTEHSIS GAIN PER TOTAL NYQUIST WAVES TODO LATER
#include "ExperimentalMathEngine.h"
#include <cmath>
#include <algorithm>
#include <numeric>
#include <iostream>
#include <fstream>
#include <future>
#include <thread>
#include <random>
#include <nlohmann/json.hpp>
#include "Config.h"
#include "ENGINES_PARAMS.h"

using json = nlohmann::json;

#define DEBUG_PARSER 0
static constexpr int ENV_TABLE_STEPS = 512;  // time-axis resolution for pre-baked envelope


static std::complex<double> parseComplex(const std::string& s) {
    std::string t = s;
    t.erase(std::remove_if(t.begin(), t.end(), ::isspace), t.end());
    if (t.empty()) return {1.0, 0.0};

    // separate into real and imag parts
    double r = 0.0, im = 0.0;
    size_t iPos = t.find('i');
    if (iPos == std::string::npos) { // pure real
        return {std::stod(t), 0.0};
    }

    // handle imaginary only, e.g., "3i", "-2.5i", "i" alone
    if (iPos == 0 || (iPos == 1 && (t[0] == '+' || t[0] == '-'))) {
        std::string imPart = t.substr(0, iPos);
        if (imPart.empty() || imPart == "+" || imPart == "-") imPart += '1';
        return {0.0, std::stod(imPart)};
    }

    // find the last +/- before 'i' that separates real and imag
    size_t split = iPos;
    while (split > 0 && t[split-1] != '+' && t[split-1] != '-') --split;

    if (split > 0) {
        std::string realPart = t.substr(0, split);
        r = std::stod(realPart);
    }
    std::string imPart = t.substr(split, iPos - split);
    if (imPart.empty() || imPart == "+" || imPart == "-") imPart += '1';
    im = std::stod(imPart);
    return {r, im};
}


// ─── constructor / destructor ─────────────────────────────────────────────────
ExperimentalMathEngine::ExperimentalMathEngine()  {}
ExperimentalMathEngine::~ExperimentalMathEngine() { shutdown(); }

// ─── frequency helpers ────────────────────────────────────────────────────────
double ExperimentalMathEngine::midiToFreq(int midi) {
    return 440.0 * std::pow(2.0, (midi - 69) / 12.0);
}

int ExperimentalMathEngine::noteNameToMidi(const std::string& name) const {
    std::string clean = name;
    if (clean.rfind("note_", 0) == 0) clean = clean.substr(5);
    if (clean.empty()) return 60;
    char p = (char)std::toupper((unsigned char)clean[0]);
    int pc = 0;
    switch (p) {
        case 'C': pc =  0; break; case 'D': pc =  2; break;
        case 'E': pc =  4; break; case 'F': pc =  5; break;
        case 'G': pc =  7; break; case 'A': pc =  9; break;
        case 'B': pc = 11; break; default: return 60;
    }
    size_t idx = 1;
    if (clean.size() > idx && clean[idx] == '#') { ++pc; ++idx; }
    else if (clean.size() > idx && clean[idx] == 'b') { --pc; ++idx; }
    int oct = 4;
    try { if (idx < clean.size()) oct = std::stoi(clean.substr(idx)); } catch (...) {}
    return (oct + 1) * 12 + pc;
}

// ─── ADSR ─────────────────────────────────────────────────────────────────────
//  press phase  : 0 → 1 over attackSec, then 1 → sustainLev over decaySec,
//                 then hold sustainLev.
//  release phase: releaseAmp → 0 over releaseSec, starting from whatever level
//                 the envelope had at the moment of note-off (no discontinuity).
float ExperimentalMathEngine::adsr(float t, float releaseAmp, bool released,
                                   float att, float dec, float sus, float rel) const {
    if (!released) {
        if (t < att) return t / att;
        const float td = t - att;
        if (td < dec) return 1.0f - (1.0f - sus) * (td / dec);
        return sus;
    } else {
        if (t >= rel) return 0.0f;
        return releaseAmp * (1.0f - t / rel);
    }
}

// ─── matrix exponential (Taylor series, 20 terms) ────────────────────────────
//  Convergence for the scaled matrices we pass (norm typically ≪ 1) is fast;
//  20 terms gives double-precision accuracy for ‖A‖ < 5.
ExperimentalMathEngine::MatCx ExperimentalMathEngine::expm(const ExperimentalMathEngine::MatCx& A) const {
    const int n = (int)A.size();
    if (n == 0) return {};
    MatCx result(n, VecCx(n, 0.0));
    MatCx term  (n, VecCx(n, 0.0));
    for (int i = 0; i < n; ++i) result[i][i] = term[i][i] = 1.0;

    for (int k = 1; k <= 20; ++k) {
        MatCx next(n, VecCx(n, 0.0));
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j)
                for (int l = 0; l < n; ++l)
                    next[i][j] += term[i][l] * A[l][j];
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                term  [i][j] = next[i][j] / double(k);
                result[i][j] += term[i][j];
            }
    }
    return result;
}



// True track-coupled matrix derivative (no windowing).
// For each output harmonic k, uses k's own frequency to build exp(A*s_k),
// then takes row k dotted with ALL Km input amplitudes simultaneously.
void ExperimentalMathEngine::applyMatrixDerivInPlace(
        const MatCx& A, const std::vector<double>& freqs,
        std::vector<std::complex<double>>& C, bool preservePhase) const {
    const int Km = (int)A.size();
    const int K  = (int)C.size();
    if (Km == 0 || K == 0) return;

    std::vector<double> oldPhases;
    if (preservePhase) {
        oldPhases.resize(K);
        for (int i = 0; i < K; ++i) oldPhases[i] = std::arg(C[i]);
    }

    const auto oldC = C;                         // snapshot before mixing
    const int Keff  = std::min(Km, K);           // how many harmonics get coupled

    for (int k = 0; k < Keff; ++k) {
        double omega_k = 2.0 * M_PI * (k < (int)freqs.size() ? freqs[k] : (k+1)*440.0);
        omega_k = std::max(omega_k, 1.0);
        std::complex<double> s_k(std::log(omega_k), M_PI / 2.0);

        // B_k = A * s_k * matrixScale  (scalar multiply each element)
        MatCx B(Km, VecCx(Km));
        for (int p = 0; p < Km; ++p)
            for (int q = 0; q < Km; ++q) {
                auto b = A[p][q] * s_k * (double)matrixScale;
                B[p][q] = {std::clamp(b.real(), -4.0, 4.0), b.imag()};
            }
        MatCx M = expm(B);

        // ca[k] = row_k(M) · oldC[:Km]
        std::complex<double> cval(0);
        for (int j = 0; j < Keff; ++j)
            cval += M[k][j] * oldC[j];
        C[k] = cval;
    }
    // harmonics beyond the matrix size are zeroed
    for (int k = Keff; k < K; ++k) C[k] = {0.0, 0.0};

    // peak-normalise then apply synthesis gain
    double Mv = 0.0;
    for (int k = 0; k < K; ++k) Mv = std::max(Mv, std::abs(C[k]));
    if (Mv > 0.0)
        for (int k = 0; k < K; ++k) C[k] /= Mv;
    for (int k = 0; k < K; ++k) C[k] *= synthesisGain;

    if (preservePhase)
        for (int k = 0; k < K; ++k)
            C[k] = std::polar(std::abs(C[k]), oldPhases[k]);
}

// ─── precompute per-voice harmonic weights ────────────────────────────────────
//
//  Called once per noteOn.  Fills voice.harmAmps  (amplitude per harmonic k)
//  and voice.harmPhOff (constant phase offset per harmonic k).
//
//  Normalisation: amplitudes are divided by their L1 norm so the theoretical
//  worst-case peak (all sines coincide) = 1.  In practice peaks are much lower
//  because harmonics are incoherent in phase after a few cycles.

// ─── Scalar expression parser (used for per‑harmonic ADSR) ───────────────

struct ScalarExprNode {
    virtual ~ScalarExprNode() = default;
    virtual double eval(double k, double t,
                        double A, double D, double S, double R,
                        double total_waves, double f,
                        double released, double t_rel) const = 0;
};

struct ScalarNumNode : ScalarExprNode {
    double val;
    explicit ScalarNumNode(double v) : val(v) {}
    double eval(double,double,double,double,double,double,
            double,double,double,double) const override { return val; }
};

struct ScalarVarNode : ScalarExprNode {
    std::string name;
    explicit ScalarVarNode(const std::string& n) : name(n) {}
    double eval(double k, double t, double A, double D, double S, double R,
                double total_waves, double f,
                double released, double t_rel) const override {
        if (name == "k")           return k;
        if (name == "t")           return t;
        if (name == "A")           return A;
        if (name == "D")           return D;
        if (name == "S")           return S;
        if (name == "R")           return R;
        if (name == "total_waves") return total_waves;
        if (name == "f")           return f;
        if (name == "released")    return released;
        if (name == "t_rel")       return t_rel;
        throw std::runtime_error("Unknown scalar variable: " + name);
    }
};

struct ScalarBinaryNode : ScalarExprNode {
    char op;
    std::unique_ptr<ScalarExprNode> left, right;
    ScalarBinaryNode(char o, std::unique_ptr<ScalarExprNode> l,
                     std::unique_ptr<ScalarExprNode> r)
        : op(o), left(std::move(l)), right(std::move(r)) {}
    double eval(double k, double t, double A, double D, double S, double R,
                double total_waves, double f,
                double released, double t_rel) const override {
        double L  = left->eval(k,t,A,D,S,R,total_waves,f,released,t_rel);
        double Rv = right->eval(k,t,A,D,S,R,total_waves,f,released,t_rel);
        switch (op) {
            case '+': return L + Rv;
            case '-': return L - Rv;
            case '*': return L * Rv;
            case '/': return L / Rv;
            default: throw std::runtime_error("Unknown scalar op");
        }
    }
};


struct ScalarUnaryNode : ScalarExprNode {
    char op;
    std::unique_ptr<ScalarExprNode> child;
    ScalarUnaryNode(char o, std::unique_ptr<ScalarExprNode> c)
        : op(o), child(std::move(c)) {}
    double eval(double k, double t, double A, double D, double S, double R,
                double total_waves, double f,
                double released, double t_rel) const override {
        double v = child->eval(k,t,A,D,S,R,total_waves,f,released,t_rel);
        if (op == '-') return -v;
        return v;
    }
};

struct ScalarFuncNode : ScalarExprNode {
    std::string func;
    std::unique_ptr<ScalarExprNode> arg;
    ScalarFuncNode(const std::string& f, std::unique_ptr<ScalarExprNode> a)
        : func(f), arg(std::move(a)) {}
    double eval(double k, double t, double A, double D, double S, double R,
                double total_waves, double f,
                double released, double t_rel) const override {
        double v = arg->eval(k,t,A,D,S,R,total_waves,f,released,t_rel);
        if (func == "exp") return std::exp(v);
        if (func == "log") return std::log(v);
        if (func == "sin") return std::sin(v);
        if (func == "cos") return std::cos(v);
        throw std::runtime_error("Unknown scalar function: " + func);
    }
};

class ScalarExprParser {
    std::string s;
    size_t pos = 0;
    int totalWavesCap = 128; // just for completeness, not used directly
public:
    ScalarExprParser(const std::string& str) {
        s = str;
        s.erase(std::remove_if(s.begin(), s.end(), ::isspace), s.end());
    }
    std::unique_ptr<ScalarExprNode> parse() {
        auto ast = expression();
        if (pos != s.size()) std::cerr << "[ScalarParser] trailing characters\n";
        return ast;
    }
private:
    std::unique_ptr<ScalarExprNode> expression() {
        auto left = term();
        while (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) {
            char op = s[pos++];
            auto right = term();
            left = std::make_unique<ScalarBinaryNode>(op, std::move(left), std::move(right));
        }
        return left;
    }
    std::unique_ptr<ScalarExprNode> term() {
        auto left = factor();
        while (pos < s.size() && (s[pos] == '*' || s[pos] == '/')) {
            char op = s[pos++];
            auto right = factor();
            left = std::make_unique<ScalarBinaryNode>(op, std::move(left), std::move(right));
        }
        return left;
    }
    std::unique_ptr<ScalarExprNode> factor() {
        if (pos >= s.size()) throw std::runtime_error("Unexpected end");
        if (s[pos] == '+' || s[pos] == '-') {
            char op = s[pos++];
            auto child = factor();
            if (op == '-') return std::make_unique<ScalarUnaryNode>(op, std::move(child));
            return child;
        }
        if (s[pos] == '(') {
            pos++;
            auto inside = expression();
            if (pos >= s.size() || s[pos] != ')') throw std::runtime_error("Expected ')'");
            pos++;
            return inside;
        }
        if (pos+3 <= s.size()) {
            std::string prefix = s.substr(pos,3);
            if (prefix=="exp" || prefix=="log" || prefix=="sin" || prefix=="cos") {
                pos+=3;
                if (pos>=s.size() || s[pos]!='(') throw std::runtime_error("Expected '('");
                pos++;
                auto arg = expression();
                if (pos>=s.size() || s[pos]!=')') throw std::runtime_error("Expected ')'");
                pos++;
                return std::make_unique<ScalarFuncNode>(prefix, std::move(arg));
            }
        }
        if (std::isalpha(s[pos]) || s[pos]=='_') {
            std::string var;
            while (pos < s.size() && (std::isalnum(s[pos]) || s[pos]=='_')) var += s[pos++];
            return std::make_unique<ScalarVarNode>(var);
        }
        size_t start = pos;
        if (s[pos]=='+' || s[pos]=='-') pos++;
        while (pos < s.size() && (isdigit(s[pos]) || s[pos]=='.')) pos++;
        if (pos < s.size() && s[pos]=='i') pos++; // ignore imaginary
        return std::make_unique<ScalarNumNode>(std::stod(s.substr(start, pos-start)));
    }
};


// ----- Harmonic expression implementations -------------------------------
std::complex<double> HarmonicVariableNode::eval(const HarmonicContext& ctx) const {
    if (name == "k")           return std::complex<double>(double(ctx.k), 0.0);
    if (name == "n")           return std::complex<double>(ctx.n, 0.0);
    if (name == "f0")          return std::complex<double>(ctx.f0, 0.0);
    if (name == "total_waves") return std::complex<double>(double(ctx.total_waves), 0.0);
    throw std::runtime_error("Unknown harmonic variable: " + name);
}

HarmonicBinaryNode::HarmonicBinaryNode(char o,
                                       std::unique_ptr<HarmonicASTNode> l,
                                       std::unique_ptr<HarmonicASTNode> r)
    : op(o), left(std::move(l)), right(std::move(r)) {}

std::complex<double> HarmonicBinaryNode::eval(const HarmonicContext& ctx) const {
    auto L = left->eval(ctx);
    auto R = right->eval(ctx);
    switch (op) {
        case '+': return L + R;
        case '-': return L - R;
        case '*': return L * R;
        case '/': return L / R;
        default: throw std::runtime_error("Unknown op");
    }
}

HarmonicUnaryNode::HarmonicUnaryNode(char o, std::unique_ptr<HarmonicASTNode> c)
    : op(o), child(std::move(c)) {}

std::complex<double> HarmonicUnaryNode::eval(const HarmonicContext& ctx) const {
    auto v = child->eval(ctx);
    return op == '-' ? -v : v;
}

HarmonicFuncNode::HarmonicFuncNode(const std::string& f,
                                   std::unique_ptr<HarmonicASTNode> a)
    : func(f), arg(std::move(a)) {}

std::complex<double> HarmonicFuncNode::eval(const HarmonicContext& ctx) const {
    auto v = arg->eval(ctx);
    if (func == "exp") return std::exp(v);
    if (func == "log") return std::log(v);
    if (func == "sin") return std::sin(v);
    if (func == "cos") return std::cos(v);
    throw std::runtime_error("Unknown function: " + func);
}

HarmonicExprParser::HarmonicExprParser(const std::string& str) {
    s = str;
    s.erase(std::remove_if(s.begin(), s.end(), ::isspace), s.end());
}

std::unique_ptr<HarmonicASTNode> HarmonicExprParser::parse() {
    auto ast = expression();
    if (pos != s.size())
        std::cerr << "[HarmonicParser] trailing characters at " << pos << std::endl;
    return ast;
}

std::unique_ptr<HarmonicASTNode> HarmonicExprParser::expression() {
    auto left = term();
    while (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) {
        char op = s[pos++];
        auto right = term();
        left = std::make_unique<HarmonicBinaryNode>(op, std::move(left), std::move(right));
    }
    return left;
}

std::unique_ptr<HarmonicASTNode> HarmonicExprParser::term() {
    auto left = factor();
    while (pos < s.size() && (s[pos] == '*' || s[pos] == '/')) {
        char op = s[pos++];
        auto right = factor();
        left = std::make_unique<HarmonicBinaryNode>(op, std::move(left), std::move(right));
    }
    return left;
}

std::unique_ptr<HarmonicASTNode> HarmonicExprParser::factor() {
    if (pos >= s.size()) throw std::runtime_error("Unexpected end");
    if (s[pos] == '+' || s[pos] == '-') {
        char op = s[pos++];
        auto child = factor();
        if (op == '-')
            return std::make_unique<HarmonicUnaryNode>(op, std::move(child));
        else
            return child;
    }
    if (pos+3 <= s.size()) {
        std::string prefix = s.substr(pos, 3);
        if (prefix == "exp" || prefix == "log" || prefix == "sin" || prefix == "cos") {
            pos += 3;
            if (pos >= s.size() || s[pos] != '(') throw std::runtime_error("Expected '('");
            pos++;
            auto arg = expression();
            if (pos >= s.size() || s[pos] != ')') throw std::runtime_error("Expected ')'");
            pos++;
            return std::make_unique<HarmonicFuncNode>(prefix, std::move(arg));
        }
    }
    if (s[pos] == '(') {
        pos++;
        auto inside = expression();
        if (pos >= s.size() || s[pos] != ')') throw std::runtime_error("Expected ')'");
        pos++;
        return inside;
    }
    if (std::isalpha(s[pos]) || s[pos] == '_') {
        std::string var;
        while (pos < s.size() && (std::isalnum(s[pos]) || s[pos] == '_')) var += s[pos++];
        return std::make_unique<HarmonicVariableNode>(var);
    }
    std::string numStr = readComplexNumber();
    auto c = parseComplex(numStr);
    return std::make_unique<HarmonicScalarNode>(c);
}

std::string HarmonicExprParser::readComplexNumber() {
    size_t start = pos;
    if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) pos++;
    while (pos < s.size() && (isdigit(s[pos]) || s[pos] == '.')) pos++;
    if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) {
        if (pos+1 < s.size() && isdigit(s[pos+1])) {
            pos++;
            while (pos < s.size() && isdigit(s[pos])) pos++;
            if (pos < s.size() && s[pos] == 'i') pos++;
        }
    } else if (pos < s.size() && s[pos] == 'i') {
        pos++;
    }
    return s.substr(start, pos - start);
}




//
void ExperimentalMathEngine::prepareVoiceHarmonics(Voice& v) {
    const double f0 = v.freq;
    const double nyquist = SAMPLE_RATE / 2.0;

    // maximum harmonic that stays below Nyquist
    int maxHarm = respectNyquist ? int(nyquist / f0) - 1 : totalWaves;
    if (maxHarm < 1) maxHarm = 1;
    int actualWaves = totalWaves;
    if (compiledTotalWavesExpr) {
        double dynamic = compiledTotalWavesExpr->eval(0, 0, 0, 0, 0, 0, double(totalWaves), f0, 0.0, 0.0);
        actualWaves = std::max(1, (int)dynamic);
    }
    if (respectNyquist) {
        int maxHarm = int(nyquist / f0) - 1;
        if (maxHarm < 1) maxHarm = 1;
        actualWaves = std::min(actualWaves, maxHarm);
    }
#if DEBUG_PARSER
    std::cout << "[MathEngine] Note Freq: " << v.freq << " Hz | Waves: " << actualWaves << std::endl;
#endif

    v.numHarm = actualWaves;
    
    // resize harmonic arrays to exactly actualWaves
    v.harmPhases.assign(actualWaves, 0.0);
    v.harmAmps  .assign(actualWaves, 0.0f);
    v.harmPhOff .assign(actualWaves, 0.0f);


    // Build base array of size actualWaves (1/k)
    std::vector<std::complex<double>> cbase(actualWaves);

    if (compiledBaseSeries) {
        HarmonicContext ctx;
        ctx.f0 = f0;
        ctx.total_waves = actualWaves;
        for (int k = 0; k < actualWaves; ++k) {
            ctx.k = k;
            ctx.n = k + 1;
            cbase[k] = compiledBaseSeries->eval(ctx);
        }
    } else {
        for (int k = 0; k < actualWaves; ++k)
            cbase[k] = std::exp(-sawtoothK * std::log(double(k + 1)));
    }

    const int K = actualWaves;
    v.originalC = cbase;

    // per‑harmonic envelope init
    v.envTimes.assign(K, 0.0f);
    v.releaseAmps.assign(K, 0.0f);
    v.released.assign(K, false);

    // inharmonic frequencies (stretched partials)
    // const double stretch = stretchCoeff;
    // v.harmFreqs.resize(K);
    // for (int k = 0; k < K; ++k) {
    //     double r = (k + 1) / (double)K;
    //     v.harmFreqs[k] = f0 * (k + 1) * (1.0 + stretch * r * r);
    // }
    v.harmFreqs.resize(K);
    for (int k = 0; k < K; ++k) {
        double n = k + 1;                    // partial number (1 = fundamental)
        double stretch = stretchCoeff;
        v.harmFreqs[k] = f0 * n * std::sqrt(1.0 + stretch * n * n);
    }

#if DEBUG_PARSER
    std::cout << "First 5 partials: ";
    for (int k = 0; k < std::min(5, K); ++k) std::cout << v.harmFreqs[k] << " Hz ";
    std::cout << std::endl;
#endif


    // helper: normalise a real amplitude vector by its L1 norm in-place
    auto normaliseL1 = [&](std::vector<double>& amp) {
        double S = 0.0;
        for (double a : amp) S += std::fabs(a);
        if (S > 0.0)
            for (double& a : amp) a /= S;
    };

    // ─────────────────────────────────────────────────────────────────────────
    if (currentMode == SinSpectrum) {
        // Extract amplitudes
        // correct order
        std::vector<double> amp(K);
        for (int k = 0; k < K; ++k) amp[k] = std::abs(cbase[k]);
        double M = 0.0;
        for (double a : amp) M = std::max(M, std::fabs(a));
        if (M > 0.0)
            for (double& a : amp) a /= M;
        // now apply synthesis gain
        double sg = synthesisGain;
        for (double& a : amp) a *= sg;
        // then store
        for (int k = 0; k < K; ++k) {
            v.harmAmps[k]  = float(amp[k]);
            v.harmPhOff[k] = float(std::arg(cbase[k]));
        }
    } else if (currentMode == FractalD) {
        // Unified fractional derivative D^{fractalA}, fractalA = a + i b
        std::vector<double> amp(K);
        for (int k = 0; k < K; ++k) {
            const double omega = 2.0 * M_PI * double(k + 1) * f0;
            // (iω)^{a+ib} = ω^a * e^{-b π/2} * e^{i (a π/2 + b ln ω)}
            std::complex<double> factor = std::pow(std::complex<double>(0.0, omega), fractalA);
            std::complex<double> c = cbase[k] * factor;   // compose with sawtooth weight
            amp[k] = std::abs(c);
            v.harmPhOff[k] = float(std::arg(c));
        }
        double M = 0.0;
        for (double a : amp) M = std::max(M, std::fabs(a));
        if (M > 0.0)
            for (double& a : amp) a /= M;
        // now apply synthesis gain
        double sg = synthesisGain;
        for (double& a : amp) a *= sg;
        for (int k = 0; k < K; ++k) v.harmAmps[k] = float(amp[k]);

    // ─────────────────────────────────────────────────────────────────────────
    } else if (currentMode == MatrixDeriv) {
        const int Km = std::min(matRows, K);
        if (Km == 0) {
            // fallback to sin_spectrum
            std::vector<double> amp(K);
            for (int k = 0; k < K; ++k) amp[k] = std::abs(cbase[k]);
            double Mv = 0.0;
            for (double a : amp) Mv = std::max(Mv, std::fabs(a));
            if (Mv > 0.0) for (double& a : amp) a /= Mv;
            for (int k = 0; k < K; ++k) {
                v.harmAmps[k]  = float(amp[k]);
                v.harmPhOff[k] = float(std::arg(cbase[k]));
            }
            return;
        }

        // True track-coupled matrix derivative:
        // For each output harmonic k (0..Km-1), use its own inharmonic frequency ω_k
        // to build M_k = exp(A * s_k), then ca[k] = row_k(M_k) · cbase[:Km].
        // All Km harmonics are coupled simultaneously — no windowing.
        std::vector<std::complex<double>> newC(K, {0.0, 0.0});

        for (int k = 0; k < Km; ++k) {
            double omega_k = 2.0 * M_PI * v.harmFreqs[k];
            omega_k = std::max(omega_k, 1.0);
            std::complex<double> s_k(std::log(omega_k), M_PI / 2.0);

            MatCx B(Km, VecCx(Km));
            for (int p = 0; p < Km; ++p)
                for (int q = 0; q < Km; ++q) {
                    auto b = matrix[p][q] * s_k * (double)matrixScale;
                    B[p][q] = {std::clamp(b.real(), -4.0, 4.0), b.imag()};
                }
            MatCx M = expm(B);

            std::complex<double> cval(0);
            for (int j = 0; j < Km; ++j)
                cval += M[k][j] * cbase[j];   // row_k(M) · cbase[:Km]
            newC[k] = cval;
        }

        std::vector<double> amp(K);
        for (int k = 0; k < K; ++k) amp[k] = std::abs(newC[k]);
        double Mv = 0.0;
        for (double a : amp) Mv = std::max(Mv, std::fabs(a));
        if (Mv > 0.0) for (double& a : amp) a /= Mv;
        double sg = synthesisGain;
        for (double& a : amp) a *= sg;
        for (int k = 0; k < K; ++k) {
            v.harmAmps[k]  = float(amp[k]);
            v.harmPhOff[k] = float(std::arg(newC[k]));
        }

    // ─────────────────────────────────────────────────────────────────────────
    } else if (currentMode == MatrixSpectral) {
        // Y = M · X   where M is matRows×matCols, X = first matCols harmonics.
        // Output is matRows new harmonics; the rest are silent.
        const int Nin  = std::min(matCols, K);
        const int Nout = std::min(matRows, K);

        VecCx X(matCols, {0.0, 0.0});
        for (int k = 0; k < Nin; ++k) X[k] = cbase[k];   // was { base[k], 0.0 }

        VecCx Y(matRows, {0.0, 0.0});
        for (int i = 0; i < matRows; ++i)
            for (int j = 0; j < matCols; ++j)
                Y[i] += matrix[i][j] * X[j];

        std::vector<double> amp(K, 0.0);
        for (int k = 0; k < Nout; ++k) amp[k] = std::abs(Y[k]);
        double M = 0.0;
        for (double a : amp) M = std::max(M, std::fabs(a));
        if (M > 0.0)
            for (double& a : amp) a /= M;
        // apply synthesis gain
        double sg =  synthesisGain;
        for (double& a : amp) a *= sg;
        for (int k = 0; k < K; ++k) {
            v.harmAmps [k] = float(amp[k]);
            v.harmPhOff[k] = (k < Nout) ? float(std::arg(Y[k])) : 0.0f;
        }
    }
    {
        thread_local std::mt19937 tl_rng{std::random_device{}()};
        std::uniform_int_distribution<int> dist(0, circle_point - 1);
        for (int k = 0; k < K; ++k)
            v.harmPhOff[k] += dist(tl_rng) / 1000.0f;
    }

}


static bool parseMatrixString(const std::string& raw,
                              std::vector<std::vector<std::complex<double>>>& outMat,
                              int& rows, int& cols)
{
    std::string s = raw;
    // remove all spaces
    s.erase(std::remove_if(s.begin(), s.end(), ::isspace), s.end());
    if (s.empty()) return false;

    // strip outer [[ and ]]
    if (s.front() == '[' && s.back() == ']') {
        s = s.substr(1, s.size()-2);
        if (s.size() >= 2 && s.front() == '[' && s.back() == ']') {
            s = s.substr(1, s.size()-2); // remove second pair if present
        }
    }

    if (s.empty()) return false;

    // split rows by "],["
    std::vector<std::string> rowStrs;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t end = s.find("],[", pos);
        if (end == std::string::npos) {
            rowStrs.push_back(s.substr(pos));
            break;
        }
        rowStrs.push_back(s.substr(pos, end - pos));
        pos = end + 3; // skip "],["
    }

    rows = (int)rowStrs.size();
    if (rows == 0) return false;

    // parse each row into complex numbers
    outMat.clear();
    cols = 0;
    for (int i = 0; i < rows; ++i) {
        // split row by comma
        std::vector<std::string> elems;
        size_t start = 0;
        while (start < rowStrs[i].size()) {
            size_t comma = rowStrs[i].find(',', start);
            if (comma == std::string::npos) {
                elems.push_back(rowStrs[i].substr(start));
                break;
            }
            elems.push_back(rowStrs[i].substr(start, comma - start));
            start = comma + 1;
        }
        if (i == 0) cols = (int)elems.size();
        else if ((int)elems.size() != cols) return false; // jagged not allowed

        std::vector<std::complex<double>> row;
        for (const auto& e : elems) {
            if (e.empty()) return false;
            row.push_back(parseComplex(e));
        }
        outMat.push_back(row);
    }
    return true;
}




// ── Element‑wise matrix operations (for expression evaluator) ─────────────
static ExperimentalMathEngine::MatCx matAdd(const ExperimentalMathEngine::MatCx& a, const ExperimentalMathEngine::MatCx& b) {
    int n = (int)a.size(), m = (int)a[0].size();
    ExperimentalMathEngine::MatCx r(n, ExperimentalMathEngine::VecCx(m));
    for (int i = 0; i < n; ++i) for (int j = 0; j < m; ++j) r[i][j] = a[i][j] + b[i][j];
    return r;
}
static ExperimentalMathEngine::MatCx matSub(const ExperimentalMathEngine::MatCx& a, const ExperimentalMathEngine::MatCx& b) {
    int n = (int)a.size(), m = (int)a[0].size();
    ExperimentalMathEngine::MatCx r(n, ExperimentalMathEngine::VecCx(m));
    for (int i = 0; i < n; ++i) for (int j = 0; j < m; ++j) r[i][j] = a[i][j] - b[i][j];
    return r;
}
static ExperimentalMathEngine::MatCx matMul(const ExperimentalMathEngine::MatCx& a, const ExperimentalMathEngine::MatCx& b) {
    int n = (int)a.size(), m = (int)a[0].size();
    ExperimentalMathEngine::MatCx r(n, ExperimentalMathEngine::VecCx(m));
    for (int i = 0; i < n; ++i) for (int j = 0; j < m; ++j) r[i][j] = a[i][j] * b[i][j];
    return r;
}
static ExperimentalMathEngine::MatCx matDiv(const ExperimentalMathEngine::MatCx& a, const ExperimentalMathEngine::MatCx& b) {
    int n = (int)a.size(), m = (int)a[0].size();
    ExperimentalMathEngine::MatCx r(n, ExperimentalMathEngine::VecCx(m));
    for (int i = 0; i < n; ++i) for (int j = 0; j < m; ++j) r[i][j] = a[i][j] / b[i][j];
    return r;
}
static ExperimentalMathEngine::MatCx matNeg(const ExperimentalMathEngine::MatCx& a) {
    int n = (int)a.size(), m = (int)a[0].size();
    ExperimentalMathEngine::MatCx r(n, ExperimentalMathEngine::VecCx(m));
    for (int i = 0; i < n; ++i) for (int j = 0; j < m; ++j) r[i][j] = -a[i][j];
    return r;
}
static ExperimentalMathEngine::MatCx matUnaryFunc(const ExperimentalMathEngine::MatCx& a, std::complex<double> (*f)(const std::complex<double>&)) {
    int n = (int)a.size(), m = (int)a[0].size();
    ExperimentalMathEngine::MatCx r(n, ExperimentalMathEngine::VecCx(m));
    for (int i = 0; i < n; ++i) for (int j = 0; j < m; ++j) r[i][j] = f(a[i][j]);
    return r;
}
static std::complex<double> cx_exp(const std::complex<double>& z) { return std::exp(z); }
static std::complex<double> cx_log(const std::complex<double>& z) { return std::log(z); }
static std::complex<double> cx_sin(const std::complex<double>& z) { return std::sin(z); }
static std::complex<double> cx_cos(const std::complex<double>& z) { return std::cos(z); }


// ── Expression parser (rewritten – clean, debuggable) ──────────────────


struct ASTNode {
    virtual ~ASTNode() = default;
    virtual ExperimentalMathEngine::MatCx eval(double t, const ExperimentalMathEngine::MatCx& A0) const = 0;
};

struct ScalarNode : ASTNode {
    std::complex<double> val;
    explicit ScalarNode(std::complex<double> v) : val(v) {}
    ExperimentalMathEngine::MatCx eval(double t, const ExperimentalMathEngine::MatCx& A0) const override {
        // get dimensions from A0
        int r = (int)A0.size(), c = (int)A0[0].size();
        ExperimentalMathEngine::MatCx m(r, ExperimentalMathEngine::VecCx(c));
        for (int i=0;i<r;++i) for (int j=0;j<c;++j) m[i][j] = val;
        return m;
    }
};

struct TensorNode : ASTNode {
    ExperimentalMathEngine::MatCx mat;
    explicit TensorNode(const ExperimentalMathEngine::MatCx& m) : mat(m) {}
    ExperimentalMathEngine::MatCx eval(double t, const ExperimentalMathEngine::MatCx& A0) const override {
        return mat;
    }
};

struct VariableNode : ASTNode {
    std::string name;  // "t" or "A0"
    explicit VariableNode(const std::string& n) : name(n) {}
    ExperimentalMathEngine::MatCx eval(double t, const ExperimentalMathEngine::MatCx& A0) const override {
        int r = (int)A0.size(), c = (int)A0[0].size();
        if (name == "t") {
            ExperimentalMathEngine::MatCx m(r, ExperimentalMathEngine::VecCx(c));
            for (int i=0;i<r;++i) for (int j=0;j<c;++j) m[i][j] = std::complex<double>(t, 0.0);
            return m;
        } else { // "A0"
            return A0;
        }
    }
};

struct BinaryNode : ASTNode {
    char op;
    std::unique_ptr<ASTNode> left, right;
    BinaryNode(char o, std::unique_ptr<ASTNode> l, std::unique_ptr<ASTNode> r)
        : op(o), left(std::move(l)), right(std::move(r)) {}
    ExperimentalMathEngine::MatCx eval(double t, const ExperimentalMathEngine::MatCx& A0) const override {
        auto L = left->eval(t, A0);
        auto R = right->eval(t, A0);
        switch (op) {
            case '+': return matAdd(L,R);
            case '-': return matSub(L,R);
            case '*': return matMul(L,R);
            case '/': return matDiv(L,R);
            default: throw std::runtime_error("Unknown op");
        }
    }
};

struct UnaryNode : ASTNode {
    char op;
    std::unique_ptr<ASTNode> child;
    UnaryNode(char o, std::unique_ptr<ASTNode> c) : op(o), child(std::move(c)) {}
    ExperimentalMathEngine::MatCx eval(double t, const ExperimentalMathEngine::MatCx& A0) const override {
        auto val = child->eval(t, A0);
        if (op == '-') return matNeg(val);
        return val;
    }
};

struct FuncNode : ASTNode {
    std::string func;
    std::unique_ptr<ASTNode> arg;
    FuncNode(const std::string& f, std::unique_ptr<ASTNode> a) : func(f), arg(std::move(a)) {}
    ExperimentalMathEngine::MatCx eval(double t, const ExperimentalMathEngine::MatCx& A0) const override {
        auto val = arg->eval(t, A0);
        if (func == "exp") return matUnaryFunc(val, cx_exp);
        if (func == "log") return matUnaryFunc(val, cx_log);
        if (func == "sin") return matUnaryFunc(val, cx_sin);
        if (func == "cos") return matUnaryFunc(val, cx_cos);
        throw std::runtime_error("Unknown function");
    }
};


class ExprParser {
    std::string s;
    size_t pos = 0;
    int matRows, matCols;
public:
    ExprParser(const std::string& str, int rows, int cols) : matRows(rows), matCols(cols) {
        // keep the same cleaning code as before
        s = str;
        s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c) {
            return !(std::isalnum(c) || c == '+' || c == '-' || c == '*' || c == '/' ||
                     c == '(' || c == ')' || c == '[' || c == ']' || c == ',' ||
                     c == '.' || c == ' ');
        }), s.end());
        s.erase(std::remove_if(s.begin(), s.end(), ::isspace), s.end());
    }

    std::unique_ptr<ASTNode> parse() {
        auto ast = expression();
        if (pos != s.size()) {
            std::cerr << "[Parser] trailing characters at " << pos << std::endl;
        }
        return ast;
    }

private:
    // expression -> term { ('+'|'-') term }
    std::unique_ptr<ASTNode> expression() {
        auto left = term();
        while (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) {
            char op = s[pos++];
            auto right = term();
            left = std::make_unique<BinaryNode>(op, std::move(left), std::move(right));
        }
        return left;
    }

    // term -> factor { ('*'|'/') factor }
    std::unique_ptr<ASTNode> term() {
        auto left = factor();
        while (pos < s.size() && (s[pos] == '*' || s[pos] == '/')) {
            char op = s[pos++];
            auto right = factor();
            left = std::make_unique<BinaryNode>(op, std::move(left), std::move(right));
        }
        return left;
    }

    // factor -> '+' factor | '-' factor | func '(' expr ')' | '(' expr ')' | matrix | variable | number
    std::unique_ptr<ASTNode> factor() {
        if (pos >= s.size()) throw std::runtime_error("Unexpected end");
        // unary +/-
        if (s[pos] == '+' || s[pos] == '-') {
            char op = s[pos++];
            auto child = factor();
            if (op == '-')
                return std::make_unique<UnaryNode>(op, std::move(child));
            else
                return child;
        }
        // functions (exp, log, sin, cos)
        if (pos+3 <= s.size()) {
            std::string prefix = s.substr(pos, 3);
            if (prefix == "exp" || prefix == "log" || prefix == "sin" || prefix == "cos") {
                pos += 3;
                if (pos >= s.size() || s[pos] != '(') throw std::runtime_error("Expected '('");
                pos++; // skip '('
                auto arg = expression();
                if (pos >= s.size() || s[pos] != ')') throw std::runtime_error("Expected ')'");
                pos++;
                return std::make_unique<FuncNode>(prefix, std::move(arg));
            }
        }
        // parentheses
        if (s[pos] == '(') {
            pos++;
            auto inside = expression();
            if (pos >= s.size() || s[pos] != ')') throw std::runtime_error("Expected ')'");
            pos++;
            return inside;
        }
        // matrix literal
        if (s[pos] == '[') {
            ExperimentalMathEngine::MatCx mat;
            int r, c;
            // reuse existing parseMatrixLiteral logic, but return a TensorNode
            int start = pos;
            int brackets = 0;
            while (pos < s.size()) {
                if (s[pos] == '[') brackets++;
                else if (s[pos] == ']') {
                    brackets--;
                    if (brackets == 0) { pos++; break; }
                }
                pos++;
            }
            std::string matStr = s.substr(start, pos - start);
            if (!parseMatrixString(matStr, mat, r, c))
                throw std::runtime_error("Bad matrix literal");
            return std::make_unique<TensorNode>(mat);
        }
        // variables t, A0
        if (s.substr(pos, 2) == "A0") {
            pos += 2;
            return std::make_unique<VariableNode>("A0");
        }
        if (s[pos] == 't') {
            pos++;
            return std::make_unique<VariableNode>("t");
        }
        // number/complex
        std::string numStr = readNumberOrComplex();
        auto c = parseComplex(numStr);
        return std::make_unique<ScalarNode>(c);
    }

    // readNumberOrComplex stays exactly as you have it
    std::string readNumberOrComplex() {
        size_t start = pos;
        // optional leading +/-
        if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) pos++;
        // digits / dot
        while (pos < s.size() && (isdigit(s[pos]) || s[pos] == '.')) pos++;
        // optional imaginary part: +digits i or -digits i, or just i
        if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) {
            if (pos+1 < s.size() && isdigit(s[pos+1])) {
                pos++; // sign
                while (pos < s.size() && isdigit(s[pos])) pos++;
                if (pos < s.size() && s[pos] == 'i') pos++;
            }
        } else if (pos < s.size() && s[pos] == 'i') {
            pos++;
        }
        // also handle pure imaginary with digits before i, e.g., "3i"
        if (pos < s.size() && s[pos] == 'i') pos++;
        return s.substr(start, pos - start);
    }
};


double ExperimentalMathEngine::chebT(int n, double z) {
    if (n == 0) return 1.0;
    if (n == 1) return z;
    double t0 = 1.0, t1 = z;
    for (int i = 2; i <= n; ++i) { double t2 = 2*z*t1 - t0; t0 = t1; t1 = t2; }
    return t1;
}
double ExperimentalMathEngine::evalChebRaw(const std::vector<double>& c, double z) {
    double v = 0.0;
    for (int i = 0; i < (int)c.size(); ++i) v += c[i] * chebT(i, z);
    return v;
}
bool ExperimentalMathEngine::loadEMAFile(const std::string& path, EMAFile& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        std::cerr << "[EMA] Cannot open: " << path << "\n";
        return false;
    }

    // Helper lambdas
    auto readU32 = [&]() { uint32_t v; f.read((char*)&v, 4); return v; };
    auto readF32 = [&]() { float v;    f.read((char*)&v, 4); return v; };
    auto readF64 = [&]() { double v;   f.read((char*)&v, 8); return v; };
    auto readBool= [&]() { uint8_t v;  f.read((char*)&v, 1); return (bool)v; };

    // Magic
    char magic[5] = {};
    f.read(magic, 4);
    if (std::string(magic, 4) != "EMAv") {
        std::cerr << "[EMA] Bad magic in: " << path << "\n";
        return false;
    }

    uint32_t version    = readU32();
    out.sample_rate     = readU32();
    out.stft_hop        = readU32();
    out.stft_win        = readU32();
    out.matrix_K        = readU32();
    out.use_residual    = readBool();
    uint32_t num_notes  = readU32();
    out.path            = path;

    out.notes.resize(num_notes);
    for (uint32_t ni = 0; ni < num_notes; ++ni) {
        EMANote& note   = out.notes[ni];
        note.freq       = readF64();
        note.duration   = readF64();
        note.peak       = readF32();
        note.n_samples  = readU32();

        uint32_t num_tracks = readU32();
        note.tracks.resize(num_tracks);
        for (uint32_t ti = 0; ti < num_tracks; ++ti) {
            EMATrack& tr    = note.tracks[ti];
            tr.start_frame  = readU32();
            tr.end_frame    = readU32();
            uint32_t nf     = readU32();
            tr.amp  .resize(nf); f.read((char*)tr.amp  .data(), nf*4);
            tr.freq .resize(nf); f.read((char*)tr.freq .data(), nf*4);
            tr.phase.resize(nf); f.read((char*)tr.phase.data(), nf*4);
        }

        // Matrix
        int K = out.matrix_K;
        note.matrix.K = K;
        note.matrix.lambda_real.resize(K); f.read((char*)note.matrix.lambda_real.data(), K*4);
        note.matrix.lambda_imag.resize(K); f.read((char*)note.matrix.lambda_imag.data(), K*4);
        note.matrix.A_real.assign(K, std::vector<float>(K));
        note.matrix.A_imag.assign(K, std::vector<float>(K));
        for (int r = 0; r < K; ++r) f.read((char*)note.matrix.A_real[r].data(), K*4);
        for (int r = 0; r < K; ++r) f.read((char*)note.matrix.A_imag[r].data(), K*4);

        // Residual
        uint32_t nr = readU32();
        if (nr > 0) {
            note.residual.resize(nr);
            f.read((char*)note.residual.data(), nr*4);
        }
    }

    // Sort by frequency ascending
    std::sort(out.notes.begin(), out.notes.end(),
              [](const EMANote& a, const EMANote& b){ return a.freq < b.freq; });

    std::cout << "[EMA] Loaded " << num_notes << " notes from " << path << "\n";
    return true;
}
// void ExperimentalMathEngine::applyEMAMatrix(
//         std::vector<float>& signal, const EMAMatrix& mat) const {
//     int K = mat.K;
//     if (K == 0) return;
//     int T = (int)signal.size();
//     if (T < 2) return;

//     // FFT using FFTW
//     int nfft = T;
//     int nbin = nfft / 2 + 1;
//     std::vector<float>          in_buf(nfft, 0.f);
//     std::vector<std::complex<float>>  fft_out(nbin);
//     std::vector<std::complex<float>>  fft_in(nbin);
//     std::vector<float>          out_buf(nfft);

//     std::copy(signal.begin(), signal.end(), in_buf.begin());

//     fftwf_plan fwd = fftwf_plan_dft_r2c_1d(nfft, in_buf.data(), fft_out.data(), FFTW_ESTIMATE);
//     fftwf_execute(fwd);
//     fftwf_destroy_plan(fwd);

//     const double inv_K = 1.0 / K;

//     for (int b = 0; b < nbin; ++b) {
//         int sr = emaFiles.empty() ? SAMPLE_RATE : emaFiles[0].sample_rate;
//         double f_hz = (double)b * (double)sr / nfft;
//         double omega = 2.0 * M_PI * (b == 0 ? (1.0 * SAMPLE_RATE / nfft) : f_hz);
//         double log_o = std::log(omega);
//         const double half_pi = M_PI / 2.0;

//         // Per-k basis functions (K-vector)
//         std::vector<double> Hr(K), Hi(K);
//         for (int k = 0; k < K; ++k) {
//             double lr = mat.lambda_real[k], li = mat.lambda_imag[k];
//             double er = lr * log_o - li * half_pi;
//             double ei = lr * half_pi + li * log_o;
//             er = std::clamp(er, -5.0, 5.0);
//             double a = std::exp(er);
//             Hr[k] = a * std::cos(ei);
//             Hi[k] = a * std::sin(ei);
//         }

//         // Hmix = (A_real + i*A_imag) * (Hr + i*Hi)
//         std::vector<double> Hmix_r(K, 0.0), Hmix_i(K, 0.0);
//         for (int i = 0; i < K; ++i)
//             for (int j = 0; j < K; ++j) {
//                 Hmix_r[i] += mat.A_real[i][j]*Hr[j] - mat.A_imag[i][j]*Hi[j];
//                 Hmix_i[i] += mat.A_real[i][j]*Hi[j] + mat.A_imag[i][j]*Hr[j];
//             }

//         // Final filter: w_real=1/K, w_imag=0 (Python's default, not exported)
//         double Hf_r = 0.0, Hf_i = 0.0;
//         for (int k = 0; k < K; ++k) {
//             Hf_r += inv_K * Hmix_r[k];
//             Hf_i += inv_K * Hmix_i[k];
//         }

//         // Apply to FFT bin
//         float Xr = fft_out[b][0], Xi = fft_out[b][1];
//         fft_in[b][0] = float(Hf_r * Xr - Hf_i * Xi);
//         fft_in[b][1] = float(Hf_r * Xi + Hf_i * Xr);
//     }

//     fftwf_plan inv = fftwf_plan_dft_c2r_1d(nfft, fft_in.data(), out_buf.data(), FFTW_ESTIMATE);
//     fftwf_execute(inv);
//     fftwf_destroy_plan(inv);

//     float norm = 1.0f / nfft;
//     for (int i = 0; i < T; ++i) signal[i] = out_buf[i] * norm;
// }

void ExperimentalMathEngine::applyEMAMatrix(
        std::vector<float>& signal, const EMAMatrix& mat) const {
    int K = mat.K;
    if (K == 0) return;
    int T = (int)signal.size();
    if (T < 2) return;

    // FFT using FFTW
    int nfft = T;
    int nbin = nfft / 2 + 1;
    std::vector<float>          in_buf(nfft, 0.f);
    std::vector<std::complex<float>> fft_out(nbin);
    std::vector<std::complex<float>> fft_in(nbin);
    std::vector<float>          out_buf(nfft);

    std::copy(signal.begin(), signal.end(), in_buf.begin());

    fftwf_plan fwd = fftwf_plan_dft_r2c_1d(nfft, in_buf.data(),
                         reinterpret_cast<fftwf_complex*>(fft_out.data()), FFTW_ESTIMATE);
    fftwf_execute(fwd);
    fftwf_destroy_plan(fwd);

    const double inv_K = 1.0 / K;

    for (int b = 0; b < nbin; ++b) {
        int sr = emaFiles.empty() ? SAMPLE_RATE : emaFiles[0].sample_rate;
        double f_hz = (double)b * (double)sr / nfft;
        double omega = 2.0 * M_PI * (b == 0 ? (1.0 * SAMPLE_RATE / nfft) : f_hz);
        double log_o = std::log(omega);
        const double half_pi = M_PI / 2.0;

        std::vector<double> Hr(K), Hi(K);
        for (int k = 0; k < K; ++k) {
            double lr = mat.lambda_real[k], li = mat.lambda_imag[k];
            double er = lr * log_o - li * half_pi;
            double ei = lr * half_pi + li * log_o;
            er = std::clamp(er, -5.0, 5.0);
            double a = std::exp(er);
            Hr[k] = a * std::cos(ei);
            Hi[k] = a * std::sin(ei);
        }

        std::vector<double> Hmix_r(K, 0.0), Hmix_i(K, 0.0);
        for (int i = 0; i < K; ++i)
            for (int j = 0; j < K; ++j) {
                Hmix_r[i] += mat.A_real[i][j]*Hr[j] - mat.A_imag[i][j]*Hi[j];
                Hmix_i[i] += mat.A_real[i][j]*Hi[j] + mat.A_imag[i][j]*Hr[j];
            }

        double Hf_r = 0.0, Hf_i = 0.0;
        for (int k = 0; k < K; ++k) {
            Hf_r += inv_K * Hmix_r[k];
            Hf_i += inv_K * Hmix_i[k];
        }

        // Use .real() and .imag() – not []
        float Xr = fft_out[b].real();
        float Xi = fft_out[b].imag();
        fft_in[b] = std::complex<float>(float(Hf_r * Xr - Hf_i * Xi),
                                        float(Hf_r * Xi + Hf_i * Xr));
    }

    fftwf_plan inv = fftwf_plan_dft_c2r_1d(nfft,
                         reinterpret_cast<fftwf_complex*>(fft_in.data()), out_buf.data(), FFTW_ESTIMATE);
    fftwf_execute(inv);
    fftwf_destroy_plan(inv);

    float norm = 1.0f / nfft;
    for (int i = 0; i < T; ++i) signal[i] = out_buf[i] * norm;
}

// Render one EMANote to a float buffer, optionally pitch-shifting all tracks
std::vector<float> ExperimentalMathEngine::renderSingleNote(
        const EMANote& note, double freq_scale) const {

    const int hop    = emaFiles[0].stft_hop;  // consistent across all files
    const int T      = note.n_samples;
    const int fade   = hop * 2;

    std::vector<float> out(T, 0.f);

    for (const auto& tr : note.tracks) {
        int nf = (int)tr.amp.size();
        if (nf < 2) continue;
        float phase = tr.phase[0];
        int t_birth = tr.start_frame * hop;
        int t_death = (tr.start_frame + nf - 1) * hop;

        for (int k = 0; k < nf - 1; ++k) {
            int seg_s = (tr.start_frame + k)     * hop;
            int seg_e = (tr.start_frame + k + 1) * hop;
            if (seg_s >= T) break;
            seg_e = std::min(seg_e, T);
            int n_seg = seg_e - seg_s;
            if (n_seg <= 0) continue;

            for (int s = 0; s < n_seg; ++s) {
                int gs = seg_s + s;
                float alpha = (float)s / hop;
                float amp  = tr.amp [k] + (tr.amp [k+1] - tr.amp [k]) * alpha;
                float freq = (tr.freq[k] + (tr.freq[k+1] - tr.freq[k]) * alpha)
                             * (float)freq_scale;

                // fade
                int db = gs - t_birth, dd = t_death - gs;
                if (db < fade) amp *= (float)db / fade;
                if (dd < fade) amp *= std::max(0.f, (float)dd / fade);

                phase += 2.f * (float)M_PI * freq / (float)SAMPLE_RATE;
                out[gs] += amp * std::sinf(phase);
            }
        }
    }

    // Matrix correction
    if (note.matrix.K > 0) {
        auto tmp = out;  // applyEMAMatrix is non-const, work on copy
        applyEMAMatrix(tmp, note.matrix);
        out = tmp;
    }

    // Residual
    int rl = std::min((int)note.residual.size(), T);
    for (int i = 0; i < rl; ++i) out[i] += note.residual[i];

    // Scale to original peak
    for (float& s : out) s *= note.peak;

    return out;
}

// Compute normalized weights for all candidate frequencies given f_tgt
std::vector<double> ExperimentalMathEngine::computeWeights(
        double f_tgt, const std::vector<double>& freqs) const {

    int N = (int)freqs.size();
    if (N == 0) return {};
    if (N == 1) return {1.0};

    // Log-frequency distance
    std::vector<double> dist(N);
    double log_tgt = std::log(f_tgt);
    for (int i = 0; i < N; ++i)
        dist[i] = std::abs(log_tgt - std::log(freqs[i]));

    // Exact match: give it all weight
    for (int i = 0; i < N; ++i)
        if (dist[i] < 1e-9) {
            std::vector<double> w(N, 0.0); w[i] = 1.0; return w;
        }

    // direction: +1 = prefer close, -1 = prefer far
    double direction = (weightDistanceRelation - 0.5) * 2.0;
    // sharpness: 0 = equal, 10 = extreme
    double sharpness = weightStrictLevel * 10.0;

    std::vector<double> scores(N);
    for (int i = 0; i < N; ++i)
        scores[i] = -direction * dist[i] * sharpness;

    // Softmax
    double maxS = *std::max_element(scores.begin(), scores.end());
    std::vector<double> w(N);
    double sum = 0;
    for (int i = 0; i < N; ++i) { w[i] = std::exp(scores[i]-maxS); sum += w[i]; }
    for (double& wi : w) wi /= sum;
    return w;
}
std::vector<float> ExperimentalMathEngine::synthesizeEMABuffer(double f_tgt) {
    struct Candidate { const EMANote* note; int fileIdx; double freq; };
    std::vector<Candidate> candidates;
    for (int fi = 0; fi < (int)emaFiles.size(); ++fi)
        for (const auto& n : emaFiles[fi].notes)
            candidates.push_back({&n, fi, n.freq});
    if (candidates.empty()) return {};

    // ── Detect exact matches (clashes) ────────────────────────────────────
    std::vector<int> exactIdx;
    for (int i = 0; i < (int)candidates.size(); ++i)
        if (std::abs(std::log(candidates[i].freq) - std::log(f_tgt)) < 1e-6)
            exactIdx.push_back(i);

    if (!exactIdx.empty()) {
        int N = (int)exactIdx.size();

        // ── Simplex weight formula: 0→first, 0.5→equal, 1→last ──────────
        std::vector<double> clashW(N);
        if (N == 1) {
            clashW[0] = 1.0;
        } else {
            const double inv_N = 1.0 / N;
            if (clashBlend <= 0.5f) {
                double t = 2.0 * (double)clashBlend;  // 0..1: first→equal
                clashW[0] = (1.0 - t) * 1.0 + t * inv_N;
                for (int i = 1; i < N-1; ++i) clashW[i] = t * inv_N;
                clashW[N-1] = t * inv_N;
            } else {
                double t = 2.0 * ((double)clashBlend - 0.5);  // 0..1: equal→last
                clashW[0] = (1.0 - t) * inv_N;
                for (int i = 1; i < N-1; ++i) clashW[i] = (1.0 - t) * inv_N;
                clashW[N-1] = (1.0 - t) * inv_N + t * 1.0;
            }
        }

        // ── Find K_max for matrix blending ────────────────────────────────
        int K_max = 0;
        for (int ci = 0; ci < N; ++ci)
            K_max = std::max(K_max, candidates[exactIdx[ci]].note->matrix.K);

        // ── Pad and blend matrices ─────────────────────────────────────────
        //    Pad rule: scale A by (K_max / K_src) to preserve spectral response
        //    after the 1/K_max mean. New dims get lambda=0, A=0.
        EMAMatrix blended;
        blended.K = K_max;
        blended.lambda_real.assign(K_max, 0.0f);
        blended.lambda_imag.assign(K_max, 0.0f);
        blended.A_real.assign(K_max, std::vector<float>(K_max, 0.0f));
        blended.A_imag.assign(K_max, std::vector<float>(K_max, 0.0f));

        for (int ci = 0; ci < N; ++ci) {
            const EMAMatrix& src = candidates[exactIdx[ci]].note->matrix;
            int Ks = src.K;
            if (Ks == 0) continue;
            float w     = (float)clashW[ci];
            float scale = (float)K_max / (float)Ks;
            for (int k = 0; k < Ks; ++k) {
                blended.lambda_real[k] += w * src.lambda_real[k];
                blended.lambda_imag[k] += w * src.lambda_imag[k];
            }
            for (int i = 0; i < Ks; ++i)
                for (int j = 0; j < Ks; ++j) {
                    blended.A_real[i][j] += w * src.A_real[i][j] * scale;
                    blended.A_imag[i][j] += w * src.A_imag[i][j] * scale;
                }
        }

        // ── Merge all tracks (amplitude-weighted) and synthesize once ─────
        //    This avoids inter-recording phase interference.
        int n_samples = 0;
        for (int ci = 0; ci < N; ++ci)
            n_samples = std::max(n_samples,
                                 candidates[exactIdx[ci]].note->n_samples);

        const int hop  = emaFiles[0].stft_hop;
        const int fade = hop * 2;
        std::vector<float> sinOut(n_samples, 0.f);

        for (int ci = 0; ci < N; ++ci) {
            const EMANote& note = *candidates[exactIdx[ci]].note;
            float w = (float)clashW[ci];
            for (const auto& tr : note.tracks) {
                int nf = (int)tr.amp.size();
                if (nf < 2) continue;
                float phase  = tr.phase[0];
                int t_birth  = tr.start_frame * hop;
                int t_death  = (tr.start_frame + nf - 1) * hop;
                for (int k = 0; k < nf - 1; ++k) {
                    int seg_s = (tr.start_frame + k)     * hop;
                    int seg_e = (tr.start_frame + k + 1) * hop;
                    if (seg_s >= n_samples) break;
                    seg_e = std::min(seg_e, n_samples);
                    for (int s = 0; s < seg_e - seg_s; ++s) {
                        int gs = seg_s + s;
                        float alpha = (float)s / hop;
                        float amp  = w * (tr.amp[k]  + (tr.amp[k+1]  - tr.amp[k])  * alpha);
                        float freq =      tr.freq[k] + (tr.freq[k+1] - tr.freq[k]) * alpha;
                        int db = gs - t_birth, dd = t_death - gs;
                        if (db < fade) amp *= (float)db / fade;
                        if (dd < fade) amp *= std::max(0.f, (float)dd / fade);
                        phase += 2.f * (float)M_PI * freq / (float)SAMPLE_RATE;
                        sinOut[gs] += amp * std::sinf(phase);
                    }
                }
            }
        }

        // ── Apply single blended matrix ───────────────────────────────────
        if (K_max > 0) applyEMAMatrix(sinOut, blended);

        // ── Add weighted residuals ────────────────────────────────────────
        for (int ci = 0; ci < N; ++ci) {
            const EMANote& note = *candidates[exactIdx[ci]].note;
            float w = (float)clashW[ci];
            int rl = std::min((int)note.residual.size(), n_samples);
            for (int s = 0; s < rl; ++s) sinOut[s] += w * note.residual[s];
        }

        // ── Scale to blended peak ─────────────────────────────────────────
        float peak_blend = 0.f;
        for (int ci = 0; ci < N; ++ci)
            peak_blend += (float)clashW[ci]
                        * candidates[exactIdx[ci]].note->peak;
        for (float& s : sinOut) s *= peak_blend;

        return sinOut;
    }

    // ── Interpolation: no exact match ─────────────────────────────────────
    //    Render each candidate at its own pitch (blend) or shifted to f_tgt
    //    (imagination), then mix weighted audio. Different K per file is fine
    //    here because each note applies its own matrix before mixing.
    std::vector<double> freqs;
    for (auto& c : candidates) freqs.push_back(c.freq);
    std::vector<double> w = computeWeights(f_tgt, freqs);

    int maxLen = 0;
    std::vector<std::vector<float>> bufs(candidates.size());
    for (int i = 0; i < (int)candidates.size(); ++i) {
        if (w[i] < 1e-9) { bufs[i] = {}; continue; }
        double scale = (interpolationBlending == "imagination")
                       ? f_tgt / candidates[i].freq
                       : 1.0;
        bufs[i] = renderSingleNote(*candidates[i].note, scale);
        maxLen = std::max(maxLen, (int)bufs[i].size());
    }
    std::vector<float> out(maxLen, 0.f);
    for (int i = 0; i < (int)candidates.size(); ++i)
        for (int s = 0; s < (int)bufs[i].size(); ++s)
            out[s] += (float)w[i] * bufs[i][s];
    return out;
}

// ─── init ─────────────────────────────────────────────────────────────────────
bool ExperimentalMathEngine::init(const std::string&,
                                   const std::map<std::string, std::string>& params)
{
    auto get = [&](const std::string& key, const std::string& def) -> std::string {
        auto it = params.find(key);
        return (it != params.end()) ? it->second : def;
    };

    const std::string modeStr = get("mode", "just_sin");

    // Note: default total_waves lowered to 16.
    // 128 harmonics produce a nearly-ideal sawtooth which sounds harsh and
    // introduces aliasing at higher pitches.  8–16 gives a musically warm tone.
    totalWaves  = std::stoi(get("total_waves",          "16"));
    fractalA = parseComplex(get("fractal_a", "0.6"));
    attackSec   = std::stof(get("adsr_attack",          "0.02"));
    decaySec    = std::stof(get("adsr_decay",           "0.10"));
    sustainLev  = std::stof(get("adsr_sustain",         "0.70"));
    releaseSec  = std::stof(get("adsr_release",         "0.30"));
    sawtoothK = parseComplex(get("sawtooth_k", "1"));   // std::complex<double> from string
    maxNoteSec = std::stof(get("adsr_max_note_sec", "4.0"));
    stretchCoeff = std::stod(get("inharm_stretch", "0.00004"));
    matrixScale = std::stof(get("matrix_scale", "1.0"));
    synthesisGain = std::stof(get("synthesis_gain", "0.25"));
    preservePhaseLimitationOnMutationExpression = std::stoi(get("preserve_phase_limit_on_mutation_expr", "1")) != 0;
    respectNyquist = std::stoi(get("respect_nyquist", "1")) != 0;
    matrixMutationExpr = get("matrix_mutation", "");
    circle_point = std::stof(get("circle_point", "6283")); // default 628 gives a small random phase offset up to ~0.628 radians (36 degrees)
    
    if (!matrixMutationExpr.empty()) {
        try {
            ExprParser parser(matrixMutationExpr, matRows, matCols);
            compiledMutation = parser.parse();   // now returns unique_ptr<ASTNode>
        } catch (const std::exception& e) {
            std::cerr << "[MatrixExpr] Compilation error: " << e.what() << std::endl;
            compiledMutation.reset();
        }
    }

    masterVolume   = std::stof(get("master_volume",   "0.7"));
    lpfCutoffHz    = std::stof(get("lpf_cutoff_hz",   "6000.0"));
    softClipAmount = std::stof(get("soft_clip_amount","0.8"));

    std::string envelopeExpr = get("envelope_expr", "");


    auto compileScalar = [&](const std::string& expr) -> std::unique_ptr<ScalarExprNode> {
        if (expr.empty()) return nullptr;
        try {
            ScalarExprParser parser(expr);
            return parser.parse();
        } catch (...) { return nullptr; }
    };
    auto compileHarmonic = [&](const std::string& expr) -> std::unique_ptr<HarmonicASTNode> {
        if (expr.empty()) return nullptr;
        try {
            HarmonicExprParser parser(expr);
            return parser.parse();
        } catch (...) { return nullptr; }
    };
    compiledEnvelope = compileScalar(envelopeExpr);



    totalWavesExpr = get("total_waves_expr", "");
    compiledTotalWavesExpr = compileScalar(totalWavesExpr);  // same lambda as before


    // read and compile the per‑harmonic series expression
    baseSeriesExpr = get("base_series_expr", "");
    if (!baseSeriesExpr.empty()) {
        try {
            HarmonicExprParser parser(baseSeriesExpr);
            compiledBaseSeries = parser.parse();
        } catch (const std::exception& e) {
            std::cerr << "[BaseSeries] Parse error: " << e.what() << std::endl;
            compiledBaseSeries.reset();
        }
    } else {
        compiledBaseSeries.reset();
    }


    // ── parse matrix ──────────────────────────────────────────────────────────
    const std::string matStr = get("matrix", "[[1]]");
    matRows = 0; matCols = 0;
    matrix.clear();
    if (!matStr.empty()) {
        if (!parseMatrixString(matStr, matrix, matRows, matCols)) {
            std::cerr << "[ExperimentalMathEngine] matrix parse error\n";
            return false;
        }
    }


    noiseGain      = std::stof(get("noise_gain",      "0.0"));
    noiseAttack    = std::stof(get("noise_attack",    "0.002"));
    noiseDecay     = std::stof(get("noise_decay",     "0.3"));
    noiseLowCut    = std::stof(get("noise_lowcut",    "500.0"));
    noiseHighCut   = std::stof(get("noise_highcut",   "8000.0"));
    // ── select mode ───────────────────────────────────────────────────────────
    if      (modeStr == "just_sin")          currentMode = JustSin;
    else if (modeStr == "sin_spectrum")      currentMode = SinSpectrum;
    else if (modeStr == "fractal_D")         currentMode = FractalD;
    else if (modeStr == "matrix_deriv") {
        if (matRows != matCols) {
            std::cerr << "[ExperimentalMathEngine] matrix_deriv requires a square matrix\n";
            return false;
        }
        currentMode = MatrixDeriv;
    }
    else if (modeStr == "matrix_spectral")   currentMode = MatrixSpectral;
    else {
        std::cerr << "[ExperimentalMathEngine] unknown mode: " << modeStr << "\n";
        return false;
    }


    // ── Load EMA files (new binary format) ───────────────────────────────────
    {
        // ema_files is a JSON array of strings in the params
        std::string ema_files_str = get("ema_files", "");
        if (!ema_files_str.empty()) {
            // parse JSON array
            try {
                auto jfiles = json::parse(ema_files_str);
                for (const auto& jf : jfiles) {
                    EMAFile ef;
                    if (loadEMAFile(jf.get<std::string>(), ef))
                        emaFiles.push_back(std::move(ef));
                }
            } catch (...) {
                // fallback: treat as single path
                EMAFile ef;
                if (loadEMAFile(ema_files_str, ef))
                    emaFiles.push_back(std::move(ef));
            }
        }
        // Single-file shorthand
        std::string ema_single = get("ema_file", "");
        if (!ema_single.empty() && emaFiles.empty()) {
            EMAFile ef;
            if (loadEMAFile(ema_single, ef))
                emaFiles.push_back(std::move(ef));
        }

        if (!emaFiles.empty()) {
            emaMode = true;
            currentMode = EMAMode;
            weightDistanceRelation = std::stof(get("WeightDistanceRelationLever", "0.5"));
            weightStrictLevel      = std::stof(get("WeightStrictLever",           "0.5"));
            clashBlend             = std::stof(get("ClashingClonesLever",          "0.5"));
            interpolationBlending  = get("InterpolationTechnique", "blend");
            std::cout << "[EMA] Mode active — " << emaFiles.size()
                    << " file(s), technique=" << interpolationBlending << "\n";
        }
    }

    

    std::cout << "[ExperimentalMathEngine] ready — mode=" << modeStr
              << "  waves=" << totalWaves << "\n";
    return true;
}

// ─── voice cache: pre-build one prototype Voice per MIDI note at init time ───
void ExperimentalMathEngine::precomputeVoiceCache() {
    voiceProtoCache.clear();
    const int nT = std::max(1, (int)std::thread::hardware_concurrency());
    std::cout << "[EMA] Pre-computing voice cache (" << nT << " threads)..." << std::flush;

    using Result = std::vector<std::pair<int, Voice>>;
    std::vector<std::future<Result>> futures;

    const int lo = 21, hi = 109;
    const int perT = (hi - lo + nT - 1) / nT;
    for (int t = 0; t < nT; ++t) {
        int s = lo + t * perT, e = std::min(hi, s + perT);
        if (s >= hi) break;
        futures.push_back(std::async(std::launch::async, [this, s, e]() {
            Result res;
            res.reserve(e - s);
            for (int midi = s; midi < e; ++midi) {
                Voice proto;
                proto.freq          = midiToFreq(midi);
                proto.phase         = 0.0;
                proto.voiceAge      = 0.0;
                proto.noteDuration  = maxNoteSec;
                proto.initialMatrix = matrix;
                proto.mutationExpr  = matrixMutationExpr;
                prepareVoiceHarmonics(proto);
                res.push_back({midi, std::move(proto)});
            }
            return res;
        }));
    }

    for (auto& fut : futures) {
        for (auto& [midi, proto] : fut.get()) {
            std::fill(proto.harmPhases.begin(),  proto.harmPhases.end(),  0.0);
            std::fill(proto.envTimes.begin(),    proto.envTimes.end(),    0.0f);
            std::fill(proto.releaseAmps.begin(), proto.releaseAmps.end(), 0.0f);
            std::fill(proto.released.begin(),    proto.released.end(),    false);
            proto.noiseTime     = 0.0f;
            proto.noiseLpfState = 0.0f;
            proto.releaseTime   = 0.0;
            voiceProtoCache[midi] = std::move(proto);
        }
    }
    std::cout << " done (" << voiceProtoCache.size() << " notes).\n";
}

bool ExperimentalMathEngine::noteOn(const std::string& name, std::optional<double>) {
    if (name == "sustain" || name == "sostenuto" || name == "soft") return true;
    const int midi = noteNameToMidi(name);

    // ── EMA mode: pre-render buffer ────────────────────────────────────────
    if (emaMode) {
        Voice v;
        v.freq = midiToFreq(midi);

        auto cit = emaBufferCache.find(midi);
        if (cit != emaBufferCache.end()) {
            v.emaBuffer = cit->second;          // instant — reuse
        } else {
            v.emaBuffer = synthesizeEMABuffer(v.freq);
            emaBufferCache[midi] = v.emaBuffer; // store for next press
        }

        v.emaBufferPos  = 0;
        v.emaReleased   = false;
        v.emaReleasePos = 0;
        activeVoices[name] = std::move(v);
        return true;
    }

    // ── fast path: cache hit → copy prototype, reset timers, done ────────────
    if (!voiceProtoCache.empty()) {
        auto it = voiceProtoCache.find(midi);
        if (it != voiceProtoCache.end()) {
            Voice v = it->second;          // copy pre-built data
            v.voiceAge      = 0.0;
            v.phase         = 0.0;
            v.noiseTime     = 0.0f;
            v.noiseLpfState = 0.0f;
            v.releaseTime   = 0.0;
            std::fill(v.harmPhases.begin(),  v.harmPhases.end(),  0.0);
            std::fill(v.envTimes.begin(),    v.envTimes.end(),    0.0f);
            std::fill(v.releaseAmps.begin(), v.releaseAmps.end(), 0.0f);
            std::fill(v.released.begin(),    v.released.end(),    false);
            activeVoices[name] = std::move(v);
            return true;
        }
    }

    // ── slow path: no cache (JustSin / MatrixDeriv / uncached mode) ──────────
    Voice v;
    v.freq  = midiToFreq(midi);
    v.phase = 0.0;

    if (currentMode == JustSin) {
        // Set up a single harmonic with amplitude 1 and zero phase offset
        v.numHarm = 1;
        v.harmPhases.assign(1, 0.0);
        v.harmAmps.assign(1, 0.01f * synthesisGain); // very low amplitude to prevent harshness
        v.harmPhOff.assign(1, 0.0f);
        v.harmFreqs.resize(1, v.freq);
        // per‑harmonic ADSR (using the global parameters loaded in init)
        v.envTimes.assign(1, 0.0f);
        v.releaseAmps.assign(1, 0.0f);
        v.released.assign(1, false);
        // skip the rest of the original code for JustSin
        v.initialMatrix = matrix;
        v.mutationExpr  = matrixMutationExpr;
        v.noteDuration  = maxNoteSec;
        v.voiceAge      = 0.0;
        activeVoices[name] = std::move(v);
        return true;
    }

    if (currentMode != JustSin)
        prepareVoiceHarmonics(v);
        if (currentMode == MatrixDeriv) {
            v.originalC.resize(v.numHarm);
            for (int k = 0; k < v.numHarm; ++k)
                v.originalC[k] = std::polar(double(v.harmAmps[k]), double(v.harmPhOff[k]));
        }


    v.initialMatrix = matrix;
    v.mutationExpr  = matrixMutationExpr;
    v.noteDuration  = maxNoteSec;
    v.voiceAge      = 0.0;                     // start counting from note‑on

    // For MatrixDeriv, build the initial complex amplitude vector
    if (currentMode == MatrixDeriv) {
        v.currentC.resize(v.numHarm);
        for (int k = 0; k < v.numHarm; ++k) {
            v.currentC[k] = std::polar(double(v.harmAmps[k]), double(v.harmPhOff[k]));
        }
    }
    activeVoices[name] = std::move(v);
    return true;
}

// ─── note off ────────────────────────────────────────────────────────────────
void ExperimentalMathEngine::noteOff(const std::string& name) {
    auto it = activeVoices.find(name);
    if (it == activeVoices.end()) return;
    Voice& v = it->second;

    // ── EMA mode ──────────────────────────────────────────────────────────
    if (emaMode) {
        v.emaReleased   = true;
        v.emaReleasePos = v.emaBufferPos;
        return;
    }
    v.releaseTime = v.voiceAge;            // remember when release started
    for (int k = 0; k < v.numHarm; ++k) {
        // capture the envelope level at release moment
        v.releaseAmps[k] = adsr(v.envTimes[k], 0.0f, false,
                                attackSec, decaySec, sustainLev, releaseSec);
        v.released[k]    = true;
        v.envTimes[k]    = 0.0f;           // start counting release time
    }
}

// ─── render ───────────────────────────────────────────────────────────────────
//
//  All modes share one synthesis loop.  Phase is accumulated continuously with
//  std::fmod (safe even when the per-sample increment exceeds 2π, which happens
//  for high harmonics of high notes and would break the original +/− 2π trick).
//
void ExperimentalMathEngine::renderBuffer(float* output, size_t n, long long) {
    const double TWO_PI = 2.0 * M_PI;
    const float  dt     = 1.0f / float(SAMPLE_RATE);

    std::vector<float> mono(n, 0.0f);


    for (auto it = activeVoices.begin(); it != activeVoices.end(); ) {
        Voice& v = it->second;
        bool voiceDone = false;   // <-- moved here
        if (emaMode) {
            const int relSamples = int(releaseSec * SAMPLE_RATE);

            for (size_t i = 0; i < n && !voiceDone; ++i) {
                if (v.emaBufferPos >= v.emaBuffer.size()) {
                    voiceDone = true; break;
                }

                float sample = v.emaBuffer[v.emaBufferPos];

                // Release fade
                if (v.emaReleased) {
                    long long age = (long long)v.emaBufferPos
                                  - (long long)v.emaReleasePos;
                    if (age >= relSamples) { voiceDone = true; break; }
                    float gain = 1.0f - (float)age / (float)relSamples;
                    sample *= gain;
                }

                mono[i] += sample;
                ++v.emaBufferPos;
            }

            if (voiceDone) it = activeVoices.erase(it);
            else           ++it;
            continue;  // skip the old synthesis loop below
        }
        // ── time‑varying matrix evolution (MatrixDeriv with mutation) ─────
        if (currentMode == MatrixDeriv && compiledMutation) {
            double tNorm = std::min(v.voiceAge / v.noteDuration, 1.0);
            MatCx A_cur = compiledMutation->eval(tNorm, v.initialMatrix);
            // Copy original to a working vector
            auto mixedC = v.originalC;
            applyMatrixDerivInPlace(A_cur, v.harmFreqs, mixedC, preservePhaseLimitationOnMutationExpression);
            v.currentC = mixedC;   // store the result for this buffer
            // Update harmAmps/harmPhOff from currentC
            for (int k = 0; k < v.numHarm; ++k) {
                v.harmAmps[k]  = float(std::abs(v.currentC[k]));
                v.harmPhOff[k] = float(std::arg(v.currentC[k]));
            }
        }
        

        for (size_t i = 0; i < n && !voiceDone; ++i) {
            float sample = 0.0f;
            if (noiseGain > 0.0f) {
                float r = (rand() / (float)RAND_MAX) * 2.0f - 1.0f;  // white noise
                // one‑pole low‑pass filter
                float a = 1.0f - std::exp(-2.0f * (float)M_PI * noiseLowCut / SAMPLE_RATE);
                v.noiseLpfState += a * (r - v.noiseLpfState);
                // noise envelope (attack + exp decay)
                float noiseEnv;
                if (v.noiseTime < noiseAttack)
                    noiseEnv = v.noiseTime / (noiseAttack + 1e-8f);
                else
                    noiseEnv = std::exp(-(v.noiseTime - noiseAttack) / (noiseDecay + 1e-8f));
                sample += noiseGain * noiseEnv * v.noiseLpfState;
                v.noiseTime += dt;
            }

            // --- noise transient (hammer strike / breath) ---
            const float noiseDuration = 0.005f;   // 5 ms burst
            const float noiseGain     = 0.02f;
            // if (v.noiseTime < noiseDuration) {
            //     float r = float(rand()) / RAND_MAX * 2.0f - 1.0f;
            //     sample += r * noiseGain * (1.0f - v.noiseTime / noiseDuration);
            //     v.noiseTime += dt;
            // }

            // --- harmonic synthesis with per‑harmonic envelope and inharmonic frequencies ---
            v.voiceAge += dt;
            int activeHarmonics = 0;
            for (int k = 0; k < v.numHarm; ++k) {
                // per‑harmonic ADSR
                                // per‑harmonic envelope
                double t_norm = std::min(v.voiceAge / v.noteDuration, 1.0);
                double t_rel  = v.released[k] ? v.envTimes[k] : 0.0;
                double env_val;
                


                if (compiledEnvelope) {
                    env_val = compiledEnvelope->eval(
                        static_cast<double>(k),
                        t_norm,
                        attackSec, decaySec, sustainLev, releaseSec,
                        static_cast<double>(v.numHarm),
                        v.freq,
                        v.released[k] ? 1.0 : 0.0,
                        t_rel
                    );
                } else {
                    env_val = static_cast<double>(adsr(
                        v.envTimes[k], v.releaseAmps[k], v.released[k],
                        attackSec, decaySec, sustainLev, releaseSec));
                }

                if (env_val < 0.0) env_val = 0.0;
                if (env_val > 1.0) env_val = 1.0;
                float env = static_cast<float>(env_val);
                if (env <= 0.0f) continue;   // skip if silent

                // beat AM on signal (not envelope)
                double beat_m = 1.0;
                sample += v.harmAmps[k] * env * float(beat_m) *
                        float(std::sin(v.harmPhases[k] + v.harmPhOff[k]));

                // advance phase using inharmonic frequency
                v.harmPhases[k] = std::fmod(
                    v.harmPhases[k] + TWO_PI * v.harmFreqs[k] * dt,
                    TWO_PI);

                v.envTimes[k] += dt;
                
                ++activeHarmonics;
            }

            // kill voice when EMA note has fully played or all harmonics silent
            if (activeHarmonics == 0) {
                voiceDone = true;
                break;
            }

            mono[i] += sample;
        }

        if (voiceDone) it = activeVoices.erase(it);
        else           ++it;
    }

    // --- soft-knee limiter: if any sample exceeds 0.8, gently scale the whole buffer down ---
    float maxMono = 0.0f;
    for (float s : mono) maxMono = std::max(maxMono, std::fabs(s));
    const float targetPeak = 0.80f;
    if (maxMono > targetPeak) {
        const float g = targetPeak / maxMono;
        for (float& s : mono) s *= g;
    }

    // --- global processing: master volume → soft clip → LPF → output ---
    const float masterVol = masterVolume;
    const float clip = softClipAmount;
    const float lpfHz  = lpfCutoffHz;
    float lpfCoeff = (lpfHz >= 20000.0f) ? 1.0f :
        1.0f - std::exp(-2.0f * M_PI * lpfHz / SAMPLE_RATE);
    static float lpfStateL = 0.0f, lpfStateR = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        float x = mono[i] * masterVol;
        x = x / (1.0f + std::fabs(x) * clip);

        // gentle low-pass filter
        lpfStateL += lpfCoeff * (x - lpfStateL);
        lpfStateR += lpfCoeff * (x - lpfStateR);
        float outL = lpfStateL;
        float outR = lpfStateR;

        // safety hard‑clip (should not be needed)
        outL = std::clamp(outL, -1.0f, 1.0f);
        outR = std::clamp(outR, -1.0f, 1.0f);

        output[2 * i]     = outL;
        output[2 * i + 1] = outR;
    }

} // renderBuffer



// ─── shutdown ─────────────────────────────────────────────────────────────────
void ExperimentalMathEngine::shutdown() {
    activeVoices.clear();
}