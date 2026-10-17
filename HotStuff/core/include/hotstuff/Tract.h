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
//   * Lips / nostrils: radiation approximated by a reflection r = -0.85 and a
//     first-order differentiating radiation filter on the output.
//   * Two excitation points (the user's modes):
//       Mode B: source enters at the glottis (s = 0): full larynx + pharynx + mouth.
//       Mode A: source enters at a point in the upper pharynx; everything below
//               is "the cable" (a partially absorbing termination).
//   * Turbulence: a series pressure source (dipole: +n/2 forward, -n/2 back)
//     injected just downstream of a constriction (Stevens 1998, ch. 3).
#pragma once
#include <vector>
#include <cstdint>

namespace hotstuff {

struct TractConfig {
    double sampleRate      = 48000.0;
    int    oversample      = 2;        // steps per audio sample
    double soundSpeed      = 35000.0;  // cm/s, warm humid air
    double lengthCm        = 14.5;     // glottis -> lips (adult female ~14-15)
    double noseLengthCm    = 10.5;
    double velumPosCm      = 7.0;      // distance of the velopharyngeal port from the glottis
    double modeAInjectCm   = 4.5;      // Mode A: where the "cable" enters (upper pharynx)
    double lipReflection   = -0.85;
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
    double sectionCenterCm(int i) const { return (i + 0.5) * m_dx; }
    int    indexAtCm(double s) const;

    void setMode(Mode m);
    Mode mode() const { return m_mode; }
    int  sourceIndex() const { return m_src; }
    int  velumIndex() const { return m_vel; }

    // New target areas (cm^2, size sections()) and velopharyngeal port area.
    // They are reached by linear ramps over `rampSteps` steps (no zipper).
    void setTargets(const float* areas, float velumArea, int rampSteps);

    // Noise sources for the next steps (held until changed).
    //   fricIndex  : section receiving the frication dipole (-1 = none)
    //   fric       : frication sample  (supplied per step through step())
    struct Drive { float source = 0, fric = 0, asp = 0; int fricIndex = -1; };

    // One step at oversample*fs. Returns radiated pressure (lips + nostrils).
    float step(const Drive& d);

    // One audio sample: runs `oversample` steps with the same drive, averages.
    float processSample(float source, float fric, float asp, int fricIndex);

    void reset();

    // 0 = guitar character (no radiation tilt: the guitar's own tone, formants
    // moved by the mouth), 1 = voice (+6 dB/oct lip radiation of a human).
    void setRadiation(float amount) { m_radAmt = amount; }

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
    float m_radPrev = 0, m_radState = 0, m_radAmt = 1.f;
    // Band-limited 2x resampling (windowed-sinc, 63 taps at the step rate).
    // Repeating samples instead let the tube ring the images above fs/2,
    // which folded back as inharmonic hiss ("static").
    std::vector<float> m_h, m_upHist, m_dnHist;
    int m_upPos = 0, m_dnPos = 0;
};

} // namespace hotstuff
