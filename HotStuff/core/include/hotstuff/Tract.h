// Tract.h -- Kelly-Lochbaum waveguide model of the vocal tract + nasal branch.
//
// Physics (no data, no training):
//   * The tract is a chain of N cylindrical sections of equal length dx.
//     Pressure waves travel one section per step; at each junction between
//     areas A1|A2 they scatter with k = (A1-A2)/(A1+A2)
//     (Kelly & Lochbaum 1962; Smith, "Physical Audio Signal Processing").
//   * The step rate is oversample*fs, so dx = c / (oversample*fs).
//   * The velopharyngeal port is a 3-port pressure junction into a nasal tube
//     (same scattering law, generalised to three areas).
//   * Length is continuous: the tube is n whole sections plus a fractional
//     end section, realised as a first-order Thiran allpass delay in the lip
//     reflection (Valimaki & Karjalainen, ICSLP 1994). Lossless, so it moves
//     the formants to the exact length without damping them.
//   * Lips: radiation impedance of a piston in a baffle, radiation mass and
//     resistance in parallel (Flanagan 1972): R_r = 128/(9 pi^2) rho c / A,
//     L_r = 8 rho a / (3 pi A), a = sqrt(A / pi). As a reflection filter
//     (bilinear transform) it reflects ~-1 at low frequencies and lets the
//     highs radiate out: formant bandwidths grow with frequency, as in real
//     speech. Its corner follows the mouth opening. Nostrils keep r = -0.85.
//     A first-order differentiating radiation filter is applied on the output.
//   * Two excitation points (the user's modes):
//       Mode B: source enters at the glottis (s = 0): full larynx + pharynx + mouth.
//       Mode A: source enters at a point in the upper pharynx; everything below
//               is "the cable" (a partially absorbing termination).
//   * Turbulence: a series pressure source (dipole: +n/2 forward, -n/2 back)
//     injected just downstream of a constriction (Stevens 1998, ch. 3).
#pragma once
#include <cmath>
#include <vector>
#include <cstdint>

namespace hotstuff {

struct TractConfig {
    double sampleRate      = 48000.0;
    int    oversample      = 2;        // steps per audio sample
    double soundSpeed      = 35000.0;  // cm/s, warm humid air
    double lengthCm        = 14.5;     // glottis -> lips (adult female ~14-15; MRI mean ~14.1, Fitch & Giedd 1999)
    double noseLengthCm    = 10.5;
    double velumPosCm      = 7.0;      // distance of the velopharyngeal port from the glottis
    double modeAInjectCm   = 4.5;      // Mode A: where the "cable" enters (upper pharynx)
    double lipReflection   = -0.85;    // used only when lipRadiationModel is off
    bool   lipRadiationModel = false;   // Flanagan piston-in-baffle lip reflection (off: needs the same geometry re-fit)
    // Side branches (see Tract::Branch). Piriform fossae: two closed pockets
    // beside the larynx, ~2 cm deep, ~2 cm^3 together (Dang & Honda 1997):
    // a spectral zero near c/4L ~ 4.5 kHz and slightly repelled formants.
    double oralStartFraction = 0.55;  // where the oral cavity starts, as a share of the length (wall radiation)
    bool   piriform        = true;
    bool   teethBypass     = true;     // sound around the teeth (interdental gaps + cheek corridor)
    double piriformPosCm   = 2.0;      // where they open into the pharynx
    double piriformDepthCm = 1.9;
    double piriformAreaCm2 = 1.0;      // both sides together
    bool   fractionalLength  = true;   // exact length via a fractional end section
    double noseReflection  = -0.85;
    double glottalReflection = 0.75;   // Mode B back end
    double cableReflection   = 0.90;   // Mode A back end: a driver is a stiff piston (talk-box physics)
    double wallLoss        = 0.9993;   // per step, per section (yielding walls / viscosity)
    double noseLoss        = 0.997;
};

enum class Mode { A_Mouth = 0, B_FullTract = 1 };

class Tract {
public:
    void configure(const TractConfig& cfg);
    const TractConfig& config() const { return m_cfg; }

    int    sections() const { return m_n; }
    double dx() const { return m_dx; }                  // cm per section
    double acousticLengthCm() const { return (m_n + (m_cfg.fractionalLength ? m_frac : 0.0)) * m_dx; }
    double sectionCenterCm(int i) const { return (i + 0.5) * m_dx; }
    int    indexAtCm(double s) const;

    void setMode(Mode m);
    Mode mode() const { return m_mode; }
    int  sourceIndex() const { return m_src; }
    int  velumIndex() const { return m_vel; }
    // Teeth bypass state, for tests and tools: attach points and current area.
    int   teethBypassFrom() const { return m_teeth.at; }
    int   teethBypassTo() const { return m_teeth.to; }
    float teethBypassArea() const { return m_teeth.area; }

    // New target areas (cm^2, size sections()) and velopharyngeal port area.
    // They are reached by linear ramps over `rampSteps` steps (no zipper).
    void setTargets(const float* areas, float velumArea, int rampSteps);

    // Bypass around the teeth: a second path from section `from` (behind the
    // incisors) to section `to` (in front of them), through the gaps between
    // the teeth and the cheek corridor. With the teeth closed it is the only
    // way out -- which is why a clenched-teeth grin still sounds bright.
    // area <= 0 disables it. Indices change rarely (only with geometry).
    void setTeethBypass(int from, int to, float areaCm2, float lengthCm);
    void snapTeethBypass() { m_teeth.area = m_teeth.areaTgt; }   // measurement tools: skip the 5 ms glide

    // Kinetic (Bernoulli) loss at the tightest constriction (Birkholz &
    // Hasner 2024; Scully's orifice equation): air squeezed through area A
    // at volume velocity U loses dP = rho U|U| / (2 A^2). `flow` is the mean
    // airflow pushed through it (0 = none: the guitar alone moves no air),
    // `drive` how much the AC part counts. Both 0 = the linear tube.
    void setKinetic(float flow, float drive) { m_kinFlow = flow; m_kinDrive = drive; }

    // Whistle: a jet of breath through the lip gap. The jet takes time tau to
    // cross the gap (tau = jet length / (~half its speed U/A)); the sound flow
    // at the lips deflects it; the deflected jet pushes air back in. With
    // enough blow the loop self-oscillates at a resonance of the cavity -- the
    // Helmholtz mode for a small lip hole -- so the PITCH comes from the mouth
    // shape (Rayleigh; Wilson et al.; the jet-drive used in flute models).
    // blow 0 = off.
    void setWhistle(float blow) { m_whistle = blow; }

    // A volume-velocity source inside the tube (cm^3/s, arbitrary scale):
    // cheeks puffing or thinning change the mouth's volume, U = -dV/dt, and
    // that air is pushed out -- the mouth as a bellows. Held until changed.
    void setVolumeSource(int section, float u) { m_volIdx = section; m_volU = u; }

    // Noise sources for the next steps (held until changed).
    //   fricIndex  : section receiving the frication dipole (-1 = none)
    //   fric       : frication sample  (supplied per step through step())
    // gArea >= 0: the folds, not an injected wave, drive the tube (see setGlottis).
    struct Drive { float source = 0, fric = 0, asp = 0; int fricIndex = -1; float gArea = -1.f, gPs = 0.f; };

    // Mode B with on = true: processSample's `source` is the GLOTTAL AREA (cm^2)
    // and flow through the folds is solved against the sound in the tube
    // (Titze 2008, Eq. 5). Closed folds reflect fully, open ones damp the
    // formants, and the tract's inertance skews the flow pulse: the voice's
    // harmonics come from the folds closing, whatever waveform moves them.
    // lungs: subglottal pressure in units of 0.8 kPa.
    void setGlottis(bool on, float lungs) { m_glottisOn = on; m_lungs = lungs; }
    // For tubes whose areas are relative (made from a recording, not anatomy): the folds meet a
    // fixed entry area, and feel the tube only by this much (1 = fully, as in a real throat).
    void setGlottisLoad(float areaCm2, float coupling) { m_gArea = areaCm2; m_gCoupling = coupling; }

    // One step at oversample*fs. Returns radiated pressure (lips + nostrils).
    float step(const Drive& d);

    // One audio sample: runs `oversample` steps with the same drive, averages.
    float processSample(float source, float fric, float asp, int fricIndex);

    void reset();

    // 0 = guitar character (no radiation tilt: the guitar's own tone, formants
    // moved by the mouth), 1 = voice (+6 dB/oct lip radiation of a human).
    void setRadiation(float amount) { m_radAmt = amount; }
    // Where the listener is. Sound from a small source is pressure ~ dU/dt far
    // away, but near it the flow itself counts: |p| ~ sqrt(1 + (fc/f)^2) with
    // fc = c / (2 pi r). A close microphone is why a sung voice has body.
    // cm <= 0: the far field, as before.
    void setListener(float cm) { m_radZero = cm > 0.f ? (float)std::exp(-m_cfg.soundSpeed / (cm * m_cfg.sampleRate)) : 0.97f; }

    // Current (ramped) areas, for analysis and visuals.
    const std::vector<float>& areas() const { return m_A; }
    float velumArea() const { return m_noseA.empty() ? 0.f : m_noseA[0]; }

private:
    void computeK();

    TractConfig m_cfg;
    Mode  m_mode = Mode::B_FullTract;
    int   m_n = 0, m_src = 0, m_vel = 0, m_nn = 0;
    double m_dx = 0;

    std::vector<float> m_R, m_L, m_jR, m_jL, m_A, m_Atgt, m_dA, m_k;
    std::vector<float> m_nR, m_nL, m_njR, m_njL, m_noseA, m_nk;
    float m_velTgt = 0, m_dVel = 0, m_noseRest0 = 0;
    int   m_rampLeft = 0;
    float m_radPrev = 0, m_radState = 0, m_radAmt = 1.f, m_radZero = 0.97f;
    // Lip end: radiation reflection filter (first order) + fractional delay.
    double m_frac = 0.0;                     // fractional end section, in sections
    float  m_lb0 = -0.85f, m_lb1 = 0.f, m_la1 = 0.f, m_lx1 = 0.f, m_ly1 = 0.f;
    float  m_lipAreaForCoefs = -1.f;
    bool   m_fracExtra = false;              // one whole extra step in the round trip
    float  m_tA = 0.f, m_tx1 = 0.f, m_ty1 = 0.f, m_tz = 0.f;   // Thiran allpass + optional unit delay
    void   updateLipFilter();
    float  lipReflect(float incident, float& reflectedAtLips);
    // Band-limited 2x resampling (windowed-sinc, 63 taps at the step rate).
    // Repeating samples instead let the tube ring the images above fs/2,
    // which folded back as inharmonic hiss ("static").
    std::vector<float> m_h, m_upHist, m_dnHist;

    // A side tube of constant area. Closed pockets attach at one junction
    // (3-port, like the velum). A bypass attaches at two and carries sound
    // from one to the other.
    struct Branch {
        int   at = -1, to = -1;          // junction indices; to < 0 = closed pocket
        float area = 0.f, areaTgt = 0.f, endRefl = 0.98f, loss = 0.997f;
        std::vector<float> fw, bw;       // fw: away from `at`; bw: back toward `at`
        int   pos = 0;                   // ring position (delay lines of length n)
        float inFw = 0.f, inBw = 0.f;    // what the junctions injected this step
        float lpA = 0.f, lpF = 0.f, lpB = 0.f;   // > 0: frequency-dependent (viscous) loss, one-pole per pass
    };
    Branch m_piri, m_teeth;
    void  initBranch(Branch& b, int at, int to, float area, float lengthCm, float endRefl);
    float branchArrivingAt(const Branch& b, bool atStart) const;
    void  branchAdvance(Branch& b);
    float m_kinFlow = 0.f, m_kinDrive = 0.f;
    bool  m_glottisOn = false; float m_lungs = 0.f, m_gArea = 0.f, m_gCoupling = 1.f;
    float m_whistle = 0.f;
    std::vector<float> m_jetBuf = std::vector<float>(512, 0.f);
    int   m_jetPos = 0;
    float m_jetLp = 0.f;
    // A whistler keeps the jet's travel time near half a period of the note it
    // is whistling (by adjusting breath): track that note, lock the delay to it.
    float m_jetPrevSign = 0.f, m_jetPeriodSteps = 0.f; int m_jetSince = 0;
    uint32_t m_jetRng = 0x2468ACEu;
    int   m_volIdx = -1;
    float m_volU = 0.f;
    // Wall radiation: cheeks and lips are yielding, mass-like walls; the
    // pressure inside shakes them and they radiate a muffled (low-passed)
    // sound, ~30 dB under an open mouth. With the mouth AND nose shut, it is
    // all you hear -- a real closed-mouth hum is never fully silent.
    int   m_oralFrom = 0;
    float m_wallLp = 0.f, m_wallA = 0.f;
    int m_upPos = 0, m_dnPos = 0;
};

} // namespace hotstuff
