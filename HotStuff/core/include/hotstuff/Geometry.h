// Geometry.h -- the physical mouth: a 2-D midsagittal articulatory model.
//
// Method (Mermelstein 1973, "Articulatory model for the study of speech
// production", JASA 53; Coker 1976; Maeda 1990 for the jaw/tongue coupling):
//   * Fixed anatomy  : posterior pharynx wall, velum, hard palate, alveolar
//                      ridge, upper incisors, upper lip (the "outer wall").
//   * Moving anatomy : jaw (rotation about the condyle), tongue body (a circle
//                      that rides partly on the jaw), tongue blade/tip, tongue
//                      root, lower incisors, lower lip.
//   * A grid of lines perpendicular to the tract midline; on each line the
//     midsagittal distance d between outer wall and the moving tissue.
//   * d -> area with the power law A = alpha d^beta (Heinz & Stevens 1965;
//     Sundberg et al. 1987), alpha/beta per region (pharynx, oral, teeth),
//     lips from lip gap x lip width directly.
// Every coupling the user felt in their own mouth falls out of this:
//   - the tongue rides the jaw, so opening the jaw pulls the tongue away from
//     the palate and an /i/ cannot survive a big jaw opening;
//   - protruding the tongue drags the body forward/down (incompressible
//     muscle), so no high-front palatal constriction -> no /i/.
#pragma once
#include <array>
#include <vector>

namespace hotstuff {

// The control space. All normalised; 0 = rest. Same vector drives the sound
// AND the picture.
enum Art : int {
    JAW = 0,        // 0 closed .. 1 wide open
    TB_X,           // tongue body: -1 back .. +1 front
    TB_Y,           // tongue body: -1 low  .. +1 high
    TIP_UP,         // tongue tip: -1 down .. +1 up (to the alveolar ridge)
    TIP_FWD,        // tongue tip: -1 retracted/curled .. +1 forward (to the teeth)
    TIP_OUT,        // 0 inside .. 1 stuck out of the mouth
    TIP_LAT,        // -1 left .. +1 right (lateral; the "lololo" wiggle)
    LIP_ROUND,      // 0 .. 1 rounding (narrow width)
    LIP_SPREAD,     // 0 .. 1 spread / smile (wide, shows teeth)
    LIP_PROTRUDE,   // 0 .. 1 lips forward
    LIP_UPPER,      // -1 down .. +1 raised (shows upper teeth)
    LIP_LOWER,      // -1 dropped (shows lower teeth) .. +1 raised (to teeth / other lip)
    VELUM,          // 0 closed .. 1 open (nasal)
    ART_COUNT
};
using Pose = std::array<float, ART_COUNT>;
const char* artName(int a);
int artFromName(const char* name);      // -1 if unknown
float artMin(int a);
float artMax(int a);

// Body ("entity") parameters: who is speaking.
struct Body {
    float lengthCm     = 14.5f;   // vocal tract length; everything scales with it
    float mouthWidth   = 1.0f;    // lateral width multiplier (bigger = lower F2 / brighter)
    float lipWidth     = 1.0f;
    float tongueSize   = 1.0f;
    float jawRange     = 1.0f;
    float palateHeight = 1.0f;    // high-vaulted vs flat palate
    float teethGap     = 0.0f;    // gap between the front teeth (sibilance)
    // Share of the tract (glottis -> lips) taken by the pharynx + velar bend,
    // up to where the oral cavity starts. The nominal drawing has 9.64 of
    // 14.5 cm (0.665); adult females have a relatively short pharynx and long
    // mouth (the pharynx is what grows in males: Fitch & Giedd 1999), which
    // sets the back cavity behind the palate -- and with it /i/'s F2.
    float pharynxFraction = 0.55f;   // adult female; the nominal drawing alone would be 0.665
};

struct Vec2 { float x, y; };

// Everything a renderer or analyser needs about the current mouth.
struct MouthShape {
    std::vector<float> area;          // per tract section (cm^2)
    std::vector<float> dist;          // midsagittal distance per section (cm)
    float velumArea = 0;
    // Midsagittal outline (anatomical cm, nominal size; y up, x toward lips).
    std::vector<Vec2> outerWall;      // pharynx wall + palate + teeth + upper lip
    std::vector<Vec2> tongue;         // closed polygon
    std::vector<Vec2> jawFloor;
    std::array<Vec2, 4> lowerTeeth{};
    std::array<Vec2, 4> upperTeeth{};
    Vec2 upperLip{}, lowerLip{}, tip{}, tongueCenter{};
    float tongueRadius = 0;
    // Front-view quantities (cm).
    float lipGap = 0, lipWidthCm = 0, upperTeethShow = 0, lowerTeethShow = 0, tongueOut = 0;
    float jawAngle = 0;
    // Tube sections just behind and just in front of the upper incisors
    // (-1 = not found): where the teeth bypass attaches.
    int teethFrom = -1, teethTo = -1;
};

// Anatomy: what a real mouth can and cannot do, applied to any pose before it
// is simulated or drawn (so sound and picture obey the same body):
//   * tongue out -> the teeth cannot close past it, the lips open around it;
//   * tongue left/right -> limited by the lip opening; the lips stretch
//     (spread) to make room, up to their limit, then the tip stops at the corner;
//   * tongue up/down while out -> needs vertical room: jaw opens, lips go to an O;
//   * lips cannot pucker and smile at once; all stretches are bounded.
// Returns the constrained pose; `hit` (optional) reports a tongue/lip contact.
Pose applyAnatomy(const Pose& in, const Body& b, bool* hit = nullptr);

class Geometry {
public:
    // Areas for a tract of `sections` sections spanning body.lengthCm.
    void compute(const Pose& p, const Body& b, int sections, MouthShape& out) const {
        compute(p, b, sections, b.lengthCm / sections, out);
    }
    // `sectionLenCm`: the ACOUSTIC length of one tube section (Tract::dx()).
    // With a fractional end section, sections * dx < lengthCm: sampling the
    // anatomy at L / sections instead squeezed the mouth toward the glottis.
    void compute(const Pose& p, const Body& b, int sections, float sectionLenCm, MouthShape& out) const;

    // Nominal (unscaled) anatomical arclength of the whole tract.
    static constexpr float kNominalLength = 14.5f;
    // Anatomical landmarks along the midline (nominal cm from the glottis).
    static float landmarkCm(const char* name);
    // Physical position along this body's tract (cm from the glottis) <->
    // position on the nominal anatomy drawing: pharynx and mouth are scaled
    // separately (Body::pharynxFraction). Every mapping goes through these.
    static float physToNominal(float sPhysCm, const Body& b);
    static float nominalToPhys(float sNomCm, const Body& b);
    static float oralStartNominal();
};

} // namespace hotstuff
