#pragma once
#include "IMusicEngine.h"
#include <unordered_map>
#include <vector>
#include <complex>
#include <fftw3.h>

struct ASTNode;
struct ScalarExprNode;
// --- Harmonic expression context & nodes ---------------------------
struct HarmonicContext {
    int    k;            // 0‑based harmonic index
    double n;            // k + 1
    double f0;           // fundamental frequency
    int    total_waves;  // actual number of harmonics for this note
};

struct HarmonicASTNode {
    virtual ~HarmonicASTNode() = default;
    virtual std::complex<double> eval(const HarmonicContext& ctx) const = 0;
};

struct HarmonicScalarNode : HarmonicASTNode {
    std::complex<double> val;
    explicit HarmonicScalarNode(const std::complex<double>& v) : val(v) {}
    std::complex<double> eval(const HarmonicContext&) const override { return val; }
};

struct HarmonicVariableNode : HarmonicASTNode {
    std::string name;
    explicit HarmonicVariableNode(const std::string& n) : name(n) {}
    std::complex<double> eval(const HarmonicContext& ctx) const override;
};

struct HarmonicBinaryNode : HarmonicASTNode {
    char op;
    std::unique_ptr<HarmonicASTNode> left, right;
    HarmonicBinaryNode(char o, std::unique_ptr<HarmonicASTNode> l,
                       std::unique_ptr<HarmonicASTNode> r);
    std::complex<double> eval(const HarmonicContext& ctx) const override;
};

struct HarmonicUnaryNode : HarmonicASTNode {
    char op;
    std::unique_ptr<HarmonicASTNode> child;
    HarmonicUnaryNode(char o, std::unique_ptr<HarmonicASTNode> c);
    std::complex<double> eval(const HarmonicContext& ctx) const override;
};

struct HarmonicFuncNode : HarmonicASTNode {
    std::string func;
    std::unique_ptr<HarmonicASTNode> arg;
    HarmonicFuncNode(const std::string& f, std::unique_ptr<HarmonicASTNode> a);
    std::complex<double> eval(const HarmonicContext& ctx) const override;
};

class HarmonicExprParser {
public:
    explicit HarmonicExprParser(const std::string& str);
    std::unique_ptr<HarmonicASTNode> parse();
private:
    std::string s;
    size_t pos = 0;
    std::unique_ptr<HarmonicASTNode> expression();
    std::unique_ptr<HarmonicASTNode> term();
    std::unique_ptr<HarmonicASTNode> factor();
    std::string readComplexNumber();
};
class ExperimentalMathEngine : public IMusicEngine {
public:
    ExperimentalMathEngine();
    ~ExperimentalMathEngine() override;

    bool init(const std::string& samples_folder,
              const std::map<std::string, std::string>& params) override;
    bool noteOn(const std::string& noteName,
                std::optional<double> timeToNextNote) override;
    void noteOff(const std::string& noteName) override;
    void renderBuffer(float* outputBuffer, size_t frameCount,
                      long long globalSampleCounter) override;
    void shutdown() override;

     using Cx    = std::complex<double>;
    using VecCx = std::vector<Cx>;
    using MatCx = std::vector<VecCx>;

private:
    
    enum Mode {
        JustSin,
        SinSpectrum,
        FractalD,       // unified fractional derivative D^{fractalA}
        MatrixDeriv,    // exp(A · log(iωₖ) · scale) per harmonic
        MatrixSpectral,  // M × N static linear mapping
        EMAMode          
    };
    Mode currentMode = JustSin;
    std::unordered_map<int, std::vector<float>> emaBufferCache;

    // ── .ema loaded data ─────────────────────────────────────────────────
    

    int   totalWaves = 16;
    std::complex<double> fractalA {0.6, 0.0};
    float attackSec  = 0.02f;
    float decaySec   = 0.10f;
    float sustainLev = 0.70f;
    float releaseSec = 0.30f;
    double stretchCoeff = 0.00004;
    std::complex<double> sawtoothK {1.0, 0.0};
    float maxNoteSec = 4.0f;
    bool preservePhaseLimitationOnMutationExpression = false;

    float softClipAmount = 0.8f;
    float lpfCutoffHz = 6000.0f;
    float masterVolume = 0.7f;
    // matrix stuff
    int   matRows = 0, matCols = 0;
    MatCx matrix;
    float matrixScale = 1.0f;
    std::string matrixMutationExpr;
    float synthesisGain = 0.25f;
    std::unique_ptr<ASTNode> compiledMutation;  // null if no expression

    std::string adsrAttackExpr, adsrDecayExpr, adsrSustainExpr, adsrReleaseExpr;
    std::unique_ptr<ScalarExprNode> compiledEnvelope; 
    std::unique_ptr<HarmonicASTNode> compiledBaseSeries; // for user‑defined base harmonic series


    float noiseGain = 0.0f;
    float noiseAttack = 0.002f;
    float noiseDecay = 0.3f;
    float noiseLowCut = 500.0f;
    float noiseHighCut = 8000.0f;
    
    
    std::string baseSeriesExpr;



    int circle_point; // for random phase offset in mutation modes

    std::string totalWavesExpr;
    std::unique_ptr<ScalarExprNode> compiledTotalWavesExpr;

    bool respectNyquist = true;


    struct Voice {
        double freq, phase = 0.0;
        std::vector<double> harmPhases;      // running phase per harmonic
        std::vector<float>  harmAmps;        // (used by non‑MatrixDeriv modes)
        std::vector<float>  harmPhOff;       // (used by non‑MatrixDeriv modes)
        std::vector<double> harmFreqs;       // inharmonic frequencies
        std::vector<float>  attackSec, decaySec, sustainLev, releaseSec;
        std::vector<float>  envTimes, releaseAmps;
        std::vector<bool>   released;
        int numHarm = 0;
        int    noteIdx = -1;   // nearest training note index
        double x_norm  = 0.0;  // (log(f0/440) - x_min) / range * 2 - 1

        // For evolving MatrixDeriv 
        MatCx                         initialMatrix;      // A0
        std::string                   mutationExpr;       // expression string
        double                        voiceAge = 0.0;     // seconds since note‑on
        double                        noteDuration = 4.0; // normalisation length
        std::vector<std::complex<double>> currentC;       // dynamic complex amps
        std::vector<std::complex<double>> originalC;

        float  noiseTime      = 0.0f;
        float  noiseLpfState  = 0.0f;
        double releaseTime = 0.0;

        std::vector<float> emaBuffer;
        size_t             emaBufferPos   = 0;
        bool               emaReleased    = false;
        size_t             emaReleasePos  = 0;
    };

    // ── EMA binary format structs (match Python export exactly) ──────────────
    struct EMATrack {
        int    start_frame;
        int    end_frame;
        std::vector<float> amp;   // per-frame amplitude (time-domain, normalized)
        std::vector<float> freq;  // per-frame frequency (Hz)
        std::vector<float> phase; // per-frame phase (radians, at frame start)
    };

    struct EMAMatrix {
        int K = 0;
        std::vector<float> lambda_real;   // [K]
        std::vector<float> lambda_imag;   // [K]
        std::vector<std::vector<float>> A_real; // [K][K]
        std::vector<std::vector<float>> A_imag; // [K][K]
    };

    struct EMANote {
        double freq;       // f_label (Hz)
        double duration;   // seconds
        float  peak;       // original peak amplitude
        int    n_samples;
        std::vector<EMATrack>  tracks;
        EMAMatrix              matrix;
        std::vector<float>     residual;  // empty if not stored
    };

    struct EMAFile {
        std::string path;
        int sample_rate = 44100;
        int stft_hop    = 512;
        int stft_win    = 4096;
        int matrix_K    = 0;
        bool use_residual = false;
        std::vector<EMANote> notes;  // sorted by freq ascending
    };

    // ── EMA mode runtime ──────────────────────────────────────────────────────
    std::vector<EMAFile> emaFiles;   // one entry per loaded .ema file
    bool emaMode = false;            // true when any .ema file is loaded

    // ── Interpolation levers (all 0..1) ──────────────────────────────────────
    float weightDistanceRelation = 0.5f; // 0=far gets more, 1=near gets more
    float weightStrictLevel      = 0.5f; // 0=equal, 1=extreme winner-take-all
    float clashBlend             = 0.5f; // for clashing clones across ema files
    std::string interpolationBlending = "blend"; // "blend" or "imagination"

    std::map<std::string, Voice> activeVoices;
    std::unordered_map<int, Voice> voiceProtoCache;  // MIDI note → pre-built voice
    void precomputeVoiceCache();

    static double midiToFreq(int midi);
    int  noteNameToMidi(const std::string&) const;
    float adsr(float t, float releaseAmp, bool released,
               float att, float dec, float sus, float rel) const;
    MatCx expm(const MatCx& A) const;
    void prepareVoiceHarmonics(Voice& v);

    // True track-coupled matrix derivative applied in-place.
    // freqs[k] = actual frequency (Hz) of harmonic k (inharmonic-stretched).
    void applyMatrixDerivInPlace(const MatCx& A,
                             const std::vector<double>& freqs,
                             std::vector<std::complex<double>>& C,
                             bool preservePhase = false) const;
    static double chebT(int n, double z);
    static double evalChebRaw(const std::vector<double>& c, double z);
    // ── EMA mode functions ────────────────────────────────────────────────────
    bool     loadEMAFile(const std::string& path, EMAFile& out);
    std::vector<float> synthesizeEMABuffer(double f_tgt);
    std::vector<float> renderSingleNote(const EMANote& note,
                                        double freq_scale = 1.0) const;
    void     applyEMAMatrix(std::vector<float>& signal,
                            const EMAMatrix& mat) const;
    std::vector<double> computeWeights(double f_tgt,
                                    const std::vector<double>& freqs) const;
                                    
};