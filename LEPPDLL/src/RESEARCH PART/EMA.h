#pragma once
#include "IMusicEngine.h"
#include <vector>
#include <array>
#include <complex>
#include <string>
#include <map>
#include <unordered_map>
#include <memory>
#include <optional>
#include <mutex>
#include <shared_mutex>
#include <condition_variable>
#include <thread>
#include <atomic>
#include <set>

// ── Forward declarations for expression AST nodes ────────────────────────────
struct EMAScalarNode;   // scalar expression: (t, f) -> double
struct EMAMatNode;      // matrix expression: (t, f, A0) -> MatCx

// ─────────────────────────────────────────────────────────────────────────────
//  EMAEngine  —  loader + synthesiser for the .ema instrument format.
//
//  Supports BOTH:
//    • v1 files  (sinusoid tracks + matrix + residual)
//    • v2 files  (adds per-note TRAINED EXPRESSIONS: complex mut(t) + a/d/s/r
//                 envelopes over the fixed 31-atom analytic basis — exactly as
//                 produced by EMATunerV2.py with USE_EXPRESSION_TRAINING=True)
//
//  Interpolation has 8 independent components, each with its OWN
//  WeightDistanceRelation / WeightStrictLevel pair (log-distance softmax,
//  computeWeights()), and each pair is owned PER LOADED FILE:
//        A, D, S, R          — the four trained envelope coefficient sets
//        Mut                 — the trained mut(t) matrix-exponent modulation
//        AT                  — the v3 time-varying matrix A(t)=A0+ΣA_basis·Φ(t)
//        Matrix              — the static matrix correction
//        Tracks              — the sinusoid track skeleton (+ residual, which
//                               rides along with Tracks: it's the leftover of
//                               that same track decomposition, not a separate
//                               trained quantity)
//  A component that a file doesn't contain (e.g. no AT block) fades out in the
//  UI and contributes zero weight.
//
//  When 2+ files are loaded, 8 additional FILE BIAS levers (one per component,
//  global, not per-file) set the cross-file blend with the same semantics as
//  the old MasterEma: 0.0 -> 100% first file .. 0.5 -> equal .. 1.0 -> 100%
//  last file (simplexMix over N files). If a file hasn't cloned a requested
//  note, its own DistRel/Strict pair makes IT interpolate/extrapolate first;
//  the FileBias then mixes that result in with any file that DID clone it.
//
//  Levers can be changed at runtime (setFileLever / setFileBias); a change
//  never blocks the caller — it bumps a generation counter that wakes the
//  background recache worker (recacheWorkerLoop), which re-synthesises the
//  cache (currently-active notes first) without ever stalling noteOn/render.
// ─────────────────────────────────────────────────────────────────────────────
class EmaPanel;   // DJMode-style live lever/instrument window (defined in EMA.cpp)

class EMAEngine : public IMusicEngine {
public:
    EMAEngine();
    ~EMAEngine() override;

    bool init(const std::string& samples_folder,
              const std::map<std::string, std::string>& params) override;
    bool noteOn(const std::string& noteName,
                std::optional<double> timeToNextNote) override;
    void noteOff(const std::string& noteName) override;
    void renderBuffer(float* outputBuffer, size_t frameCount,
                      long long globalSampleCounter) override;
    void shutdown() override;

    // complex<double>. (A float switch would pack 8/AVX-256 vs 4, but the blend
    // weights are double throughout, so complex<float>*double breaks pervasively;
    // /arch:AVX2 already vectorises the double loops at 4/256. Float is a future
    // refactor — do it with the weights converted to float and audio A/B tested.)
    using Cx    = std::complex<double>;
    using VecCx = std::vector<Cx>;
    using MatCx = std::vector<VecCx>;

    // ── Per-note trained expression (v2) ─────────────────────────────────────
    struct EMAExpr {
        int K = 0;                                       // number of tracks
        std::vector<Cx>                          mut_c;  // [P]
        std::array<std::vector<std::vector<Cx>>, 4> adsr;// [4][K][P]  (a,d,s,r)
        bool valid() const { return !mut_c.empty(); }
    };

    // ══ Runtime control API (used by the live stats window) ══════════════════
    enum class Comp : int { A = 0, D, S, R, Mut, AT, Matrix, Tracks, COUNT };
    static constexpr int kNumComp = (int)Comp::COUNT;
    static const char* compName(Comp c);

    enum class Lever {
        MainDistRel, MainStrict,
        ExprDistRel, ExprStrict,
        ResidDistRel, ResidStrict,
        MasterEma,
        InstBodyMix, InstResidMix,
        COUNT
    };
    float getLever(Lever id) const;
    void setLever(Lever id, float value);


    enum class NoteStatus : int { Cloning = 0, Interpolating, Extrapolating, Empty };

    // Per-FILE component lever (DistRel + Strict). fileIdx indexes getStats()'s order.
    void  setFileLever(int fileIdx, Comp c, bool strict, float value);  // clamps [0,1]
    float getFileLever(int fileIdx, Comp c, bool strict) const;
    // Cross-file FileBias, per component (no-op with <2 files): 0=first..1=last.
    void  setFileBias(Comp c, float value);
    float getFileBias(Comp c) const;

    void  setInterpMode(const std::string& mode);      // "blend" | "imagination"
    std::string getInterpMode() const { return interpMode; }

    // Runtime instrument loading from the panel (thread-safe via emaFilesMutex).
    bool  addEmaRuntime(const std::string& path);      // load one more .ema, clear cache
    void  clearEmaRuntime();                           // unload all, clear cache

    // Snapshot of one loaded .ema for the stats window.
    struct EMAStats {
        std::string name;            // file basename
        int    version = 1;
        int    numNotes = 0;
        size_t sizeBytes = 0;        // on-disk size
        size_t ramBytes  = 0;        // in-RAM footprint (tracks+matrix+A_T+residual+expr)
        double minFreq = 0, maxFreq = 0;
        std::vector<float> freqs;    // training-point frequencies (ascending)
        bool   hasExpr = false, hasAT = false, hasResidual = false;  // techniques present
        NoteStatus status = NoteStatus::Empty;   // for the last queried note
    };
    std::vector<EMAStats> getStats() const;

    // Sum of the in-RAM footprint of every loaded .ema (bytes).
    size_t      getTotalRamBytes() const;
    // The reason the last addEmaRuntime() was rejected (for the popup).
    std::string getLastLoadError() const;
    // Residual is LOCKED off when the loaded files don't ALL carry a residual
    // (blending a residual note with a residual-less one would not match).
    bool        residualLocked() const { return m_residualLocked.load(); }

    // ── Detailed per-file stats for the Info window ──────────────────────────
    struct NoteDetail { double freq; std::string note; size_t ramBytes; int tracks; };
    struct EMAFileDetail {
        std::string name; int version = 1; int numNotes = 0;
        size_t diskBytes = 0, ramBytes = 0, totalTracks = 0;
        bool hasExpr = false, hasAT = false, hasResidual = false;
        double minFreq = 0, maxFreq = 0;
        std::vector<NoteDetail> notes;
    };
    EMAFileDetail getFileDetail(int idx) const;

    // Live cache-build progress for the UI ("Building cache 47%").
    struct CacheProgress { int done = 0, total = 0; bool building = false; };
    CacheProgress getCacheProgress() const;

    // ── Settings (panel) ──────────────────────────────────────────────────────
    // Numerical output depth. Default F64 = full quality (no change). Lower depths
    // quantise the output samples' mantissa → a deliberate lo-fi character AND a
    // knob for the fidelity/size story. Applied at PLAYBACK, so switching is instant.
    enum class Precision : int { F64 = 0, F32, F16, F8 };
    void  setPrecision(Precision p) { m_precision.store((int)p); }
    Precision getPrecision() const { return (Precision)m_precision.load(); }
    // Residual on/off (global). Residual is the exact target−model leftover baked
    // into each trained note; toggling it changes CLONE output too, so it forces a
    // full recache. See addResidual() for the interpolate/extrapolate behaviour.
    void  setUseResidual(bool on);
    bool  getUseResidual() const { return useResidual.load(); }
    // Opt-in eigendecomposition path for the time-varying A_T matrix (faster, but a
    // different numerical route than the proven Taylor expm — off by default).
    void  setAtEigen(bool on) { m_atEigen.store(on); }
    bool  getAtEigen() const { return m_atEigen.load(); }

    // Currently-sounding notes + their clone/interp/extrap status, for the mini
    // keyboard. Polyphonic (unlike the old single label). Thread-safe snapshot.
    struct ActiveNote { int midi; int status; };   // status = NoteStatus
    std::vector<ActiveNote> getActiveNotes() const;

private:
    // ── .ema binary structs (must match Python export exactly) ───────────────
    struct EMATrack {
        int start_frame = 0, end_frame = 0;
        std::vector<float> amp, freq, phase;
    };

    struct EMAMatrix {
        int K = 0;
        std::vector<float> lambda_real, lambda_imag;          // K  (informational)
        std::vector<std::vector<float>> A_real, A_imag;       // K×K coupling matrix
    };

    struct EMANote {
        double freq = 0.0, duration = 0.0;
        float  peak = 1.0f;
        float  log_gain = 0.0f;   // v4: exp(log_gain) scales the coupled amplitude (model only)
        int    n_samples = 0;
        std::vector<EMATrack>  tracks;
        EMAMatrix              matrix;
        std::vector<float>     residual;
        bool                   has_expr = false;
        EMAExpr                expr;
        // ── v3 time-varying matrix A(t) = A0 + Σ_p A_basis[p]·Φ[p](t) ──────────
        // When present, the Python A_T model used THIS (not the static `matrix`),
        // and the residual was measured against it — so C++ must use it too to be
        // 1-1 and to reconstruct the target exactly.
        bool                   has_AT = false;
        int                    K_AT = 0;
        std::vector<std::vector<Cx>>              A0;        // [K_AT][K_AT]
        std::vector<std::vector<std::vector<Cx>>> A_basis;  // [P][K_AT][K_AT]
    };

    // DistRel + Strict for one component, owned per-file.
    struct CompLever { float distRel = 1.0f, strict = 0.5f; };

    struct EMAFile {
        std::string path;
        int  version = 1;
        int  sample_rate = 44100, stft_hop = 512, stft_win = 4096, matrix_K = 0;
        int  basisP = 0;
        bool has_residual = false;
        bool has_expression = false;
        bool has_AT_any = false;       // true if ANY note in this file has a v3 A_T block
        size_t fileBytes = 0;
        std::vector<EMANote> notes;    // sorted by freq ascending
    };

    // ── Loaded data ───────────────────────────────────────────────────────────
    std::vector<EMAFile> emaFiles;
    std::atomic<bool> useResidual{true};   // global on/off, live-toggleable from the panel
    bool useResidualInterpolation = true;

    // Multi-file loading rules: residual lock (files must all carry residual to
    // allow it) + the reason a load was rejected (compat mismatch), for the popup.
    std::atomic<bool> m_residualLocked{false};
    mutable std::mutex m_loadErrMx;
    std::string        m_lastLoadError;
    static size_t noteRamBytes(const EMANote& n);                            // in-RAM bytes of one note
    static bool   emaCompatible(const EMAFile& a, const EMAFile& b, std::string& why);
    void          updateResidualLock();   // recompute lock + force residual off if mixed
    bool useExpressions           = true;
    bool useAT                    = true;   // apply v3 time-varying matrix A(t) (1-1 with Python)

    // ── Interpolation ─────────────────────────────────────────────────────────
    std::string interpMode = "imagination";   // "blend" | "imagination"
    // Per-component cross-file bias (only matters with 2+ files): 0=first..1=last.
    // Per-file DistRel/Strict pairs live on EMAFile::lev instead (see above).
    std::array<float, kNumComp> fileBias;   // default-filled to 0.5 in the constructor

    // ── ADSR defaults (pass-through unless overridden) ────────────────────────
    float dfltA = 0.0f, dfltD = 0.0f, dfltS = 1.0f, dfltR = 0.30f;

    // ── ADSR / matrix-mutation expression overrides (string, from params) ──────
    std::string exprStrA, exprStrD, exprStrS, exprStrR;
    std::unique_ptr<EMAScalarNode> compiledA, compiledD, compiledS, compiledR;
    std::string matMutStr;
    std::unique_ptr<EMAMatNode> compiledMut;

    // ── Audio ─────────────────────────────────────────────────────────────────
    float masterVolume  = 0.7f;
    float softClipAmt   = 0.8f;
    float lpfHz         = 20000.0f;

    // ── Voice ─────────────────────────────────────────────────────────────────
    struct Voice {
        double freq     = 440.0;
        int    midi     = 60;
        std::vector<float> buffer;
        size_t bufPos   = 0;
        float  totalSec = 1.0f;
        float  R        = 0.30f;
        float  envTime  = 0.0f;
        bool   released = false;
        float  relTime  = 0.0f;
        uint32_t cacheVer = 0;                 // version of `buffer` (for live lever swap)
        // live crossfade to a freshly re-cached buffer (DJ-style lever change)
        std::vector<float> xfadeTo;
        int    xfadePos = -1;                  // -1 = not crossfading
        int    xfadeLen = 0;
    };

    std::map<std::string, Voice> activeVoices;
    std::unordered_map<int, std::vector<float>> bufferCache;   // midi -> raw buffer
    std::unordered_map<int, uint32_t>           bufferVer;     // midi -> version (bumped on overwrite)
    std::atomic<uint32_t>            m_cacheEpoch{0};          // any cache write bumps this
    uint32_t                         m_lastRenderEpoch = 0;    // audio-thread only
    mutable std::mutex               cacheMutex;
    mutable std::shared_mutex        emaFilesMutex;   // shared by synth/getStats; exclusive on load/clear
    // ── Background recache worker ─────────────────────────────────────────────
    // A param change (lever / interp mode / load / clear) NEVER clears the cache
    // and NEVER synthesises on the caller's thread. It just bumps m_recacheGen and
    // wakes this worker, which re-synthesises every note in the background —
    // currently-active notes FIRST — and OVERWRITES the cache entries in place.
    // So noteOn always finds a valid (stale-then-fresh) buffer and never blocks.
    std::thread                      m_worker;
    std::atomic<bool>                m_workerRun{false};
    std::atomic<unsigned long long>  m_recacheGen{0};   // bumped on any param change
    unsigned long long               m_lastDoneGen{0};   // == gen ⇒ worker idle/up-to-date
    std::condition_variable          m_recacheCv;
    std::mutex                       m_recacheMx;
    std::set<int>                    m_activeMidis;      // priority order for recache
    std::mutex                       m_activeMx;
    // Live progress for the UI while the worker (re)builds the cache.
    std::atomic<int>                 m_cacheDone{0};
    std::atomic<int>                 m_cacheTotal{0};
    std::atomic<bool>                m_cacheBuilding{false};
    // ── Light-mutex aux state (NEVER guarded by emaFilesMutex) ────────────────
    // The audio/noteOn path and knob drags must never wait on the heavy synth lock,
    // or fast polyphony stalls and drops notes. So the per-file component levers and
    // a small freq snapshot live here under tiny mutexes, kept in sync with emaFiles
    // on load/clear (syncAux). setFileLever/getFileLever/updateFileStatusFor touch
    // ONLY these — the synth reads a copy of the levers once per note.
    std::vector<std::array<CompLever, kNumComp>> m_lev;    // per-file component levers
    mutable std::mutex               m_levMx;
    struct FileFreqs { double lo = 0, hi = 0; std::vector<double> f; };
    std::vector<FileFreqs>           m_snap;               // per-file freqs (guarded by m_statusMx)
    mutable std::mutex               m_statusMx;
    std::vector<int>                 m_fileStatus;         // per-file NoteStatus (guarded by m_statusMx)
    // Two-tier cache: on a per-file lever change with ONE instrument, clone notes
    // are lever-independent → skip them. m_needFullRecache forces a full pass on
    // load/clear/FileBias/init (set true), cleared after a completed full pass.
    std::atomic<bool>                m_needFullRecache{true};
    std::atomic<int>                 m_precision{(int)Precision::F64};
    std::atomic<bool>                m_atEigen{false};
    // Currently-sounding midis (for the mini keyboard); light lock, off the audio path.
    std::set<int>                    m_sounding;
    mutable std::mutex               m_soundingMx;
    void syncAux();                                        // rebuild m_lev size + m_snap from emaFiles
    int  noteStatusOf(double f_tgt) const;                // clone/interp/extrap of a freq (uses m_snap)
    void recacheWorkerLoop();
    void requestRecache();    // bump generation + wake the worker (non-blocking)
    void invalidateCache();   // now just requestRecache() — kept for call sites

    // ── Core synthesis (used internally) ──────────────────────────────
    std::vector<float> renderNoteDry(const EMANote& note, const MatCx& A,
                                     const EMAExpr* expr, double freq_scale,
                                     double f_mut) const;
    void addResidual(std::vector<float>& out, const EMANote& note,
                     double freq_scale, float weight) const;
    // Add the note's "wav_others" — partials BEYOND the top matrix_K, which Python
    // synthesises as plain sinusoids (amp·fade·sin) and adds to the model. Without
    // this C++ drops every partial past K → dull/incomplete low notes.
    void addOthers(std::vector<float>& out, const EMANote& note,
                   double freq_scale, float weight) const;
    void synthesizeFile(const EMAFile& ef, double f_tgt,
                        std::vector<float>& bodyOut,
                        std::vector<float>& resOut) const;
    std::array<float, (int)Lever::COUNT> m_levers;

    // ── Embedded live panel (DJMode-style native window) ──────────────────────
    bool                      openUi = false;
    std::unique_ptr<EmaPanel> m_panel;   // spawned in init() when open_ui=true

    // ── Core synthesis ────────────────────────────────────────────────────────
    // One synthesis candidate: a note plus which file it came from (for FileBias).
    struct Cand { const EMANote* note; int fileIdx; };

    // Full pipeline at f_tgt: gathers every note across every loaded file, computes
    // 8 independent (fileBias x within-file-softmax) weight vectors — one per
    // Comp — and blends matrix / A_T / mut / a / d / s / r in coefficient space and
    // tracks (+ residual) by resampling onto a shared frame grid. Also updates each
    // file's lastStatus (cloning/interpolating/extrapolating) for the UI.
    std::vector<float> synthesizeBuffer(double f_tgt);

    // The actual blended render given a flat candidate list and one weight vector
    // per Comp (same length/order as cands, each vector summing to ~1).
    std::vector<float> renderBlended(const std::vector<Cand>& cands, double f_tgt,
                                     const std::array<std::vector<double>, kNumComp>& W) const;



    // Lightweight: just locates f_tgt against each file's own note frequencies and
    // sets EMAFile::lastStatus (Cloning/Interpolating/Extrapolating). No synthesis.
    void updateFileStatusFor(double f_tgt);

    // ── Expression helpers (v2) ────────────────────────────────────────────────
    // Build the normalised 31-atom basis Phi[P][nf] (complex) + the 4 phase
    // windows, exactly matching EMATunerV2.py, for a note of nf frames.
    void  buildExprBasis(int nf,
                         std::vector<VecCx>& Phi,
                         std::array<std::vector<double>, 4>& Wphase) const;
    static int basisSize();                       // == 31

    // ── Helpers ───────────────────────────────────────────────────────────────
    MatCx  buildA(const EMAMatrix& m) const;
    // Weighted-blend K×K matrices into a Kout×Kout result (pads/scales each input).
    MatCx  blendMatricesTo(const std::vector<std::pair<const EMAMatrix*, double>>& wm,
                           int Kout) const;
    // Weighted-blend A_T blocks (A0 + P×A_basis) into Kout×Kout (pads/scales).
    void   blendATTo(const std::vector<std::pair<const EMANote*, double>>& wn,
                     int Kout, int P, MatCx& A0out, std::vector<MatCx>& basisOut) const;
    MatCx  expm(const MatCx& A) const;

    // Generic log-distance softmax weighting with explicit lever values.
    std::vector<double> computeWeights(double f_tgt,
                                       const std::vector<double>& freqs,
                                       float distRel, float strict) const;
    // Simplex mix from a [0,1] lever: 0->first, 0.5->equal, 1->last.
    static std::vector<double> simplexMix(int N, float lever);
    // Estimate a sensible duration (in samples) for an extrapolated pitch from
    // the log-linear (freq -> n_samples) trend of the trained notes.
    int   estimateDuration(double f_tgt) const;
    static std::vector<float> resampleLinear(const std::vector<float>& in, int outLen);

    bool  loadEMAFile(const std::string& path, EMAFile& out);

    static float adsrEnv(float envTime, float relTime, bool released,
                         float relAmp, float A, float D, float S, float R);

    float evalScalar(const EMAScalarNode* node, double t, double f, int k = 0) const;
    MatCx evalMutation(double t, double f, const MatCx& A0) const;

    static double midiToFreq(int midi);
    static std::string midiToName(int midi);
    int noteNameToMidi(const std::string& name) const;

};
